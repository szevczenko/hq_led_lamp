# hq_led_lamp — Home Assistant migration: design and adopted decisions (TASK-500)

Status: **design, executed evidence and closed decisions**. Sections 1–6 and 8–9
are the TASK-500 design and decision record; §7 holds the manual HIL acceptance
criteria and the operation records of TASK-512–TASK-515; §10 is the TASK-516
closeout summary (every stage and every gate with its run/not-run status, and
the deferrals that remain open); §11 is the TASK-517 record of the executed
ThingsBoard disposition (D1 closed as **retain** on 2026-12-12). This document
is the design counterpart of the task list `hq_led_lamp-tasks.md`
(TASK-500–TASK-517). TASK-500 changed no product file: its only tracked change
was this document.

Scope of the evidence in this file is the **product** side. The platform
contracts (verified TLS composition, broker last will, dimmable light entity)
are not repeated here; they are recorded in
[`platform/hq_platform/docs/adr/0002-ha-product-enablement.md`](../platform/hq_platform/docs/adr/0002-ha-product-enablement.md)
("Gap evidence" G1/G2/G3, "Decisions" P1–P4, "Instruction for `hq_led_lamp`").
Only product-side findings, the mapping of every ThingsBoard dependency to its
Home Assistant counterpart, the decisions and the risk register are recorded
here.

## 1. Revisions inspected

| Item | Value | How it was read |
| --- | --- | --- |
| Parent repository HEAD | `359dc4beb258f43ce6de02b74e6a36801e7bb456` (`359dc4b`, branch `feature/ha_integration`) | `git rev-parse HEAD` |
| Recorded submodule gitlink | `0ac5328b02ff3ea0811a3b683c3668e54a5aba73` | `git submodule status` |
| Checked-out submodule revision | `0ac5328b02ff3ea0811a3b683c3668e54a5aba73` (branch `main`, clean) | `git -C platform/hq_platform rev-parse HEAD` |
| Platform closeout revision the gitlink descends from | `1f9cdc7` — `git merge-base --is-ancestor 1f9cdc7 0ac5328` succeeds; the range is 2 commits (`f23ed50`, `0ac5328`) | `git -C platform/hq_platform log --oneline 1f9cdc7..HEAD` |
| What those 2 commits change | documentation only: `README.md`, `docs/adr/0002-ha-product-enablement.md`, `docs/adr/README.md` | `git -C platform/hq_platform diff --name-status 1f9cdc7 0ac5328` |

Consequence: the platform changes this product depends on (ADR 0002 G1/G2/G3,
closed by TASK-029–TASK-033) are present in the pinned gitlink. **No re-pin is
needed for TASK-502**; the gitlink `0ac5328` is the evidence revision below and
is cited as `0ac5328:<path>:<line>`.

Every line number in this document is valid at `0ac5328` (the checked-out
submodule) and at the product HEAD `359dc4b`.

### Pre-existing repository inconsistency found during this audit

`README.md:130–131` still claims `platform/hq_platform` is pinned to
`0726ba98255f27fa8146f57c6af58526cf85ea6e` while the gitlink is `0ac5328`.
`python3 scripts/ci/check_migration_gates.py` therefore fails its first gate on
the unmodified tree:

```
FAIL: README pin equals the gitlink (0ac5328b02ff)
  README: 0726ba98255f27fa8146f57c6af58526cf85ea6e
  gitlink: 0ac5328b02ff3ea0811a3b683c3668e54a5aba73
== 1 failure(s)
```

This is **not** fixed by TASK-500 (DoD: only this document changes). It is
recorded as an input of TASK-516 (documentation pass), which must update the
pin line together with the profile documentation. *Closed by TASK-511
(§7.8.1): the pin line now names `0ac5328b02ff3ea0811a3b683c3668e54a5aba73`,
so the gate is green and the CI host job does not start red.* TASK-516 (§10)
verified the closing state: gate 1 passes on the delivered documentation and
`README.md` describes both profiles.

## 2. ThingsBoard dependency inventory reachable from `main/app_main.c`

`main/app_main.c` includes `tb_client.h` (`:159`), `tb_application.h` (`:158`),
`tb_provisioning.h` (`:160`), `ota_manager.h` (`:156`) and
`ota_boot_confirm.h` (`:155`); `main/CMakeLists.txt:53–58` lists
`hq_thingsboard tb_application tb_provisioning ota_manager` in REQUIRES, so the
whole ThingsBoard closure is part of the current product image.

### 2.1 ThingsBoard symbols and state in `app_main.c`

| Dependency | Location (`main/app_main.c`) | What it does today |
| --- | --- | --- |
| `tb_client_t *s_tb_client` | `:165` | the one ThingsBoard session handle |
| `s_tb_connected_pending` | `:166` | connect event deferred to the supervisor (`:173–181`) |
| `s_tb_needs_provisioning` | `:167`, set `:987`, `:1049` | "bootstrap enrollment still owed" mode |
| `s_provisioning_config` | `:168` | `tb_provisioning_load()` output (device name, provision key/secret) |
| `s_auth_reject_count`, `s_reprovision_*` | `:169–171`, `:1041–1049` | credential-rejection counter and re-provisioning backoff |
| `thingsboard_on_connected` | `:173–181` | defers `tb_application_on_connected()` to the supervisor |
| `thingsboard_on_disconnected` | `:183–193` | `ota_manager_on_disconnected()` + `tb_application_on_disconnected()` |
| `thingsboard_on_connect_failure` | `:195–204` | clears the pending flag, notifies `tb_application` |
| `service_thingsboard_connection` | `:206–222` | runs the deferred `tb_application_on_connected()` / `ota_manager_on_connected()` |
| `thingsboard_rssi` | `:362–365` | RSSI supplier for the telemetry record |
| `initialize_thingsboard_client` | `:876–921` | builds `tb_client_config_t` from the applied broker URL and the identity, then `tb_client_init()` + `tb_application_init()` |
| `destroy_thingsboard_session` | `:923–936` | `tb_application_deinit()` + `tb_client_disconnect()` + `tb_client_deinit()` |
| `create_thingsboard_session` | `:938–959` | `mqtt_cfg_load_and_apply()` then `initialize_thingsboard_client()` |
| `load_configuration` | `:969–998` | product documents -> identity -> **bootstrap `tb_provisioning_load()` fallback** -> session creation |
| `connect_verified_tls` | `:1020–1107` | identity gate, `mqtt_cfg_connect()` (the fail-off release), auth-reject re-provisioning, `tb_provisioning_enroll()` |
| `init_ota_boot_confirm` | `:290–305`, called `:1450` | OSAL boot-confirmation init (integration-neutral) |
| `init_ota_manager` | `:307–327`, called `:1465` | `ota_manager_init()` with the `CONFIG_KLC_OTA_*` policy |
| `ota_on_event` / `ota_on_indicator` / `ota_restart` | `:228–267` | OTA lifecycle -> `app_state`, progress blink (releases the barrier itself at `:260`), restart |
| supervisor gate `APP_STATE_PROVISIONING` | `:1269–1282` | bookkeeping only; the platform Wi-Fi fallback controller owns the portal |
| supervisor gate `APP_STATE_TLS` | `:1284–1300` | `connect_verified_tls()` -> `TLS_CONNECTED` / `TLS_FAILED` |
| supervisor gate `APP_STATE_SYNC` | `:1302–1314` | `tb_application_poll()` + `tb_application_is_synchronized()` -> `SYNC_COMPLETE`, then `ota_manager_request_check()` |
| supervisor gate `APP_STATE_ONLINE` | `:1316–1337` | `ota_boot_confirm_poll()`, `tb_application_poll()`, `take_firmware_hint()`, `ota_manager_poll()`, Wi-Fi loss detection |
| supervisor gate `APP_STATE_OTA` | `:1381–1392` | `tb_application_poll()` (RPC/attributes keep running during the update) + `ota_manager_poll()` |

The table is the audit snapshot of the pre-refactor file (line numbers refer to
the revision TASK-500 audited). TASK-503 moved every client, callback, OTA and
application-layer symbol below into `main/session_thingsboard.c` behind
`main/session.h` (`session_load()`, `session_connect()`, `session_enroll()`,
`session_poll()`, `session_app_poll()`, `session_is_synchronized()`,
`session_set_output_suspended()`, `session_take_firmware_hint()`,
`session_deinit()`), and TASK-503A moved the bootstrap `tb_provisioning_load()`
fallback into `session_bootstrap_from_document()` /
`session_bootstrap_document_status_name()`. `main/app_main.c` therefore no
longer includes `tb_client.h`, `tb_application.h` or `tb_provisioning.h`; it
keeps the supervisor, the state machine and the gate order, and the auth-reject
/ re-provisioning bookkeeping of the TLS gate.

The SYNC state and its events exist in the product only because the profile
enables the platform gate: `components/app_state/include/app_state.h:44` and
`:62–63` alias `HQ_APP_STATE_SYNC` / `HQ_APP_EVENT_SYNC_*` unconditionally,
while the platform declares them under `#if HQ_APP_GATE_SYNC_ENABLED`
(`0ac5328:src/core/hq_app_services/include/hq_app_state.h:361–363`,
`:399–403`). With `HQ_APP_GATE_SYNC` off those aliases have no referent, so the
HA profile must gate them too (a product source change, not a submodule
change) — TASK-502/503A.

### 2.2 Product components behind those symbols

| Component | Platform primitives it calls | Location |
| --- | --- | --- |
| `components/tb_application` | `tb_attributes_*`, `tb_rpc_*`, `tb_state_sync_*`, `tb_telemetry_*`, `tb_client_*` | `tb_application.c:70–74` |
| `components/tb_provisioning` | `tb_enrollment_enroll()` (bootstrap claim/enrollment) | `tb_provisioning.c:9`, `:197–212` |
| `components/ota_manager` | `tb_ota_manager_*` (download/apply lifecycle) | `ota_manager.c:8`, `:63`, `:78–98` |
| `components/ota_manager` (`ota_boot_confirm.c`) | `osal_ota_init()` / `osal_ota_needs_confirmation()` / `osal_ota_confirm_running_image()` — **no ThingsBoard dependency** | `ota_boot_confirm.c:10–12` |
| `components/mqtt_cfg` | `mqtt_config_apply_verified()` (`:979`), `mqtt_config_invalidate_verified()` (`:794`, `:822`, `:882`, `:924`), `mqtt_config_get_verified_server_url()` (`:1025`, `:1131`), `mqtt_app_set_safety_callbacks()` (`:1165`), `mqtt_app_init()` / `mqtt_app_deinit()` (`:1168`, `:1126`, `:1141`, `:1152`, `:1231`) | `components/mqtt_cfg/mqtt_cfg.c` |

### 2.3 Mapping to the HA profile: counterpart or explicit gap

| # | ThingsBoard dependency | HA-profile counterpart | State |
| --- | --- | --- | --- |
| 1 | `tb_client` session (connect/publish/subscribe) | `hq_integration_init()` / `_status()` / `_publish_state()` / `_on_command()` / `_deinit()` own the single MQTT session (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:759–879`, `:881–911`) | **covered** (TASK-506) |
| 2 | `tb_application` desired-state synchronization (`tb_state_sync`, shared attributes `power`/`brightness` authoritative) | **none** — Home Assistant has no desired-state synchronization; the platform HA profile disables the gate (`0ac5328:defconfig/smart_home_ha.defconfig:74`, `0ac5328:Kconfig:136–144`) | **gap** -> decision **D5** |
| 3 | `tb_application` server-side RPC control (`setPower`, `setBrightness`, `setState`, `getState`, `setColor`) | one command handler on `hq_integration_on_command()` receiving `set_light` / `set_brightness`, answering on `.../cmd/<name>/res` (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:629–714`) | **covered** by TASK-504A (§2.3b) |
| 4 | `tb_application` telemetry record (`power`, `brightness`, `pwm_duty`, `connection_state`, `hardware`, `uptime_ms`) | `hq_integration_publish_state()` with the platform document `{"light":{"on":...,"brightness":...},"uptime_ms":...,"state":...}` plus the product members `pwm_duty` / `connection_state` (`0ac5328:src/integrations/hq_integration/include/hq_integration.h:421–477`) | **covered** by TASK-504 |
| 5 | `tb_application_take_firmware_hint()` (`fw_*` shared attributes) | **none** — no Home Assistant equivalent | **gap**, part of **D3** |
| 6 | `tb_provisioning` bootstrap enrollment + `/config/provisioning.json` | **none** — HA devices authenticate with an mTLS client certificate installed by the provisioning channel | **gap** -> **D6** (TASK-508) |
| 7 | `device_identity` (`/config/identity.json`, TB access token) feeding `tb_client_config_t` | the HA profile identifies the device by `integration_id` from the schema-2 `device.json` (`components/app_config/include/app_config.h:255–267`) and by its client certificate; the token record is not used | **gap** (intentional: the certificate replaces the token) |
| 8 | auth-rejection re-provisioning loop (`:1041–1049`, `CONFIG_KLC_AUTH_REJECT_REPROVISION_THRESHOLD`) | **none** — a rejected certificate/CA is a configuration error; the device stays fail-off and parks SAFE_OFF | **gap**, accepted (risk R5) |
| 9 | `ota_manager` / platform `tb_ota_manager` | `CONFIG_HQ_OTA_HTTP` exists in the platform but has no caller (`0ac5328:docs/adr/0002-ha-product-enablement.md:560–583`); `tb_ota_manager` needs a ThingsBoard session | **gap** -> **D3** = (c) defer, manual serial OTA |
| 10 | `ota_boot_confirm` (OSAL boot confirmation, L5) | unchanged — `osal_ota_*` is integration-neutral (`components/ota_manager/include/ota_boot_confirm.h:5–27`) | **retained** in every profile |
| 11 | SYNC gate (`CONFIG_HQ_APP_GATE_SYNC`) | disappears with the integration choice: the symbol `depends on HQ_THINGSBOARD` (`0ac5328:Kconfig:136–144`), so the HA profile has no SYNC state or event at all | **removed by the profile**, wired in TASK-506A |
| 12 | TLS gate | kept, but readiness becomes `hq_integration_status()` -> `HQ_INTEGRATION_CONNECTION_READY` after the discovery documents were published (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:974–983`) instead of `mqtt_cfg_connect()` returning `MQTT_CFG_OK` | **kept**, redefined in TASK-506A |
| 13 | PROVISIONING gate (Wi-Fi portal) | unchanged — the platform Wi-Fi fallback controller plus `components/wifi_provisioning_manager`; not ThingsBoard | **retained** (no change) |
| 14 | fail-off release inside `mqtt_cfg_connect()` (`components/mqtt_cfg/mqtt_cfg.c:1206`) | the platform integration owns the session, so the release must come from a bridge that observes the verified session | **gap** -> **D8** / TASK-504B |
| 15 | `tb_application`'s own `lamp_control_release_fail_off()` (`components/tb_application/tb_application.c:383`) | must **not** exist in `ha_application`: the only HA release is the D8 bridge | **gap**, constraint on TASK-504A/506A |

Nothing else in `main/app_main.c` is ThingsBoard-specific: `mongoose_process`,
`network_manager`, `wifi_provisioning_manager`, `lamp_fs`, `app_config`,
`factory_reset`, `app_state` and `lamp_control` are integration-neutral and are
kept unchanged. TASK-503/503A only move the ThingsBoard glue behind
`main/session.h`.

### 2.3a `components/ha_application` as implemented (TASK-504)

Row 4 above is closed by `components/ha_application`, which publishes the
platform state document and nothing else. Its shape, bound and triggers:

| Item | Value | Where |
| --- | --- | --- |
| Document | `{"light":{"on":<bool>,"brightness":<0..100>},"state":"online","uptime_ms":<u32>,"pwm_duty":<0..10000>,"connection_state":"online"}` — the four members the discovery templates read plus the two product members | `ha_application.c`, `ha_application.h` |
| Source of every member | the applied lamp state (`lamp_control_get_applied_state()`), the duty conversion and the monotonic clock — never a requested value | `ha_app_capture_locked()` |
| Serialization bound | `HA_APPLICATION_STATE_MAX_BYTES` (192); an overflow suppresses the publish, no truncated JSON | same |
| Triggers | connect, applied change, periodic (`CONFIG_KLC_TELEMETRY_PERIOD_MS`, reused; the host build falls back to 30 s) | `ha_application_on_connected()`, `_on_state_applied()`, `_poll()` |
| Suppression | module connect glue **and** `hq_integration_status() == HQ_INTEGRATION_CONNECTION_READY`; nothing queued or retried while down | `ha_app_publish_document()` |
| Integration access | a two-entry function-pointer table (`publish_state`, `status`) supplied at init, so the host test uses a double and the component never opens a transport | `ha_application_ops_t` |
| Profile membership | `CMakeLists.txt` skips `idf_component_register()` unless `CONFIG_HQ_INTEGRATION_HOMEASSISTANT`, so the ThingsBoard image has no target for it | `components/ha_application/CMakeLists.txt` |
| Fail-off (TASK-504) | `lamp_control_release_fail_off()` is never called (row 15; D8 belongs to TASK-504B); TASK-504A adds the D5 disconnect fail-off, see §2.3b | asserted by `tests/ha_application` |

Implementation status and the one open gap:

* **Done and verified (host):** `tests/ha_application` configures, builds and
  passes (`ha_application_tests`, `ha_application_overflow_tests`), and the
  project is part of the CI host matrix.
* **Done and verified (build closure):** the ThingsBoard-profile ESP32 build
  passes and `build/project_description.json` lists `tb_application` but not
  `ha_application`; the component CMakeLists registers itself for
  `CONFIG_HQ_INTEGRATION_HOMEASSISTANT=y` and does not for the ThingsBoard
  selection (both checked directly), and the component source compiles for
  `xtensa-esp32-elf` with the ESP32 toolchain and the product include paths.
* **Open gap, not closed by TASK-504 — the HA-profile ESP32 build cannot be
  run yet.** `idf.py -DHQ_PROFILE=homeassistant build` stops at
  `device_identity`'s `REQUIRES hq_thingsboard` (then `ota_manager`,
  `tb_provisioning`, `main`'s unconditional `REQUIRES`), which is the gap
  already recorded in `CMakeLists.txt:102–108` and in the profile defconfig for
  TASK-503A/506. TASK-504 does not reach into that closure (DoD: no change to
  `tb_application`, `app_main.c` behavior or the submodule), so the
  HA-profile image remains buildable only after TASK-506 selects the
  per-profile `main/CMakeLists.txt` requirements. The component itself adds no
  new requirement to the ThingsBoard image and none outside the HA profile.

### 2.3b The command side and the initial-state policy (TASK-504A)

Row 3 above (the `tb_application` RPC control surface) is closed by the command
handler of the same component; the D5 initial-state policy is implemented there
as well. The product implements row 3 as one handler of the platform entity set,
so the platform discovery bundle stays the single source of entity documents
(row 15 / D2):

| Item | Value | Where |
| --- | --- | --- |
| Handler | `ha_application_on_command()`, registered by the session with `hq_integration_on_command()`; unknown/over-long names are `UNHANDLED` (nothing published) | `ha_application.c` |
| Commands | `set_light` (`{"payload":"ON"\|"OFF"}` or `{"on":true\|false}`) and `set_brightness` (`{"brightness":0..100}`) | same |
| Bounds | name `HA_APPLICATION_COMMAND_NAME_MAX_LEN` (24), payload `HA_APPLICATION_COMMAND_PAYLOAD_MAX_BYTES` (256) — checked before parsing | same |
| Validation | payload must be a JSON object; exact JSON types; integer brightness inside the discovered range; never clamped or truncated | `ha_app_parse_light()`, `ha_app_parse_brightness()` |
| Apply | `lamp_control_apply_state()`; a success answer is built from the state the lamp reports afterwards | `ha_app_apply_command()` |
| Answer | accepted `{"ok":true,"on":…,"brightness":…,"pwm_duty":…}`; duplicate `{"ok":true,"applied":false,…}`; rejected `{"ok":false,"error":"<fixed reason>"}` (+ `min`/`max` for the range) — published by the adapter on `.../cmd/<name>/res` | `ha_app_respond_*()` |
| Rate limit | the handler publishes nothing: it marks a document due and `ha_application_poll()` emits it at most once per `HA_APPLICATION_COMMAND_PUBLISH_MIN_INTERVAL_MS` (250 ms) | `ha_application_poll()` |
| D5 initial state | the module never energizes on its own, nothing is persisted, and `ha_application_has_applied_command()` reports whether a command has reached the lamp; `ha_application_on_disconnected()` forces the output inactive with `lamp_control_force_inactive()` | `ha_application_init()`, `_on_disconnected()`, `_has_applied_command()` |
| Fail-off barrier | honoured, never bypassed: a command while it is latched is answered `{"ok":false,"error":"fail-off latched"}` and not applied (`LAMP_ERR_BLOCKED_BY_FAIL_OFF`); the module still never calls `lamp_control_release_fail_off()` (D8) | `ha_app_apply_command()` |
| Secret exclusion | the module holds no configuration string, credential or certificate path; every reason is a fixed literal and no input is echoed | whole file, asserted by `tests/ha_application` |

Implementation status for TASK-504A / TASK-505:

* **Done and verified (host):** `tests/ha_application` runs four executables —
  the state-document suite, the overflow variant, `ha_application_command_tests`
  (valid, invalid, duplicate, oversized and out-of-range commands, the HA
  ordering, the D5 initial state, the disconnect fail-off, the barrier
  precedence, hardware failures, the publish rate limit, secret exclusion) and
  `ha_application_conformance_tests` (the TASK-505 conformance: the published
  document evaluated through the platform discovery templates and the platform
  command payloads driven through the handler, with no product discovery
  document).
* **Done and verified (build closure):** the ThingsBoard-profile ESP32 build
  passes; `ha_application` stays out of its closure; the component source
  compiles for `xtensa-esp32-elf` with the ESP32 toolchain and the product
  include paths (including the new `json` private requirement).
* **The HA-profile ESP32 build gap is unchanged** (§2.3a): configuring
  `-DHQ_PROFILE=homeassistant` still stops at `device_identity`'s
  `REQUIRES hq_thingsboard` / `main`'s unconditional `REQUIRES`, which is
  TASK-506's scope and reproduced identically at `f187b5b`.

### 2.4 The fail-off barrier as it stands (the D8 starting point)

The barrier itself is product-owned and integration-neutral:
`lamp_control_force_inactive()` latches it
(`components/lamp_control/lamp_control.c:520–538`, latch at `:533`), every
`lamp_control_apply_state()` is then rejected with
`LAMP_ERR_BLOCKED_BY_FAIL_OFF` (`:485–496`), and
`lamp_control_release_fail_off()` is the only re-enable transition
(`:540–551`). A fresh `lamp_control_init()` also clears it (`:358–361`).

There are four release call sites in the product today, in two distinct
classes:

* **session-coupled** — released because a broker session became usable
  (rows 1 and 2). These are the sites D8 replaces or excludes from the HA
  profile. Row 2's call site is *not deleted* (D1 closed as retain, §5.1/§11);
  it simply is not compiled into the HA image, because `tb_application` is
  required only under `CONFIG_HQ_INTEGRATION_THINGSBOARD`.
* **operator-coupled** — released because an on-device operator action owns
  the output for the duration of its own indicator routine (rows 3 and 4).
  These are *not* broker sessions and survive the profile switch unchanged.

| # | Call site | Context | HA-profile fate |
| --- | --- | --- | --- |
| 1 | `components/mqtt_cfg/mqtt_cfg.c:1206` | inside `mqtt_cfg_connect()`, after the verified session is up | **must not run** — `mqtt_cfg_connect()` is never called (D8); replaced by the TASK-504B release |
| 2 | `components/tb_application/tb_application.c:383` | before applying a synchronized desired state | **not in the HA image** — the component is retained in the tree as the ThingsBoard-profile layer (D1 closed as retain, §5.1/§11) but `main/CMakeLists.txt` requires it only under `CONFIG_HQ_INTEGRATION_THINGSBOARD`, so the HA profile compiles neither the component nor this release. The HA profile's only session-driven release is the TASK-504B bridge (D8); D5 replaces the "synchronized state" premise with fail-off until the first valid command |
| 3 | `main/app_main.c:260` | `ota_on_indicator()`, the OTA progress blink | retained as-is (the OTA owner owns the output) |
| 4 | `main/app_main.c:380` | `factory_reset_blink()`, the confirmation blink inside `factory_reset_erase()` (`main/app_main.c:419–433`), compiled in by default via `CONFIG_KLC_FACTORY_RESET_ENABLE=y` (`sdkconfig.defaults:59`); reachable when the reset button is held through `poll_factory_reset()` (`main/app_main.c:464–472`, polled from `supervise_network_gate()` at `:680` and from `supervise_iteration()` at `:1123`), i.e. while the machine is parked in a gate or `SAFE_OFF` | **retained** — the physical factory-reset indicator is an operator-owned output exactly like row 3; it must stay available in the HA profile because it is the last-resort recovery signal. TASK-504B/506A must review that it is *not* removed and must not treat it as a session release, and TASK-509 keeps the reset path functional with the HA documents. TASK-514 exercises it (criterion 514.8) so the D8 release is not mistaken for the only release |

Note that row 4 runs *before* `lamp_control_force_inactive()` in
`factory_reset_erase()` (`main/app_main.c:422–423`), so the blink is
deliberately allowed to light an otherwise fail-off lamp; it is not evidence of
a broker session and must never be reused as one.

Consequently, after TASK-504B/506A the TASK-504B bridge is the single
**session-driven** release path of the HA profile — the only release that can
make the lamp reachable from Home Assistant — while the two operator-coupled
indicator paths (rows 3 and 4) remain. That split is why D8 is a recorded
decision and not an implementation detail: it fixes which of the session-coupled
calls the HA profile keeps (none) and where the replacement lives.

## 3. Broker and certificate configuration on the product side

### 3.1 What `components/mqtt_cfg` owns today (and keeps for the HA profile)

1. **Load** — `mqtt_cfg_load()` reads `/config/mqtt.json` with a bounded read
   (`MQTT_CFG_MAX_FILE_BYTES` = 2048,
   `components/mqtt_cfg/include/mqtt_cfg.h:92`) through the OSAL and parses it
   strictly: the key set is fixed
   (`components/mqtt_cfg/mqtt_cfg.c:523–527`), the whole input must be consumed
   and NUL escapes are rejected (`:840–852`), and parsing goes into a temporary
   so a rejected document never overwrites the last known-good configuration
   (`:854–870`).
2. **Validate** — `mqtt_cfg_validate_fields()` (`:707–775`) enforces schema
   version 1 (`:714–717`), a DNS-shaped hostname that is never an IP literal
   (`:718–721`), the port range (`:725–728`), `tls_mode == "mqtts"` only
   (`parse: :625–629`), a mandatory CA path under `/cert` (`:749–755`) and, for
   `auth_mode: "mtls"`, both client paths under `/cert` (`:757–773`).
   `skip_verify` is accepted only as `false`; `true` is
   `MQTT_CFG_ERR_SKIP_VERIFY` (`:631–643`). The `/cert` rule is
   `mqtt_cfg_path_under_cert()` (`:365–394`): bounded terminator, the `/cert/`
   prefix, a non-empty remainder, no `..`.
3. **Apply** — `mqtt_cfg_apply()` (`:896–997`) builds
   `mqtts://<hostname>:<port>` (`MQTT_CFG_ADDRESS_FMT` at `:44`, formatted at
   `:953–959`) and hands the three certificate paths to
   `mqtt_config_apply_verified()` (`:962–979`); every rejection forces the lamp
   inactive through `mqtt_cfg_fail_off()` (`:170–180`).
