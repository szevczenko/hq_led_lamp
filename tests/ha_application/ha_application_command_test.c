/**
 * @file ha_application_command_test.c
 * @brief Host tests for the command side of the Home Assistant application
 *        component (TASK-504A)
 *
 * Runs the production components/ha_application command handler against the
 * platform's own `hq_integration.h` contract (the header only — the component
 * reaches the implementation through its operations table) plus the
 * lamp-control double, which models the production apply/fail-off precedence.
 *
 * The suite drives ha_application_on_command() exactly the way the platform
 * adapter does: the payload arrives as a JSON object
 * (`hq_integration_command_t::payload_json`), the response buffer is the
 * adapter's and the returned result decides whether it is published on
 * `.../cmd/<name>/res`.
 *
 * Coverage per the TASK-504A definition of done:
 *   - valid `set_light` (ON / OFF, both documented payload shapes) and
 *     `set_brightness` (0, an interior value and the documented maximum),
 *   - invalid payloads: malformed JSON, non-objects, missing members, wrong
 *     JSON types, fractional brightness, an unsupported ON/OFF string,
 *   - oversized payloads (bounded before parsing) and an over-long command
 *     name,
 *   - out-of-range brightness (above the documented maximum, negative): the
 *     lamp keeps its state and the answer carries the reason and the range,
 *   - duplicates: a retransmitted command that asks for the state the output
 *     already holds does not touch the hardware,
 *   - the Home Assistant ordering (`set_brightness` then `set_light`), i.e. the
 *     two commands of one light entity in the order a dimmer sends them,
 *   - the D5 initial-state policy (nothing is energized before the first
 *     command) and the disconnect fail-off,
 *   - the fail-off barrier precedence: a latched barrier answers with an error
 *     and never applies (LAMP_ERR_BLOCKED_BY_FAIL_OFF),
 *   - hardware failures are reported and never answered as a success,
 *   - the command-triggered publication is deferred to poll() and rate limited,
 *   - secret exclusion: no payload, credential or certificate path is echoed
 *     into a response, a document or a log line.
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

#define DOUBLE_MAX_DOCUMENTS 64

typedef struct integration_double {
    char   documents[DOUBLE_MAX_DOCUMENTS][HA_APPLICATION_STATE_MAX_BYTES];
    unsigned document_count;
    unsigned publish_calls;
    unsigned status_calls;
    hq_integration_connection_t connection;
    hq_integration_result_t status_result;
    hq_integration_result_t publish_result;
} integration_double_t;

static integration_double_t s_double;

static void double_reset(void)
{
    memset(&s_double, 0, sizeof(s_double));
    s_double.connection = HQ_INTEGRATION_CONNECTION_READY;
    s_double.status_result = HQ_INTEGRATION_OK;
    s_double.publish_result = HQ_INTEGRATION_OK;
}

static hq_integration_result_t double_publish_state(const char *state_json)
{
    s_double.publish_calls++;

    if (state_json == NULL)
    {
        return HQ_INTEGRATION_ERR_INVALID_ARGUMENT;
    }
    if (s_double.publish_result != HQ_INTEGRATION_OK)
    {
        return s_double.publish_result;
    }
    if (s_double.document_count < DOUBLE_MAX_DOCUMENTS)
    {
        (void)snprintf(s_double.documents[s_double.document_count],
                       sizeof(s_double.documents[0]), "%s", state_json);
    }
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
    if (s_double.status_result != HQ_INTEGRATION_OK)
    {
        return s_double.status_result;
    }

    memset(out_status, 0, sizeof(*out_status));
    out_status->initialized = true;
    out_status->command_handler_set = true;
    out_status->connection = s_double.connection;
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

/** The response buffer the adapter hands to the handler. */
static char s_response[HQ_INTEGRATION_RESPONSE_MAX_BYTES];

/**
 * @brief Deliver one command the way the platform adapter does.
 *
 * @return The handler result.
 */
