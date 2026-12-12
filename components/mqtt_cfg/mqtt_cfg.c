/**
 * @file mqtt_cfg.c
 * @brief MQTT/TLS broker configuration implementation (TASK-110)
 *
 * See mqtt_cfg.h for the normative contract.  Implementation notes:
 *
 *   - the document (/config/mqtt.json) is read with the portable OSAL file
 *     API, bounded at file and field level, parsed with a strict cJSON
 *     schema (unknown and duplicate members rejected) and then validated
 *     against the verified-TLS-only policy,
 *   - the strict document adapter delegates verified transport application,
 *     immutable snapshots and reconnect gating to the platform mqtt_config
 *     API.  The component never touches sockets or the TLS stack directly,
 *   - every configuration/application/connection failure forces the lamp
 *     output inactive (fail-off) before the error is returned.
 */

#include "mqtt_cfg.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "device_identity.h"
#include "lamp_control.h"
#include "mqtt_app.h"
#include "mqtt_config.h"
#include "osal_error.h"
#include "osal_file.h"
#include "osal_log.h"
#include "osal_mutex.h"
#include "osal_task.h"

/* --------------------------------------------------------------------- */
/* Internal constants                                                     */
/* --------------------------------------------------------------------- */

/** @brief Poll interval [ms] while waiting for the verified TLS connect. */
#define MQTT_CFG_CONNECT_POLL_MS 25u

/** @brief Format of the applied broker address (verified TLS only). */
#define MQTT_CFG_ADDRESS_FMT "mqtts://%s:%u"

/** @brief Verified-TLS address scheme prefix (the only accepted scheme). */
#define MQTT_CFG_MQTTS_SCHEME "mqtts://"

/**
 * @brief True only after mqtt_cfg_apply() completed every setter and
 *        self-check successfully.
 *
 * Cleared before every apply attempt and on every failure; set only on the
 * all-success path.  mqtt_cfg_connect() requires it, so neither a partial
 * apply nor an externally manufactured mqtt_config state can start the
 * verified transport.
 */
static bool s_verified_applied = false;

/**
 * @brief Immutable-in-module snapshot of the configuration that was applied.
 *
 * The public mqtt_config API is intentionally mutable because other product
 * users need it.  Consequently the latch alone is not sufficient: a caller
 * can mutate the Mongoose values after apply().  The snapshot is copied only
 * after all setters and self-checks succeed and is compared immediately before
 * every connect attempt.
 */
/**
 * @brief Module-owned lock serializing the verified-transport lifecycle.
 *
 * Guards the verified-apply latch, the applied snapshot and every verified
 * transport check against the values the transport consumes (TASK-110
 * finding 2): apply() publishes the verified values under this lock and
 * connect() performs its entry check and its success-time re-check under
 * the same lock, so a concurrent mqtt_cfg apply/connect can never observe
 * or consume a half-written configuration.  The lock is never held across
 * the blocking mqtt_app_deinit()/mqtt_app_init() calls, and the Mongoose
 * safety callbacks plus the config-validation gate only touch the atomics
 * below (never this lock), so no deadlock can form with the transport
 * thread.
 *
 * Created lazily on first use (publish-once pattern); never deleted, so a
 * published handle stays valid for the process lifetime.
 */
static _Atomic(osal_mutex_id_t) s_lock;

/**
 * @brief Apply/connection generations prevent an old session from satisfying
 *        a newly applied configuration.
 *
 * Written by the apply/connect paths and read (and written) by the Mongoose
 * safety callbacks running on the poll thread, so all four fields are C11
 * atomics with acquire/release ordering: a connect or failure event
 * published on the transport thread is never lost by the connect poll loop
 * (TASK-110 finding 3).  The wait/generation state is established under the
 * module lock BEFORE mqtt_app_init() starts the asynchronous connect;
 * callbacks publish with release ordering and the poll loop consumes with
 * acquire ordering.
 */
static atomic_uint s_apply_generation;
static atomic_uint s_connected_generation;
static atomic_bool s_waiting_for_connection;
static atomic_bool s_connect_failed;
static atomic_bool s_auth_rejected;

/* --------------------------------------------------------------------- */
/* External verified-session bridge state (D8)                             */
/* --------------------------------------------------------------------- */

/**
 * @brief Parameter set exported for a platform-owned verified session.
 *
 * Written only by mqtt_cfg_get_integration_params(), read only by
 * mqtt_cfg_release_for_external_session(); both under the module lock.  It
 * holds logical `/cert` paths and the endpoint — never certificate or key
 * material.
 */
static mqtt_cfg_integration_params_t s_external_params;

/** @brief True while a validated parameter set is exported in this boot. */
static bool s_external_exported = false;

/** @brief Drop the exported parameter set (defined with the bridge below). */
static void mqtt_cfg_external_reset_locked(void);

/* --------------------------------------------------------------------- */
/* Local helpers                                                          */
/* --------------------------------------------------------------------- */

/**
 * @brief Lazily publish the module lock (created once, never deleted).
 *
 * @return true when a lock handle is available (created or already
 *         published); false only when creation itself failed.
 */
static bool mqtt_cfg_lock_ensure(void)
{
    osal_mutex_id_t lock =
        atomic_load_explicit(&s_lock, memory_order_acquire);
    if (lock != NULL)
    {
        return true;
    }

    osal_mutex_id_t created = NULL;
    if (osal_mutex_create(&created, "mqtt_cfg") != OSAL_SUCCESS)
    {
        return false;
    }

    osal_mutex_id_t expected = NULL;
    if (atomic_compare_exchange_strong_explicit(
            &s_lock, &expected, created, memory_order_release,
            memory_order_acquire))
    {
        /* This thread adopted its mutex; it was published exactly once. */
        return true;
    }

    /* Another thread won the creation race; drop the duplicate. */
    (void)osal_mutex_delete(created);
    return true;
}

/** @brief Take the module lock (blocking; no-op-safe when unavailable). */
static void mqtt_cfg_lock(void)
{
    if (mqtt_cfg_lock_ensure())
    {
        (void)osal_mutex_take(s_lock);
    }
}

/** @brief Release the module lock taken by mqtt_cfg_lock(). */
static void mqtt_cfg_unlock(void)
{
    if (atomic_load_explicit(&s_lock, memory_order_acquire) != NULL)
    {
        (void)osal_mutex_give(s_lock);
    }
}

/**
 * @brief Force the lamp output inactive.
 *
 * The contract is idempotent: repeated fail-off calls are safe while the
 * output is already off.
 */
