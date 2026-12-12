/**
 * @file ha_application.c
 * @brief Home Assistant application logic: the state document (TASK-504) and
 *        the command side (TASK-504A)
 *
 * See ha_application.h for the normative contract.  Implementation notes:
 *
 *   - the module owns no transport.  Every integration call goes through the
 *     operations table handed to init(), so the production session passes
 *     `hq_integration_publish_state` / `hq_integration_status` and the host
 *     test passes a double,
 *   - the document is built from the state actually applied to the lamp
 *     (lamp_control_get_applied_state()), never from a requested value, so
 *     Home Assistant sees the real output,
 *   - publication is suppressed twice over: the module's own connected flag
 *     (connect/disconnect glue) and, on every attempt, the integration status
 *     query, which must report HQ_INTEGRATION_CONNECTION_READY.  Nothing is
 *     queued or retried while disconnected,
 *   - the periodic publish is rate-limited by `telemetry_period_ms` through a
 *     next-due timestamp, advanced on every attempt so a failing publish (a
 *     busy transport, an overflow) cannot turn poll() into a publish storm,
 *   - the record is serialized into a bounded stack buffer; a serialization
 *     overflow is logged and the publish is suppressed rather than emitting
 *     truncated JSON,
 *   - one OSAL mutex guards all module state.  It is never held while an
 *     operation of the table runs: the integration publishes from its own
 *     context and must not be able to deadlock against this module.
 *
 * Command side (TASK-504A)
 * ------------------------
 *   - ha_application_on_command() is the `hq_integration_on_command()` handler.
 *     It runs on the transport thread, so it applies the lamp state and writes
 *     the response buffer but never publishes a document: the answer marks one
 *     due and the supervisor's ha_application_poll() emits it, rate limited
 *     (the same rule the platform `smart_home_ha` example follows),
 *   - every bound is checked before anything is parsed (command name, payload
 *     length) and every payload member before anything is applied (JSON type,
 *     integer brightness, brightness range), so a malformed or hostile payload
 *     can only ever produce a rejection,
 *   - an accepted command is applied through lamp_control_apply_state(); the
 *     success answer is built from the state that was actually applied, so a
 *     success is never reported before the hardware,
 *   - a duplicate of the state the output already holds is answered without
 *     touching the lamp (`"applied":false`), which keeps a retransmitted
 *     command from re-energizing anything,
 *   - the fail-off barrier is honoured, never bypassed: a command while it is
 *     latched is answered with `fail-off latched` and not applied.  This module
 *     never calls lamp_control_release_fail_off() (D8: the `mqtt_cfg` bridge,
 *     TASK-504B, owns the only session-driven release) and latches the barrier
 *     itself only through lamp_control_force_inactive() on a disconnect (D5),
 *   - secret exclusion is structural: the module holds no configuration string,
 *     no credential and no certificate path, so no command can read one, and
 *     the response/rejection strings are fixed literals - no part of a payload
 *     is ever echoed back.
 */

#include "ha_application.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "lamp_control.h"
#include "osal_log.h"
#include "osal_mutex.h"
#include "osal_task.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

/* --------------------------------------------------------------------- */
/* Internal constants                                                     */
/* --------------------------------------------------------------------- */

/**
 * @brief Periodic publication interval of the profile (ms).
 *
 * CONFIG_KLC_TELEMETRY_PERIOD_MS is the product policy symbol and is reused
 * verbatim under the Home Assistant profile (TASK-504 requirement); the
 * bounded default applies to host builds, where the ESP-IDF Kconfig symbol
 * does not exist.
 */
#ifdef CONFIG_KLC_TELEMETRY_PERIOD_MS
#define HA_APPLICATION_PROFILE_TELEMETRY_PERIOD_MS \
    ((uint32_t)CONFIG_KLC_TELEMETRY_PERIOD_MS)
#else
#define HA_APPLICATION_PROFILE_TELEMETRY_PERIOD_MS \
    HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS
#endif

/**
 * @brief Brightness `set_light ON` restores when the held brightness is 0.
 *
 * CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT is the product policy symbol and is
 * reused verbatim under the Home Assistant profile; a configured 0 cannot
 * switch a lamp on, so it falls back to the documented default.
 */
#ifdef CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT
#define HA_APPLICATION_PROFILE_DEFAULT_BRIGHTNESS \
    ((uint8_t)(CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT) != 0u \
         ? (uint8_t)(CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT) \
         : (uint8_t)HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT)
#else
#define HA_APPLICATION_PROFILE_DEFAULT_BRIGHTNESS \
    ((uint8_t)HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT)
#endif

/* --------------------------------------------------------------------- */
/* Internal module state                                                  */
/* --------------------------------------------------------------------- */

