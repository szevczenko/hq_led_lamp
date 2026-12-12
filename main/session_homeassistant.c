/**
 * @file session_homeassistant.c
 * @brief Home Assistant implementation of the session interface (TASK-506)
 *
 * The HA counterpart of `session_thingsboard.c`: it implements the same
 * `main/session.h` contract, with the platform integration as the single
 * transport owner.
 *
 *   - #session_load() reads the validated broker document through
 *     `mqtt_cfg_get_integration_params()` (TASK-504B) and the schema-2 device
 *     document (`/config/device.json`), whose `integration_id` is the device
 *     identity of this profile.
 *   - #session_connect() calls `hq_integration_init()` with the exported
 *     `endpoint`, `ca_path`, `client_cert_path`, `client_key_path` and the
 *     document's `integration_id`, then initializes `ha_application` and
 *     registers its command handler with `hq_integration_on_command()`, and
 *     waits for the session to become ready within the same 30 s window
 *     `mqtt_cfg_connect()` uses for the ThingsBoard profile
 *     (#NETWORK_CONNECT_TIMEOUT_MS, below the supervisor watchdog).
 *   - #session_poll() maps `hq_integration_status()` onto the session state.
 *   - #session_deinit() calls `hq_integration_deinit()`.
 *
 * What this module must never do (D8)
 * ------------------------------------
 * `hq_integration_init()` applies the verified transport itself
 * (`mqtt_config_apply_verified()` inside the adapter), so this file calls
 * neither `mqtt_cfg_connect()`, nor `mqtt_cfg_load_and_apply()`, nor
 * `mqtt_cfg_apply()`, nor `mqtt_config_apply_verified()`, and never touches
 * `mqtt_app_init()` / `mqtt_app_set_will()` / `mqtt_config_set_*()`: any of
 * them would start or reconfigure a second transport.  There is no
 * `skip_verify` path either - the document goes through the existing
 * verified-TLS-only validators, and TLS material is only ever handed *to* the
 * integration, never weakened.
 *
 * Fail-off
 * --------
 * Every load, init or connect failure forces the lamp output inactive through
 * `lamp_control_force_inactive()` before the error is returned, so no session
 * that failed to prove itself can light the lamp.  The barrier is *not*
 * released here: under this profile the single session-driven release is the
 * `mqtt_cfg` bridge (D8, `mqtt_cfg_release_for_external_session()`), which the
 * supervisor calls once the integration reports READY (TASK-506A).
 *
 * Bootstrap enrollment
 * --------------------
 * This profile has no bootstrap document and no enrollment: its devices
 * authenticate with an mTLS client certificate installed by the provisioning
 * channel (D6), so `session_bootstrap_from_document()` always reports
 * "not-applicable" and #session_enroll() always fails with a stable reason -
 * the documented behaviour of `session.h` for a profile without a bootstrap
 * document.
 *
 * Build: only the Home Assistant profile registers this source
 * (`main/CMakeLists.txt`).
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "sdkconfig.h"

#include "app_config.h"
#include "ha_application.h"
#include "hq_integration.h"
#include "lamp_control.h"
#include "mqtt_cfg.h"
#include "network_manager.h"
#include "osal_task.h"
#include "session.h"

static const char *TAG = "klc";

/** @brief Interval of the bounded connect wait (ms). */
#define HA_CONNECT_POLL_INTERVAL_MS 50u

/**
 * @brief Document status of the bootstrap document of this profile.
 *
 * Stable literal (never NULL, valid for the process lifetime) reported by
 * #session_bootstrap_document_status_name().
 */
static const char *const HA_BOOTSTRAP_DOCUMENT_STATUS = "not-applicable";

/** @brief Stable enrollment failure reason of this profile. */
static const char *const HA_ENROLL_REASON = "not-supported";

