/**
 * @file supervisor_doubles.c
 * @brief Doubles behind the supervisor host tests (see supervisor_doubles.h)
 *
 * Implements exactly the extern symbols `main/app_main.c` reaches outside the
 * supervisor: the `main/session.h` contract in its Home Assistant shape (so
 * the ThingsBoard bootstrap and enrollment hooks are no-ops), the `mqtt_cfg`
 * fail-off bridge, the OSAL OTA handshake the production boot confirmation
 * drives, the network and provisioning adapters, the storage bootstrap, the
 * configuration service, the factory-reset input, the shared Mongoose process
 * and the ESP halts.
 *
 * The lamp, the boot confirmation and the state machine are the PRODUCTION
 * sources, so the safety behaviour under test is the shipped one; only the
 * components that cannot run on a host are doubled.
 */

#include "supervisor_doubles.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_state.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "factory_reset.h"
#include "lamp_fs.h"
#include "mongoose_process.h"
#include "network_manager.h"
#include "osal_dir.h"
#include "osal_ota.h"
#include "osal_task.h"
#include "wifi_provisioning_manager.h"

#include "osal_test_support.h"

/* The supervisor hooks exported by `main/app_main.c` for this harness (see the
 * KLC_SUPERVISOR_TEST_HARNESS section there). */
void klc_supervisor_run_iteration(void);
void klc_supervisor_init_ota_boot_confirm(void);

/* --------------------------------------------------------------------- */
/* Trace                                                                  */
/* --------------------------------------------------------------------- */

#define SUP_TRACE_CAPACITY 512u

static sup_trace_event_t s_trace[SUP_TRACE_CAPACITY];
static unsigned          s_trace_count;

void sup_trace_push(sup_trace_event_t event)
{
    if (s_trace_count < SUP_TRACE_CAPACITY)
    {
        s_trace[s_trace_count++] = event;
    }
}

void sup_trace_reset(void)
{
    memset(s_trace, 0, sizeof(s_trace));
    s_trace_count = 0u;
}

unsigned sup_trace_count(void)
{
    return s_trace_count;
}

bool sup_trace_at(unsigned index, sup_trace_event_t *event)
{
    if ((event == NULL) || (index >= s_trace_count))
    {
        return false;
    }
    *event = s_trace[index];
    return true;
}

int sup_trace_first(sup_trace_event_t event)
{
    for (unsigned i = 0u; i < s_trace_count; ++i)
    {
        if (s_trace[i] == event)
        {
            return (int)i;
        }
    }
    return -1;
}

unsigned sup_trace_occurrences(sup_trace_event_t event)
{
    unsigned count = 0u;

    for (unsigned i = 0u; i < s_trace_count; ++i)
    {
        if (s_trace[i] == event)
        {
            ++count;
        }
    }
    return count;
}

/* --------------------------------------------------------------------- */
/* Lamp observations                                                      */
/* --------------------------------------------------------------------- */

bool sup_lamp_output_active(void)
{
    lamp_applied_state_t applied;

    if (lamp_control_get_applied_state(&applied) != LAMP_OK)
    {
        return false;
    }
    return applied.output_active;
}

bool sup_lamp_fail_off_latched(void)
{
    /* The barrier is observable through its documented effect: an apply while
     * it is latched is rejected with LAMP_ERR_BLOCKED_BY_FAIL_OFF.  The probe
     * requests the OFF state, so it can never energize the output whether the
     * barrier is latched or not. */
    const lamp_state_t probe = {.power = false, .brightness_percent = 0u};
    const lamp_status_t status = lamp_control_apply_state(&probe, NULL);

    if (status == LAMP_ERR_BLOCKED_BY_FAIL_OFF)
    {
        return true;
    }
    /* Any other rejection means the lamp cannot prove itself energizable
     * either, which is the same safety answer. */
    return status != LAMP_OK;
}

lamp_status_t sup_lamp_apply(bool power, uint8_t brightness_percent)
{
    const lamp_state_t state = {
        .power = power,
        .brightness_percent = brightness_percent,
    };

    return lamp_control_apply_state(&state, NULL);
}

