# Kitchen LED Controller main application component.
#
# app_main owns the boot order (TASK-107 / TASK-115):
#   1. lamp_control_init() — output off,
#   1b. OTA boot control (TASK-414) — the OSAL `osal_ota_init()` reads the
#      running slot's boot state once; it confirms nothing.  The running image
#      is confirmed only from the supervisor's ONLINE state through
#      `ota_boot_confirm_poll()` (`osal_ota_needs_confirmation()` /
#      `osal_ota_confirm_running_image()`), so an image that fails any gate
#      before ONLINE is rolled back by the bootloader
#      (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, all sdkconfig.defaults*),
#   2. the application state machine + watchdog (app_state, TASK-115)
#      starts next; the supervisor loop is the single watchdog feeder,
#   3. lamp_fs_init() — mount LittleFS via OSAL, create /cert /config /state,
#   4. configuration loading only after a successful filesystem bootstrap,
#   5. device identity (TASK-111) after configuration validation and before
#      any ThingsBoard initialization,
#   6. Wi-Fi onboarding and the ThingsBoard gates (TASK-109/110/111) behind
#      the machine's NETWORK/TLS states (the consumed
#      network_manager_is_connected() gate loop),
#   6b. Wi-Fi provisioning (TASK-127) sits between the Wi-Fi gate and TLS.
#      The platform fallback controller (TASK-131/132) owns the portal
#      policy — it opens the provisioning portal (wifi_provisioning_manager,
#      HTTP + captive DNS on the shared Mongoose process) on its own
#      decision (fresh device at init, or a credentialed device whose saved
#      credentials exhausted the bounded CONNECT_FAILED budget), keeps the
#      temporary AP up for the bounded success-grace interval
#      (CONFIG_HQ_WIFI_PROVISIONING_SUCCESS_GRACE_MS, the single grace
#      source of truth since TASK-131) and retires it on success.  The
#      supervisor (TASK-133) is a pure consumer: it polls the adapter's
#      outcome events (wifi_provisioning_manager_poll_event()) and maps
#      STARTED/SUCCEEDED/FAILED to the machine's PROVISIONING_STARTED/
#      SUCCEEDED/FAILED events (owner NETWORK), so PROVISIONING is entered
#      from NETWORK on the controller's fallback decision — fresh device or
#      exhausted-credential device — and control returns to the NETWORK gate
#      (now credentialed, to TLS) or parks degraded with the bounded retry.
#      A credentialed device that connects on the first try never enters
#      provisioning — it passes the NETWORK gate straight to TLS.
#      ThingsBoard STILL never starts before a verified network connection:
#      provisioning only ever hands control back to the NETWORK gate, never
#      past it.
#
# `app_state` supplies the state machine, `hq_osal` the supervisor's
# sleep cadence (osal_task_delay_ms), and `wifi_provisioning_manager` +
# `hq_mongoose` the provisioning portal and the shared Mongoose process that
# hosts its listeners (and later MQTT/TLS).  Kconfig-derived values
# (CONFIG_KLC_LED_PWM_GPIO etc.) come from the IDF-generated sdkconfig.h,
# which is on every component's include path.

# The integration session (`main/session.h`) is selected by the product
# profile (TASK-503): the supervisor calls only the interface, so each profile
# compiles exactly its own implementation and the ThingsBoard glue is not part
# of the Home Assistant image.
#
# ESP-IDF evaluates this file once while expanding the component requirements,
# before the generated Kconfig variables are loaded. cmake/configure.cmake
# exports the generated fragment path in HQ_CONFIG_CMAKE, so the early pass
# selects the same session source as the real build; an empty selection there
# would drop the integration glue from the image.
if(NOT DEFINED CONFIG_HQ_INTEGRATION_THINGSBOARD AND DEFINED ENV{HQ_CONFIG_CMAKE})
    include("$ENV{HQ_CONFIG_CMAKE}")
endif()

if(CONFIG_HQ_INTEGRATION_THINGSBOARD)
    set(KLC_SESSION_SRC "session_thingsboard.c")
elseif(CONFIG_HQ_INTEGRATION_HOMEASSISTANT)
    # TASK-506 adds session_homeassistant.c; until then the Home Assistant
    # profile has no session source and is not buildable (TASK-502 gap note).
    set(KLC_SESSION_SRC "")
else()
    message(FATAL_ERROR
        "main: the product profile selects no integration session.\n"
        "Enable exactly one of CONFIG_HQ_INTEGRATION_THINGSBOARD / "
        "CONFIG_HQ_INTEGRATION_HOMEASSISTANT in the product defconfig.")
endif()

idf_component_register(
    SRCS "app_main.c" ${KLC_SESSION_SRC}
    INCLUDE_DIRS "."
    # `tb_application` / `tb_provisioning` are required by
    # session_thingsboard.c only; the per-profile REQUIRES of the session
    # sources is TASK-506's selection (the supervisor itself needs none of
    # them: TASK-503A moved the last `tb_provisioning` use behind
    # `main/session.h`).
    REQUIRES lamp_control lamp_fs app_config network_manager mqtt_cfg
             device_identity app_state hq_osal wifi_provisioning_manager
             hq_mongoose hq_thingsboard tb_application tb_provisioning ota_manager
             factory_reset
             app_update esp_app_format
)
