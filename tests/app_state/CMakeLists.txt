# app_state host unit tests (TASK-115)
#
# Standalone host test project for the application state machine and
# watchdog policy (components/app_state).  It compiles the production
# source against test-only doubles — the lamp-control double
# (lamp_control_mock.c, fail-off recording) and the OSAL doubles
# (osal_test_support.c: pthread mutexes, captured logging, settable
# monotonic clock) — plus the vendored Unity framework, and runs as a
# normal CTest executable on the host.
#
# A deterministic test clock is injected through
# app_state_config_t::now_ms and an optional transition observer records
# every (from, to, event, owner, session) transition, so the fault-
# injection tests fully control time and observe every transition:
#
#   - every failure transition forces the lamp output inactive,
#   - online is reachable only through all five gates,
#   - the provisioning gate (entry only from NETWORK, return to NETWORK on
#     SUCCEEDED, degraded SAFE_OFF on FAILED with the bounded retry budget,
#     illegal from every other state, stale-session rejection),
#   - the reconnect loop (disconnect -> bounded backoff -> re-gate ->
#     online) with an anti-storm budget,
#   - timeouts (connect/sync/wait) and watchdog expiry,
#   - watchdog recovery through an external reset,
#   - OTA entry/exit (begin -> OTA -> end -> boot -> re-boot -> online,
#     and OTA failure -> safe-off),
#   - stale-session and wrong-owner callbacks are rejected and counted,
#     with the safety-first fail-off before stale disconnect drops.
#
# Usage:
#   cmake -S tests/app_state -B <build-dir>
#   cmake --build <build-dir>
#   ctest --test-dir <build-dir> --output-on-failure
#   # or run the binary directly:
#   <build-dir>/app_state_tests

cmake_minimum_required(VERSION 3.16)
project(hq_led_lamp_app_state_tests LANGUAGES C)

set(APP_STATE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/app_state)
set(HQ_APP_SERVICES_DIR ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_app_services)
set(LAMP_CONTROL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/include)
set(HAL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/hal/hq_hal/include)
set(OSAL_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal/include)
set(OSAL_IMPL_DIR ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal/posix)
set(LAMP_CONTROL_UNITY_DIR ${CMAKE_CURRENT_LIST_DIR}/../lamp_control/unity)

find_package(Threads REQUIRED)

add_executable(app_state_tests
    ${CMAKE_CURRENT_LIST_DIR}/app_state_test.c
    ${CMAKE_CURRENT_LIST_DIR}/lamp_control_mock.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_test_support.c
    ${APP_STATE_DIR}/app_state.c
    ${HQ_APP_SERVICES_DIR}/hq_app_state.c
    ${LAMP_CONTROL_UNITY_DIR}/unity.c
)

