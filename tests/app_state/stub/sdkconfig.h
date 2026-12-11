/**
 * @file sdkconfig.h
 * @brief Stub of the IDF-generated sdkconfig.h for the supervisor host tests
 *        (TASK-506A)
 *
 * `main/app_main.c` is compiled into the supervisor test binary, so the
 * symbols it reads from the ESP-IDF Kconfig must exist here.  The values are
 * the Home Assistant product profile's:
 *
 *   - the integration is Home Assistant, so the profile macros pick the HA
 *     arms of the supervisor (no ThingsBoard OTA supervisor, no bootstrap
 *     enrollment, no access-token identity gate),
 *   - the lifecycle gates are NETWORK / PROVISIONING / TLS;
 *     CONFIG_HQ_APP_GATE_SYNC is deliberately absent: Home Assistant has no
 *     desired-state synchronization and the supervisor therefore has no SYNC
 *     arm (TASK-506A),
 *   - the board policy symbols are the PWM variant with the factory-reset
 *     button enabled, so the operator-coupled indicator path stays compiled
 *     in (it is retained in the HA profile, D8 / plan §2.4 row 4).
 *
 * This file shadows the generated sdkconfig.h for this test project only; the
 * product build always uses the real IDF output.
 */
#ifndef KLC_TEST_STUB_SDKCONFIG_H
#define KLC_TEST_STUB_SDKCONFIG_H

/* --- integration selection (D7) ------------------------------------------ */
#define CONFIG_HQ_INTEGRATION_HOMEASSISTANT 1
/* CONFIG_HQ_INTEGRATION_THINGSBOARD is not set */

/* --- product policy (main/Kconfig.projbuild) ----------------------------- */
#define CONFIG_KLC_LED_PWM_GPIO 4
#define CONFIG_KLC_LED_PWM_FREQUENCY_HZ 8000

#define CONFIG_KLC_FACTORY_RESET_ENABLE 1
#define CONFIG_KLC_FACTORY_RESET_GPIO 0
#define CONFIG_KLC_FACTORY_RESET_ACTIVE_LOW 1
#define CONFIG_KLC_FACTORY_RESET_HOLD_MS 5000

/* Read by the TLS gate's auth-reject bookkeeping (a ThingsBoard path the HA
 * profile never reaches, but the arm is shared). */
#define CONFIG_KLC_AUTH_REJECT_REPROVISION_THRESHOLD 3
#define CONFIG_KLC_REPROVISION_BACKOFF_MS 600000

#endif /* KLC_TEST_STUB_SDKCONFIG_H */
