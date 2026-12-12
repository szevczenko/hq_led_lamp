/**
 * @file ha_application.h
 * @brief Home Assistant application logic: the state document (TASK-504) and
 *        the command side (TASK-504A)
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
 * `light.on`, `light.brightness` (and, with #ha_application_config_t::rgb,
 * `light.rgb`: `[red, green, blue]`, each `0..HA_APPLICATION_LIGHT_COLOR_MAX`)
 * are read from the state actually applied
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
 * Commands
 * --------
 * `hq_integration.h` documents the two commands of the platform dimmable
 * light entity, and the platform adapter normalises the payload into a JSON
 * object before the callback runs:
 *
 * | Command | Payload | Effect |
 * | --- | --- | --- |
 * | `set_light` | `{"payload":"ON"}` / `{"payload":"OFF"}` (Home Assistant's own payload) or `{"on":true\|false}` | switches the lamp |
 * | `set_brightness` | `{"brightness":0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX}` | sets the brightness; 0 is off |
 * | `set_color` (only with #ha_application_config_t::rgb) | `{"red":0..255,"green":0..255,"blue":0..255}` | sets the colour; the power state and the brightness are unchanged; all three channels 0 is rejected |
 *
 * #ha_application_on_command() is the handler registered with
 * `hq_integration_on_command()`; it validates the payload (bounded length,
 * exact JSON types, integer brightness inside the discovered range), applies
 * an accepted state through lamp_control_apply_state() and always answers on
 * `.../cmd/<name>/res`, so Home Assistant either sees the confirmed state or a
 * reason.  Nothing is clamped: a value outside the range is rejected and the
 * lamp keeps its state.
 *
 * An accepted command on a single-channel build (or on an RGB build without
 * #ha_application_config_t::rgb) always leaves the RGB channels at full scale
 * (#HA_APPLICATION_RGB_CHANNEL_LEVEL): that light entity has no colour command,
 * so the brightness alone sets the output.  With `rgb` set, the colour the lamp
 * holds is kept by every command and only `set_color` changes it; a lamp that
 * holds no colour yet (the zeros lamp_control_init() leaves behind) uses full
 * scale on all three channels, i.e. white.  An RGB channel at 0 scales its duty
 * to 0, which would make every command answer `on:true` while the lamp stayed
 * dark, so the channel levels always come from the command path.
 *
 * The payload never reaches a log or the response: an accepted response
 * carries only the applied `light.on` / `light.brightness` / `pwm_duty`
 * values, and every rejection carries a fixed reason string.  No configuration
 * string, credential or certificate path is available to this module at all, so
 * a command can neither read nor echo a secret.
 *
 * Initial state (D5) and fail-off
 * ------------------------------
 * D5 keeps the "fail-off until the first valid command" policy: the lamp output
 * stays inactive until the first complete valid command of the boot.  The
 * posture is the one lamp_control_init() leaves behind (output inactive, no
 * barrier latched) and this module never energizes anything on its own, so the
 * only thing that can switch the lamp on is an accepted command; the
 * #ha_application_has_applied_command() flag is the document-level statement of
 * that.  Nothing is persisted, so a restart always comes up dark.
 *
 * #ha_application_on_disconnected() forces the output inactive on every
 * transport loss (lamp_control_force_inactive()), which also latches the lamp
 * fail-off barrier: a lamp that was on never survives a lost session, and a
 * command that arrives while the session is down cannot re-energize it.
 *
 * The barrier is *not* lifted by this module: under the Home Assistant profile
 * the only session-driven release is the `mqtt_cfg` bridge (D8 / TASK-504B),
 * which lifts it once the verified session is connected.  A command that
 * arrives while the barrier is still latched is answered with an error and not
 * applied (#LAMP_ERR_BLOCKED_BY_FAIL_OFF), which is exactly the fail-off
 * contract: the output stays off until the session that owns the lamp has
 * proven itself.
 *
 * Integration boundary
 * --------------------
 * The component never opens an MQTT connection, never names a broker topic and
 * never includes an integration implementation header.  It talks to the
 * header-only `hq_integration.h` contract through the small operations table
 * supplied at init, so
 *
 *   - the HA session (`main/session_homeassistant.c`, TASK-506) passes
 *     `hq_integration_publish_state` / `hq_integration_status` and registers
 *     #ha_application_on_command() with `hq_integration_on_command()`, and
 *   - the host test passes a double and asserts the exact document and the
 *     exact command responses.
 *
 * Threading
 * ---------
 *   - #ha_application_init() must be called once before the other calls;
 *     #ha_application_deinit() is its inverse and idempotent.
 *   - All module state is guarded by one OSAL mutex; every public operation is
 *     thread-safe.  The operations table is invoked with the module lock
 *     released, so a publication can never deadlock against a publish
 *     callback of the integration.
 *   - #ha_application_on_command() runs in the integration/transport context
 *     (the MQTT event loop).  It neither blocks on the transport nor calls back
 *     into the integration: it applies the lamp state and writes the response
 *     buffer, and the state publication itself is deferred to the supervisor
 *     through #ha_application_poll(), exactly like the platform
 *     `smart_home_ha` example.
 *
 * @note This component never calls `lamp_control_release_fail_off()`: the only
 *       session-driven release of the HA profile is the `mqtt_cfg` bridge
 *       (D8 / TASK-504B).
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

/* --------------------------------------------------------------------- */
/* Command constants                                                      */
/* --------------------------------------------------------------------- */

