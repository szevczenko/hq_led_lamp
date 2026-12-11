cmake_minimum_required(VERSION 3.16)

get_filename_component(HQ_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/platform/hq_platform" ABSOLUTE)

# --- product profile selection (D7) -----------------------------------------
# The tree ships two product profiles, one per platform integration, and one of
# them is selected here; the defconfig is the single place that defines the
# platform component closure (see defconfig/). Product policy symbols (KLC_*)
# stay ESP-IDF Kconfig symbols in main/Kconfig.projbuild and are profile
# independent: both profiles share the board, partition and PWM rules validated
# by cmake/klc_validate.cmake.
#
#   -DHQ_PROFILE=thingsboard     defconfig/kitchen_led_controller.defconfig
#   -DHQ_PROFILE=homeassistant   defconfig/kitchen_led_controller_ha.defconfig
#
# The ThingsBoard profile is the default until D1 (ThingsBoard disposition)
# closes; the two profiles differ only in the HQ_INTEGRATION choice, so the
# same source tree builds either image. HQ_PROFILE is a cache variable so the
# choice survives the ESP-IDF re-configure and can be changed without editing
# the build system.
set(HQ_PROFILE "thingsboard" CACHE STRING
    "Product profile to build (thingsboard | homeassistant)")
set_property(CACHE HQ_PROFILE PROPERTY STRINGS thingsboard homeassistant)

# Explicit defconfig override, for configurations that are not product profiles
# (a negative check, a board variant). The cache default is empty on purpose:
# a non-empty value can only come from the caller (-DHQ_DEFCONFIG=<path>) and
# then takes precedence over HQ_PROFILE.
set(HQ_DEFCONFIG "" CACHE STRING
    "Defconfig override; empty selects the defconfig of HQ_PROFILE")

if(HQ_DEFCONFIG STREQUAL "")
    if(HQ_PROFILE STREQUAL "thingsboard")
        set(HQ_DEFCONFIG
            "${CMAKE_CURRENT_LIST_DIR}/defconfig/kitchen_led_controller.defconfig")
    elseif(HQ_PROFILE STREQUAL "homeassistant")
        set(HQ_DEFCONFIG
            "${CMAKE_CURRENT_LIST_DIR}/defconfig/kitchen_led_controller_ha.defconfig")
    else()
        message(FATAL_ERROR
            "Unknown HQ_PROFILE '${HQ_PROFILE}'. Known product profiles: "
            "thingsboard, homeassistant.\n"
            "Select one with -DHQ_PROFILE=<profile>, or point HQ_DEFCONFIG at "
            "a defconfig file.")
    endif()
    set(HQ_PROFILE_SOURCE "HQ_PROFILE")
else()
    # Resolve a relative override against this project so the reported path
    # never depends on the directory CMake was invoked from.
    if(NOT IS_ABSOLUTE "${HQ_DEFCONFIG}")
        get_filename_component(HQ_DEFCONFIG
            "${CMAKE_CURRENT_LIST_DIR}/${HQ_DEFCONFIG}" ABSOLUTE)
    endif()
    set(HQ_PROFILE_SOURCE "HQ_DEFCONFIG")
endif()

if(NOT EXISTS "${HQ_DEFCONFIG}")
    message(FATAL_ERROR
        "Product defconfig not found: ${HQ_DEFCONFIG} (from ${HQ_PROFILE_SOURCE}).")
endif()

message(STATUS "Product defconfig: ${HQ_DEFCONFIG} (from ${HQ_PROFILE_SOURCE})")

# Generate and load the Kconfig configuration (CONFIG_* variables) before
# anything configuration dependent: platform selection, the component registry
# and the Mongoose packed filesystem all read it.
include(${HQ_REPO_ROOT}/cmake/configure.cmake)
include(${HQ_CONFIG_CMAKE})
include(${HQ_REPO_ROOT}/cmake/esp.cmake)
include(${HQ_REPO_ROOT}/cmake/modules.cmake)

# Configure-time validation, first pass: the rules that only need the generated
# platform configuration (the integration closure) run here, before ESP-IDF
# resolves components, so a profile whose closure is wrong fails as a
# configuration error for every profile. The board/PWM/GPIO and partition-table
# rules run in the second pass after project(), where the ESP-IDF Kconfig values
# exist; cmake/klc_validate.cmake tracks which rules have already run.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/klc_validate.cmake)

# ESP-IDF component list. The directories are NOT listed here: they come from
# the single platform component registry (cmake/hq_components.cmake), which
# gates every component on its Kconfig symbol. A component disabled in the
# product defconfig is therefore never offered to ESP-IDF, so none of its
# sources is compiled. The product components live in the default ESP-IDF
# project component directory (components/) and are discovered without an
# entry here.
include(${HQ_REPO_ROOT}/cmake/hq_components.cmake)
hq_components_esp_dirs(HQ_COMPONENT_DIRS COMPONENTS
    hq_osal hq_hal hq_storage hq_app_services hq_input
    hq_wifi hq_mongoose hq_mqtt hq_net hq_wifi_provisioning
    hq_integration)

# The integration implementation is chosen by the profile, not named here: the
# HQ_INTEGRATION choice enables exactly one of the two component symbols, and
# asking for the other one is a configure-time error in hq_components_esp_dirs.
# Naming a fixed implementation would break the other product profile for no
# reason; naming none would silently build an image without an integration, so
# every enabled implementation is registered and the closure rule in
# cmake/klc_validate.cmake rejects a configuration with anything but exactly
# one of them.
#
# Known gap (TASK-502): the product components the supervisor still wires
# (main/CMakeLists.txt plus device_identity, tb_application, tb_provisioning and
# ota_manager) require hq_thingsboard until the session split lands
# (TASK-503/503A/506). The Home Assistant profile is therefore fully configured
# here — component registry, Kconfig closure and product validation — while its
# ESP-IDF component resolution stops at those REQUIRE entries. TASK-506 flips
# main/CMakeLists.txt to the per-profile session and closes the gap.
foreach(_hq_integration IN ITEMS hq_thingsboard hq_homeassistant)
    string(TOUPPER "${_hq_integration}" _hq_integration_symbol)
    if(CONFIG_${_hq_integration_symbol})
        hq_components_esp_dirs(_hq_integration_dirs COMPONENTS ${_hq_integration})
        list(APPEND HQ_COMPONENT_DIRS ${_hq_integration_dirs})
    endif()
endforeach()
unset(_hq_integration)
unset(_hq_integration_symbol)
unset(_hq_integration_dirs)

set(EXTRA_COMPONENT_DIRS ${HQ_COMPONENT_DIRS})

if(CONFIG_HQ_HOMEASSISTANT AND NOT CONFIG_HQ_THINGSBOARD)
    message(STATUS
        "Home Assistant profile: platform closure is hq_homeassistant without "
        "hq_thingsboard; the product component requirements still reference "
        "hq_thingsboard (TASK-503A/506 close that gap).")
endif()

set(KLC_WIFI_AP_NAME "$ENV{KLC_WIFI_AP_NAME}" CACHE STRING
    "Provisioning AP SSID for this device build")
set(KLC_WIFI_AP_PASSWORD "$ENV{KLC_WIFI_AP_PASSWORD}" CACHE STRING
    "Provisioning AP password for this device build")

if(KLC_WIFI_AP_NAME STREQUAL "")
    set(KLC_WIFI_AP_NAME "wifi_provisioning")
endif()

if(KLC_WIFI_AP_PASSWORD STREQUAL "")
    set(KLC_WIFI_AP_PASSWORD "wifi_provisioning")
endif()

add_compile_definitions(
    WIFI_AP_NAME="${KLC_WIFI_AP_NAME}"
    WIFI_AP_PASSWORD="${KLC_WIFI_AP_PASSWORD}"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kitchen_led_controller)

include(${CMAKE_CURRENT_LIST_DIR}/cmake/klc_validate.cmake)
