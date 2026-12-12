/**
 * @file ha_broker_integration_test.c
 * @brief Product-level mTLS broker integration test of the Home Assistant
 *        profile (TASK-510, H5)
 *
 * Drives the product Home Assistant application (components/ha_application)
 * over the REAL platform integration (hq_homeassistant) and the REAL Mongoose
 * transport against a local TLS broker that demands a client certificate.
 *
 * The path under test is exactly the product one, with no shortcut:
 *
 *   1. `/config/mqtt.json` is loaded and validated by
 *      `mqtt_cfg_get_integration_params()` (TASK-504B), the product owner of
 *      the broker/TLS document.  That export is the only source of the
 *      endpoint and of the certificate paths: the test never hands the
 *      transport a path of its own, so a product path that supplied anything
 *      but the validated `/cert/...` values would fail here.
 *   2. those parameters are passed unchanged to `hq_integration_init()`, which
 *      applies them through `mqtt_config_apply_verified()` (verified TLS, no
 *      skip-verify, hostname verification) and owns the session.
 *   3. `ha_application_init()` is given the real `hq_integration_status` /
 *      `hq_integration_publish_state` operations and its command handler is
 *      registered with `hq_integration_on_command()` - the two calls
 *      `main/session_homeassistant.c` makes.
 *   4. once the integration reports `HQ_INTEGRATION_CONNECTION_READY` the test
 *      performs the TASK-506A release (`mqtt_cfg_release_for_external_session()`
 *      then `ha_application_on_connected()`), which is what the supervisor
 *      does on the READY edge, and asserts the barrier really was lifted.
 *
 * Assertions are product-specific and made on the wire by a second, verified
 * MQTT observer connection:
 *
 *   - an accepted `set_brightness` switches the lamp on and is answered on
 *     `.../cmd/set_brightness/res` with the applied values; the state document
 *     on `.../state` reports the same `light.on` / `light.brightness`,
 *   - an accepted `set_light` (`OFF`) is answered on `.../cmd/set_light/res`
 *     and the next state document reports the lamp off,
 *   - a rejected command (out-of-range brightness) is answered with
 *     `ok:false` on the correlated result topic and leaves the lamp untouched,
 *   - after the session is lost nothing is published on `.../state` at all,
 *     and a command that arrives then cannot energize the lamp,
 *   - the release is refused (§`test_release_requires_a_live_verified_session`)
 *     when the product never exported the parameters, and the product path
 *     leaves the transport on the verified snapshot of the exported endpoint
 *     with the exported `/cert` paths and no unverified-TLS fallback.
 *
 * What this suite deliberately does NOT cover
 * -------------------------------------------
 * The platform broker suites already assert the parts that belong to the
 * platform, and duplicating them here would only double the maintenance:
 *
 *   - `platform/hq_platform/tests/hq_homeassistant/ha_mtls_broker_test.c`
 *     (TASK-034): mutual-TLS handshake against a broker demanding a client
 *     certificate, the discovery bundle on the wire, the availability will on
 *     an unclean kill, and the unknown-CA / hostname-mismatch / plaintext-to-
 *     TLS rejections,
 *   - `ha_broker_test.c`: discovery and the plaintext command flow,
 *   - `ha_will_broker_test.c`: availability on a clean shutdown.
 *
 * Prerequisites (all operator-provided, nothing committed):
 *
 *   broker         a TLS MQTT listener that requires a client certificate and
 *                  serves the `server.crt` of the certificate set.  The exact
 *                  command is documented in docs/HA_MIGRATION_PLAN.md §7.7.
 *   certificates   `ca.crt`, `client.crt` and `client.key` of the certificate
 *                  set the broker serves, in the directory named by
 *                  HQ_HA_IT_CERT_DIR (or the HQ_HA_IT_CA / _CLIENT_CERT /
 *                  _CLIENT_KEY overrides).  Nothing is compiled in, so this
 *                  suite is not tied to one machine.  No key is ever printed,
 *                  logged or copied into the repository: the material is read
 *                  into the test's own LittleFS volume, exactly like the
 *                  device certificate store.
 *
 * Without a reachable broker or without the certificate set the binary prints
 * the reason and exits with #BROKER_SKIP_EXIT_CODE (77), which ctest maps to
 * SKIPPED (`SKIP_RETURN_CODE 77`); an unavailable environment is therefore
 * never reported as a pass.
 *
 * Usage:
 *   cmake -S tests/ha_application -B <build-dir>
 *   cmake --build <build-dir>
 *   ctest --test-dir <build-dir> -R ha_broker_integration_tests --output-on-failure
 *   # or run the binary directly (it prints the reason when it skips):
 *   <build-dir>/ha_broker_integration_tests
 */

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "ha_application.h"
#include "hal_types.h"
#include "hq_integration.h"
#include "lamp_control.h"
#include "mongoose.h"
#include "mongoose_process.h"
#include "mqtt_app.h"
#include "mqtt_cfg.h"
#include "mqtt_config.h"
#include "osal_dir.h"
#include "osal_file.h"
#include "osal_mount.h"
#include "osal_task.h"
#include "unity.h"

#ifdef ESP_PLATFORM
#error "ha_broker_integration_test.c targets POSIX only"
#endif

/* --------------------------------------------------------------------- */
/* Harness contract                                                      */
/* --------------------------------------------------------------------- */

/** @brief Exit code ctest maps to SKIPPED (no broker / no certificates). */
#define BROKER_SKIP_EXIT_CODE 77

/** @brief Compiled in operator certificate directory (see the CMake cache). */
#ifndef HA_IT_CERT_DIR
#define HA_IT_CERT_DIR ""
#endif

/** @brief Broker endpoint of the local mTLS listener. */
#define DEFAULT_BROKER_ENDPOINT "mqtts://localhost:8886"

/** @brief One PEM of the test set (the transport bound is 5120 bytes). */
#define TEST_PEM_MAX 5120

/** @brief LittleFS volume holding /config and /cert, like the device. */
#define FS_IMAGE_PATH "/tmp/ha_broker_integration_test.img"
#define FS_BLOCK_SIZE 4096U
#define FS_BLOCK_COUNT 256U

/** @brief Logical device paths of the certificate store. */
#define CERT_CA_PATH "/cert/ca.crt"
#define CERT_CLIENT_CERT_PATH "/cert/client.crt"
#define CERT_CLIENT_KEY_PATH "/cert/client.key"

/** @brief Device identity of the profile (the `device.json` integration id). */
#define DEVICE_ID "halamp-it"

