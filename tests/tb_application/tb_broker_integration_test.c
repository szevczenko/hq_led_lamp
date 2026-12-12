/**
 * @file tb_broker_integration_test.c
 * @brief L6 broker regression: telemetry, desired-state sync and RPC behaviour
 *        of `components/tb_application` over a REAL MQTT broker.
 *
 * The L6 acceptance criterion is that the device side behaves exactly as at
 * L5 (before the `hq_integration.h` evaluation): same telemetry, same
 * desired-state synchronization and same server-side RPC behaviour.  The host
 * mock suite proves this against the platform MQTT double; this executable
 * proves it over the real transport (mqtt_app + Mongoose + a broker), with
 * this process playing the ThingsBoard server on a second Mongoose connection.
 *
 * Observed, per broker topic:
 *
 *   1. connect -> the device subscribes to `v1/devices/me/attributes`,
 *      `v1/devices/me/attributes/response/+` and
 *      `v1/devices/me/rpc/request/+` (implicitly: the device only reacts to
 *      traffic there) and publishes ONE desired-state request on
 *      `v1/devices/me/attributes/request/<id>` carrying both `clientKeys`
 *      and `sharedKeys`, plus the connect telemetry record on
 *      `v1/devices/me/telemetry`,
 *   2. answering that request on `v1/devices/me/attributes/response/<id>`
 *      applies the state: nothing is applied before the answer, and the
 *      applied state is published on `v1/devices/me/attributes`,
 *   3. a shared-attribute update on `v1/devices/me/attributes` re-applies the
 *      state and publishes the change record,
 *   4. a server-side RPC request on `v1/devices/me/rpc/request/<id>` is
 *      answered on `v1/devices/me/rpc/response/<id>` with the documented
 *      success/desired/applied structure, after the change reached the lamp.
 *
 * Broker prerequisite: an MQTT broker reachable at `TB_IT_MQTT_URL`
 * (default `mqtt://127.0.0.1:1884`, exactly like the platform's
 * `tb_reconnect_integration_tests`).  Without one the binary exits with
 * #BROKER_SKIP_EXIT_CODE and ctest reports the test as SKIPPED — an
 * unavailable broker is never reported as a pass.
 *
 * Usage:
 *   cmake -S tests/tb_application -B <build-dir>
 *   cmake --build <build-dir>
 *   mosquitto -p 1884 &            # any MQTT broker
 *   ctest --test-dir <build-dir> --output-on-failure
 */

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "mongoose.h"
#include "mongoose_process.h"
#include "mqtt_app.h"
#include "mqtt_config.h"
#include "osal_task.h"
#include "tb_client.h"
#include "unity.h"

#include "lamp_control_mock.h"
#include "tb_application.h"

/** @brief Exit code ctest maps to "SKIPPED" (no broker available). */
#define BROKER_SKIP_EXIT_CODE 77

#define DEFAULT_BROKER_URL "mqtt://127.0.0.1:1884"

#define DEVICE_ATTRIBUTES_TOPIC    "v1/devices/me/attributes"
#define DEVICE_TELEMETRY_TOPIC     "v1/devices/me/telemetry"
#define DEVICE_ATTR_REQUEST_SUB    "v1/devices/me/attributes/request/+"
#define DEVICE_ATTR_RESPONSE_FMT   "v1/devices/me/attributes/response/%u"
#define DEVICE_RPC_REQUEST_FMT    "v1/devices/me/rpc/request/%u"
#define DEVICE_RPC_RESPONSE_FMT   "v1/devices/me/rpc/response/%u"

#define WAIT_CONNECT_MS 20000u
#define WAIT_EVENT_MS 15000u
#define MAX_RECORDS 64
#define TOPIC_MAX 256
#define PAYLOAD_MAX 1024

/* --------------------------------------------------------------------- */
/* ThingsBoard-server stand-in (a second Mongoose MQTT connection)        */
/* --------------------------------------------------------------------- */

typedef struct server_record {
    char topic[TOPIC_MAX];
    char payload[PAYLOAD_MAX];
} server_record_t;

