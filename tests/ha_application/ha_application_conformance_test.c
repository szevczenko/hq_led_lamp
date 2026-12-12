/**
 * @file ha_application_conformance_test.c
 * @brief Contract-conformance tests: the product state document and command
 *        handling against the platform light discovery contract (TASK-505)
 *
 * The platform Home Assistant integration discovers a dimmable `light` entity
 * whose discovery document carries two value templates into the state topic and
 * two command topics (`hq_homeassistant/ha_integration.c`, `s_entities`):
 *
 *     state_value_template        {{ 'ON' if value_json.light.on else 'OFF' }}
 *     brightness_value_template   {{ value_json.light.brightness }}
 *     brightness_scale            HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX
 *     command_topic               hq/v1/<site>/<id>/cmd/set_light
 *     brightness_command_topic    hq/v1/<site>/<id>/cmd/set_brightness
 *     brightness_command_template {"brightness": {{ value }}}
 *
 * This suite pins the product to exactly that contract, in both directions:
 *
 *   - it asserts the template/command/scale constants above verbatim (a product
 *     change that drifts from the platform document fails here),
 *   - it evaluates the two templates over the state document the component
 *     really publishes (a small evaluator for exactly those two expressions,
 *     because the host build has no Jinja engine) and asserts the rendered
 *     `ON`/`OFF` and brightness equal the state the lamp reports,
 *   - it constructs the payloads the platform's own command templates produce
 *     (`ON`/`OFF`, `{"brightness": N}`) and drives them through
 *     ha_application_on_command(), asserting the answer confirms the state the
 *     templates will read back,
 *   - it asserts the product publishes no discovery document of its own: the
 *     published documents carry the state members only, so the platform entity
 *     set remains the single source of entity documents (D2).
 *
 * It is a test-only suite: no product source changes on its account (unless it
 * finds a mismatch, which it reports as a failure).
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
/* The platform contract (transcribed from ha_integration.c, s_entities)  */
/* --------------------------------------------------------------------- */

/** Value template of the light on/off state. */
#define PLATFORM_LIGHT_STATE_TEMPLATE \
    "{{ 'ON' if value_json.light.on else 'OFF' }}"
/** Value template of the light brightness. */
#define PLATFORM_LIGHT_BRIGHTNESS_TEMPLATE "{{ value_json.light.brightness }}"
/** Brightness scale advertised for the light (discovery `brightness_scale`). */
#define PLATFORM_LIGHT_BRIGHTNESS_SCALE HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX
/** Command names of the light. */
#define PLATFORM_LIGHT_COMMAND "set_light"
#define PLATFORM_LIGHT_BRIGHTNESS_COMMAND "set_brightness"
/** Command template of the brightness command. */
#define PLATFORM_LIGHT_BRIGHTNESS_COMMAND_TEMPLATE "{\"brightness\": {{ value }}}"

/**
 * @brief Render the on/off template over a state document.
 *
 * The one expression the platform value template uses is
 * `'ON' if value_json.light.on else 'OFF'`, so the evaluator is exactly that
 * ternary: a missing or false member renders `OFF`, a true one `ON` — which is
 * also what Home Assistant does with a member the document does not carry.
 *
 * @return The rendered payload; never NULL.
 */
static const char *render_state_template(const cJSON *document)
{
    const cJSON *light = cJSON_GetObjectItemCaseSensitive(document, "light");
    const cJSON *on = cJSON_GetObjectItemCaseSensitive(light, "on");

    return cJSON_IsTrue(on) ? "ON" : "OFF";
}

/**
 * @brief Render the brightness template over a state document.
 *
 * @return The rendered brightness, or -1 when the member is absent or not a
 *         number (Home Assistant reports the value as unknown then).
 */
static int render_brightness_template(const cJSON *document)
{
    const cJSON *light = cJSON_GetObjectItemCaseSensitive(document, "light");
    const cJSON *brightness =
        cJSON_GetObjectItemCaseSensitive(light, "brightness");

    if (!cJSON_IsNumber(brightness))
    {
        return -1;
    }
    return brightness->valueint;
}

/* --------------------------------------------------------------------- */
/* Integration double (records the published documents)                   */
/* --------------------------------------------------------------------- */

