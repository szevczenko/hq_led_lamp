/**
 * @file supervisor_test.c
 * @brief HA supervisor gate order, READY-triggered release and disconnect
 *        fail-off (TASK-506A)
 *
 * The suite compiles the PRODUCTION supervisor (`main/app_main.c`) together
 * with the production state machine, lamp policy, boot confirmation and the
 * OSAL doubles, and drives it one iteration at a time.  Everything the
 * supervisor reaches outside itself is a drivable double (see
 * supervisor_doubles.h), so every covered path is deterministic.
 *
 * Coverage per the TASK-506A definition of done:
 *
 *   1. the HA gate sequence `FILESYSTEM -> CONFIGURATION -> NETWORK ->
 *      (PROVISIONING) -> TLS -> ONLINE` is exactly what the production
 *      supervisor walks, and the machine never enters SYNC (the profile has
 *      no desired-state synchronization),
 *   2. the fail-off bridge is called once per READY and only after the TLS
 *      gate observed `HQ_INTEGRATION_CONNECTION_READY` — never from an
 *      earlier gate, never twice for one ONLINE entry,
 *   3. the release is ordered strictly after the connect/READY observation
 *      and strictly before ONLINE,
 *   4. `mqtt_cfg_connect()` is never called (D8: no second transport owner),
 *   5. the lamp output cannot become active in ANY covered path before the
 *      READY-triggered release: not after NETWORK, not in PROVISIONING, not
 *      with a refused release, not with a failed connect,
 *   6. a lost integration session while ONLINE forces the output inactive
 *      and sends the machine back through the gates, with the bounded retry
 *      re-gating and the reconnect left to the integration,
 *   7. the OTA boot confirmation stays with `osal_ota` and fires only after
 *      ONLINE (TASK-414 ownership unchanged for the HA profile).
 */

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_state.h"
#include "lamp_control.h"
#include "lamp_fs.h"
#include "network_manager.h"
#include "ota_boot_confirm.h"
#include "unity.h"

#include "osal_test_support.h"
#include "supervisor_doubles.h"

/* --------------------------------------------------------------------- */
/* State-machine observer: records the gate order and ONLINE entries      */
/* --------------------------------------------------------------------- */

#define OBS_CAPACITY 64u

typedef struct obs_record {
    app_state_t            to;
    app_state_event_t      event;
    app_transition_owner_t owner;
} obs_record_t;

static obs_record_t s_obs[OBS_CAPACITY];
static unsigned     s_obs_count;

static void test_observer(app_state_t from, app_state_t to,
                          app_state_event_t event,
                          app_transition_owner_t owner, uint32_t session)
{
    (void)from;
    (void)session;

    if (s_obs_count < OBS_CAPACITY)
    {
        s_obs[s_obs_count++] = (obs_record_t){
            .to = to,
            .event = event,
            .owner = owner,
        };
    }
    if (to == APP_STATE_ONLINE)
    {
        sup_trace_push(SUP_TRACE_ONLINE);
    }
}

static void obs_reset(void)
{
    memset(s_obs, 0, sizeof(s_obs));
    s_obs_count = 0u;
}

/** @brief @p expected must appear as an ordered subsequence of the entries. */
static void assert_state_sequence(const app_state_t *expected, unsigned count)
{
    unsigned seen = 0u;

    for (unsigned i = 0u; (i < s_obs_count) && (seen < count); ++i)
    {
        if (s_obs[i].to == expected[seen])
        {
            ++seen;
        }
    }
    TEST_ASSERT_EQUAL_UINT(count, seen);
}

/** @brief Did the machine ever enter @p state? */
static bool entered(app_state_t state)
{
    for (unsigned i = 0u; i < s_obs_count; ++i)
    {
        if (s_obs[i].to == state)
        {
            return true;
        }
    }
    return false;
}

/* --------------------------------------------------------------------- */
/* Harness                                                                */
/* --------------------------------------------------------------------- */

static const lamp_control_config_t LAMP_TEST_CONFIG = {
    .pin = (hal_pin_t)4,
    .channel_count = 1u,
    .frequency_hz = 8000u,
    .polarity = HAL_POLARITY_ACTIVE_HIGH,
};