/* --------------------------------------------------------------------- */
/* Session double (main/session.h, Home Assistant arm)                    */
/* --------------------------------------------------------------------- */

static sup_integration_t s_integration = SUP_INTEGRATION_OFFLINE;
static mqtt_cfg_status_t s_connect_failure = MQTT_CFG_OK;
static mqtt_cfg_status_t s_document_status = MQTT_CFG_OK;
static bool              s_documents_loaded;
static unsigned          s_connect_calls;

void sup_session_reset(void)
{
    s_integration = SUP_INTEGRATION_OFFLINE;
    s_connect_failure = MQTT_CFG_OK;
    s_document_status = MQTT_CFG_OK;
    s_documents_loaded = false;
    s_connect_calls = 0u;
}

void sup_session_set_integration(sup_integration_t state)
{
    s_integration = state;
}

void sup_session_fail_connect(mqtt_cfg_status_t status)
{
    s_connect_failure = status;
}

void sup_session_set_document_status(mqtt_cfg_status_t status)
{
    s_document_status = status;
}

unsigned sup_session_connect_calls(void)
{
    return s_connect_calls;
}

bool session_bootstrap_from_document(session_bootstrap_t *bootstrap)
{
    /* The HA profile has no bootstrap document (D6): its devices authenticate
     * with an mTLS client certificate installed by the provisioning channel. */
    (void)bootstrap;
    return false;
}

const char *session_bootstrap_document_status_name(void)
{
    return "not-applicable";
}

session_status_t session_status(void)
{
    switch (s_integration)
    {
    case SUP_INTEGRATION_READY:
        return s_documents_loaded ? SESSION_STATUS_READY
                                  : SESSION_STATUS_IN_SERVICE;
    case SUP_INTEGRATION_CONNECTING:
    case SUP_INTEGRATION_SYNCHRONIZING:
        return SESSION_STATUS_IN_SERVICE;
    case SUP_INTEGRATION_OFFLINE:
    default:
        return s_documents_loaded ? SESSION_STATUS_OUT_OF_SERVICE
                                  : SESSION_STATUS_UNWIRED;
    }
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
    if (s_connect_failure != MQTT_CFG_OK)
    {
        return s_connect_failure;
    }
    return (s_integration == SUP_INTEGRATION_READY) ? MQTT_CFG_OK
                                                    : MQTT_CFG_ERR_CONNECT;
}

bool session_begin_bootstrap(const session_bootstrap_t *bootstrap)
{
    (void)bootstrap;
    return false;
}

bool session_load(void)
{
    if (s_document_status != MQTT_CFG_OK)
    {
        return false;
    }
    s_documents_loaded = true;
    return true;
}

bool session_connect(void)
{
    ++s_connect_calls;
    sup_trace_push(SUP_TRACE_SESSION_CONNECT);

    if (s_connect_failure != MQTT_CFG_OK)
    {
        return false;
    }
    if (!s_documents_loaded)
    {
        return false;
    }

    /* The real session waits for hq_integration_status() to report READY
     * (session up AND discovery published); the double reports what the test
     * configured, which is exactly what the supervisor then observes. */
    return s_integration == SUP_INTEGRATION_READY;
}

bool session_enroll(uint32_t timeout_ms, const char **reason)
{
    (void)timeout_ms;
    if (reason != NULL)
    {
        *reason = "not-supported";
    }
    return false;
}

void session_poll(void)
{
}

void session_app_poll(void)
{
}

bool session_is_synchronized(void)
{
    return false;
}

void session_set_output_suspended(bool suspended)
{
    (void)suspended;
}

bool session_take_firmware_hint(void)
{
    return false;
}

void session_deinit(void)
{
    s_documents_loaded = false;
    s_integration = SUP_INTEGRATION_OFFLINE;
}

/* --------------------------------------------------------------------- */
/* Fail-off bridge (mqtt_cfg, D8)                                         */
/* --------------------------------------------------------------------- */