/** @brief Topic namespace of the platform contract for #DEVICE_ID. */
#define STATE_TOPIC "hq/v1/default/" DEVICE_ID "/state"
#define CMD_LIGHT_TOPIC "hq/v1/default/" DEVICE_ID "/cmd/set_light"
#define CMD_LIGHT_RES_TOPIC "hq/v1/default/" DEVICE_ID "/cmd/set_light/res"
#define CMD_BRIGHTNESS_TOPIC \
    "hq/v1/default/" DEVICE_ID "/cmd/set_brightness"
#define CMD_BRIGHTNESS_RES_TOPIC \
    "hq/v1/default/" DEVICE_ID "/cmd/set_brightness/res"

/** @brief Observer subscription: everything, so no product topic is missed. */
#define OBSERVER_FILTER "#"
#define OBSERVER_CLIENT_ID "hq-ha-it-observer"

#define WAIT_STEP_MS 25U
#define WAIT_TOTAL_MS 20000U

/** @brief Enough for the discovery bundle, the state and the answers. */
#define OBSERVER_MAX_MESSAGES 96
#define RECORD_TOPIC_MAX 192
#define RECORD_PAYLOAD_MAX 1536

/* --------------------------------------------------------------------- */
/* Operator inputs (environment, never compiled-in secrets)              */
/* --------------------------------------------------------------------- */

/** @brief Operator certificate directory of the run. */
static const char *cert_dir(void)
{
    const char *value = getenv("HQ_HA_IT_CERT_DIR");

    return (value != NULL && value[0] != '\0') ? value : HA_IT_CERT_DIR;
}

/**
 * @brief Resolve the path of one operator PEM of the certificate set.
 *
 * @p env overrides the directory for one file, so an operator can point the
 * suite at another set without rebuilding it.
 */
static void operator_pem(const char *env, const char *name, char *out,
                         size_t out_size)
{
    const char *override = getenv(env);

    if (override != NULL && override[0] != '\0')
    {
        (void)snprintf(out, out_size, "%s", override);
        return;
    }
    (void)snprintf(out, out_size, "%s/%s", cert_dir(), name);
}

/** @brief Broker endpoint of the run (HQ_HA_IT_BROKER_URL overrides). */
static const char *broker_endpoint(void)
{
    const char *value = getenv("HQ_HA_IT_BROKER_URL");

    return (value != NULL && value[0] != '\0') ? value : DEFAULT_BROKER_ENDPOINT;
}

/** @brief Read one operator PEM; nothing is ever printed or logged. */
static bool read_pem(const char *path, char *buffer, size_t size)
{
    size_t length;
    FILE *fp;

    if (path == NULL || buffer == NULL || size < 2u)
    {
        return false;
    }
    fp = fopen(path, "rb");
    if (fp == NULL)
    {
        return false;
    }
    length = fread(buffer, 1u, size - 1u, fp);
    (void)fclose(fp);
    if (length == 0u)
    {
        return false;
    }
    buffer[length] = '\0';
    return true;
}

/* --------------------------------------------------------------------- */
/* Device certificate store (a LittleFS volume, like the device)         */
/* --------------------------------------------------------------------- */

static bool write_fs_file(const char *path, const char *data, size_t length)
{
    osal_file_id_t fd = osal_open_create(
        path, (osal_file_flag_t)(OSAL_FILE_FLAG_CREATE |
                                 OSAL_FILE_FLAG_TRUNCATE),
        OSAL_WRITE_ONLY);
    bool ok;

    if (fd < 0)
    {
        return false;
    }
    ok = (length == 0u) || (osal_write(fd, data, length) == (int32_t)length);
    (void)osal_close(fd);
    return ok;
}

/** @brief Provision one operator PEM into the logical @p logical_path. */
static bool provision_cert(const char *host_path, const char *logical_path)
{
    char pem[TEST_PEM_MAX];

    if (!read_pem(host_path, pem, sizeof(pem)))
    {
        return false;
    }
    return write_fs_file(logical_path, pem, strlen(pem));
}

static void fs_teardown(void)
{
    (void)osal_unmount("/");
    (void)osal_rmfs(FS_IMAGE_PATH);
}

/**
 * @brief Create the device volume: /config, /cert and the mTLS identity.
 *
 * The certificate bytes travel from the operator paths into the volume only;
 * the product code reads them through the same logical `/cert/...` paths the
 * device uses, so the verified apply resolves them exactly like on the target.
 */
static bool fs_setup(void)
{
    char ca[512];
    char cert[512];
    char key[512];
    int32_t rc;

    fs_teardown();

    rc = osal_initfs(NULL, FS_IMAGE_PATH, "/", FS_BLOCK_SIZE, FS_BLOCK_COUNT);
    if (rc != OSAL_SUCCESS)
    {
        return false;
    }
    rc = osal_mkfs(NULL, FS_IMAGE_PATH, "/", FS_BLOCK_SIZE, FS_BLOCK_COUNT);
    if (rc != OSAL_SUCCESS)
    {
        return false;
    }
    rc = osal_mount(FS_IMAGE_PATH, "/");
    if (rc != OSAL_SUCCESS)
    {
        return false;
    }
    if (osal_mkdir("/config") != OSAL_SUCCESS ||
        osal_mkdir("/cert") != OSAL_SUCCESS)
    {
        return false;
    }

    operator_pem("HQ_HA_IT_CA", "ca.crt", ca, sizeof(ca));
    operator_pem("HQ_HA_IT_CLIENT_CERT", "client.crt", cert, sizeof(cert));
    operator_pem("HQ_HA_IT_CLIENT_KEY", "client.key", key, sizeof(key));

    return provision_cert(ca, CERT_CA_PATH) &&
           provision_cert(cert, CERT_CLIENT_CERT_PATH) &&
           provision_cert(key, CERT_CLIENT_KEY_PATH);
}

/* --------------------------------------------------------------------- */
/* Broker document (/config/mqtt.json)                                   */
/* --------------------------------------------------------------------- */

/** @brief Write a v1 broker document; @p mandatory members are the product's. */
static bool write_broker_doc(const char *hostname, unsigned port,
                             const char *tls_mode, bool skip_verify,
                             const char *ca_path, const char *client_cert,
                             const char *client_key, const char *auth_mode)
{
    char doc[1024];

    (void)snprintf(doc, sizeof(doc),
                   "{\"schema_version\":1,\"hostname\":\"%s\",\"port\":%u,"
                   "\"tls_mode\":\"%s\",\"ca_path\":\"%s\","
                   "\"client_cert_path\":\"%s\",\"client_key_path\":\"%s\","
                   "\"client_id\":\"%s\",\"auth_mode\":\"%s\","
                   "\"skip_verify\":%s}",
                   hostname, port, tls_mode, ca_path, client_cert, client_key,
                   DEVICE_ID, auth_mode, skip_verify ? "true" : "false");
    return write_fs_file(MQTT_CFG_FILE_PATH, doc, strlen(doc));
}