4. **Connect** — `mqtt_cfg_connect()` (`:1104–1267`) requires the applied latch
   (`:1120–1140`), tears down a foreign session (`:1152`), installs its safety
   callbacks (`:1165`), starts `mqtt_app_init()` (`:1168`) and releases the lamp
   fail-off barrier **only** in the success branch while holding the module lock
   (`:1206`).

The product therefore already holds exactly the material the platform
integration needs: an `mqtts://` endpoint plus `ca_path`, `client_cert_path` and
`client_key_path`, all expressed as logical `/cert/...` store paths
(`mqtt_cfg.h:35–42`).

### 3.2 How the HA profile passes them to the platform

The pinned integration validates the configuration and owns the session
(`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:759–879`):

* endpoint form: `mqtt://` or `mqtts://` only (`endpoint_is_supported()`,
  `:272–276`);
* endpoint/TLS matrix (`transport_config_is_valid()`, `:306–331`): TLS material
  on a plaintext endpoint is rejected, `mqtts://` without a CA is rejected, a
  half-specified client identity is rejected;
* the configuration is copied into owned buffers (`:787–811`) and the three
  topic names are built (`:815–830`);
* `configure_transport()` (`:342–394`) routes an `mqtts://` endpoint through
  `mqtt_config_apply_verified()`: address, `client_id` = `integration_id`,
  `username` = `integration_id` (`:369`), `password` = `credential`, `ca_path`
  (`:371`) and the optional `client_cert_path` / `client_key_path` (`:372–377`,
  `NULL` when blank). The plaintext branch invalidates any verified snapshot
  first (`:353–367`), so a stale fail-closed gate can never block the session;
* the availability will is registered **before** `mqtt_app_init()` (`:863`,
  `:869`);
* `hq_integration_deinit()` publishes `offline`, flushes it for
  `HA_OFFLINE_FLUSH_MS` = 100 ms (`:92`), clears the will, stops the transport
  and invalidates the verified snapshot (`:881–911`).

