# ha_application host tests (TASK-504 / TASK-504A / TASK-505)
#
# Standalone POSIX host test project for the Home Assistant application
# component (components/ha_application): the state-document publisher of
# TASK-504 and the command side of TASK-504A.  It follows the harness pattern of
# tests/tb_application: the production component is compiled together with the
# REAL platform integration contract header (hq_integration.h, header-only, no
# implementation is linked — the component reaches the implementation through
# the operations table) and the platform's own mqtt_app test double, plus a
# lamp-control double (lamp_control_mock.c) and the Unity framework.
#
# The integration is replaced by a recording double (ha_application_test.c)
# that implements the two operations of `ha_application_ops_t`:
#
#   - publish_state records every document, so the suite asserts the exact
#     bytes and shape of the state document,
#   - status answers a controllable hq_integration_status_t, so the suite can
#     prove that a non-READY integration suppresses publication.
#
# A clock provider injected through ha_application_config_t::now_ms drives the
# periodic cadence and `uptime_ms` deterministically.
#
# Coverage per the TASK-504 definition of done:
#   - the exact state document (light.on / light.brightness / state /
#     uptime_ms plus the product members pwm_duty / connection_state, no extra
#     member),
#   - the brightness bounds and the applied-state source of every member,
#   - overflow suppression (a bounded buffer that cannot hold the record
#     suppresses the publish instead of emitting truncated JSON),
#   - periodic (rate-limited), on-change and on-connect publication,
#   - publication suppressed while disconnected, and while the integration does
#     not report HQ_INTEGRATION_CONNECTION_READY.
#
# Coverage per the TASK-504A definition of done (ha_application_command_test.c):
#   - valid / invalid / duplicate / oversized / out-of-range commands of both
#     platform commands, with bounded payloads and strict types,
#   - the D5 initial-state policy and the disconnect fail-off,
#   - the fail-off barrier precedence (a latched barrier rejects a command),
#   - the rate limit of command-triggered publications,
#   - secret exclusion: no command payload, credential or certificate path ever
#     reaches a response, a document or a log line.
#
# Coverage per the TASK-505 definition of done
# (ha_application_conformance_test.c): the product's state document and command
# handling are driven through the platform discovery templates of the dimmable
# light (`{{ 'ON' if value_json.light.on else 'OFF' }}`,
# `{{ value_json.light.brightness }}`, `set_light`, `set_brightness`) and the
# answers are asserted to be the values those templates render, so the product
# implements the platform contract without publishing a discovery document of
# its own.
#
# Three executables on the two TASK-504 sources, plus one bound variant:
#   ha_application_tests           the state-document suite at the default
#                                  HA_APPLICATION_STATE_MAX_BYTES,
#   ha_application_overflow_tests  the same suite with an undersized bound
#                                  (HA_APPLICATION_STATE_MAX_BYTES=116), which is
#                                  how the overflow suppression path is reached
#                                  without corrupting module state,
#   ha_application_command_tests   the TASK-504A command suite (first value:
#                                  its own executable, so the suite can assert
#                                  the exact ordering of the applied commands),
#   ha_application_conformance_tests the TASK-505 conformance suite.
#
# Usage:
#   cmake -S tests/ha_application -B <build-dir>
#   cmake --build <build-dir>
#   ctest --test-dir <build-dir> --output-on-failure

cmake_minimum_required(VERSION 3.16)
project(hq_led_lamp_ha_application_tests LANGUAGES C)

set(HA_APP_DIR               ${CMAKE_CURRENT_LIST_DIR}/../../components/ha_application)
set(HA_APP_INCLUDE_DIR       ${HA_APP_DIR}/include)
set(LAMP_CONTROL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/include)
set(HAL_INCLUDE_DIR          ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/hal/hq_hal/include)
set(HQ_INTEGRATION_INCLUDE_DIR
    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_integration/include)