static hq_integration_command_result_t deliver(const char *name,
                                               const char *payload_json,
                                               uint32_t request_id)
{
    hq_integration_command_t command;

    memset(s_response, 0, sizeof(s_response));
    command.name = name;
    command.payload_json = payload_json;
    command.request_id = request_id;
    return ha_application_on_command(&command, s_response, sizeof(s_response),
                                     NULL);
}

/** Parse the recorded response (caller deletes). */
static cJSON *response_json(void)
{
    cJSON *root = cJSON_Parse(s_response);

    TEST_ASSERT_NOT_NULL_MESSAGE(root, s_response);
    return root;
}

/** Assert the response of a rejection and its reason. */
static void assert_rejected(const char *name, const char *payload_json,
                            const char *reason)
{
    hq_integration_command_result_t result =
        deliver(name, payload_json, 1u);
    cJSON *root;
    const cJSON *error;

    TEST_ASSERT_EQUAL_INT_MESSAGE(HQ_INTEGRATION_COMMAND_REJECTED, result,
                                  s_response);
    TEST_ASSERT_NOT_EQUAL('\0', s_response[0]);

    root = response_json();
    TEST_ASSERT_TRUE(cJSON_IsObject(root));
    TEST_ASSERT_TRUE(cJSON_IsFalse(
        cJSON_GetObjectItemCaseSensitive(root, "ok")));
    error = cJSON_GetObjectItemCaseSensitive(root, "error");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsString(error), s_response);
    TEST_ASSERT_EQUAL_STRING(reason, error->valuestring);
    cJSON_Delete(root);
}

/** Assert the state the lamp reports, as the document sees it. */
static void assert_lamp(bool on, unsigned brightness)
{
    lamp_applied_state_t applied;

    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    TEST_ASSERT_EQUAL_INT(on ? 1 : 0, applied.output_active ? 1 : 0);
    TEST_ASSERT_EQUAL_UINT(brightness,
                           (unsigned)applied.brightness_percent);
}

/**
 * @brief Assert the output is electrically off, whatever the held brightness.
 *
 * A fail-off (and `set_light OFF`) keeps the requested brightness for protocol
 * consistency and drops only `output_active`, exactly like lamp_control does.
 */
static void assert_lamp_dark(void)
{
    lamp_applied_state_t applied;

    memset(&applied, 0, sizeof(applied));
    TEST_ASSERT_EQUAL_INT(LAMP_OK, lamp_control_get_applied_state(&applied));
    TEST_ASSERT_FALSE(applied.output_active);
}

/**
 * @brief Assert every RGB channel the command applied is at full scale.
 *
 * lamp_control_init() leaves the applied channels at 0 and an RGB build scales
 * each channel's duty by its own level, so a command that preserved those zeros
 * would answer a lit lamp while nothing lit up (TASK-513, on the target).
 */
static void assert_channels_full_scale(void)
{
    const lamp_state_t *requested = lamp_mock_last_requested();

    TEST_ASSERT_EQUAL_UINT(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                           (unsigned)requested->red);
    TEST_ASSERT_EQUAL_UINT(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                           (unsigned)requested->green);
    TEST_ASSERT_EQUAL_UINT(HA_APPLICATION_RGB_CHANNEL_LEVEL,
                           (unsigned)requested->blue);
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
/* set_light                                                              */
/* --------------------------------------------------------------------- */

static void test_set_light_on_applies_the_default_brightness(void)
{
    cJSON *root;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);

    /* D5: the lamp comes up dark and has no brightness yet. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 1u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_lamp(true, HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT);

    root = response_json();
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "ok")));
    member = cJSON_GetObjectItemCaseSensitive(root, "on");
    TEST_ASSERT_TRUE(cJSON_IsTrue(member));
    member = cJSON_GetObjectItemCaseSensitive(root, "brightness");
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT,
                          member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(root, "pwm_duty");
    TEST_ASSERT_EQUAL_INT((int)HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT * 100,
                          member->valueint);
    cJSON_Delete(root);

    /* The first valid command is the D5 milestone. */
    TEST_ASSERT_TRUE(ha_application_has_applied_command());
}