/** @brief Write the validated product document for @p endpoint. */
static bool write_product_doc_for(const char *endpoint)
{
    struct mg_str host = mg_url_host(endpoint);
    char hostname[MQTT_CFG_HOSTNAME_MAX_LEN + 1u];

    /* mg_url_host() points into the endpoint and is not NUL-terminated. */
    if (host.len == 0u || host.len > MQTT_CFG_HOSTNAME_MAX_LEN)
    {
        return false;
    }
    memcpy(hostname, host.buf, host.len);
    hostname[host.len] = '\0';

    return write_broker_doc(hostname, (unsigned)mg_url_port(endpoint), "mqtts",
                            false, CERT_CA_PATH, CERT_CLIENT_CERT_PATH,
                            CERT_CLIENT_KEY_PATH, "mtls");
}

/* --------------------------------------------------------------------- */
/* Observer: a verified-TLS MQTT subscriber on its own poll thread       */
/* --------------------------------------------------------------------- */

/*
 * The observer is the "Home Assistant side" of the wire: a second mTLS client
 * of the same broker that records every publication of the device and
 * publishes the commands the entity templates would send.  It verifies the
 * broker exactly like the product does (the same CA, the same client
 * identity, the hostname of the endpoint) and never skips verification.
 *
 * It owns its own mg_mgr and is the only thread that touches it.  The test
 * thread reads the records and hands publish requests over with mg_wakeup(),
 * the wake-up channel the platform's HA broker suites already use - but unlike
 * them this harness makes the hand-off a real synchronization: the command
 * buffer is guarded by a mutex, the flags are C11 atomics and the record count
 * is published with a release store, so no field is shared through `volatile`.
 */

typedef struct observer_record {
    char topic[RECORD_TOPIC_MAX];
    char payload[RECORD_PAYLOAD_MAX];
} observer_record_t;

static struct {
    struct mg_mgr mgr;
    struct mg_connection *nc;
    struct mg_connection *wake;
    pthread_t thread;
    bool running;
    atomic_bool ready;
    atomic_bool stop;
    atomic_bool connected;
    atomic_bool subscribed;
    /* Command hand-off from the test thread to the poll thread.  Topic and
     * payload are written and read under this lock; the two counters are only
     * touched under it as well, so the pair of them is the whole protocol. */
    pthread_mutex_t publish_lock;
    unsigned publish_requests;
    unsigned publish_done;
    char publish_topic[RECORD_TOPIC_MAX];
    char publish_payload[RECORD_PAYLOAD_MAX];
    /* Records are append-only: the poll thread fills a record and only then
     * publishes the new count (release store), the test thread reads the count
     * (acquire load) before touching the records it covers. */
    observer_record_t records[OBSERVER_MAX_MESSAGES];
    atomic_int record_count;
} s_obs;

static char s_obs_ca[TEST_PEM_MAX];
static char s_obs_client_cert[TEST_PEM_MAX];
static char s_obs_client_key[TEST_PEM_MAX];

/**
 * @brief Install the verified TLS policy of the observer.
 *
 * The same policy the product's verified apply installs: the operator CA as
 * the trust anchor, the mTLS identity the broker demands, the endpoint
 * hostname as the verification target and no skip-verification flag (the
 * struct is zeroed, so `skip_verification` stays 0).
 */
static void observer_apply_tls(struct mg_connection *nc)
{
    struct mg_tls_opts tls;

    memset(&tls, 0, sizeof(tls));
    tls.ca = mg_str(s_obs_ca);
    tls.cert = mg_str(s_obs_client_cert);
    tls.key = mg_str(s_obs_client_key);
    tls.name = mg_url_host(broker_endpoint());
    mg_tls_init(nc, &tls);
}

static void observer_record(const struct mg_mqtt_message *mm)
{
    const int index = atomic_load_explicit(&s_obs.record_count,
                                           memory_order_relaxed);

    if (index < OBSERVER_MAX_MESSAGES)
    {
        observer_record_t *record = &s_obs.records[index];
        size_t topic_len = mm->topic.len < RECORD_TOPIC_MAX - 1u
                               ? mm->topic.len
                               : RECORD_TOPIC_MAX - 1u;
        size_t payload_len = mm->data.len < RECORD_PAYLOAD_MAX - 1u
                                 ? mm->data.len
                                 : RECORD_PAYLOAD_MAX - 1u;

        memcpy(record->topic, mm->topic.buf, topic_len);
        record->topic[topic_len] = '\0';
        memcpy(record->payload, mm->data.buf, payload_len);
        record->payload[payload_len] = '\0';
    }
    /* Release store: a reader that sees the new count also sees the record. */
    atomic_store_explicit(&s_obs.record_count, index + 1,
                          memory_order_release);
}

static void observer_ev_handler(struct mg_connection *nc, int ev, void *ev_data)
{
    switch (ev)
    {
    case MG_EV_CONNECT:
        observer_apply_tls(nc);
        break;

    case MG_EV_MQTT_OPEN: {
        const int *connack = (const int *)ev_data;
        if (connack != NULL && *connack == 0)
        {
            atomic_store_explicit(&s_obs.connected, true,
                                  memory_order_release);
        }
        break;
    }

    case MG_EV_MQTT_CMD: {
        const struct mg_mqtt_message *mm =
            (const struct mg_mqtt_message *)ev_data;
        if (mm->cmd == MQTT_CMD_SUBACK)
        {
            atomic_store_explicit(&s_obs.subscribed, true,
                                  memory_order_release);
        }
        break;
    }

    case MG_EV_MQTT_MSG:
        observer_record((const struct mg_mqtt_message *)ev_data);
        break;

    case MG_EV_CLOSE:
        atomic_store_explicit(&s_obs.connected, false,
                              memory_order_release);
        break;

    default:
        break;
    }
}

