/**
 * @file osal_ota_mock.c
 * @brief Controllable OSAL OTA / log / clock doubles for the boot-confirm test.
 *
 * The real POSIX osal_ota_impl.c is a dummy that never reports a pending
 * confirmation, so the confirmation policy (TASK-414) is exercised against
 * this double instead: it records every osal_ota_init() /
 * osal_ota_confirm_running_image() call and lets the test drive
 * osal_ota_needs_confirmation() and the confirm result.
 */

#include "osal_ota_mock.h"

#include <stdio.h>

#include "osal_log.h"
#include "osal_ota.h"

osal_ota_mock_t g_osal_ota_mock;

void osal_ota_mock_reset(void)
{
    g_osal_ota_mock = (osal_ota_mock_t){0};
}

osal_status_t osal_ota_init(void)
{
    g_osal_ota_mock.init_calls++;
    return g_osal_ota_mock.init_result;
}

bool osal_ota_needs_confirmation(void)
{
    return g_osal_ota_mock.needs_confirmation;
}

osal_status_t osal_ota_confirm_running_image(void)
{
    g_osal_ota_mock.confirm_calls++;
    if (g_osal_ota_mock.confirm_result == OSAL_SUCCESS)
    {
        /* The real OSAL clears the pending flag on a successful confirm. */
        g_osal_ota_mock.needs_confirmation = false;
    }
    return g_osal_ota_mock.confirm_result;
}

void osal_log_printf(const char *level, const char *format, ...)
{
    va_list args;

    g_osal_ota_mock.log_calls++;
    if (g_osal_ota_mock.quiet)
    {
        return;
    }
    printf("[%s]: ", level);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
}

uint32_t osal_task_get_time_ms(void)
{
    return g_osal_ota_mock.now_ms;
}
