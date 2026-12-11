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
#
# Profile membership (TASK-506): the ThingsBoard download/apply supervisor
# (`ota_manager.c`, which needs a ThingsBoard session) is only compiled into
# the ThingsBoard image, so `hq_thingsboard` is only requested there.  The
# boot confirmation (`ota_boot_confirm.c`) is integration-neutral and is
# compiled in every profile, so the Home Assistant image keeps the L5 rollback
# invariant without a ThingsBoard session.
#
# ESP-IDF evaluates this file once in script mode while expanding component
# requirements, before the generated Kconfig variables are loaded;
# cmake/configure.cmake exports the fragment path in HQ_CONFIG_CMAKE, so the
# early pass selects the same requirements as the real build.

if(NOT DEFINED CONFIG_HQ_INTEGRATION_THINGSBOARD AND DEFINED ENV{HQ_CONFIG_CMAKE})
    include("$ENV{HQ_CONFIG_CMAKE}")
endif()

if(CONFIG_HQ_INTEGRATION_THINGSBOARD)
    set(KLC_OTA_SRCS "ota_manager.c" "ota_boot_confirm.c")
    set(KLC_OTA_REQUIRES hq_thingsboard)
else()
    set(KLC_OTA_SRCS "ota_boot_confirm.c")
    set(KLC_OTA_REQUIRES "")
endif()

idf_component_register(
    SRCS ${KLC_OTA_SRCS}
    INCLUDE_DIRS "include"
    PRIV_REQUIRES hq_osal ${KLC_OTA_REQUIRES}
)
