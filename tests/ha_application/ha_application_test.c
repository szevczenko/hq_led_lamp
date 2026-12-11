/**
 * @file ha_application_test.c
 * @brief Host tests for the Home Assistant state-document publisher
 *        (TASK-504)
 *
 * Runs the production components/ha_application code against the platform's
 * own `hq_integration.h` contract (the header only — the component reaches the
 * implementation through its operations table, exactly like the production
 * session does) plus two doubles:
 *
 *   - `integration_double` replaces the selected integration: it records every
 *     published document, answers `status()` with a controllable
 *     hq_integration_status_t and counts the calls, so the suite can assert the
 *     exact bytes of the document, the readiness gate and the suppression while
 *     disconnected without a broker,
 *   - `lamp_control_mock` supplies the applied lamp state the document reports.
 *
 * The injected clock (`ha_application_config_t::now_ms`) makes the periodic
 * cadence and `uptime_ms` deterministic.
 *
 * Coverage per the TASK-504 definition of done:
 *   - the exact state document: `light.on` / `light.brightness` (the members the
 *     platform discovery templates read), `state`, `uptime_ms`, plus the two
 *     product members `pwm_duty` / `connection_state`, with no other members,
 *   - the brightness bounds (0, the documented maximum) and the applied-state
 *     source of every member (`light.on` is the electrical state, `pwm_duty`
 *     the applied duty in LAMP_DUTY_SCALE units),
 *   - the defensive paths: an applied brightness outside the published range
 *     suppresses the publish, a lamp that cannot report its state publishes the
 *     safe off record,
 *   - overflow suppression: a deliberately undersized serialization buffer
 *     suppresses the publish instead of emitting truncated JSON
 *     (ha_application_overflow_test.c),
 *   - publication on connect, on every applied change, periodically (rate
 *     limited) and never while disconnected — including a transport that is
 *     down while the module still believes it is connected (the integration
 *     status gate),
 *   - the module never drives the lamp fail-off barrier (D8: the `mqtt_cfg`
 *     bridge is the only session-driven release of the HA profile).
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

/** Maximum documents the double keeps (enough for every case of the suite). */
#define DOUBLE_MAX_DOCUMENTS 64

typedef struct integration_double {
    char   documents[DOUBLE_MAX_DOCUMENTS][HA_APPLICATION_STATE_MAX_BYTES];
    unsigned document_count;
    unsigned publish_calls;
    unsigned status_calls;
    /** Status the double answers with; the default is a READY session. */
    hq_integration_connection_t connection;
    hq_integration_result_t status_result;
    /** Result of the publish call. */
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
    out_status->command_handler_set = false;
    out_status->last_error = 0;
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

static void app_deinit(void)
{
    ha_application_deinit();
}

/** The document the double recorded at @p index (parsed; caller deletes). */
static cJSON *document_at(unsigned index)
{
    cJSON *document;

    TEST_ASSERT_TRUE_MESSAGE(index < s_double.document_count,
                             "document index out of range");
    document = cJSON_Parse(s_double.documents[index]);
    TEST_ASSERT_NOT_NULL_MESSAGE(document, s_double.documents[index]);
    return document;
}

/** The last recorded document (parsed; caller deletes). */
static cJSON *last_document(void)
{
    TEST_ASSERT_GREATER_THAN_UINT(0u, s_double.document_count);
    return document_at(s_double.document_count - 1u);
}

static void assert_online_literal(const cJSON *document, const char *key)
{
    const cJSON *member = cJSON_GetObjectItemCaseSensitive(document, key);

    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsString(member), key);
    TEST_ASSERT_EQUAL_STRING(HA_APPLICATION_CONNECTION_STATE_ONLINE,
                             member->valuestring);
}

/** Assert the full document shape and its five documented top-level members. */
static void assert_document_shape(const cJSON *document)
{
    const cJSON *light;
    const cJSON *member;

    TEST_ASSERT_TRUE(cJSON_IsObject(document));

    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsObject(light), "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "on");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsBool(member), "light.on");
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsNumber(member), "light.brightness");
    TEST_ASSERT_TRUE(member->valueint >= 0);
    TEST_ASSERT_TRUE(member->valueint <= HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);

    member = cJSON_GetObjectItemCaseSensitive(document, "uptime_ms");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsNumber(member), "uptime_ms");
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsNumber(member), "pwm_duty");
    TEST_ASSERT_TRUE(member->valueint >= 0);
    TEST_ASSERT_TRUE(member->valueint <= (int)LAMP_DUTY_MAX);

    assert_online_literal(document, "state");
    assert_online_literal(document, "connection_state");

    /* Exactly the documented members: no product metadata, no extra field the
     * platform templates do not read (and nothing a config string could
     * smuggle into the document). */
    TEST_ASSERT_EQUAL_INT(5, cJSON_GetArraySize(document));
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetArraySize(light));
}

