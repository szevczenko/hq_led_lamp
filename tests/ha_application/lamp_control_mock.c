/**
 * @file lamp_control_mock.c
 * @brief Test-only lamp-control double for the ha_application host tests
 *        (TASK-504 / TASK-504A) — see lamp_control_mock.h.
 *
 * Implements the exact extern symbols components/ha_application references, so
 * linking this double INSTEAD of the real lamp_control component satisfies the
 * component without pulling in the HAL.
 */

#include "lamp_control_mock.h"

#include <string.h>

static lamp_applied_state_t s_applied;
static lamp_state_t         s_last_requested;
static lamp_status_t        s_applied_result = LAMP_OK;
static lamp_status_t        s_apply_result = LAMP_OK;
static lamp_status_t        s_force_inactive_result = LAMP_OK;
static bool                 s_fail_off_latched;
static unsigned             s_force_inactive_calls;
static unsigned             s_release_calls;
static unsigned             s_applied_state_calls;
static unsigned             s_apply_calls;

void lamp_mock_reset(void)
{
    memset(&s_applied, 0, sizeof(s_applied));
    memset(&s_last_requested, 0, sizeof(s_last_requested));
    s_applied_result = LAMP_OK;
    s_apply_result = LAMP_OK;
    s_force_inactive_result = LAMP_OK;
    s_fail_off_latched = false;
    s_force_inactive_calls = 0U;
    s_release_calls = 0U;
    s_applied_state_calls = 0U;
    s_apply_calls = 0U;
}

void lamp_mock_set_applied(bool power, uint8_t brightness_percent)
{
    s_applied.power = power;
    s_applied.brightness_percent = brightness_percent;
    s_applied.output_active = power && (brightness_percent > 0u);
}

void lamp_mock_set_applied_result(lamp_status_t status)
{
    s_applied_result = status;
}

void lamp_mock_set_apply_result(lamp_status_t status)
{
    s_apply_result = status;
}

void lamp_mock_set_force_inactive_result(lamp_status_t status)
{
    s_force_inactive_result = status;
}

void lamp_mock_set_fail_off_latched(bool latched)
{
    s_fail_off_latched = latched;
}

bool lamp_mock_fail_off_latched(void)
{
    return s_fail_off_latched;
}

unsigned lamp_mock_force_inactive_calls(void)
{
    return s_force_inactive_calls;
}

unsigned lamp_mock_release_calls(void)
{
    return s_release_calls;
}

unsigned lamp_mock_applied_state_calls(void)
{
    return s_applied_state_calls;
}

unsigned lamp_mock_apply_calls(void)
{
    return s_apply_calls;
}

const lamp_state_t *lamp_mock_last_requested(void)
{
    return &s_last_requested;
}

/* --------------------------------------------------------------------- */
/* Implementations of the lamp_control surface the module uses            */
/* --------------------------------------------------------------------- */

lamp_status_t lamp_control_get_applied_state(lamp_applied_state_t *applied_out)
{
    if (applied_out == NULL)
    {
        return LAMP_ERR_INVALID_ARGUMENT;
    }

    ++s_applied_state_calls;
    if (s_applied_result != LAMP_OK)
    {
        return s_applied_result;
    }

    *applied_out = s_applied;
    return LAMP_OK;
}

lamp_status_t lamp_duty_from_brightness(uint8_t brightness_percent,
                                        lamp_duty_t *duty_out)
{
    uint64_t scaled;

    if (duty_out == NULL)
    {
        return LAMP_ERR_INVALID_ARGUMENT;
    }
    if (brightness_percent > LAMP_BRIGHTNESS_MAX)
    {
        return LAMP_ERR_OUT_OF_RANGE;
    }

    /* Mirrors the real conversion (overflow-safe, units of 1/100 %):
     * 0..100 % -> 0..LAMP_DUTY_MAX. */
    scaled = (uint64_t)brightness_percent * (uint64_t)LAMP_DUTY_SCALE;
    if (scaled > (uint64_t)LAMP_DUTY_MAX)
    {
        return LAMP_ERR_OUT_OF_RANGE;
    }
    *duty_out = (lamp_duty_t)scaled;
    return LAMP_OK;
}

lamp_status_t lamp_control_apply_state(const lamp_state_t *requested,
                                       lamp_applied_state_t *applied_out)
{
    /* The real precedence: the lifecycle check first, then the barrier. */
    if (s_fail_off_latched)
    {
        return LAMP_ERR_BLOCKED_BY_FAIL_OFF;
    }

    if (requested == NULL)
    {
        return LAMP_ERR_INVALID_ARGUMENT;
    }
    if (requested->brightness_percent > LAMP_BRIGHTNESS_MAX)
    {
        return LAMP_ERR_OUT_OF_RANGE;
    }

    ++s_apply_calls;
    if (s_apply_result != LAMP_OK)
    {
        return s_apply_result;
    }

    s_last_requested = *requested;
    s_applied.power = requested->power;
    s_applied.brightness_percent = requested->brightness_percent;
    s_applied.output_active =
        requested->power && (requested->brightness_percent > 0u);
    s_applied.red = requested->red;
    s_applied.green = requested->green;
    s_applied.blue = requested->blue;

    if (applied_out != NULL)
    {
        *applied_out = s_applied;
    }
    return LAMP_OK;
}

lamp_status_t lamp_control_force_inactive(void)
{
    ++s_force_inactive_calls;
    if (s_force_inactive_result != LAMP_OK)
    {
        return s_force_inactive_result;
    }

    /* The real fail-off: the electrical flag drops, the requested state is kept
     * and the barrier is latched. */
    s_applied.output_active = false;
    s_fail_off_latched = true;
    return LAMP_OK;
}

lamp_status_t lamp_control_release_fail_off(void)
{
    ++s_release_calls;
    s_fail_off_latched = false;
    return LAMP_OK;
}