typedef struct ha_app_module {
    bool                 initialized;
    bool                 connected;
    bool                 rgb;       /**< The lamp has a colour (config->rgb). */
    ha_application_ops_t ops;
    uint32_t             telemetry_period_ms;
    ha_application_now_fn_t now_ms;
    uint32_t             last_publish_ms;
    osal_mutex_id_t      lock;

    /* Command side (TASK-504A). */
    bool                 has_applied_command; /**< D5: a command reached the lamp. */
    bool                 command_publish_due; /**< poll() owes a document. */
    uint32_t             last_command_publish_ms;
} ha_app_module_t;

static ha_app_module_t s_ha;

/** @brief Document values captured under the module lock. */
typedef struct ha_app_snapshot {
    bool        on;
    uint8_t     brightness; /* 0..HA_APPLICATION_LIGHT_BRIGHTNESS_MAX */
    uint8_t     rgb[3];     /* effective colour, see ha_app_effective_colour() */
    lamp_duty_t duty;       /* LAMP_DUTY_MIN..LAMP_DUTY_MAX */
    uint32_t    uptime_ms;
} ha_app_snapshot_t;

/**
 * @brief The colour an RGB lamp shows (or would show when switched on).
 *
 * lamp_control_init() leaves every channel at 0, which is "no colour held yet":
 * the first command then uses full scale on all three channels (white), the
 * same level a lamp without a colour command always uses.  Any other applied
 * record is the held colour, so a lamp switched off and on again returns to it.
 */
static void ha_app_effective_colour(const lamp_applied_state_t *applied,
                                    uint8_t out[3])
{
    if ((applied->red == 0u) && (applied->green == 0u) &&
        (applied->blue == 0u))
    {
        out[0] = (uint8_t)HA_APPLICATION_RGB_CHANNEL_LEVEL;
        out[1] = (uint8_t)HA_APPLICATION_RGB_CHANNEL_LEVEL;
        out[2] = (uint8_t)HA_APPLICATION_RGB_CHANNEL_LEVEL;
        return;
    }
    out[0] = applied->red;
    out[1] = applied->green;
    out[2] = applied->blue;
}

/* --------------------------------------------------------------------- */
/* Helpers                                                                */
/* --------------------------------------------------------------------- */

/**
 * @brief Current monotonic time in milliseconds.
 *
 * The injected provider when one is configured (deterministic tests), the OSAL
 * monotonic clock otherwise.  The same value feeds the periodic rate limit and
 * the `uptime_ms` member, so both are driven by one clock.
 */
static uint32_t ha_app_now_ms(void)
{
    if (s_ha.now_ms != NULL)
    {
        return s_ha.now_ms();
    }
    return osal_task_get_time_ms();
}

/** @brief Clamp a configured interval into its documented bounds. */
static uint32_t ha_app_bounded_period(uint32_t period_ms)
{
    if (period_ms == 0u)
    {
        period_ms = HA_APPLICATION_PROFILE_TELEMETRY_PERIOD_MS;
    }
    if (period_ms < HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS)
    {
        return HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS;
    }
    if (period_ms > HA_APPLICATION_TELEMETRY_PERIOD_MAX_MS)
    {
        return HA_APPLICATION_TELEMETRY_PERIOD_MAX_MS;
    }
    return period_ms;
}

/**
 * @brief Has the periodic interval elapsed since @p last_ms?
 *
 * The elapsed-time form of the comparison is wrap-safe on a 32-bit monotonic
 * clock: a single wrap moves both operands and the difference stays correct.
 */
static bool ha_app_period_elapsed(uint32_t now, uint32_t last_ms,
                                  uint32_t period_ms)
{
    return (uint32_t)(now - last_ms) >= period_ms;
}

/**
 * @brief Capture the values the document reports.
 *
 * Called with the module lock held.  The lamp is the source of truth; a lamp
 * that refuses to report its applied state (not initialized, hardware gone) is
 * reported as the safe electrical-off record instead of a stale value.
 *
 * @return false when the applied state violates the published contract (a
 *         brightness outside 0..HA_APPLICATION_LIGHT_BRIGHTNESS_MAX), which
 *         suppresses the publication: Home Assistant must never be told a
 *         brightness its discovered range cannot express.
 */