/**
 * @brief Boot the machine in FILESYSTEM with every double reset.
 *
 * Mirrors the boot half of `app_main()`: the lamp is initialized off, the OSAL
 * boot confirmation is initialized through the shipped helper, and the state
 * machine is started with the production observer hook.
 */
static void harness_boot(void)
{
    const app_state_config_t state_cfg = {
        .now_ms = NULL,
        .watchdog_timeout_ms = 60000u,
        .on_watchdog_expired = NULL,
        .observer = test_observer,
    };

    TEST_ASSERT_EQUAL_INT(LAMP_OK, (int)lamp_control_init(&LAMP_TEST_CONFIG));

    obs_reset();
    sup_doubles_reset();
    osal_test_log_reset();
    osal_test_set_time_ms(0u);

    sup_init_ota_boot_confirm();

    TEST_ASSERT_EQUAL_INT(APP_STATE_OK, (int)app_state_init(&state_cfg));
    TEST_ASSERT_EQUAL_INT(APP_STATE_OK, (int)app_state_start());
    TEST_ASSERT_EQUAL_INT(APP_STATE_FILESYSTEM, (int)app_state_current());
    TEST_ASSERT_FALSE(sup_lamp_output_active());
}

void setUp(void)
{
    obs_reset();
    sup_doubles_reset();
    osal_test_log_reset();
    osal_test_set_time_ms(0u);
}

void tearDown(void)
{
    app_state_deinit();
    ota_boot_confirm_deinit();
    (void)lamp_control_deinit();
}

/* --------------------------------------------------------------------- */
/* 1. The HA gate sequence                                                */
/* --------------------------------------------------------------------- */

/**
 * @brief The HA profile has no SYNC stage and no provisioning detour.
 */
static void test_ha_profile_has_no_sync_stage(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iteration(); /* FILESYSTEM -> CONFIGURATION */
    TEST_ASSERT_EQUAL_INT(APP_STATE_CONFIGURATION, (int)app_state_current());

    sup_run_iteration(); /* CONFIGURATION -> NETWORK */
    TEST_ASSERT_EQUAL_INT(APP_STATE_NETWORK, (int)app_state_current());

    sup_run_iteration(); /* NETWORK -> TLS (credentialed, no portal) */
    TEST_ASSERT_EQUAL_INT(APP_STATE_TLS, (int)app_state_current());
    TEST_ASSERT_FALSE(entered(APP_STATE_PROVISIONING));

    sup_run_iteration(); /* TLS -> ONLINE */
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());

    /* The machine walks exactly the HA chain: no additional state exists
     * between TLS and ONLINE, and the ThingsBoard SYNC stage was never
     * entered (it does not even exist in this profile). */
    TEST_ASSERT_EQUAL_UINT(5u, s_obs_count);
}

/**
 * @brief FILESYSTEM -> CONFIGURATION -> NETWORK -> TLS -> ONLINE, in order.
 */
static void test_ha_boot_gate_order(void)
{
    static const app_state_t EXPECTED[] = {
        APP_STATE_FILESYSTEM,
        APP_STATE_CONFIGURATION,
        APP_STATE_NETWORK,
        APP_STATE_TLS,
        APP_STATE_ONLINE,
    };

    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(5u);

    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    assert_state_sequence(EXPECTED,
                          (unsigned)(sizeof(EXPECTED) / sizeof(EXPECTED[0])));
    TEST_ASSERT_FALSE(entered(APP_STATE_SAFE_OFF));
}

/**
 * @brief The TLS gate waits for READY: a connecting integration energizes
 *        nothing.
 *
 * The session double answers `session_connect()` the way a session that never
 * reaches READY does: the call fails, so the supervisor's TLS gate reports
 * TLS_FAILED and the machine degrades into the bounded retry.  Whatever the
 * retry does (re-enter TLS, park in SAFE_OFF), the two invariants hold for the
 * whole episode: the machine never reaches ONLINE and the barrier is never
 * released.
 */
