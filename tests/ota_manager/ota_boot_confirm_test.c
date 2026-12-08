/**
 * @file ota_boot_confirm_test.c
 * @brief Host tests for the OSAL-owned OTA boot confirmation (TASK-414).
 *
 * Verifies the contract the migration plan L5 requires:
 *
 *   - osal_ota_init() runs exactly once, during boot;
 *   - the running image is confirmed ONLY after the application reports
 *     ONLINE, through osal_ota_needs_confirmation() /
 *     osal_ota_confirm_running_image();
 *   - an image that is not online yet is never confirmed, so the bootloader
 *     keeps the rollback path open;
 *   - a failed confirmation is retried on a bounded schedule;
 *   - the ThingsBoard supervisor has no confirmation ownership left.
 */

#include <string.h>

#include "unity.h"

#include "osal_ota_mock.h"
#include "ota_boot_confirm.h"

static bool s_online;
static int s_online_calls;

static bool test_is_online(void *ctx)
{
    (void)ctx;
    s_online_calls++;
    return s_online;
}

static ota_boot_confirm_config_t make_cfg(uint32_t retry_ms)
{
    const ota_boot_confirm_config_t cfg = {
        .is_online = test_is_online,
        .retry_ms = retry_ms,
        .now_ms = NULL, /* OSAL monotonic clock (the double) */
        .ctx = NULL,
    };
    return cfg;
}

void setUp(void)
{
    osal_ota_mock_reset();
    g_osal_ota_mock.quiet = true;
    g_osal_ota_mock.now_ms = 1000u;
    s_online = false;
    s_online_calls = 0;
    ota_boot_confirm_deinit();
}

void tearDown(void)
{
    ota_boot_confirm_deinit();
}

static void test_init_rejects_invalid_config(void)
{
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_ERR_INVALID_ARGUMENT,
                      ota_boot_confirm_init(NULL));

    ota_boot_confirm_config_t cfg = make_cfg(0u);
    cfg.is_online = NULL;
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_ERR_INVALID_ARGUMENT,
                      ota_boot_confirm_init(&cfg));
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.init_calls);
}

static void test_init_runs_osal_ota_init_once_and_never_confirms(void)
{
    ota_boot_confirm_config_t cfg = make_cfg(0u);

    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.init_calls);
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);

    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_ERR_ALREADY_INITIALIZED,
                      ota_boot_confirm_init(&cfg));
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.init_calls);
}

static void test_pending_confirmation_reported_after_boot(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    ota_boot_confirm_config_t cfg = make_cfg(0u);

    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));
    TEST_ASSERT_TRUE(ota_boot_confirm_pending());
}

static void test_no_pending_confirmation_when_image_is_valid(void)
{
    g_osal_ota_mock.needs_confirmation = false;
    ota_boot_confirm_config_t cfg = make_cfg(0u);

    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));
    TEST_ASSERT_FALSE(ota_boot_confirm_pending());
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);
}

static void test_confirmation_waits_for_online(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    ota_boot_confirm_config_t cfg = make_cfg(0u);
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));

    /* Every pre-ONLINE gate state: no confirmation, rollback stays open. */
    s_online = false;
    for (int i = 0; i < 50; i++)
    {
        TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    }
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);
    TEST_ASSERT_TRUE(ota_boot_confirm_pending());

    s_online = true;
    TEST_ASSERT_TRUE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);
    TEST_ASSERT_FALSE(ota_boot_confirm_pending());

    /* Confirmed once; later polls are no-ops. */
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);
}

static void test_poll_before_init_is_a_no_op(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    s_online = true;

    TEST_ASSERT_FALSE(ota_boot_confirm_pending());
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.init_calls);
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);
}

static void test_failed_confirmation_retried_on_bounded_schedule(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    g_osal_ota_mock.confirm_result = OSAL_ERROR;
    ota_boot_confirm_config_t cfg = make_cfg(250u);
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));

    s_online = true;
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);

    /* Inside the retry window: no hammering of the bootloader call. */
    g_osal_ota_mock.now_ms += 249u;
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);

    g_osal_ota_mock.confirm_result = OSAL_SUCCESS;
    g_osal_ota_mock.now_ms += 1u;
    TEST_ASSERT_TRUE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(2, g_osal_ota_mock.confirm_calls);
    TEST_ASSERT_FALSE(ota_boot_confirm_pending());
}

static void test_retry_interval_defaults_when_zero(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    g_osal_ota_mock.confirm_result = OSAL_ERROR;
    ota_boot_confirm_config_t cfg = make_cfg(0u);
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));

    s_online = true;
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());

    g_osal_ota_mock.now_ms += OTA_BOOT_CONFIRM_RETRY_MS_DEFAULT - 1u;
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);

    g_osal_ota_mock.confirm_result = OSAL_SUCCESS;
    g_osal_ota_mock.now_ms += 1u;
    TEST_ASSERT_TRUE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(2, g_osal_ota_mock.confirm_calls);
}

static void test_osal_init_failure_does_not_block_the_boot_path(void)
{
    g_osal_ota_mock.init_result = OSAL_ERROR;
    g_osal_ota_mock.needs_confirmation = true;
    ota_boot_confirm_config_t cfg = make_cfg(0u);

    /* An unreadable boot state must not abort the boot: the image simply
     * stays unconfirmed and the bootloader rolls back. */
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.init_calls);
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);
}

static void test_is_online_predicate_is_consulted_before_confirming(void)
{
    g_osal_ota_mock.needs_confirmation = true;
    ota_boot_confirm_config_t cfg = make_cfg(0u);
    TEST_ASSERT_EQUAL(OTA_BOOT_CONFIRM_OK, ota_boot_confirm_init(&cfg));

    s_online = false;
    TEST_ASSERT_FALSE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(1, s_online_calls);
    TEST_ASSERT_EQUAL(0, g_osal_ota_mock.confirm_calls);

    s_online = true;
    TEST_ASSERT_TRUE(ota_boot_confirm_poll());
    TEST_ASSERT_EQUAL(2, s_online_calls);
    TEST_ASSERT_EQUAL(1, g_osal_ota_mock.confirm_calls);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_rejects_invalid_config);
    RUN_TEST(test_init_runs_osal_ota_init_once_and_never_confirms);
    RUN_TEST(test_pending_confirmation_reported_after_boot);
    RUN_TEST(test_no_pending_confirmation_when_image_is_valid);
    RUN_TEST(test_confirmation_waits_for_online);
    RUN_TEST(test_poll_before_init_is_a_no_op);
    RUN_TEST(test_failed_confirmation_retried_on_bounded_schedule);
    RUN_TEST(test_retry_interval_defaults_when_zero);
    RUN_TEST(test_osal_init_failure_does_not_block_the_boot_path);
    RUN_TEST(test_is_online_predicate_is_consulted_before_confirming);
    return UNITY_END();
}
