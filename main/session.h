/**
 * @file session.h
 * @brief Per-profile integration session driven by the supervisor (TASK-503)
 *
 * The supervisor owns the boot order and the gates; the integration session
 * (one per device, selected by the product profile) owns everything that
 * depends on the integration client: building the client from the validated
 * documents, the verified-transport connect of the TLS gate, the deferred
 * connect hand-over to the application layer and the bootstrap enrollment.
 *
 * This header is the only contract between the two halves.  It is deliberately
 * free of integration types: no client handle, no config struct and no status
 * code of the integration leaks out, so `main/app_main.c` compiles unchanged
 * against either implementation.  The implementation is selected in
 * `main/CMakeLists.txt` by the product profile:
 *
 *   - `session_thingsboard.c` for `CONFIG_HQ_INTEGRATION_THINGSBOARD`,
 *   - `session_homeassistant.c` for `CONFIG_HQ_INTEGRATION_HOMEASSISTANT`
 *     (TASK-506), which hands the validated parameters to the platform
 *     integration and never starts a transport of its own.
 *
 * TASK-503A completed the split: the bootstrap provisioning document and its
 * fallback no longer touch the supervisor, which owns only the gate order
 * (validated identity first, then the profile's bootstrap enrollment), the
 * state machine and the supervisor loop.
 *
 * One session per device: the module owns its state, the supervisor never
 * allocates one.
 *
 * Failure contract (unchanged by the split)
 * -----------------------------------------
 * Every load, connect or enrollment failure keeps the lamp output off: the
 * fail-off barrier is released by the verified-transport connect inside the
 * session, never by the supervisor.  A failed call returns false, publishes
 * #SESSION_STATUS_FAILED and leaves the session unusable until the next
 * attempt.
 *
 * Status codes
 * ------------
 * #session_status_t carries the lifecycle of the session only (unwired, in
 * service, ready, out of service, failed).  The outcome of the TLS gate is
 * reported separately by #session_last_transport_status() as an
 * `mqtt_cfg_status_t`, so the supervisor keeps logging the documented names of
 * the verified-transport owner instead of a second, profile-specific
 * vocabulary.
 *
 * Threading
 * ---------
 * #session_poll() and every other call site run in the supervisor task.  The
 * integration's connection callbacks run on the transport thread and only
 * hand an event over; they never call back into the supervisor.
 */

#ifndef SESSION_H
#define SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mqtt_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Bootstrap (provisioning) parameters                                    */
/* --------------------------------------------------------------------- */

/** @brief Maximum length of a bootstrap string (excluding terminator). */
#define SESSION_BOOTSTRAP_STRING_MAX_LEN 64U

/**
 * @brief Bootstrap enrollment parameters for the current profile.
 *
 * Plain strings: #session_bootstrap_from_document() filled this from the
 * product document it validated (the provisioning document of the ThingsBoard
 * profile), so no integration type reaches the caller.
 */
typedef struct session_bootstrap {
    char device_name[SESSION_BOOTSTRAP_STRING_MAX_LEN + 1U];   /**< Bootstrap device name / client id. */
    char provision_key[SESSION_BOOTSTRAP_STRING_MAX_LEN + 1U]; /**< Enrollment key. */
    char provision_secret[SESSION_BOOTSTRAP_STRING_MAX_LEN + 1U]; /**< Enrollment secret. */
} session_bootstrap_t;

/**
 * @brief Read the profile's bootstrap provisioning document (TASK-503A).
 *
 * The former `load_bootstrap_provisioning()` of `main/app_main.c`: the
 * document itself stays profile-owned (the ThingsBoard profile reads
 * `/config/provisioning.json`) and is validated here, so the supervisor never
 * names a provisioning type.  The enrollment secret is copied into the
 * caller's struct and never logged.
 *
 * A profile without a bootstrap document (the Home Assistant profile, whose
 * devices authenticate with an mTLS client certificate) reports false and
 * leaves the supervisor's fallback to fail off and park degraded.
 *
 * @param bootstrap Receives the parameters; untouched unless this returns true.
 * @return true when the document exists, parses and validates.
 */
bool session_bootstrap_from_document(session_bootstrap_t *bootstrap);

/**
 * @brief Stable name of the outcome of the last
 *        #session_bootstrap_from_document() call (never NULL).
 *
 * Names the profile's document status, so the supervisor logs the documented
 * reason of an unavailable bootstrap document without owning its vocabulary.
 */
const char *session_bootstrap_document_status_name(void);

/* --------------------------------------------------------------------- */
/* Status type                                                            */
/* --------------------------------------------------------------------- */

/**
 * @brief Session lifecycle.
 */