/**
 * @brief An accepted command names every channel level the lamp needs.
 *
 * The platform light entity carries a power state and a brightness only, and
 * lamp_control_init() leaves the applied RGB channels at 0 — which a duty of 0
 * scales to nothing.  This is the TASK-513 on-target finding: without the
 * channel levels the device answered `ok:true, on:true, pwm_duty:5000` while
 * the physical output stayed dark.
 */
static void test_commands_apply_full_scale_channels(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* D5 start: the lamp is dark and its channels are the init zeros. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":50}", 1u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_lamp(true, 50u);
    assert_channels_full_scale();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}", 2u));
    assert_lamp_dark();
    assert_channels_full_scale();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 3u));
    assert_lamp(true, 50u);
    assert_channels_full_scale();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":100}", 4u));
    assert_lamp(true, 100u);
    assert_channels_full_scale();
}

static void test_set_light_off_applies_off(void)
{
    cJSON *root;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":70}", 1u));
    assert_lamp(true, 70u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}", 2u));
    /* Off is a power transition: the output is dark and the brightness the lamp
     * holds is kept, so switching back on restores it. */
    assert_lamp_dark();
    assert_lamp(false, 70u);

    root = response_json();
    member = cJSON_GetObjectItemCaseSensitive(root, "on");
    TEST_ASSERT_TRUE(cJSON_IsFalse(member));
    member = cJSON_GetObjectItemCaseSensitive(root, "pwm_duty");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    cJSON_Delete(root);
}

static void test_set_light_accepts_the_object_form(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* A client that publishes the state document directly sends {"on": ...}. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"on\":true}", 1u));
    assert_lamp(true, HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"on\":false}", 2u));
    assert_lamp_dark();
}

static void test_set_light_keeps_the_held_brightness(void)
{
    app_init(DEFAULT_PERIOD_MS);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":33}", 1u));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}", 2u));
    /* Switching back on restores the brightness the device holds. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 3u));
    assert_lamp(true, 33u);
}

static void test_set_light_rejects_unknown_payload_values(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* An ON/OFF string the platform never sends is a rejection, not an "off". */
    assert_rejected("set_light", "{\"payload\":\"BLINK\"}",
                    "invalid payload");
    assert_rejected("set_light", "{\"payload\":\"on\"}", "invalid payload");
    assert_rejected("set_light", "{\"payload\":\"\"}", "invalid payload");
    assert_rejected("set_light", "{\"payload\":true}", "wrong type");
    assert_rejected("set_light", "{\"on\":\"yes\"}", "wrong type");
    assert_rejected("set_light", "{\"on\":7}", "wrong type");
    assert_rejected("set_light", "{}", "missing payload member");
    assert_rejected("set_light", "{\"brightness\":10}",
                    "missing payload member");

    /* Nothing was applied and the lamp is still dark (fail-off posture). */
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    assert_lamp(false, 0u);
    TEST_ASSERT_FALSE(ha_application_has_applied_command());
}

/* --------------------------------------------------------------------- */
/* set_brightness                                                         */
/* --------------------------------------------------------------------- */

static void test_set_brightness_applies_the_documented_range(void)
{
    app_init(DEFAULT_PERIOD_MS);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":1}", 1u));
    assert_lamp(true, 1u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":50}", 2u));
    assert_lamp(true, 50u);

    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_ACCEPTED,
        deliver("set_brightness", "{\"brightness\":100}", 3u));
    assert_lamp(true, 100u);

    /* A brightness of 0 is "off", which is the documented effect of the
     * command (Home Assistant's own model of the dimmable light). */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":0}", 4u));
    assert_lamp(false, 0u);

    TEST_ASSERT_EQUAL_UINT(4u, lamp_mock_apply_calls());
}

