/**
 * @file lamp_control_mock.h
 * @brief Test-only lamp-control double for the ha_application host tests
 *        (TASK-504 / TASK-504A)
 *
 * The state document is built from the state actually applied to the lamp, and
 * a command applies its state through the same component, so the double models
 * the real contract closely enough for both halves:
 *
 *   - lamp_control_apply_state() validates the requested state exactly like the
 *     production component (a brightness above 100 is rejected, never clamped)
 *     and records the applied state, so a test can assert what a command did to
 *     the hardware,
 *   - lamp_control_force_inactive() latches a fail-off barrier that a later
 *     apply rejects with LAMP_ERR_BLOCKED_BY_FAIL_OFF (the real precedence
 *     rule), and lamp_control_release_fail_off() lifts it,
 *   - lamp_control_get_applied_state() reports the applied state to the
 *     document builder,
 *   - lamp_duty_from_brightness() performs the real conversion,
 *   - every call is counted and every result can be forced to a failure, so the
 *     rejection and hardware-failure paths are reachable deterministically.
 *
 * The double also keeps the counters that make the D8 constraint mechanically
 * checkable: the release calls must stay 0 (the only session-driven release of
 * the HA profile is the `mqtt_cfg` bridge, TASK-504B), while the force-inactive
 * and apply calls prove the D5 policy and the command path.
 */

#ifndef LAMP_CONTROL_MOCK_H
#define LAMP_CONTROL_MOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "lamp_control.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Reset the double: no applied state, no barrier, counters 0. */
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

/** @brief Make lamp_control_apply_state() fail with @p status. */
void lamp_mock_set_apply_result(lamp_status_t status);

/** @brief Make lamp_control_force_inactive() fail with @p status. */
void lamp_mock_set_force_inactive_result(lamp_status_t status);

/**
 * @brief Latch or clear the fail-off barrier without touching the counters.
 *
 * Models "the barrier is already latched when the command arrives", including a
 * latch another owner (the `mqtt_cfg` bridge) performed.
 */
void lamp_mock_set_fail_off_latched(bool latched);

/** @brief Is the fail-off barrier of the double currently latched? */
bool lamp_mock_fail_off_latched(void);

/** @brief Number of lamp_control_force_inactive() calls recorded. */
unsigned lamp_mock_force_inactive_calls(void);

/** @brief Number of lamp_control_release_fail_off() calls recorded. */
unsigned lamp_mock_release_calls(void);

/** @brief Number of lamp_control_get_applied_state() calls recorded. */
unsigned lamp_mock_applied_state_calls(void);

/** @brief Number of lamp_control_apply_state() calls recorded. */
unsigned lamp_mock_apply_calls(void);

/** @brief The last state handed to a successful lamp_control_apply_state(). */
const lamp_state_t *lamp_mock_last_requested(void);

#ifdef __cplusplus
}
#endif

#endif /* LAMP_CONTROL_MOCK_H */
