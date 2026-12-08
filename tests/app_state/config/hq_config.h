/**
 * @file hq_config.h
 * @brief Hand-written hq_config.h for app_state host tests (TASK-115)
 *
 * The platform OSAL and hq_app_services headers include hq_config.h, which the
 * platform build system generates from the product profile
 * (defconfig/kitchen_led_controller.defconfig; HQ_CONFIG_DIR).  The host test
 * build does not run the platform configure step, so this stub mirrors the
 * subset of that profile the compiled sources depend on:
 *
 *   - the OSAL log level (CONFIG_OSAL_LOG_LEVEL=0, i.e. DEBUG);
 *   - the lifecycle gates (CONFIG_HQ_APP_GATE_*), so hq_app_state.h exposes
 *     the same states/events the product profile uses
 *     (NETWORK -> PROVISIONING -> TLS -> SYNC; the heartbeat gate is off).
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
#define CONFIG_HQ_APP_GATE_SYNC 1

#endif /* HQ_CONFIG_H */