set(TB_TEST_MOCK_DIR         ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/tests/thingsboard)
set(MQTT_INCLUDE_DIR         ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mqtt/include)
set(MQTT_DIR                 ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mqtt)
set(MQTT_BACKEND_DIR         ${MQTT_DIR}/backends/mongoose)
set(MQTT_PRIVATE_DIR         ${MQTT_DIR}/private)
set(LAMP_CONTROL_DIR         ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control)
set(HAL_POSIX_DIR            ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/hal/hq_hal/posix)
set(HA_SRC_DIR               ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_homeassistant)
set(MQTT_CFG_DIR             ${CMAKE_CURRENT_LIST_DIR}/../../components/mqtt_cfg)
set(DEVICE_IDENTITY_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/device_identity/include)
set(LITTLEFS_DIR             ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/littlefs)
set(MQTT_CFG_TEST_DIR        ${CMAKE_CURRENT_LIST_DIR}/../mqtt_cfg)
set(MONGOOSE_DIR             ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mongoose)
set(MONGOOSE_POSIX_DIR       ${MONGOOSE_DIR}/posix)
set(OSAL_DIR                 ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal)
set(OSAL_INCLUDE_DIR         ${OSAL_DIR}/include)
set(OSAL_IMPL_DIR            ${OSAL_DIR}/posix)
set(OSAL_COMMON_DIR          ${OSAL_DIR}/common)
set(CJSON_DIR                ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/cJSON)
set(UNITY_DIR                ${CMAKE_CURRENT_LIST_DIR}/../lamp_control/unity)

find_package(Threads REQUIRED)

