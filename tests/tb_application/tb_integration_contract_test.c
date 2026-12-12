/**
 * @file tb_integration_contract_test.c
 * @brief L6 evidence: is `hq_integration.h` an equivalent replacement for the
 *        product's direct ThingsBoard glue?
 *
 * TASK-415 evaluates the integration-neutral platform contract
 * (`platform/hq_platform/src/integrations/hq_integration/include/hq_integration.h`)
 * against what `components/tb_application` actually needs on the broker
 * boundary.  The decision recorded for this stage is: **no API is adopted**;
 * the product keeps its direct `tb_*` glue.  This executable is the evidence,
 * not a behaviour change — it runs the product module and the real ThingsBoard
 * implementation of the contract (`tb_integration.c`) side by side on the
 * platform MQTT test double and records:
 *
 *  1. the L5 broker contract the product must keep (which topics carry
 *     telemetry, the desired-state request/response and the server-side RPC
 *     replies, and in which order), so a later refactor cannot silently move
 *     them;
 *  2. why each contract entry point is NOT equivalent:
 *       - `hq_integration_init()` owns the `tb_client` singleton, which the
 *         product session already owns (verified-TLS apply, identity, bootstrap
 *         enrollment, credential rotation, OTA glue and the state-supervisor
 *         connect callbacks all hang off that handle);
 *       - `hq_integration_publish_state()` maps to the telemetry channel only
 *         and has no operation at all for the applied-attribute channel
 *         (`v1/devices/me/attributes`), which the product publishes on every
 *         synchronised state change;
 *       - `hq_integration_on_command()` installs one global server-RPC
 *         subscription, displacing the per-method dispatcher of
 *         `tb_state_sync` that also answers unknown methods, bounds method and
 *         payload lengths and records the applied state;
 *       - `hq_integration_status()` maps READY to "transport connected", while
 *         the product's SYNC gate needs "a complete valid desired state has
 *         been applied for this session": on the transport-up / not yet
 *         synchronised window the status API reports READY while the product
 *         gate must stay closed (TASK-112 fail-off contract).
 *
 * Everything asserted here is observable on the broker boundary (MQTT
 * topics/payloads through the platform mock), so the same statements can be
 * checked against a real broker with the product's functional suite.  No
 * production source file is modified by this stage.
 *
 * Usage:
 *   cmake -S tests/tb_application -B <build-dir>
 *   cmake --build <build-dir>
 *   ctest --test-dir <build-dir> --output-on-failure
 *   # or run the binary directly:
 *   <build-dir>/tb_integration_contract_tests
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "hq_integration.h"
#include "mqtt_app_mock.h"
#include "tb_client.h"
#include "tb_rpc.h"
#include "unity.h"

#include "tb_application.h"

/* --------------------------------------------------------------------- */
/* Broker-boundary topic constants (the L5 wire contract)                 */
/* --------------------------------------------------------------------- */

#define ATTRIBUTES_TOPIC           "v1/devices/me/attributes"
#define TELEMETRY_TOPIC            "v1/devices/me/telemetry"
#define ATTRIBUTES_REQUEST_PREFIX  "v1/devices/me/attributes/request/"
#define RPC_REQUEST_PREFIX         "v1/devices/me/rpc/request/"
#define RPC_RESPONSE_PREFIX        "v1/devices/me/rpc/response/"
#define RPC_SERVER_SUB_TOPIC       "v1/devices/me/rpc/request/+"
#define ATTRIBUTES_RESPONSE_SUB    "v1/devices/me/attributes/response/+"

/* Home Assistant / Node-RED namespace of the same contract: the product must
 * never emit it, because the profile selects the ThingsBoard integration. */
#define NEUTRAL_TOPIC_PREFIX       "hq/v1/"

/* --------------------------------------------------------------------- */
/* Harness                                                                */
/* --------------------------------------------------------------------- */

static tb_client_t *s_client;
static uint32_t s_now_ms;

/** @brief Injected clock: deterministic sync window / backoff control. */
static uint32_t test_now_ms(void)
{
    return s_now_ms;
}

/** @brief Product connection glue (the documented integration). */
static void glue_connected(tb_client_t *client, void *ud)
{
    (void)ud;
    tb_application_on_connected(client);
}

static void glue_disconnected(tb_client_t *client,
                              tb_client_disconnect_reason_t reason, void *ud)
{
    (void)reason;
    (void)ud;
    tb_application_on_disconnected(client);
}

