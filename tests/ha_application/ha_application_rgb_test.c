/**
 * @file ha_application_rgb_test.c
 * @brief Host tests for the RGB light of the Home Assistant application
 *        component (`ha_application_config_t::rgb`)
 *
 * Runs the production components/ha_application against the platform's own
 * `hq_integration.h` contract (header only) and the lamp-control double, with
 * the component configured for an RGB lamp:
 *
 *   - `set_color` applies the three channels and leaves the power state and the
 *     brightness alone (Home Assistant sends the colour at full brightness and
 *     the brightness on its own command),
 *   - every other command keeps the held colour, and a lamp that holds none yet
 *     starts white, so the first command never leaves a lit lamp dark,
 *   - invalid colours (missing, wrong type, out of range, fractional, black)
 *     are rejected with a fixed reason and leave the lamp untouched,
 *   - the state document carries `light.rgb` exactly as the platform discovery
 *     template (`{{ value_json.light.rgb | join(',') }}`) reads it,
 *   - a build without a colour output neither handles `set_color` nor
 *     publishes `light.rgb`.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "ha_application.h"
#include "hq_integration.h"
#include "lamp_control_mock.h"
#include "mqtt_app_mock.h"
#include "unity.h"

/* --------------------------------------------------------------------- */
/* Integration double                                                     */
/* --------------------------------------------------------------------- */

static char s_document[HA_APPLICATION_STATE_MAX_BYTES];
static unsigned s_document_count;

static hq_integration_result_t double_publish_state(const char *state_json)
{
    (void)snprintf(s_document, sizeof(s_document), "%s", state_json);
    s_document_count++;
    return HQ_INTEGRATION_OK;
}

static hq_integration_result_t double_status(hq_integration_status_t *out_status)
{
    memset(out_status, 0, sizeof(*out_status));
    out_status->initialized = true;
    out_status->command_handler_set = true;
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

static char s_response[HQ_INTEGRATION_RESPONSE_MAX_BYTES];

static void app_init(bool rgb)
{
    ha_application_config_t config;

    memset(&config, 0, sizeof(config));
    config.ops = &k_ops;
    config.rgb = rgb;
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_OK, ha_application_init(&config));
}

static hq_integration_command_result_t deliver(const char *name,
                                               const char *payload_json)
{
    hq_integration_command_t command;

    memset(s_response, 0, sizeof(s_response));
    command.name = name;
    command.payload_json = payload_json;
    command.request_id = 1u;
    return ha_application_on_command(&command, s_response, sizeof(s_response),
                                     NULL);
}

static void assert_colour(unsigned red, unsigned green, unsigned blue)
{
    const lamp_state_t *requested = lamp_mock_last_requested();

    TEST_ASSERT_EQUAL_UINT(red, (unsigned)requested->red);
    TEST_ASSERT_EQUAL_UINT(green, (unsigned)requested->green);
    TEST_ASSERT_EQUAL_UINT(blue, (unsigned)requested->blue);
}

static void assert_rejected(const char *name, const char *payload_json,
                            const char *reason)
{
    cJSON *root;
    const cJSON *error;

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_REJECTED,
                          deliver(name, payload_json));
    root = cJSON_Parse(s_response);
    TEST_ASSERT_NOT_NULL_MESSAGE(root, s_response);
    TEST_ASSERT_TRUE(cJSON_IsFalse(
        cJSON_GetObjectItemCaseSensitive(root, "ok")));
    error = cJSON_GetObjectItemCaseSensitive(root, "error");
    TEST_ASSERT_TRUE(cJSON_IsString(error));
    TEST_ASSERT_EQUAL_STRING(reason, error->valuestring);
    cJSON_Delete(root);
}