static bool ha_app_capture_locked(ha_app_snapshot_t *out)
{
    lamp_applied_state_t applied;

    memset(&applied, 0, sizeof(applied));
    if (lamp_control_get_applied_state(&applied) != LAMP_OK)
    {
        memset(&applied, 0, sizeof(applied));
        applied.power = false;
        applied.brightness_percent = 0u;
        applied.output_active = false;
    }

    if (applied.brightness_percent > HA_APPLICATION_LIGHT_BRIGHTNESS_MAX)
    {
        osal_log_error("[ha_app] applied brightness %u outside the published "
                       "range 0..%u; publish suppressed",
                       (unsigned)applied.brightness_percent,
                       (unsigned)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
        return false;
    }

    out->on = applied.output_active;
    out->brightness = applied.brightness_percent;
    ha_app_effective_colour(&applied, out->rgb);
    out->duty = LAMP_DUTY_MIN;
    if (applied.output_active &&
        (lamp_duty_from_brightness(applied.brightness_percent, &out->duty) !=
         LAMP_OK))
    {
        out->duty = LAMP_DUTY_MIN;
    }
    out->uptime_ms = ha_app_now_ms();
    return true;
}

/**
 * @brief Ask the integration whether the session is usable for publishing.
 *
 * Called with the module lock released, after the module's own connect glue
 * was found to agree.  The glue alone is not enough: it can lag behind the
 * transport (a reconnect the profile has not observed yet), and only the
 * integration knows whether its discovery documents were published, i.e.
 * whether Home Assistant is able to read a document at all.
 */
static bool ha_app_integration_ready(const ha_application_ops_t *ops)
{
    hq_integration_status_t status;

    if ((ops->status == NULL) || (ops->publish_state == NULL))
    {
        return false;
    }

    memset(&status, 0, sizeof(status));
    if (ops->status(&status) != HQ_INTEGRATION_OK)
    {
        return false;
    }
    return status.initialized &&
           (status.connection == HQ_INTEGRATION_CONNECTION_READY);
}

/**
 * @brief Build and publish one state document.
 *
 * Called with the module lock released by every trigger (connect, applied
 * change, periodic).  The publication is suppressed when the module is not
 * connected, when the integration does not report
 * #HQ_INTEGRATION_CONNECTION_READY, when the lamp cannot provide a document
 * inside the published range and when the serialization would overflow.
 */
static void ha_app_publish_document(void)
{
    ha_application_ops_t ops;
    ha_app_snapshot_t snap;
    hq_integration_result_t result;
    char buf[HA_APPLICATION_STATE_MAX_BYTES];
    char rgb_member[32];
    bool rgb;
    int written;

    rgb_member[0] = '\0';
    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized || !s_ha.connected)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    ops = s_ha.ops;
    rgb = s_ha.rgb;
    if (!ha_app_capture_locked(&snap))
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    osal_mutex_give(s_ha.lock);

    if (!ha_app_integration_ready(&ops))
    {
        return;
    }

    if (rgb)
    {
        (void)snprintf(rgb_member, sizeof(rgb_member), ",\"rgb\":[%u,%u,%u]",
                       (unsigned)snap.rgb[0], (unsigned)snap.rgb[1],
                       (unsigned)snap.rgb[2]);
    }

    written = snprintf(buf, sizeof(buf),
                       "{\"light\":{\"on\":%s,\"brightness\":%u%s},"
                       "\"state\":\"%s\","
                       "\"uptime_ms\":%lu,"
                       "\"pwm_duty\":%lu,"
                       "\"connection_state\":\"%s\"}",
                       snap.on ? "true" : "false",
                       (unsigned)snap.brightness,
                       rgb_member,
                       HA_APPLICATION_CONNECTION_STATE_ONLINE,
                       (unsigned long)snap.uptime_ms,
                       (unsigned long)snap.duty,
                       HA_APPLICATION_CONNECTION_STATE_ONLINE);
    if ((written < 0) || ((size_t)written >= sizeof(buf)))
    {
        osal_log_error("[ha_app] state document serialization overflow "
                       "(%d bytes > %u); publish suppressed",
                       written, (unsigned)sizeof(buf));
        return;
    }

    result = ops.publish_state(buf);
    if (result != HQ_INTEGRATION_OK)
    {
        /* Best-effort: the next trigger re-attempts; nothing is queued. */
        osal_log_warning("[ha_app] state publication failed (%d)",
                         (int)result);
    }
}

/**
 * @brief Force the lamp output inactive and log a failure.
 *
 * The single fail-off entry point of this module: the D5 baseline at init and
 * every transport loss.  A failed fail-off is logged and not retried here; the
 * lamp keeps its barrier state, so the next owner action re-attempts.
 */
static void ha_app_force_inactive(const char *reason)
{
    lamp_status_t status = lamp_control_force_inactive();

    if (status != LAMP_OK)
    {
        osal_log_error("[ha_app] fail-off (%s) could not force the output off: "
                       "%d", reason, (int)status);
    }
}

/* --------------------------------------------------------------------- */
/* Command side (TASK-504A)                                               */
/* --------------------------------------------------------------------- */

/*
 * Every published response and rejection is a JSON object built here.  All
 * strings in it are fixed literals: no member of a command payload and no
 * configuration string is ever echoed, so a response can leak nothing, and the
 * rejections cannot be used as a reflection channel.
 */
#define HA_APPLICATION_REASON_NOT_READY "not initialized"
#define HA_APPLICATION_REASON_OVERSIZE "payload too large"
#define HA_APPLICATION_REASON_INVALID "invalid payload"
#define HA_APPLICATION_REASON_MISSING "missing payload member"
#define HA_APPLICATION_REASON_TYPE "wrong type"
#define HA_APPLICATION_REASON_RANGE "out of range"
#define HA_APPLICATION_REASON_HARDWARE "hardware failure"
#define HA_APPLICATION_REASON_BLOCKED "fail-off latched"
#define HA_APPLICATION_REASON_BLACK "all channels zero"