static void test_tls_gate_waits_for_integration_ready(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_CONNECTING);

    sup_run_iterations(3u);
    TEST_ASSERT_EQUAL_INT(APP_STATE_TLS, (int)app_state_current());

    for (unsigned i = 0u; i < 40u; ++i)
    {
        sup_advance_and_run(100u);
        TEST_ASSERT_NOT_EQUAL(APP_STATE_ONLINE, (int)app_state_current());
    }

    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());
}

/* --------------------------------------------------------------------- */
/* 2. READY-triggered release                                             */
/* --------------------------------------------------------------------- */

/**
 * @brief The bridge is called once, right after READY, and the release is
 *        strictly ordered before ONLINE.
 */
static void test_ready_triggers_release_before_online(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    /* No release request before the TLS gate runs at all. */
    sup_run_iteration(); /* filesystem */
    sup_run_iteration(); /* configuration */
    sup_run_iteration(); /* network */
    TEST_ASSERT_EQUAL_INT(APP_STATE_TLS, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());

    /* The TLS gate observes READY and releases. */
    sup_run_iteration();
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());
    TEST_ASSERT_EQUAL_UINT(1u, sup_trace_occurrences(SUP_TRACE_RELEASE_GRANTED));

    /* ONLINE comes after the release. */
    sup_run_iteration();
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());

    const int connect_at = sup_trace_first(SUP_TRACE_SESSION_CONNECT);
    const int release_at = sup_trace_first(SUP_TRACE_RELEASE_GRANTED);
    const int online_at = sup_trace_first(SUP_TRACE_ONLINE);

    TEST_ASSERT_TRUE(connect_at >= 0);
    TEST_ASSERT_TRUE(release_at >= 0);
    TEST_ASSERT_TRUE(online_at >= 0);
    TEST_ASSERT_TRUE(connect_at < release_at);
    TEST_ASSERT_TRUE(release_at < online_at);

    /* The barrier is gone: the lamp may be energized by a command now. */
    TEST_ASSERT_FALSE(sup_lamp_fail_off_latched());
}

/**
 * @brief ONLINE iterations never re-release: the bridge is a gate transition,
 *        not a periodic tick.
 */
static void test_online_does_not_repeat_the_release(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(5u);
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());

    for (unsigned i = 0u; i < 10u; ++i)
    {
        sup_advance_and_run(1000u);
    }

    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());
    TEST_ASSERT_EQUAL_UINT(1u, sup_trace_occurrences(SUP_TRACE_RELEASE_GRANTED));
}

/**
 * @brief A refused release fails the TLS gate: the machine degrades and the
 *        lamp stays dark.
 */
static void test_refused_release_keeps_the_lamp_off(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_ERR_NOT_APPLIED);

    sup_run_iterations(5u);

    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    TEST_ASSERT_EQUAL_UINT(1u, sup_trace_occurrences(SUP_TRACE_RELEASE_REFUSED));
    TEST_ASSERT_EQUAL_UINT(0u, sup_trace_occurrences(SUP_TRACE_RELEASE_GRANTED));
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());

    /* The refusal is the documented "keep the lamp off" answer and says so. */
    TEST_ASSERT_NOT_NULL(strstr(osal_test_log_get(),
                                "Fail-off release refused"));
}

/**
 * @brief A failed verified connect never asks for a release at all.
 */
static void test_failed_connect_never_releases(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_session_fail_connect(MQTT_CFG_ERR_CONNECT);

    sup_run_iterations(5u);

    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());
}

/* --------------------------------------------------------------------- */
/* 3. The lamp cannot be energized before the release                     */
/* --------------------------------------------------------------------- */

/**
 * @brief Every gate before TLS leaves the lamp latched off, and an apply
 *        attempt there is rejected exactly like in the product.
 */
static void test_lamp_stays_dark_through_every_gate_before_ready(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_CONNECTING);

    sup_run_iteration(); /* filesystem */
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                          (int)sup_lamp_apply(true, 100u));

    sup_run_iteration(); /* configuration */
    TEST_ASSERT_EQUAL_INT(APP_STATE_NETWORK, (int)app_state_current());
    TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                          (int)sup_lamp_apply(true, 100u));

    sup_run_iteration(); /* network */
    TEST_ASSERT_EQUAL_INT(APP_STATE_TLS, (int)app_state_current());
    TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                          (int)sup_lamp_apply(true, 100u));

    /* Several TLS iterations with a connecting integration: still latched. */
    for (unsigned i = 0u; i < 5u; ++i)
    {
        sup_advance_and_run(1000u);
        TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                              (int)sup_lamp_apply(true, 100u));
    }

    TEST_ASSERT_FALSE(sup_lamp_output_active());
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
}

