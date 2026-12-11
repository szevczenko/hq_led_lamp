# ha_migration host tests (TASK-509)
#
# Standalone POSIX host test project proving the device data migration of
# `docs/HA_MIGRATION_PLAN.md` §8.3 on real product code paths:
#
# - the fixtures under `fixtures/` are byte-identical to what
#   `scripts/manufacturing/generate_ha_payload.py` emits (its `--self-test`
#   asserts that), and they are validated here by the REAL validators the
#   device runs at boot:
#     * `app_config_validate_device_json()` / `app_config_load_device()`
#       (components/app_config, schema 2 device document),
#     * `app_config_validate_manufacturing_json()` /
#       `app_config_load_manufacturing()` (schema 1),
#     * `mqtt_cfg_load()` / `mqtt_cfg_get_integration_params()`
#       (components/mqtt_cfg, broker document schema v1 and its
#       verified-TLS-only policy).
#
#   This is how the "the schema-2 device document needs no change" claim is
#   proven instead of asserted: the stored document is accepted unchanged,
#   an identical re-commit round-trips byte for byte, and only
#   `/config/mqtt.json` differs between the two profiles.
# - both documents run against the REAL POSIX OSAL backend on a temporary
#   LittleFS volume (vendored littlefs), so the logical `/config` and `/cert`
#   paths are resolved exactly like on the device.
# - the factory-reset semantics of §2.4 row 4 are exercised: the erase that
#   `factory_reset_erase()` performs leaves no stored Wi-Fi credential, keeps
#   every document byte-identical, and neither broker document can reach a
#   session or release the fail-off barrier afterwards.
#
# The lamp-control and mqtt_app doubles are the ones `tests/mqtt_cfg` already
# uses, so the fail-off/release evidence is measured the same way.
#
# Usage:
#   cmake -S tests/ha_migration -B <build-dir>
#   cmake --build <build-dir>
#   ctest --test-dir <build-dir> --output-on-failure

cmake_minimum_required(VERSION 3.16)
project(hq_led_lamp_ha_migration_tests LANGUAGES C)

set(APP_CONFIG_DIR      ${CMAKE_CURRENT_LIST_DIR}/../../components/app_config)
set(MQTT_CFG_DIR        ${CMAKE_CURRENT_LIST_DIR}/../../components/mqtt_cfg)
set(LAMP_CONTROL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/include)
set(DEVICE_IDENTITY_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/device_identity/include)
set(HAL_INCLUDE_DIR     ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/hal/hq_hal/include)
set(OSAL_DIR            ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal)
set(OSAL_INCLUDE_DIR    ${OSAL_DIR}/include)
set(OSAL_IMPL_DIR       ${OSAL_DIR}/posix)
set(OSAL_COMMON_DIR     ${OSAL_DIR}/common)
set(APP_SERVICES_DIR    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_app_services)
set(MQTT_DIR            ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mqtt)
set(MQTT_INCLUDE_DIR    ${MQTT_DIR}/include)
set(WIFI_DIR            ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_wifi)
set(LITTLEFS_DIR        ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/littlefs)
set(CJSON_DIR           ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/cJSON)
set(CERT_DIR            ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/cert)
set(MQTT_CFG_TEST_DIR   ${CMAKE_CURRENT_LIST_DIR}/../mqtt_cfg)
set(UNITY_DIR           ${CMAKE_CURRENT_LIST_DIR}/../lamp_control/unity)

find_package(Threads REQUIRED)

add_executable(ha_migration_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_migration_test.c
    ${MQTT_CFG_TEST_DIR}/mqtt_app_mock.c
    ${MQTT_CFG_TEST_DIR}/lamp_control_mock.c
    ${MQTT_CFG_TEST_DIR}/device_identity_mock.c
    ${APP_CONFIG_DIR}/app_config.c
    ${MQTT_CFG_DIR}/mqtt_cfg.c
    ${APP_SERVICES_DIR}/hq_json_doc.c
    ${MQTT_DIR}/mqtt_config.c
    ${WIFI_DIR}/wifi_config.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_dir_impl.c
    ${OSAL_IMPL_DIR}/osal_file_impl.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mount_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(ha_migration_tests PRIVATE
    ${APP_CONFIG_DIR}/include
    ${MQTT_CFG_DIR}/include
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${DEVICE_IDENTITY_INCLUDE_DIR}
    ${HAL_INCLUDE_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${APP_SERVICES_DIR}/include
    ${MQTT_INCLUDE_DIR}
    ${WIFI_DIR}
    ${LITTLEFS_DIR}
    ${LITTLEFS_DIR}/bd
    ${CJSON_DIR}
    ${MQTT_CFG_TEST_DIR}
    # The hand-written hq_config.h the mqtt_cfg project already provides for the
    # platform sources compiled here (one stub, not a copy).
    ${MQTT_CFG_TEST_DIR}/config
    ${CMAKE_CURRENT_LIST_DIR}
    ${UNITY_DIR}
)

# Strict flags for this project's own sources; the vendored and platform
# sources are built with warnings relaxed, exactly like the other host test
# projects.
target_compile_options(ha_migration_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(
    ${MQTT_CFG_TEST_DIR}/mqtt_app_mock.c
    ${MQTT_CFG_TEST_DIR}/lamp_control_mock.c
    ${MQTT_CFG_TEST_DIR}/device_identity_mock.c
    ${MQTT_DIR}/mqtt_config.c
    ${WIFI_DIR}/wifi_config.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_dir_impl.c
    ${OSAL_IMPL_DIR}/osal_file_impl.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mount_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    PROPERTIES COMPILE_OPTIONS "-w")

target_compile_definitions(ha_migration_tests PRIVATE
    CONFIG_HQ_PLATFORM_POSIX
    HA_MIGRATION_FIXTURE_DIR="${CMAKE_CURRENT_LIST_DIR}/fixtures"
    MQTT_CFG_TEST_CERT_DIR="${CERT_DIR}"
    LFS_NO_DEBUG LFS_NO_WARN LFS_NO_ERROR)

target_link_libraries(ha_migration_tests PRIVATE Threads::Threads)

enable_testing()
add_test(NAME ha_migration_tests COMMAND ha_migration_tests)
set_tests_properties(ha_migration_tests PROPERTIES LABELS "unit;ha_migration")

message(STATUS "Tests: Building HA document-migration host test (ha_migration_tests)")