static struct {
    struct mg_mgr mgr;
    struct mg_connection *conn;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    bool running;
    bool connected;
    bool pending_publish;
    char pending_topic[TOPIC_MAX];
    char pending_payload[PAYLOAD_MAX];
    server_record_t records[MAX_RECORDS];
    int record_count;
} s_server;

static void server_lock(void)
{
    (void)pthread_mutex_lock(&s_server.lock);
}

static void server_unlock(void)
{
    (void)pthread_mutex_unlock(&s_server.lock);
}

static void server_broadcast(void)
{
    (void)pthread_cond_broadcast(&s_server.cond);
}

static void server_subscribe_device_topics(struct mg_connection *c)
{
    static const char *const topics[] = {
        DEVICE_ATTRIBUTES_TOPIC,
        DEVICE_TELEMETRY_TOPIC,
        DEVICE_ATTR_REQUEST_SUB,
        "v1/devices/me/rpc/response/+",
    };

    for (size_t i = 0; i < sizeof(topics) / sizeof(topics[0]); i++) {
        struct mg_mqtt_opts opts;
        memset(&opts, 0, sizeof(opts));
        opts.topic = mg_str(topics[i]);
        opts.qos = 0;
        mg_mqtt_sub(c, &opts);
    }
}

static void server_ev_handler(struct mg_connection *c, int ev, void *ev_data)
{
    if (ev == MG_EV_MQTT_OPEN) {
        server_subscribe_device_topics(c);
        server_lock();
        s_server.connected = true;
        server_broadcast();
        server_unlock();
    } else if (ev == MG_EV_MQTT_MSG) {
        const struct mg_mqtt_message *mm =
            (const struct mg_mqtt_message *)ev_data;

        server_lock();
        if (s_server.record_count < MAX_RECORDS) {
            server_record_t *record =
                &s_server.records[s_server.record_count++];
            const size_t topic_len = mm->topic.len < TOPIC_MAX - 1u ?
                                         mm->topic.len : TOPIC_MAX - 1u;
            const size_t payload_len = mm->data.len < PAYLOAD_MAX - 1u ?
                                           mm->data.len : PAYLOAD_MAX - 1u;

            memcpy(record->topic, mm->topic.buf, topic_len);
            record->topic[topic_len] = '\0';
            memcpy(record->payload, mm->data.buf, payload_len);
            record->payload[payload_len] = '\0';
            server_broadcast();
        }
        server_unlock();
    } else if (ev == MG_EV_CLOSE) {
        server_lock();
        s_server.connected = false;
        server_broadcast();
        server_unlock();
    }
}

static void *server_thread_run(void *arg)
{
    (void)arg;

    while (s_server.running) {
        bool publish;
        char topic[TOPIC_MAX];
        char payload[PAYLOAD_MAX];

        (void)mg_mgr_poll(&s_server.mgr, 20);

        server_lock();
        publish = s_server.pending_publish && s_server.connected;
        if (publish) {
            memcpy(topic, s_server.pending_topic, sizeof(topic));
            memcpy(payload, s_server.pending_payload, sizeof(payload));
            s_server.pending_publish = false;
        }
        server_unlock();

        if (publish) {
            struct mg_mqtt_opts opts;

            memset(&opts, 0, sizeof(opts));
            opts.topic = mg_str(topic);
            opts.message = mg_str(payload);
            opts.qos = 0;
            (void)mg_mqtt_pub(s_server.conn, &opts);
        }
    }
    return NULL;
}

static bool server_start(const char *url)
{
    memset(&s_server, 0, sizeof(s_server));
    (void)pthread_mutex_init(&s_server.lock, NULL);
    (void)pthread_cond_init(&s_server.cond, NULL);

    mg_mgr_init(&s_server.mgr);
    s_server.running = true;
    s_server.conn = mg_mqtt_connect(&s_server.mgr, url, NULL, server_ev_handler,
                                    NULL);
    if (s_server.conn == NULL) {
        s_server.running = false;
        mg_mgr_free(&s_server.mgr);
        return false;
    }
    if (pthread_create(&s_server.thread, NULL, server_thread_run, NULL) != 0) {
        s_server.running = false;
        mg_mgr_free(&s_server.mgr);
        return false;
    }
    return true;
}

