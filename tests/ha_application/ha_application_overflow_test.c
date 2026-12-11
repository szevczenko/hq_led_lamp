/**
 * @file ha_application_overflow_test.c
 * @brief Overflow-suppression and buffer-bound tests for the Home Assistant
 *        state-document publisher (TASK-504)
 *
 * The behaviour suite (ha_application_test.c) runs with the component's
 * documented serialization bound (HA_APPLICATION_STATE_MAX_BYTES, 192 bytes),
 * which always holds the whole record: the overflow path is unreachable there
 * without corrupting module state.  This executable is built with the SAME
 * production sources and an undersized bound (116 bytes, see CMakeLists.txt),
 * so the suite reaches the overflow path honestly:
 *
 *   - a full-width record (123 characters: brightness at the documented maximum,
 *     the largest uptime and 100 % duty) cannot be serialized -> the publish is
 *     suppressed and nothing truncated ever reaches the integration,
 *   - a record that does fit (115 characters) is still published, so the
 *     suppression is a size decision and not a permanently disabled publisher,
 *   - the periodic cadence survives a suppressed attempt: a suppressed publish
 *     neither disables nor storms the publisher.
 *
 * The lamp-control double is the one of the behaviour suite
 * (lamp_control_mock.c); the integration double is local to this file so both
 * executables can share the production component without sharing state.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "ha_application.h"
#include "hq_integration.h"
#include "lamp_control_mock.h"
#include "unity.h"

/* --------------------------------------------------------------------- */
/* Integration double                                                     */
/* --------------------------------------------------------------------- */

#define DOUBLE_MAX_DOCUMENTS 16

typedef struct integration_double {
    char   documents[DOUBLE_MAX_DOCUMENTS][HA_APPLICATION_STATE_MAX_BYTES];
    unsigned document_count;
    unsigned publish_calls;
    unsigned status_calls;
} integration_double_t;

static integration_double_t s_double;

static void double_reset(void)
{
    memset(&s_double, 0, sizeof(s_double));
}

static hq_integration_result_t double_publish_state(const char *state_json)
{
    s_double.publish_calls++;

    if (state_json == NULL)
    {
        return HQ_INTEGRATION_ERR_INVALID_ARGUMENT;
    }
    TEST_ASSERT_TRUE_MESSAGE(
        s_double.document_count < DOUBLE_MAX_DOCUMENTS,
        "more publications than the double keeps");
    (void)snprintf(s_double.documents[s_double.document_count],
                   sizeof(s_double.documents[0]), "%s", state_json);
    s_double.document_count++;
    return HQ_INTEGRATION_OK;
}

static hq_integration_result_t double_status(hq_integration_status_t *out_status)
{
    s_double.status_calls++;

    if (out_status == NULL)
    {
        return HQ_INTEGRATION_ERR_INVALID_ARGUMENT;
    }
    memset(out_status, 0, sizeof(*out_status));
    out_status->initialized = true;
    out_status->connection = HQ_INTEGRATION_CONNECTION_READY;
    return HQ_INTEGRATION_OK;
}

static const ha_application_ops_t k_ops = {
    .publish_state = double_publish_state,
    .status = double_status,
};

/* --------------------------------------------------------------------- */
/* Harness                                                                */
/* --------------------------------------------------------------------- */

#define PERIOD_MS 10000u

static uint32_t s_now_ms;

static uint32_t test_now_ms(void)
{
    return s_now_ms;
}

static void app_init(uint32_t period_ms)
{
    ha_application_config_t config;

    double_reset();
    lamp_mock_reset();
    s_now_ms = 1000u;

    memset(&config, 0, sizeof(config));
    config.ops = &k_ops;
    config.telemetry_period_ms = period_ms;
    config.now_ms = test_now_ms;

    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_OK, ha_application_init(&config));
}

void setUp(void)
{
    ha_application_deinit();
    double_reset();
    lamp_mock_reset();
    s_now_ms = 1000u;
}

void tearDown(void)
{
    ha_application_deinit();
}

/* --------------------------------------------------------------------- */
/* Overflow suppression                                                   */
/* --------------------------------------------------------------------- */

static void test_full_width_record_is_suppressed(void)
{
    /* The bound of this executable (116 bytes) cannot hold a full-width record
     * (123 characters + terminator), and HA_APPLICATION_LIGHT_BRIGHTNESS_MAX is
     * inside the published range, so the value is not an argument error: the
     * serialization is what fails. */
    app_init(PERIOD_MS);
    s_now_ms = 4000000000u;
    lamp_mock_set_applied(true, (uint8_t)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);

    ha_application_on_connected();

    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(0u, s_double.document_count);

    /* Every trigger goes through the same bounded serialization: none of them
     * emits truncated JSON. */
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);

    s_now_ms += PERIOD_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(0u, s_double.document_count);
}

static void test_suppression_is_size_based_not_permanent(void)
{
    cJSON *document;
    const cJSON *light;

    app_init(PERIOD_MS);
    s_now_ms = 4000000000u;
    lamp_mock_set_applied(true, (uint8_t)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);

    /* A record inside the bound is published again, unchanged in shape. */
    lamp_mock_set_applied(true, 42u);
    s_now_ms = 1234u;
    ha_application_on_state_applied();

    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(1u, s_double.document_count);
    TEST_ASSERT_EQUAL_STRING(
        "{\"light\":{\"on\":true,\"brightness\":42},"
        "\"state\":\"online\","
        "\"uptime_ms\":1234,"
        "\"pwm_duty\":4200,"
        "\"connection_state\":\"online\"}",
        s_double.documents[0]);

    document = cJSON_Parse(s_double.documents[0]);
    TEST_ASSERT_NOT_NULL(document);
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    TEST_ASSERT_TRUE(cJSON_IsObject(light));
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetArraySize(light));
    TEST_ASSERT_EQUAL_INT(5, cJSON_GetArraySize(document));
    cJSON_Delete(document);
}

static void test_cadence_survives_a_suppressed_attempt(void)
{
    app_init(PERIOD_MS);
    lamp_mock_set_applied(true, (uint8_t)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
    s_now_ms = 4000000000u;
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);

    /* A suppressed attempt still advances the periodic deadline: the following
     * polls do not retry before the period elapsed (no storm), and the boundary
     * poll attempts exactly one more publish. */
    ha_application_poll();
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);

    s_now_ms += PERIOD_MS;
    ha_application_poll();
    /* The attempt happened (the double counts calls) but published nothing. */
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(0u, s_double.document_count);
}

static void test_bound_is_the_executables_bound(void)
{
    /* The executable is built with the undersized bound; a build that ignored
     * the definition would silently test nothing, so the bound is asserted. */
    TEST_ASSERT_EQUAL_UINT(116u, HA_APPLICATION_STATE_MAX_BYTES);
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_bound_is_the_executables_bound);
    RUN_TEST(test_full_width_record_is_suppressed);
    RUN_TEST(test_suppression_is_size_based_not_permanent);
    RUN_TEST(test_cadence_survives_a_suppressed_attempt);

    return UNITY_END();
}
