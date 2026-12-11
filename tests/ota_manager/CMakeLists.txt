# ota_manager host tests
#
# Compiles the platform OTA manager through the KLC adapter against a
# controllable tb_firmware_update double, and the OSAL-owned boot
# confirmation (TASK-414) against a controllable OSAL OTA double.  Unity runs
# both suites as two CTest entries.
#
# Usage:
#   cmake -S tests/ota_manager -B <build-dir>
#   cmake --build <build-dir>
#   ctest --test-dir <build-dir> --output-on-failure

cmake_minimum_required(VERSION 3.16)
project(hq_led_lamp_ota_manager_tests LANGUAGES C)

set(OTA_DIR          ${CMAKE_CURRENT_LIST_DIR}/../../components/ota_manager)
set(TB_DIR           ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_thingsboard)
set(TB_INCLUDE_DIR   ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/integrations/hq_thingsboard/include)
set(OSAL_DIR         ${CMAKE_CURRENT_LIST_DIR}/../../platform/hq_platform/src/core/hq_osal)
set(UNITY_DIR        ${CMAKE_CURRENT_LIST_DIR}/../lamp_control/unity)

add_executable(ota_manager_tests
    ${CMAKE_CURRENT_LIST_DIR}/ota_manager_test.c
    ${CMAKE_CURRENT_LIST_DIR}/tb_firmware_update_mock.c
    ${TB_DIR}/tb_ota_manager.c
    ${OTA_DIR}/ota_manager.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(ota_manager_tests PRIVATE
    ${OTA_DIR}/include
    ${TB_INCLUDE_DIR}
    ${OSAL_DIR}/include
    ${OSAL_DIR}/posix
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${UNITY_DIR}
)

target_compile_options(ota_manager_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(${UNITY_DIR}/unity.c PROPERTIES COMPILE_OPTIONS "-w")

# The boot-confirmation unit talks to the OSAL only through osal_ota.h,
# osal_log.h and osal_task.h, so the test links the OSAL double instead of a
# platform backend.
add_executable(ota_boot_confirm_tests
    ${CMAKE_CURRENT_LIST_DIR}/ota_boot_confirm_test.c
    ${CMAKE_CURRENT_LIST_DIR}/osal_ota_mock.c
    ${OTA_DIR}/ota_boot_confirm.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(ota_boot_confirm_tests PRIVATE
    ${OTA_DIR}/include
    ${OSAL_DIR}/include
    ${OSAL_DIR}/posix
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/config
    ${UNITY_DIR}
)

target_compile_options(ota_boot_confirm_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(${UNITY_DIR}/unity.c PROPERTIES COMPILE_OPTIONS "-w")

enable_testing()
add_test(NAME ota_manager_tests COMMAND ota_manager_tests)
set_tests_properties(ota_manager_tests PROPERTIES LABELS "unit;ota_manager")
add_test(NAME ota_boot_confirm_tests COMMAND ota_boot_confirm_tests)
set_tests_properties(ota_boot_confirm_tests PROPERTIES LABELS "unit;ota_manager")

# Profile split of the OTA path (TASK-507, D3 = (c) defer): the assertions read
# the tracked build files, so the subject is the build metadata that decides
# which profile gets which OTA half — no platform source and no double is
# involved.  KLC_REPO_ROOT is handed to the test so it never guesses the
# checkout layout.
add_executable(ota_profile_split_tests
    ${CMAKE_CURRENT_LIST_DIR}/ota_profile_split_test.c
    ${UNITY_DIR}/unity.c
)

target_include_directories(ota_profile_split_tests PRIVATE ${UNITY_DIR})
target_compile_options(ota_profile_split_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_source_files_properties(${UNITY_DIR}/unity.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_definitions(ota_profile_split_tests PRIVATE
    KLC_REPO_ROOT="${CMAKE_CURRENT_LIST_DIR}/../..")

add_test(NAME ota_profile_split_tests COMMAND ota_profile_split_tests)
set_tests_properties(ota_profile_split_tests PROPERTIES
    LABELS "unit;ota_manager")