static void test_set_brightness_rejects_out_of_range_and_keeps_state(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* First a valid state, so "the lamp keeps its state" is a real assertion. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":42}", 1u));
    assert_lamp(true, 42u);

    assert_rejected("set_brightness", "{\"brightness\":101}", "out of range");
    assert_rejected("set_brightness", "{\"brightness\":255}", "out of range");
    assert_rejected("set_brightness", "{\"brightness\":100000}",
                    "out of range");
    assert_rejected("set_brightness", "{\"brightness\":-1}", "out of range");
    /* A fractional percentage is never truncated into a state. */
    assert_rejected("set_brightness", "{\"brightness\":42.5}", "out of range");

    /* Never clamped, never applied: the held state is untouched. */
    assert_lamp(true, 42u);
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    /* The rejection carries the discovered range, so a client can recover. */
    {
        cJSON *root;

        (void)deliver("set_brightness", "{\"brightness\":101}", 2u);
        root = response_json();
        TEST_ASSERT_EQUAL_INT(
            0, cJSON_GetObjectItemCaseSensitive(root, "min")->valueint);
        TEST_ASSERT_EQUAL_INT(
            HA_APPLICATION_LIGHT_BRIGHTNESS_MAX,
            cJSON_GetObjectItemCaseSensitive(root, "max")->valueint);
        cJSON_Delete(root);
    }
}

static void test_set_brightness_rejects_bad_payloads(void)
{
    app_init(DEFAULT_PERIOD_MS);

    assert_rejected("set_brightness", "{}", "missing payload member");
    assert_rejected("set_brightness", "{\"on\":true}",
                    "missing payload member");
    assert_rejected("set_brightness", "{\"brightness\":\"50\"}", "wrong type");
    assert_rejected("set_brightness", "{\"brightness\":true}", "wrong type");
    assert_rejected("set_brightness", "{\"brightness\":null}", "wrong type");
    assert_rejected("set_brightness", "{\"brightness\":[1]}", "wrong type");
    assert_rejected("set_brightness", "{\"brightness\":{\"v\":1}}",
                    "wrong type");
    assert_rejected("set_brightness", "not json", "invalid payload");
    assert_rejected("set_brightness", "[50]", "invalid payload");
    assert_rejected("set_brightness", "\"50\"", "invalid payload");
    assert_rejected("set_brightness", "", "invalid payload");

    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    assert_lamp(false, 0u);
}

/* --------------------------------------------------------------------- */
/* Bounds                                                                 */
/* --------------------------------------------------------------------- */

static void test_oversized_payload_is_rejected_before_parsing(void)
{
    char payload[HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES + 32u];
    size_t index;

    app_init(DEFAULT_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":11}", 1u));

    /* A well-formed document that is merely too long for the product bound: the
     * length is checked before cJSON sees it, so the parser cannot be pushed
     * past the product bound by a hostile client. */
    (void)snprintf(payload, sizeof(payload), "{\"brightness\":50,\"pad\":\"");
    for (index = strlen(payload); index < sizeof(payload) - 3u; ++index)
    {
        payload[index] = 'A';
    }
    payload[sizeof(payload) - 3u] = '"';
    payload[sizeof(payload) - 2u] = '}';
    payload[sizeof(payload) - 1u] = '\0';
    TEST_ASSERT_GREATER_OR_EQUAL_UINT(HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES,
                                      strlen(payload));

    assert_rejected("set_brightness", payload, "payload too large");
    assert_rejected("set_light", payload, "payload too large");
    assert_lamp(true, 11u);
}

static void test_over_long_command_name_is_not_answered(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* A name that cannot be one of the platform commands is not this entity's
     * command, so nothing is published for it (and no light response can be
     * mistaken for a foreign entity's answer). */
    TEST_ASSERT_EQUAL_INT(
        HQ_INTEGRATION_COMMAND_UNHANDLED,
        deliver("set_brightness_and_more_than_a_name_can_hold",
                "{\"brightness\":50}", 1u));
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    TEST_ASSERT_EQUAL('\0', s_response[0]);
}

static void test_unknown_command_is_not_answered(void)
{
    app_init(DEFAULT_PERIOD_MS);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_UNHANDLED,
                          deliver("set_color", "{\"red\":10}", 1u));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_UNHANDLED,
                          deliver("get_state", "{}", 2u));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_UNHANDLED,
                          deliver("", "{}", 3u));
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    TEST_ASSERT_EQUAL('\0', s_response[0]);

    /* A malformed callback argument is unhandled as well, never a crash. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_UNHANDLED,
                          ha_application_on_command(NULL, s_response,
                                                    sizeof(s_response), NULL));
}

/* --------------------------------------------------------------------- */
/* Duplicates                                                             */
/* --------------------------------------------------------------------- */

