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
set(MONGOOSE_DIR             ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mongoose)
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

foreach(target ha_application_tests ha_application_overflow_tests
              ha_application_command_tests ha_application_conformance_tests)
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

message(STATUS "Tests: Building Home Assistant state document test (ha_application_tests)")
message(STATUS "Tests: Building Home Assistant overflow suppression test (ha_application_overflow_tests)")
message(STATUS "Tests: Building Home Assistant command test (ha_application_command_tests)")
message(STATUS "Tests: Building Home Assistant discovery conformance test (ha_application_conformance_tests)")
