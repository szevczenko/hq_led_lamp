/**
 * @file hq_config.h
 * @brief Hand-written hq_config.h of the SUPERVISOR host test (TASK-506A)
 *
 * The platform headers include hq_config.h, which the platform build system
 * generates from the product profile.  This stub mirrors the HOME ASSISTANT
 * product profile (`defconfig/kitchen_led_controller_ha.defconfig`) for the
 * supervisor test project, which is what makes the compiled
 * `hq_app_state.c` expose the same states and events the HA image has:
 *
 *   - NETWORK -> (PROVISIONING) -> TLS -> ONLINE,
 *   - **no SYNC gate**: `CONFIG_HQ_APP_GATE_SYNC` is absent, exactly as in
 *     the HA profile, so `HQ_APP_STATE_SYNC` / `HQ_APP_EVENT_SYNC_*` do not
 *     exist and the state machine goes from TLS straight to ONLINE.  That is
 *     the platform contract TASK-506A relies on,
 *   - the heartbeat gate is off (the network chain is the active path).
 *
 * The sibling `tests/app_state/config/hq_config.h` keeps the ThingsBoard
 * gate set for the TASK-115 suite; the two projects are built separately, so
 * neither stub can leak into the other.
 *
 * OSAL log levels: 0=DEBUG, 1=INFO, 2=WARNING, 3=ERROR, 4=NONE.
 */
#ifndef HQ_CONFIG_H
#define HQ_CONFIG_H

#ifndef CONFIG_OSAL_LOG_LEVEL
#define CONFIG_OSAL_LOG_LEVEL 0 /* DEBUG, as in the product profile */
#endif

#define CONFIG_HQ_APP_GATE_NETWORK 1
#define CONFIG_HQ_APP_GATE_PROVISIONING 1
#define CONFIG_HQ_APP_GATE_TLS 1
/* CONFIG_HQ_APP_GATE_SYNC is not set: Home Assistant has no desired-state
 * synchronization, so the HA profile (and this harness) has no SYNC stage. */

#endif /* HQ_CONFIG_H */