static void *observer_run(void *arg)
{
    (void)arg;

    /* The wake-up connection is this thread's control channel: mg_wakeup()
     * on it is how the test thread hands work over to the poll thread. */
    s_obs.wake = mg_listen(&s_obs.mgr, "udp://127.0.0.1:0", NULL, NULL);
    atomic_store_explicit(&s_obs.ready, true, memory_order_release);
    if (s_obs.wake == NULL)
    {
        return NULL;
    }

    {
        struct mg_mqtt_opts opts;

        memset(&opts, 0, sizeof(opts));
        opts.client_id = mg_str(OBSERVER_CLIENT_ID);
        opts.clean = true;
        opts.keepalive = 30;
        opts.version = 4;
        s_obs.nc = mg_mqtt_connect(&s_obs.mgr, broker_endpoint(), &opts,
                                   observer_ev_handler, NULL);
    }

    while (!atomic_load_explicit(&s_obs.stop, memory_order_acquire))
    {
        if (atomic_load_explicit(&s_obs.connected, memory_order_acquire) &&
            !atomic_load_explicit(&s_obs.subscribed, memory_order_acquire))
        {
            struct mg_mqtt_opts opts;

            /* QoS 1: the broker queues the device's publications from the
             * moment it accepted the subscription, so no state document can
             * slip past an assertion. */
            memset(&opts, 0, sizeof(opts));
            opts.topic = mg_str(OBSERVER_FILTER);
            opts.qos = 1;
            opts.version = 4;
            (void)mg_mqtt_sub(s_obs.nc, &opts);
        }

        /* Take a pending command out of the hand-off buffer, publish it, and
         * only then acknowledge it, so the writer cannot reuse the buffer
         * before this thread is done with it. */
        {
            char topic[RECORD_TOPIC_MAX];
            char payload[RECORD_PAYLOAD_MAX];
            unsigned target = 0u;
            bool pending = false;

            (void)pthread_mutex_lock(&s_obs.publish_lock);
            target = s_obs.publish_requests;
            if (target != s_obs.publish_done)
            {
                pending = true;
                (void)snprintf(topic, sizeof(topic), "%s", s_obs.publish_topic);
                (void)snprintf(payload, sizeof(payload), "%s",
                               s_obs.publish_payload);
            }
            (void)pthread_mutex_unlock(&s_obs.publish_lock);

            if (pending)
            {
                struct mg_mqtt_opts opts;

                memset(&opts, 0, sizeof(opts));
                opts.topic = mg_str(topic);
                opts.message = mg_str(payload);
                opts.qos = 1;
                opts.version = 4;
                (void)mg_mqtt_pub(s_obs.nc, &opts);

                (void)pthread_mutex_lock(&s_obs.publish_lock);
                s_obs.publish_done = target;
                (void)pthread_mutex_unlock(&s_obs.publish_lock);
            }
        }

        (void)mg_mgr_poll(&s_obs.mgr, 10);
    }

    if (s_obs.nc != NULL)
    {
        (void)mg_mqtt_disconnect(s_obs.nc, NULL);
        mg_mgr_poll(&s_obs.mgr, 50);
    }
    mg_mgr_free(&s_obs.mgr);
    return NULL;
}

/**
 * @brief Start the single observer session of the run.
 *
 * The observer lives for the whole run: the cases only move their search mark,
 * so no case can be satisfied by a document an earlier one produced, and the
 * process-wide Mongoose state is initialized exactly once.
 */
static bool observer_start(void)
{
    if (s_obs.running)
    {
        return true;
    }

    memset(&s_obs, 0, sizeof(s_obs));
    memset(&s_obs.mgr, 0, sizeof(s_obs.mgr));
    mg_mgr_init(&s_obs.mgr);

    if (pthread_mutex_init(&s_obs.publish_lock, NULL) != 0)
    {
        mg_mgr_free(&s_obs.mgr);
        return false;
    }

    if (pthread_create(&s_obs.thread, NULL, observer_run, NULL) != 0)
    {
        (void)pthread_mutex_destroy(&s_obs.publish_lock);
        mg_mgr_free(&s_obs.mgr);
        return false;
    }
    s_obs.running = true;

    while (!atomic_load_explicit(&s_obs.ready, memory_order_acquire))
    {
        (void)osal_task_delay_ms(1u);
    }
    return s_obs.wake != NULL;
}

static void observer_stop(void)
{
    if (!s_obs.running)
    {
        return;
    }
    atomic_store_explicit(&s_obs.stop, true, memory_order_release);
    (void)pthread_join(s_obs.thread, NULL);
    s_obs.running = false;
    s_obs.nc = NULL;
    s_obs.wake = NULL;
    (void)pthread_mutex_destroy(&s_obs.publish_lock);
}

/** @brief Has the observer both connected and subscribed? */
static bool observer_ready(void)
{
    return atomic_load_explicit(&s_obs.connected, memory_order_acquire) &&
           atomic_load_explicit(&s_obs.subscribed, memory_order_acquire);
}

/** @brief Wait until the observer's subscription is in place. */
static bool observer_wait_ready(void)
{
    uint32_t waited = 0u;

    while (waited < WAIT_TOTAL_MS && !observer_ready())
    {
        (void)osal_task_delay_ms(WAIT_STEP_MS);
        waited += WAIT_STEP_MS;
    }
    return observer_ready();
}

/** @brief Publish a command as the Home Assistant entity templates would. */
static bool observer_publish(const char *topic, const char *payload)
{
    uint32_t waited = 0u;

    (void)pthread_mutex_lock(&s_obs.publish_lock);
    (void)snprintf(s_obs.publish_topic, sizeof(s_obs.publish_topic), "%s",
                   topic);
    (void)snprintf(s_obs.publish_payload, sizeof(s_obs.publish_payload), "%s",
                   payload);
    s_obs.publish_requests++;
    (void)pthread_mutex_unlock(&s_obs.publish_lock);

    (void)mg_wakeup(&s_obs.mgr, s_obs.wake->id, NULL, 0);

    while (waited < WAIT_TOTAL_MS)
    {
        bool done;

        (void)pthread_mutex_lock(&s_obs.publish_lock);
        done = (s_obs.publish_done == s_obs.publish_requests);
        (void)pthread_mutex_unlock(&s_obs.publish_lock);
        if (done)
        {
            return true;
        }
        (void)osal_task_delay_ms(WAIT_STEP_MS);
        waited += WAIT_STEP_MS;
    }
    return false;
}

/** @brief Record count at the start of a case (records are append-only). */
static int observer_mark(void)
{
    return atomic_load_explicit(&s_obs.record_count, memory_order_acquire);
}

/** @brief Records visible to the reader, capped at the buffer size. */
static int observer_count(void)
{
    const int count =
        atomic_load_explicit(&s_obs.record_count, memory_order_acquire);

    return count < OBSERVER_MAX_MESSAGES ? count : OBSERVER_MAX_MESSAGES;
}

/**
 * @brief Wait for the first record at or after @p from matching topic/payload.
 *
 * @return the record index, or -1 on timeout.  @p payload_part may be NULL,
 *         and the out buffers are optional.
 */
static int observer_wait(int from, const char *topic,
                         const char *payload_part, char *out_payload,
                         size_t out_size, uint32_t timeout_ms)
{
    uint32_t waited = 0u;
    int found = -1;

    for (;;)
    {
        const int count = observer_count();

        for (int index = from; index < count; ++index)
        {
            const bool topic_ok =
                (topic == NULL) ||
                (strcmp(s_obs.records[index].topic, topic) == 0);
            const bool payload_ok =
                (payload_part == NULL) ||
                (strstr(s_obs.records[index].payload, payload_part) != NULL);

            if (topic_ok && payload_ok)
            {
                found = index;
                break;
            }
        }
        if (found >= 0 || waited >= timeout_ms)
        {
            break;
        }
        (void)osal_task_delay_ms(WAIT_STEP_MS);
        waited += WAIT_STEP_MS;
    }

    if (found >= 0 && out_payload != NULL && out_size > 0u)
    {
        (void)snprintf(out_payload, out_size, "%s",
                       s_obs.records[found].payload);
    }
    return found;
}