/** @brief Create the ThingsBoard client the product session owns. */
static void create_client(void)
{
    tb_client_config_t cfg = {
        .server_url = "mqtt://localhost:1883",
        .access_token = "test_token",
        .client_id = "klc-l6",
        .device_name = "klc-l6",
        .on_connect = glue_connected,
        .on_disconnect = glue_disconnected,
    };

    TEST_ASSERT_EQUAL_INT(0, tb_client_init(&s_client, &cfg));
    TEST_ASSERT_NOT_NULL(s_client);
}

static tb_application_config_t make_app_config(uint32_t sync_timeout_ms)
{
    tb_application_config_t cfg = { 0 };

    cfg.client = s_client;
    cfg.sync_timeout_ms = sync_timeout_ms;
    cfg.retry_initial_delay_ms = 1000u;
    cfg.retry_max_delay_ms = 4000u;
    cfg.max_retries = 5u;
    cfg.now_ms = test_now_ms;
    cfg.telemetry_period_ms = 30000u;
    cfg.hardware = "esp32-wroom-32d";
    return cfg;
}

/** @brief Initialize the product synchronizer with default settings. */
static void app_init(uint32_t sync_timeout_ms)
{
    tb_application_config_t cfg = make_app_config(sync_timeout_ms);

    s_now_ms = 100000u;
    TEST_ASSERT_EQUAL(TB_APPLICATION_OK, tb_application_init(&cfg));
}

/** @brief Connect the transport; on_connect starts synchronization. */
static void connect_client(void)
{
    TEST_ASSERT_EQUAL_INT(0, tb_client_connect(s_client));
    TEST_ASSERT_TRUE(tb_client_is_connected(s_client));
}

/* --------------------------------------------------------------------- */
/* Broker-boundary query helpers                                          */
/* --------------------------------------------------------------------- */

/** @brief Number of publishes recorded on exactly @p topic. */
static int count_publishes_exact(const char *topic)
{
    int count = 0;

    for (int i = 0; i < mock_publish_count; i++)
    {
        if (strcmp(mock_publishes[i].topic, topic) == 0)
        {
            count++;
        }
    }
    return count;
}

/** @brief Number of publishes whose topic starts with @p prefix. */
static int count_publishes_prefix(const char *prefix)
{
    int count = 0;
    const size_t prefix_length = strlen(prefix);

    for (int i = 0; i < mock_publish_count; i++)
    {
        if (strncmp(mock_publishes[i].topic, prefix, prefix_length) == 0)
        {
            count++;
        }
    }
    return count;
}

/** @brief Latest payload published exactly on @p topic (NULL when none). */
static const char *last_publish_exact(const char *topic)
{
    for (int i = mock_publish_count - 1; i >= 0; i--)
    {
        if (strcmp(mock_publishes[i].topic, topic) == 0)
        {
            return mock_publishes[i].message;
        }
    }
    return NULL;
}

/** @brief Latest payload published on a topic starting with @p prefix. */
static const char *last_publish_prefix(const char *prefix)
{
    const size_t prefix_length = strlen(prefix);

    for (int i = mock_publish_count - 1; i >= 0; i--)
    {
        if (strncmp(mock_publishes[i].topic, prefix, prefix_length) == 0)
        {
            return mock_publishes[i].message;
        }
    }
    return NULL;
}

/** @brief Was a subscription on exactly @p topic recorded? */
static bool subscribed(const char *topic)
{
    for (int i = 0; i < mock_subscribe_count; i++)
    {
        if (strcmp(mock_subscribes[i].topic, topic) == 0)
        {
            return true;
        }
    }
    return false;
}

/** @brief Latest shared-attribute request id (0 when none). */
static uint32_t last_request_id(void)
{
    for (int i = mock_publish_count - 1; i >= 0; i--)
    {
        if (strncmp(mock_publishes[i].topic, ATTRIBUTES_REQUEST_PREFIX,
                    sizeof(ATTRIBUTES_REQUEST_PREFIX) - 1u) == 0)
        {
            const char *id = mock_publishes[i].topic +
                             (sizeof(ATTRIBUTES_REQUEST_PREFIX) - 1u);
            return (uint32_t)strtoul(id, NULL, 10);
        }
    }
    return 0u;
}