static void mqtt_cfg_fail_off(void)
{
    lamp_status_t status = lamp_control_force_inactive();
    if (status != LAMP_OK)
    {
        osal_log_error("mqtt_cfg: fail-off could not force output off: %d",
                       (int)status);
    }
}

/**
 * @brief Read a whole file into a NUL-terminated heap buffer.
 *
 * @param[in]  path    Logical OSAL path.
 * @param[in]  max_len Upper bound for the file size (exclusive).
 * @param[out] out_len Received byte count (excluding the terminator), may
 *                     be NULL.
 *
 * @return Pointer to the buffer (caller frees) or NULL on failure.
 */
static char *mqtt_cfg_read_file(const char *path, size_t max_len,
                                size_t *out_len)
{
    osal_fstat_t st = { 0 };
    char *buffer = NULL;
    size_t len = 0u;

    if (out_len != NULL)
    {
        *out_len = 0u;
    }

    if (osal_stat(path, &st) != OSAL_SUCCESS)
    {
        return NULL;
    }

    if (st.file_size == 0 || (size_t)st.file_size >= max_len)
    {
        return NULL;
    }

    osal_file_id_t fd = osal_open_create(
        path, OSAL_FILE_FLAG_NONE, OSAL_READ_ONLY);
    if (fd < 0)
    {
        return NULL;
    }

    buffer = (char *)malloc((size_t)st.file_size + 1u);
    if (buffer != NULL)
    {
        int32_t n = osal_read(fd, buffer, (size_t)st.file_size);
        if (n >= 0 && (size_t)n == (size_t)st.file_size)
        {
            buffer[n] = '\0';
            len = (size_t)n;
        }
        else
        {
            free(buffer);
            buffer = NULL;
        }
    }

    (void)osal_close(fd);
    if (out_len != NULL)
    {
        *out_len = len;
    }
    return buffer;
}

/**
 * @brief Reject unknown members, unnamed members and duplicate keys.
 *
 * Together with the "every required member must be present" rule in the
 * parser this forces the object to contain exactly the schema's key set.
 */
static bool mqtt_cfg_check_member_keys(const cJSON *object,
                                       const char *const *allowed,
                                       size_t allowed_count)
{
    const cJSON *child = NULL;
    size_t members = 0u;

    cJSON_ArrayForEach(child, object)
    {
        if ((child->string == NULL) || (child->string[0] == '\0'))
        {
            return false;
        }

        bool known = false;
        for (size_t i = 0u; i < allowed_count; ++i)
        {
            if (strcmp(child->string, allowed[i]) == 0)
            {
                known = true;
                break;
            }
        }
        if (!known)
        {
            return false;
        }

        /* Duplicate-key detection: cJSON keeps duplicate members as separate
         * linked-list items, so a repeated key is only caught by comparing
         * each key against every later member (the document size is bounded,
         * making the O(n^2) scan trivial here). */
        for (const cJSON *probe = child->next; probe != NULL;
             probe = probe->next)
        {
            if ((probe->string != NULL) &&
                (strcmp(probe->string, child->string) == 0))
            {
                return false;
            }
        }
        ++members;
    }

    return members <= allowed_count;
}

/** @brief Escape-scan: an escaped NUL decodes into an embedded 0 byte. */
static bool mqtt_cfg_raw_json_has_nul_escape(const char *json)
{
    bool escaped = false;

    for (const char *p = json; *p != '\0'; ++p)
    {
        if (escaped)
        {
            if (*p == 'u' && p[1] == '0' && p[2] == '0' && p[3] == '0' &&
                p[4] == '0')
            {
                return true;
            }
            escaped = false;
            continue;
        }
        if (*p == '\\')
        {
            escaped = true;
        }
    }
    return false;
}

/**
 * @brief Validate a single string field against a printable-ASCII charset.
 *
 * Bounded-terminator rule (TASK-110 finding 1): the caller's fixed-size
 * arrays must be NUL-terminated within their capacity before any unbounded
 * string operation.  strnlen() therefore never scans past
 * max_len + 1 bytes (the array size including the terminator slot); a
 * missing terminator yields a length above max_len and is rejected as an
 * invalid argument instead of causing an out-of-bounds read.
 */
