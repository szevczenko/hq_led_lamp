/**
 * @file lamp_control_mock.c
 * @brief Test-only lamp-control double for the ha_application host tests
 *        (TASK-504) — see lamp_control_mock.h.
 *
 * Implements the exact extern symbols components/ha_application references, so
 * linking this double INSTEAD of the real lamp_control component satisfies the
 * component without pulling in the HAL.
 */

#include "lamp_control_mock.h"

#include <string.h>

static lamp_applied_state_t s_applied;
static lamp_status_t        s_applied_result = LAMP_OK;
static unsigned             s_force_inactive_calls;
static unsigned             s_release_calls;
static unsigned             s_applied_state_calls;

void lamp_mock_reset(void)
{
    memset(&s_applied, 0, sizeof(s_applied));
    s_applied_result = LAMP_OK;
    s_force_inactive_calls = 0U;
    s_release_calls = 0U;
    s_applied_state_calls = 0U;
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

lamp_status_t lamp_control_force_inactive(void)
{
    ++s_force_inactive_calls;
    return LAMP_OK;
}

lamp_status_t lamp_control_release_fail_off(void)
{
    ++s_release_calls;
    return LAMP_OK;
}
