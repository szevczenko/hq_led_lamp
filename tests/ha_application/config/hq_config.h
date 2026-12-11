/**
 * @file hq_config.h
 * @brief Hand-written hq_config.h for the ha_application host tests (TASK-504)
 *
 * The platform headers include hq_config.h, which the platform build system
 * generates from the product profile.  The host test build does not run the
 * platform configure step, so this stub mirrors the subset of the Home
 * Assistant profile the compiled sources depend on:
 *
 *   - CONFIG_HQ_PLATFORM_POSIX, so the platform selects the POSIX backends,
 *   - CONFIG_HQ_MQTT / CONFIG_HQ_MQTT_BACKEND_MONGOOSE, so the platform
 *     mqtt_app double (linked as the "never used" evidence) builds against the
 *     backend selection of the profile,
 *   - CONFIG_MONGOOSE_LOG_LEVEL, the mongoose_process.c log gate,
 *   - the OSAL log level (CONFIG_OSAL_LOG_LEVEL=0, i.e. DEBUG).
 *
 * OSAL log levels: 0=DEBUG, 1=INFO, 2=WARNING, 3=ERROR, 4=NONE.
 *
 * CONFIG_KLC_TELEMETRY_PERIOD_MS is deliberately NOT defined: the profile
 * policy symbol only exists in the ESP-IDF build, so the component falls back
 * to HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS here and the tests drive the
 * cadence through the injected clock.
 */
#ifndef HQ_CONFIG_H
#define HQ_CONFIG_H

#define CONFIG_HQ_PLATFORM_POSIX 1
#define CONFIG_HQ_MQTT 1
#define CONFIG_HQ_MQTT_BACKEND_MONGOOSE 1
#define CONFIG_MONGOOSE_LOG_LEVEL 2

#ifndef CONFIG_OSAL_LOG_LEVEL
#define CONFIG_OSAL_LOG_LEVEL 0 /* DEBUG, as in the product profile */
#endif

#endif /* HQ_CONFIG_H */