/**
 * @brief Upper bound (bytes, with NUL) of a command payload this module parses.
 *
 * The handler bounds every payload itself instead of trusting the integration:
 * the contract promises a bounded JSON object, but a longer input is rejected
 * before cJSON sees it (#HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES - 1
 * characters).  The platform adapter's own bound is larger, so this is the
 * binding limit of the product.
 */
#define HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES 256u

/**
 * @brief Upper bound (without NUL) of a command name this module accepts.
 *
 * Both platform command names are far shorter (`set_light`, `set_brightness`);
 * a longer name cannot be one of them and is rejected before any comparison.
 */
#define HA_APPLICATION_COMMAND_NAME_MAX_LEN 24u

/** @brief `set_light` command name of the platform light entity. */
#define HA_APPLICATION_COMMAND_SET_LIGHT "set_light"

/** @brief `set_brightness` command name of the platform light entity. */
#define HA_APPLICATION_COMMAND_SET_BRIGHTNESS "set_brightness"

/**
 * @brief `set_color` command name of the platform RGB light entity (only
 *        handled when #ha_application_config_t::rgb is set).
 */
#define HA_APPLICATION_COMMAND_SET_COLOR "set_color"

/** @brief Upper bound (inclusive) of every channel of `light.rgb` / `set_color`. */
#define HA_APPLICATION_LIGHT_COLOR_MAX HQ_INTEGRATION_LIGHT_COLOR_MAX

/**
 * @brief Minimum interval (ms) between two command-triggered state
 *        publications.
 *
 * A command is answered immediately, but its state document is published by
 * #ha_application_poll() (never from the transport thread) and at most once per
 * interval.  A burst of commands from a misbehaving client therefore produces
 * one publication per interval instead of one per command, and the last state
 * still reaches Home Assistant one poll after the burst.
 */
#define HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS 250u

/**
 * @brief Brightness a `set_light ON` command restores when the held brightness
 *        is 0 (documented default of the policy).
 *
 * Switching on a lamp whose brightness is 0 would produce an "on" light that is
 * electrically off, which Home Assistant cannot show, so the on command
 * restores a usable brightness.  The profile may override the value through the
 * product policy symbol CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT (the ESP32
 * build does; a configured 0 selects this default, because 0 cannot switch a
 * lamp on).  This is the same rule the platform `smart_home_ha` example
 * applies.
 */
#define HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT 100u

/**
 * @brief Channel level an accepted command leaves on every RGB channel.
 *
 * The platform light entity has no colour command, so a command names a power
 * state and a brightness only.  An RGB build scales each channel by its own
 * level (`(brightness * level + 127) / 255`, `lamp_control.c`) and
 * lamp_control_init() starts every channel at 0, so the channel levels have to
 * come from the command path or the applied duty is 0 on every channel and the
 * lamp never lights.  Full scale on all three is white at the commanded
 * brightness — the level the ThingsBoard profile and the product's own
 * indicator/blink states use.
 */