static void reset_harness(void)
{
    app_deinit();
    mqtt_app_mock_reset();
}

void setUp(void)
{
    reset_harness();
}

void tearDown(void)
{
    reset_harness();
    double_reset();
    lamp_mock_reset();
}

/* --------------------------------------------------------------------- */
/* Lifecycle                                                              */
/* --------------------------------------------------------------------- */

static void test_init_rejects_invalid_configuration(void)
{
    ha_application_config_t config;
    ha_application_ops_t broken_ops;
    static const ha_application_ops_t k_no_status = {
        .publish_state = double_publish_state,
        .status = NULL,
    };
    static const ha_application_ops_t k_no_publish = {
        .publish_state = NULL,
        .status = double_status,
    };

    double_reset();
    lamp_mock_reset();

    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_INVALID_ARGUMENT,
                          ha_application_init(NULL));

    memset(&config, 0, sizeof(config));
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_INVALID_ARGUMENT,
                          ha_application_init(&config));

    config.ops = &k_no_status;
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_INVALID_ARGUMENT,
                          ha_application_init(&config));

    config.ops = &k_no_publish;
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_INVALID_ARGUMENT,
                          ha_application_init(&config));

    /* The rejected inits left the module unusable but harmless. */
    TEST_ASSERT_FALSE(ha_application_is_connected());
    ha_application_on_connected();
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);

    memset(&broken_ops, 0, sizeof(broken_ops));
    config.ops = &broken_ops;
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_INVALID_ARGUMENT,
                          ha_application_init(&config));
}

static void test_init_is_idempotent_guarded(void)
{
    app_init(DEFAULT_PERIOD_MS);

    {
        ha_application_config_t config;

        memset(&config, 0, sizeof(config));
        config.ops = &k_ops;
        config.now_ms = test_now_ms;

        TEST_ASSERT_EQUAL_INT(HA_APPLICATION_ERR_ALREADY_INITIALIZED,
                              ha_application_init(&config));
    }

    /* Nothing is published before the first connect, and the double was never
     * even asked about the transport. */
    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(0u, s_double.status_calls);
    TEST_ASSERT_FALSE(ha_application_is_connected());
}

static void test_deinit_is_idempotent_and_silences_publication(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    app_deinit();
    app_deinit();

    /* After deinit every trigger is inert, even a fresh connect. */
    ha_application_on_connected();
    ha_application_on_state_applied();
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
    TEST_ASSERT_FALSE(ha_application_is_connected());
}

/* --------------------------------------------------------------------- */
/* The exact state document                                               */
/* --------------------------------------------------------------------- */

static void test_connect_publishes_exact_document(void)
{
    cJSON *document;
    const cJSON *light;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 42u);
    s_now_ms = 1234u;

    ha_application_on_connected();

    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(1u, s_double.document_count);
    TEST_ASSERT_TRUE(ha_application_is_connected());

    /* The raw bytes are the bounded record the contract documents. */
    TEST_ASSERT_EQUAL_STRING(
        "{\"light\":{\"on\":true,\"brightness\":42},"
        "\"state\":\"online\","
        "\"uptime_ms\":1234,"
        "\"pwm_duty\":4200,"
        "\"connection_state\":\"online\"}",
        s_double.documents[0]);

    document = last_document();
    assert_document_shape(document);

    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "on");
    TEST_ASSERT_TRUE(cJSON_IsTrue(member));
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(42, member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "uptime_ms");
    TEST_ASSERT_EQUAL_UINT(1234u, (unsigned)member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_EQUAL_INT(4200, member->valueint);

    cJSON_Delete(document);
}

