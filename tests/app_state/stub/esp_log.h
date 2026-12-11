/**
 * @file esp_log.h
 * @brief Stub of the ESP-IDF logging macros for the supervisor host tests
 *        (TASK-506A)
 *
 * Routes every ESP_LOGx() call of `main/app_main.c` into the OSAL log
 * surface, which the OSAL test double captures (osal_test_log_get()), so the
 * suite can assert the supervisor's gate and release log lines without an
 * ESP target.
 */
#ifndef KLC_TEST_STUB_ESP_LOG_H
#define KLC_TEST_STUB_ESP_LOG_H

#include "osal_log.h"

#define ESP_LOGE(tag, ...) osal_log_printf("E", __VA_ARGS__)
#define ESP_LOGW(tag, ...) osal_log_printf("W", __VA_ARGS__)
#define ESP_LOGI(tag, ...) osal_log_printf("I", __VA_ARGS__)
#define ESP_LOGD(tag, ...) osal_log_printf("D", __VA_ARGS__)
#define ESP_LOGV(tag, ...) osal_log_printf("V", __VA_ARGS__)

#endif /* KLC_TEST_STUB_ESP_LOG_H */