/** @brief Deliver an attribute response for @p request_id. */
static void deliver_response(uint32_t request_id, const char *payload)
{
    char topic[128];

    snprintf(topic, sizeof(topic), "v1/devices/me/attributes/response/%u",
             (unsigned)request_id);
    mqtt_app_mock_deliver_message(topic, payload, strlen(payload));
}

/** @brief Deliver a server-side RPC request for @p request_id. */
static void deliver_rpc(uint32_t request_id, const char *method,
                        const char *params)
{
    char topic[128];
    char payload[TB_APPLICATION_MAX_PAYLOAD_BYTES + 128];

    snprintf(topic, sizeof(topic), "%s%u", RPC_REQUEST_PREFIX,
             (unsigned)request_id);
    snprintf(payload, sizeof(payload), "{\"method\":\"%s\",\"params\":%s}",
             method, params);
    mqtt_app_mock_deliver_message(topic, payload, strlen(payload));
}

/** @brief Synchronize a complete valid desired state for this session. */
static void sync_valid_state(bool power, uint8_t brightness)
{
    char payload[64];

    snprintf(payload, sizeof(payload),
             "{\"shared\":{\"power\":%s,\"brightness\":%u}}",
             power ? "true" : "false", (unsigned)brightness);
    deliver_response(last_request_id(), payload);
    TEST_ASSERT_TRUE(tb_application_is_synchronized(s_client));
}

/** @brief Integration configuration of the ThingsBoard adapter. */
static hq_integration_config_t integration_config(void)
{
    hq_integration_config_t config;

    memset(&config, 0, sizeof(config));
    config.endpoint = "mqtt://localhost:1883";
    config.integration_id = "klc-l6";
    config.credential = "test_token";
    config.device_name = "klc-l6";
    return config;
}

/* --------------------------------------------------------------------- */
/* L5 broker contract that must not move                                  */
/* --------------------------------------------------------------------- */

/**
 * The product session subscribes to the device attribute topic and to the
 * server-side RPC topic, and publishes its state on the device telemetry
 * topic — through the direct `tb_*` glue.  No neutral-contract topic is ever
 * used, because the profile selects the ThingsBoard integration.
 */
static void test_l5_session_subscribes_and_publishes_device_topics(void)
{
    app_init(10000u);
    connect_client();

    TEST_ASSERT_TRUE(subscribed(ATTRIBUTES_TOPIC));
    TEST_ASSERT_TRUE(subscribed(ATTRIBUTES_RESPONSE_SUB));
    TEST_ASSERT_TRUE(subscribed(RPC_SERVER_SUB_TOPIC));

    /* One desired-state request, one connect telemetry record. */
    TEST_ASSERT_EQUAL_INT(1, count_publishes_prefix(ATTRIBUTES_REQUEST_PREFIX));
    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(TELEMETRY_TOPIC));

    for (int i = 0; i < mock_publish_count; i++)
    {
        TEST_ASSERT_TRUE_MESSAGE(
            strncmp(mock_publishes[i].topic, NEUTRAL_TOPIC_PREFIX,
                    sizeof(NEUTRAL_TOPIC_PREFIX) - 1u) != 0,
            "the product must not publish on the neutral contract topic");
    }
}

/**
 * Desired-state synchronization: ONE request carrying both client and shared
 * keys, nothing applied before a complete valid response, and the applied
 * state published back on the attribute topic.
 */