#define DOUBLE_MAX_DOCUMENTS 64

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
    TEST_ASSERT_TRUE_MESSAGE(s_double.document_count < DOUBLE_MAX_DOCUMENTS,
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

#define DEFAULT_PERIOD_MS 10000u

static uint32_t s_now_ms;

static uint32_t test_now_ms(void)
{
    return s_now_ms;
}

static char s_response[HQ_INTEGRATION_RESPONSE_MAX_BYTES];

static void app_init(void)
{
    ha_application_config_t config;

    double_reset();
    lamp_mock_reset();
    s_now_ms = 1000u;

    memset(&config, 0, sizeof(config));
    config.ops = &k_ops;
    config.telemetry_period_ms = DEFAULT_PERIOD_MS;
    config.now_ms = test_now_ms;

    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_OK, ha_application_init(&config));
    ha_application_on_connected();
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

/** Publish whatever the module owes and return the last document (owned). */
static cJSON *latest_document(void)
{
    s_now_ms += HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS;
    ha_application_poll();
    TEST_ASSERT_GREATER_THAN_UINT(0u, s_double.document_count);
    {
        cJSON *document =
            cJSON_Parse(s_double.documents[s_double.document_count - 1u]);

        TEST_ASSERT_NOT_NULL(document);
        return document;
    }
}

/** Assert the templates render the state the lamp actually holds. */
static void assert_template_render_matches_the_lamp(void)
{
    lamp_applied_state_t applied;
    cJSON *document;
    const char *rendered_on;
    int rendered_brightness;

    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));

    document = latest_document();
    rendered_on = render_state_template(document);
    rendered_brightness = render_brightness_template(document);

    TEST_ASSERT_EQUAL_STRING(applied.output_active ? "ON" : "OFF", rendered_on);
    TEST_ASSERT_EQUAL_INT((int)applied.brightness_percent,
                          rendered_brightness);
    /* The rendered brightness is always inside the advertised scale, so Home
     * Assistant can express it. */
    TEST_ASSERT_TRUE(rendered_brightness >= 0);
    TEST_ASSERT_TRUE(rendered_brightness <= PLATFORM_LIGHT_BRIGHTNESS_SCALE);

    cJSON_Delete(document);
}

void setUp(void)
{
    ha_application_deinit();
    mqtt_app_mock_reset();
    double_reset();
    lamp_mock_reset();
    memset(s_response, 0, sizeof(s_response));
    s_now_ms = 1000u;
}

void tearDown(void)
{
    ha_application_deinit();
    double_reset();
    lamp_mock_reset();
}

/* --------------------------------------------------------------------- */
/* The contract constants                                                 */
/* --------------------------------------------------------------------- */

static void test_platform_contract_constants(void)
{
    /* The values this suite evaluates against are the platform's, so a drift in
     * the product constants is caught here rather than on the wire. */
    TEST_ASSERT_EQUAL_INT(100, PLATFORM_LIGHT_BRIGHTNESS_SCALE);
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_LIGHT_BRIGHTNESS_MAX,
                          PLATFORM_LIGHT_BRIGHTNESS_SCALE);
    TEST_ASSERT_EQUAL_STRING(PLATFORM_LIGHT_COMMAND,
                             HA_APPLICATION_COMMAND_SET_LIGHT);
    TEST_ASSERT_EQUAL_STRING(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                             HA_APPLICATION_COMMAND_SET_BRIGHTNESS);

    /* Both command names fit the product's own name bound, so the bound never
     * rejects a real command. */
    TEST_ASSERT_TRUE(strlen(PLATFORM_LIGHT_COMMAND) <=
                     HA_APPLICATION_COMMAND_NAME_MAX_LEN);
    TEST_ASSERT_TRUE(strlen(PLATFORM_LIGHT_BRIGHTNESS_COMMAND) <=
                     HA_APPLICATION_COMMAND_NAME_MAX_LEN);

    /* The templates are the documented ones, and the payload the brightness
     * template produces fits the product bound. */
    TEST_ASSERT_NOT_NULL(strstr(PLATFORM_LIGHT_STATE_TEMPLATE,
                                "value_json.light.on"));
    TEST_ASSERT_NOT_NULL(strstr(PLATFORM_LIGHT_BRIGHTNESS_TEMPLATE,
                                "value_json.light.brightness"));
    TEST_ASSERT_TRUE(strlen(PLATFORM_LIGHT_BRIGHTNESS_COMMAND_TEMPLATE) <
                     HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES);
}