static void test_duplicate_command_does_not_touch_the_hardware(void)
{
    cJSON *root;

    app_init(DEFAULT_PERIOD_MS);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":60}", 1u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    /* A retransmitted command (QoS 1 duplicates, an HA retry) asks for the state
     * the output already holds: it is answered as a success without a second
     * apply, so a duplicate can never re-energize anything. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":60}", 2u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_lamp(true, 60u);

    root = response_json();
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "ok")));
    TEST_ASSERT_TRUE(cJSON_IsFalse(
        cJSON_GetObjectItemCaseSensitive(root, "applied")));
    TEST_ASSERT_EQUAL_INT(
        60, cJSON_GetObjectItemCaseSensitive(root, "brightness")->valueint);
    cJSON_Delete(root);

    /* The same for the ON command at the brightness the lamp already holds. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 3u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    /* A change is applied again, so the duplicate detection is state based and
     * not a permanent lock. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":61}", 4u));
    TEST_ASSERT_EQUAL_UINT(2u, lamp_mock_apply_calls());
    assert_lamp(true, 61u);
}

/* --------------------------------------------------------------------- */
/* Home Assistant ordering                                                */
/* --------------------------------------------------------------------- */

static void test_ha_ordering_set_brightness_then_set_light(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* This is the order Home Assistant's light entity sends with the
     * documented brightness_command_topic: the brightness first (which also
     * switches the lamp on), then the state command.  The result must be the
     * brightness the user picked, with the lamp on. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":25}", 1u));
    assert_lamp(true, 25u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 2u));
    /* The ON command keeps the brightness: it only restores a default when the
     * held brightness is 0. */
    assert_lamp(true, 25u);

    /* Off, then on again through the pairing: still the picked brightness. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}", 3u));
    assert_lamp_dark();
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 4u));
    assert_lamp(true, 25u);

    /* An "on" at brightness 0 restores the default, because a lamp that is on at
     * 0 would look off to Home Assistant. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":0}", 5u));
    assert_lamp_dark();
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 6u));
    assert_lamp(true, HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT);

    /* The inverse ordering (state command, then brightness) lands on the
     * brightness too. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"OFF\"}", 7u));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":80}", 8u));
    assert_lamp(true, 80u);
}

/* --------------------------------------------------------------------- */
/* Initial state and fail-off (D5)                                        */
/* --------------------------------------------------------------------- */

static void test_initial_state_is_dark_until_the_first_command(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* Nothing the module does on its own energizes the lamp. */
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    TEST_ASSERT_FALSE(ha_application_has_applied_command());
    assert_lamp(false, 0u);

    ha_application_on_connected();
    ha_application_poll();
    s_now_ms += DEFAULT_PERIOD_MS * 3u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    assert_lamp(false, 0u);

    /* The state document reports the dark lamp. */
    TEST_ASSERT_GREATER_THAN_UINT(0u, s_double.document_count);
    {
        cJSON *document =
            cJSON_Parse(s_double.documents[s_double.document_count - 1u]);
        const cJSON *light;

        TEST_ASSERT_NOT_NULL(document);
        light = cJSON_GetObjectItemCaseSensitive(document, "light");
        TEST_ASSERT_TRUE(
            cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(light, "on")));
        cJSON_Delete(document);
    }

    /* The first valid command is the only thing that switches it on. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_light", "{\"payload\":\"ON\"}", 1u));
    assert_lamp(true, HA_APPLICATION_DEFAULT_BRIGHTNESS_PERCENT);
    TEST_ASSERT_TRUE(ha_application_has_applied_command());
}

static void test_disconnect_forces_the_output_inactive(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":90}", 1u));
    assert_lamp(true, 90u);
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_force_inactive_calls());

    /* D5: a disconnect always forces the output inactive. */
    ha_application_on_disconnected();
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_force_inactive_calls());
    TEST_ASSERT_TRUE(lamp_mock_fail_off_latched());
    assert_lamp_dark();

    /* The D5 milestone is a property of the boot, not of the session. */
    TEST_ASSERT_TRUE(ha_application_has_applied_command());

    /* A repeated disconnect is harmless (idempotent fail-off). */
    ha_application_on_disconnected();
    TEST_ASSERT_EQUAL_UINT(2u, lamp_mock_force_inactive_calls());
}