/** Assert `rgb` of the last answer. */
static void assert_response_rgb(unsigned red, unsigned green, unsigned blue)
{
    cJSON *root = cJSON_Parse(s_response);
    const cJSON *rgb;

    TEST_ASSERT_NOT_NULL_MESSAGE(root, s_response);
    rgb = cJSON_GetObjectItemCaseSensitive(root, "rgb");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsArray(rgb), s_response);
    TEST_ASSERT_EQUAL_INT(3, cJSON_GetArraySize(rgb));
    TEST_ASSERT_EQUAL_INT((int)red, cJSON_GetArrayItem(rgb, 0)->valueint);
    TEST_ASSERT_EQUAL_INT((int)green, cJSON_GetArrayItem(rgb, 1)->valueint);
    TEST_ASSERT_EQUAL_INT((int)blue, cJSON_GetArrayItem(rgb, 2)->valueint);
    cJSON_Delete(root);
}

void setUp(void)
{
    ha_application_deinit();
    mqtt_app_mock_reset();
    lamp_mock_reset();
    memset(s_response, 0, sizeof(s_response));
    memset(s_document, 0, sizeof(s_document));
    s_document_count = 0u;
}

void tearDown(void)
{
    ha_application_deinit();
    lamp_mock_reset();
}

/* --------------------------------------------------------------------- */
/* set_color                                                              */
/* --------------------------------------------------------------------- */

static void test_set_color_applies_the_channels_and_keeps_power_and_brightness(void)
{
    lamp_applied_state_t applied;

    app_init(true);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":50}"));

    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\": 255, \"green\": 128, \"blue\": 0}"));

    assert_colour(255u, 128u, 0u);
    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    TEST_ASSERT_TRUE(applied.output_active);
    TEST_ASSERT_EQUAL_UINT(50u, (unsigned)applied.brightness_percent);
    assert_response_rgb(255u, 128u, 0u);
}

static void test_set_color_on_a_dark_lamp_keeps_it_dark(void)
{
    lamp_applied_state_t applied;

    app_init(true);

    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":10,\"green\":20,\"blue\":30}"));
    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    TEST_ASSERT_FALSE(applied.output_active);
    TEST_ASSERT_FALSE(applied.power);

    /* Home Assistant sends the colour first and the on command last: the lamp
     * then lights up with the colour it was just given. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}"));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    TEST_ASSERT_TRUE(applied.output_active);
    assert_colour(10u, 20u, 30u);
}

static void test_other_commands_keep_the_held_colour(void)
{
    app_init(true);
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":255,\"green\":64,\"blue\":0}"));

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":70}"));
    assert_colour(255u, 64u, 0u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}"));
    assert_colour(255u, 64u, 0u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}"));
    assert_colour(255u, 64u, 0u);
}

static void test_a_lamp_that_holds_no_colour_starts_white(void)
{
    app_init(true);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":50}"));
    assert_colour(255u, 255u, 255u);
    assert_response_rgb(255u, 255u, 255u);
}

static void test_duplicate_set_color_does_not_touch_the_hardware(void)
{
    cJSON *root;

    app_init(true);
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":1,\"green\":2,\"blue\":3}"));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":1,\"green\":2,\"blue\":3}"));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    root = cJSON_Parse(s_response);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_TRUE(cJSON_IsFalse(
        cJSON_GetObjectItemCaseSensitive(root, "applied")));
    cJSON_Delete(root);
}

static void test_set_color_rejects_invalid_colours_and_keeps_state(void)
{
    app_init(true);
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":9,\"green\":8,\"blue\":7}"));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    assert_rejected("set_color", "{\"red\":1,\"green\":2}", "missing payload member");
    assert_rejected("set_color", "{\"red\":\"1\",\"green\":2,\"blue\":3}",
                    "wrong type");
    assert_rejected("set_color", "{\"red\":256,\"green\":2,\"blue\":3}",
                    "out of range");
    assert_rejected("set_color", "{\"red\":-1,\"green\":2,\"blue\":3}",
                    "out of range");
    assert_rejected("set_color", "{\"red\":1.5,\"green\":2,\"blue\":3}",
                    "out of range");
    assert_rejected("set_color", "{\"red\":0,\"green\":0,\"blue\":0}",
                    "all channels zero");
    assert_rejected("set_color", "[1,2,3]", "invalid payload");

    /* The range answer names the colour range, not the brightness one. */
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_REJECTED,
        deliver("set_color", "{\"red\":300,\"green\":2,\"blue\":3}"));
    TEST_ASSERT_NOT_NULL(strstr(s_response, "\"max\":255"));

    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_colour(9u, 8u, 7u);
}