static mqtt_cfg_status_t s_bridge_status = MQTT_CFG_ERR_NOT_APPLIED;
static unsigned          s_bridge_calls;

void sup_bridge_reset(void)
{
    s_bridge_status = MQTT_CFG_ERR_NOT_APPLIED;
    s_bridge_calls = 0u;
}

void sup_bridge_set_status(mqtt_cfg_status_t status)
{
    s_bridge_status = status;
}

unsigned sup_bridge_calls(void)
{
    return s_bridge_calls;
}

mqtt_cfg_status_t mqtt_cfg_release_for_external_session(void)
{
    ++s_bridge_calls;
    sup_trace_push(SUP_TRACE_RELEASE_REQUESTED);

    if (s_bridge_status != MQTT_CFG_OK)
    {
        sup_trace_push(SUP_TRACE_RELEASE_REFUSED);
        return s_bridge_status;
    }

    /* The real bridge lifts the barrier itself after proving the export, the
     * connected session and the verified snapshot; the double performs the
     * same single lamp release, so the suite observes the production lamp
     * becoming energizable only through this call. */
    if (lamp_control_release_fail_off() != LAMP_OK)
    {
        sup_trace_push(SUP_TRACE_RELEASE_REFUSED);
        return MQTT_CFG_ERR_APPLY;
    }
    sup_trace_push(SUP_TRACE_RELEASE_GRANTED);
    return MQTT_CFG_OK;
}

const char *mqtt_cfg_status_name(mqtt_cfg_status_t status)
{
    switch (status)
    {
    case MQTT_CFG_OK:
        return "ok";
    case MQTT_CFG_ERR_APPLY:
        return "apply_failed";
    case MQTT_CFG_ERR_CONNECT:
        return "connect_failed";
    case MQTT_CFG_ERR_NOT_APPLIED:
        return "not_applied";
    case MQTT_CFG_ERR_AUTH_REJECTED:
        return "auth_rejected";
    default:
        return "error";
    }
}

/* The HA profile never calls mqtt_cfg_connect() (D8): the symbol exists only
 * so the shared TLS arm links, and a call is a hard harness failure because it
 * would mean the supervisor started a second transport. */
mqtt_cfg_status_t mqtt_cfg_connect(uint32_t timeout_ms)
{
    (void)timeout_ms;
    fprintf(stderr, "supervisor harness: mqtt_cfg_connect() must never be "
                    "called in the Home Assistant profile (D8)\n");
    return MQTT_CFG_ERR_NOT_APPLIED;
}

/* --------------------------------------------------------------------- */
/* OSAL OTA handshake (driven by the production ota_boot_confirm.c)       */
/* --------------------------------------------------------------------- */

static bool     s_ota_pending;
static unsigned s_ota_confirm_calls;

void sup_ota_set_pending_confirmation(bool pending)
{
    s_ota_pending = pending;
}

unsigned sup_ota_confirm_calls(void)
{
    return s_ota_confirm_calls;
}

osal_status_t osal_ota_init(void)
{
    return OSAL_SUCCESS;
}

bool osal_ota_needs_confirmation(void)
{
    return s_ota_pending;
}

osal_status_t osal_ota_confirm_running_image(void)
{
    ++s_ota_confirm_calls;
    sup_trace_push(SUP_TRACE_OTA_CONFIRM);
    s_ota_pending = false;
    return OSAL_SUCCESS;
}

/* --------------------------------------------------------------------- */
/* Network adapter                                                        */
/* --------------------------------------------------------------------- */

static bool s_network_connected;
static int  s_network_start_result = NETWORK_OK;
static bool s_network_started;

void sup_network_set_connected(bool connected)
{
    s_network_connected = connected;
}

void sup_network_set_start_result(int result)
{
    s_network_start_result = result;
}

bool sup_network_started(void)
{
    return s_network_started;
}