#define HA_APPLICATION_RGB_CHANNEL_LEVEL 255u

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
    /**
     * The lamp has a colour output (`CONFIG_KLC_LAMP_TYPE_RGB`): the state
     * document carries `light.rgb`, the `set_color` command is handled and a
     * command that does not name a colour keeps the held one.  False keeps
     * the white-at-brightness behaviour of a single-channel lamp.  It must
     * match `hq_integration_config_t::rgb_light` of the integration, which
     * is what makes Home Assistant offer the colour picker.
     */
    bool rgb;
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
 * the source until the next #ha_application_on_connected(), and forces the lamp
 * output inactive through lamp_control_force_inactive() (the fail-off contract
 * of D5: whatever the lamp was showing, a lost session leaves it dark and
 * latches the barrier).  A command that arrives afterwards is rejected with
 * `fail-off latched` and never re-energizes the output; the barrier is lifted
 * again only by the session owner (the `mqtt_cfg` bridge, D8 / TASK-504B), never
 * by this module and never by a command.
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
 * otherwise; repeated calls are therefore harmless.  This is also the only
 * place a command-triggered document is published: a command answer marks the
 * document due, and the next poll publishes it (rate limited to
 * #HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS, and still at most once per
 * `telemetry_period_ms`).
 */
void ha_application_poll(void);

/* --------------------------------------------------------------------- */
/* Commands                                                               */
/* --------------------------------------------------------------------- */

/**
 * @brief Command handler of the platform light entity.
 *
 * Registered by the profile session with `hq_integration_on_command()` (the
 * `user_data` pointer is unused and may be NULL).  Handles `set_light`
 * (`ON`/`OFF`, delivered as `{"payload":"ON"|"OFF"}` or `{"on":true|false}`)
 * and `set_brightness` (`{"brightness":0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX}`)
 * and always writes a response, which the integration publishes on
 * `.../cmd/<name>/res`.
 *
 * Contract per command:
 *   - the name and the payload are length-bounded before any parsing
 *     (#HA_APPLICATION_COMMAND_NAME_MAX_LEN /
 *     #HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES); an oversized payload is
 *     rejected with `payload too large`,
 *   - the payload must be a JSON object with the documented members of the
 *     exact JSON types; brightness must be an integer inside the discovered
 *     range and is never clamped,
 *   - an accepted command is applied through lamp_control_apply_state(); the
 *     success response carries the state that was actually applied, so a
 *     response never precedes the hardware,
 *   - a rejected command leaves the lamp state unchanged (the output is off or
 *     keeps its last accepted state, per the lamp fail-off contract),
 *   - a duplicate of the currently applied state is answered `"applied":false`
 *     and does not touch the hardware,
 *   - a command while a fail-off barrier is latched is answered with
 *     `fail-off latched` and not applied (#LAMP_ERR_BLOCKED_BY_FAIL_OFF),
 *   - the command never lifts the fail-off barrier itself (D8): a rejected
 *     command is retried by Home Assistant once the session owner released it.
 *
 * Runs in the integration/transport context: it never blocks on the transport,
 * never calls back into the integration and never publishes a state document
 * itself (the answer marks one due for #ha_application_poll()).
 *
 * @param[in]  command       The command being delivered (valid only now).
 * @param[out] response_json Buffer receiving the JSON response.
 * @param[in]  response_size Size of @p response_json in bytes.
 * @param[in]  user_data     Unused (supplied to hq_integration_on_command()).
 *
 * @return #HQ_INTEGRATION_COMMAND_ACCEPTED for a command that was applied
 *         (including the duplicate answer), #HQ_INTEGRATION_COMMAND_REJECTED
 *         for every rejected command, and #HQ_INTEGRATION_COMMAND_UNHANDLED for
 *         an unknown command name or a malformed callback argument (nothing is
 *         published then, so a foreign entity's command is never answered with
 *         a light response).
 */
hq_integration_command_result_t
ha_application_on_command(const hq_integration_command_t *command,
                          char *response_json, size_t response_size,
                          void *user_data);

/**
 * @brief Has a complete valid command been applied since init()?
 *
 * The D5 initial-state flag: false until the first command was applied to the
 * lamp, which is the document-level statement of "the output was not energized
 * by anything but a command".  A disconnect does not clear it (the output is
 * forced inactive, but the boot did receive its first command).
 */
bool ha_application_has_applied_command(void);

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
