# ha_application — Home Assistant application logic: state document and commands

Product component of the Home Assistant profile (TASK-504 / TASK-504A /
TASK-505).  It is the counterpart of `tb_application` **without** its
desired-state synchronization: Home Assistant has no authoritative remote state,
so nothing here synchronizes, retries or overrides the lamp.  The device owns
the lamp state and owes the platform exactly two things — a truthful **state
document** and an answer to the two commands of the native dimmable light
entity.

## Purpose

Under the Home Assistant profile the platform `hq_homeassistant` integration
owns the single MQTT session, publishes the discovery bundle and reports
`HQ_INTEGRATION_CONNECTION_READY` only after the discovery documents are out.
The integration is deliberately thin: it carries no device policy.  This
component supplies that policy:

1. publish the state document the discovery templates read, from the state the
   lamp **actually applied** — never from a requested value,
2. publish it on connect, on every applied change and periodically while
   connected, rate-limited and suppressed at the source while not ready,
3. answer `set_light` and `set_brightness` with strict payload validation
   (bounded name/payload, exact JSON types, integer brightness inside the
   discovered range, never clamped),
4. apply an accepted command through `lamp_control` and answer with the state
   the lamp reports **afterwards**, so a success answer never precedes the
   hardware,
5. force the output inactive and latch the lamp fail-off barrier on every
   transport loss, and never lift that barrier itself (D8),
6. keep the fail-off initial state of D5: the output stays off until the first
   complete valid command of the boot, and nothing is persisted.

It contains no MQTT code, names no topic, holds no configuration string, no
credential and no certificate path, and publishes no discovery document of its
own (D2: the platform entity set is the single source of entity documents).

## Platform primitives used (with file/line evidence)

The component calls exactly five platform primitives plus the OSAL and the
product `lamp_control`.  Everything it does on the broker boundary goes through
the two-entry operations table, so the implementation is replaceable and the
host suites need no broker.

| Primitive | Where | Used by this component for | Evidence |
| --- | --- | --- | --- |
| `hq_integration_publish_state()` | `platform/hq_platform/src/integrations/hq_integration/include/hq_integration.h:545` (declaration) | the only publication path of a state document; reached through `ha_application_ops_t::publish_state`, never called directly | `ha_application.h:296–301` (table members), `ha_application.c:320` (the call), wired in `main/session_homeassistant.c:238–241` |
| `hq_integration_status()` | `hq_integration.h:579` | every publication re-checks readiness; `HQ_INTEGRATION_CONNECTION_READY` (`hq_integration.h:396`) is the documented "session up *and* discovery published" state | `ha_application.h:300` (table member), `ha_application.c:246–264` (the check), `ha_application.c:295` (the gate) |
| `hq_integration_on_command()` | `hq_integration.h:564` | registers `ha_application_on_command()` as the single command handler of the light entity | `main/session_homeassistant.c:353–354` |
| `hq_integration_command_t` / `hq_integration_command_result_t` | `hq_integration.h:316–338`, `:343–350` | the handler's argument and return types: `name`, `payload_json`, `request_id`; `UNHANDLED` publishes nothing | `ha_application.c:691–695` (signature), `:723–725` (unknown name → `UNHANDLED`) |
| `HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX` | `hq_integration.h:129` (`100`) | the discovered brightness scale — the product range is exactly this, so nothing is scaled or clamped | `ha_application.h:171` (`HA_APPLICATION_LIGHT_BRIGHTNESS_MAX`), `ha_application.c:215–222` (reject an applied value outside it) |
| `lamp_control_get_applied_state()` | `components/lamp_control/include/lamp_control.h:395`, impl `lamp_control.c:602` | the source of every document member; an unreadable lamp is treated as the safe-off record | `ha_application.c:202–235` (`ha_app_capture_locked`), `:568–579` (`ha_app_read_applied`) |
| `lamp_control_apply_state()` | `lamp_control.h:315`, impl `lamp_control.c:471` | the only way a command reaches the hardware; its `LAMP_ERR_BLOCKED_BY_FAIL_OFF` (`lamp_control.h:111`) is the barrier rejection | `ha_application.c:643` (the apply), `:648–657` (the barrier branch) |
| `lamp_control_force_inactive()` | `lamp_control.h:346`, impl `lamp_control.c:519` | the single fail-off entry point: latches the barrier so no later command re-energizes the output | `ha_application.c:336–348` (`ha_app_force_inactive`), called from `:897–921` (`ha_application_on_disconnected`) |
| `lamp_duty_from_brightness()` | `lamp_control.h:220`, impl `lamp_control.c:215` | the applied `pwm_duty` member (and the `pwm_duty` of a command answer), in `LAMP_DUTY_SCALE` units | `ha_application.c:228` (document), `:439` (command answer) |
| `osal_mutex_create/take/give` | `platform/hq_platform/src/core/hq_osal/include/osal_mutex.h` | one module lock; every public operation is thread-safe and the operations table is invoked with the lock **released** | `ha_application.c:825` (create), `:273–334` (publish with the lock released), `:601–689` (apply under the lock) |
| `osal_task_get_time_ms()` | `platform/hq_platform/src/core/hq_osal/include/osal_task.h` | the monotonic clock behind `uptime_ms` and both rate limits; injectable for deterministic host tests | `ha_application.c:151–158` (`ha_app_now_ms`), provider type in `ha_application.h:309` |
| `osal_log_*` | `platform/hq_platform/src/core/hq_osal/include/osal_log.h` | a bounded diagnostic line per failure; no payload, credential or certificate content is ever logged | `ha_application.c:217`, `:314`, `:324`, `:342`, `:654`, `:662`, `:682` |
| `cJSON_Parse` / `cJSON_GetObjectItemCaseSensitive` / `cJSON_Is*` / `cJSON_Delete` | `platform/hq_platform/third_party/cJSON` | the strict command-payload codec: object form, exact member types, no silent coercion | `ha_application.c:738` (parse), `:478–527` (`set_light`), `:534–562` (`set_brightness`), `:741`, `:751`, `:755`, `:780` (the frees) |