/** @brief Number of records at or after @p from on @p topic. */
static int observer_count_topic(int from, const char *topic)
{
    const int count = observer_count();
    int matches = 0;

    for (int index = from; index < count; ++index)
    {
        if (strcmp(s_obs.records[index].topic, topic) == 0)
        {
            ++matches;
        }
    }
    return matches;
}

/* --------------------------------------------------------------------- */
/* The product session under test                                        */
/* --------------------------------------------------------------------- */

/*
 * These helpers reproduce the two product files the HA profile is built from:
 * `main/session_homeassistant.c` (export -> integration init -> application
 * init -> command registration -> READY observation) and the TASK-506A
 * supervisor step (`release_fail_off_for_ready_session()` on the READY edge).
 * The lamp is the REAL `components/lamp_control` on the platform POSIX HAL
 * backend, so the fail-off barrier and the applied brightness the assertions
 * read are the production ones.
 */

static const ha_application_ops_t PRODUCT_OPS = {
    .publish_state = hq_integration_publish_state,
    .status = hq_integration_status,
};

static mqtt_cfg_integration_params_t s_params;
static bool s_params_exported;
static bool s_integration_started;
static bool s_application_started;
static hq_integration_connection_t s_last_connection =
    HQ_INTEGRATION_CONNECTION_OFFLINE;

/** @brief Initialize the lamp output (the supervisor's first gate). */
static void lamp_start(void)
{
    lamp_control_config_t config;

    memset(&config, 0, sizeof(config));
    config.pin = (hal_pin_t)18u;
    config.channel_count = 1u;
    config.frequency_hz = 20000u;
    config.polarity = HAL_POLARITY_ACTIVE_HIGH;

    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_init(&config));
}

static void lamp_stop(void)
{
    (void)lamp_control_deinit();
}

/**
 * @brief Export the validated broker parameters (TASK-504B).
 *
 * This is the only source of the endpoint and the certificate paths of the
 * session: the product never applies a transport of its own.
 */
static mqtt_cfg_status_t device_export_params(void)
{
    const mqtt_cfg_status_t status = mqtt_cfg_get_integration_params(&s_params);

    s_params_exported = (status == MQTT_CFG_OK);
    return status;
}

/** @brief Assert the exported parameter set is the validated /cert one. */
static void assert_exported_params(void)
{
    TEST_ASSERT_TRUE_MESSAGE(s_params_exported, "parameters exported");
    TEST_ASSERT_EQUAL_STRING(broker_endpoint(), s_params.endpoint);
    TEST_ASSERT_EQUAL_STRING(CERT_CA_PATH, s_params.ca_path);
    TEST_ASSERT_EQUAL_STRING(CERT_CLIENT_CERT_PATH, s_params.client_cert_path);
    TEST_ASSERT_EQUAL_STRING(CERT_CLIENT_KEY_PATH, s_params.client_key_path);
}

/**
 * @brief Assert the applied transport is the verified snapshot of the export.
 *
 * Covers the R6 claim end-to-end on the product path: TLS on, skip-verify
 * off, a file-path CA under /cert, the mTLS identity at the exported paths and
 * the endpoint byte-equal to the exported one.  A product path that fell back
 * to an unverified transport would fail at the first assertion.
 */
static void assert_applied_verified_transport(void)
{
    mqtt_cert_source_t source = MQTT_CERT_SOURCE_NONE;
    const char *value = NULL;
    const char *address;
    bool flag = false;

    TEST_ASSERT_TRUE(mqtt_config_get_bool(&flag, MQTT_CONFIG_VALUE_SSL));
    TEST_ASSERT_TRUE_MESSAGE(flag, "TLS is on");
    TEST_ASSERT_TRUE(mqtt_config_get_bool(&flag, MQTT_CONFIG_VALUE_SKIP_VERIFY));
    TEST_ASSERT_FALSE_MESSAGE(flag, "no skip-verify fallback");

    address = mqtt_config_get_string(MQTT_CONFIG_VALUE_ADDRESS);
    TEST_ASSERT_NOT_NULL(address);
    TEST_ASSERT_EQUAL_STRING(s_params.endpoint, address);

    TEST_ASSERT_TRUE(mqtt_config_get_cert_source(&source, &value,
                                                 MQTT_CONFIG_VALUE_CERT));
    TEST_ASSERT_EQUAL(MQTT_CERT_SOURCE_FILE_PATH, source);
    TEST_ASSERT_EQUAL_STRING(s_params.ca_path, value);

    source = MQTT_CERT_SOURCE_NONE;
    value = NULL;
    TEST_ASSERT_TRUE(mqtt_config_get_cert_source(
        &source, &value, MQTT_CONFIG_VALUE_CLIENT_CERT));
    TEST_ASSERT_EQUAL(MQTT_CERT_SOURCE_FILE_PATH, source);
    TEST_ASSERT_EQUAL_STRING(s_params.client_cert_path, value);

    source = MQTT_CERT_SOURCE_NONE;
    value = NULL;
    TEST_ASSERT_TRUE(mqtt_config_get_cert_source(
        &source, &value, MQTT_CONFIG_VALUE_CLIENT_KEY));
    TEST_ASSERT_EQUAL(MQTT_CERT_SOURCE_FILE_PATH, source);
    TEST_ASSERT_EQUAL_STRING(s_params.client_key_path, value);

    /* The gate the verified apply registered is what makes every reconnect of
     * this session re-validate exactly these values. */
    TEST_ASSERT_TRUE_MESSAGE(mqtt_config_verified_is_current(),
                             "the session runs the verified snapshot");
}

/** @brief Has the integration reached READY? */
static bool device_ready(void)
{
    hq_integration_status_t status;

    memset(&status, 0, sizeof(status));
    if (hq_integration_status(&status) != HQ_INTEGRATION_OK)
    {
        return false;
    }
    return status.initialized &&
           (status.connection == HQ_INTEGRATION_CONNECTION_READY);
}

/** @brief Wait for READY (session up and discovery published). */
static bool device_wait_ready(uint32_t timeout_ms)
{
    uint32_t waited = 0u;

    while (waited < timeout_ms && !device_ready())
    {
        (void)osal_task_delay_ms(WAIT_STEP_MS);
        waited += WAIT_STEP_MS;
    }
    return device_ready();
}

/**
 * @brief Start the session the way `main/session_homeassistant.c` does.
 *
 * The exported parameters are handed to the integration unchanged; the
 * application gets the real contract functions.
 */
