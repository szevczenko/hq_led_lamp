/**
 * @file ota_boot_confirm.h
 * @brief OTA boot confirmation owned by the OSAL (TASK-414).
 *
 * With CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE the bootloader boots a freshly
 * written image in PENDING_VERIFY and reverts to the previous slot unless the
 * application confirms it.  This unit is the single place that confirms:
 *
 *   1. ota_boot_confirm_init() runs once during boot and calls
 *      osal_ota_init(), which reads the running slot's boot state.  It never
 *      confirms — an image that fails any later gate must stay unconfirmed so
 *      the bootloader can roll it back.
 *   2. ota_boot_confirm_poll() confirms through
 *      osal_ota_needs_confirmation() / osal_ota_confirm_running_image() and
 *      only while the application reports its healthy ONLINE state through
 *      ota_boot_confirm_online_fn_t.
 *
 * tb_ota_manager keeps the ThingsBoard download/apply lifecycle and has no
 * bootloader-confirmation API; ota_manager_* therefore exposes none either.
 *
 * Threading: both functions run on the supervisor task only.
 *
 * Log markers (stable, parsed by the on-target HIL checks):
 *   "Running OTA image pending confirmation",
 *   "Running OTA image confirmed",
 *   "Running OTA image confirmation failed".
 */

#ifndef OTA_BOOT_CONFIRM_H
#define OTA_BOOT_CONFIRM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default retry interval after a failed confirmation. */
#define OTA_BOOT_CONFIRM_RETRY_MS_DEFAULT 5000u

typedef enum ota_boot_confirm_status {
    OTA_BOOT_CONFIRM_OK                   = 0,
    OTA_BOOT_CONFIRM_ERR_INVALID_ARGUMENT = -1,
    OTA_BOOT_CONFIRM_ERR_ALREADY_INITIALIZED = -2
} ota_boot_confirm_status_t;

/** @brief The application's healthy state; confirmation needs it to be true. */
typedef bool (*ota_boot_confirm_online_fn_t)(void *ctx);

/** @brief Clock; NULL selects the OSAL monotonic clock. */
typedef uint32_t (*ota_boot_confirm_now_fn_t)(void);

typedef struct ota_boot_confirm_config {
    ota_boot_confirm_online_fn_t is_online; /**< Required. */
    uint32_t retry_ms;                      /**< Failed-confirmation retry; 0 = default. */
    ota_boot_confirm_now_fn_t now_ms;        /**< Optional clock override. */
    void *ctx;                               /**< Passed to is_online(). */
} ota_boot_confirm_config_t;

/**
 * @brief Initialize the OSAL OTA subsystem for this boot.
 *
 * Does not confirm anything.  Returns OTA_BOOT_CONFIRM_OK even when the OSAL
 * reports a non-success status: an unreadable boot state must not block the
 * boot path, and an unconfirmed image is rolled back by the bootloader.
 */
ota_boot_confirm_status_t
ota_boot_confirm_init(const ota_boot_confirm_config_t *config);
void ota_boot_confirm_deinit(void);

/**
 * @brief Confirm the running image once the application reached ONLINE.
 *
 * A no-op until ota_boot_confirm_init() ran, while no confirmation is owed,
 * and while the application is not online.  A failed confirmation is retried
 * after retry_ms (or on the next call after that, whichever comes first).
 *
 * @return true when this call confirmed the running image.
 */
bool ota_boot_confirm_poll(void);

/** @brief True while a confirmation is still owed for the running image. */
bool ota_boot_confirm_pending(void);

#ifdef __cplusplus
}
#endif

#endif /* OTA_BOOT_CONFIRM_H */