/** @brief Payload classification of one command. */
typedef enum ha_app_parse {
    HA_APP_PARSE_OK = 0,
    HA_APP_PARSE_INVALID,  /**< Not a JSON object, or an unsupported member value. */
    HA_APP_PARSE_MISSING,  /**< The required member is absent. */
    HA_APP_PARSE_TYPE,     /**< The member has the wrong JSON type. */
    HA_APP_PARSE_RANGE,    /**< A numeric member is outside its documented range. */
    HA_APP_PARSE_COLOUR_RANGE, /**< A colour channel is outside 0..255. */
    HA_APP_PARSE_BLACK     /**< The colour has all three channels at 0. */
} ha_app_parse_t;

/** @brief Write a rejection response and return the matching command result. */
static hq_integration_command_result_t ha_app_respond_error(char *response_json,
                                                            size_t response_size,
                                                            const char *reason)
{
    if ((response_json != NULL) && (response_size > 0u))
    {
        (void)snprintf(response_json, response_size,
                       "{\"ok\":false,\"error\":\"%s\"}", reason);
    }
    return HQ_INTEGRATION_COMMAND_REJECTED;
}

/** @brief Write the out-of-range rejection (the discovered range is the answer). */
static hq_integration_command_result_t ha_app_respond_range_error(
    char *response_json, size_t response_size, int max)
{
    if ((response_json != NULL) && (response_size > 0u))
    {
        (void)snprintf(response_json, response_size,
                       "{\"ok\":false,\"error\":\"%s\",\"min\":0,\"max\":%d}",
                       HA_APPLICATION_REASON_RANGE, max);
    }
    return HQ_INTEGRATION_COMMAND_REJECTED;
}

/** @brief Map a parse result onto its rejection response. */
static hq_integration_command_result_t ha_app_respond_parse_error(
    ha_app_parse_t parsed, char *response_json, size_t response_size)
{
    switch (parsed)
    {
    case HA_APP_PARSE_OK:
        return HQ_INTEGRATION_COMMAND_ACCEPTED;
    case HA_APP_PARSE_MISSING:
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_MISSING);
    case HA_APP_PARSE_TYPE:
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_TYPE);
    case HA_APP_PARSE_RANGE:
        return ha_app_respond_range_error(
            response_json, response_size,
            (int)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
    case HA_APP_PARSE_COLOUR_RANGE:
        return ha_app_respond_range_error(
            response_json, response_size, (int)HA_APPLICATION_LIGHT_COLOR_MAX);
    case HA_APP_PARSE_BLACK:
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_BLACK);
    case HA_APP_PARSE_INVALID:
    default:
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_INVALID);
    }
}

/**
 * @brief Write the success response for the state the lamp actually reports.
 *
 * @p applied_changed distinguishes a state this command applied from a
 * duplicate of the state the output already held; the duplicate answer is still
 * a success (the client asked for what the device already does) but says so.
 */
static hq_integration_command_result_t ha_app_respond_applied(
    char *response_json, size_t response_size,
    const lamp_applied_state_t *applied, bool applied_changed)
{
    lamp_duty_t duty = LAMP_DUTY_MIN;
    char rgb_member[32];

    rgb_member[0] = '\0';
    if (s_ha.rgb)
    {
        uint8_t rgb[3];

        ha_app_effective_colour(applied, rgb);
        (void)snprintf(rgb_member, sizeof(rgb_member), ",\"rgb\":[%u,%u,%u]",
                       (unsigned)rgb[0], (unsigned)rgb[1], (unsigned)rgb[2]);
    }

    if (applied->output_active &&
        (lamp_duty_from_brightness(applied->brightness_percent, &duty) !=
         LAMP_OK))
    {
        duty = LAMP_DUTY_MIN;
    }

    if ((response_json != NULL) && (response_size > 0u))
    {
        if (applied_changed)
        {
            (void)snprintf(response_json, response_size,
                           "{\"ok\":true,\"on\":%s,\"brightness\":%u,"
                           "\"pwm_duty\":%lu%s}",
                           applied->output_active ? "true" : "false",
                           (unsigned)applied->brightness_percent,
                           (unsigned long)duty, rgb_member);
        }
        else
        {
            (void)snprintf(response_json, response_size,
                           "{\"ok\":true,\"applied\":false,\"on\":%s,"
                           "\"brightness\":%u,\"pwm_duty\":%lu%s}",
                           applied->output_active ? "true" : "false",
                           (unsigned)applied->brightness_percent,
                           (unsigned long)duty, rgb_member);
        }
    }
    return HQ_INTEGRATION_COMMAND_ACCEPTED;
}