static bool mqtt_cfg_is_printable(const char *str, size_t max_len)
{
    size_t len;

    if (str == NULL || str[0] == '\0')
    {
        return false;
    }

    len = strnlen(str, max_len + 1u);
    if (len > max_len)
    {
        return false;
    }

    for (size_t i = 0u; i < len; ++i)
    {
        unsigned char ch = (unsigned char)str[i];
        if (ch < 0x20u || ch > 0x7Eu)
        {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check that a logical certificate path stays under /cert.
 *
 * Rules: must start with "/cert/" (a bare "/cert" is a directory, not a
 * certificate file), must not contain ".." (no traversal), and must not
 * carry the LittleFS mount-point prefix (logical paths only — the OSAL
 * backend resolves them onto the mount consistently).
 */
static bool mqtt_cfg_path_under_cert(const char *path)
{
    const char *prefix = MQTT_CFG_CERT_DIR "/";
    size_t prefix_len = strlen(prefix);

    if (path == NULL || path[0] == '\0')
    {
        return false;
    }
    /* Bounded-terminator rule (TASK-110 finding 1): the fixed-size path
     * array must be NUL-terminated within its capacity before the unbounded
     * strstr() scan below can run. */
    if (strnlen(path, MQTT_CFG_PATH_MAX_LEN + 1u) > MQTT_CFG_PATH_MAX_LEN)
    {
        return false;
    }
    if (strncmp(path, prefix, prefix_len) != 0)
    {
        return false;
    }
    if (path[prefix_len] == '\0')
    {
        return false; /* "/cert/" alone names no file */
    }
    if (strstr(path, "..") != NULL)
    {
        return false;
    }
    return true;
}

static bool mqtt_cfg_is_alnum(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9');
}

static bool mqtt_cfg_is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

/**
 * @brief Validate a broker hostname.
 *
 * Accepts DNS-shaped names only: labels of letters/digits/'_'/'-' that are
 * separated by single dots, never start or end with a dot, and whose first
 * and last character are alphanumeric ('-'/'_' may only appear inside a
 * label).  IP literals — IPv4 dotted quads (all-digit labels) and any
 * ':'-containing IPv6 text — are rejected: the endpoint is a stable DNS
 * name, never a changing raw IP.
 */
static bool mqtt_cfg_hostname_valid(const char *hostname)
{
    size_t len;
    bool last_was_dot = false;
    bool label_start = true;
    bool label_has_alnum = false;
    bool ipv4_literal = true;
    char prev = '\0';

    if (!mqtt_cfg_is_printable(hostname, MQTT_CFG_HOSTNAME_MAX_LEN))
    {
        return false;
    }

    len = strlen(hostname);
    if (len == 0u || hostname[0] == '.' || hostname[len - 1u] == '.')
    {
        return false;
    }
    if (strchr(hostname, ':') != NULL)
    {
        return false; /* IPv6 literal */
    }

    for (size_t i = 0u; i < len; ++i)
    {
        char ch = hostname[i];
        bool alnum = mqtt_cfg_is_alnum(ch);

        if (ch == '.')
        {
            if (last_was_dot || !label_has_alnum || !mqtt_cfg_is_alnum(prev))
            {
                return false; /* empty label or label ending with '-/_' */
            }
            last_was_dot = true;
            label_start = true;
            label_has_alnum = false;
            prev = ch;
            continue;
        }

        bool ok_char = alnum || ch == '-' || ch == '_';
        if (!ok_char)
        {
            return false;
        }
        if (!mqtt_cfg_is_digit(ch))
        {
            /* Any non-digit (letter, '-' or '_') in a label makes the
             * name a DNS name, not an IPv4 dotted quad. */
            ipv4_literal = false;
        }
        if (label_start && !alnum)
        {
            return false; /* a label must start with an alphanumeric */
        }
        label_start = false;
        label_has_alnum = true;
        last_was_dot = false;
        prev = ch;
    }

    if (last_was_dot || !label_has_alnum || !mqtt_cfg_is_alnum(prev))
    {
        return false; /* trailing dot, empty/'-'-led last label */
    }
    if (ipv4_literal)
    {
        return false; /* a changing raw IP is never the endpoint */
    }
    return true;
}

/* --------------------------------------------------------------------- */
/* Status names                                                           */
/* --------------------------------------------------------------------- */

const char *mqtt_cfg_status_name(mqtt_cfg_status_t status)
{
    switch (status)
    {
        case MQTT_CFG_OK:                   return "ok";
        case MQTT_CFG_ERR_INVALID_ARGUMENT: return "invalid_argument";
        case MQTT_CFG_ERR_IO:               return "io";
        case MQTT_CFG_ERR_NOT_FOUND:        return "not_found";
        case MQTT_CFG_ERR_MALFORMED:        return "malformed";
        case MQTT_CFG_ERR_BOUNDS:           return "bounds";
        case MQTT_CFG_ERR_UNKNOWN_SCHEMA:   return "unknown_schema";
        case MQTT_CFG_ERR_PLAINTEXT:        return "plaintext_rejected";
        case MQTT_CFG_ERR_SKIP_VERIFY:      return "skip_verify_rejected";
        case MQTT_CFG_ERR_CA_PATH:          return "ca_path_invalid";
        case MQTT_CFG_ERR_CERT_PATH:        return "cert_path_invalid";
        case MQTT_CFG_ERR_HOSTNAME:         return "hostname_invalid";
        case MQTT_CFG_ERR_APPLY:            return "apply_failed";
        case MQTT_CFG_ERR_CONNECT:          return "connect_failed";
        case MQTT_CFG_ERR_NOT_APPLIED:      return "not_applied";
        case MQTT_CFG_ERR_AUTH_REJECTED:    return "auth_rejected";
        default:                            return "unknown";
    }
}

/* --------------------------------------------------------------------- */
/* Parsing (strict v1 schema)                                             */
/* --------------------------------------------------------------------- */

static const char *const MQTT_CFG_KEYS[] = {
    "schema_version", "hostname", "port", "tls_mode", "ca_path",
    "client_cert_path", "client_key_path", "client_id", "auth_mode",
    "skip_verify",
};

#define MQTT_CFG_KEY_COUNT \
    (sizeof(MQTT_CFG_KEYS) / sizeof(MQTT_CFG_KEYS[0]))

static mqtt_cfg_status_t mqtt_cfg_get_string_member(
    const cJSON *root, const char *key, char *out, size_t out_cap)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);

    out[0] = '\0';
    if (item == NULL)
    {
        return MQTT_CFG_OK; /* optional member absent */
    }
    if (!cJSON_IsString(item) || item->valuestring == NULL)
    {
        return MQTT_CFG_ERR_MALFORMED;
    }
    if (strlen(item->valuestring) >= out_cap)
    {
        return MQTT_CFG_ERR_BOUNDS;
    }
    strncpy(out, item->valuestring, out_cap - 1u);
    out[out_cap - 1u] = '\0';
    return MQTT_CFG_OK;
}

static mqtt_cfg_status_t mqtt_cfg_parse_root(const cJSON *root,
                                             mqtt_cfg_t *out)
{
    const cJSON *item;
    double port = 0.0;

    memset(out, 0, sizeof(*out));

    if (!mqtt_cfg_check_member_keys(root, MQTT_CFG_KEYS, MQTT_CFG_KEY_COUNT))
    {
        return MQTT_CFG_ERR_MALFORMED;
    }

    /* schema_version */
    item = cJSON_GetObjectItemCaseSensitive(root, "schema_version");
    if (!cJSON_IsNumber(item) || item->valuedouble != MQTT_CFG_SCHEMA_VERSION)
    {
        if (cJSON_IsNumber(item) &&
            item->valuedouble > MQTT_CFG_SCHEMA_VERSION)
        {
            return MQTT_CFG_ERR_UNKNOWN_SCHEMA;
        }
        return MQTT_CFG_ERR_MALFORMED;
    }
    out->schema_version = MQTT_CFG_SCHEMA_VERSION;

    /* hostname */
    mqtt_cfg_status_t status = mqtt_cfg_get_string_member(
        root, "hostname", out->hostname, sizeof(out->hostname));
    if (status != MQTT_CFG_OK)
    {
        return status;
    }
    if (!mqtt_cfg_hostname_valid(out->hostname))
    {
        return MQTT_CFG_ERR_HOSTNAME;
    }

    /* port */
    item = cJSON_GetObjectItemCaseSensitive(root, "port");
    if (!cJSON_IsNumber(item))
    {
        return MQTT_CFG_ERR_MALFORMED;
    }
    port = item->valuedouble;
    if (port < (double)MQTT_CFG_PORT_MIN || port > (double)MQTT_CFG_PORT_MAX ||
        port != (double)(uint32_t)port)
    {
        return MQTT_CFG_ERR_BOUNDS;
    }
    out->port = (uint16_t)port;

    /* client_id */
    status = mqtt_cfg_get_string_member(
        root, "client_id", out->client_id, sizeof(out->client_id));
    if (status != MQTT_CFG_OK)
    {
        return status;
    }
    if (!mqtt_cfg_is_printable(out->client_id, MQTT_CFG_CLIENT_ID_MAX_LEN))
    {
        return MQTT_CFG_ERR_BOUNDS;
    }

    /* tls_mode — only "mqtts" is representable/accepted */
    item = cJSON_GetObjectItemCaseSensitive(root, "tls_mode");
    if (!cJSON_IsString(item) || item->valuestring == NULL)
    {
        return MQTT_CFG_ERR_MALFORMED;
    }
    if (strcmp(item->valuestring, "mqtts") != 0)
    {
        return MQTT_CFG_ERR_PLAINTEXT;
    }
    out->tls_mode = MQTT_CFG_TLS_MODE_MQTTS;

    /* skip_verify: absent or false only */
    item = cJSON_GetObjectItemCaseSensitive(root, "skip_verify");
    if (item != NULL)
    {
        if (!cJSON_IsBool(item))
        {
            return MQTT_CFG_ERR_MALFORMED;
        }
        if (cJSON_IsTrue(item))
        {
            return MQTT_CFG_ERR_SKIP_VERIFY;
        }
    }

    /* ca_path */
    status = mqtt_cfg_get_string_member(
        root, "ca_path", out->ca_path, sizeof(out->ca_path));
    if (status != MQTT_CFG_OK)
    {
        return status;
    }
    if (!mqtt_cfg_path_under_cert(out->ca_path))
    {
        return MQTT_CFG_ERR_CA_PATH;
    }

    /* optional mTLS paths */
    status = mqtt_cfg_get_string_member(
        root, "client_cert_path", out->client_cert_path,
        sizeof(out->client_cert_path));
    if (status != MQTT_CFG_OK)
    {
        return status;
    }
    status = mqtt_cfg_get_string_member(
        root, "client_key_path", out->client_key_path,
        sizeof(out->client_key_path));
    if (status != MQTT_CFG_OK)
    {
        return status;
    }

    /* auth_mode */
    item = cJSON_GetObjectItemCaseSensitive(root, "auth_mode");
    if (!cJSON_IsString(item) || item->valuestring == NULL)
    {
        return MQTT_CFG_ERR_MALFORMED;
    }
    if (strcmp(item->valuestring, "none") == 0)
    {
        out->auth_mode = MQTT_CFG_AUTH_NONE;
    }
    else if (strcmp(item->valuestring, "access_token") == 0)
    {
        out->auth_mode = MQTT_CFG_AUTH_ACCESS_TOKEN;
    }
    else if (strcmp(item->valuestring, "runtime") == 0)
    {
        out->auth_mode = MQTT_CFG_AUTH_RUNTIME;
    }
    else if (strcmp(item->valuestring, "mtls") == 0)
    {
        out->auth_mode = MQTT_CFG_AUTH_MTLS;
    }
    else
    {
        return MQTT_CFG_ERR_MALFORMED;
    }

    return MQTT_CFG_OK;
}

/* --------------------------------------------------------------------- */
/* Validation                                                             */
/* --------------------------------------------------------------------- */

static mqtt_cfg_status_t mqtt_cfg_validate_fields(const mqtt_cfg_t *cfg)
{
    if (cfg == NULL)
    {
        return MQTT_CFG_ERR_INVALID_ARGUMENT;
    }

    if (cfg->schema_version != MQTT_CFG_SCHEMA_VERSION)
    {
        return MQTT_CFG_ERR_UNKNOWN_SCHEMA;
    }
    if (!mqtt_cfg_hostname_valid(cfg->hostname))
    {
        return MQTT_CFG_ERR_HOSTNAME;
    }
    /* The field is uint16_t, so the upper bound (MQTT_CFG_PORT_MAX == 65535)
     * is guaranteed by the type itself; only the lower bound can be
     * violated by a hand-built struct.  The parse path enforces both. */
    if (cfg->port < MQTT_CFG_PORT_MIN)
    {
        return MQTT_CFG_ERR_BOUNDS;
    }
    if (cfg->tls_mode != MQTT_CFG_TLS_MODE_MQTTS)
    {
        return MQTT_CFG_ERR_PLAINTEXT;
    }
    if (!mqtt_cfg_is_printable(cfg->client_id, MQTT_CFG_CLIENT_ID_MAX_LEN))
    {
        return MQTT_CFG_ERR_BOUNDS;
    }
    if (cfg->auth_mode != MQTT_CFG_AUTH_NONE &&
        cfg->auth_mode != MQTT_CFG_AUTH_ACCESS_TOKEN &&
        cfg->auth_mode != MQTT_CFG_AUTH_MTLS &&
        cfg->auth_mode != MQTT_CFG_AUTH_RUNTIME)
    {
        /* A hand-built struct with an unknown authentication enum is a
         * malformed configuration (the parse path already maps unknown
         * auth_mode strings to the same error).  Checked before the
         * mTLS-specific rules so an invalid mode can never be treated as a
         * non-mTLS configuration. */
        return MQTT_CFG_ERR_MALFORMED;
    }
    if (!mqtt_cfg_path_under_cert(cfg->ca_path))
    {
        return MQTT_CFG_ERR_CA_PATH;
    }

    bool cert_path_present = cfg->client_cert_path[0] != '\0';
    bool key_path_present = cfg->client_key_path[0] != '\0';

    if (cfg->auth_mode == MQTT_CFG_AUTH_MTLS)
    {
        if (!cert_path_present || !key_path_present)
        {
            return MQTT_CFG_ERR_CERT_PATH;
        }
    }
    if (cert_path_present &&
        !mqtt_cfg_path_under_cert(cfg->client_cert_path))
    {
        return MQTT_CFG_ERR_CERT_PATH;
    }
    if (key_path_present && !mqtt_cfg_path_under_cert(cfg->client_key_path))
    {
        return MQTT_CFG_ERR_CERT_PATH;
    }

    return MQTT_CFG_OK;
}

static bool mqtt_cfg_applied_transport_matches(void)
{
    return mqtt_config_verified_is_current();
}

mqtt_cfg_status_t mqtt_cfg_validate(const mqtt_cfg_t *cfg)
{
    mqtt_cfg_status_t status;

    mqtt_cfg_lock();
    status = mqtt_cfg_validate_fields(cfg);
    if (status != MQTT_CFG_OK)
    {
        /* A rejected configuration also invalidates any previously applied
         * transport.  Otherwise a caller could load a bad document, observe
         * fail-off, and then reconnect stale transport state. */
        s_verified_applied = false;
        mqtt_config_invalidate_verified();
        mqtt_cfg_external_reset_locked();
    }
    mqtt_cfg_unlock();

    if (status != MQTT_CFG_OK)
    {
        mqtt_cfg_fail_off();
    }
    return status;
}

/* --------------------------------------------------------------------- */
/* Load                                                                   */
/* --------------------------------------------------------------------- */

/**
 * @brief Shared bounded read + strict parse + policy validation.
 *
 * Both mqtt_cfg_load() and mqtt_cfg_get_integration_params() run exactly this
 * pipeline, so an external session owner rejects the same documents as the
 * local owner does.  Nothing here touches the transport: the caller decides
 * what to do with the accepted configuration.
 *
 * @param[out] out Parsed and validated configuration (written only on
 *                 success).
 *
 * @return #MQTT_CFG_OK or the first failure code; every failure is already
 *         logged and forces the lamp output inactive.
 */
static mqtt_cfg_status_t mqtt_cfg_load_document(mqtt_cfg_t *out)
{
    char *json = NULL;
    size_t json_len = 0u;
    cJSON *root = NULL;
    mqtt_cfg_status_t status = MQTT_CFG_ERR_IO;

    json = mqtt_cfg_read_file(MQTT_CFG_FILE_PATH, MQTT_CFG_MAX_FILE_BYTES,
                              &json_len);
    if (json == NULL)
    {
        /* Distinguish a missing document from unreadable/oversized data. */
        osal_fstat_t st = { 0 };
        status = (osal_stat(MQTT_CFG_FILE_PATH, &st) == OSAL_SUCCESS)
                     ? MQTT_CFG_ERR_BOUNDS
                     : MQTT_CFG_ERR_NOT_FOUND;
        goto fail;
    }

    /* Strict parse: the whole input must be consumed; trailing garbage or a
     * second concatenated object is rejected as malformed. */
    root = cJSON_ParseWithLengthOpts(json, json_len + 1u, NULL, 1);
    if (root == NULL || !cJSON_IsObject(root))
    {
        status = MQTT_CFG_ERR_MALFORMED;
        goto fail;
    }
    if (mqtt_cfg_raw_json_has_nul_escape(json))
    {
        status = MQTT_CFG_ERR_MALFORMED;
        goto fail;
    }

    /* Parse into a temporary object so malformed or policy-invalid input
     * cannot partially overwrite the caller's last known-good configuration.
     * Publish the result only after parsing and validation both succeed. */
    mqtt_cfg_t parsed;
    status = mqtt_cfg_parse_root(root, &parsed);
    if (status != MQTT_CFG_OK)
    {
        goto fail;
    }

    status = mqtt_cfg_validate_fields(&parsed);
    if (status != MQTT_CFG_OK)
    {
        goto fail;
    }

    *out = parsed;
    cJSON_Delete(root);
    free(json);
    return MQTT_CFG_OK;

fail:
    cJSON_Delete(root);
    free(json);
    osal_log_error("mqtt_cfg: mqtt.json rejected: %d (%s)",
                   (int)status, mqtt_cfg_status_name(status));
    return status;
}

/* --------------------------------------------------------------------- */
/* Load (local owner)                                                     */
/* --------------------------------------------------------------------- */

mqtt_cfg_status_t mqtt_cfg_load(mqtt_cfg_t *out)
{
    mqtt_cfg_t parsed;
    mqtt_cfg_status_t status;

    if (out == NULL)
    {
        /* Every load failure forces the output inactive (fail-off
         * contract); an invalid argument is a failure like any other. */
        mqtt_cfg_lock();
        s_verified_applied = false;
        mqtt_config_invalidate_verified();
        mqtt_cfg_external_reset_locked();
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return MQTT_CFG_ERR_INVALID_ARGUMENT;
    }

    status = mqtt_cfg_load_document(&parsed);
    if (status != MQTT_CFG_OK)
    {
        /* A rejected document also closes any previously applied transport
         * gate: a caller could otherwise load a bad document, observe
         * fail-off, and then reconnect stale transport state. */
        mqtt_cfg_lock();
        s_verified_applied = false;
        mqtt_config_invalidate_verified();
        mqtt_cfg_external_reset_locked();
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return status;
    }

    *out = parsed;
    osal_log_info("mqtt_cfg: loaded mqtt.json hostname=%s port=%u "
                  "client_id=%s auth_mode=%d tls_mode=mqtts ca=%s",
                  parsed.hostname, (unsigned)parsed.port, parsed.client_id,
                  (int)parsed.auth_mode, parsed.ca_path);
    return MQTT_CFG_OK;
}

/* --------------------------------------------------------------------- */
/* Apply                                                                  */
/* --------------------------------------------------------------------- */

mqtt_cfg_status_t mqtt_cfg_apply(const mqtt_cfg_t *cfg)
{
    char address[MQTT_CFG_HOSTNAME_MAX_LEN + 16u];
    mqtt_cfg_status_t status;
    const char *access_token = NULL;
    mqtt_verified_config_t verified = { 0 };
    mqtt_verified_config_status_t apply_status;

    /* A new apply invalidates and stops any old session before its transport
     * values can be replaced.  This is intentionally done even when the new
     * document later fails validation: a failed reconfiguration must not
     * leave an old (possibly insecure) session usable.  The generation and
     * latch are updated under the module lock; the teardown itself runs
     * outside it (mqtt_app_deinit() blocks on the transport thread, whose
     * safety callbacks never take this lock). */
    mqtt_cfg_lock();
    uint32_t gen = atomic_load_explicit(&s_apply_generation,
                                        memory_order_relaxed) + 1u;
    if (gen == 0u)
    {
        gen = 1u;
    }
    atomic_store_explicit(&s_apply_generation, gen, memory_order_relaxed);
    atomic_store_explicit(&s_connected_generation, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_waiting_for_connection, false,
                          memory_order_relaxed);
    s_verified_applied = false;
    /* An apply takes the transport over: any exported parameter set belongs to
     * an external owner that the new apply replaces, so the bridge must not
     * authorize the lamp against it afterwards. */
    mqtt_cfg_external_reset_locked();
    mqtt_cfg_unlock();
    mqtt_config_invalidate_verified();

    if (mqtt_app_is_connected())
    {
        mqtt_cfg_fail_off();
    }
    mqtt_app_deinit();

    mqtt_cfg_lock();
    s_verified_applied = false;

    status = mqtt_cfg_validate_fields(cfg);
    if (status != MQTT_CFG_OK)
    {
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return status;
    }

    if (cfg->auth_mode == MQTT_CFG_AUTH_ACCESS_TOKEN)
    {
        if (device_identity_token(&access_token) != DEVICE_IDENTITY_OK ||
            access_token == NULL || access_token[0] == '\0')
        {
            mqtt_cfg_unlock();
            mqtt_cfg_fail_off();
            return MQTT_CFG_ERR_APPLY;
        }
    }
    int written = snprintf(address, sizeof(address), MQTT_CFG_ADDRESS_FMT,
                           cfg->hostname, (unsigned)cfg->port);
    if (written < 0 || (size_t)written >= sizeof(address))
    {
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return MQTT_CFG_ERR_APPLY;
    }

    verified.address = address;
    verified.client_id = cfg->client_id;
    verified.username = cfg->auth_mode == MQTT_CFG_AUTH_ACCESS_TOKEN
                            ? access_token
                            : (cfg->auth_mode == MQTT_CFG_AUTH_NONE ? "" : NULL);
    verified.password = cfg->auth_mode == MQTT_CFG_AUTH_ACCESS_TOKEN ||
                                 cfg->auth_mode == MQTT_CFG_AUTH_NONE
                             ? ""
                             : NULL;
    verified.ca_path = cfg->ca_path;
    verified.client_cert_path = cfg->auth_mode == MQTT_CFG_AUTH_MTLS
                                    ? cfg->client_cert_path
                                    : NULL;
    verified.client_key_path = cfg->auth_mode == MQTT_CFG_AUTH_MTLS
                                   ? cfg->client_key_path
                                   : NULL;

    apply_status = mqtt_config_apply_verified(&verified);
    if (apply_status != MQTT_VERIFIED_CONFIG_OK)
    {
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        if (apply_status == MQTT_VERIFIED_CONFIG_CA_ERROR)
            return MQTT_CFG_ERR_CA_PATH;
        if (apply_status == MQTT_VERIFIED_CONFIG_CLIENT_CERT_ERROR)
            return MQTT_CFG_ERR_CERT_PATH;
        return MQTT_CFG_ERR_APPLY;
    }

    s_verified_applied = true;
    mqtt_cfg_unlock();

    osal_log_info("mqtt_cfg: verified transport configured: %s client_id=%s",
              address, cfg->client_id);
    return MQTT_CFG_OK;
}

mqtt_cfg_status_t mqtt_cfg_load_and_apply(void)
{
    mqtt_cfg_t cfg;
    mqtt_cfg_status_t status = mqtt_cfg_load(&cfg);

    if (status != MQTT_CFG_OK)
    {
        return status;
    }
    return mqtt_cfg_apply(&cfg);
}

mqtt_cfg_status_t mqtt_cfg_get_server_url(char *out, size_t out_size)
{
    char verified_url[MQTT_CONFIG_STR_SIZE];
    size_t url_len;

    if (out == NULL || out_size == 0u) {
        return MQTT_CFG_ERR_INVALID_ARGUMENT;
    }
    mqtt_cfg_lock();
    if (!s_verified_applied) {
        mqtt_cfg_unlock();
        out[0] = '\0';
        return MQTT_CFG_ERR_NOT_APPLIED;
    }
    if (!mqtt_config_get_verified_server_url(verified_url,
                                             sizeof(verified_url)))
    {
        mqtt_cfg_unlock();
        out[0] = '\0';
        return MQTT_CFG_ERR_NOT_APPLIED;
    }
    mqtt_cfg_unlock();
    url_len = strlen(verified_url);
    if (url_len >= out_size) {
        out[0] = '\0';
        return MQTT_CFG_ERR_BOUNDS;
    }
    memcpy(out, verified_url, url_len + 1u);
    return MQTT_CFG_OK;
}

/* --------------------------------------------------------------------- */
/* External verified-session bridge (D8)                                  */
/* --------------------------------------------------------------------- */

/** @brief Format the verified endpoint of an accepted configuration. */
static mqtt_cfg_status_t
mqtt_cfg_format_endpoint(const mqtt_cfg_t *cfg, char *out, size_t out_size)
{
    int written = snprintf(out, out_size, MQTT_CFG_ADDRESS_FMT, cfg->hostname,
                           (unsigned)cfg->port);

    if (written < 0 || (size_t)written >= out_size)
    {
        out[0] = '\0';
        return MQTT_CFG_ERR_BOUNDS;
    }
    return MQTT_CFG_OK;
}

/** @brief Clear the exported parameter set (a failed export left none). */
static void mqtt_cfg_external_reset_locked(void)
{
    memset(&s_external_params, 0, sizeof(s_external_params));
    s_external_exported = false;
}

/**
 * @brief Do the applied transport values match the exported parameter set?
 *
 * Runs under the module lock and adds the endpoint/path identity to the
 * verified-snapshot check: mqtt_config_verified_is_current() alone would
 * accept a verified snapshot of a *different* document (another product's
 * apply, or a document changed between export and session start), and that
 * session must never authorize the lamp.  A path the document does not carry
 * must be absent from the transport, so a leftover identity from an earlier
 * session is a mismatch too.
 */
static bool mqtt_cfg_external_transport_matches_locked(void)
{
    mqtt_cert_source_t source = MQTT_CERT_SOURCE_NONE;
    const char *value = NULL;
    const char *address;

    if (!mqtt_cfg_applied_transport_matches())
    {
        return false;
    }

    address = mqtt_config_get_string(MQTT_CONFIG_VALUE_ADDRESS);
    if (address == NULL ||
        strcmp(address, s_external_params.endpoint) != 0)
    {
        return false;
    }

    if (!mqtt_config_get_cert_source(&source, &value,
                                     MQTT_CONFIG_VALUE_CERT))
    {
        return false;
    }
    if (source != MQTT_CERT_SOURCE_FILE_PATH || value == NULL ||
        strcmp(value, s_external_params.ca_path) != 0)
    {
        return false;
    }

    const mqtt_config_value_t keys[] = { MQTT_CONFIG_VALUE_CLIENT_CERT,
                                         MQTT_CONFIG_VALUE_CLIENT_KEY };
    const char *const expected[] = { s_external_params.client_cert_path,
                                     s_external_params.client_key_path };

    for (size_t i = 0u; i < sizeof(keys) / sizeof(keys[0]); ++i)
    {
        source = MQTT_CERT_SOURCE_NONE;
        value = NULL;
        if (!mqtt_config_get_cert_source(&source, &value, keys[i]))
        {
            return false;
        }
        if (expected[i][0] == '\0')
        {
            /* The document carries no client material: a leftover mTLS
             * identity from an earlier session is not this configuration. */
            if (source != MQTT_CERT_SOURCE_NONE ||
                (value != NULL && value[0] != '\0'))
            {
                return false;
            }
            continue;
        }
        if (source != MQTT_CERT_SOURCE_FILE_PATH || value == NULL ||
            strcmp(value, expected[i]) != 0)
        {
            return false;
        }
    }

    return true;
}

mqtt_cfg_status_t
mqtt_cfg_get_integration_params(mqtt_cfg_integration_params_t *out)
{
    mqtt_cfg_t parsed;
    mqtt_cfg_integration_params_t exported;
    mqtt_cfg_status_t status;

    if (out == NULL)
    {
        /* Same fail-off rule as mqtt_cfg_load(NULL): a rejected export is a
         * failure like any other and must not leave a release path open. */
        mqtt_cfg_lock();
        mqtt_cfg_external_reset_locked();
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return MQTT_CFG_ERR_INVALID_ARGUMENT;
    }

    memset(&exported, 0, sizeof(exported));

    /* Exactly the validators mqtt_cfg_load() runs: schema v1, strict member
     * set, DNS hostname, port range, mqtts only, skip_verify rejected, every
     * certificate path under /cert. */
    status = mqtt_cfg_load_document(&parsed);
    if (status == MQTT_CFG_OK)
    {
        status = mqtt_cfg_format_endpoint(&parsed, exported.endpoint,
                                          sizeof(exported.endpoint));
    }
    if (status != MQTT_CFG_OK)
    {
        mqtt_cfg_lock();
        mqtt_cfg_external_reset_locked();
        mqtt_cfg_unlock();
        mqtt_cfg_fail_off();
        return status;
    }

    memcpy(exported.ca_path, parsed.ca_path, sizeof(exported.ca_path));
    memcpy(exported.client_cert_path, parsed.client_cert_path,
           sizeof(exported.client_cert_path));
    memcpy(exported.client_key_path, parsed.client_key_path,
           sizeof(exported.client_key_path));

    mqtt_cfg_lock();
    s_external_params = exported;
    s_external_exported = true;
    mqtt_cfg_unlock();

    *out = exported;

    /* Log the export without any certificate content: the endpoint and the
     * logical /cert paths are configuration, not secret. */
    osal_log_info("mqtt_cfg: integration parameters exported: %s ca=%s",
                  exported.endpoint, exported.ca_path);
    return MQTT_CFG_OK;
}

mqtt_cfg_status_t mqtt_cfg_release_for_external_session(void)
{
    char endpoint[MQTT_CFG_ENDPOINT_MAX_LEN + 1u];
    lamp_status_t lamp_status = LAMP_OK;
    bool release = false;
    bool exported;

    /* All three conditions are checked under the module lock, so a concurrent
     * export cannot replace the evidence mid-check and the barrier release
     * forms one critical section with the state that justifies it (the same
     * structure as the release inside mqtt_cfg_connect()).  Nothing here
     * blocks and no called function takes this lock, so no deadlock can form
     * with the transport thread. */
    mqtt_cfg_lock();
    exported = s_external_exported;
    if (exported && mqtt_app_is_connected() &&
        mqtt_cfg_external_transport_matches_locked())
    {
        memcpy(endpoint, s_external_params.endpoint, sizeof(endpoint));
        release = true;
    }

    if (release)
    {
        /* The single re-enable transition of the external-session profile:
         * exported parameters + connected session + verified snapshot running
         * exactly those parameters.  Performed under the lock, like the
         * release in mqtt_cfg_connect(); the lamp release is a fast,
         * non-blocking call. */
        lamp_status = lamp_control_release_fail_off();
    }
    mqtt_cfg_unlock();

    if (release)
    {
        if (lamp_status != LAMP_OK)
        {
            osal_log_error("mqtt_cfg: external fail-off release failed: %d",
                           (int)lamp_status);
            return MQTT_CFG_ERR_APPLY;
        }
        osal_log_info("mqtt_cfg: fail-off released for external verified "
                      "session (%s)",
                      endpoint);
        return MQTT_CFG_OK;
    }

    /* Doubt is resolved as "keep the lamp off" and names the missing
     * precondition; nothing is released on partial evidence. */
    osal_log_warning("mqtt_cfg: external fail-off release refused "
                     "(exported=%d connected=%d verified=%d)",
                     exported ? 1 : 0, mqtt_app_is_connected() ? 1 : 0,
                     mqtt_cfg_applied_transport_matches() ? 1 : 0);
    return MQTT_CFG_ERR_NOT_APPLIED;
}

/* --------------------------------------------------------------------- */
/* Connect (verified TLS)                                                 */
/* --------------------------------------------------------------------- */

static void mqtt_cfg_on_connect(void)
{
    /* Only a connect event observed while this call owns the current apply
     * generation can release the barrier.  All fields are atomics: the
     * callback runs on the Mongoose poll thread while the connect poll loop
     * runs on the caller's thread, and publication uses release ordering
     * (finding 3). */
    if (atomic_load_explicit(&s_waiting_for_connection,
                             memory_order_acquire))
    {
        atomic_store_explicit(
            &s_connected_generation,
            atomic_load_explicit(&s_apply_generation,
                                 memory_order_acquire),
            memory_order_release);
    }
}

static void mqtt_cfg_on_disconnect(mqtt_disconnect_reason_t reason)
{
    /* Once a verified session has been established, every later transport
     * loss is a safety event.  In particular, do not allow an automatic
     * reconnect to release the lamp barrier: only a fresh successful
     * mqtt_cfg_connect() does that. */
    (void)reason;
    atomic_store_explicit(&s_waiting_for_connection, false,
                          memory_order_release);
    atomic_store_explicit(&s_connected_generation, 0u,
                          memory_order_release);
    mqtt_cfg_fail_off();
}

static void mqtt_cfg_on_connect_failure(mqtt_connect_failure_reason_t reason)
{
    /* Fail-off contract: a TLS/transport connection failure forces the
     * output inactive immediately, before the poll loop reports it. */
    atomic_store_explicit(&s_waiting_for_connection, false,
                          memory_order_release);
    atomic_store_explicit(&s_connected_generation, 0u,
                          memory_order_release);
    atomic_store_explicit(&s_connect_failed, true, memory_order_release);
    atomic_store_explicit(&s_auth_rejected,
                          reason == MQTT_CONNECT_FAILURE_REASON_AUTH_REJECTED,
                          memory_order_release);
    if (reason == MQTT_CONNECT_FAILURE_REASON_CONFIG_REJECTED)
    {
        /* The generic save/apply path was refused because the candidate did
         * not match the verified snapshot (finding 4).  The platform has
         * already left the transport disconnected; also close the product's
         * connect gate so the mutated state cannot be retried or re-enabled
         * without another validated apply. */
        mqtt_cfg_lock();
        s_verified_applied = false;
        mqtt_cfg_unlock();
    }
    mqtt_cfg_fail_off();
}

mqtt_cfg_status_t mqtt_cfg_connect(uint32_t timeout_ms)
{
    char address[MQTT_CONFIG_STR_SIZE];
    uint32_t waited = 0u;

    /* Only a fully applied verified configuration may start the transport.
     * The applied latch is owned by mqtt_cfg_apply() (set exclusively after
     * all setters and self-checks succeed, cleared before every apply and
     * on every failure).  The verified check and the values the transport
     * consumes are covered by the module lock (finding 2): apply() cannot
     * interleave between this check and the transport start, and the poll
     * loop re-checks under the same lock before accepting success. */
    mqtt_cfg_lock();
    if (!s_verified_applied)
    {
        osal_log_error("mqtt_cfg: connect rejected because verified apply latch is clear");
        /* No apply requested a wait: clear any leftover wait state so a
         * stale generation can never be published for this connect (the
         * timeout path below mirrors this). */
        atomic_store_explicit(&s_waiting_for_connection, false,
                              memory_order_release);
        mqtt_cfg_unlock();
        mqtt_app_deinit();
        mqtt_cfg_fail_off();
        return MQTT_CFG_ERR_NOT_APPLIED;
    }
    if (!mqtt_cfg_applied_transport_matches() ||
        !mqtt_config_get_verified_server_url(address, sizeof(address)))
    {
        osal_log_error("mqtt_cfg: applied transport snapshot mismatch");
        /* A mutation of any Mongoose value is treated exactly like a failed
         * configuration.  Close the gate so the changed state cannot be
         * retried without another validated apply. */
        s_verified_applied = false;
        atomic_store_explicit(&s_waiting_for_connection, false,
                              memory_order_release);
        mqtt_cfg_unlock();
        mqtt_app_deinit();
        mqtt_cfg_fail_off();
        return MQTT_CFG_ERR_NOT_APPLIED;
    }
    mqtt_cfg_unlock();

    /* Always discard a session that may have been started by another
     * consumer.  The current apply generation must receive a new connect
     * event; merely observing an old connected flag is insufficient.  The
     * teardown runs outside the lock: mqtt_app_deinit() blocks on the
     * transport thread, whose safety callbacks never take this lock. */
    mqtt_app_deinit();

    /* Establish the wait state and generation BEFORE the asynchronous
     * connect starts (finding 3): a connect or failure event published by
     * the transport thread after mqtt_app_init() is never lost. */
    mqtt_cfg_lock();
    atomic_store_explicit(&s_connect_failed, false, memory_order_relaxed);
    atomic_store_explicit(&s_auth_rejected, false, memory_order_relaxed);
    atomic_store_explicit(&s_connected_generation, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_waiting_for_connection, true,
                          memory_order_release);
    mqtt_cfg_unlock();

    mqtt_app_set_safety_callbacks(mqtt_cfg_on_connect,
                                  mqtt_cfg_on_disconnect,
                                  mqtt_cfg_on_connect_failure);
    mqtt_app_init();

    for (;;)
    {
        uint32_t apply_gen;
        uint32_t connected_gen;
        bool connect_failed;
        bool connected;
        bool matches;

        mqtt_cfg_lock();
        apply_gen = atomic_load_explicit(&s_apply_generation,
                                         memory_order_acquire);
        connected_gen = atomic_load_explicit(&s_connected_generation,
                                             memory_order_acquire);
        connect_failed = atomic_load_explicit(&s_connect_failed,
                                              memory_order_acquire);
        connected = connected_gen == apply_gen && mqtt_app_is_connected();
        matches = mqtt_cfg_applied_transport_matches();

        if (connected && s_verified_applied && matches)
        {
            atomic_store_explicit(&s_waiting_for_connection, false,
                                  memory_order_release);
            /* Re-enable contract (TASK-110): the lamp fail-off barrier is
             * released only here — after a valid configuration was applied
             * AND the verified TLS connection succeeded.  A Wi-Fi
             * connection alone, a rejected configuration or any failed
             * connect keeps the output latched off.
             *
             * The release is performed while still under the module lock so
             * the verified check, the transport-match re-check and the
             * barrier release form one atomic critical section: a concurrent
             * mqtt_config mutation cannot squeeze into that window and leave
             * the transport authorized against state that is no longer in
             * effect.  The release is a fast, non-blocking call, and the
             * transport callbacks never take this lock, so no deadlock can
             * form. */
            lamp_status_t ls = lamp_control_release_fail_off();
            mqtt_cfg_unlock();
            osal_log_info("mqtt_cfg: verified TLS connection established (%s)",
                          address);
            if (ls != LAMP_OK)
            {
                osal_log_error("mqtt_cfg: fail-off release failed: %d",
                               (int)ls);
            }
            return MQTT_CFG_OK;
        }
        if (connected && !(s_verified_applied && matches))
        {
            /* TOCTOU (finding 2): mqtt_config was mutated while the connect
             * was in flight, so the transport may have consumed unverified
             * values despite the successful entry check.  Refuse, close the
             * gate and fail off: the connection either uses the verified
             * snapshot or is refused with fail-off — never a spurious
             * success on mutated values. */
            s_verified_applied = false;
            atomic_store_explicit(&s_waiting_for_connection, false,
                                  memory_order_release);
            atomic_store_explicit(&s_connected_generation, 0u,
                                  memory_order_release);
            mqtt_cfg_unlock();
            mqtt_app_deinit();
            mqtt_cfg_fail_off();
            return MQTT_CFG_ERR_NOT_APPLIED;
        }
        if (connect_failed)
        {
            const bool auth_rejected = atomic_load_explicit(
                &s_auth_rejected, memory_order_acquire);
            mqtt_cfg_unlock();
            return auth_rejected ? MQTT_CFG_ERR_AUTH_REJECTED
                                 : MQTT_CFG_ERR_CONNECT;
        }
        if (timeout_ms == 0u || waited >= timeout_ms)
        {
            /* single immediate check, or the bounded wait expired */
            atomic_store_explicit(&s_waiting_for_connection, false,
                                  memory_order_release);
            atomic_store_explicit(&s_connected_generation, 0u,
                                  memory_order_release);
            mqtt_cfg_unlock();
            osal_log_error(
                "mqtt_cfg: verified TLS connection timed out after %u ms",
                (unsigned)timeout_ms);
            mqtt_cfg_fail_off();
            return MQTT_CFG_ERR_CONNECT;
        }

        uint32_t step = MQTT_CFG_CONNECT_POLL_MS;
        if ((timeout_ms - waited) < step)
        {
            step = timeout_ms - waited;
        }
        mqtt_cfg_unlock();
        (void)osal_task_delay_ms(step);
        waited += step;
    }
}