static void server_stop(void)
{
    if (!s_server.running) {
        return;
    }
    s_server.running = false;
    (void)pthread_join(s_server.thread, NULL);
    mg_mgr_free(&s_server.mgr);
    (void)pthread_cond_destroy(&s_server.cond);
    (void)pthread_mutex_destroy(&s_server.lock);
}

/** @brief Queue one publish from the test thread (sent on the poll thread). */
static void server_publish(const char *topic, const char *payload)
{
    server_lock();
    (void)snprintf(s_server.pending_topic, sizeof(s_server.pending_topic),
                   "%s", topic);
    (void)snprintf(s_server.pending_payload, sizeof(s_server.pending_payload),
                   "%s", payload);
    s_server.pending_publish = true;
    server_unlock();
}

/** @brief Record index to start a wait from (records are append-only). */
static int server_mark(void)
{
    int count;

    server_lock();
    count = s_server.record_count;
    server_unlock();
    return count;
}

/**
 * @brief Wait for a record at or after @p from whose topic and payload contain
 *        the given substrings.
 *
 * @return true on a match (copies are optional and may be NULL).
 */
static bool server_wait(int from, const char *topic_part,
                        const char *payload_part, char *out_topic,
                        size_t out_topic_size, char *out_payload,
                        size_t out_payload_size, uint32_t timeout_ms)
{
    struct timespec deadline;
    bool found = false;

    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
        return false;
    }
    deadline.tv_sec += (time_t)(timeout_ms / 1000u);
    deadline.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    server_lock();
    for (;;) {
        for (int i = from; i < s_server.record_count; i++) {
            const bool topic_ok = topic_part == NULL ||
                                  strstr(s_server.records[i].topic,
                                         topic_part) != NULL;
            const bool payload_ok = payload_part == NULL ||
                                    strstr(s_server.records[i].payload,
                                           payload_part) != NULL;
            if (topic_ok && payload_ok) {
                if (out_topic != NULL && out_topic_size > 0u) {
                    (void)snprintf(out_topic, out_topic_size, "%s",
                                   s_server.records[i].topic);
                }
                if (out_payload != NULL && out_payload_size > 0u) {
                    (void)snprintf(out_payload, out_payload_size, "%s",
                                   s_server.records[i].payload);
                }
                found = true;
                break;
            }
        }
        if (found) {
            break;
        }
        if (pthread_cond_timedwait(&s_server.cond, &s_server.lock, &deadline) !=
            0) {
            break; /* timed out */
        }
    }
    server_unlock();
    return found;
}

/* --------------------------------------------------------------------- */
/* Device under test                                                      */
/* --------------------------------------------------------------------- */

static tb_client_t *s_client;

/**
 * @brief Product connection glue, exactly as `main/app_main.c` wires it.
 *
 * The ThingsBoard on_connect callback runs on the Mongoose poll thread, but
 * the first synchronization issues blocking SUBSCRIBE calls, so the product
 * defers it to its supervisor task (`s_tb_connected_pending` +
 * `service_thingsboard_connection()`).  This harness does the same through a
 * small supervisor thread, otherwise the poll thread would block on its own
 * SUBACK and every subscribe would time out.
 */
static pthread_t s_supervisor;
static pthread_mutex_t s_device_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool s_connected_pending;
static bool s_supervisor_running;

static void device_on_connected(tb_client_t *client, void *user_data)
{
    (void)client;
    (void)user_data;
    atomic_store_explicit(&s_connected_pending, true, memory_order_release);
}

static void device_on_disconnected(tb_client_t *client,
                                   tb_client_disconnect_reason_t reason,
                                   void *user_data)
{
    (void)reason;
    (void)user_data;
    atomic_store_explicit(&s_connected_pending, false, memory_order_release);
    tb_application_on_disconnected(client);
}