/**
 * @brief A network bring-up failure never releases the barrier.
 */
static void test_network_failure_does_not_release(void)
{
    harness_boot();
    sup_network_set_start_result(NETWORK_ERR_START_FAILED);
    sup_network_set_connected(false);

    sup_run_iterations(3u);

    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_EQUAL_UINT(0u, sup_session_connect_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());
}

/* --------------------------------------------------------------------- */
/* 4. Disconnect fail-off                                                 */
/* --------------------------------------------------------------------- */

/**
 * @brief Losing the integration while ONLINE forces the lamp off and sends
 *        the machine back through the gates.
 */
static void test_disconnect_while_online_forces_off_and_reenters_gates(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(5u);
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_FALSE(sup_lamp_fail_off_latched());
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());

    /* A command switched the lamp on through the released barrier. */
    TEST_ASSERT_EQUAL_INT(LAMP_OK, (int)sup_lamp_apply(true, 70u));
    TEST_ASSERT_TRUE(sup_lamp_output_active());

    /* The integration loses its session: the supervisor's next iteration
     * must force the output inactive and leave ONLINE. */
    sup_session_set_integration(SUP_INTEGRATION_OFFLINE);
    sup_run_iteration();

    TEST_ASSERT_FALSE(sup_lamp_output_active());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_FALSE(app_state_is_online());

    /* A command arriving now cannot re-energize the lamp behind the loss. */
    TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                          (int)sup_lamp_apply(true, 70u));
    TEST_ASSERT_FALSE(sup_lamp_output_active());
}

/**
 * @brief The integration coming back needs a fresh READY-triggered release:
 *        the reconnect alone does not energize the lamp.
 */
static void test_reconnect_needs_a_new_release(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(5u);
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    const unsigned releases_before = sup_bridge_calls();

    /* Disconnect: back through the gates, output off. */
    sup_session_set_integration(SUP_INTEGRATION_OFFLINE);
    sup_run_iteration();
    TEST_ASSERT_FALSE(app_state_is_online());
    TEST_ASSERT_FALSE(sup_lamp_output_active());

    /* The integration reconnects on its own (D8) while the machine waits out
     * its bounded retry; the retry then re-runs the gates and the release. */
    sup_session_set_integration(SUP_INTEGRATION_READY);

    unsigned iterations = 0u;
    while (!app_state_is_online() && (iterations < 400u))
    {
        sup_advance_and_run(100u);
        ++iterations;
    }

    TEST_ASSERT_TRUE(app_state_is_online());
    TEST_ASSERT_TRUE(sup_bridge_calls() > releases_before);
    TEST_ASSERT_FALSE(sup_lamp_fail_off_latched());
}

/**
 * @brief A disconnect during ONLINE that is never recovered keeps the lamp
 *        off for the rest of the bounded-retry budget.
 */
static void test_unrecovered_disconnect_stays_dark(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(5u);
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_EQUAL_INT(LAMP_OK, (int)sup_lamp_apply(true, 100u));
    TEST_ASSERT_TRUE(sup_lamp_output_active());

    /* The integration never comes back. */
    sup_session_set_integration(SUP_INTEGRATION_OFFLINE);
    for (unsigned i = 0u; i < 100u; ++i)
    {
        sup_advance_and_run(100u);
        TEST_ASSERT_FALSE(sup_lamp_output_active());
        TEST_ASSERT_FALSE(app_state_is_online() && sup_lamp_output_active());

        /* Whatever the machine does, a command cannot energize the lamp while
         * no READY session exists. */
        TEST_ASSERT_EQUAL_INT(LAMP_ERR_BLOCKED_BY_FAIL_OFF,
                              (int)sup_lamp_apply(true, 100u));
    }

    TEST_ASSERT_FALSE(sup_lamp_output_active());
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());
}