/* --------------------------------------------------------------------- */
/* State document -> discovery templates                                  */
/* --------------------------------------------------------------------- */

static void test_state_document_renders_the_platform_templates(void)
{
    app_init();

    /* D5: a fresh boot renders OFF with brightness 0. */
    assert_template_render_matches_the_lamp();
    {
        cJSON *document = latest_document();

        TEST_ASSERT_EQUAL_STRING("OFF", render_state_template(document));
        TEST_ASSERT_EQUAL_INT(0, render_brightness_template(document));
        cJSON_Delete(document);
    }

    /* A command changes what the templates read, without any product-side
     * discovery work. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                  "{\"brightness\":37}"));
    assert_template_render_matches_the_lamp();
    {
        cJSON *document = latest_document();

        TEST_ASSERT_EQUAL_STRING("ON", render_state_template(document));
        TEST_ASSERT_EQUAL_INT(37, render_brightness_template(document));
        cJSON_Delete(document);
    }

    /* The scale extremes are expressible and render exactly. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                  "{\"brightness\":100}"));
    assert_template_render_matches_the_lamp();
    {
        cJSON *document = latest_document();

        TEST_ASSERT_EQUAL_INT(PLATFORM_LIGHT_BRIGHTNESS_SCALE,
                              render_brightness_template(document));
        TEST_ASSERT_EQUAL_STRING("ON", render_state_template(document));
        cJSON_Delete(document);
    }

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                  "{\"brightness\":1}"));
    assert_template_render_matches_the_lamp();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_COMMAND,
                                  "{\"payload\":\"OFF\"}"));
    assert_template_render_matches_the_lamp();
    {
        cJSON *document = latest_document();

        TEST_ASSERT_EQUAL_STRING("OFF", render_state_template(document));
        cJSON_Delete(document);
    }
}

static void test_product_publishes_no_discovery_document(void)
{
    app_init();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_COMMAND,
                                  "{\"payload\":\"ON\"}"));
    assert_template_render_matches_the_lamp();

    for (unsigned index = 0u; index < s_double.document_count; index++)
    {
        cJSON *document = cJSON_Parse(s_double.documents[index]);
        const cJSON *member;

        TEST_ASSERT_NOT_NULL_MESSAGE(document, s_double.documents[index]);

        /* D2: the platform entity set is the single source of entity documents.
         * A product discovery document would carry `~`, `uniq_id`,
         * `state_topic`, `command_topic` or `device`; none may appear. */
        TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(document, "~"));
        TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(document, "uniq_id"));
        TEST_ASSERT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "state_topic"));
        TEST_ASSERT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "command_topic"));
        TEST_ASSERT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "brightness_scale"));
        TEST_ASSERT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "value_template"));
        TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(document, "device"));
        TEST_ASSERT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "availability_topic"));

        /* It is the state document: the four platform members (+ the two
         * product members) and nothing else. */
        member = cJSON_GetObjectItemCaseSensitive(document, "light");
        TEST_ASSERT_TRUE(cJSON_IsObject(member));
        TEST_ASSERT_NOT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "uptime_ms"));
        TEST_ASSERT_NOT_NULL(
            cJSON_GetObjectItemCaseSensitive(document, "state"));
        TEST_ASSERT_EQUAL_INT(5, cJSON_GetArraySize(document));

        cJSON_Delete(document);
    }
}

/* --------------------------------------------------------------------- */
/* Platform command payloads -> product handling                          */
/* --------------------------------------------------------------------- */