static void *supervisor_thread_run(void *arg)
{
    (void)arg;

    while (true) {
        pthread_mutex_lock(&s_device_lock);
        if (!s_supervisor_running) {
            pthread_mutex_unlock(&s_device_lock);
            break;
        }
        if (atomic_exchange_explicit(&s_connected_pending, false,
                                     memory_order_acq_rel) &&
            s_client != NULL && tb_client_is_connected(s_client)) {
            tb_application_on_connected(s_client);
        }
        tb_application_poll(s_client);
        pthread_mutex_unlock(&s_device_lock);

        (void)osal_task_delay_ms(20u);
    }
    return NULL;
}

static void device_start(const char *url)
{
    tb_client_config_t client_cfg;
    tb_application_config_t app_cfg;

    atomic_store_explicit(&s_connected_pending, false, memory_order_release);

    memset(&client_cfg, 0, sizeof(client_cfg));
    (void)snprintf(client_cfg.server_url, sizeof(client_cfg.server_url), "%s",
                   url);
    (void)snprintf(client_cfg.access_token, sizeof(client_cfg.access_token),
                   "%s", "klc-l6-token");
    (void)snprintf(client_cfg.client_id, sizeof(client_cfg.client_id), "%s",
                   "klc-l6-device");
    (void)snprintf(client_cfg.device_name, sizeof(client_cfg.device_name), "%s",
                   "klc-l6-device");
    client_cfg.on_connect = device_on_connected;
    client_cfg.on_disconnect = device_on_disconnected;

    TEST_ASSERT_EQUAL_INT(0, tb_client_init(&s_client, &client_cfg));
    TEST_ASSERT_NOT_NULL(s_client);
    (void)mqtt_config_set_string("", MQTT_CONFIG_VALUE_PASSWORD);

    memset(&app_cfg, 0, sizeof(app_cfg));
    app_cfg.client = s_client;
    app_cfg.sync_timeout_ms = 10000u;
    app_cfg.max_retries = 5u;
    app_cfg.telemetry_period_ms = 30000u;
    app_cfg.hardware = "esp32-wroom-32d";
    TEST_ASSERT_EQUAL(TB_APPLICATION_OK, tb_application_init(&app_cfg));

    pthread_mutex_lock(&s_device_lock);
    s_supervisor_running = true;
    pthread_mutex_unlock(&s_device_lock);
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&s_supervisor, NULL,
                                            supervisor_thread_run, NULL));

    TEST_ASSERT_EQUAL_INT(0, tb_client_connect(s_client));
}

static void device_stop(void)
{
    pthread_mutex_lock(&s_device_lock);
    s_supervisor_running = false;
    pthread_mutex_unlock(&s_device_lock);
    (void)pthread_join(s_supervisor, NULL);

    tb_application_deinit();
    if (s_client != NULL) {
        tb_client_deinit(s_client);
        s_client = NULL;
    }
}

/** @brief Wait until the product transport reports connected. */
static bool device_wait_connected(uint32_t timeout_ms)
{
    uint32_t waited = 0u;

    while (waited < timeout_ms) {
        if (tb_client_is_connected(s_client)) {
            return true;
        }
        (void)osal_task_delay_ms(50u);
        waited += 50u;
    }
    return tb_client_is_connected(s_client);
}

/** @brief Wait for a predicate over the product gate. */
static bool wait_until(bool (*predicate)(void), uint32_t timeout_ms)
{
    uint32_t waited = 0u;

    while (waited < timeout_ms) {
        if (predicate()) {
            return true;
        }
        (void)osal_task_delay_ms(50u);
        waited += 50u;
    }
    return predicate();
}

static bool device_synchronized(void)
{
    return tb_application_is_synchronized(s_client);
}

/* --------------------------------------------------------------------- */
/* Broker prerequisite                                                    */
/* --------------------------------------------------------------------- */

static const char *g_broker_url;

