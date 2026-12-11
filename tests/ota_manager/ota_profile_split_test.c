/**
 * @file ota_profile_split_test.c
 * @brief Host tests for the OTA split between the two product profiles
 *        (TASK-507, decision D3 = (c) defer).
 *
 * The tree ships two images from one source tree, and only one of them has an
 * OTA download/apply path:
 *
 *   - ThingsBoard profile: `ota_manager` compiles its download/apply half and
 *     requires `hq_thingsboard` (which carries `tb_ota_manager`),
 *   - Home Assistant profile: no `tb_ota_manager`, no `hq_ota_http`, and the
 *     integration-neutral boot confirmation (`ota_boot_confirm.c`, TASK-414)
 *     is still compiled — `osal_ota` stays the single confirmation owner.
 *
 * The assertions read the shipped build files rather than a copy of them, so a
 * change that quietly moves the ThingsBoard OTA supervisor into the HA image
 * (or drops the boot confirmation from it) fails here.  This complements the
 * source-level gates of `scripts/ci/check_migration_gates.py`: those check the
 * repository's own invariants, this one keeps the split visible in the host
 * test matrix the task gates on.
 *
 * No double is involved and no platform source is compiled: the subject is the
 * build metadata that decides which sources a profile gets.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unity.h"

#ifndef KLC_REPO_ROOT
#error "KLC_REPO_ROOT must point at the repository root"
#endif

#define MAX_FILE_BYTES (64 * 1024)

/** Whole tracked file as a NUL-terminated heap string; TEST_ASSERT on failure. */
static char *read_repo_file(const char *relative)
{
    char path[1024];
    char *buffer;
    size_t length;
    FILE *file;

    TEST_ASSERT_TRUE_MESSAGE(
        (size_t)snprintf(path, sizeof(path), "%s/%s", KLC_REPO_ROOT, relative)
            < sizeof(path),
        "repository-relative path too long");
    file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);

    buffer = (char *)calloc(1u, MAX_FILE_BYTES + 1u);
    TEST_ASSERT_NOT_NULL(buffer);
    length = fread(buffer, 1u, MAX_FILE_BYTES, file);
    fclose(file);
    TEST_ASSERT_TRUE_MESSAGE(length > 0u, path);
    buffer[length] = '\0';
    return buffer;
}

static const char *const HA_PROFILE =
    "defconfig/kitchen_led_controller_ha.defconfig";
static const char *const TB_PROFILE =
    "defconfig/kitchen_led_controller.defconfig";

/* --------------------------------------------------------------------- */
/* 1. The Home Assistant profile has no OTA download/apply path          */
/* --------------------------------------------------------------------- */

static void test_ha_profile_keeps_the_thingsboard_ota_supervisor_out(void)
{
    char *text = read_repo_file(HA_PROFILE);

    TEST_ASSERT_NULL_MESSAGE(strstr(text, "CONFIG_HQ_OTA_HTTP=y"),
                             "the HA profile must not enable the HTTP OTA "
                             "transport (D3 = (c) defer)");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "# CONFIG_HQ_OTA_HTTP is not set"),
                                 "the HA profile must record the disabled "
                                 "symbol explicitly, as the other platform "
                                 "defaults do");
    TEST_ASSERT_NULL(strstr(text, "CONFIG_HQ_THINGSBOARD=y"));
    TEST_ASSERT_NULL(strstr(text, "CONFIG_HQ_INTEGRATION_THINGSBOARD=y"));
    TEST_ASSERT_NOT_NULL(strstr(text, "CONFIG_HQ_INTEGRATION_HOMEASSISTANT=y"));

    free(text);
}

static void test_every_profile_keeps_the_bootloader_rollback_symbol(void)
{
    const char *const profiles[] = { HA_PROFILE, TB_PROFILE };

    for (size_t i = 0u; i < sizeof(profiles) / sizeof(profiles[0]); ++i)
    {
        char *text = read_repo_file(profiles[i]);
        TEST_ASSERT_NOT_NULL_MESSAGE(
            strstr(text, "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y"),
            profiles[i]);
        free(text);
    }
}

/* --------------------------------------------------------------------- */
/* 2. `ota_manager` compiles the confirmation in both profiles           */
/* --------------------------------------------------------------------- */