Nothing else is linked.  The component never calls `mqtt_app_*`,
`mqtt_config_apply_verified()`, `mqtt_cfg_connect()` or
`lamp_control_release_fail_off()` — see "What this component does *not* do".

## Wire contract per topic

The topics belong to the platform (they are built by `ha_discovery.c`); the
product only decides **what** goes into them.  `<site>` is `default` when the
profile leaves `site_id` empty, and `<id>` is the `integration_id` — here
`klc-kitchen-99`.

| Topic | Direction | Payload this component produces | Where |
| --- | --- | --- | --- |
| `hq/v1/<site>/<id>/state` (built at `platform/hq_platform/src/integrations/hq_homeassistant/ha_discovery.c:358`) | device → broker | the state document, exactly the six members below, in this byte shape: `{"light":{"on":<bool>,"brightness":<0..100>},"state":"online","uptime_ms":<u32>,"pwm_duty":<0..10000>,"connection_state":"online"}` | serialized at `ha_application.c:300–309`, published through `hq_integration_publish_state()` at `:320` |
| `hq/v1/<site>/<id>/availability` (`ha_discovery.c:370`) | **platform only** | `online` on connect, `offline` on clean deinit or through the broker will — the product never publishes here | `ha_integration.c:730`, `:887`, `:477–498`; the product registers no will (D4) |
| `hq/v1/<site>/<id>/cmd/set_light` and `.../cmd/set_brightness` (subscription filter `.../cmd/+`, `ha_discovery.c:394`) | broker → device | the payloads the handler parses: `{"payload":"ON"}` / `{"payload":"OFF"}`, `{"on":true}` / `{"on":false}` and `{"brightness":0..100}` | `ha_application.c:691–790` |
| `hq/v1/<site>/<id>/cmd/<name>/res` (`ha_discovery.c:382`, plus `strcat(...,"/res")` at `ha_integration.c:706`) | device → broker | `{"ok":true,"on":…,"brightness":…,"pwm_duty":…}`, `{"ok":true,"applied":false,…}` for a duplicate, or `{"ok":false,"error":"…"}` (the out-of-range answer also carries `"min":0,"max":100`) | responses written at `ha_application.c:376–473`, published by the integration at `:699–711` (`ha_integration_on_message`) |
| `homeassistant/<component>/<id>/<object_id>/config` (`ha_discovery.c:415`) | **platform only** | the discovery bundle — the product publishes nothing here (D2) | `ha_integration.c:149–180` (`s_entities`), `:409–444` (`publish_discovery`) |