static char s_integration_id[APP_CONFIG_INTEGRATION_ID_MAX_LEN + 1u];
static mqtt_cfg_integration_params_t s_params;
static session_status_t s_session_status = SESSION_STATUS_UNWIRED;
static mqtt_cfg_status_t s_transport_status = MQTT_CFG_ERR_NOT_APPLIED;
static hq_integration_connection_t s_last_connection =
    HQ_INTEGRATION_CONNECTION_OFFLINE;
static bool s_documents_loaded;
static bool s_integration_initialized;
static bool s_application_initialized;

/* --------------------------------------------------------------------- */
/* Fail-off                                                               */
/* --------------------------------------------------------------------- */

/** @brief Force the lamp output inactive (idempotent, see the file comment). */
static void ha_force_off(void)
{
    lamp_status_t status = lamp_control_force_inactive();
    if (status != LAMP_OK)
    {
        ESP_LOGE(TAG, "Fail-off could not force the output inactive: %d",
                 (int)status);
    }
}

/* --------------------------------------------------------------------- */
/* Bootstrap document (this profile has none)                             */
/* --------------------------------------------------------------------- */

bool session_bootstrap_from_document(session_bootstrap_t *bootstrap)
{
    (void)bootstrap;
    return false;
}

const char *session_bootstrap_document_status_name(void)
{
    return HA_BOOTSTRAP_DOCUMENT_STATUS;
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
    return s_documents_loaded;
}

bool session_needs_bootstrap(void)
{
    return false;
}

mqtt_cfg_status_t session_last_transport_status(void)
{
    return s_transport_status;
}

/* --------------------------------------------------------------------- */
/* Load: validated broker document + schema-2 device document             */
/* --------------------------------------------------------------------- */

/**
 * @brief Load both documents the session is built from.
 *
 * The broker document is read through the TASK-504B export, which runs the
 * full verified-TLS-only validation pipeline without applying anything; the
 * device document supplies the integration id.  Neither load leaves the lamp
 * reachable: the caller forces the output off on failure.
 */
static bool ha_load_documents(void)
{
    mqtt_cfg_status_t params_status = mqtt_cfg_get_integration_params(&s_params);
    if (params_status != MQTT_CFG_OK)
    {
        ESP_LOGE(TAG, "Broker/TLS configuration rejected: %d (%s)"
                      " (output forced off, Home Assistant session blocked)",
                 (int)params_status, mqtt_cfg_status_name(params_status));
        return false;
    }

    app_config_device_doc_t device;
    app_config_status_t device_status = app_config_load_device(&device);
    if (device_status != APP_CONFIG_OK &&
        device_status != APP_CONFIG_OK_RECOVERED)
    {
        ESP_LOGE(TAG, "device.json unavailable: %d (%s)"
                      " (output forced off, Home Assistant session blocked)",
                 (int)device_status, app_config_status_name(device_status));
        return false;
    }

    (void)snprintf(s_integration_id, sizeof(s_integration_id), "%s",
                   device.integration_id);
    ESP_LOGI(TAG, "Home Assistant session documents loaded: "
                  "integration='%s' endpoint='%s' (verified TLS only)",
             s_integration_id, s_params.endpoint);
    return true;
}

bool session_load(void)
{
    if (s_documents_loaded)
    {
        return true;
    }

    if (!ha_load_documents())
    {
        ha_force_off();
        s_session_status = SESSION_STATUS_FAILED;
        return false;
    }

    s_documents_loaded = true;
    s_transport_status = MQTT_CFG_OK;
    s_session_status = SESSION_STATUS_IN_SERVICE;
    return true;
}

/* --------------------------------------------------------------------- */
/* Integration status -> session state                                    */
/* --------------------------------------------------------------------- */

static const ha_application_ops_t HA_APPLICATION_OPS = {
    .publish_state = hq_integration_publish_state,
    .status = hq_integration_status,
};

/**
 * @brief Query the integration and apply the readiness edge.
 *
 * The READY edge makes the application layer live (it publishes the state
 * document of the new session); losing READY after it was reached forces the
 * output inactive, because whatever the lamp was showing must not survive a
 * lost session.  The barrier is lifted again only by the session owner (D8,
 * TASK-506A), never here.
 *
 * @return the observed connection state;
 *         #HQ_INTEGRATION_CONNECTION_OFFLINE when it cannot be read.
 */