static void test_platform_command_payloads_are_accepted(void)
{
    app_init();

    /* The two payloads Home Assistant's own light entity publishes on the
     * command topic (the adapter normalises them into {"payload": ...}). */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_COMMAND,
                                  "{\"payload\":\"ON\"}"));
    assert_template_render_matches_the_lamp();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_COMMAND,
                                  "{\"payload\":\"OFF\"}"));
    assert_template_render_matches_the_lamp();

    /* The payload the brightness command template produces for the whole
     * advertised range: {"brightness": <1..scale>}. */
    for (int value = 1; value <= PLATFORM_LIGHT_BRIGHTNESS_SCALE; value += 33)
    {
        char payload[64];

        (void)snprintf(payload, sizeof(payload), "{\"brightness\": %d}", value);
        TEST_ASSERT_EQUAL_INT_MESSAGE(HQ_INTEGRATION_COMMAND_ACCEPTED,
                                      deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                              payload),
                                      payload);
        assert_template_render_matches_the_lamp();
    }
}

static void test_brightness_above_the_scale_is_rejected_with_the_range(void)
{
    app_init();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                  "{\"brightness\": 40}"));
    assert_template_render_matches_the_lamp();

    /* Home Assistant never sends a value above brightness_scale, but a
     * misconfigured client can: the answer is a rejection carrying the range,
     * and the templates keep rendering the state the device holds. */
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_REJECTED,
        deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                "{\"brightness\": 101}"));
    {
        cJSON *root = cJSON_Parse(s_response);
        const cJSON *max;

        TEST_ASSERT_NOT_NULL(root);
        TEST_ASSERT_TRUE(
            cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(root, "ok")));
        max = cJSON_GetObjectItemCaseSensitive(root, "max");
        TEST_ASSERT_TRUE(cJSON_IsNumber(max));
        TEST_ASSERT_EQUAL_INT(PLATFORM_LIGHT_BRIGHTNESS_SCALE, max->valueint);
        cJSON_Delete(root);
    }

    assert_template_render_matches_the_lamp();
    {
        cJSON *document = latest_document();

        TEST_ASSERT_EQUAL_INT(40, render_brightness_template(document));
        TEST_ASSERT_EQUAL_STRING("ON", render_state_template(document));
        cJSON_Delete(document);
    }
}

static void test_command_answer_confirms_what_the_templates_will_read(void)
{
    app_init();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver(PLATFORM_LIGHT_BRIGHTNESS_COMMAND,
                                  "{\"brightness\": 64}"));
    {
        cJSON *answer = cJSON_Parse(s_response);
        cJSON *document;
        const cJSON *answer_on;
        const cJSON *answer_brightness;

        TEST_ASSERT_NOT_NULL(answer);
        answer_on = cJSON_GetObjectItemCaseSensitive(answer, "on");
        answer_brightness =
            cJSON_GetObjectItemCaseSensitive(answer, "brightness");
        TEST_ASSERT_TRUE(cJSON_IsBool(answer_on));
        TEST_ASSERT_TRUE(cJSON_IsNumber(answer_brightness));

        /* The answer the client receives is the state the templates render on
         * the next publication: no optimistic value, no clamp. */
        document = latest_document();
        TEST_ASSERT_EQUAL_STRING(render_state_template(document),
                                 cJSON_IsTrue(answer_on) ? "ON" : "OFF");
        TEST_ASSERT_EQUAL_INT(render_brightness_template(document),
                              answer_brightness->valueint);
        cJSON_Delete(document);
        cJSON_Delete(answer);
    }
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    int failures;

    UNITY_BEGIN();

    RUN_TEST(test_platform_contract_constants);
    RUN_TEST(test_state_document_renders_the_platform_templates);
    RUN_TEST(test_product_publishes_no_discovery_document);
    RUN_TEST(test_platform_command_payloads_are_accepted);
    RUN_TEST(test_brightness_above_the_scale_is_rejected_with_the_range);
    RUN_TEST(test_command_answer_confirms_what_the_templates_will_read);

    failures = UNITY_END();

    if ((mock_deinit_count != 0) || (mock_publish_count != 0) ||
        (mock_subscribe_count != 0) || mock_connected)
    {
        (void)fprintf(stderr,
                      "FAIL: the component touched the MQTT transport "
                      "(deinit=%d publish=%d subscribe=%d connected=%d)\n",
                      mock_deinit_count, mock_publish_count,
                      mock_subscribe_count, (int)mock_connected);
        return failures + 1;
    }

    return failures;
}