static bool broker_reachable(const char *url)
{
    struct mg_mgr mgr;
    struct mg_connection *conn;
    bool ok = false;
    uint32_t waited = 0u;

    memset(&s_server, 0, sizeof(s_server));
    (void)pthread_mutex_init(&s_server.lock, NULL);
    (void)pthread_cond_init(&s_server.cond, NULL);

    mg_mgr_init(&mgr);
    conn = mg_mqtt_connect(&mgr, url, NULL, server_ev_handler, NULL);
    if (conn != NULL) {
        while (waited < 5000u) {
            (void)mg_mgr_poll(&mgr, 20);
            server_lock();
            ok = s_server.connected;
            server_unlock();
            if (ok) {
                break;
            }
            (void)osal_task_delay_ms(20u);
            waited += 20u;
        }
    }
    mg_mgr_free(&mgr);
    (void)pthread_cond_destroy(&s_server.cond);
    (void)pthread_mutex_destroy(&s_server.lock);
    memset(&s_server, 0, sizeof(s_server));
    return ok;
}

/* --------------------------------------------------------------------- */
/* Tests                                                                  */
/* --------------------------------------------------------------------- */

void setUp(void)
{
    lamp_mock_reset();
}

void tearDown(void)
{
}

/**
 * Desired-state synchronization: one request for both scopes, nothing applied
 * before the answer, applied state published on the attribute topic.
 */
static void test_desired_state_sync_over_broker(void)
{
    char request_topic[TOPIC_MAX];
    char request_payload[PAYLOAD_MAX];
    char response_topic[TOPIC_MAX];
    char applied[PAYLOAD_MAX];
    cJSON *request;
    uint32_t request_id;
    int mark;

    TEST_ASSERT_TRUE(server_start(g_broker_url));
    mark = server_mark();

    device_start(g_broker_url);
    TEST_ASSERT_TRUE(device_wait_connected(WAIT_CONNECT_MS));

    /* One desired-state request carrying both scopes. */
    TEST_ASSERT_TRUE(server_wait(mark, "v1/devices/me/attributes/request/",
                                 NULL, request_topic, sizeof(request_topic),
                                 request_payload, sizeof(request_payload),
                                 WAIT_EVENT_MS));
    request = cJSON_Parse(request_payload);
    TEST_ASSERT_NOT_NULL(request);
    TEST_ASSERT_TRUE(cJSON_IsString(
        cJSON_GetObjectItemCaseSensitive(request, "clientKeys")));
    TEST_ASSERT_TRUE(cJSON_IsString(
        cJSON_GetObjectItemCaseSensitive(request, "sharedKeys")));
    cJSON_Delete(request);

    /* Nothing is applied before the answer arrives. */
    TEST_ASSERT_FALSE(device_synchronized());
    TEST_ASSERT_EQUAL_UINT(0u, lamp_mock_apply_calls());

    request_id = (uint32_t)strtoul(strrchr(request_topic, '/') + 1, NULL, 10);
    TEST_ASSERT_TRUE(request_id != 0u);
    (void)snprintf(response_topic, sizeof(response_topic),
                   DEVICE_ATTR_RESPONSE_FMT, (unsigned)request_id);
    server_publish(response_topic,
                   "{\"shared\":{\"power\":true,\"brightness\":42}}");

    TEST_ASSERT_TRUE(wait_until(device_synchronized, WAIT_EVENT_MS));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());
    TEST_ASSERT_TRUE(lamp_mock_applied_power());
    TEST_ASSERT_EQUAL_UINT(42u, lamp_mock_applied_brightness());

    /* The applied state reached the attribute topic. */
    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_ATTRIBUTES_TOPIC, "\"power\":true",
                                 NULL, 0u, applied, sizeof(applied),
                                 WAIT_EVENT_MS));
    TEST_ASSERT_TRUE(strstr(applied, "\"brightness\":42") != NULL);

    device_stop();
    server_stop();
}

/**
 * Telemetry: the documented six-field record is published on connect and after
 * every applied change, with `pwm_duty` derived from the applied state.
 */
