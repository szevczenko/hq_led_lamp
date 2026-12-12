# tb_application host mock tests (TASK-112 / TASK-113 / TASK-114)
#
# Standalone POSIX host test project for the ThingsBoard desired-state
# synchronizer (components/tb_application).  It compiles the production
# component together with the REAL platform ThingsBoard client/attributes
# RPC/telemetry sources (tb_client.c, tb_attributes.c, tb_rpc.c,
# tb_telemetry.c, ...) against the platform's own mqtt_app test double
# (platform/hq_platform/tests/thingsboard/mqtt_app_mock.c) — exactly the
# harness the platform's own tb_tests use — plus a lamp-control double
# (lamp_control_mock.c) and the Unity framework.
#
# The mqtt_app double supports deterministic message delivery and lifecycle
# simulation:
#   - mqtt_app_mock_simulate_connect() / _remote_disconnect() drive the
#     ThingsBoard on_connect/on_disconnect glue -> tb_application_on_connected()
#     / tb_application_on_disconnected(),
#   - mqtt_app_mock_deliver_message("v1/devices/me/attributes/response/<id>",
#     ...) delivers attribute responses through the real tb_attributes
#     request/response machinery,
#   - mqtt_app_mock_deliver_message("v1/devices/me/attributes", ...) delivers
#     shared-attribute updates through tb_attributes_subscribe's callback.
#
# A clock provider injected through tb_application_config_t::now_ms drives the
# sync-window deadline and the bounded retry/backoff deterministically.
#
# Coverage per the TASK-112 definition of done:
#   - valid complete synchronization (response and update paths),
#   - no output is enabled before valid complete synchronization,
#   - partial/invalid/out-of-range/oversized data rejected with fail-off,
#   - sync timeout fails off and retries with bounded backoff,
#   - duplicate updates and late/stale responses for consumed attempts are
#     never applied twice,
#   - disconnect always forces the lamp output inactive; reconnect starts a
#     fresh session and ThingsBoard stays authoritative after reconnect,
#   - bounded retry budget exhaustion parks the module (output off) until the
#     next reconnect.
#
# Coverage per the TASK-113 definition of done: the four documented RPC
# methods apply in order (hardware first, then success response, then
# telemetry), invalid/malformed/unknown/oversized requests are rejected with
# structured errors, and hardware failures never report success.
#
# Coverage per the TASK-114 definition of done: the documented six-field
# telemetry record is published on connect, on every successful state change
# and periodically with rate limiting; `pwm_duty` reflects the applied PWM
# duty; publication is suppressed while disconnected; and the serialized
# payload never carries secrets (hostile config strings are sanitized to the
# safe charset, exactly six fields, valid JSON framing).
#
# Three executables (TASK-415 / L6 adds the last two):
#   tb_application_tests          the behaviour suite above,
#   tb_integration_contract_tests the L5 wire contract per broker topic plus
#                                 the evidence that hq_integration.h is not an
#                                 equivalent replacement (link probe only),
#   tb_broker_integration_tests   the same telemetry / desired-state / RPC
#                                 behaviour over a REAL MQTT broker (needs
#                                 TB_IT_MQTT_URL; SKIPPED without one).
#
# Usage:
#   cmake -S tests/tb_application -B <build-dir> -DCMAKE_BUILD_TYPE=Debug   (see top-level scripts)
#   cmake -S tests/tb_application -B tests/tb_application/build
#   cmake --build tests/tb_application/build
#   ctest --test-dir tests/tb_application/build --output-on-failure
#   # broker test (optional): mosquitto -p 1884 &
#   TB_IT_MQTT_URL=mqtt://127.0.0.1:1884 ctest --test-dir tests/tb_application/build
#   # or run the binaries directly:
#   tests/tb_application/build/tb_application_tests
#   tests/tb_application/build/tb_integration_contract_tests
#   tests/tb_application/build/tb_broker_integration_tests

cmake_minimum_required(VERSION 3.16)
project(hq_led_lamp_tb_application_tests LANGUAGES C)

set(TB_APP_DIR        ${CMAKE_CURRENT_LIST_DIR}/../../components/tb_application)
set(TB_SRC_DIR         ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_thingsboard)
set(HQ_INTEGRATION_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_integration/include)
set(TB_TEST_MOCK_DIR   ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/tests/thingsboard)
set(LAMP_CONTROL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/include)
set(HAL_INCLUDE_DIR    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/hal/hq_hal/include)
set(MQTT_DIR           ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mqtt)
set(MQTT_INCLUDE_DIR   ${MQTT_DIR}/include)
set(MONGOOSE_DIR       ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mongoose)
set(OSAL_DIR           ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal)
set(OSAL_INCLUDE_DIR   ${OSAL_DIR}/include)
set(OSAL_IMPL_DIR       ${OSAL_DIR}/posix)
set(OSAL_COMMON_DIR     ${OSAL_DIR}/common)
set(LITTLEFS_DIR        ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/littlefs)
set(CJSON_DIR           ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/cJSON)
set(UNITY_DIR            ${CMAKE_CURRENT_LIST_DIR}/../lamp_control/unity)