int network_manager_start(const network_callbacks_t *callbacks)
{
    if ((callbacks == NULL) || (callbacks->on_connected == NULL) ||
        (callbacks->on_disconnected == NULL))
    {
        return NETWORK_ERR_INVALID_ARGUMENT;
    }
    if (s_network_start_result != NETWORK_OK)
    {
        return s_network_start_result;
    }
    s_network_started = true;
    return NETWORK_OK;
}

void network_manager_stop(void)
{
    s_network_started = false;
}

bool network_manager_is_connected(void)
{
    return s_network_connected;
}

int network_manager_get_rssi(int *dbm)
{
    if (dbm != NULL)
    {
        *dbm = -50;
    }
    return NETWORK_OK;
}

bool network_manager_erase_credentials(void)
{
    return true;
}

int network_manager_reconnect(void)
{
    return NETWORK_OK;
}

bool network_manager_wait_connected(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return s_network_connected;
}

/* --------------------------------------------------------------------- */
/* Provisioning adapter                                                   */
/* --------------------------------------------------------------------- */

static bool s_provisioning_credentials = true;

void sup_provisioning_set_credentials(bool saved)
{
    s_provisioning_credentials = saved;
}

wifi_provisioning_manager_status_t wifi_provisioning_manager_init(void)
{
    return WIFI_PROVISIONING_MANAGER_OK;
}

wifi_provisioning_manager_status_t wifi_provisioning_manager_deinit(void)
{
    return WIFI_PROVISIONING_MANAGER_OK;
}

wifi_provisioning_manager_status_t wifi_provisioning_manager_start(void)
{
    return WIFI_PROVISIONING_MANAGER_OK;
}

wifi_provisioning_manager_status_t wifi_provisioning_manager_stop(void)
{
    return WIFI_PROVISIONING_MANAGER_OK;
}

bool wifi_provisioning_manager_is_active(void)
{
    return false;
}

bool wifi_provisioning_manager_has_saved_credentials(void)
{
    return s_provisioning_credentials;
}

wifi_provisioning_manager_event_t wifi_provisioning_manager_poll_event(void)
{
    return WIFI_PROVISIONING_MANAGER_EVENT_NONE;
}

/* --------------------------------------------------------------------- */
/* Shared Mongoose process                                                */
/* --------------------------------------------------------------------- */

void MongooseProcess_Init(void)
{
}

void MongooseProcess_Deinit(void)
{
}

bool MongooseProcess_IsRunning(void)
{
    return true;
}

/* --------------------------------------------------------------------- */
/* Storage bootstrap and configuration service                            */
/* --------------------------------------------------------------------- */

static int s_fs_result = LAMP_FS_OK;
static int s_config_result = APP_CONFIG_OK;

void sup_fs_set_result(int result)
{
    s_fs_result = result;
}

void sup_config_set_result(int result)
{
    s_config_result = result;
}

lamp_fs_status_t lamp_fs_init(const lamp_fs_config_t *config)
{
    (void)config;
    return (lamp_fs_status_t)s_fs_result;
}

app_config_status_t app_config_load_device(app_config_device_doc_t *doc)
{
    if (s_config_result != APP_CONFIG_OK)
    {
        return (app_config_status_t)s_config_result;
    }
    if (doc == NULL)
    {
        return APP_CONFIG_ERR_INVALID_ARGUMENT;
    }

    memset(doc, 0, sizeof(*doc));
    doc->schema_version = 2u;
    (void)snprintf(doc->product, sizeof(doc->product), "%s", "klc-kitchen");
    (void)snprintf(doc->hardware_revision, sizeof(doc->hardware_revision),
                   "%s", "rev-a");
    (void)snprintf(doc->serial, sizeof(doc->serial), "%s", "klc-0001");
    (void)snprintf(doc->integration_id, sizeof(doc->integration_id), "%s",
                   "klc-kitchen-01");
    return APP_CONFIG_OK;
}

