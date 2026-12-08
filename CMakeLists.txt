cmake_minimum_required(VERSION 3.16)

get_filename_component(HQ_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/platform/hq_platform" ABSOLUTE)

# Product profile: only the components the lamp uses. The defconfig is the
# single place that defines the platform component closure (see
# defconfig/kitchen_led_controller.defconfig); product policy symbols (KLC_*)
# stay ESP-IDF Kconfig symbols in main/Kconfig.projbuild.
set(HQ_DEFCONFIG
    "${CMAKE_CURRENT_LIST_DIR}/defconfig/kitchen_led_controller.defconfig")

# Generate and load the Kconfig configuration (CONFIG_* variables) before
# anything configuration dependent: platform selection, the component registry
# and the Mongoose packed filesystem all read it.
include(${HQ_REPO_ROOT}/cmake/configure.cmake)
include(${HQ_CONFIG_CMAKE})
include(${HQ_REPO_ROOT}/cmake/esp.cmake)
include(${HQ_REPO_ROOT}/cmake/modules.cmake)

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
    hq_integration hq_thingsboard)
set(EXTRA_COMPONENT_DIRS ${HQ_COMPONENT_DIRS})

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
