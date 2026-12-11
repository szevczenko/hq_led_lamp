/**
 * @file ha_application.h
 * @brief Home Assistant application logic: the state document (TASK-504)
 *
 * Normative public API of the product-owned Home Assistant application
 * component.  It is the HA counterpart of `tb_application`: Home Assistant has
 * no desired-state synchronization, so there is no sync session, no retry
 * budget and no authoritative remote state — the device owns its lamp state
 * and only has to *report* it in the document the platform discovery
 * templates read.
 *
 * State document
 * --------------
 * `hq_integration.h` ("The platform state document") documents the members the
 * discovery documents of the platform entity set template:
 *
 *     light.on, light.brightness, uptime_ms, state
 *
 * The platform `hq_homeassistant` integration publishes the discovery bundle
 * for those members once per connection; a product that publishes this
 * document is fully described without a line of discovery code.  This
 * component publishes exactly that document plus two product members
 * (`pwm_duty`, `connection_state`), which Home Assistant ignores because no
 * discovery document templates them:
 *
 *     {
 *       "light": { "on": <bool>, "brightness": <0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX> },
 *       "state": "online",
 *       "uptime_ms": <uint32_t>,
 *       "pwm_duty": <0..LAMP_DUTY_MAX>,
 *       "connection_state": "online"
 *     }
 *
 * `light.on` and `light.brightness` are read from the state actually applied
 * to the lamp output (lamp_control_get_applied_state()), `light.on` is the
 * electrical state (`power && brightness > 0`), `pwm_duty` is the applied duty
 * in #LAMP_DUTY_SCALE units and `uptime_ms` the monotonic clock.  The document
 * is serialized into a bounded stack buffer
 * (#HA_APPLICATION_STATE_MAX_BYTES); a serialization overflow suppresses the
 * publish instead of emitting truncated JSON.
 *
 * Publication triggers and suppression
 * ------------------------------------
 *   1. every successful connection (#ha_application_on_connected()),
 *   2. every applied state change (#ha_application_on_state_applied()),
 *   3. periodically while connected (#ha_application_poll()), rate-limited to
 *      `telemetry_period_ms` (0 = CONFIG_KLC_TELEMETRY_PERIOD_MS, the product
 *      policy reused by this profile; bounded to
 *      #HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS ..
 *      #HA_APPLICATION_TELEMETRY_PERIOD_MAX_MS).
 *
 * Publication is suppressed *at the source* while the integration is not
 * ready: nothing is queued, buffered or retried, so a disconnect cannot build
 * an unbounded publish queue.  Readiness is not inferred from this module's
 * own glue flags alone — every publish also asks the integration through the
 * operations table (#hq_integration_status()) and requires
 * #HQ_INTEGRATION_CONNECTION_READY.
 *
 * Integration boundary
 * --------------------
 * The component never opens an MQTT connection, never names a broker topic and
 * never includes an integration implementation header.  It talks to the
 * header-only `hq_integration.h` contract through the small operations table
 * supplied at init, so
 *
 *   - the HA session (`main/session_homeassistant.c`, TASK-506) passes
 *     `hq_integration_publish_state` / `hq_integration_status`, and
 *   - the host test passes a double and asserts the exact document.
 *
 * Threading
 * ---------
 *   - #ha_application_init() must be called once before the other calls;
 *     #ha_application_deinit() is its inverse and idempotent.
 *   - All module state is guarded by one OSAL mutex; every public operation is
 *     thread-safe.  The operations table is invoked with the module lock
 *     released, so a publication can never deadlock against a publish
 *     callback of the integration.
 *
 * @note The command surface (`set_light` / `set_brightness`) is TASK-504A and
 *       deliberately absent here: this component publishes state only.
 * @note The lamp fail-off barrier is never released here.  Under the Home
 *       Assistant profile the only session-driven release is the `mqtt_cfg`
 *       bridge (D8 / TASK-504B).
 */

#ifndef HA_APPLICATION_H
#define HA_APPLICATION_H

#include <stdbool.h>
#include <stdint.h>

#include "hq_integration.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Configuration constants                                                */
/* --------------------------------------------------------------------- */

/**
 * @brief Upper bound (inclusive) of the `light.brightness` member.
 *
 * The platform contract value: the discovery document of the dimmable light
 * advertises this scale, so the product publishes the same range and never
 * clamps a value outside it.
 */
#define HA_APPLICATION_LIGHT_BRIGHTNESS_MAX HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX

/** @brief Default periodic publication interval (ms); the product policy
 *         symbol CONFIG_KLC_TELEMETRY_PERIOD_MS when it is configured. */
#define HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS 30000u

/** @brief Bounded periodic publication interval limits (ms). */
#define HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS 1000u
#define HA_APPLICATION_TELEMETRY_PERIOD_MAX_MS 3600000u

/** @brief Documented `state` / `connection_state` value of every published
 *         document (publication is suppressed while not ready). */
#define HA_APPLICATION_CONNECTION_STATE_ONLINE "online"

/**
 * @brief Bounded state-document serialization buffer size (bytes).
 *
 * The document is serialized into a fixed stack buffer of this size (never an
 * unbounded heap print) and truncation-safe: an overflow suppresses the
 * publish instead of emitting malformed JSON.  The default holds the whole
 * document at its widest field values with margin; a test lowers it through
 * the compiler (`-DHA_APPLICATION_STATE_MAX_BYTES=...`) to exercise the
 * overflow path.
 */
#ifndef HA_APPLICATION_STATE_MAX_BYTES
#define HA_APPLICATION_STATE_MAX_BYTES 192u
#endif