/* --------------------------------------------------------------------- */
/* 5. OTA boot confirmation keeps the TASK-414 ownership                  */
/* --------------------------------------------------------------------- */

/**
 * @brief The OSAL confirms the running image only after ONLINE, once.
 */
static void test_ota_confirmation_happens_only_after_online(void)
{
    harness_boot();

    /* A freshly updated image: the bootloader waits for a confirmation that
     * only ONLINE may give. */
    sup_ota_set_pending_confirmation(true);

    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iteration(); /* filesystem */
    sup_run_iteration(); /* configuration */
    sup_run_iteration(); /* network */
    TEST_ASSERT_EQUAL_INT(APP_STATE_TLS, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(0u, sup_ota_confirm_calls());

    /* No confirmation while the TLS gate is still the current state. */
    sup_run_iteration(); /* tls: release + TLS_CONNECTED */
    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(0u, sup_ota_confirm_calls());

    /* ONLINE: the confirmation fires, through the OSAL. */
    sup_run_iteration();
    TEST_ASSERT_EQUAL_UINT(1u, sup_ota_confirm_calls());
    TEST_ASSERT_EQUAL_UINT(1u, sup_trace_occurrences(SUP_TRACE_OTA_CONFIRM));

    /* Further ONLINE iterations do not repeat it (the handshake consumed the
     * pending flag); the ownership stays with osal_ota. */
    for (unsigned i = 0u; i < 5u; ++i)
    {
        sup_advance_and_run(1000u);
    }
    TEST_ASSERT_EQUAL_UINT(1u, sup_ota_confirm_calls());

    const int online_at = sup_trace_first(SUP_TRACE_ONLINE);
    const int confirm_at = sup_trace_first(SUP_TRACE_OTA_CONFIRM);
    TEST_ASSERT_TRUE(online_at >= 0);
    TEST_ASSERT_TRUE(confirm_at >= 0);
    TEST_ASSERT_TRUE(online_at <= confirm_at);
}

/**
 * @brief An image that never reaches ONLINE is never confirmed, so the
 *        bootloader rolls it back (the L5 invariant, unchanged in HA).
 */
static void test_ota_confirmation_not_reached_before_online(void)
{
    harness_boot();
    sup_ota_set_pending_confirmation(true);

    /* A refused release keeps the machine out of ONLINE... */
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_ERR_NOT_APPLIED);

    sup_run_iterations(5u);

    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    /* ...so the OSAL never confirms the image and the rollback stays armed. */
    TEST_ASSERT_EQUAL_UINT(0u, sup_ota_confirm_calls());
    TEST_ASSERT_EQUAL_UINT(0u, sup_trace_occurrences(SUP_TRACE_OTA_CONFIRM));
}

/* --------------------------------------------------------------------- */
/* 6. Degraded boots keep the lamp dark                                   */
/* --------------------------------------------------------------------- */

static void test_filesystem_failure_keeps_the_lamp_dark(void)
{
    harness_boot();
    sup_fs_set_result((int)LAMP_FS_ERR_MOUNT);

    sup_run_iterations(3u);

    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
    TEST_ASSERT_FALSE(sup_lamp_output_active());
    TEST_ASSERT_NOT_NULL(strstr(osal_test_log_get(),
                                "Filesystem bootstrap failed"));
}

static void test_configuration_failure_keeps_the_lamp_dark(void)
{
    harness_boot();
    sup_config_set_result((int)APP_CONFIG_ERR_NOT_FOUND);

    sup_run_iterations(3u);

    TEST_ASSERT_TRUE(entered(APP_STATE_SAFE_OFF));
    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
}

/**
 * @brief The HA session's broker-document rejection fails the CONFIGURATION
 *        gate before any transport exists.
 */
static void test_rejected_broker_document_keeps_the_lamp_dark(void)
{
    harness_boot();
    sup_session_set_document_status(MQTT_CFG_ERR_SKIP_VERIFY);
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(4u);

    TEST_ASSERT_FALSE(entered(APP_STATE_ONLINE));
    TEST_ASSERT_EQUAL_UINT(0u, sup_bridge_calls());
    TEST_ASSERT_EQUAL_UINT(0u, sup_session_connect_calls());
    TEST_ASSERT_TRUE(sup_lamp_fail_off_latched());
}