static void device_start(void)
{
    const hq_integration_config_t config = {
        .endpoint = s_params.endpoint,
        .integration_id = DEVICE_ID,
        .credential = NULL,
        .device_name = DEVICE_ID,
        .site_id = NULL,
        .keepalive_sec = 0u,
        .ca_path = s_params.ca_path,
        .client_cert_path = s_params.client_cert_path,
        .client_key_path = s_params.client_key_path,
    };
    ha_application_config_t app_config;

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_OK, hq_integration_init(&config));
    s_integration_started = true;

    memset(&app_config, 0, sizeof(app_config));
    app_config.ops = &PRODUCT_OPS;
    app_config.telemetry_period_ms = 0u;
    app_config.now_ms = NULL;
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_OK, ha_application_init(&app_config));
    s_application_started = true;

    /* HQ_INTEGRATION_ERR_TRANSPORT only means "the subscription is retried on
     * the next connection event", exactly as in session_homeassistant.c. */
    {
        const hq_integration_result_t status =
            hq_integration_on_command(ha_application_on_command, NULL);
        TEST_ASSERT_TRUE(status == HQ_INTEGRATION_OK ||
                         status == HQ_INTEGRATION_ERR_TRANSPORT);
    }

    TEST_ASSERT_TRUE_MESSAGE(device_wait_ready(WAIT_TOTAL_MS),
                             "the verified session reached READY");
}

/**
 * @brief The TASK-506A READY edge of the supervisor.
 *
 * `connect_verified_tls()` calls
 * `mqtt_cfg_release_for_external_session()` once the integration reports READY
 * and then makes the application live, which is exactly the pair below.  The
 * release result is returned unwrapped so a case can assert the refusal.
 */
static mqtt_cfg_status_t device_ready_edge(void)
{
    const mqtt_cfg_status_t release = mqtt_cfg_release_for_external_session();

    if (release == MQTT_CFG_OK)
    {
        ha_application_on_connected();
        /* session_poll() has observed this READY edge; a later loss is then a
         * transition the supervisor reacts to. */
        s_last_connection = HQ_INTEGRATION_CONNECTION_READY;
    }
    return release;
}

/**
 * @brief One supervisor iteration: observe the connection, then poll.
 *
 * Mirrors `session_poll()` + `session_app_poll()`: the READY edge makes the
 * application live (it publishes the connect document) and losing READY after
 * it forces the output inactive.  Nothing here releases the barrier - only
 * #device_ready_edge() does, like the supervisor.
 */
static void device_poll_once(void)
{
    hq_integration_status_t status;
    hq_integration_connection_t connection = HQ_INTEGRATION_CONNECTION_OFFLINE;

    if (hq_integration_status(&status) == HQ_INTEGRATION_OK)
    {
        connection = status.connection;
    }

    if (connection == HQ_INTEGRATION_CONNECTION_READY)
    {
        if ((s_last_connection != HQ_INTEGRATION_CONNECTION_READY) &&
            s_application_started)
        {
            ha_application_on_connected();
        }
    }
    else if (s_last_connection == HQ_INTEGRATION_CONNECTION_READY)
    {
        if (s_application_started)
        {
            ha_application_on_disconnected();
        }
        else
        {
            (void)lamp_control_force_inactive();
        }
    }
    s_last_connection = connection;

    if (s_application_started)
    {
        ha_application_poll();
    }
}

/** @brief Run supervisor iterations for @p duration_ms. */
static void device_poll_for(uint32_t duration_ms)
{
    uint32_t waited = 0u;

    while (waited < duration_ms)
    {
        device_poll_once();
        (void)osal_task_delay_ms(WAIT_STEP_MS);
        waited += WAIT_STEP_MS;
    }
}

/**
 * @brief Lose the transport session while the application keeps running.
 *
 * This is the state the supervisor observes when the broker session ends: the
 * integration is gone (it publishes its own `offline` availability, which is
 * the platform contract) and the next #device_poll_once() sees a not-READY
 * integration and forces the output inactive.
 */
static void device_lose_session(void)
{
    if (!s_integration_started)
    {
        return;
    }
    hq_integration_deinit();
    s_integration_started = false;
}

/** @brief Tear the session down in the reverse order of construction. */
static void device_stop(void)
{
    if (s_application_started)
    {
        ha_application_deinit();
        s_application_started = false;
    }
    if (s_integration_started)
    {
        hq_integration_deinit();
        s_integration_started = false;
    }
    s_last_connection = HQ_INTEGRATION_CONNECTION_OFFLINE;
}

/** @brief Applied lamp state of the REAL lamp component. */
static lamp_applied_state_t lamp_applied(void)
{
    lamp_applied_state_t applied;

    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    return applied;
}


/* --------------------------------------------------------------------- */
/* Unity fixtures                                                         */
/* --------------------------------------------------------------------- */

void setUp(void)
{
    s_last_connection = HQ_INTEGRATION_CONNECTION_OFFLINE;
    /* The supervisor initializes the lamp before any gate; the output starts
     * inactive, which is the D5 baseline every case relies on. */
    lamp_start();
    /* The device's own broker document: the product export validates exactly
     * this file, so nothing hands the transport a value of the test's own. */
    TEST_ASSERT_TRUE(write_product_doc_for(broker_endpoint()));
}

void tearDown(void)
{
    device_stop();
    lamp_stop();
}

/* --------------------------------------------------------------------- */
/* Helpers                                                                */
/* --------------------------------------------------------------------- */

/** @brief Parse a payload; the caller deletes the document. */
static cJSON *document_of(const char *payload)
{
    cJSON *document = cJSON_Parse(payload);

    TEST_ASSERT_NOT_NULL_MESSAGE(document, payload);
    return document;
}

/** @brief Integer member of a parsed document. */
static int member_int(const cJSON *document, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(document, key);

    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsNumber(item), key);
    return item->valueint;
}

/** @brief Boolean member of a parsed document. */
static bool member_bool(const cJSON *document, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(document, key);

    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsBool(item), key);
    return cJSON_IsTrue(item);
}

/** @brief Switch the lamp on at @p brightness through `set_brightness`. */
static void apply_brightness(unsigned brightness)
{
    char payload[64];
    char answer[RECORD_PAYLOAD_MAX];
    const int mark = observer_mark();

    (void)snprintf(payload, sizeof(payload), "{\"brightness\": %u}",
                   brightness);
    TEST_ASSERT_TRUE_MESSAGE(observer_publish(CMD_BRIGHTNESS_TOPIC, payload),
                             "publish set_brightness");
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, CMD_BRIGHTNESS_RES_TOPIC, "\"ok\":true", answer,
                         sizeof(answer), WAIT_TOTAL_MS));
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

