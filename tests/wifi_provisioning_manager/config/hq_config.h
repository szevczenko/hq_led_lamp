/**
 * @file hq_config.h
 * @brief Hand-written hq_config.h for wifi_provisioning_manager host tests
 *        (TASK-126)
 *
 * The platform headers include hq_config.h, which the platform build system
 * generates from the product profile
 * (defconfig/kitchen_led_controller.defconfig; HQ_CONFIG_DIR).  The host test
 * build does not run the platform configure step, so this stub mirrors the
 * subset of that profile the compiled sources depend on:
 *
 *   - CONFIG_HQ_PLATFORM_POSIX, so the platform selects the POSIX backends;
 *   - CONFIG_HQ_WIFI_PROVISIONING and its automatic fallback controller,
 *     which the adapter drives;
 *   - CONFIG_MONGOOSE_LOG_LEVEL, the mongoose_process.c log gate;
 *   - the OSAL log level (CONFIG_OSAL_LOG_LEVEL=0, i.e. DEBUG).
 *
 * OSAL log levels: 0=DEBUG, 1=INFO, 2=WARNING, 3=ERROR, 4=NONE.
 */
#ifndef HQ_CONFIG_H
#define HQ_CONFIG_H

#define CONFIG_HQ_PLATFORM_POSIX 1
#define CONFIG_HQ_WIFI_PROVISIONING 1
#define CONFIG_HQ_WIFI_PROVISIONING_AUTO_FALLBACK 1
#define CONFIG_MONGOOSE_LOG_LEVEL 2

#ifndef CONFIG_OSAL_LOG_LEVEL
#define CONFIG_OSAL_LOG_LEVEL 0 /* DEBUG, as in the product profile */
#endif

#endif /* HQ_CONFIG_H */