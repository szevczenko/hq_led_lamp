/**
 * @file supervisor_doubles.h
 * @brief Drivable doubles behind the supervisor host tests (TASK-506A)
 *
 * The suite compiles the PRODUCTION supervisor (`main/app_main.c`), the
 * production state machine (`components/app_state` + `hq_app_state`), the
 * production lamp policy (`components/lamp_control`), the production boot
 * confirmation (`components/ota_manager/ota_boot_confirm.c`) and the
 * production OSAL test doubles, and replaces only the components that cannot
 * run on a host with the doubles declared here:
 *
 *   - the platform integration session (`main/session.h`) in its Home
 *     Assistant shape, which models `hq_integration_status()` readiness (the
 *     HA profile's TLS gate) and the broker-document export,
 *   - the fail-off bridge (`mqtt_cfg_release_for_external_session()`), the
 *     ONLY session-driven release path the HA profile has (D8),
 *   - the OSAL OTA handshake (`osal_ota.h`), which the production
 *     `ota_boot_confirm.c` drives,
 *   - the network adapter, the provisioning adapter, the storage bootstrap,
 *     the configuration service, the factory-reset input and the shared
 *     Mongoose process.
 *
 * The supervisor code under test is therefore the shipped one; the doubles
 * only answer its questions and record the answers in an order-sensitive
 * trace, so a test can prove both the positive (the release happens exactly
 * once, after READY, before ONLINE) and the negative (nothing lifts the
 * barrier before READY, and a lost session re-latches it).
 */

#ifndef SUPERVISOR_DOUBLES_H
#define SUPERVISOR_DOUBLES_H

#include <stdbool.h>
#include <stdint.h>

#include "lamp_control.h"
#include "mqtt_cfg.h"
#include "session.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Supervisor-observable event trace                                      */
/* --------------------------------------------------------------------- */

/**
 * @brief One step of the order-sensitive trace the suite asserts on.
 *
 * The state machine's observer records the transitions (the harness pushes
 * #SUP_TRACE_ONLINE from it); the side effects the supervisor causes are
 * pushed by the doubles.  Both land in the same trace, so their relative
 * order is assertable: the release must sit after READY and before ONLINE.
 */
typedef enum sup_trace_event {
    SUP_TRACE_RELEASE_REQUESTED = 0, /**< The bridge was asked to release. */
    SUP_TRACE_RELEASE_GRANTED,       /**< The bridge lifted the barrier. */
    SUP_TRACE_RELEASE_REFUSED,       /**< The bridge refused (no proof). */
    SUP_TRACE_OTA_CONFIRM,           /**< osal_ota_confirm_running_image(). */
    SUP_TRACE_SESSION_CONNECT,       /**< session_connect() was called. */
    SUP_TRACE_ONLINE,                /**< ONLINE was entered. */
} sup_trace_event_t;

/** @brief Clear the trace. */
void sup_trace_reset(void);

/** @brief Append a step (the state-machine observer of the suite uses it). */
void sup_trace_push(sup_trace_event_t event);

/** @brief Number of recorded trace steps. */
unsigned sup_trace_count(void);

/** @brief Event of step @p index (0-based); false when out of range. */
bool sup_trace_at(unsigned index, sup_trace_event_t *event);

/** @brief Index of the first occurrence of @p event, or -1. */
int sup_trace_first(sup_trace_event_t event);

/** @brief Number of recorded occurrences of @p event. */
unsigned sup_trace_occurrences(sup_trace_event_t event);

/* --------------------------------------------------------------------- */
/* Lamp observations (the PRODUCTION lamp_control over a HAL double)      */
/* --------------------------------------------------------------------- */

/** @brief The lamp output is electrically on. */
bool sup_lamp_output_active(void);

/** @brief The fail-off barrier of the production lamp is currently latched. */
bool sup_lamp_fail_off_latched(void);