static void test_command_after_disconnect_is_blocked_by_the_barrier(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":90}", 1u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    ha_application_on_disconnected();

    /* The barrier the disconnect latched is honoured: the command is answered
     * with the reason and never applied, so a lost session cannot be followed by
     * an energized lamp. */
    assert_rejected("set_brightness", "{\"brightness\":90}",
                    "fail-off latched");
    assert_rejected("set_light", "{\"payload\":\"ON\"}", "fail-off latched");
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_lamp_dark();

    /* The module never releases the barrier itself (D8): that is the `mqtt_cfg`
     * bridge's single session-driven action. */
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
}

static void test_latched_barrier_from_another_owner_blocks_the_command(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();

    /* The barrier can also be latched by another owner (the bridge or an
     * operator indicator path).  The command path must honour it exactly like
     * its own fail-off. */
    lamp_mock_set_fail_off_latched(true);
    assert_rejected("set_light", "{\"payload\":\"ON\"}", "fail-off latched");
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
}

/* --------------------------------------------------------------------- */
/* Hardware failures                                                      */
/* --------------------------------------------------------------------- */

static void test_hardware_failure_is_reported_and_never_a_success(void)
{
    app_init(DEFAULT_PERIOD_MS);

    lamp_mock_set_apply_result(LAMP_ERR_INTERNAL);
    assert_rejected("set_brightness", "{\"brightness\":50}",
                    "hardware failure");
    assert_rejected("set_light", "{\"payload\":\"ON\"}", "hardware failure");

    /* The D5 milestone is not reached by a failed apply. */
    TEST_ASSERT_FALSE(ha_application_has_applied_command());

    /* The output stays off (the lamp's own fail-off contract) and no document is
     * queued for a change that did not happen. */
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
}

static void test_unreadable_applied_state_does_not_report_success(void)
{
    app_init(DEFAULT_PERIOD_MS);

    lamp_mock_set_applied_result(LAMP_ERR_NOT_INITIALIZED);

    /* The handler treats an unreadable state as the safe off record and lets the
     * apply decide; a real lamp rejects it, and the answer must not claim
     * success. */
    lamp_mock_set_apply_result(LAMP_ERR_NOT_INITIALIZED);
    assert_rejected("set_brightness", "{\"brightness\":50}",
                    "hardware failure");
    TEST_ASSERT_FALSE(ha_application_has_applied_command());
}

/* --------------------------------------------------------------------- */
/* Publication of a command result                                        */
/* --------------------------------------------------------------------- */

static void test_command_defers_publication_to_the_poll_and_rate_limits_it(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* The command runs on the transport thread: it answers, but publishes
     * nothing itself. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":15}", 1u));
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* The supervisor's next poll publishes the changed state ... */
    s_now_ms += HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    {
        cJSON *document =
            cJSON_Parse(s_double.documents[s_double.document_count - 1u]);
        const cJSON *light;

        TEST_ASSERT_NOT_NULL(document);
        light = cJSON_GetObjectItemCaseSensitive(document, "light");
        TEST_ASSERT_TRUE(
            cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(light, "on")));
        TEST_ASSERT_EQUAL_INT(
            15,
            cJSON_GetObjectItemCaseSensitive(light, "brightness")->valueint);
        cJSON_Delete(document);
    }

    /* ... and a burst of commands inside one interval produces at most one
     * further document (the rate limit). */
    for (unsigned index = 0u; index < 5u; index++)
    {
        TEST_ASSERT_EQUAL_INT(
            HQ_INTEGRATION_COMMAND_ACCEPTED,
            deliver("set_brightness",
                    index % 2u ? "{\"brightness\":16}"
                               : "{\"brightness\":17}",
                    index + 2u));
    }
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    s_now_ms += HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(3u, s_double.publish_calls);

    /* The last state of the burst is what Home Assistant receives. */
    {
        cJSON *document =
            cJSON_Parse(s_double.documents[s_double.document_count - 1u]);
        const cJSON *light;

        TEST_ASSERT_NOT_NULL(document);
        light = cJSON_GetObjectItemCaseSensitive(document, "light");
        TEST_ASSERT_EQUAL_INT(
            17,
            cJSON_GetObjectItemCaseSensitive(light, "brightness")->valueint);
        cJSON_Delete(document);
    }
}