# The OSAL POSIX backend the component needs (mutex + monotonic clock + the
# log surface).  The platform mqtt_app double is linked as well: it is the same
# `mqtt_app.h` double tests/tb_application uses, and it keeps this harness
# honest about the one thing the component must never do — no source of this
# project registers a connect callback or opens a transport, so the double
# reports no connect/disconnect event for the whole suite (asserted at the end
# of the run by main()).
set(HA_APP_TEST_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/lamp_control_mock.c
    ${TB_TEST_MOCK_DIR}/mqtt_app_mock.c
    ${HA_APP_DIR}/ha_application.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

add_executable(ha_application_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_application_test.c
    ${HA_APP_TEST_SOURCES}
)

# Same production sources, undersized serialization bound: this is how the
# overflow suppression path is reached without corrupting module state (see
# ha_application_overflow_test.c and the definition below).
add_executable(ha_application_overflow_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_application_overflow_test.c
    ${HA_APP_TEST_SOURCES}
)

# TASK-504A: the command side of the component, on the same harness.
add_executable(ha_application_command_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_application_command_test.c
    ${HA_APP_TEST_SOURCES}
)

# TASK-505: conformance of the product state document and command handling with
# the platform discovery templates of the dimmable light.
add_executable(ha_application_conformance_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_application_conformance_test.c
    ${HA_APP_TEST_SOURCES}
)

# The RGB light: `set_color`, the held colour, `light.rgb` of the state document
# and the build without a colour output (ha_application_config_t::rgb).
add_executable(ha_application_rgb_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_application_rgb_test.c
    ${HA_APP_TEST_SOURCES}
)

foreach(target ha_application_tests ha_application_overflow_tests
              ha_application_command_tests ha_application_conformance_tests
              ha_application_rgb_tests)
  target_include_directories(${target} PRIVATE
    ${HA_APP_INCLUDE_DIR}
    ${HQ_INTEGRATION_INCLUDE_DIR}
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${HAL_INCLUDE_DIR}
    ${TB_TEST_MOCK_DIR}
    ${MQTT_INCLUDE_DIR}
    ${MONGOOSE_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${CJSON_DIR}
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${UNITY_DIR}
  )

  # Strict flags for the component under test, its double and the test file.
  target_compile_options(${target} PRIVATE
    -Wall -Wextra -Werror -Wpedantic)

  target_compile_definitions(${target} PRIVATE
    CONFIG_HQ_PLATFORM_POSIX)

  target_link_libraries(${target} PRIVATE Threads::Threads)
endforeach()

# Vendored Unity/cJSON and the platform backends are built with warnings
# relaxed, exactly like the other host test projects.
set_source_files_properties(
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
    ${TB_TEST_MOCK_DIR}/mqtt_app_mock.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    PROPERTIES COMPILE_OPTIONS "-w")

# The overflow executable reaches the serialization-overflow path by lowering
# the component's bounded buffer below the size of a full-width record (123
# characters, so 124 bytes with the terminator) while still holding a mid-range
# one (115 characters).  The documented default (192 bytes) is never touched in
# the product image.
target_compile_definitions(ha_application_overflow_tests PRIVATE
  HA_APPLICATION_STATE_MAX_BYTES=116)

# ---------------------------------------------------------------------------
# ha_broker_integration_tests — the product session over a REAL mTLS broker
# ---------------------------------------------------------------------------
# TASK-510 (H5): the product Home Assistant application driven through the REAL
# platform integration (hq_homeassistant), the REAL Mongoose transport and the
# REAL mqtt_cfg parameter export against a local TLS broker that demands a
# client certificate:
#
#   mqtt_cfg_get_integration_params()   the validated broker document
#   hq_integration_init()               the platform applies verified TLS
#   ha_application_*                    state documents and lamp commands
#   mqtt_cfg_release_for_external_session()
#                                       the TASK-506A READY-triggered release
#
# Unlike the unit executables above, this one links the REAL lamp_control
# component (on the platform POSIX HAL PWM backend), so the fail-off barrier
# and the applied brightness the assertions read are the production ones.  Its
# own sources replace the mqtt_app double of the unit targets.
#
# The binary is registered with ctest with SKIP_RETURN_CODE 77: without a
# reachable mTLS broker or without operator certificates it exits 77 and ctest
# reports SKIPPED, never a pass.  The exact broker command is recorded in
# docs/HA_MIGRATION_PLAN.md (TASK-510).  Operator material is read from
# HQ_HA_IT_* / HA_IT_CERT_DIR; no certificate or key is committed.
find_package(OpenSSL REQUIRED)

add_executable(ha_broker_integration_tests
    ${CMAKE_CURRENT_LIST_DIR}/ha_broker_integration_test.c
    ${HA_APP_DIR}/ha_application.c
    ${HA_SRC_DIR}/ha_discovery.c
    ${HA_SRC_DIR}/ha_integration.c
    ${LAMP_CONTROL_DIR}/lamp_control.c
    ${HAL_POSIX_DIR}/hal_pwm_posix.c
    ${MQTT_CFG_DIR}/mqtt_cfg.c
    ${MQTT_CFG_TEST_DIR}/device_identity_mock.c
    ${MQTT_DIR}/mqtt_app.c
    ${MQTT_DIR}/mqtt_config.c
    ${MQTT_BACKEND_DIR}/mqtt_backend_mongoose.c
    ${MONGOOSE_DIR}/mongoose.c
    ${MONGOOSE_DIR}/mongoose_process.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_bin_sem_impl.c
    ${OSAL_IMPL_DIR}/osal_count_sem_impl.c
    ${OSAL_IMPL_DIR}/osal_dir_impl.c
    ${OSAL_IMPL_DIR}/osal_file_impl.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mount_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_queue_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    ${OSAL_IMPL_DIR}/osal_timer_impl.c
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(ha_broker_integration_tests PRIVATE
    ${HA_APP_INCLUDE_DIR}
    ${HQ_INTEGRATION_INCLUDE_DIR}
    ${HA_SRC_DIR}/include
    ${LAMP_CONTROL_DIR}/include
    ${HAL_INCLUDE_DIR}
    ${HAL_POSIX_DIR}
    ${MQTT_CFG_DIR}/include
    ${DEVICE_IDENTITY_INCLUDE_DIR}
    ${TB_TEST_MOCK_DIR}
    ${MQTT_INCLUDE_DIR}
    ${MQTT_PRIVATE_DIR}
    ${MONGOOSE_DIR}
    ${MONGOOSE_POSIX_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${LITTLEFS_DIR}
    ${LITTLEFS_DIR}/bd
    ${CJSON_DIR}
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${UNITY_DIR}
)

# Strict flags for the test file and the product components under test; the
# vendored and platform transport sources are built with warnings relaxed,
# exactly like the other host test projects.
target_compile_options(ha_broker_integration_tests PRIVATE
    -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(
    ${HA_SRC_DIR}/ha_discovery.c
    ${HA_SRC_DIR}/ha_integration.c
    ${MQTT_CFG_DIR}/mqtt_cfg.c
    ${MQTT_CFG_TEST_DIR}/device_identity_mock.c
    ${MQTT_DIR}/mqtt_app.c
    ${MQTT_DIR}/mqtt_config.c
    ${MQTT_BACKEND_DIR}/mqtt_backend_mongoose.c
    ${MONGOOSE_DIR}/mongoose.c
    ${MONGOOSE_DIR}/mongoose_process.c
    ${HAL_POSIX_DIR}/hal_pwm_posix.c
    ${OSAL_COMMON_DIR}/osal_error.c
    ${OSAL_COMMON_DIR}/osal_log.c
    ${OSAL_IMPL_DIR}/osal_assert.c
    ${OSAL_IMPL_DIR}/osal_bin_sem_impl.c
    ${OSAL_IMPL_DIR}/osal_count_sem_impl.c
    ${OSAL_IMPL_DIR}/osal_dir_impl.c
    ${OSAL_IMPL_DIR}/osal_file_impl.c
    ${OSAL_IMPL_DIR}/osal_log_impl.c
    ${OSAL_IMPL_DIR}/osal_mount_impl.c
    ${OSAL_IMPL_DIR}/osal_mutex_impl.c
    ${OSAL_IMPL_DIR}/osal_queue_impl.c
    ${OSAL_IMPL_DIR}/osal_task_impl.c
    ${OSAL_IMPL_DIR}/osal_timer_impl.c
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
    PROPERTIES COMPILE_OPTIONS "-w")

# Host build of the transport: the read-worked Unix arch with the OpenSSL TLS
# backend, so the verified mTLS handshake (trusted CA, client identity,
# hostname verification) runs end-to-end exactly like the ESP-IDF mbedTLS path.
target_compile_definitions(ha_broker_integration_tests PRIVATE
    CONFIG_HQ_PLATFORM_POSIX
    MG_ARCH=MG_ARCH_UNIX
    MG_TLS=MG_TLS_OPENSSL
    LFS_NO_DEBUG LFS_NO_WARN LFS_NO_ERROR)

target_link_libraries(ha_broker_integration_tests PRIVATE
    Threads::Threads
    OpenSSL::SSL
    OpenSSL::Crypto)

# Operator material is supplied at run time: HQ_HA_IT_CERT_DIR names the
# directory of the certificate set and HQ_HA_IT_CA / _CLIENT_CERT / _CLIENT_KEY
# override one file, HQ_HA_IT_BROKER_URL the endpoint.  No path is compiled in,
# so nothing here is tied to one machine; the cache variable below only lets an
# operator bake in a default.  With no material the binary exits 77.
set(HQ_HA_IT_CERT_DIR "" CACHE STRING
    "Default operator certificate directory of ha_broker_integration_tests")
target_compile_definitions(ha_broker_integration_tests PRIVATE
    HA_IT_CERT_DIR="${HQ_HA_IT_CERT_DIR}")

enable_testing()
add_test(NAME ha_application_tests COMMAND ha_application_tests)
set_tests_properties(ha_application_tests PROPERTIES
    LABELS "unit;ha_application")
add_test(NAME ha_application_overflow_tests COMMAND ha_application_overflow_tests)
set_tests_properties(ha_application_overflow_tests PROPERTIES
    LABELS "unit;ha_application")
add_test(NAME ha_application_command_tests COMMAND ha_application_command_tests)
set_tests_properties(ha_application_command_tests PROPERTIES
    LABELS "unit;ha_application")
add_test(NAME ha_application_conformance_tests COMMAND ha_application_conformance_tests)
set_tests_properties(ha_application_conformance_tests PROPERTIES
    LABELS "unit;ha_application")
add_test(NAME ha_application_rgb_tests COMMAND ha_application_rgb_tests)
set_tests_properties(ha_application_rgb_tests PROPERTIES
    LABELS "unit;ha_application")
add_test(NAME ha_broker_integration_tests COMMAND ha_broker_integration_tests)
set_tests_properties(ha_broker_integration_tests PROPERTIES
    LABELS "integration;ha_application"
    SKIP_RETURN_CODE 77
    TIMEOUT 240)

message(STATUS "Tests: Building Home Assistant state document test (ha_application_tests)")
message(STATUS "Tests: Building Home Assistant overflow suppression test (ha_application_overflow_tests)")
message(STATUS "Tests: Building Home Assistant command test (ha_application_command_tests)")
message(STATUS "Tests: Building Home Assistant discovery conformance test (ha_application_conformance_tests)")
message(STATUS "Tests: Building Home Assistant RGB light test (ha_application_rgb_tests)")
message(STATUS "Tests: Building Home Assistant mTLS broker integration test (ha_broker_integration_tests)")
