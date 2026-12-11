# ha_application — Home Assistant application logic: state document and commands

Product component of the Home Assistant profile. It is the counterpart of
`tb_application` **without** its desired-state synchronization: Home Assistant
has no authoritative remote state, so nothing here synchronizes, retries or
overrides the lamp — the device owns the lamp state and only owes the platform
a truthful **state document** plus an answer to the two commands of its light
entity.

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
   owner of the lamp state,
3. periodically while connected — `ha_application_poll()`, at most once per
   `CONFIG_KLC_TELEMETRY_PERIOD_MS` (the product policy symbol, reused by this
   profile; `HA_APPLICATION_TELEMETRY_PERIOD_DEFAULT_MS` when the ESP-IDF symbol
   does not exist, i.e. on the host),
4. after an accepted command — the handler marks a document due and the next
   `ha_application_poll()` emits it, rate limited to
   `HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS` (the handler runs on the MQTT
   event loop and must not publish).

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

## The command side

The platform light entity is writable: its discovery document carries
`command_topic` `set_light` and `brightness_command_topic` `set_brightness`, and
the integration hands both to the handler registered with
`hq_integration_on_command()` — this component's
`ha_application_on_command()`.

| Command | Payload | Effect on the lamp |
| --- | --- | --- |
| `set_light` | `{"payload":"ON"}` / `{"payload":"OFF"}` or `{"on":true\|false}` | power only; the held brightness is kept (an `ON` at brightness 0 restores `CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT`) |
| `set_brightness` | `{"brightness":0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX}` | the brightness, and `on = brightness > 0` |

Validation is strict and happens before any hardware action:

* the command name and the payload are length-bounded
  (`HA_APPLICATION_COMMAND_NAME_MAX_LEN` /
  `HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES`) before anything is parsed,
* the payload must be a JSON object with the documented members of the exact
  JSON types; the brightness must be an integer inside the discovered range,
* nothing is clamped: an out-of-range or fractional brightness is rejected with
  `{"ok":false,"error":"out of range","min":0,"max":100}` and the lamp keeps its
  state,
* a duplicate of the state the output already holds is answered
  `{"ok":true,"applied":false,...}` without touching the hardware, so a
  retransmitted command (QoS 1, an HA retry) can never re-energize anything.

An accepted command is applied through `lamp_control_apply_state()` and answered
with the state the lamp reports afterwards —
`{"ok":true,"on":<bool>,"brightness":<n>,"pwm_duty":<n>}` — so a success answer
is never published before the hardware and is always the value the discovery
templates read back. The integration publishes the answer on
`.../cmd/<name>/res`.

The handler runs on the MQTT event loop, so it never publishes a state document
itself: the answer marks one due and the supervisor's
`ha_application_poll()` emits it, rate limited to
`HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS`, so a command burst becomes one
publication and not a publish storm.

An unknown or over-long command name is `UNHANDLED` (nothing is published), so a
foreign entity's command is never answered with a light response.

## Initial state (D5) and fail-off

* The lamp output stays inactive until the first complete valid command of the
  boot. The module never energizes anything on its own; the posture is the one
  `lamp_control_init()` leaves behind (output off, no barrier latched) and
  nothing is persisted, so a restart always comes up dark.
  `ha_application_has_applied_command()` reports whether a command has reached
  the lamp since init.
* `ha_application_on_disconnected()` always forces the output inactive through
  `lamp_control_force_inactive()`, which also latches the lamp fail-off barrier:
  a lamp that was on never survives a lost session.
* A command that arrives while the barrier is latched (by the disconnect, or by
  another owner) is answered `{"ok":false,"error":"fail-off latched"}` and not
  applied (`LAMP_ERR_BLOCKED_BY_FAIL_OFF`).

## What this component does *not* do

* **No fail-off release.** D8: the only session-driven
  `lamp_control_release_fail_off()` of the HA profile is the `mqtt_cfg` bridge
  (TASK-504B). This module never calls it — not on a connect, not on a command.
  A command refused because the barrier is latched is retried by Home Assistant
  once the bridge has released it.
* **No discovery publication.** The platform entity set is the single source of
  entity documents (TASK-505 must not add a product discovery publisher).
* **No state persistence.** D5 keeps "fail-off until the first valid command"
  after a restart.
* **No secrets.** The module holds no configuration string, no credential and no
  certificate path, so no command can read one, and every answer is a fixed
  literal (no part of a payload is echoed).

## Host tests

```sh
cmake -S tests/ha_application -B build/ha_application
cmake --build build/ha_application --parallel
ctest --test-dir build/ha_application --output-on-failure
```

Four executables share the production sources:

* `ha_application_tests` — the state-document suite at the documented
  serialization bound (exact document bytes, bounds, applied-state source,
  connect/change/periodic publication, rate limiting, disconnect and not-ready
  suppression, D8 release ownership);
* `ha_application_overflow_tests` — the same sources with
  `HA_APPLICATION_STATE_MAX_BYTES=116`, which is how the overflow suppression
  path is reached without corrupting module state;
* `ha_application_command_tests` — the command side (valid, invalid, duplicate,
  oversized and out-of-range commands of both platform commands, the HA
  ordering, the D5 initial state, the disconnect fail-off, the barrier
  precedence, hardware failures, the publish rate limit and secret exclusion);
* `ha_application_conformance_tests` — the TASK-505 contract conformance: the
  published document is evaluated through the platform discovery templates
  (`{{ 'ON' if value_json.light.on else 'OFF' }}`,
  `{{ value_json.light.brightness }}`, scale
  `HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX`) and the platform command payloads are
  driven through the handler; the product publishes no discovery document of
  its own.