/* --------------------------------------------------------------------- */
/* 7. The D8 path is the only session-driven release                      */
/* --------------------------------------------------------------------- */

/**
 * @brief The HA profile never calls mqtt_cfg_connect().
 *
 * That call starts a second mqtt_app_init() transport and owns the release
 * itself; the double fails the process if the supervisor ever reaches it, so a
 * full boot proves the single-owner rule.  Additionally, the release count of
 * the bridge equals the number of ONLINE entries, i.e. every energizable state
 * of the lamp came through the bridge and nothing else.
 */
static void test_only_the_bridge_releases_the_session_barrier(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(8u);

    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_EQUAL_UINT(1u, sup_bridge_calls());
    TEST_ASSERT_EQUAL_UINT(1u, sup_trace_occurrences(SUP_TRACE_ONLINE));
    TEST_ASSERT_EQUAL_UINT(sup_bridge_calls(),
                           sup_trace_occurrences(SUP_TRACE_RELEASE_GRANTED));

    /* The supervisor's own log names the bridge release. */
    TEST_ASSERT_NOT_NULL(strstr(osal_test_log_get(),
                                "Fail-off released for the verified Home "
                                "Assistant session"));
}

/**
 * @brief The HA boot never logs the ThingsBoard synchronization stage.
 *
 * A SYNC log line would mean the supervisor ran the ThingsBoard-only arm in
 * the HA profile, which the gate order forbids (TASK-506A).
 */
static void test_ha_boot_never_enters_the_thingsboard_sync_arm(void)
{
    harness_boot();
    sup_network_set_connected(true);
    sup_session_set_integration(SUP_INTEGRATION_READY);
    sup_bridge_set_status(MQTT_CFG_OK);

    sup_run_iterations(6u);

    TEST_ASSERT_EQUAL_INT(APP_STATE_ONLINE, (int)app_state_current());
    TEST_ASSERT_NULL(strstr(osal_test_log_get(),
                            "state synchronization in progress"));
}

/* --------------------------------------------------------------------- */
/* main()                                                                 */
/* --------------------------------------------------------------------- */

int main(void)
{
    UNITY_BEGIN();

    /* 1. The HA gate sequence */
    RUN_TEST(test_ha_profile_has_no_sync_stage);
    RUN_TEST(test_ha_boot_gate_order);
    RUN_TEST(test_tls_gate_waits_for_integration_ready);

    /* 2. READY-triggered release */
    RUN_TEST(test_ready_triggers_release_before_online);
    RUN_TEST(test_online_does_not_repeat_the_release);
    RUN_TEST(test_refused_release_keeps_the_lamp_off);
    RUN_TEST(test_failed_connect_never_releases);

    /* 3. The lamp cannot be energized before the release */
    RUN_TEST(test_lamp_stays_dark_through_every_gate_before_ready);
    RUN_TEST(test_network_failure_does_not_release);

    /* 4. Disconnect fail-off */
    RUN_TEST(test_disconnect_while_online_forces_off_and_reenters_gates);
    RUN_TEST(test_reconnect_needs_a_new_release);
    RUN_TEST(test_unrecovered_disconnect_stays_dark);

    /* 5. OTA boot confirmation ownership */
    RUN_TEST(test_ota_confirmation_happens_only_after_online);
    RUN_TEST(test_ota_confirmation_not_reached_before_online);

    /* 6. Degraded boots */
    RUN_TEST(test_filesystem_failure_keeps_the_lamp_dark);
    RUN_TEST(test_configuration_failure_keeps_the_lamp_dark);
    RUN_TEST(test_rejected_broker_document_keeps_the_lamp_dark);

    /* 7. The D8 path is the only session-driven release */
    RUN_TEST(test_only_the_bridge_releases_the_session_barrier);
    RUN_TEST(test_ha_boot_never_enters_the_thingsboard_sync_arm);

    return UNITY_END();
}
