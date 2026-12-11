/**
 * @file lamp_control_mock.h
 * @brief Test-only lamp-control double for the ha_application host tests
 *        (TASK-504)
 *
 * The state document is built from the state actually applied to the lamp, so
 * the double exposes exactly the three production calls the component makes:
 *
 *   - lamp_control_get_applied_state() — the source of `light.on`,
 *     `light.brightness` and (through the duty conversion) `pwm_duty`,
 *   - lamp_duty_from_brightness()      — the applied PWM duty conversion,
 *   - lamp_control_force_inactive() / lamp_control_release_fail_off() — kept
 *     only to prove the module never drives the fail-off barrier (D8: the
 *     `mqtt_cfg` bridge is the single session-driven release of the HA
 *     profile).
 */

#ifndef LAMP_CONTROL_MOCK_H
#define LAMP_CONTROL_MOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "lamp_control.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Reset the double: no applied state, successful results, counters 0. */
void lamp_mock_reset(void);

/**
 * @brief Set the state the double reports as applied.
 *
 * @param power              Requested power.
 * @param brightness_percent Brightness in percent (0..100).
 */
void lamp_mock_set_applied(bool power, uint8_t brightness_percent);

/** @brief Make lamp_control_get_applied_state() fail with @p status. */
void lamp_mock_set_applied_result(lamp_status_t status);

/** @brief Number of lamp_control_force_inactive() calls recorded. */
unsigned lamp_mock_force_inactive_calls(void);

/** @brief Number of lamp_control_release_fail_off() calls recorded. */
unsigned lamp_mock_release_calls(void);

/** @brief Number of lamp_control_get_applied_state() calls recorded. */
unsigned lamp_mock_applied_state_calls(void);

#ifdef __cplusplus
}
#endif

#endif /* LAMP_CONTROL_MOCK_H */