target_include_directories(app_state_tests PRIVATE
    ${APP_STATE_DIR}/include
    ${HQ_APP_SERVICES_DIR}/include
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${HAL_INCLUDE_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${LAMP_CONTROL_UNITY_DIR}
)

# Match the platform project's strict host-test flags where Unity tolerates
# them; Unity's own sources rarely trigger warnings on current GCC/Clang.
target_compile_options(app_state_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)

target_link_libraries(app_state_tests PRIVATE Threads::Threads)

enable_testing()
add_test(NAME app_state_tests COMMAND app_state_tests)
set_tests_properties(app_state_tests PROPERTIES LABELS "unit;app_state")

# ---------------------------------------------------------------------------
# supervisor_tests — the production supervisor of the Home Assistant profile
# (TASK-506A)
#
# The second executable compiles `main/app_main.c` itself, so the HA gate
# sequence, the READY-triggered fail-off release and the disconnect fail-off
# are asserted against the shipped supervisor body instead of a re-implementation.
# It links the same production components the firmware does for the parts that
# can run on a host:
#
#   - components/app_state + hq_app_state (the machine),
#   - components/lamp_control (the fail-off barrier and the applied state),
#   - components/ota_manager/ota_boot_confirm.c (TASK-414 owner),
#   - the test OSAL doubles (osal_test_support.c),
#
# plus the doubles of everything the host cannot run (supervisor_doubles.c) and
# the ESP headers app_main.c includes (stub/, minimal declarations) — exactly
# the way tests/tb_application links the platform mqtt_app double.
#
# The config_supervisor/ stub of hq_config.h mirrors the HOME ASSISTANT product
# profile, so hq_app_state.c exposes the HA state/event set: NETWORK ->
# (PROVISIONING) -> TLS -> ONLINE, with no SYNC gate.  The TASK-115 suite keeps
# its own config/ stub with the ThingsBoard gate set.
# ---------------------------------------------------------------------------
set(KLC_SUPERVISOR_PRODUCT_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/lamp_control.c
    ${CMAKE_CURRENT_LIST_DIR}/../../components/ota_manager/ota_boot_confirm.c
)

set(KLC_SUPERVISOR_TEST_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/supervisor_test.c
    ${CMAKE_CURRENT_LIST_DIR}/supervisor_doubles.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_test_support.c
    ${CMAKE_CURRENT_LIST_DIR}/../../tests/lamp_control/hal_pwm_mock.c
    ${CMAKE_CURRENT_LIST_DIR}/../../main/app_main.c
    ${APP_STATE_DIR}/app_state.c
    ${HQ_APP_SERVICES_DIR}/hq_app_state.c
    ${KLC_SUPERVISOR_PRODUCT_SOURCES}
    ${LAMP_CONTROL_UNITY_DIR}/unity.c
)

add_executable(supervisor_tests ${KLC_SUPERVISOR_TEST_SOURCES})

target_include_directories(supervisor_tests PRIVATE
    # The supervisor and the product headers it includes.
    ${CMAKE_CURRENT_LIST_DIR}/../../main
    ${CMAKE_CURRENT_LIST_DIR}/../../components/app_config/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/device_identity/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/factory_reset/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_fs/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/mqtt_cfg/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/network_manager/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/ota_manager/include
    ${CMAKE_CURRENT_LIST_DIR}/../../components/wifi_provisioning_manager/include
    ${APP_STATE_DIR}/include
    ${LAMP_CONTROL_INCLUDE_DIR}
    ${HQ_APP_SERVICES_DIR}/include
    ${HAL_INCLUDE_DIR}
    ${OSAL_INCLUDE_DIR}
    ${OSAL_IMPL_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/connectivity/hq_mongoose
    ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/third_party/mongoose
    # The harness: the ESP header stubs, the HA gate configuration stub and the
    # host-test OSAL support.
    ${CMAKE_CURRENT_LIST_DIR}/stub
    ${CMAKE_CURRENT_LIST_DIR}/config_supervisor
    ${CMAKE_CURRENT_LIST_DIR}
    ${LAMP_CONTROL_UNITY_DIR}
)

# The supervisor's test hook (see the KLC_SUPERVISOR_TEST_HARNESS section of
# main/app_main.c): it exports the shipped iteration/init bodies to the suite.
# The product image never defines it, so the firmware is unaffected.
target_compile_definitions(supervisor_tests PRIVATE
    KLC_SUPERVISOR_TEST_HARNESS=1)

# Strict flags for the product sources, the doubles and the suite; the vendored
# Unity and the ESP-header stubs are relaxed like in every other project.
target_compile_options(supervisor_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
# `main/app_main.c` is firmware code: it is compiled with the product's warning
# level, not the host-test one (the ESP log macros and the fixed-width product
# types are not -Wpedantic clean, exactly like on target).
set_source_files_properties(
    ${CMAKE_CURRENT_LIST_DIR}/../../main/app_main.c
    ${CMAKE_CURRENT_LIST_DIR}/../../components/lamp_control/lamp_control.c
    ${CMAKE_CURRENT_LIST_DIR}/../../components/ota_manager/ota_boot_confirm.c
    ${LAMP_CONTROL_UNITY_DIR}/unity.c
    PROPERTIES COMPILE_OPTIONS "-w")

target_link_libraries(supervisor_tests PRIVATE Threads::Threads)

add_test(NAME supervisor_tests COMMAND supervisor_tests)
set_tests_properties(supervisor_tests PROPERTIES LABELS "unit;app_state")

message(STATUS "Tests: Building application state machine host test (app_state_tests)")
message(STATUS "Tests: Building HA supervisor host test (supervisor_tests)")