static void test_telemetry_over_broker(void)
{
    char payload[PAYLOAD_MAX];
    char request_topic[TOPIC_MAX];
    char response_topic[TOPIC_MAX];
    cJSON *record;
    uint32_t request_id;
    int mark;

    TEST_ASSERT_TRUE(server_start(g_broker_url));
    mark = server_mark();

    device_start(g_broker_url);
    TEST_ASSERT_TRUE(device_wait_connected(WAIT_CONNECT_MS));

    /* Connect trigger. */
    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_TELEMETRY_TOPIC,
                                 "\"connection_state\":\"online\"", NULL, 0u,
                                 payload, sizeof(payload), WAIT_EVENT_MS));
    record = cJSON_Parse(payload);
    TEST_ASSERT_NOT_NULL(record);
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(record, "power"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(record, "brightness"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(record, "pwm_duty"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(record, "hardware"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(record, "uptime_ms"));
    cJSON_Delete(record);

    /* Change trigger: 55 % -> applied duty 5500. */
    TEST_ASSERT_TRUE(server_wait(mark, "v1/devices/me/attributes/request/", NULL,
                                 request_topic, sizeof(request_topic), NULL, 0u,
                                 WAIT_EVENT_MS));
    request_id = (uint32_t)strtoul(strrchr(request_topic, '/') + 1, NULL, 10);
    (void)snprintf(response_topic, sizeof(response_topic),
                   DEVICE_ATTR_RESPONSE_FMT, (unsigned)request_id);
    server_publish(response_topic,
                   "{\"shared\":{\"power\":true,\"brightness\":55}}");
    TEST_ASSERT_TRUE(wait_until(device_synchronized, WAIT_EVENT_MS));

    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_TELEMETRY_TOPIC, "\"pwm_duty\":5500",
                                 NULL, 0u, NULL, 0u, WAIT_EVENT_MS));

    device_stop();
    server_stop();
}

/**
 * Shared-attribute authority: a broker update re-applies the state and
 * publishes the change record.
 */
static void test_shared_attribute_update_over_broker(void)
{
    char request_topic[TOPIC_MAX];
    char response_topic[TOPIC_MAX];
    uint32_t request_id;
    int mark;

    TEST_ASSERT_TRUE(server_start(g_broker_url));
    mark = server_mark();

    device_start(g_broker_url);
    TEST_ASSERT_TRUE(device_wait_connected(WAIT_CONNECT_MS));
    TEST_ASSERT_TRUE(server_wait(mark, "v1/devices/me/attributes/request/", NULL,
                                 request_topic, sizeof(request_topic), NULL, 0u,
                                 WAIT_EVENT_MS));
    request_id = (uint32_t)strtoul(strrchr(request_topic, '/') + 1, NULL, 10);
    (void)snprintf(response_topic, sizeof(response_topic),
                   DEVICE_ATTR_RESPONSE_FMT, (unsigned)request_id);
    server_publish(response_topic,
                   "{\"shared\":{\"power\":true,\"brightness\":42}}");
    TEST_ASSERT_TRUE(wait_until(device_synchronized, WAIT_EVENT_MS));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    mark = server_mark();
    server_publish(DEVICE_ATTRIBUTES_TOPIC,
                   "{\"power\":false,\"brightness\":0}");

    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_ATTRIBUTES_TOPIC,
                                 "\"power\":false", NULL, 0u, NULL, 0u,
                                 WAIT_EVENT_MS));
    TEST_ASSERT_EQUAL_UINT(2u, lamp_mock_apply_calls());
    TEST_ASSERT_FALSE(lamp_mock_applied_power());
    TEST_ASSERT_TRUE(device_synchronized());

    device_stop();
    server_stop();
}

/**
 * Server-side RPC: answered on the correlated response topic with the
 * documented structure, after the hardware was applied, with the change also
 * published on the attribute topic.
 */