/**
 * The product session over verified mTLS and the READY-triggered fail-off
 * release of TASK-506A.
 */
static void test_verified_session_and_fail_off_release(void)
{
    char answer[RECORD_PAYLOAD_MAX];
    int mark;

    TEST_ASSERT_TRUE_MESSAGE(observer_wait_ready(),
                             "observer reached the mTLS broker");

    /* The product exports the validated parameters (TASK-504B); they are the
     * only source of the endpoint and the certificate paths of the session. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_export_params());
    assert_exported_params();

    /* The integration applies them and owns the session; the application gets
     * the real contract functions but stays silent, because the supervisor has
     * not made it live yet. */
    mark = observer_mark();
    device_start();
    assert_applied_verified_transport();

    TEST_ASSERT_FALSE_MESSAGE(lamp_applied().output_active,
                              "the output is dark before the release");
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        0, observer_count_topic(mark, STATE_TOPIC),
        "no state document before the supervisor makes the application live");

    /* The TASK-506A READY-triggered release of the fail-off barrier. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_ready_edge());
    TEST_ASSERT_TRUE(ha_application_is_connected());

    /* A later failed gate of the boot forces the output inactive again, which
     * latches the barrier.  A command the entity templates would send is now
     * delivered, refused and answered on the result topic: the lamp stays dark
     * until the session owner releases it (D8 - a command never does). */
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_force_inactive());
    {
        const int command_mark = observer_mark();

        TEST_ASSERT_TRUE(observer_publish(CMD_BRIGHTNESS_TOPIC,
                                          "{\"brightness\": 40}"));
        TEST_ASSERT_GREATER_OR_EQUAL(
            0, observer_wait(command_mark, CMD_BRIGHTNESS_RES_TOPIC,
                             "fail-off latched", answer, sizeof(answer),
                             WAIT_TOTAL_MS));
        TEST_ASSERT_FALSE(lamp_applied().output_active);
    }

    /* The release really lifts the barrier: the same command is accepted and
     * reaches the lamp. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_ready_edge());
    apply_brightness(40u);
    TEST_ASSERT_TRUE(lamp_applied().output_active);
    TEST_ASSERT_EQUAL_UINT8(40u, lamp_applied().brightness_percent);
    TEST_ASSERT_TRUE(ha_application_has_applied_command());

    device_stop();
}

/**
 * The READY-triggered release is refused when the product never exported the
 * broker parameters (D8 precondition 1): a session alone is not evidence
 * enough to energize the lamp.
 */
static void test_release_refused_without_export(void)
{
    const hq_integration_config_t session = {
        .endpoint = DEFAULT_BROKER_ENDPOINT,
        .integration_id = DEVICE_ID,
        .credential = NULL,
        .device_name = DEVICE_ID,
        .site_id = NULL,
        .keepalive_sec = 0u,
        .ca_path = CERT_CA_PATH,
        .client_cert_path = CERT_CLIENT_CERT_PATH,
        .client_key_path = CERT_CLIENT_KEY_PATH,
    };

    TEST_ASSERT_TRUE_MESSAGE(observer_wait_ready(), "observer is subscribed");

    /* The product never exports this boot: a rejected export clears any
     * previous one, which is the documented fail-off rule of TASK-504B.  The
     * document itself is valid (setUp() writes it), so only the missing export
     * can make the release refuse below. */
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_INVALID_ARGUMENT,
                          mqtt_cfg_get_integration_params(NULL));
    s_params_exported = false;

    TEST_ASSERT_EQUAL_STRING(DEFAULT_BROKER_ENDPOINT, broker_endpoint());
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_OK, hq_integration_init(&session));
    s_integration_started = true;

    TEST_ASSERT_TRUE_MESSAGE(device_wait_ready(WAIT_TOTAL_MS),
                             "the verified session reached READY");

    TEST_ASSERT_EQUAL_INT(MQTT_CFG_ERR_NOT_APPLIED,
                          mqtt_cfg_release_for_external_session());
    TEST_ASSERT_FALSE(lamp_applied().output_active);

    device_stop();
}

/**
 * Accepted and rejected lamp commands on the wire, with the correlated answer
 * on `.../cmd/<name>/res` and the resulting state document.
 */
static void test_lamp_commands_over_mtls(void)
{
    char answer[RECORD_PAYLOAD_MAX];
    char state[RECORD_PAYLOAD_MAX];
    const cJSON *light;
    cJSON *document;
    int mark;

    TEST_ASSERT_TRUE_MESSAGE(observer_wait_ready(), "observer is subscribed");

    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_export_params());
    device_start();
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_ready_edge());
    TEST_ASSERT_TRUE(ha_application_is_connected());

    /* Accepted set_brightness: the answer carries the applied values. */
    mark = observer_mark();
    TEST_ASSERT_TRUE_MESSAGE(observer_publish(CMD_BRIGHTNESS_TOPIC,
                                              "{\"brightness\": 55}"),
                             "publish set_brightness");
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, CMD_BRIGHTNESS_RES_TOPIC, "\"ok\":true", answer,
                         sizeof(answer), WAIT_TOTAL_MS));

    document = document_of(answer);
    TEST_ASSERT_TRUE(
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(document, "ok")));
    TEST_ASSERT_TRUE(member_bool(document, "on"));
    TEST_ASSERT_EQUAL_INT(55, member_int(document, "brightness"));
    TEST_ASSERT_EQUAL_INT(5500, member_int(document, "pwm_duty"));
    cJSON_Delete(document);

    /* A success is never reported before the hardware.  The channels are the
     * RGB ones the real lamp component scales the duty by: an RGB channel left
     * at the lamp_control_init() zero drives no duty at all, so an accepted
     * command has to name a level of its own (TASK-513 on-target finding). */
    TEST_ASSERT_TRUE(lamp_applied().output_active);
    TEST_ASSERT_EQUAL_UINT8(55u, lamp_applied().brightness_percent);
    TEST_ASSERT_EQUAL_UINT8(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                            lamp_applied().red);
    TEST_ASSERT_EQUAL_UINT8(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                            lamp_applied().green);
    TEST_ASSERT_EQUAL_UINT8(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                            lamp_applied().blue);

    /* The command answer runs on the transport thread and must not publish; the
     * document is owed to the supervisor's next poll. */
    device_poll_for(HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS + 250u);
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, STATE_TOPIC, "\"light\":{\"on\":true", state,
                         sizeof(state), WAIT_TOTAL_MS));
    document = document_of(state);
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    TEST_ASSERT_TRUE(cJSON_IsObject(light));
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(light, "on")));
    TEST_ASSERT_EQUAL_INT(
        55, member_int(light, "brightness"));
    TEST_ASSERT_EQUAL_INT(5500, member_int(document, "pwm_duty"));
    TEST_ASSERT_EQUAL_STRING(
        HA_APPLICATION_CONNECTION_STATE_ONLINE,
        cJSON_GetObjectItemCaseSensitive(document, "connection_state")
            ->valuestring);
    cJSON_Delete(document);

    /* Rejected set_brightness (outside the discovered range): answered with a
     * reason on the same correlated topic, the lamp keeps its state. */
    mark = observer_mark();
    TEST_ASSERT_TRUE(observer_publish(CMD_BRIGHTNESS_TOPIC,
                                      "{\"brightness\": 101}"));
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, CMD_BRIGHTNESS_RES_TOPIC, "\"ok\":false",
                         answer, sizeof(answer), WAIT_TOTAL_MS));
    document = document_of(answer);
    TEST_ASSERT_FALSE(
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(document, "ok")));
    TEST_ASSERT_EQUAL_STRING(
        "out of range",
        cJSON_GetObjectItemCaseSensitive(document, "error")->valuestring);
    cJSON_Delete(document);

    TEST_ASSERT_EQUAL_UINT8(55u, lamp_applied().brightness_percent);
    TEST_ASSERT_TRUE(lamp_applied().output_active);

    /* Accepted set_light OFF: answered and reflected by the next document. */
    mark = observer_mark();
    TEST_ASSERT_TRUE_MESSAGE(observer_publish(CMD_LIGHT_TOPIC, "OFF"),
                             "publish set_light OFF");
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, CMD_LIGHT_RES_TOPIC, "\"ok\":true", answer,
                         sizeof(answer), WAIT_TOTAL_MS));
    document = document_of(answer);
    TEST_ASSERT_FALSE(member_bool(document, "on"));
    cJSON_Delete(document);

    TEST_ASSERT_FALSE(lamp_applied().output_active);

    device_poll_for(HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS + 250u);
    TEST_ASSERT_GREATER_OR_EQUAL(
        0, observer_wait(mark, STATE_TOPIC, "\"light\":{\"on\":false", state,
                         sizeof(state), WAIT_TOTAL_MS));
    document = document_of(state);
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    TEST_ASSERT_TRUE(cJSON_IsObject(light));
    TEST_ASSERT_FALSE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(light, "on")));
    cJSON_Delete(document);

    device_stop();
}

