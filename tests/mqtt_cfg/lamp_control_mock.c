/**
 * @file lamp_control_mock.c
 * @brief Test-only lamp-control double (see lamp_control_mock.h).
 */

#include "lamp_control_mock.h"

/** @brief The fail-off and the (single) re-enable transition are on
 *         mqtt_cfg's call surface. */
lamp_status_t lamp_control_force_inactive(void);
lamp_status_t lamp_control_release_fail_off(void);

static unsigned s_force_inactive_calls;
static lamp_status_t s_force_inactive_result = LAMP_OK;
static unsigned s_release_calls;
static lamp_status_t s_release_result = LAMP_OK;

void lamp_mock_reset(void)
{
    s_force_inactive_calls = 0u;
    s_force_inactive_result = LAMP_OK;
    s_release_calls = 0u;
    s_release_result = LAMP_OK;
}

unsigned lamp_mock_force_inactive_calls(void)
{
    return s_force_inactive_calls;
}

void lamp_mock_set_force_inactive_result(lamp_status_t status)
{
    s_force_inactive_result = status;
}

void lamp_mock_set_release_result(lamp_status_t status)
{
    s_release_result = status;
}

lamp_status_t lamp_control_force_inactive(void)
{
    ++s_force_inactive_calls;
    return s_force_inactive_result;
}

unsigned lamp_mock_release_calls(void)
{
    return s_release_calls;
}

lamp_status_t lamp_control_release_fail_off(void)
{
    ++s_release_calls;
    return s_release_result;
}