static void test_server_rpc_over_broker(void)
{
    char request_topic[TOPIC_MAX];
    char response_topic[TOPIC_MAX];
    char rpc_response[PAYLOAD_MAX];
    char rpc_request[TOPIC_MAX];
    cJSON *response;
    cJSON *applied;
    cJSON *desired;
    uint32_t request_id;
    int mark;

    TEST_ASSERT_TRUE(server_start(g_broker_url));
    mark = server_mark();

    device_start(g_broker_url);
    TEST_ASSERT_TRUE(device_wait_connected(WAIT_CONNECT_MS));
    TEST_ASSERT_TRUE(server_wait(mark, "v1/devices/me/attributes/request/", NULL,
                                 request_topic, sizeof(request_topic), NULL, 0u,
                                 WAIT_EVENT_MS));
    request_id = (uint32_t)strtoul(strrchr(request_topic, '/') + 1, NULL, 10);
    (void)snprintf(response_topic, sizeof(response_topic),
                   DEVICE_ATTR_RESPONSE_FMT, (unsigned)request_id);
    server_publish(response_topic,
                   "{\"shared\":{\"power\":true,\"brightness\":80}}");
    TEST_ASSERT_TRUE(wait_until(device_synchronized, WAIT_EVENT_MS));
    TEST_ASSERT_EQUAL_UINT(1u, lamp_mock_apply_calls());

    mark = server_mark();
    (void)snprintf(rpc_request, sizeof(rpc_request), DEVICE_RPC_REQUEST_FMT,
                   77u);
    server_publish(rpc_request,
                   "{\"method\":\"setBrightness\",\"params\":{\"brightness\":25}}");

    TEST_ASSERT_TRUE(server_wait(mark, "v1/devices/me/rpc/response/77", NULL,
                                 NULL, 0u, rpc_response, sizeof(rpc_response),
                                 WAIT_EVENT_MS));
    TEST_ASSERT_EQUAL_UINT(2u, lamp_mock_apply_calls());
    TEST_ASSERT_EQUAL_UINT(25u, lamp_mock_applied_brightness());

    response = cJSON_Parse(rpc_response);
    TEST_ASSERT_NOT_NULL(response);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(response, "success")));
    desired = cJSON_GetObjectItemCaseSensitive(response, "desired");
    applied = cJSON_GetObjectItemCaseSensitive(response, "applied");
    TEST_ASSERT_TRUE(cJSON_IsObject(desired));
    TEST_ASSERT_TRUE(cJSON_IsObject(applied));
    TEST_ASSERT_EQUAL_INT(25, cJSON_GetObjectItemCaseSensitive(
                                  applied, "brightness")->valueint);
    cJSON_Delete(response);

    /* The change also reached the attribute topic and telemetry. */
    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_ATTRIBUTES_TOPIC,
                                 "\"brightness\":25", NULL, 0u, NULL, 0u,
                                 WAIT_EVENT_MS));
    TEST_ASSERT_TRUE(server_wait(mark, DEVICE_TELEMETRY_TOPIC,
                                 "\"brightness\":25", NULL, 0u, NULL, 0u,
                                 WAIT_EVENT_MS));

    device_stop();
    server_stop();
}

/* --------------------------------------------------------------------- */
/* Runner                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    int failures;
    const char *url = getenv("TB_IT_MQTT_URL");

    g_broker_url = (url != NULL && url[0] != '\0') ? url : DEFAULT_BROKER_URL;

    printf("\n==================================================\n");
    printf("   hq_led_lamp ThingsBoard broker integration (L6)\n");
    printf("==================================================\n");
    printf("Broker URL: %s\n", g_broker_url);

    /* Mongoose's default log level is far too chatty for a broker test. */
    mg_log_set(MG_LL_ERROR);

    if (!broker_reachable(g_broker_url)) {
        printf("tb_broker_integration: broker %s is not reachable; "
               "reporting SKIPPED (not passed)\n", g_broker_url);
        return BROKER_SKIP_EXIT_CODE;
    }

    /* The real transport backend shares the process-wide Mongoose manager. */
    MongooseProcess_Init();

    UNITY_BEGIN();
    RUN_TEST(test_desired_state_sync_over_broker);
    RUN_TEST(test_telemetry_over_broker);
    RUN_TEST(test_shared_attribute_update_over_broker);
    RUN_TEST(test_server_rpc_over_broker);
    failures = UNITY_END();

    MongooseProcess_Deinit();

    return failures;
}