/**
 * @brief Apply a state through the production lamp policy.
 *
 * Models "a command switched the lamp on": the fail-off barrier still wins,
 * exactly as in the product (`LAMP_ERR_BLOCKED_BY_FAIL_OFF`).
 */
lamp_status_t sup_lamp_apply(bool power, uint8_t brightness_percent);

/* --------------------------------------------------------------------- */
/* Session double (main/session.h, Home Assistant arm)                    */
/* --------------------------------------------------------------------- */

/** @brief The integration readiness the session reports. */
typedef enum sup_integration {
    SUP_INTEGRATION_OFFLINE = 0,   /**< Not initialized. */
    SUP_INTEGRATION_CONNECTING,    /**< Transport connecting. */
    SUP_INTEGRATION_SYNCHRONIZING, /**< Sync phase (ThingsBoard only). */
    SUP_INTEGRATION_READY,         /**< Session up + discovery published. */
} sup_integration_t;

/** @brief Reset the session double (unwired, no failure injected). */
void sup_session_reset(void);

/** @brief Set the integration readiness the session reports. */
void sup_session_set_integration(sup_integration_t state);

/** @brief Make session_connect() fail with @p status. */
void sup_session_fail_connect(mqtt_cfg_status_t status);

/** @brief Force the broker-document export status of the session. */
void sup_session_set_document_status(mqtt_cfg_status_t status);

/** @brief Number of session_connect() calls observed. */
unsigned sup_session_connect_calls(void);

/* --------------------------------------------------------------------- */
/* Fail-off bridge (mqtt_cfg_release_for_external_session(), D8)          */
/* --------------------------------------------------------------------- */

/** @brief Reset the bridge double (refuses, barrier stays latched). */
void sup_bridge_reset(void);

/** @brief The status mqtt_cfg_release_for_external_session() returns. */
void sup_bridge_set_status(mqtt_cfg_status_t status);

/** @brief Number of mqtt_cfg_release_for_external_session() calls. */
unsigned sup_bridge_calls(void);

/* --------------------------------------------------------------------- */
/* Everything else                                                        */
/* --------------------------------------------------------------------- */

/** @brief Reset every double of the harness (not the state machine). */
void sup_doubles_reset(void);

/** @brief Make the network adapter report a connection. */
void sup_network_set_connected(bool connected);

/** @brief Make the network adapter refuse start(). */
void sup_network_set_start_result(int result);

/** @brief Has the network adapter been started by the supervisor? */
bool sup_network_started(void);

/** @brief Make the provisioning adapter report (no) saved credential. */
void sup_provisioning_set_credentials(bool saved);

/** @brief Make the storage bootstrap fail. */
void sup_fs_set_result(int result);

/** @brief Make the configuration gate fail. */
void sup_config_set_result(int result);

/** @brief Model a pending OTA boot confirmation of the running image. */
void sup_ota_set_pending_confirmation(bool pending);

/** @brief Number of osal_ota_confirm_running_image() calls observed. */
unsigned sup_ota_confirm_calls(void);

/** @brief Run one supervisor iteration (the production body). */
void sup_run_iteration(void);

/** @brief Run @p iterations supervisor iterations. */
void sup_run_iterations(unsigned iterations);

/**
 * @brief Advance the OSAL test clock and run one supervisor iteration.
 *
 * The bounded retry of the state machine is time driven, so the suite steps
 * the clock in small increments (well inside the watchdog window) instead of
 * jumping past it.
 */
void sup_advance_and_run(uint32_t delta_ms);

/**
 * @brief Run the shipped boot-confirmation init of `app_main.c`.
 *
 * Calls `init_ota_boot_confirm()`, i.e. `osal_ota_init()` through the
 * production helper, so the TASK-414 ownership is exercised as shipped.
 */
void sup_init_ota_boot_confirm(void);

#ifdef __cplusplus
}
#endif

#endif /* SUPERVISOR_DOUBLES_H */