static void test_rejected_command_publishes_nothing(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    (void)deliver("set_brightness", "{\"brightness\":101}", 1u);
    (void)deliver("set_light", "{\"payload\":\"BLINK\"}", 2u);

    ha_application_poll();
    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    /* Only the periodic document; a rejection is never a state change. */
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    /* A duplicate is not a state change either (the first one is, the second
     * asks for the state the output already holds). */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":0}", 3u));
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":0}", 4u));
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

static void test_command_while_disconnected_is_not_published(void)
{
    app_init(DEFAULT_PERIOD_MS);

    /* No connect: the command still applies (the lamp is a local device), but
     * the document stays suppressed at the source. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":40}", 1u));
    assert_lamp(true, 40u);

    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
}

/* --------------------------------------------------------------------- */
/* Secret exclusion                                                       */
/* --------------------------------------------------------------------- */

static void test_command_path_never_echoes_input_or_secrets(void)
{
    static const char *const k_hostile[] = {
        "{\"payload\":\"PRIVATE-KEY-MATERIAL\"}",
        "{\"payload\":\"BEGIN PRIVATE KEY\"}",
        "{\"brightness\":\"/cert/client.key\"}",
        "{\"payload\":\"mqtts://home-assistance.local:8884\"}",
        "{\"brightness\":\"token-1234\"}",
        "{\"payload\":\"access-token\"}",
        "{\"brightness\":101,\"secret\":\"hunter2\"}",
    };

    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();

    for (size_t index = 0u;
         index < sizeof(k_hostile) / sizeof(k_hostile[0]); index++)
    {
        const hq_integration_command_result_t result =
            deliver("set_brightness", k_hostile[index], (uint32_t)index + 1u);
        const hq_integration_command_result_t light_result =
            deliver("set_light", k_hostile[index], (uint32_t)index + 100u);

        /* Every input is answered, and no part of it reaches the answer. */
        TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_REJECTED, result);
        TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_REJECTED, light_result);
        TEST_ASSERT_NULL(strstr(s_response, "PRIVATE"));
        TEST_ASSERT_NULL(strstr(s_response, "hunter2"));
        TEST_ASSERT_NULL(strstr(s_response, "token"));
        TEST_ASSERT_NULL(strstr(s_response, "/cert"));
        TEST_ASSERT_NULL(strstr(s_response, "mqtts"));
        TEST_ASSERT_NULL(strstr(s_response, "home-assistance"));
        TEST_ASSERT_NULL(strstr(s_response, "client.key"));

        /* The answer is always a well-formed object with a fixed reason. */
        {
            cJSON *root = cJSON_Parse(s_response);

            TEST_ASSERT_NOT_NULL_MESSAGE(root, s_response);
            TEST_ASSERT_TRUE(cJSON_IsString(
                cJSON_GetObjectItemCaseSensitive(root, "error")));
            cJSON_Delete(root);
        }
    }

    /* Nothing hostile was applied, and no document carries it either. */
    assert_lamp(false, 0u);
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    for (unsigned index = 0u; index < s_double.document_count; index++)
    {
        TEST_ASSERT_NULL(strstr(s_double.documents[index], "hunter2"));
        TEST_ASSERT_NULL(strstr(s_double.documents[index], "client.key"));
        TEST_ASSERT_NULL(strstr(s_double.documents[index], "PRIVATE"));
    }
}