### The state document, member by member

| Member | Type / range | Value this component puts there | Consumed by |
| --- | --- | --- | --- |
| `light.on` | boolean | `lamp_applied_state_t::output_active` — the **electrical** state, so `on` is false whenever the lamp is dark even at brightness > 0 | `light` discovery: `{{ 'ON' if value_json.light.on else 'OFF' }}` |
| `light.brightness` | `0..100` | `lamp_applied_state_t::brightness_percent`, published only after the range check at `ha_application.c:215` (an out-of-contract value suppresses the publish instead of lying) | `light` discovery: `{{ value_json.light.brightness }}`, `brightness_scale = 100` |
| `state` | `"online"` | the literal `HA_APPLICATION_CONNECTION_STATE_ONLINE`; publication is suppressed while not ready, so the document never claims it otherwise | `online` binary sensor: `{{ 'ON' if value_json.state == 'online' else 'OFF' }}` |
| `uptime_ms` | number | the OSAL monotonic clock (injectable) at serialization time | `uptime` sensor: `{{ value_json.uptime_ms }}` |
| `pwm_duty` | `0..10000` | `lamp_duty_from_brightness()` on the applied brightness, `0` when the output is inactive | — (product diagnostic member; no discovery document templates it) |
| `connection_state` | `"online"` | the same literal as `state`, kept for diagnostic parity with the ThingsBoard telemetry record | — (product member) |

The document is serialized into a bounded stack buffer
(`HA_APPLICATION_STATE_MAX_BYTES`, default 192, `ha_application.h:265`); a
serialization overflow **suppresses the publish** and never emits truncated
JSON (`ha_application.c:313–319`).  The two extra top-level members are safe
because Home Assistant only reads what its discovery documents template.

### The RGB light (`CONFIG_KLC_LAMP_TYPE_RGB`)

The session sets `ha_application_config_t::rgb` and
`hq_integration_config_t::rgb_light` together from `CONFIG_KLC_LAMP_TYPE_RGB`
(`main/session_homeassistant.c`), so Home Assistant offers a **colour picker**
exactly when the lamp has three channels; a single-channel build is unchanged
(no colour member, `set_color` unhandled).  The platform describes the colour
with its `rgb_*` discovery keys and reads it from the same state document:

| Part | Wire shape |
| --- | --- |
| state member `light.rgb` | `[red, green, blue]`, each `0..255` — the colour the lamp holds (white `[255,255,255]` before any colour was commanded); the discovery template `{{ value_json.light.rgb \| join(',') }}` renders it |
| command `.../cmd/set_color` | `{"red":0..255,"green":0..255,"blue":0..255}` — integers only; a missing member, a wrong type, a value outside `0..255` or all three channels at 0 is rejected (`"missing payload member"`, `"wrong type"`, `"out of range"` with `"max":255`, `"all channels zero"`) |
| answer on `.../cmd/<name>/res` | the usual applied record plus `"rgb":[r,g,b]` |

Colour and brightness are separate: Home Assistant sends the colour at full
brightness and the brightness on `set_brightness`, so `set_color` changes the
colour only (power and brightness are kept, a dark lamp stays dark until the
`set_light ON` that follows) and every other command keeps the held colour.  The
output of each channel is `brightness × channel / 255`.

### Command handling, per command

The platform's discovery documents declare the two writable surfaces of the
light entity (`state_value_template`, `brightness_command_topic`, `on_command_type`
default), and the adapter normalises the payload into a JSON object before the
handler runs (`normalize_payload()`, `ha_integration.c:585–615`), which is how
Home Assistant's own `ON`/`OFF` reaches this component as `{"payload":"ON"}`.

