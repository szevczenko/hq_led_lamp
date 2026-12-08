# ota_manager — ThingsBoard OTA supervisor (firmware update lifecycle,
# check triggers, progress indicator, deferred restart) plus the OSAL-owned
# boot confirmation (ota_boot_confirm).
#
# `hq_thingsboard` supplies tb_firmware_update; `hq_osal` the clock, the
# logging and the bootloader handshake (osal_ota.h: init,
# needs_confirmation, confirm_running_image).  Both are private: the public
# headers only forward-declare tb_client_t.
#
# Boot confirmation lives here, not in the ThingsBoard path: the OSAL is the
# single owner of the bootloader handshake (TASK-414).

idf_component_register(
    SRCS "ota_manager.c" "ota_boot_confirm.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_thingsboard hq_osal
)