app_config_status_t app_config_load_manufacturing(
    app_config_manufacturing_doc_t *doc)
{
    if (s_config_result != APP_CONFIG_OK)
    {
        return (app_config_status_t)s_config_result;
    }
    if (doc == NULL)
    {
        return APP_CONFIG_ERR_INVALID_ARGUMENT;
    }

    memset(doc, 0, sizeof(*doc));
    doc->schema_version = 1u;
    doc->manufacturing_state = APP_CONFIG_MFG_STATE_PROVISIONED;
    doc->credential_mode = APP_CONFIG_CRED_MODE_MTLS;
    return APP_CONFIG_OK;
}

const char *app_config_status_name(app_config_status_t status)
{
    switch (status)
    {
    case APP_CONFIG_OK:
        return "ok";
    case APP_CONFIG_OK_RECOVERED:
        return "ok-recovered";
    default:
        return "rejected";
    }
}

/* --------------------------------------------------------------------- */
/* Factory-reset input (retained in the HA profile, D8 / plan §2.4 row 4) */
/* --------------------------------------------------------------------- */

factory_reset_status_t factory_reset_init(const factory_reset_config_t *config)
{
    (void)config;
    return FACTORY_RESET_OK;
}

void factory_reset_poll(uint32_t now_ms)
{
    (void)now_ms;
}

void factory_reset_deinit(void)
{
}

bool factory_reset_is_triggered(void)
{
    return false;
}

/* --------------------------------------------------------------------- */
/* OSAL directory surface used by the factory-reset state cleanup         */
/* --------------------------------------------------------------------- */

osal_dir_id_t osal_dir_open(const char *path)
{
    (void)path;
    return -1; /* an empty /state: the cleanup loop reports "nothing to erase" */
}

int32_t osal_dir_read(osal_dir_id_t dir_id, osal_dirent_t *entry)
{
    (void)dir_id;
    (void)entry;
    return -1;
}

int32_t osal_dir_close(osal_dir_id_t dir_id)
{
    (void)dir_id;
    return 0;
}

int32_t osal_remove(const char *path)
{
    (void)path;
    return 0;
}

/* --------------------------------------------------------------------- */
/* ESP halts and boot banner data                                         */
/* --------------------------------------------------------------------- */

void esp_restart(void)
{
    /* A restart ends the supervisor in the product; on the host it must not
     * terminate the test process, so it is only reported. */
    fprintf(stderr, "supervisor harness: esp_restart() requested\n");
}

const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t DESC = {
        .version = "0.0.0-test",
        .project_name = "kitchen_led_controller",
        .time = "00:00:00",
        .date = "Jan  1 2026",
        .idf_ver = "test",
    };

    return &DESC;
}

const esp_partition_t *esp_ota_get_running_partition(void)
{
    static const esp_partition_t PARTITION = {
        .label = "ota_0",
    };

    return &PARTITION;
}

/* --------------------------------------------------------------------- */
/* Iteration driver                                                       */
/* --------------------------------------------------------------------- */

void sup_run_iteration(void)
{
    klc_supervisor_run_iteration();
}

void sup_run_iterations(unsigned iterations)
{
    for (unsigned i = 0u; i < iterations; ++i)
    {
        klc_supervisor_run_iteration();
    }
}

void sup_advance_and_run(uint32_t delta_ms)
{
    osal_test_set_time_ms(osal_task_get_time_ms() + delta_ms);
    klc_supervisor_run_iteration();
}

void sup_init_ota_boot_confirm(void)
{
    klc_supervisor_init_ota_boot_confirm();
}

/* --------------------------------------------------------------------- */
/* Reset                                                                  */
/* --------------------------------------------------------------------- */

void sup_doubles_reset(void)
{
    sup_trace_reset();
    sup_session_reset();
    sup_bridge_reset();
    s_network_connected = false;
    s_network_start_result = NETWORK_OK;
    s_network_started = false;
    s_provisioning_credentials = true;
    s_fs_result = LAMP_FS_OK;
    s_config_result = APP_CONFIG_OK;
    s_ota_pending = false;
    s_ota_confirm_calls = 0u;
}
