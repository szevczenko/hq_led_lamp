# ota_manager — ThingsBoard OTA supervisor (firmware update lifecycle,
# check triggers, progress indicator, deferred restart).
#
# `hq_thingsboard` supplies tb_firmware_update; `hq_osal` the clock and logging.
# Both are private: the public header only forward-declares tb_client_t.

idf_component_register(
    SRCS "ota_manager.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_thingsboard hq_osal
)