/**
 * @brief Parse the `set_light` payload into a requested power state.
 *
 * Accepts the two shapes the platform contract documents for this command:
 * Home Assistant's own payload, normalised by the adapter into
 * `{"payload":"ON"|"OFF"}`, and the object form `{"on":true|false}` a client
 * that publishes the state document directly sends.  Only the documented value
 * set is accepted: anything else is a rejection, never a silent "off".
 */
static ha_app_parse_t ha_app_parse_light(const cJSON *root, bool *out_on)
{
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(root, "on");

    if (member != NULL)
    {
        if (cJSON_IsBool(member))
        {
            *out_on = cJSON_IsTrue(member);
            return HA_APP_PARSE_OK;
        }
        if (cJSON_IsNumber(member) &&
            ((member->valuedouble == 0.0) || (member->valuedouble == 1.0)))
        {
            *out_on = member->valuedouble != 0.0;
            return HA_APP_PARSE_OK;
        }
        return HA_APP_PARSE_TYPE;
    }

    member = cJSON_GetObjectItemCaseSensitive(root, "payload");
    if (member == NULL)
    {
        return HA_APP_PARSE_MISSING;
    }
    if (!cJSON_IsString(member) || (member->valuestring == NULL))
    {
        return HA_APP_PARSE_TYPE;
    }
    if ((strcmp(member->valuestring, "ON") == 0) ||
        (strcmp(member->valuestring, "true") == 0) ||
        (strcmp(member->valuestring, "1") == 0))
    {
        *out_on = true;
        return HA_APP_PARSE_OK;
    }
    if ((strcmp(member->valuestring, "OFF") == 0) ||
        (strcmp(member->valuestring, "false") == 0) ||
        (strcmp(member->valuestring, "0") == 0))
    {
        *out_on = false;
        return HA_APP_PARSE_OK;
    }
    return HA_APP_PARSE_INVALID;
}

/**
 * @brief Parse the `set_brightness` payload into a requested brightness.
 *
 * The member must be present and a JSON number whose value is an integer inside
 * `0..HA_APPLICATION_LIGHT_BRIGHTNESS_MAX`.  A fractional value is rejected
 * (never truncated) and an out-of-range one is rejected (never clamped): the
 * discovery document advertises the range, so a value outside it is a broken
 * client, and Home Assistant would otherwise show a value the device does not
 * hold.
 */
static ha_app_parse_t ha_app_parse_brightness(const cJSON *root, uint8_t *out)
{
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(root, "brightness");

    if (member == NULL)
    {
        return HA_APP_PARSE_MISSING;
    }
    if (!cJSON_IsNumber(member))
    {
        return HA_APP_PARSE_TYPE;
    }
    if ((member->valuedouble < 0.0) ||
        (member->valuedouble > (double)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX))
    {
        return HA_APP_PARSE_RANGE;
    }
    /* Integer only: 42.5 % is not a brightness the lamp can hold. */
    if ((double)member->valueint != member->valuedouble)
    {
        return HA_APP_PARSE_RANGE;
    }
    *out = (uint8_t)member->valueint;
    return HA_APP_PARSE_OK;
}

/**
 * @brief Parse the `set_color` payload into three channel levels.
 *
 * Every channel must be present, a JSON number and an integer inside
 * `0..HA_APPLICATION_LIGHT_COLOR_MAX` (never clamped or truncated).  Three
 * zero channels are rejected: such a colour would leave a lamp that reports
 * `on` electrically dark, which Home Assistant cannot show.
 */
static ha_app_parse_t ha_app_parse_colour(const cJSON *root, uint8_t out[3])
{
    static const char *const keys[3] = { "red", "green", "blue" };

    for (size_t index = 0u; index < 3u; index++)
    {
        const cJSON *member = cJSON_GetObjectItemCaseSensitive(root, keys[index]);

        if (member == NULL)
        {
            return HA_APP_PARSE_MISSING;
        }
        if (!cJSON_IsNumber(member))
        {
            return HA_APP_PARSE_TYPE;
        }
        if ((member->valuedouble < 0.0) ||
            (member->valuedouble > (double)HA_APPLICATION_LIGHT_COLOR_MAX) ||
            ((double)member->valueint != member->valuedouble))
        {
            return HA_APP_PARSE_COLOUR_RANGE;
        }
        out[index] = (uint8_t)member->valueint;
    }

    if ((out[0] == 0u) && (out[1] == 0u) && (out[2] == 0u))
    {
        return HA_APP_PARSE_BLACK;
    }
    return HA_APP_PARSE_OK;
}

/**
 * @brief Read the applied state, falling back to the safe off record.
 *
 * The lamp is the source of truth; a lamp that cannot report its state (not
 * initialized, hardware gone) is treated as the electrically-off record, which
 * is what the fail-off contract promises, so a command is still evaluated on a
 * truthful baseline.
 */
