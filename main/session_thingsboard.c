/**
 * @file session_thingsboard.c
 * @brief ThingsBoard implementation of the session interface (TASK-503)
 *
 * Holds the ThingsBoard session glue that used to live in `main/app_main.c`,
 * moved here unchanged except for the `static` -> module-private naming:
 *
 *   - `initialize_thingsboard_client()`    -> tb_initialize_client(),
 *   - `destroy_thingsboard_session()`      -> tb_destroy_session(),
 *   - `create_thingsboard_session()`       -> tb_create_session(),
 *   - `thingsboard_on_connected()`         -> tb_on_connected(),
 *   - `thingsboard_on_disconnected()`      -> tb_on_disconnected(),
 *   - `thingsboard_on_connect_failure()`   -> tb_on_connect_failure(),
 *   - `service_thingsboard_connection()`   -> session_poll(),
 *   - `thingsboard_rssi()`                 -> tb_rssi().
 *
 * Everything they touched moves with them: the client handle, the deferred
 * connect flag, the `tb_application` wiring and the bootstrap parameters of
 * the session.  The descriptor/function names are private to this file; the
 * only public surface is `main/session.h`.
 *
 * TASK-503A also moved the provisioning fallback: the provisioning document
 * load behind `load_bootstrap_provisioning()` is now
 * #session_bootstrap_from_document() here, with its status reported through
 * #session_bootstrap_document_status_name(), so the supervisor names no
 * `tb_provisioning` type and the fallback order (validated identity first,
 * bootstrap document second) stays in `main/app_main.c`.
 *
 * Behavior is bit-for-bit the previous glue:
 *   - the client is built from the applied broker document
 *     (`mqtt_cfg_load_and_apply()` + `mqtt_cfg_get_server_url()`) and either
 *     the validated identity or the bootstrap parameters,
 *   - `tb_client_init()` is followed by `tb_application_init()` and a partial
 *     initialization is rolled back,
 *   - the connect event is deferred to the supervisor, which performs
 *     `tb_application_on_connected()` (its synchronization issues synchronous
 *     SUBSCRIBE calls, so the Mongoose event thread must be free to process
 *     SUBACK) and arms the OTA module unless the bootstrap enrollment is
 *     still owed,
 *   - a disconnect or connect failure clears the pending event and notifies
 *     the application layer,
 *   - the verified-transport connect (`mqtt_cfg_connect()`, the TLS gate and
 *     the single fail-off release) is driven by #session_connect() over the
 *     same applied transport, with the same 30 s window; the auth-reject
 *     bookkeeping and the re-provisioning schedule stay in the supervisor.
 *
 * Build: only the ThingsBoard profile registers this source
 * (`main/CMakeLists.txt`).
 */

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "sdkconfig.h"

#include "device_identity.h"
#include "mqtt_cfg.h"
#include "network_manager.h"
#include "ota_manager.h"
#include "session.h"
#include "tb_application.h"
#include "tb_client.h"
#include "tb_provisioning.h"

static const char *TAG = "klc";

/* The supervisor copies the provisioning document into the plain-string
 * bootstrap parameters; the two bounds must match or a value would be
 * truncated silently on its way into the client configuration. */
_Static_assert(SESSION_BOOTSTRAP_STRING_MAX_LEN == TB_PROVISIONING_MAX_STRING_LEN,
               "session bootstrap and provisioning string bounds must match");

static tb_client_t *s_tb_client;
static atomic_bool s_tb_connected_pending;
static bool s_tb_needs_provisioning;
static tb_provisioning_config_t s_provisioning_config;
static tb_provisioning_status_t s_bootstrap_document_status =
    TB_PROVISIONING_NOT_FOUND;
static session_status_t s_session_status = SESSION_STATUS_UNWIRED;
static mqtt_cfg_status_t s_session_transport_status = MQTT_CFG_OK;
static bool s_application_initialized;

/* --------------------------------------------------------------------- */
/* Bootstrap document                                                     */
/* --------------------------------------------------------------------- */

bool session_bootstrap_from_document(session_bootstrap_t *bootstrap)
{
    tb_provisioning_config_t provisioning;

    memset(&provisioning, 0, sizeof(provisioning));
    s_bootstrap_document_status = tb_provisioning_load(&provisioning);
    if (s_bootstrap_document_status != TB_PROVISIONING_OK ||
        bootstrap == NULL) {
        return false;
    }

    (void)snprintf(bootstrap->device_name, sizeof(bootstrap->device_name),
                   "%s", provisioning.device_name);
    (void)snprintf(bootstrap->provision_key, sizeof(bootstrap->provision_key),
                   "%s", provisioning.provision_device_key);
    (void)snprintf(bootstrap->provision_secret,
                   sizeof(bootstrap->provision_secret), "%s",
                   provisioning.provision_device_secret);
    return true;
}

const char *session_bootstrap_document_status_name(void)
{
    return tb_provisioning_status_name(s_bootstrap_document_status);
}

/* --------------------------------------------------------------------- */
/* Status accessors                                                       */
/* --------------------------------------------------------------------- */