/**
 * A lost session publishes nothing: the product suppresses state documents at
 * the source, and a command that arrives while the session is down cannot
 * re-energize the lamp.
 */
static void test_no_publication_while_disconnected(void)
{
    int mark;
    int command_mark;

    TEST_ASSERT_TRUE_MESSAGE(observer_wait_ready(), "observer is subscribed");

    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_export_params());
    device_start();
    TEST_ASSERT_EQUAL_INT(MQTT_CFG_OK, device_ready_edge());

    apply_brightness(70u);
    device_poll_for(HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS + 250u);
    TEST_ASSERT_TRUE(lamp_applied().output_active);

    /* End the transport session, as a lost session looks to the supervisor;
     * the integration publishes its own `offline` availability there (the
     * platform contract, asserted by the platform suite), so only the product
     * topics are counted here. */
    mark = observer_mark();
    device_lose_session();

    /* The supervisor keeps running for several publication periods of the
     * component: nothing may appear on the state topic. */
    device_poll_for(3000u);

    TEST_ASSERT_FALSE(lamp_applied().output_active);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        0, observer_count_topic(mark, STATE_TOPIC),
        "no state publication while disconnected");

    /* A command that arrives now cannot light the lamp: without a session the
     * integration does not deliver it, so no answer and no state change. */
    command_mark = observer_mark();
    TEST_ASSERT_TRUE(observer_publish(CMD_BRIGHTNESS_TOPIC,
                                      "{\"brightness\": 90}"));
    (void)osal_task_delay_ms(500u);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        0, observer_count_topic(command_mark, CMD_BRIGHTNESS_RES_TOPIC),
        "no command answer without a session");
    TEST_ASSERT_FALSE(lamp_applied().output_active);
    TEST_ASSERT_EQUAL_UINT8(70u, lamp_applied().brightness_percent);
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

/**
 * @brief Start the run: device volume plus a verified observer session.
 *
 * A plain TCP probe cannot decide whether the broker is usable - the listener
 * rejects a client that presents no certificate - so the availability check is
 * the observer's own verified mTLS session.  Nothing here skips verification,
 * and the observer stays up for the whole run.
 */
static bool broker_available(void)
{
    if (!fs_setup())
    {
        return false;
    }
    return observer_start() && observer_wait_ready();
}

int main(void)
{
    char ca_path[512];
    char cert_path[512];
    char key_path[512];
    int failures;

    printf("\n===================================================\n");
    printf("   hq_led_lamp Home Assistant mTLS broker IT (H5)\n");
    printf("===================================================\n");
    printf("Broker:      %s\n", broker_endpoint());
    printf("Certificates: %s (operator material)\n", cert_dir());
    printf("Device:      %s\n", DEVICE_ID);

    /* Mongoose's default log level is far too chatty for a broker test. */
    mg_log_set(MG_LL_ERROR);

    /* Operator material: the broker certificate of the observer plus the
     * device identity the product will resolve from its own store.  Nothing
     * is printed, and nothing leaves the process. */
    operator_pem("HQ_HA_IT_CA", "ca.crt", ca_path, sizeof(ca_path));
    operator_pem("HQ_HA_IT_CLIENT_CERT", "client.crt", cert_path,
                 sizeof(cert_path));
    operator_pem("HQ_HA_IT_CLIENT_KEY", "client.key", key_path,
                 sizeof(key_path));

    if (!read_pem(ca_path, s_obs_ca, sizeof(s_obs_ca)) ||
        !read_pem(cert_path, s_obs_client_cert, sizeof(s_obs_client_cert)) ||
        !read_pem(key_path, s_obs_client_key, sizeof(s_obs_client_key)))
    {
        printf("ha_broker_integration: operator certificates unavailable in %s;"
               " reporting SKIPPED (not passed)\n", cert_dir());
        return BROKER_SKIP_EXIT_CODE;
    }

    if (!broker_available())
    {
        observer_stop();
        printf("ha_broker_integration: no verified mTLS session to %s; "
               "reporting SKIPPED (not passed)\n", broker_endpoint());
        return BROKER_SKIP_EXIT_CODE;
    }

    /* The real transport backend shares the process-wide Mongoose manager. */
    MongooseProcess_Init();

    UNITY_BEGIN();
    RUN_TEST(test_verified_session_and_fail_off_release);
    RUN_TEST(test_release_refused_without_export);
    RUN_TEST(test_lamp_commands_over_mtls);
    RUN_TEST(test_no_publication_while_disconnected);
    failures = UNITY_END();

    MongooseProcess_Deinit();
    observer_stop();
    fs_teardown();
    return failures;
}