static void ha_app_read_applied(lamp_applied_state_t *out)
{
    memset(out, 0, sizeof(*out));
    if (lamp_control_get_applied_state(out) == LAMP_OK)
    {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->power = false;
    out->brightness_percent = 0u;
    out->output_active = false;
}

/**
 * @brief Apply a validated command and answer with the applied state.
 *
 * Serialized with the module lock so a concurrent disconnect (which latches the
 * fail-off barrier) and this apply cannot interleave; lamp_control never calls
 * back into this module, so holding the lock across the apply is safe.
 *
 * The requested state is built from the applied one, so a command touches only
 * the members it names: `set_light` changes the power state and leaves the
 * brightness alone (a lamp switched off and on again returns to the brightness
 * the user picked), and `set_brightness` changes the brightness only.  Every
 * RGB channel of a build without a colour output is left at full scale
 * (#HA_APPLICATION_RGB_CHANNEL_LEVEL): the platform light entity commands the
 * power state and the brightness only, and a channel left at the
 * lamp_control_init() zero would scale the duty to 0 and keep the lamp dark.
 * With a colour output (`s_ha.rgb`) the held colour is kept (white when none is
 * held yet) and only an explicit @p colour changes it.
 *
 * A command that asks for the state the output already holds is answered
 * without touching the hardware, so a retransmitted command cannot re-energize
 * anything and cannot produce a second state publication.
 *
 * @param colour Three channel levels to apply, or NULL to keep the held colour.
 */
static hq_integration_command_result_t ha_app_apply_command(
    bool power, uint8_t brightness, const uint8_t *colour, char *response_json,
    size_t response_size)
{
    lamp_applied_state_t applied;
    lamp_state_t desired;
    lamp_status_t status;
    uint8_t held_colour[3];
    bool changed;
    bool duplicate;

    memset(&applied, 0, sizeof(applied));
    memset(&desired, 0, sizeof(desired));

    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized)
    {
        osal_mutex_give(s_ha.lock);
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_NOT_READY);
    }

    ha_app_read_applied(&applied);
    ha_app_effective_colour(&applied, held_colour);

    desired.power = power;
    desired.brightness_percent = brightness;
    /* Without a colour output the channels always hold full scale and the
     * commanded brightness alone sets the output.  Preserving the applied
     * record instead would keep the zeros lamp_control_init() leaves behind,
     * which scale the duty to 0 on every channel of an RGB build
     * (lamp_control.c applies (brightness * level + 127) / 255 per channel). */
    if (!s_ha.rgb)
    {
        desired.red = HA_APPLICATION_RGB_CHANNEL_LEVEL;
        desired.green = HA_APPLICATION_RGB_CHANNEL_LEVEL;
        desired.blue = HA_APPLICATION_RGB_CHANNEL_LEVEL;
    }
    else
    {
        const uint8_t *levels = (colour != NULL) ? colour : held_colour;

        desired.red = levels[0];
        desired.green = levels[1];
        desired.blue = levels[2];
    }

    duplicate = (applied.power == desired.power) &&
                (applied.brightness_percent == desired.brightness_percent) &&
                (applied.output_active ==
                 (desired.power && (desired.brightness_percent > 0u)));
    if (duplicate && s_ha.rgb)
    {
        duplicate = (held_colour[0] == desired.red) &&
                    (held_colour[1] == desired.green) &&
                    (held_colour[2] == desired.blue);
    }

    changed = false;
    if (!duplicate)
    {
        status = lamp_control_apply_state(&desired, &applied);
        if (status == LAMP_OK)
        {
            changed = true;
        }
        else if (status == LAMP_ERR_BLOCKED_BY_FAIL_OFF)
        {
            /* The barrier is latched (a transport loss forced the output
             * inactive): the command is answered and never applied.  Only the
             * session owner releases the barrier (D8 / TASK-504B). */
            osal_mutex_give(s_ha.lock);
            osal_log_warning("[ha_app] command rejected: fail-off barrier is "
                             "latched");
            return ha_app_respond_error(response_json, response_size,
                                        HA_APPLICATION_REASON_BLOCKED);
        }
        else
        {
            osal_mutex_give(s_ha.lock);
            osal_log_error("[ha_app] lamp apply failed (%d); command rejected",
                           (int)status);
            return ha_app_respond_error(response_json, response_size,
                                        HA_APPLICATION_REASON_HARDWARE);
        }
    }

    /* D5: the first complete valid command is what makes the lamp output
     * reachable from Home Assistant. */
    s_ha.has_applied_command = true;
    if (changed)
    {
        /* The document is published by the supervisor (poll()), never from this
         * transport-context callback. */
        s_ha.command_publish_due = true;
    }
    osal_mutex_give(s_ha.lock);

    if (changed)
    {
        if (s_ha.rgb)
        {
            osal_log_info("[ha_app] command applied: on=%s brightness=%u "
                          "rgb=%u,%u,%u",
                          applied.output_active ? "on" : "off",
                          (unsigned)applied.brightness_percent,
                          (unsigned)desired.red, (unsigned)desired.green,
                          (unsigned)desired.blue);
        }
        else
        {
            osal_log_info("[ha_app] command applied: on=%s brightness=%u",
                          applied.output_active ? "on" : "off",
                          (unsigned)applied.brightness_percent);
        }
    }

    return ha_app_respond_applied(response_json, response_size, &applied,
                                  changed);
}