static hq_integration_connection_t ha_observe_connection(void)
{
    hq_integration_status_t status;
    if (hq_integration_status(&status) != HQ_INTEGRATION_OK)
    {
        return HQ_INTEGRATION_CONNECTION_OFFLINE;
    }

    hq_integration_connection_t connection = status.connection;
    if (connection == HQ_INTEGRATION_CONNECTION_READY)
    {
        if (s_last_connection != HQ_INTEGRATION_CONNECTION_READY &&
            s_application_initialized)
        {
            ha_application_on_connected();
        }
        s_session_status = SESSION_STATUS_READY;
        s_transport_status = MQTT_CFG_OK;
    }
    else if (s_last_connection == HQ_INTEGRATION_CONNECTION_READY)
    {
        if (s_application_initialized)
        {
            ha_application_on_disconnected();
        }
        else
        {
            ha_force_off();
        }
        s_session_status = SESSION_STATUS_OUT_OF_SERVICE;
        s_transport_status = (connection == HQ_INTEGRATION_CONNECTION_OFFLINE)
                                 ? MQTT_CFG_ERR_NOT_APPLIED
                                 : MQTT_CFG_ERR_CONNECT;
    }
    else
    {
        /* Connecting or reconnecting: the integration owns the session, so
         * there is nothing to publish and nothing to release yet. */
        s_transport_status = (connection == HQ_INTEGRATION_CONNECTION_OFFLINE)
                                 ? MQTT_CFG_ERR_NOT_APPLIED
                                 : MQTT_CFG_ERR_CONNECT;
    }

    s_last_connection = connection;
    return connection;
}

/* --------------------------------------------------------------------- */
/* Connect: hand the validated parameters to the platform integration     */
/* --------------------------------------------------------------------- */

/**
 * @brief Start the integration and its application layer.
 *
 * The integration applies the verified transport from these parameters, so
 * this is the only place a session is created in this profile.  A partial
 * initialization is unwound in the reverse order of construction.
 */
static bool ha_start_integration(void)
{
    /* The product lamp type decides whether Home Assistant offers a colour
     * picker: the integration advertises the RGB light and the application
     * layer handles `set_color` and publishes `light.rgb` only together. */
#if defined(CONFIG_KLC_LAMP_TYPE_RGB) && CONFIG_KLC_LAMP_TYPE_RGB
    const bool rgb_lamp = true;
#else
    const bool rgb_lamp = false;
#endif
    const hq_integration_config_t config = {
        .endpoint = s_params.endpoint,
        .integration_id = s_integration_id,
        .credential = NULL,
        .device_name = s_integration_id,
        .site_id = NULL,
        .keepalive_sec = 0u,
        .ca_path = s_params.ca_path,
        .client_cert_path = s_params.client_cert_path,
        .client_key_path = s_params.client_key_path,
        .rgb_light = rgb_lamp,
    };

    hq_integration_result_t integration_status = hq_integration_init(&config);
    if (integration_status != HQ_INTEGRATION_OK)
    {
        ESP_LOGE(TAG, "Home Assistant integration init failed: %d",
                 (int)integration_status);
        return false;
    }
    s_integration_initialized = true;

    const ha_application_config_t application_config = {
        .ops = &HA_APPLICATION_OPS,
        .telemetry_period_ms = 0u,
        .now_ms = NULL,
        .rgb = rgb_lamp,
    };
    ha_application_status_t application_status =
        ha_application_init(&application_config);
    if (application_status != HA_APPLICATION_OK)
    {
        ESP_LOGE(TAG, "Home Assistant application init failed: %d",
                 (int)application_status);
        hq_integration_deinit();
        s_integration_initialized = false;
        return false;
    }
    s_application_initialized = true;

    hq_integration_result_t command_status =
        hq_integration_on_command(ha_application_on_command, NULL);
    /* HQ_INTEGRATION_ERR_TRANSPORT only means "the command subscription is
     * retried on the next connection event"; the handler stays registered. */
    if (command_status != HQ_INTEGRATION_OK &&
        command_status != HQ_INTEGRATION_ERR_TRANSPORT)
    {
        ESP_LOGE(TAG, "Home Assistant command registration failed: %d",
                 (int)command_status);
        return false;
    }

    ESP_LOGI(TAG, "Home Assistant session started (integration='%s'); "
                  "waiting for the verified transport",
             s_integration_id);
    return true;
}

