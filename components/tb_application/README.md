# tb_application

ThingsBoard desired-state synchronization application logic (TASK-112),
server-side RPC control (TASK-113) and telemetry/health reporting
(TASK-114).

## Profile status: this component stays, as the ThingsBoard-profile application layer (D1 closed, TASK-517)

D1 asked whether the ThingsBoard glue survives the Home Assistant migration.
It is closed as **retain**: this component remains the application layer of the
**ThingsBoard product profile** (`defconfig/kitchen_led_controller.defconfig`,
`-DHQ_PROFILE=thingsboard`, the tree's default build), exactly as it is today.
No file of this component, its host project `tests/tb_application` or the
ThingsBoard scripts is removed by the migration.

| Field | Value |
| --- | --- |
| Decision | **retain both profiles** — `tb_application` and `tb_provisioning` stay in the tree as the ThingsBoard-profile application layer |
| Date | 2026-12-12 |
| Approver | project owner / product owner (`CODEOWNERS`: `@szevczenko`), executing the adopted D1 default because no override was recorded before TASK-517 |
| Record | `docs/HA_MIGRATION_PLAN.md` §5.1 and §11, `docs/CLEANUP_INVENTORY.md` §13 |
| Home Assistant counterpart | `components/ha_application` — the same layer for the HA profile. The two are **alternatives**, never compiled into the same image: `main/CMakeLists.txt` requires this component only under `CONFIG_HQ_INTEGRATION_THINGSBOARD` and `ha_application` only under `CONFIG_HQ_INTEGRATION_HOMEASSISTANT` |
| What is *not* claimed | retention is not a statement that the profile works as shipped. The ThingsBoard profile does not reach ThingsBoard on this board at the tracked `sdkconfig.defaults` (`docs/HA_MIGRATION_PLAN.md` §8.4, a pre-existing defect); that defect keeps its own task and is not fixed or hidden here. The on-target boot of the retained profile was re-observed at TASK-517: it loads its documents, attempts the verified handshake, and parks at `safe-off` after five bounded retries with no plaintext fallback |

The retention is deliberate and not incidental: this component carries
behaviour the HA profile does not have and does not replace — authoritative
shared attributes, complete-valid-state-only application with bounded
retry, the server-side RPC surface (`setPower` / `setBrightness` /
`setState` / `getState`), the telemetry/health record and the OTA firmware
hint. Deleting it would remove those paths from the product, which is why the
removal branch of D1 required an explicit owner approval that was never
recorded.

## Purpose

`power` and `brightness` shared attributes are authoritative.  This product
component turns a fresh MQTT/TLS connection into a complete, validated,
session-consistent desired state applied to the lamp:

1. subscribe to shared-attribute updates on every successful connection,
2. request `power` and `brightness` as **one** shared-attribute operation,
3. keep the lamp output off while waiting,
4. bound and validate the response (required fields, JSON types, ranges,
   session identity),
5. apply only a complete valid state — partial, duplicate, stale and late
   responses are rejected,
6. on sync timeout stay off and retry with bounded backoff,
7. reconnect restarts synchronization; disconnect always forces the lamp
   output inactive (fail-off).

On top of the synchronization contract the component owns the documented
server-side RPC surface (`setPower` / `setBrightness` / `setState` /
`getState`) as the transient service/test control channel, and the
documented telemetry/health contract (production plan section 8.3).

## Telemetry and health reporting (TASK-114)

Every successful connection, every successful state change (synchronization
apply, shared-attribute update, valid RPC set) and — periodically while
connected, rate-limited to `CONFIG_KLC_TELEMETRY_PERIOD_MS` — the module
publishes one bounded JSON record:

```json
{
  "power": false,
  "brightness": 0,
  "pwm_duty": 0,
  "connection_state": "online",
  "hardware": "esp32-wroom-32d",
  "uptime_ms": 123456
}
```

- `pwm_duty` is the applied fixed-point PWM duty (`lamp_duty_from_brightness`
  on the state read back from lamp_control, in `LAMP_DUTY_SCALE` units),
  never the requested brightness alone,
- records are serialized into a bounded stack buffer
  (`TB_APPLICATION_TELEMETRY_MAX_BYTES`); an overflow suppresses the publish
  instead of emitting truncated JSON,
- `hardware` comes from the configuration, is truncated to
  its documented bound and filtered to the safe charset
  `[A-Za-z0-9._+-]` before storage, so paths, quotes, whitespace, tokens and
  certificate payloads can never reach the wire,
- publication is suppressed at the source while disconnected — nothing is
  queued, buffered or retried — and the periodic publish is rate-limited to
  one record per `telemetry_period_ms`.

## Behavior reference

The module reuses the platform ThingsBoard attributes primitives
(`tb_attributes_subscribe`, `tb_attributes_request_shared`), the
connection-state observability of `tb_client` and the platform telemetry
(`tb_telemetry_send_json`) — the same primitives the platform RGB lamp
example (`platform/hq_platform/examples/common/thingboard_rgb_lamp.c`)
demonstrates.  No MQTT/TLS code lives here; the transport is owned by the
platform.

## Integration contract: `hq_integration.h` is evaluated and NOT adopted (L6)

TASK-415 evaluated the integration-neutral platform contract
(`platform/hq_platform/src/integrations/hq_integration/include/hq_integration.h`,
implemented for ThingsBoard by
`platform/hq_platform/src/integrations/hq_thingsboard/tb_integration.c`)
against what this component needs on the broker boundary.  **Decision: no
`hq_integration_*` API is adopted here; every `tb_*` call below stays
direct.**  No behavior-only refactor was made: the component source is
unchanged by L6.

Where the direct ThingsBoard glue stays and why:

| Direct call (kept) | Published/observed on the broker | Why the contract has no equivalent |
| --- | --- | --- |
| `tb_client_init` / `tb_client_connect` / `tb_client_disconnect` / `tb_client_deinit` / `tb_client_update_credentials` in `main/app_main.c`, plus the `tb_client_t *` handle this component is configured with | the single ThingsBoard session | `hq_integration_init()` owns the same `tb_client` singleton. The product session already owns it — verified-TLS apply (`mqtt_cfg`), `device_identity`, bootstrap enrollment (`tb_provisioning`), credential rotation after enrollment, the OTA glue and the supervisor connect/disconnect callbacks all hang off that handle — and `tb_client_init()` rejects a second client, so `hq_integration_init()` fails with `HQ_INTEGRATION_ERR_TRANSPORT` while the product session is up. |
| `tb_state_sync_init` + `tb_state_sync_register_rpc_handler` + `tb_state_sync_on_connected` / `_on_disconnected` / `_poll` / `_is_synchronized` / `_get_state` / `_record_state` / `_note_state_change` / `_set_output_suspended` / `_deinit` | desired-state request/response on `v1/devices/me/attributes/request/<id>` and `v1/devices/me/attributes/response/+`, updates on `v1/devices/me/attributes` | The contract has no desired-state sync API at all (migration plan §7). The whole product policy — one request for both keys, per-session attempt tokens, complete-valid-state-only application, bounded retry/backoff, fail-off on every rejection — lives in this engine. This is exactly the "keep `tb_attributes` / `tb_state_sync`" case of the plan. |
| `tb_attributes_send_json` | `v1/devices/me/attributes` (applied state after every synchronized change) | `hq_integration_publish_state()` maps device state onto the **telemetry** channel only (`tb_telemetry_send_json`). There is no contract operation for the applied-attribute channel, so adopting it would silently drop the publications dashboards and rule chains read. |
| `tb_telemetry_send_json` | `v1/devices/me/telemetry` (the six-field health record) | Equivalent in isolation (`hq_integration_publish_state()` publishes the same document to the same topic), but it is unusable without `hq_integration_init()` and it cannot be mixed with the direct path. Adopting it alone would be a behavior-only refactor with no benefit. |
| `tb_rpc_respond` and `tb_state_sync_respond_rpc_error` | `v1/devices/me/rpc/response/<id>` | `hq_integration_on_command()` installs the *same* single global server-RPC subscription (`tb_rpc_subscribe_server()`) and answers through the same `tb_rpc_respond()`; the platform allows one server-RPC callback per client, so a second owner takes the topic away from `tb_state_sync`. Adopting it would replace the product's per-method dispatcher that also answers `unknown method`, bounds method/payload lengths and records the applied state — a behavior change, not a refactor. |
| `tb_client_is_connected` | transport state that gates SYNC | `hq_integration_status()` reports `HQ_INTEGRATION_CONNECTION_READY` as soon as the transport is connected, i.e. *before* a complete valid state has been synchronized, while `tb_application_is_synchronized()` must stay false in exactly that window (fail-off contract). The status API cannot drive the SYNC gate. |

Broker-boundary evidence for this decision (and for the L5 wire contract it
must preserve) is the executable `tests/tb_application/tb_integration_contract_test.c`
(target `tb_integration_contract_tests`, part of the `tb_application` host
project).  It runs this component next to the real platform adapter
(`tb_integration.c`) on the platform MQTT double and asserts, per topic:

* the session subscribes to `v1/devices/me/attributes`,
  `v1/devices/me/attributes/response/+` and `v1/devices/me/rpc/request/+`, and
  publishes one desired-state request plus one telemetry record on connect —
  and never on the neutral `hq/v1/...` namespace, because the profile selects
  the ThingsBoard integration;
* the request carries `clientKeys` and `sharedKeys` in one operation, nothing
  is applied before a complete valid response, and the applied state is
  published on `v1/devices/me/attributes`;
* the telemetry record keeps its six documented fields with `pwm_duty`
  derived from the applied state;
* an RPC reply is published on the request-correlated
  `v1/devices/me/rpc/response/<id>` topic with `success`/`desired`/`applied`,
  and the change also reaches `v1/devices/me/attributes`;
* `hq_integration_init()`, `hq_integration_publish_state()` and
  `hq_integration_on_command()` all return their "not usable here" error
  codes while this component serves the session, and registering a second
  server-RPC owner displaces the product dispatcher (no reply, no applied
  state, no telemetry) — so the contract cannot compose with the product
  path;
* the connected-but-not-yet-synchronized window is where the product SYNC
  gate is closed, which is the fact `HQ_INTEGRATION_CONNECTION_READY` cannot
  express.

Adopting the contract requires the platform to grow an equivalent desired-state
sync API *and* multi-owner command dispatch.  That is a separate platform task;
the migration plan (§7) marks L6 explicitly optional for this reason.

## Fail-off contract

Every rejection path — invalid types/ranges, partial data, timeout,
transport loss, duplicate data and stale callbacks — leaves the lamp output
off.  No output is enabled before a complete valid state has been
synchronized for the current connection session, and ThingsBoard stays
authoritative after every reconnect.

## Integration

```c
#include "tb_application.h"

static void on_tb_connected(tb_client_t *c, void *ud) {
    (void)ud; tb_application_on_connected(c);
}
static void on_tb_disconnected(tb_client_t *c,
                               tb_client_disconnect_reason_t r, void *ud) {
    (void)r; (void)ud; tb_application_on_disconnected(c);
}

tb_client_config_t tc = {
    .server_url = "...", .access_token = "...", .client_id = "...",
    .on_connect = on_tb_connected, .on_disconnect = on_tb_disconnected,
};
tb_client_init(&client, &tc);

tb_application_config_t cfg = {
    .client = client,
    .sync_timeout_ms = CONFIG_KLC_THINGSBOARD_SYNC_TIMEOUT_MS, /* 0 = default */
    /* retry_initial/retry_max/max_retries optional; 0 = bounded defaults */
    /* TASK-114 telemetry & health reporting: */
    .telemetry_period_ms = CONFIG_KLC_TELEMETRY_PERIOD_MS, /* 0 = default */
    .hardware = "esp32-wroom-32d",                         /* board target */
};
tb_application_init(&cfg);

/* application loop: */
while (running) {
    tb_application_poll(client);
    osal_task_delay_ms(50);
}
```

## Tests

Host mock tests live in `tests/tb_application` and compile the real
platform `tb_attributes`/`tb_client`/`tb_rpc`/`tb_telemetry`/`tb_integration`
sources against the platform's `mqtt_app` test double (the same harness as
the platform's own `tb_tests`), with a lamp-control double.  Both the project
and its three executables stay in the host matrix under the retained D1
decision: `scripts/ci/host_matrix.sh` discovers every project below `tests/`,
and `tb_broker_integration_tests` keeps its plaintext-broker slot
(`TB_IT_MQTT_URL`, the CI workflow starts `mosquitto` for it).

```sh
cmake -S tests/tb_application -B tests/tb_application/build
cmake --build tests/tb_application/build
ctest --test-dir tests/tb_application/build --output-on-failure
```

Two executables run from that project:

* `tb_application_tests` — the behaviour suite.  Coverage: valid/partial/
  invalid data, oversized payloads, timeout, duplicate updates, stale/late
  callbacks, bounded retry/backoff, reconnect re-synchronization, the full
  server-RPC surface, and telemetry: JSON shape and values, connect/change/
  periodic triggers, applied `pwm_duty`, rate limits, disconnection
  suppression and secret exclusion.
* `tb_integration_contract_tests` — the L6 decision evidence (see
  “Integration contract” above): the L5 broker contract pinned per topic
  (subscriptions, desired-state request/response, applied attributes,
  telemetry, correlated RPC replies, no neutral-contract topics) and the
  proof that `hq_integration.h` has no equivalent for any of them while the
  product session is the ThingsBoard owner.
* `tb_broker_integration_tests` — the same three behaviours over a REAL MQTT
  broker (real `mqtt_app`/Mongoose transport, this process acting as the
  ThingsBoard server): connect publishes one desired-state request carrying
  both scopes plus the connect telemetry record, the answer applies the state
  and publishes it on the attribute topic, a shared-attribute update
  re-applies and reports, and a server-side RPC is applied, answered on
  `v1/devices/me/rpc/response/<id>` with `success`/`desired`/`applied`, and
  also published as attribute + telemetry.  Needs `TB_IT_MQTT_URL`
  (default `mqtt://127.0.0.1:1884`); without a broker it exits `77` and ctest
  reports it as **Skipped**, never as a pass.

Both also build in RGB mode
(`-DCMAKE_C_FLAGS=-DCONFIG_KLC_LAMP_TYPE_RGB=1`), where the desired-state
request carries `power,brightness,red,green,blue`.