hq_integration_command_result_t
ha_application_on_command(const hq_integration_command_t *command,
                          char *response_json, size_t response_size,
                          void *user_data)
{
    ha_app_parse_t parsed;
    cJSON *root;
    size_t payload_len;
    bool power = false;
    uint8_t brightness = 0u;
    uint8_t colour[3] = { 0u, 0u, 0u };
    bool colour_command;

    (void)user_data;

    if ((command == NULL) || (command->name == NULL))
    {
        return HQ_INTEGRATION_COMMAND_UNHANDLED;
    }

    /* Bounds before anything else: a name that cannot be one of the platform
     * commands is not this entity's command at all. */
    if (strlen(command->name) > HA_APPLICATION_COMMAND_NAME_MAX_LEN)
    {
        return HQ_INTEGRATION_COMMAND_UNHANDLED;
    }

    /* `set_color` belongs to the RGB light only: a build without a colour
     * output never advertised it, so the name stays unhandled there. */
    colour_command = s_ha.rgb &&
                     (strcmp(command->name, HA_APPLICATION_COMMAND_SET_COLOR) == 0);

    if ((strcmp(command->name, HA_APPLICATION_COMMAND_SET_LIGHT) != 0) &&
        (strcmp(command->name, HA_APPLICATION_COMMAND_SET_BRIGHTNESS) != 0) &&
        !colour_command)
    {
        return HQ_INTEGRATION_COMMAND_UNHANDLED;
    }

    if ((command->payload_json == NULL) ||
        (command->payload_json[0] == '\0'))
    {
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_INVALID);
    }

    payload_len = strlen(command->payload_json);
    if (payload_len >= HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES)
    {
        osal_log_warning("[ha_app] command '%s' payload too large (%u bytes)",
                         command->name, (unsigned)payload_len);
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_OVERSIZE);
    }

    root = cJSON_Parse(command->payload_json);
    if (!cJSON_IsObject(root))
    {
        cJSON_Delete(root);
        return ha_app_respond_error(response_json, response_size,
                                    HA_APPLICATION_REASON_INVALID);
    }

    if (strcmp(command->name, HA_APPLICATION_COMMAND_SET_LIGHT) == 0)
    {
        parsed = ha_app_parse_light(root, &power);
        if (parsed != HA_APP_PARSE_OK)
        {
            cJSON_Delete(root);
            return ha_app_respond_parse_error(parsed, response_json,
                                              response_size);
        }
        cJSON_Delete(root);

        /* `set_light` commands the power state only: the brightness the lamp
         * holds is kept, so switching off and on again returns to the level the
         * user picked (Home Assistant's light entity sends the brightness
         * separately, on its own command topic).  The one exception is a lamp
         * switched on at brightness 0: it would be "on" and electrically off,
         * which Home Assistant cannot show, so the configured default is
         * restored. */
        {
            lamp_applied_state_t applied;

            ha_app_read_applied(&applied);
            brightness = applied.brightness_percent;
            if (power && (brightness == 0u))
            {
                brightness =
                    (uint8_t)HA_APPLICATION_PROFILE_DEFAULT_BRIGHTNESS;
            }
        }
        return ha_app_apply_command(power, brightness, NULL, response_json,
                                    response_size);
    }

    if (colour_command)
    {
        lamp_applied_state_t applied;

        parsed = ha_app_parse_colour(root, colour);
        cJSON_Delete(root);
        if (parsed != HA_APP_PARSE_OK)
        {
            return ha_app_respond_parse_error(parsed, response_json,
                                              response_size);
        }

        /* `set_color` commands the colour only: the power state and the
         * brightness the lamp holds are kept (Home Assistant sends the colour
         * at full brightness and the brightness on its own command). */
        ha_app_read_applied(&applied);
        return ha_app_apply_command(applied.power, applied.brightness_percent,
                                    colour, response_json, response_size);
    }

    parsed = ha_app_parse_brightness(root, &brightness);
    cJSON_Delete(root);
    if (parsed != HA_APP_PARSE_OK)
    {
        return ha_app_respond_parse_error(parsed, response_json, response_size);
    }

    /* The documented effect: brightness 0 is off, any other value switches the
     * lamp on. */
    return ha_app_apply_command(brightness > 0u, brightness, NULL,
                                response_json, response_size);
}