session_status_t session_status(void)
{
    return s_session_status;
}

const char *session_status_name(session_status_t status)
{
    switch (status)
    {
    case SESSION_STATUS_UNWIRED:
        return "unwired";
    case SESSION_STATUS_IN_SERVICE:
        return "in-service";
    case SESSION_STATUS_READY:
        return "ready";
    case SESSION_STATUS_OUT_OF_SERVICE:
        return "out-of-service";
    case SESSION_STATUS_FAILED:
        return "failed";
    default:
        return "unknown";
    }
}

bool session_is_loaded(void)
{
    return s_tb_client != NULL;
}

bool session_needs_bootstrap(void)
{
    return s_tb_needs_provisioning;
}

mqtt_cfg_status_t session_last_transport_status(void)
{
    return s_session_transport_status;
}

bool session_take_firmware_hint(void)
{
    return tb_application_take_firmware_hint();
}

void session_app_poll(void)
{
    if (!s_application_initialized) {
        return;
    }
    tb_application_poll(s_tb_client);
}

bool session_is_synchronized(void)
{
    if (!s_application_initialized) {
        return false;
    }
    return tb_application_is_synchronized(s_tb_client);
}

void session_set_output_suspended(bool suspended)
{
    if (!s_application_initialized) {
        return;
    }
    tb_application_set_output_suspended(suspended);
}

/* --------------------------------------------------------------------- */
/* Connection glue (transport thread -> supervisor)                       */
/* --------------------------------------------------------------------- */

static void tb_on_connected(tb_client_t *client, void *user_data)
{
    (void)client;
    (void)user_data;
    /* Synchronization performs synchronous SUBSCRIBE calls.  Defer it to
     * the supervisor task so the Mongoose event thread can process SUBACK. */
    atomic_store_explicit(&s_tb_connected_pending, true,
                          memory_order_release);
}

static void tb_on_disconnected(tb_client_t *client,
                               tb_client_disconnect_reason_t reason,
                               void *user_data)
{
    (void)reason;
    (void)user_data;
    atomic_store_explicit(&s_tb_connected_pending, false,
                          memory_order_release);
    if (s_session_status == SESSION_STATUS_READY) {
        s_session_status = SESSION_STATUS_OUT_OF_SERVICE;
    }
    ota_manager_on_disconnected();
    tb_application_on_disconnected(client);
}

static void tb_on_connect_failure(
    tb_client_t *client, tb_client_connect_failure_reason_t reason,
    void *user_data)
{
    (void)reason;
    (void)user_data;
    atomic_store_explicit(&s_tb_connected_pending, false,
                          memory_order_release);
    tb_application_on_disconnected(client);
}

void session_poll(void)
{
    if (!atomic_exchange_explicit(&s_tb_connected_pending, false,
                                  memory_order_acq_rel))
    {
        return;
    }

    if (s_tb_client != NULL && tb_client_is_connected(s_tb_client))
    {
        tb_application_on_connected(s_tb_client);
        s_session_status = SESSION_STATUS_READY;
        if (!s_tb_needs_provisioning)
        {
            ota_manager_on_connected(s_tb_client);
        }
    }
}

/* --------------------------------------------------------------------- */
/* Session lifecycle                                                      */
/* --------------------------------------------------------------------- */

static int tb_rssi(int *dbm)
{
    return network_manager_get_rssi(dbm);
}

static bool tb_initialize_client(const char *access_token,
                                 const char *client_id,
                                 const char *device_name)
{
    tb_client_config_t configured = {
        .on_connect = tb_on_connected,
        .on_disconnect = tb_on_disconnected,
        .on_connect_failure = tb_on_connect_failure,
    };

    if (mqtt_cfg_get_server_url(configured.server_url,
                                sizeof(configured.server_url)) != MQTT_CFG_OK) {
        ESP_LOGE(TAG, "Configured ThingsBoard server URL unavailable");
        return false;
    }
    (void)snprintf(configured.access_token, sizeof(configured.access_token),
                   "%s", access_token);
    (void)snprintf(configured.client_id, sizeof(configured.client_id),
                   "%s", client_id);
    (void)snprintf(configured.device_name, sizeof(configured.device_name),
                   "%s", device_name);

    const int client_status = tb_client_init(&s_tb_client, &configured);
    if (client_status != 0) {
        ESP_LOGE(TAG, "ThingsBoard client initialization failed: %d",
                 client_status);
        return false;
    }

    const tb_application_config_t application_config = {
        .client = s_tb_client,
        .sync_timeout_ms = CONFIG_KLC_THINGSBOARD_SYNC_TIMEOUT_MS,
        .rssi_dbm = tb_rssi,
        .hardware = "ESP32",
    };
    tb_application_status_t application_status =
        tb_application_init(&application_config);
    if (application_status != TB_APPLICATION_OK) {
        ESP_LOGE(TAG, "ThingsBoard application initialization failed: %d",
                 (int)application_status);
        tb_client_deinit(s_tb_client);
        s_tb_client = NULL;
        return false;
    }
    s_application_initialized = true;
    return true;
}