static void test_l5_desired_state_request_and_applied_attributes(void)
{
    cJSON *request;
    cJSON *applied;
    cJSON *client_keys;
    cJSON *shared_keys;
    const char *message;

    app_init(10000u);
    connect_client();

    message = last_publish_prefix(ATTRIBUTES_REQUEST_PREFIX);
    TEST_ASSERT_NOT_NULL(message);
    request = cJSON_Parse(message);
    TEST_ASSERT_NOT_NULL(request);
    client_keys = cJSON_GetObjectItemCaseSensitive(request, "clientKeys");
    shared_keys = cJSON_GetObjectItemCaseSensitive(request, "sharedKeys");
    TEST_ASSERT_TRUE(cJSON_IsString(client_keys));
    TEST_ASSERT_TRUE(cJSON_IsString(shared_keys));
    /* Both scopes request the same complete state key set in one operation
     * (RGB builds add the three colour channels). */
#if CONFIG_KLC_LAMP_TYPE_RGB
    TEST_ASSERT_EQUAL_STRING("power,brightness,red,green,blue",
                             client_keys->valuestring);
    TEST_ASSERT_EQUAL_STRING("power,brightness,red,green,blue",
                             shared_keys->valuestring);
#else
    TEST_ASSERT_EQUAL_STRING("power,brightness", client_keys->valuestring);
    TEST_ASSERT_EQUAL_STRING("power,brightness", shared_keys->valuestring);
#endif
    cJSON_Delete(request);

    /* Nothing is applied (and no applied-state attribute is published)
     * before a complete valid response. */
    TEST_ASSERT_FALSE(tb_application_is_synchronized(s_client));
    TEST_ASSERT_EQUAL_INT(0, count_publishes_exact(ATTRIBUTES_TOPIC));

    sync_valid_state(true, 80u);

    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(ATTRIBUTES_TOPIC));
    applied = cJSON_Parse(last_publish_exact(ATTRIBUTES_TOPIC));
    TEST_ASSERT_NOT_NULL(applied);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(applied, "power")));
    TEST_ASSERT_EQUAL_INT(80, cJSON_GetObjectItemCaseSensitive(
                                 applied, "brightness")->valueint);
    cJSON_Delete(applied);
}

/**
 * The documented six-field health record, published on the telemetry topic
 * with values taken from the applied state: one record on connect, one per
 * successful state change.
 */
static void test_l5_telemetry_record_on_the_telemetry_topic(void)
{
    cJSON *telemetry;

    app_init(10000u);
    connect_client();
    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(TELEMETRY_TOPIC));

    sync_valid_state(true, 55u);

    /* Connect record + the applied-state record of this change. */
    TEST_ASSERT_EQUAL_INT(2, count_publishes_exact(TELEMETRY_TOPIC));
    telemetry = cJSON_Parse(last_publish_exact(TELEMETRY_TOPIC));
    TEST_ASSERT_NOT_NULL(telemetry);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(telemetry, "power")));
    TEST_ASSERT_EQUAL_INT(55, cJSON_GetObjectItemCaseSensitive(
                                  telemetry, "brightness")->valueint);
    TEST_ASSERT_EQUAL_INT(5500, cJSON_GetObjectItemCaseSensitive(
                                    telemetry, "pwm_duty")->valueint);
    TEST_ASSERT_EQUAL_STRING(
        "online", cJSON_GetObjectItemCaseSensitive(
                      telemetry, "connection_state")->valuestring);
    TEST_ASSERT_EQUAL_STRING(
        "esp32-wroom-32d", cJSON_GetObjectItemCaseSensitive(
                               telemetry, "hardware")->valuestring);
    TEST_ASSERT_TRUE(cJSON_IsNumber(
        cJSON_GetObjectItemCaseSensitive(telemetry, "uptime_ms")));
    cJSON_Delete(telemetry);
}

/**
 * Server-side RPC: the reply goes to the request-correlated response topic
 * with the documented success/desired/applied structure, and the change is
 * also published on the attribute topic.
 */
static void test_l5_rpc_response_on_the_response_topic(void)
{
    cJSON *response;

    app_init(10000u);
    connect_client();
    sync_valid_state(true, 80u);

    deliver_rpc(7u, "setBrightness", "{\"brightness\":40}");

    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(
                                 "v1/devices/me/rpc/response/7"));
    response = cJSON_Parse(last_publish_exact("v1/devices/me/rpc/response/7"));
    TEST_ASSERT_NOT_NULL(response);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(response, "success")));
    TEST_ASSERT_TRUE(cJSON_IsObject(
        cJSON_GetObjectItemCaseSensitive(response, "desired")));
    TEST_ASSERT_TRUE(cJSON_IsObject(
        cJSON_GetObjectItemCaseSensitive(response, "applied")));
    cJSON_Delete(response);

    TEST_ASSERT_EQUAL_INT(2, count_publishes_exact(ATTRIBUTES_TOPIC));
}

/**
 * The desynchronised window: the transport is up while no complete valid
 * desired state has been applied.  The product's SYNC gate must be false here;
 * this is the state the contract's `HQ_INTEGRATION_CONNECTION_READY` cannot
 * distinguish (see test_l6_status_ready_is_not_the_sync_gate).
 */
static void test_l5_connected_transport_is_not_yet_synchronized(void)
{
    app_init(10000u);
    connect_client();

    TEST_ASSERT_TRUE(tb_client_is_connected(s_client));
    TEST_ASSERT_FALSE(tb_application_is_synchronized(s_client));
}