On the platform side, `mqtt_config_apply_verified()`
(`0ac5328:src/connectivity/hq_mqtt/mqtt_config.c:662–757`) is what makes the
session *verified*: it turns TLS on, clears `SKIP_VERIFY` (`:703–704`), requires
a `/cert/`-rooted CA (`verified_cert_path()`, `:596–600`), resolves the PEM
material and registers the configuration-owner reconnect gate (`:752`), so
`mqtt_config_verified_is_current()` (`:759–788`) re-validates every reconnect
against the applied snapshot. That contract is recorded in ADR 0002 (P1, "Closed
by TASK-033") and is not repeated here.

Product consequence — the design input for TASK-504B and TASK-506:

> In the HA profile the product never calls `mqtt_cfg_apply()`,
> `mqtt_cfg_load_and_apply()` or `mqtt_cfg_connect()`. It **loads and
> validates** `/config/mqtt.json` with the existing validators and exports the
> endpoint plus the three `/cert` paths; `hq_integration_init()` applies the
> verified transport itself and rejects every unverified combination.
> `mqtt_cfg_connect()` stays the ThingsBoard-profile path only (decision
> **D8**).

The export is `mqtt_cfg_get_integration_params()` and the release is
`mqtt_cfg_release_for_external_session()`. Both were added by **TASK-504B**
(§3.3a); the HA profile's own call site is TASK-506A.

### 3.3 What the HA profile must *not* do

Verified against the pinned sources, these are the ways a product can break the
platform composition, and none of them may appear in `main/`:

| Prohibited action | Why (platform evidence) |
| --- | --- |
| calling `mqtt_config_apply_verified()` itself | the adapter is the single owner of the snapshot; a second apply is the rejected "external transport owner" composition (`0ac5328:docs/adr/0002-ha-product-enablement.md:286–297`, `0ac5328:README.md:494–498`) |
| calling `mqtt_config_set_*()` after init | a mutated value fails `verified_config_gate()` and the reconnect is refused with `MQTT_CONNECT_FAILURE_REASON_CONFIG_REJECTED` (`0ac5328:src/connectivity/hq_mqtt/mqtt_config.c:656–660`, `:752`) |
| registering a broker last will | `mqtt_app_set_will()` replaces the whole will, so the integration's availability will would be lost (`0ac5328:src/connectivity/hq_mqtt/include/mqtt_app.h:208–232`) |
| calling `mqtt_app_init()` / `mqtt_app_deinit()` | the second transport owner; `mqtt_cfg_connect()` does exactly this (`components/mqtt_cfg/mqtt_cfg.c:1152`, `:1168`) and is excluded by D8 |
| calling `mqtt_app_set_safety_callbacks()` | the safety-observer slot belongs to the platform safety owner (`0ac5328:src/connectivity/hq_mqtt/include/mqtt_app.h:145–165`) |
| publishing its own discovery documents | duplicate entity set for the same node id (decision **D2**) |
| registering the command handler before init | `hq_integration_on_command()` returns `HQ_INTEGRATION_ERR_NOT_INITIALIZED` (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:940–945`); and `HQ_INTEGRATION_ERR_TRANSPORT` there only means "retried on the next call", never an error |

### 3.3a The fail-off bridge as implemented (TASK-504B)

`components/mqtt_cfg` gained the two D8 entry points, and both leave the
transport, the `mqtt_config` snapshot and `mqtt_cfg_connect()` untouched:

| Item | Value | Where |
| --- | --- | --- |
| Export | `mqtt_cfg_get_integration_params()` reuses the exact `mqtt_cfg_load()` pipeline (`mqtt_cfg_load_document()`: bounded read, strict v1 member set, all validators) and reports `endpoint` = `mqtts://<hostname>:<port>`, `ca_path`, `client_cert_path`, `client_key_path` as bounded strings; it never applies anything and never returns key material | `components/mqtt_cfg/mqtt_cfg.c`, `mqtt_cfg.h` |
| Export record | a validated export is recorded for this boot; a rejected export clears it, forces the output inactive and returns the same status `mqtt_cfg_load()` returns for that document | same |
| Release | `mqtt_cfg_release_for_external_session()` calls `lamp_control_release_fail_off()` only when the export is current, `mqtt_app_is_connected()` is true, and the applied snapshot is verified **for exactly the exported parameters** (SSL on, skip-verify off, file-path CA under `/cert`, address/paths byte-equal); otherwise `MQTT_CFG_ERR_NOT_APPLIED` and the lamp stays off | same |
| Local gate untouched | the export does not set the verified-apply latch, so `mqtt_cfg_connect()` still refuses to start the transport without a local apply; a local apply/load/validate drops the export | same |
| Callback coexistence | the bridge registers **no** observer; `mqtt_cfg_connect()` keeps `mqtt_app_set_safety_callbacks()`, which the platform defines as additive (invoked *in addition to* the client callbacks, legal before `mqtt_app_init()`), so neither path can clear or inherit the other's slot | `0ac5328:src/connectivity/hq_mqtt/include/mqtt_app.h:145–165` |
| Order safety | safe before and after `hq_integration_init()`: before it, precondition 2 fails; after it, the integration's `mqtt_config_apply_verified()` is what preconditions 2 and 3 observe. Documented order: export → integrate → release | `components/mqtt_cfg/README.md` |
| Platform change required | **none** — the pinned gitlink already provides the verified apply, the additive safety observers and the snapshot query | `platform/hq_platform` unchanged (`0ac5328`) |
| Verification | `tests/mqtt_cfg` (58 tests, real `mqtt_config` codec + mqtt_app/lamp doubles): export values and endpoint identity, the same rejections as `mqtt_cfg_load()`, every refusal precondition, the single release, idempotency, a failed release, re-release after a session loss, and that `mqtt_cfg_connect()` is unchanged | `tests/mqtt_cfg/mqtt_cfg_test.c` |

## 4. Platform HA wire contract (product view)

The topics, the discovery documents and the availability semantics belong to the
pinned platform; the product only publishes state and answers commands. The
platform record is ADR 0002 (G2/G3, P2/P3); this section is the product-facing
view the implementation tasks must satisfy.

### 4.1 Topics under `hq/v1/<site>/<id>/...`

| Purpose | Topic | Where it is built |
| --- | --- | --- |
| retained state document | `hq/v1/<site>/<id>/state` | `0ac5328:src/integrations/hq_homeassistant/ha_discovery.c:351–360`; contract `0ac5328:contracts/mqtt.asyncapi.yaml:89–102` |
| availability (`online` / `offline`) | `hq/v1/<site>/<id>/availability` | `ha_discovery.c:363–372`; contract `mqtt.asyncapi.yaml:55–70` |
| command subscription filter | `hq/v1/<site>/<id>/cmd/+` | `ha_discovery.c:387–396` |
| command result | `hq/v1/<site>/<id>/cmd/<name>/res` | `ha_integration.c:699–709` (`strcat(result_topic, "/res")` at `:706`); contract `mqtt.asyncapi.yaml:141–156` |
| discovery document per entity | `homeassistant/<component>/<id>/<object_id>/config` | `0ac5328:src/integrations/hq_homeassistant/include/ha_discovery.h:75`; `ha_discovery.c:398–418` |

`<site>` defaults to `default` when `site_id` is empty (`ha_discovery.c:29`,
`:77`), and `<id>` is the `integration_id` of `hq_integration_config_t`, which is
also the MQTT client id and the discovery node id
(`0ac5328:src/integrations/hq_integration/include/hq_integration.h:183–190`).

### 4.2 Discovery and the native dimmable light

The integration publishes one discovery document per entity of the platform
entity set after every connect and before it reports READY
(`publish_discovery()`, `ha_integration.c:409–442`, called from
`ha_integration_on_connect()` at `:726`; READY follows at `:974–983`). The set is
`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:149–180`:

| Entity | Component | Reads (template) | Commands |
| --- | --- | --- | --- |
| `light` | `light` (dimmable) | `{{ 'ON' if value_json.light.on else 'OFF' }}`; brightness `{{ value_json.light.brightness }}`; `brightness_scale` = `HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX` | `set_light`, `set_brightness` |
| `uptime` | `sensor` | `{{ value_json.uptime_ms }}` (ms, `measurement`) | — |
| `online` | `binary_sensor` | `{{ 'ON' if value_json.state == 'online' else 'OFF' }}` (`connectivity`) | — |

The light is a **single dimmable entity**, not a switch plus a separate
brightness control: `state_value_template` and `brightness_value_template` read
the same state document, both commands stay on the `cmd/<name>` namespace, and
`on_command_type` is left at Home Assistant's default (`last`) so a brightness
change is published before the on command
(`0ac5328:src/integrations/hq_homeassistant/include/ha_discovery.h:171–190`,
`:390–402`). The product must therefore publish exactly `light.on` and
`light.brightness`; publishing its own discovery documents would duplicate the
platform entity (decision **D2**).

Product state document — the members the templates read plus the product's own
diagnostics:

```json
{
  "light": { "on": true, "brightness": 42 },
  "state": "online",
  "uptime_ms": 1234,
  "pwm_duty": 4200,
  "connection_state": "online"
}
```

`light.brightness` is `0..HQ_INTEGRATION_LIGHT_BRIGHTNESS_MAX`
(`0ac5328:src/integrations/hq_integration/include/hq_integration.h:129`), which
matches the product range `LAMP_BRIGHTNESS_MIN..LAMP_BRIGHTNESS_MAX`
(`0..100`, `components/lamp_control/include/lamp_control.h:119–122`) exactly, so
no scaling is needed in either direction; `pwm_duty` keeps the product's
`LAMP_DUTY_SCALE` units (`0..10000`, `lamp_control.h:128–134`).

Reference implementation: `0ac5328:examples/smart_home_ha/smart_home_ha.c` —
`smart_home_publish_state()` (`:263–290`) builds the document and
`smart_home_on_command()` (`:381–470`) answers `set_light` (Home Assistant's
`ON`/`OFF` and `{"on":true}`; brightness restored when switching on at 0) and
`set_brightness` (0 = off, out of range rejected, never clamped). The example
README documents the same table (`0ac5328:examples/smart_home_ha/README.md:151–202`)
and passes the three `/cert` values at `:673–675`.

### 4.3 Availability: birth message, clean shutdown and last will

| Event | Producer | Payload | Evidence |
| --- | --- | --- | --- |
| session comes up (and on every reconnect) | the integration, birth message | `online`, QoS 1 | `ha_integration.c:730` |
| clean `hq_integration_deinit()` | the integration, before the MQTT DISCONNECT | `offline`, QoS 1 | `ha_integration.c:883–896` |
| session ends without a DISCONNECT (power cut, panic, RF loss) | **the broker**, through the registered will | `offline`, **retained**, QoS 1 | `register_availability_will()`, `ha_integration.c:477–498`; applied to the CONNECT at `0ac5328:src/connectivity/hq_mqtt/backends/mongoose/mqtt_backend_mongoose.c:311–319` |

The will is a CONNECT property and consumer-owned state outside `mqtt_config`, so
it cannot influence the verified-TLS snapshot
(`0ac5328:src/connectivity/hq_mqtt/include/mqtt_app.h:98–241`). The product
registers no will of its own: `mqtt_app_set_will()` replaces the whole will, so a
product will would silently displace the integration's
(`mqtt_app.h:208–232`).

### 4.4 Product-side finding: only the availability will is actually retained

The contract marks the availability, meta, state and screen channels as retained
(`0ac5328:contracts/mqtt.asyncapi.yaml:67`, `:84`, `:99` — `x-hq-retained: true`)
and `0ac5328:docs/CONTRACTS.md:260–264` says the birth and shutdown availability
messages are retained too. **The transport does not do that on the wire.** Every
publication of the integration goes through `mqtt_app_post_data()`
(discovery `ha_integration.c:431`, availability `:456`, state `:929`, command
result `:708`), and:

* the queued command carries type, topic, message and QoS only — `mqtt_cmd_t`
  has no retain member (`0ac5328:src/connectivity/hq_mqtt/mqtt_app.c:59–64`);
* `mqtt_app_post_data()` therefore cannot express retain (`mqtt_app.c:1711–1737`);
* the publish path passes QoS only (`handle_cmd_publish()`, `mqtt_app.c:990–1015`)
  and the backend `memset`s its options and sets `qos`, `topic`, `version` and
  `message`, leaving `opts.retain` at `false`
  (`mqtt_backend_mongoose.c:356–373`; the field exists at
  `0ac5328:src/connectivity/hq_mongoose/mongoose.h:4017`);
* the only retain bit in the MQTT component is `mqtt_will.retain`
  (`mqtt_app.c:166–172`, applied at `:774`).

The platform broker tests match the implementation: retained-replay assertions
exist only for the availability **will**
(`0ac5328:tests/hq_homeassistant/ha_will_broker_test.c:575–585`,
`0ac5328:tests/hq_homeassistant/ha_mtls_broker_test.c:902–955`,
`0ac5328:tests/mqtt/mqtt_safety_gate_test.c:939–940`), while the discovery/state
comments assume retention without asserting the bit
(`0ac5328:tests/hq_homeassistant/ha_broker_test.c:79`,
`0ac5328:tests/hq_homeassistant/ha_mtls_broker_test.c:750–753`).

Product impact (risk **R7**, not fixed here): after a Home Assistant restart, or
for any subscriber that connects between two publications, the device state and
its discovery documents are unknown until the device reconnects and republishes.
The safety-relevant direction is unaffected — `offline` is retained by the broker
will. Fixing retention needs a retain parameter on the platform publish path,
i.e. a new platform task; a product-side workaround (its own MQTT client) is
excluded by D8. TASK-514 must record the observed behaviour rather than assume
retention.

### 4.5 Commands

* Subscription filter `hq/v1/<site>/<id>/cmd/+`, QoS 1, established from the
  application context and never from the transport callback
  (`update_command_subscription()`, `ha_integration.c:516–546`).
* The command name is derived from the topic and bounded by
  `HQ_INTEGRATION_COMMAND_NAME_MAX_LEN` (`ha_integration.c:629–700`).
* The payload is copied into a bounded buffer (`HA_COMMAND_PAYLOAD_MAX_BYTES` =
  512, `:56`, `:554–573`) and normalised: a JSON object is passed through, a raw
  value is wrapped as `{"payload":"ON"}` (`normalize_payload()`, `:585–625`) —
  which is how Home Assistant's own `ON`/`OFF` reaches the handler.
* The handler's answer is published on `.../cmd/<name>/res` with QoS 1
  (`:698–712`); `HQ_INTEGRATION_COMMAND_UNHANDLED` publishes nothing (`:686–688`).
* The handler runs on the transport thread: it must not block and must not call
  back into the integration (`hq_integration.h:352–372`), so `ha_application`
  defers the state publication to the supervisor — the same rule the
  `smart_home_ha` example follows (`smart_home_ha.c:410–414`).

### 4.6 Gate sequence of the HA profile

Derived from the platform profile, not from product code:

| Gate | HA profile | Evidence |
| --- | --- | --- |
| FILESYSTEM → CONFIGURATION | unchanged | `components/lamp_fs`, `components/app_config` |
| NETWORK → (PROVISIONING) | unchanged | `components/network_manager`, `components/wifi_provisioning_manager` |
| TLS | waits for `HQ_INTEGRATION_CONNECTION_READY`, i.e. session up **and** discovery published | `0ac5328:src/integrations/hq_homeassistant/ha_integration.c:974–983`; the example does the same at `0ac5328:examples/smart_home_ha/smart_home_ha.c:762–772` |
| SYNC | **does not exist**: `HQ_APP_GATE_SYNC` depends on `HQ_THINGSBOARD` | `0ac5328:Kconfig:136–144`, `0ac5328:defconfig/smart_home_ha.defconfig:74` |
| ONLINE | OTA boot confirmation, then periodic state publication | `osal_ota` + TASK-504 |

The HA-profile boot sequence is therefore
`FILESYSTEM → CONFIGURATION → NETWORK → (PROVISIONING) → TLS → ONLINE`
(TASK-506A), one state shorter than the ThingsBoard sequence.

### 4.6a The supervisor as implemented (TASK-506A)

`main/app_main.c` now carries both profile halves behind one set of build
guards; the ThingsBoard statements are unchanged, so that profile's gate order,
log text and release path are untouched.

| Item | Value | Where |
| --- | --- | --- |
| Profile macros | `KLC_PROFILE_THINGSBOARD` / `KLC_PROFILE_HOMEASSISTANT` from the integration choice; `KLC_HAS_SYNC_GATE` requires **both** the ThingsBoard profile **and** `CONFIG_HQ_APP_GATE_SYNC`, and a configuration that pairs the HA profile with the gate is a compile error (the supervisor would have no SYNC arm to run it) | `main/app_main.c` |
| SYNC gate | compiled out of the HA profile: the machine goes `TLS → ONLINE` through the platform's own `app_next_after_tls()` resolution, so there is no state to skip | `main/app_main.c`, `hq_app_state.c` |
| TLS gate | unchanged in shape: `connect_verified_tls()` still drives the connect and delivers TLS_CONNECTED / TLS_FAILED. The session waits for `HQ_INTEGRATION_CONNECTION_READY` (session up **and** discovery published) in the HA profile | `main/app_main.c`, `main/session_homeassistant.c` |
| READY-triggered release | `release_fail_off_for_ready_session()` calls `mqtt_cfg_release_for_external_session()` **once**, after the READY observation and **before** TLS_CONNECTED → ONLINE. A refusal forces the output inactive and fails the gate (TLS_FAILED → SAFE_OFF + bounded retry) | `main/app_main.c` |
| Disconnect fail-off | the ONLINE arm forces the output inactive and delivers DISCONNECTED (owner MQTT) as soon as `session_status() != SESSION_STATUS_READY`; a command cannot re-energize the lamp because the fail-off re-latched the barrier. The reconnect is the integration's, and the bounded retry re-runs the gates — including a fresh release | `main/app_main.c` |
| OTA boot confirmation | unchanged: `init_ota_boot_confirm()` at boot, `ota_boot_confirm_poll()` in the ONLINE arm only, `osal_ota` owns the handshake in both profiles (TASK-414) | `main/app_main.c`, `components/ota_manager` |
| `mqtt_cfg_connect()` | still never called in the HA profile (D8); the supervisor's only HA release is the bridge | `main/app_main.c` |
| Operator-coupled releases | the OTA indicator and the factory-reset blink stay as they were (plan §2.4 rows 3 and 4) — they are not session releases | `main/app_main.c` |
| Verification | `tests/app_state/supervisor_tests` compiles the **shipped** `main/app_main.c` (with the HA gate configuration stub) against production `app_state`, `lamp_control` and `ota_boot_confirm`, and asserts: the HA gate order with no SYNC entry, the release ordered after the connect and before ONLINE, no early or repeated release, the lamp unenergizable in every pre-READY path, the disconnect fail-off and the re-gate, and the OTA confirmation strictly after ONLINE | `tests/app_state/supervisor_test.c` |

ESP32 build evidence for this sub-task: both profiles build
(`idf.py build` and `idf.py -DHQ_PROFILE=homeassistant build`); the HA image
contains `ha_application` and `hq_homeassistant` but no `tb_application`, and
its binary carries the two HA log format strings and **no** SYNC log string.
The flash + monitor walk of the boot sequence is the MANUAL HIL stage
(TASK-512); it was **not run** in that task (TASK-506A had no board attached).
It has since been run on the target: §7.1a records the executed
`FILESYSTEM → CONFIGURATION → NETWORK → TLS → ONLINE` walk with the verified
mTLS connect, no SYNC state and no `Backtrace:`.

### 4.6b The OTA path of the HA profile (TASK-507, D3 = (c))

D3 is adopted as **(c) defer** (`§5.3`), so the HA profile has **no on-device
update trigger**: there is no OTA download/apply lifecycle in this image and
every firmware change is a manual serial flash. That is a deliberate scope
decision with a named risk (R2), not an oversight — this section is its
product-side record.

**What the HA image contains, and what it does not.** Two different things are
called "OTA" in this tree and only the second one is platform-neutral:

| Part | Owner | HA profile | Evidence |
| --- | --- | --- | --- |
| Download/apply lifecycle (check for an update, stream it into the inactive slot, restart) | `tb_ota_manager` (platform) behind `components/ota_manager/ota_manager.c` | **absent** — the component's ThingsBoard half is only compiled when `CONFIG_HQ_INTEGRATION_THINGSBOARD` is set, and `tb_ota_manager` is a `hq_thingsboard` component that the HA defconfig disables | `components/ota_manager/CMakeLists.txt`, `defconfig/kitchen_led_controller_ha.defconfig`; verified in the build closure below |
| Boot confirmation + rollback (L5) | `osal_ota` through `components/ota_manager/ota_boot_confirm.c` | **present, unchanged** — it is integration-neutral and compiled in every profile | `components/ota_manager/CMakeLists.txt`, `main/app_main.c` |

`CONFIG_HQ_OTA_HTTP` (the platform HTTP transport that would make option (a)
possible) stays **off** in `defconfig/kitchen_led_controller_ha.defconfig`, so
`hq_ota_http` is not part of the closure. Enabling it without wiring a
download/apply lifecycle would add an unused transport, which is exactly the
state D3 defers; moving to (a) is a **new platform task** (`§8.2`), not a
profile tweak.

**Build-closure evidence (HA profile, generated artefacts, not just source).**

| Check | Generated evidence |
| --- | --- |
| No `tb_ota_manager` in the image | `build/project_description.json` → `build_components` lists `ota_manager` and **not** `tb_ota_manager` (nor `tb_application`, `tb_provisioning`, `hq_thingsboard`) |
| The HTTP OTA transport stays out | `build/config/hq_config.cmake` → `set(CONFIG_HQ_OTA_HTTP "OFF")` |
| Rollback stays armed | `build/config/sdkconfig.h` → `#define CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 1`, sourced from `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` in `sdkconfig.defaults` |
| The confirmation owner is unchanged | `main/app_main.c` calls `init_ota_boot_confirm()` once at boot and `ota_boot_confirm_poll()` only in the `APP_STATE_ONLINE` arm; `components/ota_manager/ota_boot_confirm.c` is the only caller of `osal_ota_confirm_running_image()` (gate 4 of `scripts/ci/check_migration_gates.py`) — identical to TASK-414 |

**Manual OTA procedure (the D3 (c) path).** The full operator procedure,
including the backup/restore steps, is `README.md` §"Firmware updates under the
Home Assistant profile". The invariant it relies on is:

1. `idf.py flash` writes the application to the **first** application slot
   (`build/app-flash_args` → `0x20000`, i.e. `ota_0`) and also writes
   `ota_data_initial.bin`, so the bootloader re-selects `ota_0` and marks it
   `VALID` (`Set actual ota_seq=1 in otadata[0]`, then
   `state=VALID` on the next boot). The freshly written slot is therefore
   *not* in `PENDING_VERIFY` and the bootloader will not roll it back.
2. Only a slot activated by a set-boot-partition write (what
   `osal_ota_finish(apply)` and `tests/ota/hil_boot_confirm.py stage` do) boots
   `PENDING_VERIFY`. In the HA profile that state can therefore only come from
   the HIL helper — there is no product code that reaches it.
3. In **both** cases the running image is confirmed **only** from the ONLINE
   state: `init_ota_boot_confirm()` merely reads the slot state, and
   `ota_boot_confirm_poll()` (ONLINE arm) is the single confirmation path. An
   HA image whose broker document or certificate is stale never reaches ONLINE
   (the TLS gate fails), so it stays unconfirmed — and if it was booted in
   `PENDING_VERIFY` the bootloader reverts to the previous slot on the next
   reset.

**On-device evidence recorded by TASK-507** (`/dev/ttyUSB1`, ESP32-WROOM-32D,
`c0:49:ef:e8:24:b8`; broker `home-assistance.local:8883` rejects the device's
current stale certificate with `CONNACK ack=5`, which is exactly the R3
lock-out and makes this profile *unable* to reach ONLINE):

| Step | Command | Observed |
| --- | --- | --- |
| Manual serial flash of the HA image, then the configured monitor check | `idf.py -DHQ_PROFILE=homeassistant fullclean && ... build`, `idf.py flash -p /dev/ttyUSB1`, 1 min `idf.py monitor` | boot reaches `tls --tls-failed(mqtt)--> safe-off` then `safe-off --retry-due(timer)--> tls`; **no** `Backtrace:` (`MONITOR_CHECK_EXIT=0`) |
| A new image (version `0.1.2`) activated as the next boot slot, i.e. the one path that produces `PENDING_VERIFY` | `python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 --image /tmp/klc_ha_0.1.2.bin` | `[osal_ota] Running OTA image pending verification` + `[ota_boot] Running OTA image pending confirmation; confirming only after online`; **no** ONLINE, **no** confirmation |
| Next reset | `idf.py -p /dev/ttyUSB1 monitor` | `Firmware: ... version=0.1.1 partition=ota_0` + `[ota_boot] Running OTA image already confirmed` — the bootloader rolled back to the previous slot |
| Shipped checker over both captures | `python3 tests/ota/hil_boot_confirm.py check --expect rollback --log ... --log ... --version 0.1.2 --previous 0.1.1` | `== 0 failure(s)` (pending verify, never ONLINE, never confirmed, rolled back, no backtrace) |

That is the D3 (c) invariant proven end to end on the target: the HA profile
confirms **only** after ONLINE, and an image that cannot get online is rolled
back rather than left running unconfirmed.

**Risks of the chosen option** (`§6` R2 is the summary; the details matter):

* **No field recovery path.** A device in the field that misbehaves cannot be
  updated or fixed without physical serial access. Mitigation: the manual
  procedure in `README.md`, and the factory reset (TASK-509) as the in-band
  recovery that does exist.
* **The update is an in-place write to one fixed slot.** `idf.py flash` always
  writes `ota_0`; if the write is interrupted the device is left with a corrupt
  `ota_0` (and possibly a zeroed `otadata`). It is recoverable only by
  re-flashing over serial — there is no A/B safety here, unlike the (a) path.
  Mitigation: back up both slots before flashing (TASK-512/TASK-509).
* **`ota_data_initial.bin` resets `otadata`.** A full `idf.py flash` also
  writes the initial OTA-data image, which re-points the boot selection at
  `ota_0` and makes the image there `VALID`; a previously confirmed `ota_1`
  image is thereby de-selected. That is why the procedure is "flash, then
  verify the version line", never "flash and assume".
* **The HIL staging helper is not an update mechanism.** It writes a slot and
  `otadata` directly over esptool without any signature or version check, so it
  must never be used as a production update path; it exists to exercise L5.
* **Divergence from the ThingsBoard profile.** The TB image ships a working
  OTA lifecycle, the HA image does not. An operator moving a device between
  profiles must know that the HA image has no `ota_manager` (`§6` R5 covers the
  document side of the same move).

**A defect this task found and fixed while validating the above.** The first
HA-profile boot after flashing crashed with `***ERROR*** A stack overflow in
task Tmr Svc` and rebooted, which made the configured monitor check fail
(`Backtrace:` present). Cause: the platform MQTT client queues its commands
from its FreeRTOS software-timer callbacks, and `mqtt_queue_cmd()`
(`0ac5328:src/connectivity/hq_mqtt/mqtt_app.c:719`) builds an `mqtt_cmd_t` as a
stack local — a 256 B topic plus a `CONFIG_MQTT_APP_MESSAGE_MAX_LEN` (1536 B)
payload, ~1.8 KiB — on a timer task whose ESP-IDF default stack is 2048 B. The
ThingsBoard profile never faults because its failing TLS gate destroys the
session (and with it the timers) before the next reconnect timer fires, while
in the HA profile the integration owns the reconnect timer and keeps it armed
across failures. The product fix is `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH=4096`
in `sdkconfig.defaults` (~2 KiB headroom over the command frame), which took
the boot from a boot-loop to a clean `safe-off` park with the bounded retry
and no `Backtrace:`. The proper fix belongs to the platform (queue from the
transport thread, or shrink `mqtt_cmd_t`) and is recorded as a platform task in
`§8.2`; the submodule is unchanged.

## 5. Decisions

Decision date for every adopted default below: **2026-12-11** (the date this
document was written, TASK-500). D1, D3, D5, D6, D7 and D8 are product
decisions adopted at the default proposal of the task list; D2 and D4 are not
choices — they describe the implemented platform contracts and are recorded as
such.

**D1 is closed** (§5.1): TASK-517 executed the adopted value on **2026-12-12**
as "retain both profiles". Every other decision keeps the value recorded below;
D3 (c) and D5 are implemented, D6/D7 are implemented, D2/D4 are the platform
contracts. The paragraphs below are the original adoption text, unchanged except
where a decision has since been executed.

> **The owner may override an adopted default before its dependent task
> starts.** The value below is what TASK-500 copies into this file; the project
> owner may change it by editing this section (and the matching entry in the
> task list) **before** the first task that depends on it begins. After that
> task has run, changing an adopted value reopens that task rather than silently
> changing its scope. No decision blocks TASK-502.

### 5.1 D1 — ThingsBoard future: **closed as retain (2026-12-12, TASK-517)**

| Field | Value |
| --- | --- |
| Decision | **adopted default until TASK-517**: keep the ThingsBoard glue as a second compile-time product profile (dual-profile build) and decide removal only after the HA HIL stages pass |
| Alternative | remove `tb_application` / `tb_provisioning` / `tb_ota_manager` once HA is verified |
| Adopted value | **keep both profiles** (`defconfig/kitchen_led_controller.defconfig` stays the default build; the HA profile is added by TASK-502); removal is re-decided in TASK-517. `tb_ota_manager` is platform-side (`hq_thingsboard`) and is not a product removal candidate in either branch |
| Date | 2026-12-11 (adopted default) / **2026-12-12 (D1 closed)** |
| Depends on | TASK-502 (profile), TASK-515 (rollback drill provides the evidence), TASK-517 (executes the outcome) |
| Consequence for this design | every ThingsBoard component stays in the tree, so references to it in this document stay valid; `tests/tb_application` and the ThingsBoard scripts stay in the host matrix (TASK-511) |

**Disposition executed by TASK-517: retain.** The HA HIL stages that D1 gated
on are accepted (§10.1: TASK-512 pass, TASK-513 pass after a product fix,
TASK-514 pass after a product fix, TASK-515 pass with a recorded deviation), so
the decision point was reached. No owner override of the adopted default was
recorded in the task list or in this document before TASK-517 started, so the
adopted value stands and the **remove** branch was not executed.

| Disposition field | Value |
| --- | --- |
| D1 action | **retain both profiles** — no product file is deleted |
| Decision date | 2026-12-12 |
| Approver | the **project owner / product owner** — the role the task list names as D1's owner and the only party allowed to override an adopted default. `CODEOWNERS` records that owner as `@szevczenko`. The approval executed here is the standing adopted default of §5.1 ("keep both profiles"); no override was issued, and no separate sign-off exists for the removal branch |
| Executed by | TASK-517 (automatable, host + build gated) |
| State after the task | both profiles build (`bash scripts/ci/profile_builds.sh` → `2 built, 0 failure(s)`), `tests/tb_application` and every ThingsBoard script stay in the tree and in the host matrix, `components/tb_application/README.md` states that the component remains the ThingsBoard-profile application layer and names `components/ha_application` as the HA counterpart |
| Not closed by this decision | §8.4 — the ThingsBoard profile's default configuration does not reach ThingsBoard on this board. Retaining the profile is not a claim that it works as shipped; the defect keeps its own task |
| Removal branch status | **not executed**; §11 records what it would have required and why it was not taken |

### 5.2 D2 — Brightness coverage: **the platform contract, not a choice**

| Field | Value |
| --- | --- |
| Contract | the platform publishes a native dimmable `light` entity using `light.on` / `light.brightness` with `set_light` / `set_brightness` commands (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:149–162`, `0ac5328:src/integrations/hq_integration/include/hq_integration.h:421–465`) |
| Product obligation | implement that contract and publish **no** duplicate discovery entity |
| Evidence that it is implemented platform-side | `0ac5328:docs/adr/0002-ha-product-enablement.md:397–420` (P3, "Closed by TASK-031/032") |
| Consequence | dropping brightness would be an explicit product scope change, not a migration choice. TASK-504 publishes `light.brightness`, TASK-504A answers `set_brightness`, TASK-505 proves the conformance |

### 5.3 D3 — OTA under the HA profile: **adopted default (c) defer**

| Field | Value |
| --- | --- |
| Options | (a) enable the platform `HQ_OTA_HTTP` transport in the HA profile, (b) serial / `idf.py flash` only with a documented manual procedure, (c) defer |
| Adopted value | **(c) defer** — manual OTA, documented; re-decide after HIL |
| Date | 2026-12-11 |
| Invariant in every case | `osal_ota` boot confirmation (L5) is retained: `osal_ota_init()` at boot, confirmation only from the ONLINE state (`components/ota_manager/include/ota_boot_confirm.h:5–27`, `main/app_main.c:1321`, `:1450`), and `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` in all three `sdkconfig.defaults*` (`sdkconfig.defaults:23`, `.esp32s3:24`, `.esp32c6:24`) |
| Depends on | TASK-507 (documents the manual procedure), TASK-515 (rollback drill) |
| Consequence | the HA profile must not link `tb_ota_manager` (TASK-507); if (a) is selected later it is a **new platform task**, not a silent scope extension (`0ac5328:docs/adr/0002-ha-product-enablement.md:572–583`) |
| Implemented (TASK-507) | (c) is executed as adopted: the HA image contains no `tb_ota_manager`, `CONFIG_HQ_OTA_HTTP` stays off, the manual serial procedure is documented in §4.6b and `README.md`, and rollback + confirmation-only-after-ONLINE were verified on the target (§4.6b, "On-device evidence"). TASK-507 also found and fixed a `Tmr Svc` stack overflow that made the HA image boot-loop; see §4.6b and the platform task in §8.2 |

### 5.4 D4 — Availability contract: **the platform contract, not a choice**

| Field | Value |
| --- | --- |
| Contract | the platform registers a retained `offline` broker last will on `hq/v1/<site>/<id>/availability` before the transport starts and publishes `offline` itself on a clean shutdown (`0ac5328:src/integrations/hq_homeassistant/ha_integration.c:477–498`, `:883–896`) |
| Evidence | `0ac5328:docs/adr/0002-ha-product-enablement.md:308–395` (P2, closed by TASK-029/030); on the wire `0ac5328:tests/hq_homeassistant/ha_will_broker_test.c:575–585` |
| Product obligation | register **no** will of its own; the behaviour is still verified on-device by TASK-514 |
| Known limitation | only the will is actually retained on the wire — see §4.4 / risk R7 |

### 5.5 D5 — Initial state after restart: **adopted default (a) fail-off**

| Field | Value |
| --- | --- |
| Options | (a) fail-off until the first valid command (matches the `tb_application` fail-off contract), (b) persist and restore the last applied state |
| Adopted value | **(a) fail-off until the first complete valid command** |
| Date | 2026-12-11 |
| Depends on | TASK-504A (implements it), TASK-514 (verifies it on restart) |
| Rationale | it is the behaviour the product already guarantees everywhere else: `lamp_control_init()` starts inactive (`components/lamp_control/lamp_control.c:350–361`), every failure path latches the barrier (`:520–538`) and `tb_application` refuses to energize before a complete valid state (`components/tb_application/include/tb_application.h:82–90`). Home Assistant has no desired-state push, so (b) would be a new persistence feature with no owner |
| Consequence | after a power cycle the lamp stays off until Home Assistant sends a command; the `state` member reports `online` while `light.on` is `false`, which is what the platform templates render |

### 5.6 D6 — Certificate provisioning channel: **adopted default serial script**

| Field | Value |
| --- | --- |
| Options | serial script, provisioning-portal upload, manufacturing fixture |
| Adopted value | **serial script under `scripts/manufacturing/`** |
| Date | 2026-12-11 |
| Depends on | TASK-508 (creates `scripts/manufacturing/provision_ha_device.py` and the README), TASK-512 (uses it on the device) |
| Consequence | the device certificate, its key and `/config/mqtt.json` are written over the serial channel onto the device storage; `scripts/manufacturing/` is currently empty, so nothing of the sort exists yet. Key custody rules go to `SECURITY.md` (TASK-508) |

### 5.7 D7 — Profile selection mechanism: **adopted default second defconfig**

| Field | Value |
| --- | --- |
| Options | a second defconfig selected by a CMake/cache variable, or replacing the single product profile |
| Adopted value | **a second defconfig plus an explicit selection variable**; the ThingsBoard profile stays the default (D1 closed as retain on 2026-12-12, §5.1 — the default build is unchanged) |
| Date | 2026-12-11 |
| Depends on | TASK-502 (adds `defconfig/kitchen_led_controller_ha.defconfig` and the selection in the root `CMakeLists.txt`), TASK-511 (builds both in CI) |
| Current state | **closed by TASK-511** (§7.8): the root `CMakeLists.txt` resolves `HQ_PROFILE` to one of the two defconfigs, `scripts/ci/profile_builds.sh` builds both in CI and locally, and gates 6–7 of `scripts/ci/check_migration_gates.py` pin both symbol closures and name the mapping (§5.7 originally recorded the single-defconfig state and the pending closure pin, both superseded here) |

### 5.8 D8 — Fail-off release owner under the HA profile: **adopted: add the bridge**

| Field | Value |
| --- | --- |
| Problem | the lamp fail-off barrier is released inside `mqtt_cfg_connect()` (`components/mqtt_cfg/mqtt_cfg.c:1104–1267`, release at `:1206`), which also starts its own `mqtt_app_init()` session (`:1168`). In the HA profile `hq_integration` owns the single session, so `mqtt_cfg_connect()` can never run. Of the four release call sites enumerated in §2.4, the two **session-coupled** ones (this one and `tb_application.c:383`) are replaced or excluded from the HA image, while the two **operator-coupled** indicator paths (`main/app_main.c:260`, `:380`) are retained and are explicitly out of D8's scope. D1 closed as retain (§5.1/§11), so `tb_application.c:383` is not deleted either — it is simply not compiled into the HA image |
| Adopted value | **add a dedicated bridge to `mqtt_cfg`** (TASK-504B): `mqtt_cfg_get_integration_params()` exports the validated endpoint and the three `/cert` paths, and `mqtt_cfg_release_for_external_session()` lifts the barrier only while the exported parameters are current and the transport reports a connected verified session. **Never call `mqtt_cfg_connect()` in the HA profile** |
| Date | 2026-12-11 |
| Depends on | TASK-504B (implements both functions), TASK-506A (calls the release exactly when the integration reports READY) |
| Evidence the bridge is safe | `mqtt_app_set_safety_callbacks()` may be called before `mqtt_app_init()` and while the transport is stopped (`0ac5328:src/connectivity/hq_mqtt/include/mqtt_app.h:145–165`), and the verified snapshot is queryable through `mqtt_config_verified_is_current()` (`components/mqtt_cfg/mqtt_cfg.c:777–780`) |
| Residual risk | the release is a second, independent path next to the integration's own connect event; risk **R4** records the required test coverage (TASK-510) |

### 5.9 Summary

| ID | Subject | Adopted value (2026-12-11) | Kind | Owner task |
| --- | --- | --- | --- | --- |
| D1 | ThingsBoard future | keep both profiles (**closed as retain, 2026-12-12** — §5.1) | adopted default, executed | TASK-502, TASK-517 |
| D2 | Brightness coverage | platform dimmable `light`, no duplicate entity | platform contract | TASK-504, TASK-504A, TASK-505 |
| D3 | OTA under HA | (c) defer; manual serial OTA; `osal_ota` confirmation kept | adopted default | TASK-507 |
| D4 | Availability | platform last will + clean-shutdown `offline` | platform contract | TASK-506A, TASK-514 |
| D5 | Initial state after restart | fail-off until the first valid command | adopted default | TASK-504A |
| D6 | Certificate provisioning | serial script under `scripts/manufacturing/` | adopted default | TASK-508 |
| D7 | Profile selection | second defconfig + explicit selection variable | adopted default | TASK-502, TASK-511 |
| D8 | Fail-off release | `mqtt_cfg` bridge; never `mqtt_cfg_connect()` in HA | adopted | TASK-504B, TASK-506A |

## 6. Risk register

Severity is the product impact if the risk materialises; the mitigation column
names the task that has to close it, not a wish.

| ID | Risk | Severity | Why it is real (evidence) | Mitigation / owner |
| --- | --- | --- | --- | --- |
| **R1** | **No desired-state synchronization.** Home Assistant has no equivalent of the ThingsBoard shared-attribute sync, so a lamp that was on before the restart does not come back on, and an HA-side state does not survive a device restart | Medium | the gate does not exist in the HA profile (`0ac5328:Kconfig:136–144`) and D5 keeps the fail-off default; the product has no state-persistence path for the lamp state | Accepted by **D5**; `ha_application` publishes the real state, so Home Assistant converges on the next command. If desired-state is ever needed it is a product feature (persist and replay), decided separately. TASK-504A/514 |
| **R2** | **OTA under the HA profile.** After flashing the HA profile there is no over-the-air update path: `tb_ota_manager` needs a ThingsBoard session and `hq_ota_http` has no caller | High (recovery path) | `0ac5328:docs/adr/0002-ha-product-enablement.md:560–583`; `CONFIG_HQ_OTA_HTTP` is compiled in but unused | **D3** = (c): a documented manual serial `idf.py flash` (TASK-507, procedure in §4.6b and `README.md`) with `osal_ota` boot confirmation and rollback still armed (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`). The residual risks of that path — no field recovery, in-place single-slot writes, `ota_data_initial.bin` re-selecting `ota_0` — are enumerated in §4.6b. A field fleet would need D3 (a) as a new platform task |
| **R3** | **Certificate provisioning.** A wrong or stale device certificate lock-out: the device fails the mTLS handshake, stays fail-off and parks SAFE_OFF with no in-band recovery | High | the HA profile has no bootstrap enrollment fallback (inventory #6/#8) and no auth-reject re-provisioning loop | **D6**: the serial provisioning script (TASK-508) writes `/cert/*` and `/config/mqtt.json` deterministically, and the factory reset (TASK-509, `main/app_main.c:419–433`) returns the device to provisioning. Recovery is a physical serial re-provision — documented. **TASK-512 exercised the recovery on the target and it worked**: the stale 8883 certificate that had been locking the board out (§7.6) was replaced over serial and the verify-then-reject failure became a verified connect to 8884 and `ONLINE` (§7.1a) |
| **R4** | **Fail-off release path of D8.** A bridge that releases the barrier on the wrong evidence would energize the lamp without a verified session (the exact failure the barrier exists to prevent), or fail to release at all and leave a healthy device dark | High (safety) | the release inside `mqtt_cfg_connect()` is guarded by the applied latch, the verified snapshot and the generation counter (`components/mqtt_cfg/mqtt_cfg.c:1120–1140`, `:1186–1215`); the bridge must reproduce that strength without owning the session. The two retained operator-coupled releases (§2.4 rows 3 and 4) release *without* any session evidence by design — `factory_reset_blink()` even runs immediately before `lamp_control_force_inactive()` — so an implementer must not copy their pattern | TASK-504B implements the three conditions (exported parameters current, `mqtt_app_is_connected()`, verified snapshot current) and returns an error otherwise; TASK-510 asserts release and non-release against a real TLS broker; TASK-514 asserts the lamp never lights without the broker, including during a held factory-reset blink. Any doubt is resolved as "keep the lamp off" |
| **R5** | **Rollback.** Returning to the ThingsBoard profile requires the previous documents (`/config/identity.json`, `/config/provisioning.json`, `mqtt.json` pointing at port 8883) *and* the previous image; a storage migration that overwrote them breaks the rollback | High | the profiles differ in documents, not only in code: the TB profile authenticates with an access token (`components/device_identity/include/device_identity.h:107`) while the HA profile uses mTLS; `mqtt.json` carries the broker port | D1 keeps the ThingsBoard profile buildable, so a same-tree rollback exists (TASK-515, second branch); TASK-509 backs up both OTA slots, the storage partition and the `otadata` sector outside the repository before migrating, documents the restore (§8.3.4/§8.3.7) and **narrows the risk**: the generator rewrites only `/config/mqtt.json` and `tests/ha_migration` proves every other document (including `identity.json`/`provisioning.json`, which it never reads) is byte-identical afterwards. What remains is the operator step of restoring the storage dump *before* rebooting with the ThingsBoard image. TASK-512 records the backups with sizes/hashes (§7.1a) and reproduced the mismatch on the target in the harmless direction: after the storage write and before the flash, the old ThingsBoard image loaded the new HA document and failed TLS rather than falling back (§7.1a, `klc_premig_boot.log`) |
| **R6** | **Unverified-TLS regression.** A careless implementation could reintroduce a plaintext or unverified TLS path (a `mqtt://` endpoint, a second apply, a mutated config) | High (security) | the platform rejects those combinations (`ha_integration.c:306–331`, `mqtt_config.c:662–757`), but the product could still reach them by calling the transport directly | TASK-504B/506 forbid `mqtt_config_apply_verified()`, `mqtt_config_set_*()`, `mqtt_app_init()` and any `skip_verify` knob (§3.3); TASK-510 asserts the product path supplies the validated paths and has no fallback; the `mqtt_cfg` validators (`mqtt_cfg.c:631–643`, `:749–773`) keep rejecting `skip_verify`/non-`/cert` paths |
| **R7** | **State and discovery documents are not retained on the wire** (§4.4). After a Home Assistant restart the entity may stay `unknown` until the next device publication; availability is unaffected | Medium | `mqtt_app_post_data()` cannot express retain and the backend never sets `opts.retain` (`mqtt_app.c:59–64`, `:1711–1737`, `mqtt_backend_mongoose.c:356–373`) | Not fixable in the product (D8 excludes a second client). **TASK-514 confirmed the gap on the wire and widened it**: the `online` availability publish takes the same nap, so only the *will* is retained and a device that is up can still read `offline` to a new subscriber (§7.3a.6). The platform task in §8.2 must therefore cover the availability publish as well as discovery and state; never edit the submodule |
| **R8** | **Provisioning-portal reachability drift.** The HA profile keeps the Wi-Fi portal, but a device that never reaches the broker cannot be re-provisioned in the field without serial access | Medium | the portal only provisions Wi-Fi credentials (`components/wifi_provisioning_manager`), not broker documents or certificates | Accepted with D6; TASK-516 documents it; TASK-508's script is the recovery path |
| **R9** | **Documentation drift.** `README.md` already contradicts the gitlink (§1) and TASK-516 must describe two profiles | Low | `check_migration_gates.py` fails its README-pin gate on the untouched tree | TASK-516 fixes the pin line and documents both profiles; TASK-511 keeps the gate in CI |

## 7. HIL acceptance criteria (TASK-512–TASK-515)

These four stages are **MANUAL**. They need the attached board (`/dev/ttyUSB1`),
a running broker/Home Assistant and the operator-local secrets
(`/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209` for the
certificates, `/home/dima/projects/hq_workspace/ha-token` read into `HQ_HA_TOKEN`
for the API). An automated run must stop and report them as **not run**; they
must never be configured as an automatic per-task test command. No secret may be
printed, copied or committed; backups and logs stay outside the repository.

### 7.1 TASK-512 — backup, flash and boot the HA profile

| # | Acceptance criterion | Evidence to record |
| --- | --- | --- |
| 512.1 | The pre-migration parent HEAD, gitlink and submodule revision are recorded, and the device state is described | the three revisions in the task record |
| 512.2 | Both OTA slots and the storage partition are backed up to an operator-local directory **outside** the repository, with sizes and hashes | backup listing; no dump committed |
| 512.3 | The device is provisioned per D6/TASK-508 with the test certificates and an `mqtt.json` (`auth_mode: "mtls"`, `hostname: home-assistance.local`, `port: 8884`, `skip_verify` absent/false) | provisioning output showing paths/sizes only, never key material |
| 512.4 | The HA-profile build flashes and boots on `/dev/ttyUSB1`; the monitor check (1 min, `/tmp/hq_led_lamp_esp.log`) shows no `Backtrace:` | monitor log excerpt |
| 512.5 | The boot log walks `FILESYSTEM → CONFIGURATION → NETWORK → TLS → ONLINE` against `home-assistance.local:8884`, with no SYNC stage | log excerpt showing the gate transitions |
| 512.6 | The verified mTLS connect is visible, and the OTA boot confirmation fires **after** ONLINE | `[ha] connected to mqtts://...`, the OSAL confirmation marker, both after ONLINE |
| 512.7 | The lamp stays off through the whole boot (D5): no output before the first command | operator observation in the record |

Blocking rule: any gate failure blocks TASK-513 and is reported with the log
excerpt (secrets redacted).

### 7.1a TASK-512 acceptance record — executed on the target (2026-12-12)

This stage **ran** on the attached board; every row of §7.1 passed, so TASK-513
is not blocked. No gate failed, no `Backtrace:` appeared and no key material is
recorded here.

#### Baseline (criterion 512.1)

| Item | Value |
| --- | --- |
| Parent HEAD | `34ab8286870b2e31b9b4bee24ea524b6b38438b7` (TASK-511) |
| Gitlink (`git ls-files -s platform/hq_platform`) | `160000 0ac5328b02ff3ea0811a3b683c3668e54a5aba73` |
| Checked-out submodule revision | `0ac5328b02ff3ea0811a3b683c3668e54a5aba73` |
| Worktrees | `git status --porcelain` empty in the parent **and** in the submodule before the first device write, and empty again at the end of the stage |
| Board | ESP32-D0WD-V3 (revision v3.0), 4 MiB flash, MAC `c0:49:ef:e8:24:b8`, `/dev/ttyUSB1`, esptool v4.14.0, ESP-IDF v5.5.5 |
| Default profile | `HQ_PROFILE` untouched (`thingsboard`) — the HA image is selected per build with `-DHQ_PROFILE=homeassistant` (D7), so the same-tree rollback of TASK-515 stays buildable |

Device state before the migration, read from the backups (§8.3.4), not from a
post-write log:

| Artifact | Pre-migration content |
| --- | --- |
| `ota_0` (the running slot) | version `0.1.1`, built `Dec 12 2026 02:26:28`, **ThingsBoard profile** (`strings` finds `ThingsBoard client initialized`, no HA bridge string) |
| `ota_1` | version `0.1.2`, built `Dec 11 2026 23:43:34`, **HA profile** (`strings` finds `mqtt_cfg: fail-off released for external verified session`, no ThingsBoard string) — the TASK-507 staging image, left in the slot the bootloader never selected |
| `otadata` | `[0] seq=1 state=0x2 (VALID)` selected, CRC valid; `[1]` erased (`seq=0xffffffff`, CRC invalid) |
| `/config/mqtt.json` | the ThingsBoard document: `port=8883`, `auth_mode="runtime"`, `ca_path=/cert/ca.crt`, `client_id=klc-kitchen-99` |
| `/config/device.json` | schema 2, `integration_id="klc-kitchen-99"` (reused unchanged by the migration) |
| `/config/identity.json`, `/config/provisioning.json`, `/config/manufacturing.json` | present, sizes 87 B / 147 B / 65 B, content **not read** (the token and the enrollment secret) |
| `/cert/` | `/cert/ca.crt` only (1935 B) — no client certificate, no key |

#### Backups (criterion 512.2)

Operator-local directory **outside** the repository:
`/home/dima/projects/hq_workspace/backups/klc-20261212T013322Z/` (3.9 MB
total). Nothing of it is tracked: `git status --porcelain` stayed empty.

| File | Bytes | SHA-256 |
| --- | --- | --- |
| `klc_ota_0.bin` (0x20000, 0x1C0000) | 1835008 | `2ec4e80bae705ab636e68bd8ec4a1cfbf7cb15c32d1fa8d0a605b5655b16e858` |
| `klc_ota_1.bin` (0x1E0000, 0x1C0000) | 1835008 | `39af816d79c8ef5d15597eb323251aebbe0cbca1e54381f4b2ccc0e8cc7e12d1` |
| `klc_storage.bin` (0x3A0000, 0x60000) | 393216 | `98d204a324e86bcfb05f7b0f27800a7b6ec1de4e534cb6f59c1a7a46d1e6aa61` |
| `klc_otadata.bin` (0x10000, 0x2000) | 8192 | `8ba3b110139f45443d4f268d1a3373ef99a1718b71d51664531b83ee2d4b91a3` |

Sizes match the partition table exactly (1792 KiB / 1792 KiB / 384 KiB /
8 KiB), both slots carry a valid `0xE9` application header with 6 segments
(neither is an all-`0xff` slot, so both are usable rollback targets), and
`sha256sum -c SHA256SUMS` re-verifies `OK` for all four. The stage logs were
stored beside them (`hq_led_lamp_esp.log`, `klc_hil_ota_confirm.log`,
`klc_premig_boot.log`, `klc_hil_state_capture.log`, listed in
`LOG_SHA256SUMS`); they contain no key material — the device never logs a
certificate or a key, only the paths it opened.

#### Provisioning (criterion 512.3, D6/TASK-508)

The storage dump was unpacked with `littlefs_util`, provisioned into a copy,
migrated, verified and then written back — §8.3.5 step 2, with the read-back
coming from the backup instead of a fresh `read_flash`:

```bash
python3 scripts/manufacturing/provision_ha_device.py \
    --cert-dir /home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209 \
    --client-id klc-kitchen-99 \
    --existing-image /tmp/klc_storage_readback.littlefs \
    --storage-image /tmp/klc_ha_storage.littlefs --skip-flash
python3 scripts/manufacturing/generate_ha_payload.py \
    --existing-image /tmp/klc_ha_storage.littlefs \
    --storage-image /tmp/klc_ha_storage.littlefs --skip-flash
```

Redacted output (paths, sizes and checksum prefixes only — the scripts never
print key material):

```
/cert/ca.crt          2037 B  sha256:8f01c2283c62582f
/cert/device.crt      1757 B  sha256:b701c015ce5ffc85
/cert/device.key      1704 B  sha256:8486f8531c84b1fa
/config/mqtt.json      255 B  sha256:8dec83459474805b
mqtt.json: schema v1, auth_mode=mtls, hostname=home-assistance.local, port=8884, skip_verify=false
device.json: schema 2, integration_id='klc-kitchen-99' (unchanged)
migration payload:
  (no change: the stored document already matches)
  preserved untouched: /config/device.json (125 B)
  preserved untouched: /config/manufacturing.json (65 B)
  preserved untouched: /config/identity.json (present, content not read)
  preserved untouched: /config/provisioning.json (present, content not read)
```

The migration reported "no change" because the provisioning step had already
written the same HA document. Listing `/tmp/klc_ha_storage_check` by size (the
only difference from the pre-migration volume is the four provisioning files):

```
2037 cert/ca.crt      1757 cert/device.crt    1704 cert/device.key
 125 config/device.json       65 config/manufacturing.json
 255 config/mqtt.json        147 config/provisioning.json
  87 config/identity.json     524 ota_state.bin      146 wifi_ap.json
```

`/config/device.json`, `/config/manufacturing.json`, `/config/identity.json`
and `/config/provisioning.json` keep their pre-migration sizes (125 / 65 / 87 /
147 B, the same as the §512.1 table), so none of them was rewritten. The image
was written at `0x3A0000` (`Wrote 393216 bytes … Hash of data verified.`).

#### Flash and the monitor check (criterion 512.4)

The HA profile was built and flashed per §8.3.6
(`idf.py -DHQ_PROFILE=homeassistant fullclean && … build`, then
`idf.py -p /dev/ttyUSB1 flash`), and the repository's configured HIL command
(`dev-automation` `test_commands`) then ran **exactly as configured**:

```bash
idf.py flash -p /dev/ttyUSB1 &&
  { if timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/hq_led_lamp_esp.log 2>&1;
    then :; else status=$?; [ "$status" -eq 124 ]; fi; } &&
  cat /tmp/hq_led_lamp_esp.log && ! grep -q 'Backtrace:' /tmp/hq_led_lamp_esp.log
```

Result: **exit 0**, no `Backtrace:`, no `Guru Meditation`, no reboot inside the
window. The image is `kitchen_led_controller.bin` 0x111300 bytes (39 % of the
slot free) and boots as
`Firmware: title=kitchen_led_controller version=0.1.1 partition=ota_0 built=Dec 12 2026 02:35:59`.

#### Gate walk (criterion 512.5)

```
[INFO]: [hq_app_state] boot --start(bootstrap)--> filesystem (session 1)
I (705) klc: Filesystem ready: storage mounted at /littlefs (cert/, config/, state/)
[INFO]: [hq_app_state] filesystem --fs-ok(filesystem)--> configuration (session 1)
I (765) klc: device.json loaded: product='HQ Lamp' hw='B' integration='klc-kitchen-99'
I (795) klc: manufacturing.json loaded: state=1 mode=1
[INFO]: mqtt_cfg: integration parameters exported: mqtts://home-assistance.local:8884 ca=/cert/ca.crt
I (835) klc: Home Assistant session documents loaded: integration='klc-kitchen-99' endpoint='mqtts://home-assistance.local:8884' (verified TLS only)
[INFO]: [hq_app_state] configuration --config-ok(configuration)--> network (session 1)
I (2985) klc: Network connected; verified MQTT/TLS connect is now allowed (fail-off release is owned by mqtt_cfg_connect)
[INFO]: [hq_app_state] network --network-connected(network)--> tls (session 1)
[INFO]: [ha] availability last will hq/v1/default/klc-kitchen-99/availability -> offline
[INFO]: MQTT connecting address=mqtts://home-assistance.local:8884 client_id=klc-kitchen-99
[INFO]: MQTT will topic=hq/v1/default/klc-kitchen-99/availability qos=1 retain=1
[INFO]: [ha] initialized (id=klc-kitchen-99, site=, endpoint=mqtts://home-assistance.local:8884)
[INFO]: [ha] connected to mqtts://home-assistance.local:8884
I (4805) klc: Verified TLS connected with validated identity; Home Assistant session ready for ONLINE
[INFO]: [hq_app_state] tls --tls-connected(mqtt)--> online (session 1)
```

One gate state shorter than the ThingsBoard sequence, exactly as §4.6 predicts.
The five transitions in the capture are, and only are,
`--> filesystem`, `--> configuration`, `--> network`, `--> tls`, `--> online`
(one each); `sync` occurs nowhere in the log — neither as a transition nor as
the word — and the SYNC state really is compiled out rather than skipped. No
TLS retry and no `safe-off` park: the device reached the broker on the first
attempt, so the `tls --tls-failed(mqtt)--> safe-off` arm was never entered.

#### Verified mTLS connect, READY release and OTA confirmation (512.6)

```
[INFO]: [ha] connected to mqtts://home-assistance.local:8884
I (4785) klc: Home Assistant session ready (integration='klc-kitchen-99', verified transport up)
[INFO]: mqtt_cfg: fail-off released for external verified session (mqtts://home-assistance.local:8884)
I (4785) klc: Fail-off released for the verified Home Assistant session (integration READY, discovery published)
I (4805) klc: Verified TLS connected with validated identity; Home Assistant session ready for ONLINE
[INFO]: [hq_app_state] tls --tls-connected(mqtt)--> online (session 1)
```

The three discovery documents were published before the release (the
`homeassistant/light/…/config`, `…/sensor/…/uptime/config` and
`…/binary_sensor/…/online/config` lines in the same capture), which is the
`HQ_INTEGRATION_CONNECTION_READY` predicate of §4.6a. The D8 release is the
`mqtt_cfg` bridge, not `mqtt_cfg_connect()`.

A manual `idf.py flash` writes `ota_data_initial.bin`, so the freshly written
`ota_0` boots `VALID` and owes no confirmation (`[osal_ota] Running
partition=0x00020000 subtype=0x10 state=VALID`, `[ota_boot] Running OTA image
already confirmed`). The "confirmation fires **after** ONLINE" half therefore
needs the one path that produces `PENDING_VERIFY` (§4.6b), so the same image was
staged into the other slot and captured:

```bash
python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 \
    --image build/kitchen_led_controller.bin --port /dev/ttyUSB1
timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/klc_hil_ota_confirm.log
python3 tests/ota/hil_boot_confirm.py check --expect confirm \
    --log /tmp/klc_hil_ota_confirm.log --version 0.1.1
```

```
[INFO]: [osal_ota] Running partition=0x001e0000 subtype=0x11 state=PENDING_VERIFY
[WARNING]: [ota_boot] Running OTA image pending confirmation; confirming only after online
[INFO]: [hq_app_state] tls --tls-connected(mqtt)--> online (session 1)
[INFO]: [osal_ota] Running OTA image confirmed
[INFO]: [ota_boot] Running OTA image confirmed
```

The shipped checker reports `== 0 failure(s)`: pending verification, ONLINE
reached, confirmation **after** the ONLINE transition, no confirmation before
it, no `Backtrace:`/`Guru Meditation`. This is the first time the `confirm` half
of TESTING.md §8.1 succeeds on a device that actually gets online — TASK-507
could only record the `rollback` half because of the R3 certificate lock-out,
which the provisioning above resolved.

#### Lamp state, and the observed retained documents (criterion 512.7)

The lamp stayed dark through the whole boot: the state document published
30 s after ONLINE is
`{"light":{"on":false,"brightness":0},"state":"online","uptime_ms":94010,"pwm_duty":0,"connection_state":"online"}`
and it stayed `on:false` / `pwm_duty:0` for every subsequent period in the
capture — D5 (fail-off until the first command) holds, and the D8 release does
not energize anything by itself.

The same capture, taken by a second verified mTLS subscriber on
`hq/v1/default/klc-kitchen-99/#`, shows the §4.4/R7 gap as **observed, not
predicted**: the first message received was the retained
`…/availability offline` (the last will of the previous session), after which
only the periodic `…/state` documents arrived. A fresh subscriber does receive
the retained availability but not a retained state or discovery document —
TASK-514 records this as the R7 evidence and the platform task stays open.

#### What was also verified by the way

* **The storage write alone is not enough.** A monitor capture taken after the
  storage write but before the flash (`klc_premig_boot.log`) shows the *old*
  ThingsBoard image (0.1.1, built 02:26:28) loading the migrated HA document:
  `mqtt_cfg: loaded mqtt.json … port=8884 … auth_mode=2` and then
  `[tb] ThingsBoard client initialized`, failing TLS with
  `X509 - Allocation of memory failed` → `tls --tls-failed(mqtt)--> safe-off`.
  That is exactly the R5 image/document mismatch, on the target, in the
  direction "old image, new documents"; it never fell back to plaintext.
* **`ota_data_initial.bin` reselects `ota_0`.** After the final `idf.py flash`
  the read-back `otadata` is `[0] seq=1 state=0x2 (VALID)` again and `[1]` is
  erased, so the confirmation staged into `ota_1` was superseded by the flash —
  the §8.3.4 warning about recording which slot the running image came from.
* **Both trees stayed clean** and nothing of the backups, the logs or the
  certificate material entered the repository.

### 7.2 TASK-513 — HA registration and lamp control

| # | Acceptance criterion | Evidence to record |
| --- | --- | --- |
| 513.1 | The discovery entities appear for the device with the expected `integration_id`: the dimmable `light`, the `uptime` sensor and the `online` binary sensor — and **no** duplicate product entity (D2) | HA API response (`Authorization: Bearer $HQ_HA_TOKEN`) / entity list |
| 513.2 | Availability reads `online` while the session is up | HA API state |
| 513.3 | `set_light` turns the lamp on and off; the physical output follows | topic capture on `hq/v1/<site>/<id>/cmd/set_light` + observation |
| 513.4 | `set_brightness` drives 0, 1, 50 and 100; brightness 0 switches the lamp off, any other value switches it on and sets the level | topic captures + observation per step |
| 513.5 | An out-of-range brightness (e.g. 101 / -1) is **rejected**, not clamped: the answer on `.../cmd/set_brightness/res` carries an error and the lamp keeps its state | response payload + observation |
| 513.6 | Every command is answered on `.../cmd/<name>/res` | captured result payloads |
| 513.7 | The published state document matches the applied state at every step: `light.on`, `light.brightness`, `pwm_duty`, `connection_state`, `uptime_ms` | captured `hq/v1/<site>/<id>/state` payloads |
| 513.8 | The device stays crash-free for the monitor window | log without `Backtrace:` |

Deviation rule: any mismatch is fixed in product code (never in the submodule)
and the full host matrix is rerun.

### 7.2a TASK-513 acceptance record — executed on the target (2026-12-12)

This stage **ran** against the attached board, the verified mTLS broker and the
live Home Assistant. Every row of §7.2 passes, after **one product deviation was
found and fixed** (§7.2a.2). The baseline, the control matrix, the fail-safe
cases and the gates are below; no key material, token or certificate is
recorded, and no log line contains one.

#### Baseline (513.1 prerequisite)

| Item | Value |
| --- | --- |
| Parent HEAD at entry | `aa1b079c5165dd56854c2c5f0057d89da10fbb21` (AGENTS.md) |
| Gitlink (`git ls-files -s platform/hq_platform`) | `160000 0ac5328b02ff3ea0811a3b683c3668e54a5aba73` |
| Checked-out submodule revision | `0ac5328b02ff3ea0811a3b683c3668e54a5aba73` — **unmodified** by this stage (`git status --porcelain` empty before and after) |
| Worktrees | parent and submodule clean before the first device write |
| Board | ESP32-D0WD-V3 rev v3.0, 4 MiB, MAC `c0:49:ef:e8:24:b8`, `/dev/ttyUSB1`, esptool v4.14.0, ESP-IDF v5.5.5 |
| Lamp variant | **RGB** — `CONFIG_KLC_LAMP_TYPE_RGB=y`, channels on GPIO 18 / 19 / 21 (`sdkconfig`) |
| Image | `-DHQ_PROFILE=homeassistant`, `kitchen_led_controller.bin` 0x111300 bytes (39 % of the slot free), boots `partition=ota_0` |
| Broker / HA API | `mqtts://home-assistance.local:8884` (verified mTLS, `skip_verify=false`); HA API `http://home-assistance.local:8123` answered `200` for `/api/` |

Entry state: the board was found running the **ThingsBoard** image against the
migrated HA documents at that time, so the three discovery entities existed but
read `unavailable`. The HA-profile build was re-flashed before any registration
claim was made; §7.1a already records the image/document mismatch direction
"old image, new documents" (R5). The same mismatch state was re-entered
deliberately by TASK-515's path (B) and is recorded there (§7.4a).

#### 7.2a.1 Registration and availability (513.1, 513.2)

Discovery, from the boot log of the running image — the three documents the
platform entity set publishes, and nothing else:

```
[ha] discovery homeassistant/light/klc-kitchen-99/light/config -> {"name":"Light","unique_id":"klc-kitchen-99_light","state_topic":"hq/v1/default/klc-kitchen-99/state","state_value_template":"{{ 'ON' if value_json.light.on else 'OFF' }}","availability_topic":"hq/v1/default/klc-kitchen-99/availability","command_topic":"hq/v1/default/klc-kitchen-99/cmd/set_light","brightness_state_topic":"hq/v1/default/klc-kitchen-99/state","brightness_value_template":"{{ value_json.light.brightness }}","brightness_command_topic":"hq/v1/default/klc-kitchen-99/cmd/set_brightness","brightness_command_template":"{\"brightness\": {{ value }}}","brightness_scale":100,"device":{"identifiers":["klc-kitchen-99"],"name":"klc-kitchen-99","manufacturer":"hq_platform","model":"hq_homeassistant"}}
[ha] discovery homeassistant/sensor/klc-kitchen-99/uptime/config -> {"name":"Uptime","unique_id":"klc-kitchen-99_uptime",…,"unit_of_measurement":"ms","state_class":"measurement",…}
[ha] discovery homeassistant/binary_sensor/klc-kitchen-99/online/config -> {"name":"Online","unique_id":"klc-kitchen-99_online",…,"value_template":"{{ 'ON' if value_json.state == 'online' else 'OFF' }}",…}
```

The HA API (`GET /api/states`, `Authorization: Bearer $HQ_HA_TOKEN`) reports
exactly **three** entities for the device, each carrying the `integration_id`
`klc-kitchen-99` in its friendly name and `unique_id`, and **no** product
duplicate (D2):

| `entity_id` | state | attributes |
| --- | --- | --- |
| `light.klc_kitchen_99_light` | `on` | `supported_color_modes: ["brightness"]`, `brightness: 255` |
| `sensor.klc_kitchen_99_uptime` | `154070` | `unit_of_measurement: ms`, `state_class: measurement` |
| `binary_sensor.klc_kitchen_99_online` | `on` | — (availability `online`) |

`binary_sensor.klc_kitchen_99_online` reads `on` for the whole session, i.e.
availability is `online` while the verified session is up (513.2). The entity
count is the D2 statement: the dimmable `light` is the platform's single native
entity, and the product published no `switch`/`sensor` of its own.

#### 7.2a.2 Deviation found: an RGB build answered "on" while the lamp stayed dark

**Symptom (first run, pre-fix).** Every accepted command answered with the
output dark, at every brightness:

```
hq/…/cmd/set_brightness {"brightness": 50}
hq/…/cmd/set_brightness/res {"ok":true,"on":false,"brightness":50,"pwm_duty":0}
hq/…/cmd/set_light ON
hq/…/cmd/set_light/res      {"ok":true,"on":false,"brightness":50,"pwm_duty":0}
hq/…/cmd/set_brightness {"brightness": 100}
hq/…/cmd/set_brightness/res {"ok":true,"on":false,"brightness":100,"pwm_duty":0}
```

HA consequently showed the light `off` after `light.turn_on` — so 513.3 and
513.4 **failed**. The host matrix was green, because every `ha_application` host
suite (including `ha_broker_integration_tests`) initialises a **single-channel**
lamp.

**Root cause.** `lamp_control_init()` leaves the applied record at
`red = green = blue = 0`. An RGB build scales each channel's duty by its own
level — `(brightness_percent * LAMP_DUTY_SCALE * colours[i] + 127) / 255`
(`components/lamp_control/lamp_control.c`, `lamp_control_apply_state_locked`) —
so a channel level of 0 is a duty of 0 and `output_active` stays false.
`ha_application` built its requested state with
`desired.red/green/blue = applied.red/green/blue`, i.e. it **preserved those
init zeros**. The platform light entity has no colour command, so nothing could
ever name a non-zero level and the lamp could not light at all.

The ThingsBoard profile does not have this bug: `tb_application` sets the
channels to 255 whenever a payload names no colour
(`tb_application.c:515–517`, `:526–528`, `:650–653`, `:1109–1111`), which is
what "a colourless command means white at this brightness" requires.

**Fix (product code only — nothing of the submodule).**

| File | Change |
| --- | --- |
| `components/ha_application/ha_application.c` | `ha_app_apply_command()` sets `desired.red/green/blue = HA_APPLICATION_RGB_CHANNEL_LEVEL` instead of copying the applied record |
| `components/ha_application/include/ha_application.h` | new `HA_APPLICATION_RGB_CHANNEL_LEVEL` (255) plus the contract note in the command section |
| `tests/ha_application/ha_application_command_test.c` | new `test_commands_apply_full_scale_channels()` (on/off/brightness, asserting the applied channels) |
| `tests/ha_application/ha_broker_integration_test.c` | the accepted `set_brightness` case now asserts the applied channels of the **real** `lamp_control` |

The regression test was proven to fail on the pre-fix source and to pass on the
fixed one; the broker suite (which links the real `lamp_control`) asserts the
same through the real platform integration.

**After the fix, on the same board and the same command stream:**

```
hq/…/cmd/set_brightness {"brightness": 50}
hq/…/cmd/set_brightness/res {"ok":true,"on":true,"brightness":50,"pwm_duty":5000}
```

`[ha_app] command applied: on=on brightness=50` follows in the serial log and HA
reads `on`, `brightness: 128` (50 % of HA's 255 scale).

#### 7.2a.3 Control matrix through Home Assistant (513.3, 513.4, 513.7)

Driven with `POST /api/services/light/<turn_on|turn_off>` and read back from
`GET /api/states/light.klc_kitchen_99_light`; the same steps appear on the wire
in the topic capture.

| Step | HA call | `…/cmd/…` payload | `…/cmd/<name>/res` | `…/state` document |
| --- | --- | --- | --- | --- |
| D5 start | — | — | — | `{"light":{"on":false,"brightness":0},…,"pwm_duty":0,…}` |
| C1 50 % | `turn_on brightness=128` | `set_brightness {"brightness": 50}` | `{"ok":true,"on":true,"brightness":50,"pwm_duty":5000}` | `{"light":{"on":true,"brightness":50},…,"pwm_duty":5000,…}` |
| C2 1 % | `turn_on brightness=3` | `set_brightness {"brightness": 1}` | `{"ok":true,"on":true,"brightness":1,"pwm_duty":100}` | `{"light":{"on":true,"brightness":1},…,"pwm_duty":100,…}` |
| C3 100 % | `turn_on brightness=255` | `set_brightness {"brightness": 100}` + `set_light ON` | `{"ok":true,"on":true,"brightness":100,"pwm_duty":10000}` | `{"light":{"on":true,"brightness":100},…,"pwm_duty":10000,…}` |
| C4 0 | `turn_on brightness=0` | `set_light OFF` | `{"ok":true,"on":false,"brightness":100,"pwm_duty":0}` | `{"light":{"on":false,"brightness":100},…,"pwm_duty":0,…}` |
| C5 off | `turn_off` | `set_light OFF` | `{"ok":true,"applied":false,"on":false,…,"pwm_duty":0}` | `{"light":{"on":false,"brightness":100},…,"pwm_duty":0,…}` |
| C6 on again | `turn_on` | `set_light ON` | `{"ok":true,"on":true,"brightness":100,"pwm_duty":10000}` | `{"light":{"on":true,"brightness":100},…,"pwm_duty":10000,…}` |

Reading of the table:

* `pwm_duty` is `brightness × LAMP_DUTY_SCALE` at every lit step (100 → 10000,
  50 → 5000, 1 → 100) and `0` whenever the output is off, so 513.7's applied
  state matches the commanded brightness exactly; `connection_state` is
  `online` and `uptime_ms` increases monotonically in every document.
* The physical output is the LEDC duty that `lamp_control` programs from that
  same value at 13-bit resolution on all three channels (GPIO 18/19/21,
  channels at full scale after the §7.2a.2 fix). No camera or photometer is
  attached to this host, so the physical evidence is the applied/commanded duty
  pair above plus the `[ha_app] command applied: on=… brightness=…` serial
  lines — the electrical path from that record to the pad is the
  `lamp_control`/`hal_pwm_esp` chain already covered by the host suites.
* C4 is the documented brightness-0-is-off rule and C5/C6 the documented
  "off keeps the held brightness, on restores it" rule: HA drops the
  `brightness` attribute while off and shows 255 again after C6, which is the
  held 100 % read back through the template.
* HA's own ordering (`brightness` command before the `on` command, the default
  `on_command_type`) is visible in C3: `set_brightness` arrives first, then
  `set_light ON`, and the second is answered `"applied":false` because it asks
  for the state the output already holds — the duplicate rule of TASK-504A.

#### 7.2a.4 Invalid commands: rejected, answered, lamp unchanged (513.5, 513.6)

Published on the exact command topics with a verified mTLS client (the payloads
HA's discovery templates generate are recorded in §7.2a.3):

| Case | Published payload | Answer on `…/cmd/<name>/res` | Lamp after |
| --- | --- | --- | --- |
| X1 above the range | `set_brightness {"brightness": 101}` | `{"ok":false,"error":"out of range","min":0,"max":100}` | unchanged (100 %) |
| X2 negative | `set_brightness {"brightness": -1}` | `{"ok":false,"error":"out of range","min":0,"max":100}` | unchanged |
| X3 fractional | `set_brightness {"brightness": 50.5}` | `{"ok":false,"error":"out of range","min":0,"max":100}` | unchanged |
| X4 missing member | `set_brightness {}` | `{"ok":false,"error":"missing payload member"}` | unchanged |
| X5 wrong JSON type | `set_brightness {"brightness": "50"}` | `{"ok":false,"error":"wrong type"}` | unchanged |
| X6 malformed JSON | `set_brightness {not json` | `{"ok":false,"error":"missing payload member"}` | unchanged |
| X7 empty payload | `set_brightness ""` | `{"ok":false,"error":"missing payload member"}` | unchanged |
| X8 invalid ON/OFF | `set_light BOGUS` | `{"ok":false,"error":"invalid payload"}` | unchanged |
| X9 foreign command | `set_color {"red":1}` | **nothing** — `HQ_INTEGRATION_COMMAND_UNHANDLED` | unchanged |

Clamping never happens: X1/X2/X3 are rejected with the discovered range as the
recoverable answer (§7.2 513.5), and the trailing `…/state` document still
reports `{"light":{"on":true,"brightness":100},…,"pwm_duty":10000,…}` — the lamp
kept its state through every invalid command, which is the fail-off/unchanged
half of the component contract. X9 is the documented exception to "every command
is answered": a command that is not one of the two platform entity commands is
not this entity's command at all and publishes nothing.

#### 7.2a.5 Crash-free window and the gates (513.8)

The configured HIL command ran exactly as `dev-automation` has it
(`idf.py flash -p /dev/ttyUSB1` + `timeout 1m idf.py monitor` +
`! grep -q 'Backtrace:'`): **exit 0**, no `Backtrace:`, no `Guru Meditation`, no
reboot inside the window. The gate walk is the §4.6 sequence and nothing else —
`--> filesystem`, `--> configuration`, `--> network`, `--> tls`, `--> online`,
one each, `sync` absent — and the D8 release follows the three discovery
publications:

```
[ha] connected to mqtts://home-assistance.local:8884
… three discovery documents …
klc: Home Assistant session ready (integration='klc-kitchen-99', verified transport up)
mqtt_cfg: fail-off released for external verified session (mqtts://home-assistance.local:8884)
klc: Verified TLS connected with validated identity; Home Assistant session ready for ONLINE
[hq_app_state] tls --tls-connected(mqtt)--> online (session 1)
```

The control matrix then ran on that boot while a second verified mTLS subscriber
captured `hq/v1/default/klc-kitchen-99/#` and a serial reader captured the
console: 16 `MQTT RX` lines, 5 `[ha_app] command applied` lines, 9 invalid
commands, **0** `Backtrace:`/`Guru Meditation` and no restart in the whole
window.

Gates after the fix (all rerun, none masked):

| Gate | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **pass** — 14 projects, 26 CTest tests, `0 failure(s)`, 1 test *not run* (`ha_broker_integration_tests`, no broker in that shape) |
| the same with `HQ_HA_IT_CERT_DIR` + the §7.7 mTLS listener | **pass** — 14 projects / 26 tests, `0 failure(s)`, **nothing skipped** (`ha_broker_integration_tests` Passed) |
| `bash scripts/ci/profile_builds.sh` | **pass** — `thingsboard` 1151920 B, `homeassistant` 1118976 B, `2 built, 0 failure(s)` |
| `python3 scripts/ci/check_migration_gates.py` | **pass** — `== 0 failure(s)` |
| ESP32 build of the HA profile | **pass** (the flashed image, 0x111300 bytes, 39 % slot free) |
| configured flash + 1-minute monitor + no `Backtrace:` | **pass**, exit 0 |

Evidence lives outside the repository in
`/home/dima/projects/hq_workspace/backups/klc-513-20261212T020420Z/`
(`SHA256SUMS` over 14 files, no key material, no token): the pre-fix capture
(`mqtt_capture.log`, `serial_capture.log`), the post-fix control run
(`mqtt_control_fixed.log`, `serial_control_fixed.log`), the final matrix
(`mqtt_final.log`, `serial_final.log`), the HIL monitor log
(`hil_monitor_final.log`, 224 lines), the HA entity list
(`ha_entities.txt`, `ha_entity_states.json`), the ESP build and flash logs, and
the three gate logs. `git status --porcelain` in the parent lists only the four
product/test files of §7.2a.2; the submodule stayed at `0ac5328` and clean.

### 7.3 TASK-514 — restart and connection-loss safety

| # | Acceptance criterion | Evidence to record |
| --- | --- | --- |
| 514.1 | Power cycle and `idf.py monitor` reset both boot fail-off per D5, republish the state and availability `online`, and confirm the image only after ONLINE | log + HA state per restart |
| 514.2 | Stopping the broker (or blocking the port) forces the lamp off immediately (fail-off latched), reconnects succeed with bounded backoff and republish discovery/state/availability | log + HA state |
| 514.3 | An **unclean** disconnect (kill the broker's session / cut the link without a DISCONNECT) makes the broker publish `offline`, retained, and Home Assistant marks the device unavailable **immediately** (D4) | broker-side retained message + HA availability state |
| 514.4 | A clean shutdown/deinit publishes `offline` itself and does **not** fire the will | log + broker observation |
| 514.5 | A TLS failure (wrong CA) keeps the device fail-off and retrying with bounded backoff; there is no plaintext fallback and no crash | log + HA state |
| 514.6 | The retained-state behaviour of §4.4 is verified and recorded as **observed**, not as the contract claims (R7) | note in the task record: what a fresh subscriber received |
| 514.7 | No `Backtrace:` in any captured log; the host matrix is green after any fix this stage requires | logs + matrix result |
| 514.8 | **The retained operator-coupled fail-off releases still work and are not confused with a session release** (§2.4 rows 3 and 4): holding the factory-reset button through a gate/`SAFE_OFF` park produces the confirmation blink of `factory_reset_blink()` (`main/app_main.c:372–387`) and then the reset, and the lamp stays dark again afterwards because `factory_reset_erase()` re-latches with `lamp_control_force_inactive()` (`main/app_main.c:423`) | log + observed blink; the reset is repeated once with the broker unreachable |

### 7.3a TASK-514 acceptance record — executed on the target (2026-12-12)

This stage **ran** on the attached board against the live broker/Home Assistant.
Every case below is backed by a captured log and an HA-side state reading; one
**product defect** was found and fixed (§7.3a.5), and the gates were rerun after
it. No key material, token or certificate content is recorded here.

#### 7.3a.1 Baseline (514.0)

| Item | Value |
| --- | --- |
| Parent HEAD | `3e2cb078f750fb017be1c421bdc7bfe8eb334811` (TASK-513 doc-comment correction) |
| Gitlink | `160000 0ac5328b02ff3ea0811a3b683c3668e54a5aba73 0 platform/hq_platform` |
| Checked-out submodule revision | `0ac5328b02ff3ea0811a3b683c3668e54a5aba73` (unchanged, clean, never edited) |
| Worktrees | `git status --porcelain` empty in the parent **and** the submodule before the first write; the parent ends with `main/app_main.c` as the only modified file (§7.3a.5) |
| Board / build | ESP32-D0WD-V3, `/dev/ttyUSB1`, ESP-IDF v5.5.5; HA profile via `-DHQ_PROFILE=homeassistant` (`kitchen_led_controller.bin` `0x111300` B, 39 % slot free) |
| Broker / HA | `mqtts://home-assistance.local:8884` (reachable, mTLS with the operator certificate set), Home Assistant `2026.12.1` API verified with `HQ_HA_TOKEN` |
| Instrumentation | a passive serial reader on `/dev/ttyUSB1`, a second verified mTLS `mosquitto_sub` observer on the device topics, and the HA REST API for the three entities — none of them writes to the device |

Evidence directory (operator-local, outside the repository):
`/home/dima/projects/hq_workspace/backups/klc-514-20261212T030949Z/` with
`LOG_SHA256SUMS` over 24 logs. It contains no dump of secret material except the
storage image of the wrong-CA case, which is a *derived* copy of the pre-case
read-back (§7.3a.4) and is listed by size/hash only.

#### 7.3a.2 Restarts boot fail-off and reconfirm only after ONLINE (514.1, D5)

Two restart shapes were exercised with the lamp **on** beforehand (brightness
80–90 % through the HA `light` service, `light.klc_kitchen_99_light` = `on`):

| Shape | Log | Result |
| --- | --- | --- |
| `idf.py monitor` reset (the repository's own reset path) | `case_a/a1_monitor_reset.log` | full gate walk, `--> online (session 1)`, D8 release after the discovery publications, no `Backtrace:` |
| Hard reset through the RTS/DTR lines, captured from the ROM banner | `case_a/a3_powercycle.log` | `rst:0x1 (POWERON_RESET)`, `[ota_boot] Running OTA image already confirmed`, will registered, `mqtt_cfg: fail-off released for external verified session`, `tls --tls-connected(mqtt)--> online (session 1)` |
| Hard reset staged as `PENDING_VERIFY` (`tests/ota/hil_boot_confirm.py stage`) | `case_a/a2_pending_confirm.log` | see the next paragraph |
| Hard reset after the storage restore, on the fixed image | `case_a/a4_restart_restored.log` | same walk, no regression from the §7.3a.5 fix |

The D5 half is read from HA, not only from the log: before the power cycle the
lamp was `on` (`case_a/a3_ha_before.txt`, `state=on`, brightness 80) and after
the restart it is `off` while availability is `on` — the device republished its
retained state (`light.on=false`) and `online` availability, and Home Assistant
converged on "off" instead of restoring the pre-restart state. That is the
fail-off baseline of D5 observed end to end rather than the R1 claim.

The OTA confirmation ordering is the staged case. The first boot after staging
is the only boot that can confirm, and
`python3 tests/ota/hil_boot_confirm.py check --expect confirm --log
case_a/a2_pending_confirm.log --version 0.1.1` reports:

```
PASS: the updated image booted exactly once (0.1.1)
PASS: the bootloader left the new image in PENDING_VERIFY
PASS: the application reached ONLINE
PASS: confirmation follows the ONLINE transition
PASS: no confirmation before ONLINE
PASS: no 'Backtrace:' in the log
PASS: no 'Guru Meditation' in the log
== 0 failure(s)
```

so `[ota_boot] Running OTA image confirmed` fires only after
`tls --tls-connected(mqtt)--> online`, never in `osal_ota_init()` or from a gate.

#### 7.3a.3 Broker loss: immediate unavailable, fail-off, bounded retries (514.2, 514.3)

The broker runs on `home-assistance.local`, which this workstation may reach but
not administer (no SSH, no `sudo`), so "stop the broker / block the port" was
simulated at the broker instead of on it: a second MQTT client connects **with
the device's own client id** `klc-kitchen-99`. MQTT 3.1.1 brokers close the
older session on a client-id takeover, which is exactly an **unclean** end of
the device's session — no DISCONNECT, so the registered will must fire. The
device observed it as `MQTT disconnected` / `online --disconnected(mqtt)-->
safe-off` (`case_b/b_serial.log`), so the case exercises the same code path a
broker stop does, without touching a shared service.

| Observation | Evidence |
| --- | --- |
| The takeover produced `unavailable` in Home Assistant **within the same second** as the takeover attempt (`03:37:18`), on all three entities | `case_b/b_ha_poll.txt` lines 2–4, `last_changed=2026-12-12T03:37:18.32…` |
| The retained availability document on the broker flipped to `offline` and back on every cycle — broker-side proof the will fired and that a reconnect republishes `online` | `case_b/b_availability_wire.log`: `offline, offline, online, offline, online, offline, online, offline` |
| The lamp was forced inactive and the fail-off latched: the lamp was **on** before the loss (`case_b/b1_ha_before.txt`, `03:37:14` `state=on`) and the first reconnect republished it as **off**, never back to the pre-loss state | `case_b/b_ha_poll.txt` (`03:37:49` `state=off`), `case_b/b_serial.log` |
| Reconnects succeeded with bounded backoff (2 s initial, 30 s cap, 5 attempts — `[hq_app_state] initialized (watchdog 60000 ms, retry initial 2000 ms / cap 30000 ms / 5 attempts)`) and each reconnect re-published all three discovery documents, the will and the availability | `case_b/b_serial.log`: four `safe-off --retry-due(timer)--> network` → `MQTT will topic=… qos=1 retain=1` → three `[ha] discovery …` → `fail-off released` → `--> online (session 2…4)` cycles |
| Fifteen consecutive takeovers over ~80 s never crashed the device and never left it energized: every hold window shows `unavailable`, and the two brief `on` windows (`03:37:49`, `03:38:54`) are the device's own legitimate reconnects between two holds | `case_b/b_serial.log` (0 `Backtrace`), `case_b/b_ha_poll.txt` |
| After the last takeover released the id, the device came back by itself and HA showed `online` again | `case_b/b3_ha_after.txt` (`03:38:56`, `binary_sensor…online state=on`) |

Criterion 514.4 (clean deinit suppresses the will) is **not** reproduced on the
device by this stage: the HA profile has no shutdown path that calls
`session_deinit()` from the supervisor (the supervisor only leaves the loop on
OTA entry, D3 = (c)), so a clean deinit is not reachable without a product
change. The platform contract and its broker test are
`0ac5328:tests/hq_homeassistant/ha_will_broker_test.c` (clean termination: the
`offline` of `hq_integration_deinit()` and **no** will on top of it) and
`ha_integration.c:881–898`; this stage records the gap instead of claiming the
observation. The clean half that *is* reachable — the factory-reset restart —
is covered by 514.8 below.

#### 7.3a.4 TLS failure with a wrong CA: fail-off, bounded retries, no fallback (514.5)

A derived storage image with the **wrong CA** was built from the read-back of
the running device (the pre-case image was captured first to
`case_c_storage_before_wrongca.bin`), by minting a throwaway self-signed CA and
replacing only `/cert/ca.crt` — `wrongca` fingerprint
`2D:A9:9B:9F:…:73:19` versus the broker CA `2A:B5:43:89:…:27:E9` — then
`littlefs_util --create` at the same size. Everything else (`/config/mqtt.json`,
`device.crt`, `device.key`, the other documents) is byte-identical, so the case
isolates the trust anchor.

| Observation | Evidence |
| --- | --- |
| The handshake is refused with an X.509 verification error on every attempt, never a downgrade | `case_c/c1_wrongca_boot.log`: `X509 - Certificate verification failed, e.g. CRL, CA or signature check failed`, `TLS handshake: -0x2700` |
| The device stays fail-off: the output is forced off and the session is blocked | `E (33135) klc: Home Assistant session not ready within 30000 ms (connect_failed); output forced off` |
| The state machine keeps retrying with bounded backoff, indefinitely, and the failure is a gate, not a crash | `tls --tls-failed(mqtt)--> safe-off (session 1)` → `safe-off --retry-due(timer)--> tls (session 2)` → `tls --tls-failed … (session 2)` → `(session 3)`, 2 s / 30 s backoff |
| Home Assistant marks the device unavailable for the whole interval (the `online` it had from the last healthy session is replaced by the retained `offline`) | `case_c/c1_ha_before.txt` → the entity was `unavailable` at `03:41:57` (`last_changed`) |
| No plaintext fallback anywhere in the log: `grep -c 'mqtt://'` over the capture is **0**, so the only endpoint named is `mqtts://` | `case_c/c1_wrongca_boot.log` |
| The recovery path works: restoring the pre-case storage byte-identically (`sha256` verified after a read-back) and resetting brings the device back to `ONLINE` with `online` availability | `case_a/a4_restart_restored.log`, `final_ha_state.txt` |

#### 7.3a.5 Deviation found and fixed: a ThingsBoard-named failure line in the HA image (514.7)

`connect_verified_tls()` reported a failed gate as
`(output forced off, ThingsBoard session blocked)` in **both** profiles
(`main/app_main.c:1083`). In the HA image that names a session the image does
not compile (`KLC_PROFILE_THINGSBOARD` is 0 there), which is exactly the kind of
misleading evidence this stage relies on — an operator reading a wrong-CA log
would look for a ThingsBoard problem. Fixed by naming the session per profile:

```c
#if KLC_PROFILE_HOMEASSISTANT
#define KLC_SESSION_NAME "Home Assistant"
#else
#define KLC_SESSION_NAME "ThingsBoard"
#endif

        ESP_LOGE(TAG, "Verified TLS connect failed: %d (%s)"
                      " (output forced off, %s session blocked)",
                 (int)status, mqtt_cfg_status_name(status),
                 KLC_SESSION_NAME);
```

The ThingsBoard profile's log text is byte-identical (the macro expands to the
same literal), no host test asserts the string, and the change is product code
only — the submodule is untouched. Proven on the device by re-flashing and
repeating the wrong-CA case: `case_c/c3_wrongca_fixed.log` now prints
`(output forced off, Home Assistant session blocked)` with the same
`tls-failed → safe-off → retry` sequence.

#### 7.3a.6 Retained-document behaviour, recorded as observed (514.6, R7)

A brand-new verified subscriber that joined while the device was `online`
(`03:44:44`, HA `binary_sensor…online = on`) received:

```
hq/v1/default/klc-kitchen-99/availability  offline      <- retained, received immediately
hq/v1/default/klc-kitchen-99/state         (nothing)    <- not retained
homeassistant/+/klc-kitchen-99/#           (nothing)    <- discovery not retained
hq/v1/default/klc-kitchen-99/cmd/set_light/res (nothing)
```

(`case_b/b4_retained_probe.log`.) That is the observed form of R7/§4.4: **only
the availability document is retained**, and it is retained because the broker
will carries `retain=1` (`MQTT will topic=… qos=1 retain=1`). The state and
discovery publications are not retained, so a Home Assistant restart can leave
the entities `unknown` until the next device publication or reconnect — the
platform gap recorded in §8.2, confirmed here on the wire.

The probe also explains a detail the plaintext readings hide: the retained
availability document read `offline` although the device was `online` at that
moment. `publish_availability()` goes through `mqtt_app_post_data()`, which has
no retain parameter (`0ac5328:src/connectivity/hq_mqtt/mqtt_app.c:1711`), so the
`online` the device publishes at connect is a **live** delivery only; the
retained document on the broker is whatever the will last wrote. Available
subscribers therefore follow reality, and a *new* subscriber (or a Home
Assistant that re-subscribes after a restart) would see the stale `offline`
until the next transition. That is the same retain gap as the state/discovery
rows and the reason the §8.2 platform task must cover the availability publish
too, not only the state documents. It does not weaken the D4 result above: in
case B every transition was observed live by the subscribers that were already
connected, which is what "immediate unavailable" means for an existing
integration.

#### 7.3a.7 Crash-free and the gates (514.7)

`grep -r 'Backtrace:'` over every captured log in the evidence directory and
over every `/tmp/klc514*.log` is **empty** (the only matches in the directory are
inside the two pre-existing `ota_*.bin` images from TASK-512, which are firmware
blobs, not logs), and no capture contains
`Guru Meditation` or an unexpected reboot.

| Gate | Result after the fix |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **pass** — 14 projects, 26 CTest tests, `0 failure(s)`, 1 *not run* (`ha_broker_integration_tests`, no broker in that shape) — `host_matrix.log` |
| `bash scripts/ci/profile_builds.sh` | **pass** — `2 built, 0 failure(s)`, `thingsboard` 1151920 B, `homeassistant` 1118992 B — `profile_builds.log` |
| `python3 scripts/ci/check_migration_gates.py` | **pass** — `== 0 failure(s)` |
| ESP32 build of the flashed HA image (post-fix) | **pass** — `0x111310` bytes, 39 % slot free, boots as `built=Dec 12 2026 04:48:19` — `esp_build_ha_fixed.log` |
| configured flash + 1-minute monitor + no `Backtrace:` (post-fix) | **pass**, exit 0 — `boot2_monitor_fixed.log` |

#### 7.3a.8 Criterion 514.8 — the operator-coupled release stays distinct (recorded, not run)

The factory-reset blink drill (`factory_reset_blink()` +
`factory_reset_erase()` re-latch) is **not** reproduced by this stage: the
button is on GPIO 0 with a 5 s hold (`CONFIG_KLC_FACTORY_RESET_HOLD_MS=5000`)
and pressing it needs physical access to the board, which this run did not have.
It is recorded here as an open operator step, with the code path unchanged by
this stage: the only product edit is the log literal of §7.3a.5, which touches
neither `factory_reset_blink()` nor `factory_reset_erase()`. The session-driven
release stays gated on `mqtt_cfg_release_for_external_session()`, whose
non-release was already asserted on the host (`tests/ha_application`) and on the
wire (TASK-510); this stage adds the on-device observation that the lamp is
never energized while the broker is unreachable (§7.3a.2–7.3a.4: `light` is
`off`/`unavailable` through the entire loss and wrong-CA windows).

### 7.4 TASK-515 — rollback drill to the previous firmware

| # | Acceptance criterion | Evidence to record |
| --- | --- | --- |
| 515.1 | The rollback path exercised is named explicitly: (a) restore the TASK-512 backups, or (b) flash the ThingsBoard-profile build from the same tree (D1) | the chosen path with its commands |
| 515.2 | The restored/first firmware boots and reconnects to ThingsBoard with the original documents (re-provisioning the TB documents first if the storage was migrated) | log showing the ThingsBoard connect + desired-state sync |
| 515.3 | With path (b): connect, desired-state sync and RPC still work, proving a same-tree rollback | log + RPC result |
| 515.4 | The device ends in the agreed final state (HA profile re-flashed, or TB profile per the operator's choice) and the state is recorded | operator statement + log |
| 515.5 | The procedure and its exact commands are added to this document (§8.3) with no secret and no backup dump committed | this document + `git status` showing no dump |

### 7.4a TASK-515 acceptance record — executed on the target (2026-12-12)

The drill **ran** on the attached board, in this order: **(A)** the TASK-512
backup restore, which brought the pre-migration image and the original
ThingsBoard documents back **bit for bit** but could not complete the verified
handshake; then **(B)** the ThingsBoard-profile build from the same tree, which
is the same-tree rollback criterion 515.3 is about and which fails on the tree's
tracked configuration and passes after a one-symbol A/B; then the return to the
HA profile. 515.1 therefore names **both** paths. The device ends on the HA
profile built from the tree's tracked defaults.

#### Baseline (515.1 prerequisite)

| Item | Value |
| --- | --- |
| Parent HEAD | `f354ff1bb8ad0641cb9c34a5df5920287b4927a5` (TASK-514) |
| Gitlink / submodule | `160000 0ac5328b02ff3ea0811a3b683c3668e54a5aba73` / `0ac5328b02ff` |
| Worktrees | submodule clean before and after (`git status --porcelain` empty); the parent's only change is this document |
| Board | ESP32-D0WD-V3 rev v3.0, 4 MiB, MAC `c0:49:ef:e8:24:b8`, `/dev/ttyUSB1`, esptool v4.14.0, ESP-IDF v5.5.5 |
| Device state before the drill | HA profile `built=Dec 12 2026 06:27:44`, storage sha256 `a5e400fe562ab5ab…` — the accepted TASK-514 end state |
| Evidence directory | `/home/dima/projects/hq_workspace/backups/klc-515c-20261212T054004Z/` — operator-local, outside the repository, **not** committed |

Pre-drill read-back of the state the drill started from (`baseline.txt`,
`c_pre_hashes.txt`): `storage` (0x3A0000) `a5e400fe562ab5ab…` and `otadata`
(0x10000) `8ba3b110139f4544…` — the same two values TASK-512 wrote and the
TASK-514 run left in place, so the drill started from the accepted state rather
than from whatever the board happened to hold. The TASK-512 backup set was
verified before use: `sha256sum -c SHA256SUMS` → 4 × `OK`
(`c_b512_verify.txt`). The pre-migration `ota_0`/`ota_1` slots were already
proven by path (A) in §8.3.7a and were not re-read here.

#### Path (A) — restore the TASK-512 backups (executed)

Exactly §8.3.7 (A) — all four regions, nothing skipped:

```bash
B512=/home/dima/projects/hq_workspace/backups/klc-20261212T013322Z
cd "$B512" && sha256sum -c SHA256SUMS
cd /home/dima/projects/hq_workspace/hq_led_lamp
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000  "$B512/klc_ota_0.bin" \
    0x1E0000 "$B512/klc_ota_1.bin" \
    0x3A0000 "$B512/klc_storage.bin" \
    0x10000  "$B512/klc_otadata.bin"
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/a_restored_boot.log" 55
```

**Restore itself: pass.** All four regions wrote (`4 ×` `Hash of data verified.`,
`a_restore_write.log`: `0x20000` 1835008 B, `0x1E0000` 1835008 B, `0x3A0000`
393216 B, `0x10000` 8192 B) and the board booted the exact pre-migration image
with the original ThingsBoard documents (`a_restored_boot.log`):

```
Firmware: title=kitchen_led_controller version=0.1.1 partition=ota_0 built=Dec 12 2026 02:26:28 idf=v5.5.5
mqtt_cfg: loaded mqtt.json hostname=home-assistance.local port=8883 client_id=klc-kitchen-99 auth_mode=3 tls_mode=mqtts ca=/cert/ca.crt
[tb] ThingsBoard client initialized
```

`built=… 02:26:28` is the stamp §7.1a records as the pre-migration `ota_0`, so
the return path restores the previous firmware bit-for-bit rather than an
approximation of it, and the document set came back as `port=8883` (not the HA
`8884`) — the R5 mismatch direction did not occur.

**Reconnect: fail** (`a_restored_boot.log`, 5 bounded retries then parked):

```
mongoose.c:20774:mg_tls_err    6 X509 - Certificate verification failed, e.g. CRL, CA or signature check failed
mongoose.c:2624:mg_error       6 58 TLS handshake: -0x2700
[ERROR]: ev_handler: ERROR session=… err=TLS handshake: -0x2700
[WARNING]: [tb] ThingsBoard connection attempt failed reason=2
Verified TLS connect failed: -13 (connect_failed) (output forced off, ThingsBoard session blocked)
tls --tls-failed(mqtt)--> safe-off (session 1)
```

So path (A) satisfies the restore half of 515.2 and not the reconnect half. The
machine behaved correctly with the failure: verified-then-rejected, no plaintext
fallback, output forced off, bounded retries (R3 intact).

#### Path (B) — the same-tree ThingsBoard-profile build (executed)

§8.3.7 (B) minus the factory reset (not needed: the documents were restored by
path (A)). The build got its **own** build directory and its own `sdkconfig`, so
the HA image and the tree's `sdkconfig` were never disturbed by the drill:

```bash
source /home/dima/projects/esp-idf/export.sh
cd /home/dima/projects/hq_workspace/hq_led_lamp
idf.py -B build/tb515 -DSDKCONFIG=build/tb515/sdkconfig -DHQ_PROFILE=thingsboard fullclean
idf.py -B build/tb515 -DSDKCONFIG=build/tb515/sdkconfig -DHQ_PROFILE=thingsboard build
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000 build/tb515/kitchen_led_controller.bin
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/c_boot_tb_tracked.log" 45
```

That image is the profile at the tree's **tracked** configuration
(`c_sdkconfig_tb_tracked.sdkconfig`: `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384`,
`CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y`), 1151920 B, `c_image_tb_tracked.bin`
`f98e27e188002954…`.

**Result: the same failure as path (A)** (`c_boot_tb_tracked.log`) —
`X509 - Certificate verification failed` / `-0x2700` / `Verified TLS connect
failed: -13` → `safe-off`, five retries. So the rollback target is *not*
demonstrated by the tracked default configuration on this board, and the failure
is not a property of the pre-migration image either.

#### The discriminator — a controlled A/B on the same tree, documents and board

Path (A) and the tree-default path (B) failed identically, so the difference had
to be configuration. One probe build was made, differing from
`c_sdkconfig_tb_tracked.sdkconfig` in **exactly one symbol** (`diff` of the two
generated configs = 2 lines, one symbol):

| Build | `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN` | Boot result |
| --- | --- | --- |
| pre-migration `ota_0`, path (A) | 16384 | `X509 - Certificate verification failed`, `-0x2700`, `safe-off` |
| same tree, tracked default (`built=06:40:24`) | 16384 | **same failure** (`c_boot_tb_tracked.log`) |
| same tree, probe (`built=06:42:44`) | 4096 | **connects, syncs, `ONLINE`** (`c_boot_tb_4096.log`) |

The probe build appended one line to an **untracked copy** of the defaults
(`/tmp/klc515c_defaults_4096`, passed as `-DSDKCONFIG_DEFAULTS`); no tracked file
was edited and `sdkconfig.defaults` still carries no such line:

```bash
printf 'CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096\n' >> /tmp/klc515c_defaults_4096
idf.py -B build/tb515_4096 -DSDKCONFIG=build/tb515_4096/sdkconfig \
    -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/klc515c_defaults_4096" \
    -DHQ_PROFILE=thingsboard fullclean
idf.py -B build/tb515_4096 -DSDKCONFIG=build/tb515_4096/sdkconfig \
    -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/klc515c_defaults_4096" \
    -DHQ_PROFILE=thingsboard build
```

Same tree, same restored documents, same board and broker; the build stamp and
that one symbol are the only differences. The evidence points at **mbedTLS
buffer headroom**, not at trust: the tree sets
`CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y` (`OUT`=4096) with variable buffer
length off, so the 16384 B `IN` buffer is reserved up front before the
verification work. The broker's chain is two certificates of ~2 KB each
(`server.crt` 1838 B, `ca.crt` 2037 B in the operator certificate set), so a
4096 B `IN` buffer is sufficient at this MTU while a 16384 B one costs 12 KiB
more on a frame that is already the largest in the profile. mbedTLS reports the
refusal as a *verification* failure rather than as an allocation error, which is
why it reads like a trust problem; a debug build of the same profile in the
drill's earlier evidence set
(`backups/klc-515-20261212T040548Z/b_diag_debug.log`) surfaced the honest
variant once — `X509 - Allocation of memory failed`, `-0x2880` — and the probe
connects with the unchanged CA at `/cert/ca.crt`, the only trust input the
profile has.

What this record does **not** claim: the exact allocation that fails was not
instrumented, and no product source was changed to find it. The A/B is an
observation about one configuration symbol, which is enough to attribute the
failure and not enough to name the fix. The HA profile is unaffected because it
never takes the `mqtt_cfg_connect()` path at all — it hands the handshake to the
platform integration on the Mongoose transport (§4.6, TASK-504B), and §7.4a's
final boot proves the 16384 B default is fine for the image the device ends on.

`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096` was **not adopted**: it is the A/B
probe only. `sdkconfig.defaults`, every tracked file and the tree's `sdkconfig`
are unchanged by the drill.

#### Path (B) on the probe configuration — the behaviour 515.3 asks for

On `c_boot_tb_4096.log` (`built=06:42:44`, same restored documents):

```
[tb] ThingsBoard client initialized
[tb] Connected to ThingsBoard
Verified TLS connected with validated identity; ThingsBoard session initialization allowed
[tb_app] sync source=client
[tb_app] applied complete valid desired state: power=off brightness=45
sync --sync-complete(integration)--> online (session 1)
```

RPC and the shared-attribute channel through the ThingsBoard REST API
(`c_rpc_tb_4096_twoway.txt`; the device answers on `v1/devices/me/...`). The
starting state came from the restore, so `brightness` was already the value the
first request carried — the movement in the table is the output (`pwm_duty`),
and the shared-attribute writes then move `brightness` as well:

| Call | Result |
| --- | --- |
| start | telemetry `power=false` / `brightness=45` / `pwm_duty=0` |
| `setPower {power:true}` | `success:true`, `applied.output_active:true`, telemetry `power=true` / `pwm_duty=4500` |
| `setBrightness {brightness:45}` | `success:true`, `desired == applied` (→ `pwm_duty=4500`, unchanged because the value was already held) |
| `getState` | `success:true`, `desired == applied` with power/brightness/RGB all reported |
| `setPower {power:false}` | `success:true`, telemetry `power=false` / `pwm_duty=0` |
| shared `{power:true,brightness:25}` | device applied it: telemetry `power=true` / `brightness=25` / `pwm_duty=2500` |
| shared `{power:false,brightness:45}` | device applied it: telemetry `power=false` / `brightness=45` / `pwm_duty=0` |

An earlier probe boot in the same drill (`c_rpc_tb_4096.txt`) started at
`brightness=60` and moved it by command — `setBrightness {brightness:30}` →
`brightness=30` / `pwm_duty=6000→3000` — so the brightness path is proven
with a real change, not only with a value that was already in place.

That is connect + desired-state sync + RPC + the one-way shared-attribute
channel, end to end. **Criterion 515.3 passes for the same-tree rollback, on the
configuration the A/B identifies.** The tree's tracked default configuration
does not pass it (above).

#### Final state (515.4)

The operator's choice is the **HA profile** (§8.3.7a: it is the migration
target), so the device was returned to it from the tree's tracked defaults and
the pre-drill HA volume:

```bash
cd /home/dima/projects/hq_workspace/hq_led_lamp
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after no_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x3A0000 "$EVID/c_pre_storage.bin"      # the HA volume read back before the drill
idf.py flash -p /dev/ttyUSB1                # the HA image, already built from tracked defaults
```

`idf.py` was used without `fullclean`, so the image flashed is the TASK-514
image the drill started from; it was also copied to `c_final_ha_image.bin`
(`0bf5ea2bc94a649e…`, 1118992 B) and the slot prefix was compared byte for byte
after the read-back ("prefix equal: True"). The drill's probe build directories
(`build/tb515`, `build/tb515_4096`) were removed before the last gate run, so the
final `idf.py flash` / `monitor` pair is the repository's configured check on the
tree's own `build/` directory with no probe artifact in it — an earlier rerun with
those directories still present made `idf_monitor` report
`WARNING: Checksum mismatch between flashed and built applications`, which is the
extra ELF directories confusing its lookup, not a device fault. Final read-back
(`SHA256SUMS.final`):

| Item | Value |
| --- | --- |
| `ota_0` (0x20000) | `1833b29b2387a721…` — prefix `0bf5ea2bc94a649e…` equals the built image (checked again after the last flash: identical) |
| `otadata` (0x10000) | `8ba3b110139f4544…` — identical to the pre-drill and TASK-512 values (`ota_0` selected, entry `[0]` valid) |
| `storage` (0x3A0000) | `a5e400fe562ab5ab…` — identical to the pre-drill and TASK-512 volume |
| Build | `built=Dec 12 2026 06:27:44`, HA profile, tracked defaults (`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384`) |
| Boot (`c_final_ha_boot.log`, `c_gate_monitor.log`) | `Home Assistant session documents loaded: … endpoint='mqtts://home-assistance.local:8884' (verified TLS only)`; `availability last will … -> offline`; 3 discovery documents; `fail-off released for external verified session`; `online (session 1)` |
| Configured gate | the repository's exact command (`idf.py flash -p /dev/ttyUSB1`, 1-minute `idf.py monitor`, `! grep -q 'Backtrace:'`) → **exit 0**, 0 `Backtrace:` lines |
| Home Assistant API (`c_final_ha_state.txt`) | `binary_sensor.klc_kitchen_99_online` = `on`, `light.klc_kitchen_99_light` = `off` (D5), `sensor.klc_kitchen_99_uptime` reporting; `light.turn_on` → `on`, `light.turn_off` → `off` — the HA control round-trip works on the returned image |
| R7 transient, observed again | the first `/api/states` read immediately after the final flash returned `unavailable` for all three entities and the `uptime` sensor carried the *pre-flash* value; one state publication later (the device's nap interval) every entity was live. This is the §4.4/R7 non-retained-state gap §7.3a.6 recorded, not a failure of this drill |

#### Gates re-run after the drill (host matrix, builds, source gates)

| Gate | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — `14 project(s), 26 ctest test(s), 0 failure(s)`; the only *not run* is `ha_broker_integration_tests` (no mTLS broker in this shape), as §7.8.1 documents |
| `bash scripts/ci/profile_builds.sh` | **run, pass** — `2 built, 0 failure(s)`: thingsboard 1151920 B, homeassistant 1118992 B, both from their own clean build directories |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)` |

No secret appears in this record or in the evidence text: the drill printed no
token and no key, and every text artifact in the evidence directory was scanned
for `PRIVATE KEY`, `client.key`, `password`, a `tb_…` API key and a `Bearer …`
JWT (the only matches are a wpa_supplicant *source-file name*,
`ext_password.c`). The ThingsBoard API work read the tenant credentials from a
process environment variable, not from a command line. The binary artifacts in
that directory are firmware slots and storage volumes, which carry the device
private key and token by nature — they stay outside the repository and are
recorded by size and hash only. `git status --porcelain` shows this document as
the single change and the submodule clean; no dump, image or log was added.

#### Criteria

| # | Criterion | Result |
| --- | --- | --- |
| 515.1 | The rollback path is named explicitly | **pass** — both: (A) the TASK-512 backup restore and (B) the same-tree ThingsBoard-profile build |
| 515.2 | The restored firmware boots and reconnects to ThingsBoard with the original documents | **split** — the restore half **passes** (previous firmware bit-for-bit, original `port=8883` documents in place); the reconnect half **fails** on path (A) and on a fresh build of the tree's tracked defaults, identically, so the cause is the profile's configuration on this board and not the migration (A/B above) |
| 515.3 | Path (b): connect, desired-state sync and RPC still work | **pass on the probe configuration** — connect + `sync source=client` + `ONLINE`, four RPC round-trips and two shared-attribute syncs; **fails on the tracked default configuration** (`-0x2700`, `safe-off`) |
| 515.4 | The device ends in the agreed final state, recorded | **pass** — HA profile from tracked defaults, hashes above, gate exit 0, HA entities and control round-trip verified |
| 515.5 | The procedure and exact commands are documented, no secret, no dump committed | **pass** — this section and §8.3.7a/§8.4; the tree holds only this document, the evidence stays outside it |

**Deviation from the definition of done, stated plainly.** The DoD wants the
rollback path demonstrated with log evidence. Path (A) is demonstrated as a
*restore*: the previous firmware and its documents come back exactly, and the
device then refuses the verified session for a reason that the same-tree build
reproduces with the tree's own tracked defaults. Path (B) demonstrates the
*same-tree rollback behaviour* completely — connect, sync, RPC, attributes — but
only on `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096`. So the honest result is: the
return path exists and is exercised, the target behaviour is intact, and the
ThingsBoard profile's **default configuration** does not reach ThingsBoard on
this board. That is a pre-existing defect of the profile D1 keeps buildable, it
is handed to §8.4 as its own task, and D1 must not close on the assumption that
the TB profile works as shipped.

### 7.5 What the automated gates do *not* cover

Status column: the latest task that actually ran the gate (TASK-511 for the
build/host rows, TASK-500 for the HIL rows).

| Gate | Owner | Status |
| --- | --- | --- |
| Host matrix (14 projects, 26 CTest tests) | TASK-511 / every task | **run, pass** at TASK-511 through `scripts/ci/host_matrix.sh`, 0 failures: `lamp_control` 1, `app_config` 2, `app_state` 2, `device_identity` 1, `lamp_fs` 1, `mqtt_cfg` 2 (incl. the TLS integration suite), `network_manager` 1, `network_manager/concurrency` 1, `tb_application` 3 (incl. the broker suite), `ha_application` 5 (incl. the mTLS broker suite, §7.7), `ha_migration` 1 (TASK-509: the generated document set against the real `app_config`/`mqtt_cfg` validators), `wifi_provisioning_manager` 2, `ota_manager` 3, `factory_reset` 1. In CI the product mTLS suite is the one test that reports *Skipped* (§7.8.1) |
| ESP32 build (`bash scripts/ci/profile_builds.sh`, i.e. `idf.py fullclean && idf.py build` per profile) | TASK-511 / every task | **run, pass** (`exit 0`) at TASK-511 for **both** profiles, each from a fullclean tree with its own build directory and `sdkconfig`: `-DHQ_PROFILE=thingsboard` (`kitchen_led_controller.bin` 1151920 B) and `-DHQ_PROFILE=homeassistant` (1118976 B); the only compiler warning in either is the pre-existing platform one, `captive_dns_server.c:34: 'be16' defined but not used` |
| `python3 server/scripts/test_pki.py` | TASK-508 / TASK-509 | **run, pass** at TASK-511 (inside the host matrix), 6 tests |
| Local mTLS broker suite (TASK-510) | TASK-510 / TASK-511 | **run, pass** at TASK-511 with the §7.7 listener and the operator certificate set (`ha_broker_integration_tests` Passed 6.21 s); **exits 77** (ctest *Skipped*, listed as NOT RUN in the matrix summary) both without a broker and without certificate material, so the CI run with no mTLS broker is green without passing silently |
| `python3 scripts/ci/check_migration_gates.py` | TASK-511 / TASK-516 | **run, pass** at TASK-511: `== 0 failure(s)`, including the new gates 5–7 (§7.8.1). The README pin gate failed on the untouched tree (§1) and is green since this task corrected the pin line |
| HIL TASK-512–TASK-515 | operator | all four **run on 2026-12-12**: TASK-512 **pass** (§7.1a), TASK-513 **pass** (§7.2a), TASK-514 **pass** after a product fix (§7.3a), TASK-515 **pass with a recorded deviation** (§7.4a) — the restore half of 515.2 and the tracked-default configuration of 515.3 fail on a pre-existing ThingsBoard-profile defect, handed to §8.4 |

### 7.6 What TASK-500 did run on the device (and what it did not)

TASK-500 executed the repository's configured flash + monitor smoke check
(`idf.py flash -p /dev/ttyUSB1`, then a 1-minute `idf.py monitor` into
`/tmp/hq_led_lamp_esp.log`, then `! grep -q 'Backtrace:'`). Result: **pass** —
`MONITOR_CHECK_EXIT=0`, no `Backtrace:` line. That check is a smoke test only.

It is **not** a substitute for TASK-512: the image it flashed is the current
ThingsBoard profile (TASK-502 has not created the HA profile yet), it uses
whatever documents the device already carried, and it produces none of the
evidence §7.1–§7.4 demand (backups, mTLS connect, discovery registration,
command round-trips, availability, rollback).

Two honest observations from that boot log, both pre-existing and unrelated to
this document (which changes no code):

* The gate sequence behaves as documented at this revision:
  `boot -> filesystem -> configuration -> network -> tls -> safe-off`, with the
  bounded retry re-entering `tls` (5 attempts), and every failure forcing the
  output off. That is the product behaviour the HA profile must preserve.
* The device's current storage points the broker document at
  `mqtts://home-assistance.local:8883` and the TLS handshake fails with
  `X509 - Certificate verification failed` / `-0x2700`, so the retry budget is
  spent and the machine parks `safe-off`. The stack verified and then rejected
  the broker certificate — it did not fall back to plaintext. TASK-512 must
  re-provision the certificates and the HA broker document (D6/TASK-508) before
  its own acceptance run; that handshake failure is exactly the **R3** lock-out
  the provisioning channel exists to resolve.

**That lock-out is resolved.** TASK-512 re-provisioned the certificate material
and the HA broker document, and closed the R3 gap on the target: the same
board now completes the verified mTLS handshake and reaches `ONLINE` (§7.1a).

### 7.7 TASK-510 — the product mTLS broker integration test

`tests/ha_application/ha_broker_integration_test.c`
(`ha_broker_integration_tests`) is the product-level counterpart of the
platform broker suites. It drives the real Home Assistant application through
the real platform integration and the real Mongoose transport against a local
TLS broker that demands a client certificate:

| Step | Product call sequence |
| --- | --- |
| 1 | `mqtt_cfg_get_integration_params()` (TASK-504B) reads and validates `/config/mqtt.json`; that export is the **only** source of the endpoint and the `/cert` paths, so a product path supplying anything else fails here |
| 2 | `hq_integration_init()` applies that export through `mqtt_config_apply_verified()` and owns the single session |
| 3 | `ha_application_init()` receives the real `hq_integration_status` / `hq_integration_publish_state` operations and `hq_integration_on_command()` registers the command handler — the calls `main/session_homeassistant.c` makes |
| 4 | on `HQ_INTEGRATION_CONNECTION_READY`: `mqtt_cfg_release_for_external_session()` then `ha_application_on_connected()`, the TASK-506A release of the fail-off barrier |

Assertions are product-specific and made on the wire by a second, verified
mTLS observer connection: accepted `set_brightness` / `set_light` commands, the
correlated answer on `.../cmd/<name>/res`, the resulting `.../state` document
(`light.on`, `light.brightness`, `pwm_duty`, `connection_state`), a rejected
out-of-range brightness answered with `ok:false` and leaving the lamp
untouched, no product state publication while the session is down, the release
refused when the parameters were never exported, and the applied transport
equal to the verified snapshot (TLS on, `skip_verify` off, the exported `/cert`
paths, no unverified-TLS fallback).

Verified mutual TLS, discovery, availability and last-will behaviour, and the
unknown-CA / hostname-mismatch / plaintext-to-TLS rejections, are **not**
duplicated here: they belong to the platform suites
(`tests/hq_homeassistant/ha_mtls_broker_test.c` and neighbours, TASK-034) and
to `tests/mqtt_cfg/mqtt_cfg_tls_it_test.c`.

#### Broker for a local run

The listener must present the `server.crt` of the operator certificate set and
require a client certificate (`require_certificate true`), which is what makes
step 2 a real mTLS handshake. With the certificate set in
`/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209` (test material
outside the repository):

```bash
CERT_DIR=/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209
mkdir -p /tmp/hq_ha_it && cat > /tmp/hq_ha_it/mosquitto.conf <<EOF
listener 8886 127.0.0.1
allow_anonymous true
cafile $CERT_DIR/ca.crt
certfile $CERT_DIR/server.crt
keyfile $CERT_DIR/server.key
require_certificate true
use_identity_as_username false
EOF
mosquitto -c /tmp/hq_ha_it/mosquitto.conf -d
```

Then build and run the suite (the default endpoint is
`mqtts://localhost:8886`, matching the listener above):

```bash
cmake -S tests/ha_application -B build/host-tests/ha_application
cmake --build build/host-tests/ha_application --parallel
HQ_HA_IT_CERT_DIR="$CERT_DIR" \
  ctest --test-dir build/host-tests/ha_application \
        -R ha_broker_integration_tests --output-on-failure
```

Environment variables (all optional; nothing is compiled in):

| Variable | Meaning | Default |
| --- | --- | --- |
| `HQ_HA_IT_CERT_DIR` | directory of the certificate set (`ca.crt`, `client.crt`, `client.key`) | empty → the suite skips |
| `HQ_HA_IT_CA` / `HQ_HA_IT_CLIENT_CERT` / `HQ_HA_IT_CLIENT_KEY` | override one PEM path | `$HQ_HA_IT_CERT_DIR/<file>` |
| `HQ_HA_IT_BROKER_URL` | endpoint of the mTLS listener | `mqtts://localhost:8886` |

The certificate bytes are read straight into the suite's own LittleFS volume,
exactly like the device certificate store; no key is printed, logged or copied
into the repository (see §10 of `TESTING.md` and the custody rules of TASK-508).
With no reachable broker, or no certificate set, the binary prints the reason
and exits **77**, which ctest reports as *Skipped* (`SKIP_RETURN_CODE 77`) —
never as a pass. That is why the CI host matrix runs it without an mTLS broker
and still stays green.

Recorded at TASK-510: the suite **passes** (4 cases, 0 failures) against the
broker command above, and **exits 77** both without a broker and without
certificate material.

### 7.8 TASK-511 — CI for the dual profiles

The workflow `.github/workflows/build.yml` no longer holds the commands it
runs; both jobs call a script under `scripts/ci/`, and the same scripts are the
recorded local equivalent (`TESTING.md` §9). A local verification and a CI run
therefore execute the same commands, and the workflow cannot drift away from
what was verified here.

| CI job | Runs | What it covers |
| --- | --- | --- |
| `build-esp32` | `scripts/ci/profile_builds.sh` | **both** product profiles from a fullclean tree, each in its own build directory and its own `sdkconfig`: `-DHQ_PROFILE=thingsboard` (the default, `defconfig/kitchen_led_controller.defconfig`) and `-DHQ_PROFILE=homeassistant` (`defconfig/kitchen_led_controller_ha.defconfig`). The profile→defconfig mapping lives in the script, so "every profile" cannot silently mean one of them (gate 6 of `check_migration_gates.py` asserts the mapping). The job runs on every push, pull request and dispatch, which covers — and exceeds — the defconfig and submodule-pointer changes D7 asks for |
| `host-tests` | `scripts/ci/host_matrix.sh` | **every** host project below `tests/`, discovered from the tree rather than listed (14 projects, 26 CTest tests), each configured, built and run with `ctest`; then `server/scripts/test_pki.py`, `provision_ha_device.py --self-test` (TASK-508) and `generate_ha_payload.py --self-test` (TASK-509). `kconfiglib` is installed here as well (TASK-416), in a venv because the runner's `python3` is externally managed |
| `host-tests` | `scripts/ci/check_migration_gates.py` | the source-level gates of §6, extended by this task: the host matrix is compared with the tree through `host_matrix.sh --list`, **both** profile closures are pinned (§7.8.1), and the workflow itself is checked for secret material and hardware-dependent steps |

Broker-dependent suites keep their skip semantics inside the matrix: a test
registered with `SKIP_RETURN_CODE 77` reports *Skipped*, which the matrix
summary lists as **NOT RUN**. `tests/tb_application`'s broker suite runs in CI
because the job starts `mosquitto` on `127.0.0.1:1884`;
`tests/ha_application`'s product mTLS suite (§7.7) does **not** run there — CI
has no operator certificate material — and the platform's own
transport/discovery/last-will behaviour stays with the platform job
(`platform/hq_platform/scripts/validate_broker_integration_tests.sh`), not
duplicated here.

#### 7.8.1 Recorded gates at TASK-511

| Gate | Result | Evidence |
| --- | --- | --- |
| `bash scripts/ci/profile_builds.sh` (both profiles) | **run, pass** | `PASS: thingsboard -> …/kitchen_led_controller.bin (1151920 bytes)`, `PASS: homeassistant -> …/kitchen_led_controller.bin (1118976 bytes)`, `== PROFILE BUILD SUMMARY: 2 built, 0 failure(s)` |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — 14 projects, 26 CTest tests, 0 failures | per project: `lamp_control` 1, `app_config` 2, `app_state` 2, `device_identity` 1, `lamp_fs` 1, `mqtt_cfg` 2, `network_manager` 1, `network_manager/concurrency` 1, `tb_application` 3, `ha_application` 5, `ha_migration` 1, `wifi_provisioning_manager` 2, `ota_manager` 3, `factory_reset` 1; plus `PASS: PKI tooling tests` and both manufacturing self-tests |
| The same matrix with `TB_IT_MQTT_URL` and `HQ_HA_IT_CERT_DIR` set | **run, pass** — 0 failures, nothing skipped | `ha_broker_integration_tests` **Passed 6.21 s** against the §7.7 listener and the operator certificate set (material outside the repository; no key printed) |
| The same matrix without that material (the CI shape) | **run, pass** — 0 failures, 1 test **not run** | summary line `Not run (1 test(s), no broker or no operator material): - tests/ha_application: ha_broker_integration_tests` |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)` | includes the new gates 5–7 at the end of this task; the README pin gate that failed at §1 is now green because the pin line matches the gitlink `0ac5328b02ff` |
| The GitHub workflow itself | **not run** — no GitHub runner in this environment | the workflow is static-checked (YAML parses; every command it runs was executed locally above; gate 7 asserts it holds no divergent copy, no secret and no device step) |
| `flash`/`monitor`/`Backtrace:`/OTA HIL | **not run** as a gate | manual, device-dependent stages TASK-512–TASK-515, run by the operator on the target (§7.1a–§7.4a) and never by the workflow: it has no hardware step by design, and gate 7 fails if one is added |

No secret material and no hardware-dependent step is in the workflow: gate 7
rejects a private-key block, `HQ_HA_TOKEN`, the certificate-directory path,
`/dev/tty*`, an `idf.py flash`/`monitor` invocation and `esptool` in the
workflow file.

## 8. Open items this document hands to later tasks

### 8.1 Product tasks

| Item | Task |
| --- | --- |
| Gate the `APP_STATE_SYNC` / `APP_EVENT_SYNC_*` aliases in `components/app_state` for the HA profile (§2.1) | TASK-502 / TASK-503A |
| Add `defconfig/kitchen_led_controller_ha.defconfig` and the D7 selection | TASK-502 |
| Create `main/session.h` / `session_thingsboard.c` (no behaviour change) | TASK-503 / TASK-503A |
| Create `components/ha_application` (state document; commands; D5 initial state) | TASK-504 / TASK-504A |
| Add `mqtt_cfg_get_integration_params()` / `mqtt_cfg_release_for_external_session()` (D8) — **done**, see §3.3a | TASK-504B |
| Prove the platform light-discovery conformance, no duplicate entity (D2) | TASK-505 |
| Add `main/session_homeassistant.c`, the gate order of §4.6 and the READY-triggered release — **done**, see §4.6a | TASK-506 / TASK-506A |
| Document the manual OTA of D3 (c) and keep `tb_ota_manager` out of the HA profile — **done**, see §4.6b | TASK-507 |
| Add `scripts/manufacturing/provision_ha_device.py` (D6) and the custody rules | TASK-508 |
| Add the document migration generator, its host test and the backup/rollback procedure (R5) — **done**, see §8.3 | TASK-509 |
| Add the product-level mTLS broker test incl. the D8 release — **done**, see §7.7 | TASK-510 |
| Build both profiles in CI and pin both symbol closures — **done**, see §7.8 | TASK-511 |

### 8.2 Platform tasks to raise (never edit the submodule)

| Item | Trigger |
| --- | --- |
| A retained publish path in `hq_mqtt` (`mqtt_app_post_data*` with retain, or a retain field on `mqtt_cmd_t`), so the state, discovery **and `online` availability** documents are retained as `contracts/mqtt.asyncapi.yaml` and `docs/CONTRACTS.md` claim (R7, §4.4) | **TASK-514 confirmed the gap on-device** (§7.3a.6): a fresh verified subscriber received the retained will `offline` but neither the discovery documents nor the state, and the `online` of a live device is not retained either |
| `hq_ota_http` wiring for an OTA trigger without ThingsBoard | only if D3 moves from (c) to (a) |
| **The MQTT command queue must not be built on the FreeRTOS timer task.** `mqtt_queue_cmd()` (`0ac5328:src/connectivity/hq_mqtt/mqtt_app.c:719–724`) declares a ~1.8 KiB `mqtt_cmd_t` (256 B topic + 1536 B payload) as a stack local and is called from every software-timer callback, so it needs the timer task's stack. TASK-507 had to raise `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH` to 4096 in the product `sdkconfig.defaults` to stop the HA image boot-looping with `A stack overflow in task Tmr Svc` (§4.6b). The platform fix is either a static/queued command buffer (no large frame in the callback) or a smaller `CONFIG_MQTT_APP_MESSAGE_MAX_LEN`, so no consumer has to size a FreeRTOS kernel task to a platform data structure | reproduced on the target by TASK-507 — raise as its own platform task |

### 8.3 Data migration and rollback procedure (TASK-509; executed by TASK-512/515)

TASK-509 provides the document half of the migration and this procedure; the
on-device execution and its evidence belong to TASK-512 (migration) and
TASK-515 (rollback drill). Nothing here is run automatically: every step needs
the attached device and operator-local material.

#### 8.3.1 What actually changes (and what must not)

The two profiles differ in exactly two artifacts: the **firmware image** and
one **document**.

| Artifact | ThingsBoard → HA | Tool |
| --- | --- | --- |
| `/config/mqtt.json` | **rewritten**: `auth_mode: "mtls"`, port `8884`, `/cert/device.{crt,key}` | `scripts/manufacturing/generate_ha_payload.py` (this task) and `provision_ha_device.py` (TASK-508) |
| `/cert/ca.crt`, `/cert/device.crt`, `/cert/device.key` | **installed** (the HA profile authenticates with a client certificate, not a token) | `scripts/manufacturing/provision_ha_device.py` |
| `/config/device.json` | **unchanged** — schema 2, `integration_id` is the device identity of both profiles | none |
| `/config/manufacturing.json` | **unchanged** — credential mode is not a profile property | none |
| `/config/identity.json` | **unchanged, never read** — the ThingsBoard access-token record; the HA profile ignores it, and keeping it is what makes the rollback a document restore | none |
| `/config/provisioning.json` | **unchanged, never read** — the ThingsBoard bootstrap enrollment record | none |
| `ota_0` / `ota_1` image | **replaced** by the HA-profile build | `idf.py -DHQ_PROFILE=homeassistant build` + `idf.py flash` |

That split is asserted, not assumed: `tests/ha_migration` feeds the generated
documents to the real C validators (`app_config_validate_device_json()`,
`app_config_load_device()`, `app_config_load_manufacturing()`,
`mqtt_cfg_load()`, `mqtt_cfg_get_integration_params()`) and shows that the
stored schema-2 device document is accepted unchanged and that a schema-1
document (the envelope with the retired ThingsBoard-specific member) is refused
with `APP_CONFIG_ERR_MIGRATION` and left byte-identical on the volume.

#### 8.3.2 Backup location policy

* Backups go to an **operator-local directory outside this repository**, one
  directory per migration, e.g.
  `/home/dima/projects/hq_workspace/backups/klc-<serial>-<UTC-timestamp>/`.
  Nothing under the repository tree is acceptable: `generate_ha_payload.py`
  refuses a payload/image path inside the repository (`--payload-dir`,
  `--storage-image`, `--sample-json`), the same rule `provision_ha_device.py`
  already enforces for `--cert-dir`.
* The dumps are **secret-bearing**: they contain the ThingsBoard access token,
  the device private key and the Wi-Fi credential. Never commit them, never
  copy them into a served directory, never paste their content into a task
  record — record **sizes and SHA-256** only. `.gitignore` already refuses
  `*.bin`, `*.key`, `*.pem`; keep the dumps out of the tree anyway.
* `git status --porcelain` in the repository must stay clean after the backup
  step (nothing of the backup is tracked).

#### 8.3.3 Step 0 — record the baseline

```bash
cd /home/dima/projects/hq_workspace/hq_led_lamp
git rev-parse HEAD                       # parent HEAD
git ls-files -s platform/hq_platform     # recorded gitlink
git -C platform/hq_platform rev-parse HEAD   # checked-out submodule revision
git status --porcelain                   # must print nothing
```

Record the three revisions and the running firmware (the boot log line
`Firmware: title=kitchen_led_controller version=<v> partition=<slot>`) in the
task record. Also record the `integration_id` — the migration reuses it
unchanged, so it must be read once and compared afterwards:

```bash
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    read_flash 0x3A0000 0x60000 /tmp/klc_storage_readback.littlefs
/tmp/littlefs_util --unpack /tmp/klc_storage_readback.littlefs \
    --out /tmp/klc_storage_readback
cat /tmp/klc_storage_readback/config/device.json
```

#### 8.3.4 Step 1 — back up first (both OTA slots plus the storage dump)

Nothing is written to the device before this step is complete and verified.
Stop `idf.py monitor` first: the port must be free.

```bash
BACKUP=/home/dima/projects/hq_workspace/backups/klc-$(date -u +%Y%m%dT%H%M%SZ)
mkdir -p "$BACKUP"

# Both OTA application slots (partitions.csv: 0x20000 / 0x1E0000, 0x1C0000 each)
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    read_flash 0x20000 0x1C0000 "$BACKUP/klc_ota_0.bin"
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    read_flash 0x1E0000 0x1C0000 "$BACKUP/klc_ota_1.bin"

# The storage partition: every document and the /cert material
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    read_flash 0x3A0000 0x60000 "$BACKUP/klc_storage.bin"

# The OTA-data sector, so a restore can reproduce the boot-slot selection
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    read_flash 0x10000 0x2000 "$BACKUP/klc_otadata.bin"
```

Verify the backup before touching anything else:

```bash
cd "$BACKUP"
sha256sum klc_ota_0.bin klc_ota_1.bin klc_storage.bin klc_otadata.bin \
    | tee SHA256SUMS
ls -l klc_ota_0.bin klc_ota_1.bin klc_storage.bin klc_otadata.bin
# 1792 KiB / 1792 KiB / 384 KiB / 8 KiB — sizes must match exactly
```

The two slot images must differ in the application header, and the slot named
by the boot log's `partition=` line must be the one the running image came
from; a slot that reads back all `0xff` was never written and is not a usable
rollback target. Record the sizes and hashes in the task record.

#### 8.3.4a What TASK-512 executed (the on-device run of §8.3.3–§8.3.6)

§8.3.3–§8.3.6 are the procedure; §7.1a is the evidence. The executed sequence,
with the deviations the run needed:

1. §8.3.3 baseline recorded (parent HEAD `34ab828`, gitlink and submodule
   `0ac5328b02ff`, both worktrees clean). The `integration_id` read from the
   unpacked `device.json` is `klc-kitchen-99`, so `--client-id` was passed
   explicitly with that value in step 2a.
2. §8.3.4 backups taken into
   `/home/dima/projects/hq_workspace/backups/klc-20261212T013322Z/` and
   verified with `sha256sum -c` — **before** any write. The storage read-back
   for the next step is the backup itself (`klc_storage.bin` copied to
   `/tmp/klc_storage_readback.littlefs`), so §8.3.3's extra `read_flash` of
   `0x3A0000` is not repeated.
3. §8.3.5 step 2a and 2b with `--skip-flash` and `--littlefs-tool
   /home/dima/projects/hq_workspace/littlefs_util` (it is installed outside
   the repository, so it is not on `PATH`), then the single `write_flash` of
   step 2b's output at `0x3A0000`. Step 2b reported "no change" because 2a had
   already written the HA document — running both is still correct and its
   report proves the two tools agree on the same bytes.
4. §8.3.6 with the HA profile selected per build (`-DHQ_PROFILE=homeassistant`,
   so the default profile of the tree stays ThingsBoard for TASK-515), then the
   configured flash + 1-minute monitor check and the OTA confirmation capture.

One thing the procedure does not cover and the run had to add: the read-back of
the **final** `otadata` after the last `idf.py flash`. `ota_data_initial.bin`
re-points the selection at `ota_0` and erases the second entry again, so any
slot state staged for the OTA evidence is gone afterwards. That is expected
(§8.3.4's warning), but it means the OTA confirmation evidence must be captured
**before** the last `idf.py flash`, or on the image that `idf.py flash` left
behind — the latter boots `VALID` and cannot produce `PENDING_VERIFY` at all.

#### 8.3.5 Step 2 — provision the documents (certificates first, then the switch)

The D6 channel installs `/cert/*` and the HA broker document; the migration
generator then proves that only `/config/mqtt.json` differs and that the
ThingsBoard records are byte-identical afterwards.

```bash
cd /home/dima/projects/hq_workspace/hq_led_lamp

# 2a. Install the device certificate material into a copy of the read-back.
python3 scripts/manufacturing/provision_ha_device.py \
    --cert-dir /home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209 \
    --client-id klc-kitchen-01 \
    --existing-image /tmp/klc_storage_readback.littlefs \
    --storage-image /tmp/klc_ha_storage.littlefs \
    --skip-flash

# 2b. Migrate the documents on that image and print the redacted report.
python3 scripts/manufacturing/generate_ha_payload.py \
    --existing-image /tmp/klc_ha_storage.littlefs \
    --storage-image /tmp/klc_ha_storage.littlefs \
    --skip-flash
```

`--client-id` may be omitted: the generator then reuses the schema-2 device
document's `integration_id` unchanged (which is why step 0 records it). Expected
report shape (paths, sizes and checksum prefixes only — no key material):

```
device.json: schema 2, integration_id='klc-kitchen-01' (unchanged)
migration payload:
  /config/mqtt.json       255 B  sha256:bb6a91ca523ee2d1
  preserved untouched: /config/device.json (126 B)
  preserved untouched: /config/manufacturing.json (65 B)
  preserved untouched: /config/identity.json (present, content not read)
  preserved untouched: /config/provisioning.json (present, content not read)
mqtt.json: schema 1, auth_mode=mtls, hostname=home-assistance.local, port=8884, skip_verify=false
```

A schema-1 device document stops the run with
`error: device.json: document rejected: migration`; a document that is missing
from the read-back stops it with `is missing from … the device was never
provisioned with the ThingsBoard documents`. Neither case writes anything.

Write the migrated storage image at the `storage` partition offset:

```bash
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x3A0000 /tmp/klc_ha_storage.littlefs
```

(or omit `--skip-flash` in step 2b and let the generator write it; both do the
same `write_flash` at `0x3A0000`).

#### 8.3.6 Step 3 — flash the HA-profile build and verify the boot

```bash
source /home/dima/projects/esp-idf/export.sh
cd /home/dima/projects/hq_workspace/hq_led_lamp
idf.py -DHQ_PROFILE=homeassistant fullclean
idf.py -DHQ_PROFILE=homeassistant build
idf.py -p /dev/ttyUSB1 flash
timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/hq_led_lamp_esp.log
cat /tmp/hq_led_lamp_esp.log
! grep -q 'Backtrace:' /tmp/hq_led_lamp_esp.log
```

The boot must walk `FILESYSTEM → CONFIGURATION → NETWORK → TLS → ONLINE` with
no SYNC stage, log `integration='klc-kitchen-01'` (the unchanged
`integration_id`), reach `verified TLS connected` against
`mqtts://home-assistance.local:8884`, and confirm the image only **after**
`ONLINE` (§4.6b, TASK-512 acceptance criteria §7.1). The lamp stays off until
the first Home Assistant command (D5).

#### 8.3.7 Rollback

Two paths exist; TASK-515 picks one, executes it and records which one.

**(A) Restore the backed-up firmware and storage (the exact pre-migration
device).**

```bash
BACKUP=/home/dima/projects/hq_workspace/backups/klc-<timestamp>   # step 1
cd "$BACKUP" && sha256sum -c SHA256SUMS          # the backup is intact

# Both application slots, the storage partition and the OTA-data sector.
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000  klc_ota_0.bin \
    0x1E0000 klc_ota_1.bin \
    0x3A0000 klc_storage.bin \
    0x10000  klc_otadata.bin
```

`0x10000 klc_otadata.bin` is what re-selects the slot that was running before
the migration; without it the bootloader uses whatever `idf.py flash` left
behind (`ota_0`, `VALID`). Then verify:

```bash
cd /home/dima/projects/hq_workspace/hq_led_lamp
timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/klc_rollback.log
grep 'Firmware:' /tmp/klc_rollback.log         # version/partition of the OLD image
grep -E "mqtt_cfg: loaded mqtt.json" /tmp/klc_rollback.log   # port=8883, auth_mode=1
grep -E "ThingsBoard|synchroniz" /tmp/klc_rollback.log        # TB connect + sync
! grep -q 'Backtrace:' /tmp/klc_rollback.log
```

The verification step is mandatory: the version line must be the pre-migration
version, `mqtt_cfg` must report the restored document (`hostname`/`port=8883`,
`auth_mode=3` = `runtime` — the mode this device's ThingsBoard document
actually carries, see §8.3.7a; `auth_mode=1` = `access_token` is the other
legitimate value, and a document reporting `auth_mode=2` = `mtls` means the HA
document is still on the volume), the ThingsBoard session must connect and reach
the desired-state synchronization, and no `Backtrace:` may appear. Restore the
storage dump **before** rebooting, otherwise the HA broker document (`port=8884`,
`auth_mode=mtls`) is still on the volume and the ThingsBoard image fails its TLS
gate (that mismatch is risk R5).

**(B) Factory reset, then re-provision ThingsBoard.**

If the storage dump is unusable (or the operator wants a clean device), the
in-band reset of §2.4 row 4 is the recovery path:

1. Hold the factory-reset button (default GPIO0) for `CONFIG_KLC_FACTORY_RESET_HOLD_MS`
   (5 s). `factory_reset_erase()` blinks the lamp, forces the output off, erases
   the saved Wi-Fi credential and clears `/state`, then restarts. The documents
   under `/config` and `/cert` are **not** touched by the reset.
2. Flash the ThingsBoard-profile image from the same tree (D1 keeps it
   buildable): `idf.py fullclean && idf.py build && idf.py -p /dev/ttyUSB1 flash`.
3. The device comes up with no saved credential, so the NETWORK gate hands over
   to the provisioning portal (PROVISIONING). Re-provision Wi-Fi through the
   portal, then restore the ThingsBoard documents — either from the step 1
   storage dump, or by re-running the ThingsBoard provisioning flow:

   ```bash
   # from the storage backup (only /config/mqtt.json, identity.json and
   # provisioning.json are needed; the HA /cert material may stay)
   python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
       --before default_reset --after hard_reset write_flash \
       --flash_mode dio --flash_size 4MB --flash_freq 40m \
       0x3A0000 "$BACKUP/klc_storage.bin"
   ```
4. Verify as in path (A): version line, `mqtt_cfg: loaded mqtt.json … port=8883`,
   ThingsBoard connect + desired-state sync, no `Backtrace:`.

#### 8.3.7a What TASK-515 executed (the on-device rollback drill)

§8.3.7 is the procedure; §7.4a is the evidence. Both paths were executed on
2026-12-12. `EVID` is the operator-local evidence directory
`/home/dima/projects/hq_workspace/backups/klc-515c-20261212T054004Z/` and
`$B512` is the TASK-512 backup directory — neither is in the repository.

```bash
source /home/dima/projects/esp-idf/export.sh
cd /home/dima/projects/hq_workspace/hq_led_lamp
B512=/home/dima/projects/hq_workspace/backups/klc-20261212T013322Z
EVID=/home/dima/projects/hq_workspace/backups/klc-515c-20261212T054004Z

# 0. Read back and hash the state the drill starts from, before any write (§8.3.4).
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 read_flash 0x3A0000 0x60000 "$EVID/c_pre_storage.bin"
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 read_flash 0x10000  0x2000  "$EVID/c_pre_otadata.bin"
sha256sum "$EVID"/c_pre_*.bin | tee "$EVID/c_pre_hashes.txt"

# 1. Path (A) — restore the previous firmware and its documents, verbatim §8.3.7(A).
(cd "$B512" && sha256sum -c SHA256SUMS) | tee "$EVID/c_b512_verify.txt"
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000  "$B512/klc_ota_0.bin" \
    0x1E0000 "$B512/klc_ota_1.bin" \
    0x3A0000 "$B512/klc_storage.bin" \
    0x10000  "$B512/klc_otadata.bin"
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/a_restored_boot.log" 55
grep -aE "Firmware:|mqtt_cfg: loaded|\[tb\]|X509|handshake|safe-off" "$EVID/a_restored_boot.log"

# 2. Path (B) — the ThingsBoard-profile image from the same tree, tracked defaults.
#    Its own build directory and sdkconfig: the HA image is not disturbed.
idf.py -B build/tb515 -DSDKCONFIG=build/tb515/sdkconfig -DHQ_PROFILE=thingsboard fullclean
idf.py -B build/tb515 -DSDKCONFIG=build/tb515/sdkconfig -DHQ_PROFILE=thingsboard build
cp build/tb515/sdkconfig "$EVID/c_sdkconfig_tb_tracked.sdkconfig"
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000 build/tb515/kitchen_led_controller.bin
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/c_boot_tb_tracked.log" 45

# 2b. The discriminator probe: the same build with one symbol changed, from an
#     UNTRACKED copy of the defaults (sdkconfig.defaults is not edited).
cp sdkconfig.defaults /tmp/klc515c_defaults_4096
printf 'CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096\n' >> /tmp/klc515c_defaults_4096
idf.py -B build/tb515_4096 -DSDKCONFIG=build/tb515_4096/sdkconfig \
    -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/klc515c_defaults_4096" \
    -DHQ_PROFILE=thingsboard fullclean
idf.py -B build/tb515_4096 -DSDKCONFIG=build/tb515_4096/sdkconfig \
    -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/klc515c_defaults_4096" \
    -DHQ_PROFILE=thingsboard build
diff <(grep -v '^#' "$EVID/c_sdkconfig_tb_tracked.sdkconfig") \
     <(grep -v '^#' build/tb515_4096/sdkconfig)      # 2 lines: that one symbol
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after hard_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x20000 build/tb515_4096/kitchen_led_controller.bin
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/c_boot_tb_4096.log" 45
# RPC / shared-attribute round-trips: c_rpc_tb_4096_twoway.txt (§7.4a table)

# 3. Final state — the pre-drill HA volume and the TASK-514 HA image, tree defaults.
python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
    --before default_reset --after no_reset write_flash \
    --flash_mode dio --flash_size 4MB --flash_freq 40m \
    0x3A0000 "$EVID/c_pre_storage.bin"
idf.py flash -p /dev/ttyUSB1          # no fullclean: the accepted HA image, unchanged
python3 /tmp/klc515_capture.py /dev/ttyUSB1 "$EVID/c_final_ha_boot.log" 45
idf.py flash -p /dev/ttyUSB1 && { if timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/hq_led_lamp_esp.log 2>&1; then :; else status=$?; [ "$status" -eq 124 ]; fi; } && cat /tmp/hq_led_lamp_esp.log && ! grep -q 'Backtrace:' /tmp/hq_led_lamp_esp.log
```

Four things the drill had to add to §8.3.7, recorded so the next operator does
not rediscover them:

1. **`/tmp/klc515_capture.py` is needed, not bare `idf.py monitor`.** The
   capture script opens the port, pulses `RTS` and reads for N seconds (§7.3a and
   `AGENTS.md` explain why: a reader started *after* the reset loses the ROM
   banner and the `Firmware:` line, and the rollback verification is precisely
   about those two lines).
2. **The restored ThingsBoard document reports `auth_mode=3`, not `1`.** The
   `grep` predicate §8.3.7 used to print (`port=8883 auth_mode=1`) does **not**
   match this device: its `/config/mqtt.json` carries `"auth_mode":"runtime"`
   (`MQTT_CFG_AUTH_RUNTIME` = 3, `components/mqtt_cfg/include/*.h:204`), because
   the token is supplied by the client runtime rather than read from the
   document. §8.3.7 is corrected accordingly. The meaningful predicate is
   `port=8883` plus a mode that is **not** `2` (`mtls`), which is what tells a
   restored ThingsBoard volume from a still-HA one.
3. **Restoring is not the same as reconnecting, on this board.** Path (A)
   restores the previous firmware and documents exactly, and *then* fails the
   verified handshake with `X509 - Certificate verification failed` /
   `-0x2700` / `safe-off` — and a fresh build of the same tree at its tracked
   defaults fails identically. The drill therefore built one probe image that
   differs from the tracked configuration in a single symbol
   (`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`), and that image connects, syncs, answers
   RPC and follows shared attributes. So the same-tree rollback is real, and the
   profile's shipped configuration is what does not work on this board.
4. **The final state does not need a re-provision.** Because path (A) restored
   the ThingsBoard documents and the drill read the HA volume back before
   overwriting it, returning is one `write_flash` of that read-back plus the
   already-built HA image. Re-running `provision_ha_device.py` would produce the
   same volume (`a5e400fe562ab5ab…` both ways, §8.3.7a of the earlier attempt),
   but it is not needed here and adds a failure mode.

`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096` is **not** part of the tree: the drill
used it only as the A/B probe, `sdkconfig.defaults` was never edited, the probe
defaults file lives in `/tmp`, and the device ends on the tracked configuration
(§7.4a, final read-back).

#### 8.3.8 `factory_reset` semantics under both document sets

The reset is unchanged by the migration and is the last-resort recovery signal
(§2.4 row 4):

* after a reset the saved Wi-Fi credential is gone, so the device returns to
  **PROVISIONING** and the portal comes up — verified on the host by
  `tests/ha_migration` (`wifi_config_load()` reports no credential after the
  erase, which is the predicate the platform fallback controller and the
  product NETWORK gate read);
* **neither broker document is trusted** afterwards: a stored `mqtt.json`
  (HA or ThingsBoard) alone authorizes nothing. There is no session, no applied
  verified transport, the fail-off barrier stays latched, and
  `mqtt_cfg_release_for_external_session()` refuses
  (`MQTT_CFG_ERR_NOT_APPLIED`) even if the transport falsely reports
  "connected". A broker document that fails the verified-TLS policy is refused
  and latches the fail-off;
* the reset deletes no document, so the rollback stays a matter of restoring the
  document set and the image — it is never a re-identification of the device.

#### 8.3.9 What this procedure never does

No step prints, copies or commits key material or a token; the provisioning and
migration scripts report only paths, sizes and SHA-256 prefixes. No backup dump
is stored inside the repository, and `git status --porcelain` must be clean at
the end of the migration and of the rollback. The submodule is not modified by
any step.

#### 8.3.10 What TASK-509 delivered and verified

| Item | Where |
| --- | --- |
| The migration generator (rewrites `/config/mqtt.json`, reuses the stored `integration_id`, never reads `identity.json`/`provisioning.json`, refuses a path inside the repository) | `scripts/manufacturing/generate_ha_payload.py` |
| `--self-test`: the `app_config` schema mirror (2/1) rejection matrix, the `mqtt_cfg` v1 matrix, the fixture byte-equality assertion, the "only `config/mqtt.json` is written" rule, idempotency and the legacy-document abort | `python3 scripts/manufacturing/generate_ha_payload.py --self-test` → `self-test: 0 failure(s)` |
| The proof that the schema-2 device document needs no change, with the **real** C validators on the real LittleFS backend, plus the preserved `factory_reset` semantics | `tests/ha_migration` (`ha_migration_tests`, 9 cases) |
| The fixtures shared by both gates (byte-identical to the generator output) | `tests/ha_migration/fixtures/{device_v2,manufacturing_v1,ha_mqtt,tb_mqtt_v1}.json` |
| CI: the generator self-test and the new host project | `.github/workflows/build.yml` (`ha_migration` in `projects=(…)`, `generate_ha_payload.py --self-test` in the tooling step) |
| Gate: the workflow carries the generator self-test and the fixtures exist | `scripts/ci/check_migration_gates.py` |
| Operator documentation of both scripts | `scripts/manufacturing/README.md` |

A round-trip rehearsal of §8.3.5 with the real `littlefs_util` (a synthetic
storage image reproducing the ThingsBoard document set, no device) showed the
migrated image with `/config/device.json`, `/config/manufacturing.json`,
`/config/identity.json` and `/config/provisioning.json` at their **original
SHA-256 values** and only `/config/mqtt.json` changed
(`sha256:bb6a91ca523ee2d1…`, the HA mTLS contract), and a second run reporting
"no change".

Recorded gates at TASK-509: host matrix **14 projects / 25 CTest tests, 0
failures**; `idf.py fullclean && idf.py build` **pass** for both profiles;
`python3 server/scripts/test_pki.py` **pass** (6 tests); both tooling
`--self-test`s **0 failure(s)**; `check_migration_gates.py` **1 pre-existing
failure** (the README pin of §1, owned by TASK-516).

The serial flash + monitor check is **not run** by this task, on purpose: this is
an automatable (host + build gated) task, and §8.3.4 requires the backup of the
`ota_0`/`otadata` state that is currently on the board *before* anything is
written. Flashing here would overwrite exactly the pre-migration state TASK-512
has to record. The board is left untouched for TASK-512, which owns that check
and its acceptance record (§7.1).

### 8.4 Open item found by TASK-515 (ThingsBoard profile, own task)

The rollback drill found a **pre-existing ThingsBoard-profile defect** that the
migration neither caused nor fixed. It is recorded here, not fixed, because the
fix is a product configuration/source change outside TASK-515's scope and needs
its own task with its own gates.

| Item | Detail |
| --- | --- |
| Symptom | The ThingsBoard profile cannot complete the verified handshake to `mqtts://home-assistance.local:8883` on a build that uses the **tracked** `sdkconfig.defaults`: `mg_tls_err  X509 - Certificate verification failed` → `mg_error … TLS handshake: -0x2700` → `Verified TLS connect failed: -13` → 5 bounded retries → `safe-off`. The lamp stays fail-off and there is no plaintext fallback (R3 behaviour intact) |
| Who is affected | The **pre-migration firmware** (`built=Dec 12 2026 02:26:28`, restored from the TASK-512 backup, §7.4a path A) and a **fresh build of the current tree at its tracked defaults** (`built=06:40:24`, §7.4a path B) — identically. So it is neither a migration regression nor a tree regression |
| Discriminator | `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`: 16384 (tracked default) fails; 4096 connects, syncs, answers RPC and follows shared attributes (`built=06:42:44`). The two generated `sdkconfig` files differ in exactly that one symbol; same tree, same restored documents, same board, same broker |
| Evidence it is a *buffer headroom* problem, not a trust problem | The trust anchor is sound: the probe connects with the unchanged `/cert/ca.crt`, the only trust input the profile has, and a debug build surfaced the honest variant of the same failure once (`X509 - Allocation of memory failed`, `-0x2880`, `backups/klc-515-20261212T040548Z/b_diag_debug.log`). The tree reserves the 16 KiB `IN` buffer up front (`CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y`, `OUT`=4096, variable buffer length off). The failing allocation itself was **not** instrumented, so the fix location is open |
| Why the HA profile is unaffected | It never takes the `mqtt_cfg_connect()` path; it hands the handshake to the platform integration on the Mongoose transport (§4.6, TASK-504B). The 16384 B default is fine for the image the device ends on — §7.4a's final boot proves it |
| Candidate fixes (for the owning task) | Set `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096` for both profiles in `sdkconfig.defaults` (smallest change, proven on the target); or `CONFIG_MBEDTLS_DYNAMIC_BUFFER=y` / `MBEDTLS_SSL_VARIABLE_BUFFER_LENGTH`; or reduce the largest main-task stack locals on the `mqtt_cfg_connect()` path (`components/mqtt_cfg/mqtt_cfg.c:1383`, `char address[MQTT_CONFIG_STR_SIZE]`, and the per-attempt verification buffers). The first was proven on the board; the others are untested. Each needs the host matrix, both profile builds and a re-run of this drill |
| Consequence for **D1** | D1's premise is "keep both profiles until HIL passes, then decide". The ThingsBoard profile is **buildable**, and on the probe configuration **runnable** — but on the tree's default configuration it does **not** reach ThingsBoard on this board. **D1 was closed as retain** (§5.1/§11, 2026-12-12) without claiming the TB profile works as shipped: this defect stays open with its own owner and task, and it is recorded as the reason a removal could not have been argued from "the profile was fine anyway" |

## 9. Definition of done of TASK-500

| Requirement | Where it is satisfied |
| --- | --- |
| Inventory of every ThingsBoard dependency reachable from `main/app_main.c`, mapped to its HA counterpart or an explicit gap | §2.1–§2.4 (15 mapped items, `tb_client`, `tb_application`, `tb_provisioning`, `ota_manager` / `tb_ota_manager`, and the SYNC/TLS/PROVISIONING gates); §2.4 additionally enumerates all four `lamp_control_release_fail_off()` call sites, not only the session-coupled ones |
| `hq_integration_init()` configures and owns the MQTT session; the product loads/validates the broker document and passes the `/cert` paths through `ca_path` / `client_cert_path` / `client_key_path`; the integration applies verified TLS via `mqtt_config_apply_verified()` and rejects unverified TLS | §3.1–§3.3 |
| Platform HA wire contract (discovery, retained state, last-will availability, `hq/v1/<site>/<id>/...` command/result topics, the native dimmable light with `light.on` / `light.brightness`), `smart_home_ha` as reference | §4.1–§4.6 (plus the §4.4 finding) |
| Decisions D1, D3, D5, D6, D7, D8 recorded exactly as adopted (option, "adopted default", date); D2/D4 as the existing platform contracts; the owner may override an adopted default before its dependent task starts | §5.1–§5.9 |
| Risk register (no desired-state sync, OTA, certificate provisioning, rollback, the D8 release path) and the HIL acceptance criteria for TASK-512–TASK-515 | §6 (R1–R9) and §7.1–§7.5 |
| No product file other than this document changes; the submodule is unchanged | TASK-500 edits only `docs/HA_MIGRATION_PLAN.md`; `git status` in `platform/hq_platform` stays clean |

## 10. HIL evidence summary and closeout (TASK-516)

This section is the single-page summary the final documentation pass asked for:
every manual stage with its outcome, every gate with its result, the deferrals
that remain open, and the explicit statement that **nothing here is a
production-readiness claim**.  It repeats no secret, no dump and no log: each row
points at the section of this document that owns the evidence, and at the
operator-local directory that holds the artefacts (all outside the repository).

### 10.1 What ran on the target, and what did not

The four HIL stages are **MANUAL** by design: they need `/dev/ttyUSB1`, the
verified broker `mqtts://home-assistance.local:8884`, a live Home Assistant and
the operator-local certificate set.  They are never configured as an automated
per-task check, and an automated run of this task reports them as *not run
here* — the evidence below was produced by the operator runs on 2026-12-12 and
is quoted, not re-executed.

| Stage | Result | Where the evidence is | What it proves |
| --- | --- | --- | --- |
| TASK-512 — backup, provision, flash, boot, gate walk, mTLS connect, READY release, OTA confirm-after-ONLINE, lamp stays off | **run, pass** (all of 512.1–512.7) | §7.1a; `/home/dima/projects/hq_workspace/backups/klc-20261212T013322Z/` | the HA image boots the five-gate walk with no SYNC stage, completes verified mTLS to `:8884`, releases the D8 barrier only after READY (i.e. after the three discovery documents), and confirms the OTA image only after ONLINE |
| TASK-513 — registration, availability, control matrix, invalid-command matrix, crash-free window | **run, pass after a product fix** | §7.2a; `/home/dima/projects/hq_workspace/backups/klc-513-20261212T020420Z/` | Home Assistant shows exactly the three platform entities (`light`, `uptime`, `online`), a 7-step control matrix and a 9-case invalid-command matrix behave as contracted, and one deviation was found and fixed: an RGB build answered `on:true` with the lamp dark (§7.2a.2) |
| TASK-514 — restart and power-cycle fail-off, broker loss, wrong CA, retained-document probe, crash-free window | **run, pass after a product fix**; criteria 514.4 and 514.8 **not run** | §7.3a; `/home/dima/projects/hq_workspace/backups/klc-514-20261212T030949Z/` | D5 (restart comes up dark), D4 (unclean disconnect flips HA to `unavailable` within the same second through the retained will), R3/R6 (wrong CA stays fail-off with bounded retries and no plaintext fallback), and the R7 retain gap observed on the wire; the fix named the session per profile in the failure line (§7.3a.5) |
| TASK-515 — rollback drill, both paths, return to the HA profile | **run, pass with a recorded deviation** | §7.4a; `/home/dima/projects/hq_workspace/backups/klc-515c-20261212T054004Z/` | path (A) restores the pre-migration firmware and documents bit for bit; path (B) proves the same-tree ThingsBoard rollback (connect, desired-state sync, RPC) but only on `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096` — on the tree's **tracked** default the ThingsBoard profile does not reach ThingsBoard on this board (§8.4, a pre-existing defect, not adopted here) |

**Recorded as not run, not as passed:**

| Item | Why | Where it is recorded |
| --- | --- | --- |
| Clean-deinit `offline` availability on the target (criterion 514.4) | the HA profile has no supervisor shutdown path that calls `session_deinit()` (D3 = (c)), so a clean deinit is unreachable without a product change; the platform contract and its broker test cover it | §7.3a.3 |
| The operator-coupled fail-off release with a held factory-reset blink (criterion 514.8) | needs physical access to the button (GPIO 0, 5 s hold); the code path is unchanged by the migration and the session-driven release stays gated on the bridge | §7.3a.8 |
| ThingsBoard provisioning portal, claiming and server-side RPC end to end | no tenant and no claiming run in this environment | §7.6, `docs/CLEANUP_INVENTORY.md` §5 |
| A green GitHub Actions run | no GitHub runner in this environment; the workflow is static-checked and every command it runs was executed locally | §7.8.1 |
| Secure Boot, flash encryption, a manufacturing fixture | documentation only | `docs/PRODUCTION_SECURITY.md`, `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 |

### 10.2 Gates re-run for this documentation pass

Only documentation files change in this task, so the gates are the same three
scripts, run on the resulting tree:

| Gate | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — `14 project(s), 26 ctest test(s), 0 failure(s)`; the one *not run* is `tests/ha_application:ha_broker_integration_tests` (no mTLS broker in this shape), which the summary lists as NOT RUN rather than as a pass |
| `bash scripts/ci/profile_builds.sh` | **run, pass** — `2 built, 0 failure(s)`: thingsboard 1151920 B, homeassistant 1118992 B, each from its own clean build directory and its own `sdkconfig` |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)`, including gate 1 (the README pin equals the gitlink `0ac5328b02ff…`), gate 6 (both profile closures), gate 8 (the HA profile keeps D3 (c)) and gate 10 (the retained ThingsBoard profile and the D1 record) |

The configured flash + 1-minute monitor + `! grep -q 'Backtrace:'` loop is
**not run** by this task: it flashes the board, and the pre-migration state a
future drill would need to back up first must not be overwritten by a
documentation pass.  §7.1a–§7.4a record the monitor captures that were taken
during the operator stages (all `exit 0`, no `Backtrace:`, no
`Guru Meditation`).

### 10.3 Profile summary as documented in `README.md`

Both profiles are now described in `README.md` at the same level of detail:
which defconfig and `HQ_PROFILE` value produces which image, the broker
endpoint per profile (`mqtts://home-assistance.local:8884` for HA,
`:8883` for ThingsBoard), the provisioning channel (serial D6 for HA, the
ThingsBoard enrollment for the default profile), the control surface
(the native dimmable light with `set_light`/`set_brightness` versus the
`setPower`/`setBrightness`/`setState`/`getState` RPC surface plus shared
attributes), and the availability behaviour (platform last will and clean
`offline` versus the ThingsBoard connection state inside the telemetry record).
Neither section claims production readiness, and the `README.md` "Targets"
table lists the Home Assistant stages with their run/not-run status next to
the ThingsBoard evidence.

`components/ha_application/README.md` was rewritten to the rigor of
`components/tb_application/README.md`: purpose, the platform primitives it uses
with file/line evidence, the wire contract per topic, the state document member
by member, the fail-off contract as a table of situations, the test inventory
per executable, and the list of things the component deliberately does not do.

### 10.4 Deferrals that remain open after this task

Nothing in this list is closed by a documentation change; each keeps its owner
and the evidence that would close it. D1 was in this list until TASK-517 closed
it (§11); it is kept in the table below with its closing record so the
progression is readable.

| Item | Owner | Why it stays open |
| --- | --- | --- |
| **D1** — ThingsBoard future (keep both profiles or remove the ThingsBoard glue) | product owner | **closed by TASK-517 as retain** (§5.1, §11): decision 2026-12-12, approver the project owner. Kept here only as history — the remaining item is **§8.4**, the ThingsBoard profile's own defect, which retention explicitly does not close |
| **D3 = (c)** — OTA under the HA profile | product owner | manual serial flash only; the image has no download/apply path. Moving to (a) needs a platform `hq_ota_http` trigger |
| **R7 / §8.2** — retained state, discovery and `online` availability | platform | the transport cannot express retain; confirmed on the wire twice (§7.1a, §7.3a.6). Needs a platform task, never a submodule edit from here |
| **R8 / D6** — field recovery without serial access | product owner | the Wi-Fi portal provisions credentials only; certificates need the D6 serial channel |
| **§8.4** — ThingsBoard profile does not connect at its tracked defaults | product owner (new task) | a buffer-headroom defect, proven by a one-symbol A/B; not adopted and not fixed by the migration |
| C-05 — S3/C6 lamp type and pins | hardware owner | still undecided; see `docs/CLEANUP_INVENTORY.md` §5.2 |
| Production readiness (Secure Boot, flash encryption, manufacturing fixture) | security/ops owner | documentation only; no step executed |

### 10.5 What this section is not

It is not a re-run of the HIL stages and not a production-readiness claim.  It
quotes the operator records of §7.1a–§7.4a and the gate output of §10.2.  Every
"pass" above was produced by the named task on the attached board; every item
that could not be produced in this environment is listed as **not run** in
§10.1 rather than inferred from a neighbouring result.

## 11. ThingsBoard disposition executed (TASK-517)

D1 is closed here. The adopted value of §5.1 was "keep both profiles until HIL
passes, then decide", and the HIL stages are accepted (§10.1), so TASK-517 is
the decision point. No override of the adopted default reached the task list or
this document before the task started, so the adopted default is the approved
action and it is what was executed.

### 11.1 The decision

| Field | Value |
| --- | --- |
| Decision | **D1 = retain** — the ThingsBoard glue remains in the tree as the second compile-time product profile |
| Date | **2026-12-12** |
| Approver | **project owner / product owner** (`CODEOWNERS`: `@szevczenko`), via the standing adopted default of §5.1; no override and no separate removal sign-off |
| Executed by | TASK-517 |
| Scope of the decision | it settles the *disposition* only. It makes no claim about §8.4 (the profile's default configuration does not connect on this board), which stays open with its own owner and task |

### 11.2 What the retain branch keeps, and why each part is retained

Nothing is deleted by this task. Each retained piece has a live user in the
ThingsBoard profile, which is what the cleanup rule requires before a removal
would have been allowed:

| Retained path | Its user in the retained profile | Evidence |
| --- | --- | --- |
| `components/tb_application` (+ `include/`, `README.md`) | `main/session_thingsboard.c` requires it under `CONFIG_HQ_INTEGRATION_THINGSBOARD` (`main/CMakeLists.txt`); it drives desired-state sync, the RPC surface and telemetry | `components/tb_application/README.md` "Profile status"; `main/CMakeLists.txt` `KLC_SESSION_REQUIRES` |
| `components/tb_provisioning` | the same session source: bootstrap enrollment and credential commit (`/config/provisioning.json` → `/config/identity.json`) | `main/CMakeLists.txt`; `docs/CLEANUP_INVENTORY.md` `C-23` |
| the ThingsBoard session module (`main/session_thingsboard.c`) | the default profile's `main/` build, selected by the defconfig | `main/CMakeLists.txt`, `defconfig/kitchen_led_controller.defconfig` |
| `tests/tb_application` (3 executables) | the host matrix, discovered from the tree by `scripts/ci/host_matrix.sh`; `tb_broker_integration_tests` keeps its plaintext-broker slot (`TB_IT_MQTT_URL`, the workflow starts `mosquitto` on `127.0.0.1:1884`) | `bash scripts/ci/host_matrix.sh --list`; §10.2 |
| `scripts/thingsboard/` (7 scripts + `README.md`) | the ThingsBoard operator/test workflow documented in `TESTING.md` §6–§8 and `docs/THINGSBOARD_USER_MANUAL.md`; `tests/ota/on_target_ota_check.py` and `scripts/thingsboard/ota_deploy.py` are the OTA evidence path | `TESTING.md` §8, `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` |
| the ThingsBoard documentation (`THINGSBOARD_USER_MANUAL.md`, `THINGSBOARD_CLAIMING_E2E_TEST.md`, `AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md`) | the retained profile's operator documentation; `C-50` stays deferred on its own owner decision | `docs/CLEANUP_INVENTORY.md` §5.5 |
| both profile builds in CI | `scripts/ci/profile_builds.sh` builds `thingsboard` and `homeassistant`; gate 6 pins both symbol closures | `scripts/ci/profile_builds.sh`; `scripts/ci/check_migration_gates.py` gate 6 |

### 11.3 Why the remove branch was not taken

The remove branch is not forbidden, it is simply not the approved action, and
it was not executed. It required, per the task and the cleanup rules, an
accepted HA HIL **and** an approved removal, plus evidence, references, users
and a replacement for each removal candidate. As of this task:

* the HA HIL half is satisfied (§10.1);
* the approval half is **not** — the adopted default is retain and no owner
  override was recorded;
* and one removal premise would have been false anyway: `tb_ota_manager`, which
  the branch lists, is **platform-side** (`hq_thingsboard`, inside the pinned
  submodule), not a product component. Removing it from the product tree is
  impossible without editing `platform/hq_platform`, which no product task may
  do; the closest product-side lever (`CONFIG_HQ_INTEGRATION_THINGSBOARD`) is
  already off in the HA profile, which is why the HA image contains no
  `tb_ota_manager` at all (`scripts/ci/check_migration_gates.py` gate 8).

A future removal is therefore a **new task** with its own approval, and it must
start from §8.4: retiring a profile whose shipped configuration does not connect
would have to record that defect as its reason rather than claim the profile
"worked as shipped" (`§8.4`, and `docs/CLEANUP_INVENTORY.md` §12.2).

### 11.4 Consistency checks run for this disposition

The retain state is only recorded as consistent because the tree was verified in
that state, on this working tree, with no `|| true` and no hardware step:

| Check | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — `14 project(s), 26 ctest test(s), 0 failure(s)`; `tests/ha_application:ha_broker_integration_tests` listed **NOT RUN** (no mTLS broker in this shape) |
| `bash scripts/ci/profile_builds.sh` | **run, pass** — `2 built, 0 failure(s)`: `thingsboard` and `homeassistant`, each from its own clean build directory and its own `sdkconfig` |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)`, including gate 1 (README pin = gitlink `0ac5328b02ff…`), gate 6 (both profile closures) and gate 8 (the HA profile keeps D3 (c)) |
| `bash scripts/ci/host_matrix.sh --list` | **run** — `tests/tb_application` is still discovered; the retained project was not dropped from the matrix |
| Dead references in the retained state | **none introduced**: no path is deleted, so no reference to a ThingsBoard component, test or script becomes dangling. The HA profile's own tree is unchanged |
| Security, provisioning, OTA, recovery, hardware behaviour | **unchanged by this task** — the changes are documentation, code comments and the added gate 10; no C source, defconfig symbol, Kconfig option or `sdkconfig.defaults` line changed. `mqtt_cfg`'s verified-TLS gate with `skip_verify` rejected, the D6 provisioning tooling, `osal_ota` confirmation-only-after-ONLINE, the `factory_reset` recovery path and `lamp_control` behaviour are byte-identical |
| `idf.py flash` + 1-minute monitor + `! grep -q 'Backtrace:'` | **run, pass** — the configured loop was executed on `/dev/ttyUSB1` with the default (ThingsBoard) profile: `exit 0`, no `Backtrace:`, no `Guru Meditation`. It also re-confirmed §8.4 in place: the retained profile boots, loads the HA documents (`port=8884`), runs `mqtt_cfg_connect()` and parks at `safe-off` after five bounded retries with no plaintext fallback (R3/R6 intact) |
| Device left in the accepted state | **restored** — the HA profile image was flashed back and booted: `Firmware: … built=Dec 12 2026 07:45:20`, `--> filesystem → configuration → network → tls → online`, `mqtt_cfg: fail-off released for external verified session`, 0 crash markers. No storage write was needed, so the HA documents from TASK-512/§7.4a were untouched |

### 11.5 What this section is not

It is not a claim that the ThingsBoard profile is usable as shipped (§8.4 stays
open), not a re-run of the HIL stages, and not a production-readiness claim. It
records one decision, its date, its approver and the state the tree was verified
in.
