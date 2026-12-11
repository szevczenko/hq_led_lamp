# ha_application — Home Assistant application logic: the state document

Product component of the Home Assistant profile. It is the counterpart of
`tb_application` **without** its desired-state synchronization: Home Assistant
has no authoritative remote state, so nothing here synchronizes, retries or
overrides the lamp — the device owns the lamp state and only owes the platform
a truthful **state document**.

## What it publishes

The platform discovery bundle (`hq_homeassistant`) tells Home Assistant which
members of the state document to template (`hq_integration.h`, "The platform
state document"):

| Member | Type | Entity | Source in this component |
| --- | --- | --- | --- |
| `light.on` | boolean | dimmable `light` | `lamp_applied_state_t::output_active` (electrically on) |
| `light.brightness` | `0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX` | dimmable `light` | `lamp_applied_state_t::brightness_percent` |
| `state` | `"online"` | `online` binary sensor | the literal `online` (publication is suppressed while not ready) |
| `uptime_ms` | number | `uptime` sensor | the OSAL monotonic clock (injectable) |
| `pwm_duty` | `0..LAMP_DUTY_MAX` | — (product member) | `lamp_duty_from_brightness()` on the applied brightness |
| `connection_state` | `"online"` | — (product member) | the same literal as `state` |

`pwm_duty` and `connection_state` are extra top-level members: Home Assistant
ignores what no discovery document templates, and the pair keeps the diagnostic
parity with the ThingsBoard telemetry record. The document is serialized into a
bounded stack buffer (`HA_APPLICATION_STATE_MAX_BYTES`); a serialization
overflow suppresses the publish and never emits truncated JSON.

## When it publishes

1. on connect — `ha_application_on_connected()`, when the profile session sees
   `HQ_INTEGRATION_CONNECTION_READY`,
2. on every applied change — `ha_application_on_state_applied()`, from the
   owner of the lamp state (TASK-504A commands),
3. periodically while connected — `ha_application_poll()`, at most once per
   `CONFIG_KLC_TELEMETRY_PERIOD_MS` (the product policy symbol, reused by this
   profile; `HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS` when the ESP-IDF symbol
   does not exist, i.e. on the host).

The connect and change records bypass the periodic rate limit: a record Home
Assistant expects after a reconnect or a command must not be swallowed by a
document published moments earlier.

Publication is **suppressed at the source** while not ready — nothing is queued,
buffered or retried. Readiness is checked twice: the module's own
connect/disconnect glue and the integration status (`hq_integration_status()`
must report `READY`, which it does only after the discovery documents were
published). A rejected publish is logged and dropped; the periodic cadence
still advances, so a failing transport cannot turn `poll()` into a publish
storm.

## The integration boundary

The component never opens an MQTT connection, never names a topic and never
includes an integration implementation header. It reaches the implementation
through a two-entry table handed to `ha_application_init()`:

```c
static const ha_application_ops_t k_ops = {
    .publish_state = hq_integration_publish_state,
    .status        = hq_integration_status,
};
```

The production session passes the real contract functions; the host test passes
a recording double, which is why `tests/ha_application` needs no broker.

## Profile membership

The component belongs to the Home Assistant image only. `CMakeLists.txt` skips
`idf_component_register()` unless `CONFIG_HQ_INTEGRATION_HOMEASSISTANT` is
selected, so ESP-IDF creates no target for it in the ThingsBoard image — the
component is absent from that build closure (verified from
`build/project_description.json`). `main/CMakeLists.txt` requires it from
`session_homeassistant.c` (TASK-506).

## What this component does *not* do

* **No commands.** `set_light` / `set_brightness` are TASK-504A.
* **No fail-off release.** D8: the only session-driven
  `lamp_control_release_fail_off()` of the HA profile is the `mqtt_cfg` bridge
  (TASK-504B). This module never calls `lamp_control_force_inactive()` either:
  the D5 fail-off policy (output inactive until the first valid command,
  inactive on disconnect) belongs to the session/profile that owns the lamp.
* **No discovery publication.** The platform entity set is the single source of
  entity documents (TASK-505 must not add a product discovery publisher).
* **No state persistence.** D5 keeps "fail-off until the first valid command"
  after a restart.

## Host tests

```sh
cmake -S tests/ha_application -B build/ha_application
cmake --build build/ha_application --parallel
ctest --test-dir build/ha_application --output-on-failure
```

Two executables share the production sources:

* `ha_application_tests` — the behaviour suite at the documented serialization
  bound (exact document bytes, bounds, applied-state source, connect/change/
  periodic publication, rate limiting, disconnect and not-ready suppression,
  fail-off ownership);
* `ha_application_overflow_tests` — the same sources with
  `HA_APPLICATION_STATE_MAX_BYTES=116`, which is how the overflow suppression
  path is reached without corrupting module state.