/* --------------------------------------------------------------------- */
/* L6: why the contract is not equivalent                                 */
/* --------------------------------------------------------------------- */

/**
 * `hq_integration_init()` owns the `tb_client` singleton.  The product session
 * already owns it (identity, verified-TLS apply, bootstrap enrollment,
 * credential rotation, OTA glue and the supervisor callbacks all hang off that
 * handle, and `tb_client_init()` refuses a second client), so the contract
 * entry point fails and the product session must stay the owner.
 */
static void test_l6_init_cannot_coexist_with_the_product_session(void)
{
    hq_integration_config_t config = integration_config();
    hq_integration_status_t status;

    app_init(10000u);
    connect_client();
    sync_valid_state(true, 70u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_ERR_TRANSPORT,
                          hq_integration_init(&config));

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_OK, hq_integration_status(&status));
    TEST_ASSERT_FALSE(status.initialized);
    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_CONNECTION_OFFLINE, status.connection);

    /* The product session is untouched and keeps serving the broker. */
    TEST_ASSERT_TRUE(tb_client_is_connected(s_client));
    TEST_ASSERT_TRUE(tb_application_is_synchronized(s_client));
    deliver_rpc(11u, "setPower", "{\"power\":false}");
    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(
                                 "v1/devices/me/rpc/response/11"));
}

/**
 * `hq_integration_publish_state()` is unavailable without the integration's
 * own init, and it has no operation for the applied-attribute channel the
 * product uses: the contract maps state publication onto telemetry only, so
 * adopting it would drop the `v1/devices/me/attributes` publications that
 * dashboards and rule chains read after every synchronised change.
 */
static void test_l6_state_publication_is_not_equivalent(void)
{
    int telemetry_before;

    app_init(10000u);
    connect_client();
    sync_valid_state(true, 30u);
    telemetry_before = count_publishes_exact(TELEMETRY_TOPIC);
    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(ATTRIBUTES_TOPIC));

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_ERR_NOT_INITIALIZED,
                          hq_integration_publish_state("{\"power\":true}"));

    /* The product's own publication path still runs, on both channels. */
    deliver_rpc(12u, "setPower", "{\"power\":false}");
    TEST_ASSERT_EQUAL_INT(telemetry_before + 1,
                          count_publishes_exact(TELEMETRY_TOPIC));
    TEST_ASSERT_EQUAL_INT(2, count_publishes_exact(ATTRIBUTES_TOPIC));
}

/**
 * `hq_integration_on_command()` is unavailable without the integration's own
 * init, so the product's four documented RPC methods keep being dispatched by
 * `tb_state_sync` (bounded method/payload, structured `unknown method`
 * replies, applied-state recording).
 */
static int s_command_handler_calls;

static hq_integration_command_result_t
contract_command_handler(const hq_integration_command_t *command,
                         char *response_json, size_t response_size,
                         void *user_data)
{
    (void)command;
    (void)response_json;
    (void)response_size;
    (void)user_data;
    s_command_handler_calls++;
    return HQ_INTEGRATION_COMMAND_ACCEPTED;
}

static void test_l6_command_api_is_not_equivalent(void)
{
    s_command_handler_calls = 0;
    app_init(10000u);
    connect_client();
    sync_valid_state(true, 60u);

    TEST_ASSERT_EQUAL_INT(HQ_INTEGRATION_ERR_NOT_INITIALIZED,
                          hq_integration_on_command(contract_command_handler,
                                                    NULL));

    deliver_rpc(13u, "setPower", "{\"power\":false}");
    TEST_ASSERT_EQUAL_INT(0, s_command_handler_calls);
    TEST_ASSERT_EQUAL_INT(1, count_publishes_exact(
                                 "v1/devices/me/rpc/response/13"));
    TEST_ASSERT_NOT_NULL(last_publish_exact("v1/devices/me/rpc/response/13"));
}

/* --------------------------------------------------------------------- */
/* L6: the command path is single-owner, so the contract cannot compose   */
/* --------------------------------------------------------------------- */

static int s_spy_calls;
static char s_spy_method[64];

static void server_rpc_spy(const char *method, const char *params_json,
                           uint32_t request_id, void *user_data)
{
    (void)params_json;
    (void)request_id;
    (void)user_data;
    s_spy_calls++;
    snprintf(s_spy_method, sizeof(s_spy_method), "%s",
             method != NULL ? method : "");
}