typedef enum session_status {
    SESSION_STATUS_UNWIRED = 0,       /**< No session built (initial/deinit). */
    SESSION_STATUS_IN_SERVICE = 1,    /**< Built; its transport may connect. */
    SESSION_STATUS_READY = 2,         /**< Connected: application layer live. */
    SESSION_STATUS_OUT_OF_SERVICE = 3,/**< Transport lost; next load rebuilds. */
    SESSION_STATUS_FAILED = 4,        /**< Last load/connect/enroll failed. */
} session_status_t;

/* --------------------------------------------------------------------- */
/* Lifecycle                                                              */
/* --------------------------------------------------------------------- */

/**
 * @brief Current session status (the supervisor's status accessor).
 *
 * Reads the last published lifecycle state only; the session is a singleton,
 * so the call never needs a handle.
 */
session_status_t session_status(void);

/** @brief Human-readable name of a status code (never NULL). */
const char *session_status_name(session_status_t status);

/**
 * @brief true while the session's integration state is built and usable.
 *
 * The supervisor polls this instead of holding the integration handle: a
 * session that was never built (or was torn down) must be #session_load()-ed
 * first.
 */
bool session_is_loaded(void);

/** @brief true while the bootstrap enrollment is still owed. */
bool session_needs_bootstrap(void);

/**
 * @brief Enter bootstrap mode and prepare the session for enrollment.
 *
 * The parameters are copied; the session uses the device name as its client
 * identity until the validated identity is enrolled.
 *
 * @return false when a parameter is missing or oversized.
 */
bool session_begin_bootstrap(const session_bootstrap_t *bootstrap);

/**
 * @brief Build the integration session (the former
 *        `create_thingsboard_session()` / `initialize_thingsboard_client()`).
 *
 * Applies the broker/TLS document first and then builds the client from the
 * validated identity (or from the bootstrap parameters of
 * #session_begin_bootstrap()).
 *
 * @return true only when the session exists and can be connected.
 */
bool session_load(void);

/**
 * @brief Connect the loaded session's verified transport.
 *
 * This is the TLS gate: it drives the verified MQTT/TLS connection over the
 * applied transport and is the only re-enable transition of the lamp fail-off
 * barrier.  The connect window is owned by the implementation (30 s, below the
 * supervisor watchdog).
 *
 * @return true when the verified transport is established (the session is
 *         #SESSION_STATUS_IN_SERVICE); false with the transport outcome
 *         published by #session_last_transport_status() otherwise.
 */
bool session_connect(void);

/**
 * @brief Outcome of the last verified-transport connect.
 *
 * Reported with the owner's vocabulary (`mqtt_cfg_status_t`) so the
 * supervisor logs the documented transport status names unchanged.
 */
mqtt_cfg_status_t session_last_transport_status(void);

/**
 * @brief Bootstrap enrollment of the current session.
 *
 * Runs the enrollment over the connected bootstrap session and adopts the
 * enrolled credentials, leaving the session ready for the next
 * #session_connect().
 *
 * @param timeout_ms Enrollment window.
 * @param reason     Optional; receives a stable human-readable reason name
 *                   (never NULL, valid for the lifetime of the process).
 * @return true on success; false with *reason describing the failure.
 */
bool session_enroll(uint32_t timeout_ms, const char **reason);

/**
 * @brief Service one supervisor iteration (the former
 *        `service_thingsboard_connection()`).
 *
 * Runs the deferred connection hand-over of the transport callbacks; never
 * blocks and is safe to call while disconnected.
 */
void session_poll(void);

/**
 * @brief Drive the integration application layer of one supervisor iteration.
 *
 * The former `tb_application_poll()` call of the SYNC/ONLINE/OTA gates: it
 * advances the synchronization window, the bounded retry/backoff and the
 * telemetry cadence.  A no-op while the session has no application layer.
 */
void session_app_poll(void);

/**
 * @brief true when the integration's desired-state synchronization completed.
 *
 * The SYNC gate completion predicate: null-safe by design, so a session
 * without an application layer simply never reports synchronized.
 */
bool session_is_synchronized(void);

/**
 * @brief Suspend or resume the integration-owned output policy.
 *
 * Used by the OTA glue: the indicator owns the lamp output while an update
 * runs, so the integration must stop applying its own state.  A no-op while
 * the session has no application layer.
 */
void session_set_output_suspended(bool suspended);

/**
 * @brief Consume the integration's firmware-update hint, if any.
 *
 * @return true when the integration asked for a firmware check.
 */
bool session_take_firmware_hint(void);

/**
 * @brief Tear the session down (the former `destroy_thingsboard_session()`).
 *
 * Idempotent; the supervisor's bootstrap/re-provisioning paths call it to
 * rebuild the session on the next attempt.
 */
void session_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* SESSION_H */
