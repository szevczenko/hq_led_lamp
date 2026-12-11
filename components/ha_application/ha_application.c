/**
 * @file ha_application.c
 * @brief Home Assistant application logic: the state document (TASK-504)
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
 */

#include "ha_application.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

/* --------------------------------------------------------------------- */
/* Internal module state                                                  */
/* --------------------------------------------------------------------- */

typedef struct ha_app_module {
    bool                 initialized;
    bool                 connected;
    ha_application_ops_t ops;
    uint32_t             telemetry_period_ms;
    ha_application_now_fn_t now_ms;
    uint32_t             last_publish_ms;
    osal_mutex_id_t      lock;
} ha_app_module_t;

static ha_app_module_t s_ha;

/** @brief Document values captured under the module lock. */
typedef struct ha_app_snapshot {
    bool        on;
    uint8_t     brightness; /* 0..HA_APPLICATION_LIGHT_BRIGHTNESS_MAX */
    lamp_duty_t duty;       /* LAMP_DUTY_MIN..LAMP_DUTY_MAX */
    uint32_t    uptime_ms;
} ha_app_snapshot_t;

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
    int written;

    osal_mutex_take(s_ha.lock);
    if (!s_ha.initialized || !s_ha.connected)
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    ops = s_ha.ops;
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

    written = snprintf(buf, sizeof(buf),
                       "{\"light\":{\"on\":%s,\"brightness\":%u},"
                       "\"state\":\"%s\","
                       "\"uptime_ms\":%lu,"
                       "\"pwm_duty\":%lu,"
                       "\"connection_state\":\"%s\"}",
                       snap.on ? "true" : "false",
                       (unsigned)snap.brightness,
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
    s_ha.telemetry_period_ms = ha_app_bounded_period(config->telemetry_period_ms);
    s_ha.now_ms = config->now_ms;
    s_ha.connected = false;
    s_ha.last_publish_ms = ha_app_now_ms();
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
    s_ha.last_publish_ms = 0u;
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
    if (s_ha.lock == NULL)
    {
        return;
    }

    osal_mutex_take(s_ha.lock);
    s_ha.connected = false;
    osal_mutex_give(s_ha.lock);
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
    if (!ha_app_period_elapsed(now, s_ha.last_publish_ms,
                               s_ha.telemetry_period_ms))
    {
        osal_mutex_give(s_ha.lock);
        return;
    }
    /* Advanced on every attempt, so a suppressed or failed publish cannot turn
     * poll() into a publish storm; the next attempt waits a full period. */
    s_ha.last_publish_ms = now;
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
