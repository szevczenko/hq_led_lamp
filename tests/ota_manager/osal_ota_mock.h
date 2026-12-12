/**
 * @file osal_ota_mock.h
 * @brief Controllable OSAL OTA / log / clock double for the boot-confirm test.
 */

#ifndef OSAL_OTA_MOCK_H
#define OSAL_OTA_MOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "osal_error.h"

typedef struct osal_ota_mock {
    int init_calls;
    osal_status_t init_result;
    bool needs_confirmation;
    int confirm_calls;
    osal_status_t confirm_result;
    int log_calls;
    bool quiet;
    uint32_t now_ms;
} osal_ota_mock_t;

extern osal_ota_mock_t g_osal_ota_mock;

void osal_ota_mock_reset(void);

#endif /* OSAL_OTA_MOCK_H */