static void test_accepted_response_carries_only_applied_values(void)
{
    cJSON *root;

    app_init(DEFAULT_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":7}", 1u));

    root = response_json();
    /* ok / on / brightness / pwm_duty and nothing else. */
    TEST_ASSERT_EQUAL_INT(4, cJSON_GetArraySize(root));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(root, "ok"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(root, "on"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(root, "brightness"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(root, "pwm_duty"));
    cJSON_Delete(root);
}

/* --------------------------------------------------------------------- */
/* Lifecycle                                                              */
/* --------------------------------------------------------------------- */

static void test_command_before_init_is_rejected(void)
{
    ha_application_deinit();

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_REJECTED,
                          deliver("set_brightness", "{\"brightness\":10}", 1u));
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());
    TEST_ASSERT_FALSE(ha_application_has_applied_command());
}

static void test_deinit_leaves_the_command_path_inert(void)
{
    app_init(DEFAULT_PERIOD_MS);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_ACCEPTED,
                          deliver("set_brightness", "{\"brightness\":10}", 1u));
    TEST_ASSERT_TRUE(ha_application_has_applied_command());

    ha_application_deinit();
    TEST_ASSERT_FALSE(ha_application_has_applied_command());

    /* After deinit the handler is inert: it answers a rejection and applies
     * nothing. */
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_COMMAND_REJECTED,
                          deliver("set_brightness", "{\"brightness\":20}", 2u));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    assert_lamp(true, 10u);

    /* A fresh init starts a fresh D5 boot. */
    app_init(DEFAULT_PERIOD_MS);
    TEST_ASSERT_FALSE(ha_application_has_applied_command());
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    int failures;

    UNITY_BEGIN();

    RUN_TEST(test_set_light_on_applies_the_default_brightness);
    RUN_TEST(test_commands_apply_full_scale_channels);
    RUN_TEST(test_set_light_off_applies_off);
    RUN_TEST(test_set_light_accepts_the_object_form);
    RUN_TEST(test_set_light_keeps_the_held_brightness);
    RUN_TEST(test_set_light_rejects_unknown_payload_values);
    RUN_TEST(test_set_brightness_applies_the_documented_range);
    RUN_TEST(test_set_brightness_rejects_out_of_range_and_keeps_state);
    RUN_TEST(test_set_brightness_rejects_bad_payloads);
    RUN_TEST(test_oversized_payload_is_rejected_before_parsing);
    RUN_TEST(test_over_long_command_name_is_not_answered);
    RUN_TEST(test_unknown_command_is_not_answered);
    RUN_TEST(test_duplicate_command_does_not_touch_the_hardware);
    RUN_TEST(test_ha_ordering_set_brightness_then_set_light);
    RUN_TEST(test_initial_state_is_dark_until_the_first_command);
    RUN_TEST(test_disconnect_forces_the_output_inactive);
    RUN_TEST(test_command_after_disconnect_is_blocked_by_the_barrier);
    RUN_TEST(test_latched_barrier_from_another_owner_blocks_the_command);
    RUN_TEST(test_hardware_failure_is_reported_and_never_a_success);
    RUN_TEST(test_unreadable_applied_state_does_not_report_success);
    RUN_TEST(test_command_defers_publication_to_the_poll_and_rate_limits_it);
    RUN_TEST(test_rejected_command_publishes_nothing);
    RUN_TEST(test_command_while_disconnected_is_not_published);
    RUN_TEST(test_command_path_never_echoes_input_or_secrets);
    RUN_TEST(test_accepted_response_carries_only_applied_values);
    RUN_TEST(test_command_before_init_is_rejected);
    RUN_TEST(test_deinit_leaves_the_command_path_inert);

    failures = UNITY_END();

    /* The command path never touches the MQTT transport (it publishes only
     * through the supervisor's poll, which goes through the operations table). */
    if ((mock_deinit_count != 0) || (mock_publish_count != 0) ||
        (mock_subscribe_count != 0) || mock_connected)
    {
        (void)fprintf(stderr,
                      "FAIL: the command path touched the MQTT transport "
                      "(deinit=%d publish=%d subscribe=%d connected=%d)\n",
                      mock_deinit_count, mock_publish_count,
                      mock_subscribe_count, (int)mock_connected);
        return failures + 1;
    }

    return failures;
}