bool session_connect(void)
{
    if (!s_documents_loaded && !session_load())
    {
        s_transport_status = MQTT_CFG_ERR_NOT_APPLIED;
        ha_force_off();
        return false;
    }

    if (!s_integration_initialized && !ha_start_integration())
    {
        s_transport_status = MQTT_CFG_ERR_CONNECT;
        s_session_status = SESSION_STATUS_FAILED;
        ha_force_off();
        return false;
    }

    /* Bounded connect window: the integration connects (and publishes the
     * discovery bundle) asynchronously, and READY - not "init returned" - is
     * what makes the session usable. */
    const uint32_t window_ms = NETWORK_CONNECT_TIMEOUT_MS;
    uint32_t waited_ms = 0u;
    while (ha_observe_connection() != HQ_INTEGRATION_CONNECTION_READY)
    {
        if (waited_ms >= window_ms)
        {
            ESP_LOGE(TAG, "Home Assistant session not ready within %u ms "
                          "(%s); output forced off",
                     (unsigned)window_ms,
                     mqtt_cfg_status_name(s_transport_status));
            s_session_status = SESSION_STATUS_FAILED;
            ha_force_off();
            return false;
        }
        (void)osal_task_delay_ms(HA_CONNECT_POLL_INTERVAL_MS);
        waited_ms += HA_CONNECT_POLL_INTERVAL_MS;
    }

    ESP_LOGI(TAG, "Home Assistant session ready (integration='%s', "
                  "verified transport up)",
             s_integration_id);
    return true;
}

bool session_enroll(uint32_t timeout_ms, const char **reason)
{
    (void)timeout_ms;
    if (reason == NULL)
    {
        return false;
    }
    *reason = HA_ENROLL_REASON;
    return false;
}

bool session_begin_bootstrap(const session_bootstrap_t *bootstrap)
{
    (void)bootstrap;
    return false;
}

/* --------------------------------------------------------------------- */
/* Per-iteration hooks                                                    */
/* --------------------------------------------------------------------- */

void session_poll(void)
{
    if (!s_integration_initialized)
    {
        return;
    }
    (void)ha_observe_connection();
}

void session_app_poll(void)
{
    if (!s_application_initialized)
    {
        return;
    }
    ha_application_poll();
}

bool session_is_synchronized(void)
{
    /* Home Assistant has no desired-state synchronization: the device owns its
     * lamp state and only reports it, and the profile has no SYNC gate. */
    return false;
}

void session_set_output_suspended(bool suspended)
{
    (void)suspended;
    /* No integration-owned output policy exists in this profile (D3 defers
     * OTA to a documented manual serial flash). */
}

bool session_take_firmware_hint(void)
{
    /* No firmware-update hint path exists in this profile (D3). */
    return false;
}

/* --------------------------------------------------------------------- */
/* Teardown                                                               */
/* --------------------------------------------------------------------- */

void session_deinit(void)
{
    if (s_application_initialized)
    {
        ha_application_deinit();
        s_application_initialized = false;
    }
    if (s_integration_initialized)
    {
        hq_integration_deinit();
        s_integration_initialized = false;
    }

    memset(&s_params, 0, sizeof(s_params));
    memset(s_integration_id, 0, sizeof(s_integration_id));
    s_last_connection = HQ_INTEGRATION_CONNECTION_OFFLINE;
    s_transport_status = MQTT_CFG_ERR_NOT_APPLIED;
    s_documents_loaded = false;
    s_session_status = SESSION_STATUS_UNWIRED;
}