bool ha_application_has_applied_command(void)
{
    bool applied;

    if (s_ha.lock == NULL)
    {
        return false;
    }

    osal_mutex_take(s_ha.lock);
    applied = s_ha.initialized && s_ha.has_applied_command;
    osal_mutex_give(s_ha.lock);
    return applied;
}

/* --------------------------------------------------------------------- */
/* Public lifecycle                                                       */
/* --------------------------------------------------------------------- */

ha_application_status_t ha_application_init(const ha_application_config_t *config)
{
    osal_status_t os_rc;

    if ((config == NULL) || (config->ops == NULL) ||
        (config->ops->publish_state == NULL) || (config->ops->status == NULL))
    {
        return HA_APPLICATION_ERR_INVALID_ARGUMENT;
    }

    /* Created once, from the single lifecycle owner (boot order: before any
     * session exists), so the create-once check cannot race. */
    if (s_ha.lock == NULL)
    {
        os_rc = osal_mutex_create(&s_ha.lock, "ha_app");
        if (os_rc != OSAL_SUCCESS)
        {
            return HA_APPLICATION_ERR_NOT_INITIALIZED;
        }
    }

    osal_mutex_take(s_ha.lock);
    if (s_ha.initialized)
    {
        osal_mutex_give(s_ha.lock);
        return HA_APPLICATION_ERR_ALREADY_INITIALIZED;
    }

    s_ha.ops = *config->ops;
    s_ha.rgb = config->rgb;
    s_ha.telemetry_period_ms = ha_app_bounded_period(config->telemetry_period_ms);
    s_ha.now_ms = config->now_ms;
    s_ha.connected = false;
    s_ha.last_publish_ms = ha_app_now_ms();
    s_ha.has_applied_command = false;
    s_ha.command_publish_due = false;
    s_ha.last_command_publish_ms = s_ha.last_publish_ms;
    s_ha.initialized = true;
    osal_mutex_give(s_ha.lock);

    return HA_APPLICATION_OK;
}

void ha_application_deinit(void)
{
    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    s_ha.initialized = false;
    s_ha.connected = false;
    s_ha.rgb = false;
    s_ha.last_publish_ms = 0u;
    s_ha.has_applied_command = false;
    s_ha.command_publish_due = false;
    s_ha.last_command_publish_ms = 0u;
    memset(&s_ha.ops, 0, sizeof(s_ha.ops));
    osal_mutex_give(s_ha.lock);
}

/* --------------------------------------------------------------------- */
/* Public triggers                                                        */
/* --------------------------------------------------------------------- */

void ha_application_on_connected(void)
{
    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    s_ha.connected = true;
    /* The connect record is published regardless of the periodic cadence, and
     * the cadence restarts from it. */
    s_ha.last_publish_ms = ha_app_now_ms();
    osal_mutex_give(s_ha.lock);

    ha_app_publish_document();
}

void ha_application_on_disconnected(void)
{
    bool was_initialized;

    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    was_initialized = s_ha.initialized;
    s_ha.connected = false;
    /* Nothing is owed to a session that is gone: the reconnect publishes its own
     * connect record. */
    s_ha.command_publish_due = false;
    osal_mutex_give(s_ha.lock);

    if (was_initialized)
    {
        /* D5: a disconnect always forces the output inactive.  The fail-off also
         * latches the barrier, so a command that arrives while the session is
         * down cannot re-energize the lamp behind the loss. */
        ha_app_force_inactive("disconnect");
    }
}

void ha_application_on_state_applied(void)
{
    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized || !s_ha.connected)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    s_ha.last_publish_ms = ha_app_now_ms();
    osal_mutex_give(s_ha.lock);

    ha_app_publish_document();
}

void ha_application_poll(void)
{
    bool due;
    bool command_due;
    uint32_t now;

    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized || !s_ha.connected)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    now = ha_app_now_ms();
    due = ha_app_period_elapsed(now, s_ha.last_publish_ms,
                                s_ha.telemetry_period_ms);
    /* A command answered on the transport thread marked its document due: the
     * publication is the supervisor's job, and it is rate limited separately so
     * a command burst cannot turn into a publish burst. */
    command_due = s_ha.command_publish_due &&
                  ha_app_period_elapsed(now, s_ha.last_command_publish_ms,
                                        HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS);
    if (!due && !command_due)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    /* Advanced on every attempt, so a suppressed or failed publish cannot turn
     * poll() into a publish storm; the next attempt waits a full period. */
    if (due)
    {
        s_ha.last_publish_ms = now;
    }
    if (command_due)
    {
        s_ha.command_publish_due = false;
        s_ha.last_command_publish_ms = now;
    }
    osal_mutex_give(s_ha.lock);

    ha_app_publish_document();
}

bool ha_application_is_connected(void)
{
    bool connected;

    if (s_ha.lock == NULL)
    {
        return false;
    }

    osal_mutex_take(s_ha.lock);
    connected = s_ha.initialized && s_ha.connected;
    osal_mutex_give(s_ha.lock);
    return connected;
}