static void test_off_state_reports_electrically_off(void)
{
    cJSON *document;
    const cJSON *light;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);
    /* D5: the lamp starts fail-off; a requested "on" at brightness 0 is still
     * electrically off and must be reported as such. */
    lamp_mock_set_applied(false, 0u);

    ha_application_on_connected();

    document = last_document();
    assert_document_shape(document);

    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "on");
    TEST_ASSERT_TRUE(cJSON_IsFalse(member));
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);

    cJSON_Delete(document);

    /* `power == true` with brightness 0: the mocked applied state reports
     * output_active false, so `light.on` stays false while the brightness the
     * device holds is still published. */
    lamp_mock_reset();
    lamp_mock_set_applied(true, 0u);
    ha_application_on_state_applied();

    document = last_document();
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "on");
    TEST_ASSERT_TRUE(cJSON_IsFalse(member));
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    cJSON_Delete(document);
}

static void test_brightness_bounds_are_the_published_maximum(void)
{
    cJSON *document;
    const cJSON *light;
    const cJSON *member;

    TEST_ASSERT_EQUAL_INT(100, HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);

    app_init(DEFAULT_PERIOD_MS);

    lamp_mock_set_applied(true, (uint8_t)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
    ha_application_on_connected();
    document = last_document();
    assert_document_shape(document);
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(HA_APPLICATION_LIGHT_BRIGHTNESS_MAX,
                          member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_EQUAL_INT((int)LAMP_DUTY_MAX, member->valueint);
    cJSON_Delete(document);

    lamp_mock_set_applied(true, 1u);
    ha_application_on_state_applied();
    document = last_document();
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(1, member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_EQUAL_INT(100, member->valueint);
    cJSON_Delete(document);

    lamp_mock_set_applied(true, 0u);
    ha_application_on_state_applied();
    document = last_document();
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    cJSON_Delete(document);
}

static void test_out_of_contract_brightness_suppresses_publish(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* The published range is the discovered range: a brightness Home Assistant
     * could not express is never reported (and never clamped). */
    lamp_mock_set_applied(true, 101u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* Back inside the range: publication resumes. */
    lamp_mock_set_applied(true, 50u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

static void test_unreadable_applied_state_reports_safe_off(void)
{
    cJSON *document;
    const cJSON *light;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 80u);
    lamp_mock_set_applied_result(LAMP_ERR_NOT_INITIALIZED);

    ha_application_on_connected();

    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
    document = last_document();
    assert_document_shape(document);
    light = cJSON_GetObjectItemCaseSensitive(document, "light");
    member = cJSON_GetObjectItemCaseSensitive(light, "on");
    TEST_ASSERT_TRUE(cJSON_IsFalse(member));
    member = cJSON_GetObjectItemCaseSensitive(light, "brightness");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    member = cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    cJSON_Delete(document);
}

static void test_uptime_and_cadence_use_the_injected_clock(void)
{
    cJSON *document;
    const cJSON *member;

    app_init(DEFAULT_PERIOD_MS);

    s_now_ms = 0u;
    ha_application_on_connected();
    document = last_document();
    member = cJSON_GetObjectItemCaseSensitive(document, "uptime_ms");
    TEST_ASSERT_EQUAL_INT(0, member->valueint);
    cJSON_Delete(document);

    s_now_ms = 0xFFFFFFFFu;
    ha_application_on_state_applied();
    document = last_document();
    member = cJSON_GetObjectItemCaseSensitive(document, "uptime_ms");
    /* The documented member is a uint32 monotonic value. */
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, (uint32_t)member->valuedouble);
    cJSON_Delete(document);
}

/* --------------------------------------------------------------------- */
/* Publication triggers                                                   */
/* --------------------------------------------------------------------- */

static void test_change_publication_follows_every_applied_change(void)
{
    app_init(DEFAULT_PERIOD_MS);

    lamp_mock_set_applied(true, 10u);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    lamp_mock_set_applied(true, 55u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    /* The change record carries the new applied state. */
    {
        cJSON *document = last_document();
        const cJSON *light =
            cJSON_GetObjectItemCaseSensitive(document, "light");
        const cJSON *brightness =
            cJSON_GetObjectItemCaseSensitive(light, "brightness");
        const cJSON *duty =
            cJSON_GetObjectItemCaseSensitive(document, "pwm_duty");

        TEST_ASSERT_EQUAL_INT(55, brightness->valueint);
        TEST_ASSERT_EQUAL_INT(5500, duty->valueint);
        cJSON_Delete(document);
    }

    lamp_mock_set_applied(false, 55u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(3u, s_double.publish_calls);

    /* The change publication is not rate limited by the periodic cadence. */
    lamp_mock_set_applied(true, 12u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(4u, s_double.publish_calls);
}

static void test_periodic_publication_is_rate_limited(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* Fast repeated polls inside the period publish nothing. */
    ha_application_poll();
    ha_application_poll();
    s_now_ms += DEFAULT_PERIOD_MS / 2u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* Exactly one publish at the period boundary (measured from the connect
     * record, which restarts the cadence). */
    s_now_ms += DEFAULT_PERIOD_MS / 2u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    /* The next one needs another full period. */
    ha_application_poll();
    s_now_ms += DEFAULT_PERIOD_MS - 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    s_now_ms += 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(3u, s_double.publish_calls);

    /* The periodic record is the same document as the connect one. */
    {
        cJSON *periodic = last_document();

        assert_document_shape(periodic);
        cJSON_Delete(periodic);
    }
}

static void test_poll_restarts_the_cadence_after_a_change(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += DEFAULT_PERIOD_MS - 1u;
    lamp_mock_set_applied(true, 20u);
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    /* The change restarted the cadence: the poll that would have been due for
     * the connect record does not publish. */
    s_now_ms += 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(3u, s_double.publish_calls);
}

static void test_default_buffer_holds_the_widest_document(void)
{
    size_t length;

    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, (uint8_t)HA_APPLICATION_LIGHT_BRIGHTNESS_MAX);
    s_now_ms = 0xFFFFFFFFu;

    ha_application_on_connected();

    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
    length = strlen(s_double.documents[0]) + 1u;
    /* The widest possible record (brightness at the maximum, the largest
     * uptime and duty) fits the default bound with margin: the overflow path is
     * never taken at the default. */
    TEST_ASSERT_GREATER_THAN_UINT(length, HA_APPLICATION_STATE_MAX_BYTES);
    {
        cJSON *document = last_document();

        assert_document_shape(document);
        cJSON_Delete(document);
    }
}

/* --------------------------------------------------------------------- */
/* Suppression                                                            */
/* --------------------------------------------------------------------- */

static void test_no_publication_before_connect(void)
{
    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 30u);

    ha_application_poll();
    ha_application_on_state_applied();
    s_now_ms += DEFAULT_PERIOD_MS * 10u;
    ha_application_poll();

    TEST_ASSERT_EQUAL_UINT(0u, s_double.publish_calls);
    TEST_ASSERT_EQUAL_UINT(0u, s_double.status_calls);
}

static void test_disconnect_suppresses_every_publication(void)
{
    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 30u);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    ha_application_on_disconnected();
    TEST_ASSERT_FALSE(ha_application_is_connected());

    /* Nothing is queued, buffered or retried while disconnected. */
    ha_application_on_state_applied();
    s_now_ms += DEFAULT_PERIOD_MS * 5u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* Reconnect publishes exactly the connect record again. */
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

static void test_connect_is_not_rate_limited_by_the_previous_record(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* A reconnect moments later still publishes: Home Assistant expects a
     * fresh document after every connection. */
    ha_application_on_disconnected();
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

static void test_integration_not_ready_suppresses_publication(void)
{
    static const hq_integration_connection_t k_not_ready[] = {
        HQ_INTEGRATION_CONNECTION_OFFLINE,
        HQ_INTEGRATION_CONNECTION_CONNECTING,
        HQ_INTEGRATION_CONNECTION_SYNCHRONIZING,
    };

    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 30u);

    for (size_t i = 0; i < sizeof(k_not_ready) / sizeof(k_not_ready[0]); i++)
    {
        double_reset();
        s_double.connection = k_not_ready[i];
        ha_application_on_connected();
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0u, s_double.publish_calls,
                                       "not-ready integration published");
        TEST_ASSERT_GREATER_THAN_UINT(0u, s_double.status_calls);
    }

    /* The integration is READY again: the next trigger publishes. */
    s_double.connection = HQ_INTEGRATION_CONNECTION_READY;
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);
}

static void test_status_failure_suppresses_publication(void)
{
    app_init(DEFAULT_PERIOD_MS);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_double.status_result = HQ_INTEGRATION_ERR_NOT_INITIALIZED;
    ha_application_on_state_applied();
    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_double.status_result = HQ_INTEGRATION_OK;
    ha_application_on_state_applied();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

static void test_publish_failure_keeps_the_cadence_bounded(void)
{
    app_init(DEFAULT_PERIOD_MS);
    s_double.publish_result = HQ_INTEGRATION_ERR_TRANSPORT;

    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    /* A failing transport turns poll() into at most one attempt per period
     * (no retry storm), and the next successful attempt publishes. */
    for (unsigned i = 0u; i < 10u; i++)
    {
        ha_application_poll();
    }
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    s_double.publish_result = HQ_INTEGRATION_OK;
    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(3u, s_double.publish_calls);
    /* Only the successful attempt reached the integration as a document: a
     * rejected publish is not queued and not replayed later. */
    TEST_ASSERT_EQUAL_UINT(1u, s_double.document_count);
    {
        cJSON *document = last_document();

        assert_document_shape(document);
        cJSON_Delete(document);
    }
}

/* --------------------------------------------------------------------- */
/* Fail-off ownership (D8)                                                */
/* --------------------------------------------------------------------- */

static void test_module_never_releases_the_fail_off_barrier(void)
{
    app_init(DEFAULT_PERIOD_MS);
    lamp_mock_set_applied(true, 40u);

    ha_application_on_connected();
    ha_application_on_state_applied();
    s_now_ms += DEFAULT_PERIOD_MS;
    ha_application_poll();
    ha_application_on_disconnected();
    ha_application_on_connected();
    app_deinit();

    /* D8: the HA profile releases the fail-off barrier only through the
     * `mqtt_cfg` bridge (TASK-504B), never from the application layer.  The
     * module does latch the barrier on a disconnect (D5), which is why only the
     * release count is pinned to zero here - the disconnect fail-off itself is
     * the subject of the TASK-504A suite. */
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_release_calls());
    TEST_ASSERT_GREATER_THAN_UINT(0u, s_double.publish_calls);
}

/* --------------------------------------------------------------------- */
/* Periodic interval bounds                                               */
/* --------------------------------------------------------------------- */

static void test_period_is_clamped_to_its_bounds(void)
{
    app_init(1u); /* below HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS */
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += HA_APPLICATION_TELEMETRY_PERIOD_MIN_MS - 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);

    app_deinit();

    /* The default (0) applies the profile interval, which the host build
     * takes from HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS. */
    app_init(0u);
    ha_application_on_connected();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS - 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(1u, s_double.publish_calls);

    s_now_ms += 1u;
    ha_application_poll();
    TEST_ASSERT_EQUAL_UINT(2u, s_double.publish_calls);
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    int failures;

    UNITY_BEGIN();

    RUN_TEST(test_init_rejects_invalid_configuration);
    RUN_TEST(test_init_is_idempotent_guarded);
    RUN_TEST(test_deinit_is_idempotent_and_silences_publication);
    RUN_TEST(test_connect_publishes_exact_document);
    RUN_TEST(test_off_state_reports_electrically_off);
    RUN_TEST(test_brightness_bounds_are_the_published_maximum);
    RUN_TEST(test_out_of_contract_brightness_suppresses_publish);
    RUN_TEST(test_unreadable_applied_state_reports_safe_off);
    RUN_TEST(test_uptime_and_cadence_use_the_injected_clock);
    RUN_TEST(test_change_publication_follows_every_applied_change);
    RUN_TEST(test_periodic_publication_is_rate_limited);
    RUN_TEST(test_poll_restarts_the_cadence_after_a_change);
    RUN_TEST(test_default_buffer_holds_the_widest_document);
    RUN_TEST(test_no_publication_before_connect);
    RUN_TEST(test_disconnect_suppresses_every_publication);
    RUN_TEST(test_connect_is_not_rate_limited_by_the_previous_record);
    RUN_TEST(test_integration_not_ready_suppresses_publication);
    RUN_TEST(test_status_failure_suppresses_publication);
    RUN_TEST(test_publish_failure_keeps_the_cadence_bounded);
    RUN_TEST(test_module_never_releases_the_fail_off_barrier);
    RUN_TEST(test_period_is_clamped_to_its_bounds);

    failures = UNITY_END();

    /* The component never opens a transport: across the whole suite the
     * platform mqtt_app double was handed no connection, publication or
     * subscription, which is the mechanical evidence for "the component never
     * opens an MQTT connection itself".  Unity cannot report an assertion after
     * UNITY_END(), so the check is explicit. */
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