static void test_ota_manager_compiles_the_supervisor_only_for_thingsboard(void)
{
    char *cmake = read_repo_file("components/ota_manager/CMakeLists.txt");

    /* The ThingsBoard branch gets the download/apply supervisor; the other
     * branch (the HA image) gets the boot confirmation alone. */
    TEST_ASSERT_NOT_NULL_MESSAGE(
        strstr(cmake,
               "set(KLC_OTA_SRCS \"ota_manager.c\" \"ota_boot_confirm.c\")"),
        "the ThingsBoard branch must compile the download/apply supervisor");
    TEST_ASSERT_NOT_NULL_MESSAGE(
        strstr(cmake, "set(KLC_OTA_SRCS \"ota_boot_confirm.c\")"),
        "the non-ThingsBoard branch must compile the boot confirmation, "
        "otherwise the HA image would lose the L5 confirmation owner");
    TEST_ASSERT_NOT_NULL(strstr(cmake, "ota_boot_confirm.c"));
    TEST_ASSERT_NOT_NULL(strstr(cmake, "PRIV_REQUIRES hq_osal"));

    free(cmake);
}

static void test_tb_ota_manager_is_a_thingsboard_only_requirement(void)
{
    char *cmake = read_repo_file("components/ota_manager/CMakeLists.txt");
    char *gate = strstr(cmake, "CONFIG_HQ_INTEGRATION_THINGSBOARD");
    char *else_branch;

    TEST_ASSERT_NOT_NULL_MESSAGE(gate, "the profile gate must be explicit");

    /* `hq_thingsboard` (which carries tb_ota_manager) is requested before the
     * `else`, i.e. only for the ThingsBoard profile; the HA branch must not
     * name it. */
    else_branch = strstr(gate, "else()");
    TEST_ASSERT_NOT_NULL_MESSAGE(else_branch, "the gate must have an else()");
    TEST_ASSERT_TRUE_MESSAGE(strstr(gate, "hq_thingsboard") < else_branch,
                             "hq_thingsboard must be requested inside the "
                             "ThingsBoard branch only");
    TEST_ASSERT_NULL_MESSAGE(
        strstr(else_branch, "hq_thingsboard"),
        "the Home Assistant branch must not require hq_thingsboard");
    TEST_ASSERT_NULL_MESSAGE(
        strstr(cmake, "tb_ota_manager"),
        "tb_ota_manager is a platform component that hq_thingsboard brings in; "
        "the product must not request it by name in either profile");

    free(cmake);
}

static void test_the_confirmation_source_has_no_thingsboard_dependency(void)
{
    char *source = read_repo_file("components/ota_manager/ota_boot_confirm.c");

    /* The confirmation must stay integration-neutral: it talks to the OSAL
     * only, so the HA image can keep it without a ThingsBoard session. */
    TEST_ASSERT_NULL(strstr(source, "tb_"));
    TEST_ASSERT_NULL(strstr(source, "thingsboard"));
    TEST_ASSERT_NOT_NULL(strstr(source, "osal_ota_init"));
    TEST_ASSERT_NOT_NULL(strstr(source, "osal_ota_confirm_running_image"));

    free(source);
}

/* --------------------------------------------------------------------- */
/* 3. The main component asks for the OTA components the profile has     */
/* --------------------------------------------------------------------- */

static void test_main_requests_ota_manager_in_both_profiles(void)
{
    char *cmake = read_repo_file("main/CMakeLists.txt");

    TEST_ASSERT_NOT_NULL_MESSAGE(
        strstr(cmake, "ota_boot_confirm"),
        "main/CMakeLists.txt must keep documenting where the confirmation "
        "comes from");
    TEST_ASSERT_NOT_NULL(strstr(cmake, "ota_manager"));

    free(cmake);
}

void setUp(void)
{
}

void tearDown(void)
{
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ha_profile_keeps_the_thingsboard_ota_supervisor_out);
    RUN_TEST(test_every_profile_keeps_the_bootloader_rollback_symbol);
    RUN_TEST(test_ota_manager_compiles_the_supervisor_only_for_thingsboard);
    RUN_TEST(test_tb_ota_manager_is_a_thingsboard_only_requirement);
    RUN_TEST(test_the_confirmation_source_has_no_thingsboard_dependency);
    RUN_TEST(test_main_requests_ota_manager_in_both_profiles);
    return UNITY_END();
}