| Command | Accepted payload | Effect on the lamp | Answer on `.../cmd/<name>/res` |
| --- | --- | --- | --- |
| `set_light` | `{"payload":"ON"}`, `{"payload":"OFF"}` (Home Assistant's own), or `{"on":true}`, `{"on":false}` | power only; the held brightness is kept. An `ON` at brightness 0 restores `CONFIG_KLC_DEFAULT_BRIGHTNESS_PERCENT` (100 when unconfigured), because "on at 0" would be electrically off | `{"ok":true,"on":…,"brightness":…,"pwm_duty":…}` |
| `set_brightness` | `{"brightness":0..100}` — an integer inside the discovered range | the brightness, and `on = brightness > 0` (0 is off) | the same shape, carrying the applied values |
| any duplicate of the state the output already holds | — | the hardware is **not** touched | `{"ok":true,"applied":false,"on":…,…}`, so a QoS-1 retransmission or an HA retry cannot re-energize the lamp |
| a value outside the range (negative, > 100, fractional), a missing member, a wrong JSON type, malformed JSON, an empty payload | — | rejected **before** any hardware action, never clamped; the lamp keeps its state | `{"ok":false,"error":"out of range","min":0,"max":100}`, `"missing payload member"`, `"wrong type"`, `"invalid payload"`, `"payload too large"`, `"hardware failure"` or `"fail-off latched"` |
| a name that is not one of the two, or longer than `HA_APPLICATION_COMMAND_NAME_MAX_LEN` (24) | — | nothing | **nothing** — `HQ_INTEGRATION_COMMAND_UNHANDLED` publishes no response, so a foreign entity's command is never answered with a light response |

The handler runs on the MQTT event loop: it never publishes a state document
itself.  An accepted command marks one due and the supervisor's
`ha_application_poll()` emits it, rate limited to
`HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS` (250 ms,
`ha_application.h:224`), so a burst becomes one publication per interval instead
of one per command (and, on top of that, at most one per
`telemetry_period_ms`).

### Availability is not this component's business

The product registers no broker will and publishes no `online`/`offline`:
`mqtt_app_set_will()` replaces the whole will, so a product will would silently
displace the integration's (D4, `docs/HA_MIGRATION_PLAN.md` §4.3).  The
consequence for the product is only that a **lost session is observed through
`ha_application_on_disconnected()`**, which forces the output off; the platform
owner of `offline` does the rest.  Recorded gap (R7): only the *will* is
retained on the broker — the state and discovery publications go through
`mqtt_app_post_data()` (`platform/hq_platform/src/connectivity/hq_mqtt/mqtt_app.c:1711`),
which has no retain parameter, so a Home Assistant restart can read the entities
as `unknown` until the next publication.  That is a platform item
(`docs/HA_MIGRATION_PLAN.md` §8.2), confirmed on the wire at §7.3a.6.

## Fail-off contract

Every path that is not "a complete valid command was applied" leaves the lamp
off, and nothing the component does can re-energize it behind a latched barrier.

| Situation | Lamp | Evidence |
| --- | --- | --- |
| after `ha_application_init()` (D5) | off — the posture `lamp_control_init()` left behind, nothing persisted | `ha_application.c:811–850`; `ha_application_has_applied_command()` at `:792–808` is the document-level statement of "no command has reached the lamp yet" |
| transport loss | forced inactive **and** the barrier latched, on every disconnect | `ha_application.c:897–921` → `ha_app_force_inactive()` (`:336–348`) → `lamp_control_force_inactive()` (`lamp_control.c:519`, latch at `:533`) |
| command while the barrier is latched | answered `{"ok":false,"error":"fail-off latched"}`, not applied | `ha_application.c:648–657`; the status is `LAMP_ERR_BLOCKED_BY_FAIL_OFF` (`lamp_control.h:111`) |
| invalid / oversized / out-of-range / duplicate command | the lamp state is unchanged; a duplicate is `{"ok":true,"applied":false,…}` without touching the hardware | `ha_application.c:601–689`, `:432–473` |
| hardware failure or unreadable applied state | `{"ok":false,"error":"hardware failure"}`, never a success answer | `ha_application.c:659–667`, `:568–579` |
| an applied brightness outside the discovered range | the publish is suppressed (Home Assistant is never told a value its range cannot express) | `ha_application.c:215–222` |

The barrier is lifted only by the `mqtt_cfg` bridge,
`mqtt_cfg_release_for_external_session()` (`components/mqtt_cfg/mqtt_cfg.c:1263`),
called once from the TLS gate when the integration reports
`HQ_INTEGRATION_CONNECTION_READY` (`main/app_main.c:1132`).  It requires the
exported parameters, a connected transport and a verified `mqtt_config` snapshot
running exactly those parameters; anything less keeps the lamp off.  This
component never calls `lamp_control_release_fail_off()`, and a command cannot do
it either — a refused command is retried by Home Assistant once the session
owner has released the barrier.

## Profile membership

The component belongs to the Home Assistant image only.  `CMakeLists.txt` skips
`idf_component_register()` unless `CONFIG_HQ_INTEGRATION_HOMEASSISTANT` is
selected, so ESP-IDF creates no target for it in the ThingsBoard image and the
component is absent from that build closure.  `main/CMakeLists.txt:79` requires
it from `session_homeassistant.c` only
(`set(KLC_SESSION_REQUIRES hq_homeassistant ha_application)`), so no profile
resolves an unregistered requirement.

The component is the Home Assistant counterpart of `components/tb_application`;
the two are never compiled into the same image.

## Tests

Host suites live in `tests/ha_application` and compile the production sources
against a **recording double** of the integration (`publish_state` records every
document, `status` answers a controllable snapshot), a lamp-control double
(`lamp_control_mock.c`), the platform `mqtt_app` test double — which is what
makes "no source of this project registers a connect callback" checkable — and
Unity/cJSON.  No broker, no certificate and no device is needed:

```sh
cmake -S tests/ha_application -B build/ha_application
cmake --build build/ha_application --parallel
ctest --test-dir build/ha_application --output-on-failure
```

| Executable | Cases | What it covers |
| --- | --- | --- |
| `ha_application_tests` | 21 | the state document at the documented bound: the exact document bytes, the applied-state source of every member, the brightness bounds, the strict range suppression, `uptime_ms` from the injected clock, connect/change/periodic publication, the periodic rate limit and its clamp, overflow suppression, no publication before connect, disconnect and not-READY suppression, a failing publish keeping the cadence bounded, and the proof that the module never releases the fail-off barrier |
| `ha_application_overflow_tests` | 4 | the same sources built with `-DHA_APPLICATION_STATE_MAX_BYTES=116`: a full-width record is suppressed, the suppression is size-based rather than permanent, the cadence survives a suppressed attempt, and the bound is the executable's own |
| `ha_application_command_tests` | 27 | the command side: `set_light` `ON`/`OFF` in both documented payload shapes, brightness kept across off/on, full-scale RGB channel application, the documented brightness range, rejection of out-of-range / fractional / missing / wrong-type / malformed / oversized payloads and of unknown or over-long command names with the lamp unchanged, the duplicate rule, Home Assistant's `brightness`-then-`on` ordering, the D5 dark start, the disconnect fail-off, the barrier precedence (including a barrier latched by another owner), hardware failure, the poll-deferred and rate-limited publication, no publication for a rejected command or while disconnected, secret/echo exclusion, and the answer carrying only applied values |
| `ha_application_conformance_tests` | 6 | the TASK-505 / D2 conformance: the platform contract constants, the published document evaluated **through the platform discovery templates** (`{{ 'ON' if value_json.light.on else 'OFF' }}`, `{{ value_json.light.brightness }}`, scale 100), the proof that the product publishes no discovery document of its own, the platform command payloads accepted through the handler, an above-scale brightness rejected with the range, and a command answer confirming exactly what the templates will read |
| `ha_broker_integration_tests` | 4 | the TASK-510 product path over a **real** mTLS broker: the real `mqtt_cfg_get_integration_params()` export, `hq_integration_init()`, the real `hq_homeassistant` integration, the real Mongoose transport and the real `lamp_control` — a verified session plus the D8 release on `HQ_INTEGRATION_CONNECTION_READY`, the release refused when the parameters were never exported, `set_brightness`/`set_light` applied and answered on `.../cmd/<name>/res` with the resulting `.../state` document observed by a second verified mTLS subscriber, and no product publication while the session is down.  Needs `HQ_HA_IT_CERT_DIR` (plus optional `HQ_HA_IT_BROKER_URL`); without operator material or without a reachable broker it exits **77**, which ctest reports as *Skipped* (and `scripts/ci/host_matrix.sh` lists as *NOT RUN*), never as a pass |

Totals: 62 cases across five executables, all five registered with ctest in the
`tests/ha_application` project, which `scripts/ci/host_matrix.sh` discovers from
the tree and runs in CI.

What these suites deliberately do **not** cover: a real broker certificate set,
the discovery documents and the last-will behaviour (the platform suites own
them — `tests/hq_homeassistant/*_broker_test.c`), the radio-level Wi-Fi and
provisioning flow, and anything needing the physical board.  The on-device
acceptance runs are the manual stages recorded in
`docs/HA_MIGRATION_PLAN.md` §7 and are never an automated gate.

The suites also build in RGB mode; that mode is what caught the TASK-513
deviation — every host suite initialises a **single-channel** lamp, so the
channel bug was invisible here and only appeared on the RGB board
(`docs/HA_MIGRATION_PLAN.md` §7.2a.2, fixed by
`HA_APPLICATION_RGB_CHANNEL_LEVEL` and the
`test_commands_apply_full_scale_channels()` regression test).

## What this component does *not* do

* **No fail-off release.**  D8: the only session-driven
  `lamp_control_release_fail_off()` of the HA profile is the `mqtt_cfg` bridge
  (TASK-504B).  This module never calls it — not on a connect, not on a
  command, not on a reconnect.
* **No discovery publication.**  The platform entity set is the single source of
  entity documents (D2, TASK-505); the product publishes none, and the
  conformance suite asserts it.
* **No state persistence.**  D5 keeps "fail-off until the first valid command"
  after a restart.
* **No transport.**  No MQTT connection, no topic literal, no
  `mqtt_config_apply_verified()`, no `skip_verify` knob.  The integration owns
  the session; this component only produces documents and answers.
* **No secrets.**  The module holds no configuration string, credential or
  certificate path, so no command can read one and no answer can echo one —
  every rejection carries a fixed reason literal
  (`ha_application.c:361–364`), and `test_command_path_never_echoes_input_or_secrets`
  pins that.

## Integration

```c
#include "ha_application.h"

static const ha_application_ops_t k_ops = {
    .publish_state = hq_integration_publish_state,
    .status        = hq_integration_status,
};

/* profile session, once the integration was initialized with the exported
 * mqtt_cfg parameters: */
const ha_application_config_t cfg = {
    .ops = &k_ops,
    .telemetry_period_ms = 0,   /* 0 = CONFIG_KLC_TELEMETRY_PERIOD_MS */
    .now_ms = NULL,             /* NULL = the OSAL monotonic clock */
};
ha_application_init(&cfg);
hq_integration_on_command(ha_application_on_command, NULL);

/* on HQ_INTEGRATION_CONNECTION_READY: */
ha_application_on_connected();

/* application loop: */
ha_application_poll();

/* on a lost session: */
ha_application_on_disconnected();

/* teardown: */
ha_application_deinit();
```

`main/session_homeassistant.c` is exactly this wiring (`:238–241` the ops table,
`:327` `hq_integration_init()`, `:341–342` `ha_application_init()`, `:353–354`
the handler registration, `:269`/`:278` the connect and disconnect edges, `:451`
the poll, `:482`/`:487` the teardown).