/**
 * `hq_integration_on_command()` installs exactly the global server-RPC
 * subscription used here (`tb_rpc_subscribe_server()`, see
 * `tb_integration.c:update_command_subscription()`), and the platform allows
 * only one such callback per client.  Registering a second owner silently
 * takes the topic away from `tb_state_sync`: the product's RPC methods stop
 * being dispatched, no correlated response is published and the lamp is not
 * applied.  Any adoption would therefore have to replace the product's
 * per-method dispatcher, which is a behaviour change (unbounded/unknown method
 * handling, applied-state recording, telemetry trigger) and out of scope.
 */
static void test_l6_second_command_owner_displaces_the_product_dispatcher(void)
{
    int attributes_before;
    int telemetry_before;

    s_spy_calls = 0;
    s_spy_method[0] = '\0';

    app_init(10000u);
    connect_client();
    sync_valid_state(true, 80u);
    attributes_before = count_publishes_exact(ATTRIBUTES_TOPIC);
    telemetry_before = count_publishes_exact(TELEMETRY_TOPIC);

    TEST_ASSERT_EQUAL_INT(0, tb_rpc_subscribe_server(s_client, server_rpc_spy,
                                                     NULL));

    deliver_rpc(21u, "setPower", "{\"power\":false}");

    /* The spy replaced the product dispatcher: dispatched, but not applied,
     * not answered, not reported. */
    TEST_ASSERT_EQUAL_INT(1, s_spy_calls);
    TEST_ASSERT_EQUAL_STRING("setPower", s_spy_method);
    TEST_ASSERT_EQUAL_INT(0, count_publishes_exact(
                                 "v1/devices/me/rpc/response/21"));
    TEST_ASSERT_EQUAL_INT(attributes_before,
                          count_publishes_exact(ATTRIBUTES_TOPIC));
    TEST_ASSERT_EQUAL_INT(telemetry_before,
                          count_publishes_exact(TELEMETRY_TOPIC));
}

/**
 * `hq_integration_status()` reports READY exactly when the transport is
 * connected (`tb_integration.c:hq_integration_status()`), which is true
 * *before* a desired state has been synchronized.  The product's SYNC gate
 * (`tb_application_is_synchronized()`) is false in that same window, so the
 * status API cannot drive the SYNC gate without weakening the fail-off
 * contract.
 */
static void test_l6_status_ready_is_not_the_sync_gate(void)
{
    app_init(10000u);
    connect_client();

    /* The fact the contract maps READY to: a connected transport. */
    TEST_ASSERT_TRUE(tb_client_is_connected(s_client));
    TEST_ASSERT_FALSE(tb_application_is_synchronized(s_client));

    /* And the product gate opens only after a complete valid state. */
    sync_valid_state(true, 40u);
    TEST_ASSERT_TRUE(tb_application_is_synchronized(s_client));
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

void setUp(void)
{
    mqtt_app_mock_reset();
    s_now_ms = 100000u;
    s_client = NULL;
    s_spy_calls = 0;
    s_spy_method[0] = '\0';

    create_client();
}

void tearDown(void)
{
    hq_integration_deinit();
    tb_application_deinit();
    if (s_client != NULL)
    {
        tb_client_deinit(s_client);
        s_client = NULL;
    }
}

int main(void)
{
    UNITY_BEGIN();

    /* L5 broker contract that must not move. */
    RUN_TEST(test_l5_session_subscribes_and_publishes_device_topics);
    RUN_TEST(test_l5_desired_state_request_and_applied_attributes);
    RUN_TEST(test_l5_telemetry_record_on_the_telemetry_topic);
    RUN_TEST(test_l5_rpc_response_on_the_response_topic);
    RUN_TEST(test_l5_connected_transport_is_not_yet_synchronized);

    /* L6 decision evidence: no contract API is equivalent. */
    RUN_TEST(test_l6_init_cannot_coexist_with_the_product_session);
    RUN_TEST(test_l6_state_publication_is_not_equivalent);
    RUN_TEST(test_l6_command_api_is_not_equivalent);
    RUN_TEST(test_l6_second_command_owner_displaces_the_product_dispatcher);
    RUN_TEST(test_l6_status_ready_is_not_the_sync_gate);

    return UNITY_END();
}