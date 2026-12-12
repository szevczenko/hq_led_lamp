/**
 * @file hq_config.h
 * @brief Hand-written hq_config.h for the ota_manager host tests
 *
 * The platform headers include hq_config.h, which the platform build system
 * generates from the product profile
 * (defconfig/kitchen_led_controller.defconfig; HQ_CONFIG_DIR).  The host test
 * build does not run the platform configure step, so this stub mirrors the
 * subset of that profile the compiled sources depend on:
 *
 *   - CONFIG_HQ_PLATFORM_POSIX, so the platform selects the POSIX backends;
 *   - the OSAL log level (CONFIG_OSAL_LOG_LEVEL=0, i.e. DEBUG).
 */
#ifndef HQ_CONFIG_H
#define HQ_CONFIG_H

#define CONFIG_HQ_PLATFORM_POSIX 1

#ifndef CONFIG_OSAL_LOG_LEVEL
#define CONFIG_OSAL_LOG_LEVEL 0
#endif

#endif /* HQ_CONFIG_H */