# The OSAL POSIX backend sources, exactly the set hq_osal assembles for the
# platform host builds (common/*.c + posix/*.c + the vendored littlefs trio).
# The POSIX OTA implementation (osal_ota_impl.c / osal_ota_state_impl.c) is
# replaced by the test-only osal_ota_mock.c: it pulls in Mongoose's
# mg_sha256_* and firmware update is out of scope for the TASK-112 tests.
file(GLOB OSAL_COMMON_SOURCES ${OSAL_COMMON_DIR}/*.c)
file(GLOB OSAL_PLATFORM_SOURCES ${OSAL_IMPL_DIR}/*.c)
list(REMOVE_ITEM OSAL_PLATFORM_SOURCES
    ${OSAL_IMPL_DIR}/osal_ota_impl.c
    ${OSAL_IMPL_DIR}/osal_ota_state_impl.c)

# The REAL platform ThingsBoard modules (the same modules the platform's own
# tb_tests link against the mqtt_app test double).  tb_integration.c is the
# platform's implementation of the hq_integration.h contract; the L6 decision
# evidence executable (tb_integration_contract_test.c) drives it next to the
# product module to prove that no contract API is an equivalent replacement.
set(TB_SOURCES
    ${TB_SRC_DIR}/tb_client.c
    ${TB_SRC_DIR}/tb_telemetry.c
    ${TB_SRC_DIR}/tb_attributes.c
    ${TB_SRC_DIR}/tb_rpc.c
    ${TB_SRC_DIR}/tb_state_sync.c
    ${TB_SRC_DIR}/tb_integration.c
    ${TB_SRC_DIR}/tb_provision.c
    ${TB_SRC_DIR}/tb_claim.c
    ${TB_SRC_DIR}/tb_firmware_update.c
)

find_package(Threads REQUIRED)

add_executable(tb_application_tests
    ${CMAKE_CURRENT_LIST_DIR}/tb_application_test.c
    ${CMAKE_CURRENT_LIST_DIR}/lamp_control_mock.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_ota_mock.c
    ${TB_TEST_MOCK_DIR}/mqtt_app_mock.c
    ${TB_APP_DIR}/tb_application.c
    ${TB_SOURCES}
    ${OSAL_COMMON_SOURCES}
    ${OSAL_PLATFORM_SOURCES}
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

# L6 (TASK-415): broker-boundary evidence for the L5 wire contract and the
# hq_integration.h non-adoption decision.  Same harness, same real sources.
add_executable(tb_integration_contract_tests
    ${CMAKE_CURRENT_LIST_DIR}/tb_integration_contract_test.c
    ${CMAKE_CURRENT_LIST_DIR}/lamp_control_mock.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_ota_mock.c
    ${TB_TEST_MOCK_DIR}/mqtt_app_mock.c
    ${TB_APP_DIR}/tb_application.c
    ${TB_SOURCES}
    ${OSAL_COMMON_SOURCES}
    ${OSAL_PLATFORM_SOURCES}
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

foreach(target tb_application_tests tb_integration_contract_tests)
  target_include_directories(${target} PRIVATE
    ${TB_APP_DIR}/include
    ${TB_SRC_DIR}/include
    ${HQ_INTEGRATION_INCLUDE_DIR}
    ${TB_TEST_MOCK_DIR}
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${HAL_INCLUDE_DIR}
    ${MQTT_INCLUDE_DIR}
    ${MONGOOSE_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${LITTLEFS_DIR}
    ${LITTLEFS_DIR}/bd
    ${CJSON_DIR}
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${UNITY_DIR}
  )

  # Strict flags for the component under test, its mock harness and the test
  # file; vendored Unity/cJSON/LittleFS, the platform ThingsBoard/MQTT-mock
  # sources and the OSAL POSIX implementation are built with warnings relaxed
  # (exactly like the other host test projects).
  target_compile_options(${target} PRIVATE
    -Wall -Wextra -Werror -Wpedantic)

  target_compile_definitions(${target} PRIVATE
    CONFIG_HQ_PLATFORM_POSIX
    LFS_NO_DEBUG LFS_NO_WARN LFS_NO_ERROR)

  target_link_libraries(${target} PRIVATE Threads::Threads)
endforeach()

set_source_files_properties(${CJSON_DIR}/cJSON.c ${UNITY_DIR}/unity.c
    ${LITTLEFS_DIR}/lfs.c ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${TB_SRC_DIR}/tb_client.c
    ${TB_SRC_DIR}/tb_telemetry.c
    ${TB_SRC_DIR}/tb_attributes.c
    ${TB_SRC_DIR}/tb_rpc.c
    ${TB_SRC_DIR}/tb_integration.c
    ${TB_SRC_DIR}/tb_provision.c
    ${TB_SRC_DIR}/tb_claim.c
    ${TB_SRC_DIR}/tb_firmware_update.c
    ${TB_TEST_MOCK_DIR}/mqtt_app_mock.c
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
    PROPERTIES COMPILE_OPTIONS "-w")

# L6 (TASK-415): real-broker regression for telemetry, desired-state sync and
# server-side RPC.  Uses the REAL mqtt_app + Mongoose transport (like
# tests/mqtt_cfg's TLS integration test) with this process acting as the
# ThingsBoard server on a second MQTT connection.  Not part of the default
# host matrix: it needs a broker at TB_IT_MQTT_URL (ctest reports SKIPPED when
# none is reachable).
set(MONGOOSE_POSIX_DIR ${MONGOOSE_DIR}/posix)

add_executable(tb_broker_integration_tests
    ${CMAKE_CURRENT_LIST_DIR}/tb_broker_integration_test.c
    ${CMAKE_CURRENT_LIST_DIR}/lamp_control_mock.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_ota_mock.c
    ${TB_APP_DIR}/tb_application.c
    ${TB_SOURCES}
    ${MQTT_DIR}/mqtt_app.c
    ${MQTT_DIR}/mqtt_config.c
    ${MQTT_DIR}/backends/mongoose/mqtt_backend_mongoose.c
    ${MONGOOSE_DIR}/mongoose.c
    ${MONGOOSE_DIR}/mongoose_process.c
    ${OSAL_COMMON_SOURCES}
    ${OSAL_PLATFORM_SOURCES}
    ${LITTLEFS_DIR}/lfs.c
    ${LITTLEFS_DIR}/lfs_util.c
    ${LITTLEFS_DIR}/bd/lfs_filebd.c
    ${CJSON_DIR}/cJSON.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(tb_broker_integration_tests PRIVATE
    ${TB_APP_DIR}/include
    ${TB_SRC_DIR}/include
    ${HQ_INTEGRATION_INCLUDE_DIR}
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${HAL_INCLUDE_DIR}
    ${MQTT_INCLUDE_DIR}
    ${MQTT_DIR}/private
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

# Strict flags for the component under test and the test file; vendored and
# platform transport sources are built with warnings relaxed.
target_compile_options(tb_broker_integration_tests PRIVATE
    -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(
    ${MQTT_DIR}/mqtt_app.c
    ${MQTT_DIR}/mqtt_config.c
    ${MQTT_DIR}/backends/mongoose/mqtt_backend_mongoose.c
    ${MONGOOSE_DIR}/mongoose.c
    ${MONGOOSE_DIR}/mongoose_process.c
    ${TB_SOURCES}
    PROPERTIES COMPILE_OPTIONS "-w")

target_compile_definitions(tb_broker_integration_tests PRIVATE
    CONFIG_HQ_PLATFORM_POSIX
    MG_ARCH=MG_ARCH_UNIX
    MG_TLS=MG_TLS_NONE
    LFS_NO_DEBUG LFS_NO_WARN LFS_NO_ERROR)

find_package(Threads REQUIRED)
target_link_libraries(tb_broker_integration_tests PRIVATE Threads::Threads)

enable_testing()
add_test(NAME tb_application_tests COMMAND tb_application_tests)
set_tests_properties(tb_application_tests PROPERTIES
    LABELS "unit;tb_application")
add_test(NAME tb_integration_contract_tests COMMAND tb_integration_contract_tests)
set_tests_properties(tb_integration_contract_tests PROPERTIES
    LABELS "unit;tb_application;l6")
add_test(NAME tb_broker_integration_tests COMMAND tb_broker_integration_tests)
set_tests_properties(tb_broker_integration_tests PROPERTIES
    LABELS "integration;tb_application;l6"
    SKIP_RETURN_CODE 77
    TIMEOUT 180)

message(STATUS "Tests: Building ThingsBoard desired-state sync test (tb_application_tests)")
message(STATUS "Tests: Building hq_integration contract decision test (tb_integration_contract_tests)")
message(STATUS "Tests: Building ThingsBoard broker integration test (tb_broker_integration_tests)")