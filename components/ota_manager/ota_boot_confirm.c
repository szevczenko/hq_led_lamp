/**
 * @file ota_boot_confirm.c
 * @brief OTA boot confirmation owned by the OSAL (see ota_boot_confirm.h).
 */

#include "ota_boot_confirm.h"

#include <stddef.h>

#include "osal_log.h"
#include "osal_ota.h"
#include "osal_task.h"

typedef struct ota_boot_confirm_ctx {
    bool initialized;
    ota_boot_confirm_config_t cfg;
    uint32_t retry_ms;
    uint32_t retry_at_ms;
} ota_boot_confirm_ctx_t;

static ota_boot_confirm_ctx_t s_confirm;

static uint32_t confirm_now(void)
{
    return (s_confirm.cfg.now_ms != NULL) ? s_confirm.cfg.now_ms()
                                          : osal_task_get_time_ms();
}

ota_boot_confirm_status_t
ota_boot_confirm_init(const ota_boot_confirm_config_t *config)
{
    if ((config == NULL) || (config->is_online == NULL))
    {
        return OTA_BOOT_CONFIRM_ERR_INVALID_ARGUMENT;
    }
    if (s_confirm.initialized)
    {
        return OTA_BOOT_CONFIRM_ERR_ALREADY_INITIALIZED;
    }

    s_confirm = (ota_boot_confirm_ctx_t){
        .initialized = true,
        .cfg = *config,
        .retry_ms = (config->retry_ms != 0u)
                        ? config->retry_ms
                        : OTA_BOOT_CONFIRM_RETRY_MS_DEFAULT,
    };

    /* Reads the running slot's boot state.  Never confirms: an image that
     * fails a gate below must stay unconfirmed for the rollback to work. */
    const osal_status_t status = osal_ota_init();
    if (status != OSAL_SUCCESS)
    {
        osal_log_warning("[ota_boot] OSAL OTA init failed (%d); no boot "
                         "confirmation this boot", (int)status);
        return OTA_BOOT_CONFIRM_OK;
    }

    if (osal_ota_needs_confirmation())
    {
        osal_log_warning("[ota_boot] Running OTA image pending confirmation; "
                         "confirming only after online");
    }
    else
    {
        osal_log_info("[ota_boot] Running OTA image already confirmed");
    }
    return OTA_BOOT_CONFIRM_OK;
}

void ota_boot_confirm_deinit(void)
{
    s_confirm = (ota_boot_confirm_ctx_t){0};
}

bool ota_boot_confirm_pending(void)
{
    return s_confirm.initialized && osal_ota_needs_confirmation();
}

bool ota_boot_confirm_poll(void)
{
    if (!ota_boot_confirm_pending())
    {
        return false;
    }
    if (!s_confirm.cfg.is_online(s_confirm.cfg.ctx))
    {
        return false;
    }
    if ((int32_t)(confirm_now() - s_confirm.retry_at_ms) < 0)
    {
        return false;
    }

    const osal_status_t status = osal_ota_confirm_running_image();
    if (status == OSAL_SUCCESS)
    {
        s_confirm.retry_at_ms = 0u;
        osal_log_info("[ota_boot] Running OTA image confirmed");
        return true;
    }

    s_confirm.retry_at_ms = confirm_now() + s_confirm.retry_ms;
    osal_log_error("[ota_boot] Running OTA image confirmation failed (%d); "
                   "retry in %u ms, the bootloader rolls back on the next "
                   "reset", (int)status, (unsigned)s_confirm.retry_ms);
    return false;
}