/* --------------------------------------------------------------------- */
/* Status type                                                            */
/* --------------------------------------------------------------------- */

/**
 * @brief Result type of the Home Assistant application service.
 *
 * #HA_APPLICATION_OK (0) is the only success code.
 */
typedef enum ha_application_status {
    HA_APPLICATION_OK = 0,                      /**< Success. */
    HA_APPLICATION_ERR_INVALID_ARGUMENT = -1,   /**< NULL/invalid argument. */
    HA_APPLICATION_ERR_NOT_INITIALIZED = -2,    /**< Operation before init. */
    HA_APPLICATION_ERR_ALREADY_INITIALIZED = -3 /**< init() while active. */
} ha_application_status_t;

/* --------------------------------------------------------------------- */
/* Integration operations (function-pointer table)                        */
/* --------------------------------------------------------------------- */

/**
 * @brief The `hq_integration`-facing operations the component needs.
 *
 * Both members mirror the `hq_integration.h` functions one-to-one; the
 * component only ever calls them through this table, which is what lets the
 * host test substitute the integration with a double.  The table is copied by
 * value at init and must stay valid (it is normally a `static const`).
 */
typedef struct ha_application_ops {
    /** @brief Publishes one state document (hq_integration_publish_state). */
    hq_integration_result_t (*publish_state)(const char *state_json);
    /** @brief Queries integration readiness (hq_integration_status). */
    hq_integration_result_t (*status)(hq_integration_status_t *out_status);
} ha_application_ops_t;

/**
 * @brief Clock provider (injectable for deterministic host tests).
 *
 * Returns the current time in milliseconds.  @c NULL selects the OSAL
 * monotonic clock (osal_task_get_time_ms()).
 */
typedef uint32_t (*ha_application_now_fn_t)(void);

/* --------------------------------------------------------------------- */
/* Configuration                                                          */
/* --------------------------------------------------------------------- */

/**
 * @brief Initialization configuration.
 *
 * Zero-valued optional timing fields select the documented defaults; the
 * periodic interval is clamped to its bounded range so no caller can program
 * an unbounded publish rate.
 */
typedef struct ha_application_config {
    /** Operations of the integration (required; both members non-NULL). */
    const ha_application_ops_t *ops;
    /** Periodic publication interval (ms); 0 = the profile default. */
    uint32_t telemetry_period_ms;
    /** Clock provider; NULL = the OSAL monotonic clock. */
    ha_application_now_fn_t now_ms;
} ha_application_config_t;

/* --------------------------------------------------------------------- */
/* Lifecycle                                                              */
/* --------------------------------------------------------------------- */

/**
 * @brief Initialize the state-document publisher.
 *
 * Called once, after the integration exists and before the first publication.
 * The module starts in the disconnected state: nothing is published until
 * #ha_application_on_connected().
 *
 * @param[in] config Non-NULL configuration whose @c ops is non-NULL and has
 *                   both members set.
 *
 * @return #HA_APPLICATION_OK on success,
 *         #HA_APPLICATION_ERR_INVALID_ARGUMENT for a NULL config/ops member,
 *         #HA_APPLICATION_ERR_ALREADY_INITIALIZED while already active,
 *         #HA_APPLICATION_ERR_NOT_INITIALIZED when the module lock cannot be
 *         created.
 */
ha_application_status_t ha_application_init(const ha_application_config_t *config);

/**
 * @brief Deinitialize the publisher.
 *
 * Idempotent.  Afterwards every operation except a fresh init() is a no-op and
 * nothing is published.  The lamp output is not touched.
 */
void ha_application_deinit(void);

/* --------------------------------------------------------------------- */
/* Publication triggers                                                   */
/* --------------------------------------------------------------------- */

/**
 * @brief Handle a ready integration session: publish the state document now.
 *
 * Must be called by the profile session once the integration reports
 * #HQ_INTEGRATION_CONNECTION_READY.  Marks the module connected and publishes
 * one document immediately (the connect publication), bypassing the periodic
 * rate limit: a document published moments earlier must not swallow the record
 * Home Assistant expects after a (re)connect.  Publishing still requires the
 * integration's own status query to report READY.
 */
void ha_application_on_connected(void);

/**
 * @brief Handle the loss of the integration session.
 *
 * Marks the module disconnected, so every later publication is suppressed at
 * the source until the next #ha_application_on_connected().  The lamp output
 * is not touched here (the D5 fail-off policy belongs to the profile).
 */
void ha_application_on_disconnected(void);

/**
 * @brief Publish after an applied state change.
 *
 * Must be called by the owner of the lamp state after a change was applied to
 * the output (for example a validated command, TASK-504A).  The document is
 * built from the applied lamp state, so the caller passes nothing.  Publishes
 * immediately (bypassing the periodic rate limit) and is suppressed while
 * disconnected.
 */
void ha_application_on_state_applied(void);

/**
 * @brief Periodic publication driver.
 *
 * Called by the application loop (the supervisor's cadence).  Publishes at most
 * one document per `telemetry_period_ms` while connected and does nothing
 * otherwise; repeated calls are therefore harmless.
 */
void ha_application_poll(void);

/* --------------------------------------------------------------------- */
/* State query                                                            */
/* --------------------------------------------------------------------- */

/**
 * @brief Is the module in its connected (publishing) state?
 *
 * @return true after #ha_application_on_connected() and before
 *         #ha_application_on_disconnected()/deinit().  It says nothing about
 *         the transport by itself: a publication additionally requires the
 *         integration status to report READY.
 */
bool ha_application_is_connected(void);

#ifdef __cplusplus
}
#endif

#endif /* HA_APPLICATION_H */