static void tb_destroy_session(void)
{
    if (s_tb_client == NULL) {
        return;
    }
    tb_application_deinit();
    tb_client_disconnect(s_tb_client);
    tb_client_deinit(s_tb_client);
    s_tb_client = NULL;
    s_application_initialized = false;
}

void session_deinit(void)
{
    tb_destroy_session();
    atomic_store_explicit(&s_tb_connected_pending, false,
                          memory_order_release);
    s_session_status = SESSION_STATUS_UNWIRED;
}

bool session_begin_bootstrap(const session_bootstrap_t *bootstrap)
{
    if (bootstrap == NULL || bootstrap->device_name[0] == '\0' ||
        bootstrap->provision_key[0] == '\0' ||
        bootstrap->provision_secret[0] == '\0') {
        return false;
    }

    (void)snprintf(s_provisioning_config.device_name,
                   sizeof(s_provisioning_config.device_name), "%s",
                   bootstrap->device_name);
    (void)snprintf(s_provisioning_config.provision_device_key,
                   sizeof(s_provisioning_config.provision_device_key), "%s",
                   bootstrap->provision_key);
    (void)snprintf(s_provisioning_config.provision_device_secret,
                   sizeof(s_provisioning_config.provision_device_secret),
                   "%s", bootstrap->provision_secret);
    s_tb_needs_provisioning = true;
    return true;
}

/**
 * @brief Apply the broker/TLS document (the precondition of both modes).
 *
 * Moved verbatim from `main/app_main.c`; the message names the integration
 * because a rejected document blocks the ThingsBoard session for this profile.
 */
static bool tb_load_broker_tls_configuration(void)
{
    mqtt_cfg_status_t status = mqtt_cfg_load_and_apply();
    if (status != MQTT_CFG_OK)
    {
        ESP_LOGE(TAG, "Broker/TLS configuration rejected: %d (%s)"
                      " (output forced off, ThingsBoard blocked)",
                 (int)status, mqtt_cfg_status_name(status));
        return false;
    }
    return true;
}

/**
 * @brief Create the ThingsBoard client for the current mode (bootstrap
 *        provisioning or validated device identity).
 *
 * Moved verbatim from `create_thingsboard_session()`; the only change is the
 * application-layer init, which now also publishes the session status so the
 * supervisor can ask #session_is_loaded() instead of holding the handle.
 */
static bool tb_create_session(void)
{
    const char *token = "provision";
    const char *client_id = s_provisioning_config.device_name;

    if (!s_tb_needs_provisioning &&
        (device_identity_token(&token) != DEVICE_IDENTITY_OK ||
         device_identity_client_id(&client_id) != DEVICE_IDENTITY_OK ||
         token == NULL || client_id == NULL || token[0] == '\0' ||
         client_id[0] == '\0'))
    {
        ESP_LOGE(TAG, "Validated ThingsBoard identity unavailable");
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }

    /* The server URL comes from the applied broker document. */
    if (!tb_load_broker_tls_configuration() ||
        !tb_initialize_client(token, client_id, client_id)) {
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }
    s_session_status = SESSION_STATUS_IN_SERVICE;
    return true;
}

bool session_load(void)
{
    return tb_create_session();
}

bool session_connect(void)
{
    if (s_tb_client == NULL && !tb_create_session()) {
        s_session_transport_status = MQTT_CFG_ERR_NOT_APPLIED;
        return false;
    }

    mqtt_cfg_status_t status = mqtt_cfg_connect(NETWORK_CONNECT_TIMEOUT_MS);
    s_session_transport_status = status;
    if (status != MQTT_CFG_OK) {
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }

    s_session_status = SESSION_STATUS_IN_SERVICE;
    return true;
}

bool session_enroll(uint32_t timeout_ms, const char **reason)
{
    if (reason == NULL) {
        return false;
    }
    if (s_tb_client == NULL) {
        *reason = "no-session";
        return false;
    }

    /* Identical to the previous enrollment sequence: enroll, adopt the
     * enrolled credentials, re-apply the broker document; by the time this
     * returns false the supervisor's mapping is `tb_provisioning_status_name`
     * of the enrollment status (callers ignore the reason on success), so the
     * reason names it and the log text is unchanged. */
    tb_provisioning_status_t provisioning_status = tb_provisioning_enroll(
        s_tb_client, &s_provisioning_config, timeout_ms);
    *reason = tb_provisioning_status_name(provisioning_status);
    if (provisioning_status != TB_PROVISIONING_OK) {
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }

    const char *token = NULL;
    const char *client_id = NULL;
    if (device_identity_token(&token) != DEVICE_IDENTITY_OK ||
        device_identity_client_id(&client_id) != DEVICE_IDENTITY_OK ||
        token == NULL || client_id == NULL ||
        tb_client_update_credentials(s_tb_client, token, client_id) != 0) {
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }
    if (!tb_load_broker_tls_configuration()) {
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }

    s_tb_needs_provisioning = false;
    s_session_status = SESSION_STATUS_IN_SERVICE;
    return true;
}