static void test_set_color_is_blocked_by_the_fail_off_barrier(void)
{
    app_init(true);
    lamp_mock_set_fail_off_latched(true);

    assert_rejected("set_color", "{\"red\":1,\"green\":2,\"blue\":3}",
                    "fail-off latched");
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
}

/* --------------------------------------------------------------------- */
/* State document                                                         */
/* --------------------------------------------------------------------- */

static void test_state_document_carries_light_rgb(void)
{
    cJSON *root;
    const cJSON *light;
    const cJSON *rgb;

    app_init(true);
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_color", "{\"red\":255,\"green\":128,\"blue\":0}"));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":40}"));

    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_document_count);

    root = cJSON_Parse(s_document);
    TEST_ASSERT_NOT_NULL_MESSAGE(root, s_document);
    light = cJSON_GetObjectItemCaseSensitive(root, "light");
    TEST_ASSERT_TRUE(cJSON_IsObject(light));
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(light, "on")));
    TEST_ASSERT_EQUAL_INT(
        40, cJSON_GetObjectItemCaseSensitive(light, "brightness")->valueint);

    /* The member the discovery template `light.rgb | join(',')` renders as
     * "255,128,0". */
    rgb = cJSON_GetObjectItemCaseSensitive(light, "rgb");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsArray(rgb), s_document);
    TEST_ASSERT_EQUAL_INT(3, cJSON_GetArraySize(rgb));
    TEST_ASSERT_EQUAL_INT(255, cJSON_GetArrayItem(rgb, 0)->valueint);
    TEST_ASSERT_EQUAL_INT(128, cJSON_GetArrayItem(rgb, 1)->valueint);
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetArrayItem(rgb, 2)->valueint);
    cJSON_Delete(root);
}

static void test_state_document_reports_white_before_any_colour(void)
{
    app_init(true);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_document_count);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_document, "\"rgb\":[255,255,255]"),
                                 s_document);
}

/* --------------------------------------------------------------------- */
/* A lamp without a colour output                                         */
/* --------------------------------------------------------------------- */

static void test_without_rgb_set_color_is_unhandled_and_no_rgb_is_published(void)
{
    app_init(false);

    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_UNHANDLED,
        deliver("set_color", "{\"red\":1,\"green\":2,\"blue\":3}"));
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":50}"));
    assert_colour(255u, 255u, 255u);
    TEST_ASSERT_NULL(strstr(s_response, "rgb"));

    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_document_count);
    TEST_ASSERT_NULL_MESSAGE(strstr(s_document, "rgb"), s_document);
}

int main(void)
{
    int failures;

    UNITY_BEGIN();

    RUN_TEST(test_set_color_applies_the_channels_and_keeps_power_and_brightness);
    RUN_TEST(test_set_color_on_a_dark_lamp_keeps_it_dark);
    RUN_TEST(test_other_commands_keep_the_held_colour);
    RUN_TEST(test_a_lamp_that_holds_no_colour_starts_white);
    RUN_TEST(test_duplicate_set_color_does_not_touch_the_hardware);
    RUN_TEST(test_set_color_rejects_invalid_colours_and_keeps_state);
    RUN_TEST(test_set_color_is_blocked_by_the_fail_off_barrier);
    RUN_TEST(test_state_document_carries_light_rgb);
    RUN_TEST(test_state_document_reports_white_before_any_colour);
    RUN_TEST(test_without_rgb_set_color_is_unhandled_and_no_rgb_is_published);

    failures = UNITY_END();
    return failures == 0 ? 0 : 1;
}
