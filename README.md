# Kitchen LED Controller

Kitchen LED controller firmware for ESP32-WROOM-32D.  The lamp output drives
MOSFETs through PWM.  The variant is a product Kconfig choice in
`main/Kconfig.projbuild` — **RGB** (three channels) or **PWM** (one channel);
the tracked `sdkconfig.defaults` selects RGB, while the Kconfig default is
PWM.

The same source tree ships **two product profiles** (D7,
`docs/HA_MIGRATION_PLAN.md` §5.7), selected at build time with `-DHQ_PROFILE`:

| Profile | `HQ_PROFILE` | Defconfig | Broker session |
|---------|--------------|-----------|----------------|
| ThingsBoard (**default**) | `thingsboard` (or no flag) | `defconfig/kitchen_led_controller.defconfig` | the device owns a ThingsBoard MQTT/TLS session with a per-device access token |
| Home Assistant | `homeassistant` | `defconfig/kitchen_led_controller_ha.defconfig` | the platform `hq_homeassistant` integration owns the session; the device is a Home Assistant MQTT-discovery device with mTLS |

**Both profiles are permanent** (D1, `docs/HA_MIGRATION_PLAN.md` §5.1 and §11):
the decision "keep the ThingsBoard glue or remove it after HA verification" was
closed as **retain** on 2026-12-12 by the product owner, so `tb_application`,
`tb_provisioning`, the ThingsBoard session module, `tests/tb_application` and
`scripts/thingsboard/` stay in the tree and in the CI matrix. The Home
Assistant counterpart of that layer is `components/ha_application`; the two are
never compiled into the same image (`main/CMakeLists.txt` requires exactly one
of them, per profile). Retention is not a claim that the ThingsBoard profile
works as shipped — its tracked-default connect defect stays open at
`docs/HA_MIGRATION_PLAN.md` §8.4.

Profile documentation:

* ThingsBoard setup, shared attributes, dashboard controls and troubleshooting:
  [docs/THINGSBOARD_USER_MANUAL.md](docs/THINGSBOARD_USER_MANUAL.md);
  the application layer is `components/tb_application`.
* Home Assistant profile — broker document, provisioning, control, availability
  and the executed on-device acceptance runs: the
  [Home Assistant profile](#home-assistant-profile) section below,
  `docs/HA_MIGRATION_PLAN.md` §4 and §7, and
  `components/ha_application/README.md`.

Neither profile is production-ready: no Secure Boot, flash encryption or
manufacturing step has been executed (`docs/PRODUCTION_SECURITY.md`,
`FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 are documentation only).

## Prerequisites

- [ESP-IDF v5.5.4](https://github.com/espressif/esp-idf/releases/tag/v5.5.4)
- CMake ≥ 3.16
- `kconfiglib` (`python3 -m pip install kconfiglib`) — the platform
  configuration generator (`platform/hq_platform/cmake/configure.cmake`) reads
  the product profile with it before anything is built

## Quick start

```bash
git clone --recurse-submodules <REPO_URL>
cd kitchen-led-controller
source ${IDF_PATH}/export.sh

# ThingsBoard profile (the default)
idf.py fullclean && idf.py build

# Home Assistant profile
idf.py -DHQ_PROFILE=homeassistant fullclean
idf.py -DHQ_PROFILE=homeassistant build
```

`fullclean` (plus removing the generated `sdkconfig`) is what switches profiles
cleanly; `sdkconfig` is never committed (`.gitignore` covers it).  Both profiles
build in CI (`scripts/ci/profile_builds.sh`), each into its own build directory
with its own `sdkconfig`.

## Configuration: two Kconfig systems, two product profiles

The build reads two configurations, and each has exactly one home:

| Symbols | Declared in | Consumed by |
|---------|-------------|-------------|
| `CONFIG_HQ_*` — the platform component closure (OSAL, HAL, Wi-Fi, network, MQTT, provisioning, ThingsBoard, lifecycle gates) and the platform knobs (`OSAL_LOG_LEVEL`, `MONGOOSE_LOG_LEVEL`, `LITTLEFS_MALLOC_STRATEGY_DEFAULT`) | `platform/hq_platform/Kconfig` (read, never edited here) | `platform/hq_platform/cmake/configure.cmake`, which generates `hq_config.h` and `hq_config.cmake`; `cmake/hq_components.cmake` turns the closure into `EXTRA_COMPONENT_DIRS` |
| `CONFIG_KLC_*` — product policy (lamp type and pins, PWM frequency/resolution, factory reset, telemetry/sync budgets, OTA tuning, provisioning AP mode) plus the ESP-IDF symbols this product pins | `main/Kconfig.projbuild`, applied through `sdkconfig.defaults*` | the product components and `main/app_main.c` |

The single source of truth for the platform side is the **profile defconfig**
(`defconfig/kitchen_led_controller.defconfig` or
`defconfig/kitchen_led_controller_ha.defconfig`), selected by `HQ_DEFCONFIG` in
the root `CMakeLists.txt`.  `HQ_PROFILE` resolves to one of those two files
(`CMakeLists.txt:21–46`), and an explicit `HQ_DEFCONFIG` overrides the mapping;
an unknown profile name stops the configure step with a message naming both
known profiles and the override variable.  A component disabled there is never
offered to ESP-IDF, so none of its sources is compiled; a component the product
*requires* while the defconfig disables it fails at configure time with a
message naming the symbol and the missing dependency
(`platform/hq_platform/scripts/validate_config.py`).  Symbols the platform
Kconfig does not know (the `CONFIG_KLC_*` and ESP-IDF names recorded in the
defconfig) are ignored by that generator and applied by ESP-IDF from
`sdkconfig.defaults*`.

`idf.py menuconfig` therefore only shows the product/ESP-IDF half.  To change
the platform component closure, edit the defconfig; to change product policy,
edit `main/Kconfig.projbuild` and the defaults files.

## Boot sequence

The application state machine (`components/app_state`, driven by
`main/app_main.c`) owns the full boot order.  The two profiles differ in exactly
one gate, the desired-state synchronization:

```
ThingsBoard profile:
boot -> safe-off -> filesystem -> configuration -> Wi-Fi
     -> provisioning (controller-driven: fresh device at init, or
        exhausted-credential fallback)
     -> verified MQTT/TLS -> state sync -> online

Home Assistant profile:
boot -> safe-off -> filesystem -> configuration -> Wi-Fi
     -> provisioning (unchanged)
     -> verified MQTT/TLS -> online          (no SYNC stage: no such gate)
```

Home Assistant owns no authoritative remote state, so `HQ_APP_GATE_SYNC` depends
on `HQ_THINGSBOARD` and is compiled out of the HA image rather than skipped
(`platform/hq_platform/Kconfig:136–144`; `scripts/ci/check_migration_gates.py`
gate 6 pins `# CONFIG_HQ_APP_GATE_SYNC is not set` in the HA defconfig).  The
executed boot log of the HA profile shows exactly the five transitions
`--> filesystem`, `--> configuration`, `--> network`, `--> tls`, `--> online`,
one each, and no `sync` anywhere (`docs/HA_MIGRATION_PLAN.md` §7.1a, §7.2a.5).

The **provisioning stage** sits between the Wi-Fi gate and the TLS gate and
is owned by the **platform fallback controller** (`wifi_provisioning_controller`
in `platform/hq_platform`), not by the application state machine: the
supervisor (`main/app_main.c`) only mirrors the controller's outcome events
into the machine (`NETWORK --provisioning-started--> PROVISIONING` and back
on success) and never starts or restarts the portal itself.  The controller
opens the portal on either of **two entry paths**:

1. **Fresh device at init** — no saved station credential (`wifi_ap.json`):
   the controller opens the provisioning portal on the NETWORK gate's first
   entry.
2. **Exhausted-credential fallback** — a saved credential that fails to
   connect counts against a bounded `CONNECT_FAILED` budget
   (`CONFIG_HQ_WIFI_PROVISIONING_FALLBACK_ATTEMPTS`, default 2 in this
   product); when the budget is spent the controller opens the portal
   instead of leaving the device parked without an AP.

The portal is a temporary access point with an HTTP portal and captive DNS
on the shared Mongoose process.  The **default AP identity is
`wifi_provisioning:<MAC>`**: the root `CMakeLists.txt` defaults
`KLC_WIFI_AP_NAME` to `wifi_provisioning` (it is only overridden by a build
environment variable) and the platform appends the device MAC, so that is the
SSID this build advertises.  The demo identity `Bimbrownik:<MAC>` /
`SuperTrudne1!-_` documented in `tests/wifi_provisioning_manager/README.md` is
**not** wired into this product; it appears only once a product AP identity
override is configured at build time.
After a submitted credential connects, the controller keeps the portal up for
the configured success grace (`CONFIG_HQ_WIFI_PROVISIONING_SUCCESS_GRACE_MS`,
default 2 s), then retires it cleanly — only the portal listeners close;
MQTT/TLS are untouched — and the boot chain continues to the TLS gate with the
now saved credential.  If the submitted connection fails before the grace
expires, the portal stays up for another attempt (grace-abort).  A
**credentialed device that connects on the first try** passes the Wi-Fi gate
straight to TLS and never enters provisioning.  A provisioning failure parks
the machine degraded (SAFE_OFF) with the existing bounded retry — never a
portal restart storm — and any parked or credential-less device is bringable
back to the portal through the **erase/re-provision escape hatch**
(platform `wifi_mgmt_erase_credentials()`, or the serial storage-partition
erase; TASK-137 in `tests/wifi_provisioning_manager/README.md`).

The policy semantics behind these entry paths, the fallback budget and the
success-grace retirement are defined by the platform controller — see
`platform/hq_platform/src/connectivity/hq_wifi_provisioning/wifi_provisioning_controller.h`
and `platform/hq_platform/examples/esp/wifi_provisioning_demo/README.md`;
this README only records how the product wires them (entry paths, budget and
grace defaults, escape hatch).

Note that provisioning sits *after* the configuration gate: a fresh device
must carry the validated configuration documents (`device.json`, `mqtt.json`,
`manufacturing.json`, `identity.json`) and the CA (`/cert/ca.crt`) on the
LittleFS `storage` partition before the network stage can decide to enter
provisioning.  On-target verification therefore flashes a pre-built storage
image alongside the app (see `tests/wifi_provisioning_manager/README.md`,
step 1).

The **portal provisions Wi-Fi credentials only** — it never installs a broker
document or a certificate (risk R8, `docs/HA_MIGRATION_PLAN.md` §6).  Under the
HA profile that makes the serial channel of D6 the only way to install
`/cert/*` and `/config/mqtt.json`, and therefore the only recovery path for a
device whose certificate went stale (the R3 lock-out observed at TASK-500 §7.6
and resolved at TASK-512 §7.1a).

This flow is inherently radio-level and is verified on target: see
`tests/wifi_provisioning_manager/README.md` for the manual procedure, the
expected log signatures, the controller-driven failure-mode matrix (with
the on-target TASK-138/139 records as verification evidence) and the
automated monitor-log smoke check (`on_target_smoke_check.py`, part of the
standard flash/monitor loop).

## Platform submodule

`platform/hq_platform` is pinned to commit
`213a8a36be85903b85f8c41a6056ca5d304f9875` (the same commit
`git submodule status` reports).  The platform provides the layered component
tree this product builds against:

```
platform/hq_platform/src/core/          hq_osal, hq_storage, hq_app_services
platform/hq_platform/src/hal/           hq_hal
platform/hq_platform/src/io/            hq_input
platform/hq_platform/src/connectivity/  hq_wifi, hq_mongoose, hq_mqtt,
                                        hq_net, hq_wifi_provisioning
platform/hq_platform/src/integrations/  hq_integration (header-only contract),
                                        hq_thingsboard, hq_homeassistant
```

Which of them an image contains is decided by its defconfig, not by this file;
`scripts/ci/profile_builds.sh` builds both profiles from a fullclean tree, each
in its own build directory with its own `sdkconfig`, so the profile selection
of one image cannot leak into the other.

To bump the platform, update the submodule in a dedicated MR and update this
pin line in the same change; `scripts/ci/check_migration_gates.py` fails when
the two disagree.

## Repository structure

```
components/          13 product components.  Shared by both profiles:
                     app_config, app_state, device_identity, factory_reset,
                     lamp_control, lamp_fs, mqtt_cfg, network_manager,
                     ota_manager, wifi_provisioning_manager.  ThingsBoard
                     profile only: tb_application, tb_provisioning.  Home
                     Assistant profile only: ha_application
main/                ESP-IDF application entry point, product Kconfig, and
                     the per-profile session (session_thingsboard.c /
                     session_homeassistant.c behind session.h)
defconfig/           kitchen_led_controller.defconfig and
                     kitchen_led_controller_ha.defconfig — the two product
                     profiles the root project selects with HQ_PROFILE
cmake/               klc_validate.cmake — product board and pin validation
platform/hq_platform Git submodule — OSAL, HAL, Wi-Fi, MQTT, ThingsBoard and
                     Home Assistant integrations
scripts/ci/          CI-side scripts, and what a local run uses: the two
                     profile builds, the host matrix, the source-level
                     migration gates
scripts/thingsboard/ ThingsBoard helpers: provisioning, claiming, OTA deploy,
                     device reset, payload generation, REST client
scripts/manufacturing/
                     The D6 provisioning and H4 data-migration scripts
                     (provision_ha_device.py, generate_ha_payload.py) and
                     their README
scripts/server/      Empty placeholder (holds only a `.gitkeep`)
server/              Local ThingsBoard Docker Compose stack; its helper
                     scripts live in server/scripts/
tests/               Host-side unit and integration tests (14 CMake projects,
                     26 CTest tests, every project in the CI matrix) plus the
                     on-target scripts under tests/ota and the opt-in
                     ThingsBoard suite
CMakeLists.txt       Root project
partitions.csv       OTA-capable partition table
sdkconfig.defaults   WROOM-32D build defaults
```

## Home Assistant profile

The HA profile turns the same board into a Home Assistant MQTT-discovery device
with **mutual TLS**.  It is built with `-DHQ_PROFILE=homeassistant` (see
[Quick start](#quick-start) and the build commands below) and it contains no
ThingsBoard component.

### Broker endpoint and the broker document

The verified broker is **`mqtts://home-assistance.local:8884`** (the
ThingsBoard profile uses `:8883`).  The device reads it from
`/config/mqtt.json` on the LittleFS `storage` partition, which is the strict
`mqtt_cfg` schema v1 document (TASK-508, `scripts/manufacturing/README.md`):

```json
{"schema_version":1,"hostname":"home-assistance.local","port":8884,
 "tls_mode":"mqtts","ca_path":"/cert/ca.crt",
 "client_cert_path":"/cert/device.crt","client_key_path":"/cert/device.key",
 "client_id":"<client-id>","auth_mode":"mtls","skip_verify":false}
```

* `components/mqtt_cfg` validates it on every boot and hands the validated
  endpoint plus the three `/cert` **paths** (never their content) to the platform
  integration through `mqtt_cfg_get_integration_params()`
  (`components/mqtt_cfg/mqtt_cfg.c:1206`) — the HA profile never calls
  `mqtt_cfg_connect()`, `mqtt_config_apply_verified()` or `mqtt_app_init()`.
* The verified-TLS gate stays in force: `skip_verify: true` is **rejected**
  (`MQTT_CFG_ERR_SKIP_VERIFY`, `components/mqtt_cfg/mqtt_cfg.c:651–663`), the
  mode must be `mqtts` (`:643–648`, `:749–752`), and every certificate path must
  stay under `/cert` (`mqtt_cfg_path_under_cert()`, `:385`; checked at `:672`,
  `:769`, `:785–789`).  There is no plaintext
  fallback and no unverified-TLS path in either profile (risk R6; the
  wrong-CA run at `docs/HA_MIGRATION_PLAN.md` §7.3a.4 recorded
  `X509 - Certificate verification failed` → `-0x2700` → `safe-off` with
  `grep -c 'mqtt://'` = 0 over the whole capture).
* The device identity (`integration_id`, e.g. `klc-kitchen-99`) is the MQTT
  client id, the Home Assistant discovery node id and the device identifier — the
  same value the ThingsBoard profile uses, so both profiles and a rollback point
  at one device.

### Provisioning (D6)

Certificates and the broker document arrive over **serial only**; the Wi-Fi
portal provisions credentials, not trust material (risk R8).  The tool is
`scripts/manufacturing/provision_ha_device.py` (documented in
`scripts/manufacturing/README.md`):

1. read the storage partition back (`esptool read_flash 0x3A0000 0x60000`),
2. unpack it, install `/cert/ca.crt`, `/cert/device.crt`, `/cert/device.key` and
   rewrite `/config/mqtt.json`, leaving `/config/device.json`,
   `/config/manufacturing.json`, `/config/identity.json` and
   `/config/provisioning.json` untouched,
3. rebuild the LittleFS image and write it back to `0x3A0000`.

The existing verified device's data migration is
`scripts/manufacturing/generate_ha_payload.py` (TASK-509): it rewrites **only**
`/config/mqtt.json` and never even reads the two ThingsBoard records, so a
ThingsBoard device keeps a byte-identical rollback set.  Both scripts print
paths, sizes and SHA-256 prefixes only — never key material — and refuse any
output path inside the repository.  The end-to-end order, the backup policy and
the rollback are `docs/HA_MIGRATION_PLAN.md` §8.3; the executed provisioning run
is §7.1a and the executed rollback drill is §7.4a.

### Control: the native dimmable light

The platform `hq_homeassistant` integration publishes the discovery bundle once
per connection and reports `HQ_INTEGRATION_CONNECTION_READY` only after it
(`platform/hq_platform/src/integrations/hq_homeassistant/ha_integration.c:726`,
`:980`).  The bundle is exactly three entities and the product adds none (D2):

| Entity | Reads from the state document | Commands |
| --- | --- | --- |
| `light` (dimmable) | `{{ 'ON' if value_json.light.on else 'OFF' }}`, brightness `{{ value_json.light.brightness }}`, scale `100` | `set_light`, `set_brightness` |
| `sensor` `uptime` | `{{ value_json.uptime_ms }}` (ms, `measurement`) | — |
| `binary_sensor` `online` | `{{ 'ON' if value_json.state == 'online' else 'OFF' }}` | — |

`components/ha_application` publishes the state document the templates read —
`light.on` from the **applied** lamp state, `light.brightness` from the applied
brightness, plus the product diagnostics `pwm_duty` and `connection_state` — and
answers the two commands of the light entity through
`hq_integration_on_command()` (the handler is
`ha_application_on_command()`, `components/ha_application/ha_application.c:691–695`).
A command is validated (bounded name/payload, exact JSON types, brightness
integer in `0..100`, never clamped), applied through
`lamp_control_apply_state()` and answered with the state the lamp then reports
on `.../cmd/<name>/res`; a duplicate answer is `{"ok":true,"applied":false,...}`
so a retransmission cannot re-energize anything.  The full contract, the wire
topics and the test inventory are in `components/ha_application/README.md`.

**RGB lamp.** With `CONFIG_KLC_LAMP_TYPE_RGB=y` (the tracked default in
`sdkconfig.defaults`; set the three pins `CONFIG_KLC_LED_RGB_GPIO_R/G/B` to the
board) the same light entity is an **RGB light**: Home Assistant shows a colour
picker next to the brightness slider.  The state document then carries
`light.rgb` (`[red, green, blue]`) and the device answers the `set_color`
command (`{"red":…,"green":…,"blue":…}`, each `0..255`); colour and brightness
are independent, and a single-channel build (`CONFIG_KLC_LAMP_TYPE_PWM`) keeps
the plain dimmable light.  The colour needs the platform revision with
`hq_integration_config_t::rgb_light` (`platform/hq_platform`, branch
`feature/ha-rgb-light`).

### Availability: birth message, clean shutdown and last will (D4)

The platform owns availability; the product registers no will of its own
(`mqtt_app_set_will()` replaces the whole will, so a product will would displace
the integration's).

| Event | Payload on `hq/v1/<site>/<id>/availability` | Evidence |
| --- | --- | --- |
| session up, and every reconnect | `online`, QoS 1 | `ha_integration.c:730` |
| clean `hq_integration_deinit()` (before the MQTT DISCONNECT) | `offline`, QoS 1 | `ha_integration.c:883–896` |
| session ends **without** a DISCONNECT (power cut, panic, RF loss) | `offline`, **retained**, QoS 1 — written by the broker through the registered will | `register_availability_will()`, `ha_integration.c:477–498` |

So an **unclean** disconnect updates Home Assistant availability immediately.
That is what the executed TASK-514 run observed: a client-id takeover forced an
unclean end of the device session and Home Assistant flipped all three entities
to `unavailable` within the same second, the retained availability document
went `offline` and back to `online` on every reconnect, and the lamp was forced
off each time (`docs/HA_MIGRATION_PLAN.md` §7.3a.3).  **Known gap (R7):** only
the will is retained — the `state`, the discovery documents and even the device's
own `online` publish go through `mqtt_app_post_data()`, which has no retain
parameter (`platform/hq_platform/src/connectivity/hq_mqtt/mqtt_app.c:1711`), so a
Home Assistant restart can show the entities `unknown`/stale until the next
publication.  That is a platform item (§8.2), not a product one.

### Fail-off behaviour

The HA profile keeps the fail-off contract of the ThingsBoard profile, with one
difference in *who* releases the barrier (D8):

* the output is **off until the first complete valid command of the boot** (D5);
  nothing is persisted, so a restart always comes up dark — observed on the
  target across a monitor reset and a power cycle (§7.3a.2);
* `ha_application_on_disconnected()` forces the output inactive and latches the
  lamp fail-off barrier on **every** transport loss, so a lamp that was on never
  survives a lost session;
* the barrier is released **only** by the `mqtt_cfg` bridge,
  `mqtt_cfg_release_for_external_session()`
  (`components/mqtt_cfg/mqtt_cfg.c:1263`), called once from the TLS gate on
  `HQ_INTEGRATION_CONNECTION_READY` (`main/app_main.c:1132`).  It requires all
  three of: the document exported in this boot, a connected transport, and a
  verified `mqtt_config` snapshot running exactly those parameters — a partial
  or stale evidence keeps the lamp off.  `ha_application` never calls
  `lamp_control_release_fail_off()`, and neither does a command.

## Firmware updates under the Home Assistant profile

The tree ships **two product profiles** (`HQ_PROFILE`, D7 —
`defconfig/kitchen_led_controller.defconfig` and
`defconfig/kitchen_led_controller_ha.defconfig`), and they differ in how a
device is updated. This is the D3 decision, adopted as **(c) defer**
(`docs/HA_MIGRATION_PLAN.md` §4.6b and §5.3):

| | ThingsBoard profile (default) | Home Assistant profile |
|---|---|---|
| Download/apply lifecycle | **yes** — `ota_manager` + platform `tb_ota_manager` over the ThingsBoard session (`tests/ota/on_target_ota_check.py`, `TESTING.md` §8) | **no** — the image contains no `tb_ota_manager` and `CONFIG_HQ_OTA_HTTP` is off, so there is no on-device update trigger |
| How firmware changes | assigned in ThingsBoard and applied by the device | **manual serial flash only** (procedure below) |
| Boot confirmation / rollback | `osal_ota` (L5, TASK-414) | **identical, unchanged** — `osal_ota` is the single confirmation owner in both profiles |

Both images are built from the same tree; only the profile selection differs —
the build commands are in [Quick start](#quick-start), and
`bash scripts/ci/profile_builds.sh` is the CI/local single definition of "build
every profile" (each into its own build directory with its own `sdkconfig`).

### Manual OTA (serial) procedure for the HA profile

Nothing here is a substitute for `docs/HA_MIGRATION_PLAN.md` §4.6b, which
records *why* the option was chosen and the on-device evidence for it; this is
the operator's short form. Run it only with physical access to the device.

1. **Record the baseline.** Note the parent commit, the submodule gitlink and
   the version currently running (the boot log prints
   `Firmware: title=kitchen_led_controller version=<v> partition=<slot>`).
2. **Back up both OTA slots, the storage partition and the OTA-data sector** to a
   directory **outside** the repository, with `esptool.py read_flash` (offsets
   `0x20000`/`0x1E0000`, size `0x1C0000` each; storage at `0x3A0000`, size
   `0x60000`; `otadata` at `0x10000`, size `0x2000`). The dumps contain device
   credentials — never commit them. Exact commands and the restore:
   `docs/HA_MIGRATION_PLAN.md` §8.3.4 and §8.3.7.
3. **Build the new image** for the HA profile (commands above).
4. **Flash over serial:**

   ```bash
   idf.py -p /dev/ttyUSB1 flash
   ```

   This writes the bootloader, the partition table, `ota_data_initial.bin` and
   the application to fixed offsets, so the device comes back on `ota_0` with
   the new image `VALID` — there is no A/B fallback in this path, and an image
   already confirmed in `ota_1` is simply de-selected.
5. **Watch the first boot for a full minute** and confirm the version line and
   the gate walk:

   ```bash
   timeout 1m idf.py -p /dev/ttyUSB1 monitor > /tmp/klc_ha_update.log
   grep 'Firmware:' /tmp/klc_ha_update.log
   ! grep -qE 'Backtrace:|Guru Meditation' /tmp/klc_ha_update.log
   ```

   Expect `FILESYSTEM -> CONFIGURATION -> NETWORK -> (PROVISIONING) -> TLS ->
   ONLINE` (no SYNC stage). If the device cannot reach the broker — a stale
   certificate or a stale `mqtt.json` — it parks `safe-off`, retries with the
   bounded backoff and **never confirms the image**; fix the document
   (TASK-508) or roll back.

**Boot confirmation still gates ONLINE.** `osal_ota` is the only owner in both
profiles: `osal_ota_init()` runs once at boot and only *reads* the slot state,
and `osal_ota_confirm_running_image()` is reached only from the supervisor's
`ONLINE` arm through `ota_boot_confirm_poll()`. So an image that fails any gate
before `ONLINE` is never confirmed, and once it has been booted
`PENDING_VERIFY` the bootloader reverts to the previous slot on the next reset.
`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` is set in all three
`sdkconfig.defaults*` (`sdkconfig.defaults`, `.esp32s3`, `.esp32c6`).

**Rollback to the previous firmware.** Either re-flash the backed-up image
(`esptool.py write_flash 0x20000 <backup>.bin`, then confirm the version line),
or flash the ThingsBoard profile from the same tree. Note what the HA profile
actually migrated: `scripts/manufacturing/generate_ha_payload.py` rewrites
**only** `/config/mqtt.json` and leaves `/config/device.json`,
`/config/manufacturing.json`, `/config/identity.json` and
`/config/provisioning.json` byte-identical (it never even reads the two
ThingsBoard records), so the rollback is "restore the storage dump **before**
rebooting the ThingsBoard image" — not a re-provisioning. The full procedure,
the backup location policy and the post-rollback verification step are in
`docs/HA_MIGRATION_PLAN.md` §8.3 (TASK-509); the executed drill is TASK-515.

**The L5 helper is not an update mechanism.** `tests/ota/hil_boot_confirm.py`
writes a slot and `otadata` directly over esptool, without signature or version
checks, to exercise the pending-verify/rollback path; never use it in the
field. `TESTING.md` §8.1 documents it.

## Verification

Both profiles and every host test project are gated by the same scripts CI
calls, so a local run and a CI run are the same commands (`TESTING.md` §9):

```bash
bash scripts/ci/host_matrix.sh          # every tests/ project, ctest, + Python checks
bash scripts/ci/profile_builds.sh       # both profiles, fullclean, own build dir
python3 scripts/ci/check_migration_gates.py
```

The host matrix discovers its projects from the tree (14 projects / 26 CTest
tests today) and lists a broker-dependent suite that could not run as **NOT
RUN** rather than as a pass: `tests/ha_application:ha_broker_integration_tests`
needs an mTLS listener and operator certificates and exits 77 without them.
`check_migration_gates.py` pins, among others, the README platform pin, both
profile component closures, the HA profile's D3 symbol split, the FreeRTOS
timer-task stack floor and — since TASK-517 closed D1 as **retain** — the
ThingsBoard-profile paths and the decision record itself (gate 10), so a silent
return to the removal branch fails the gate instead of leaving a dangling
reference behind.

The on-device checks are **not** part of any automated gate; they are the manual
stages recorded in `docs/HA_MIGRATION_PLAN.md` §7 and summarised under
[Targets](#targets).  The repository's configured flash + 1-minute monitor +
`! grep -q 'Backtrace:'` loop is a smoke check for a boot, not HIL acceptance.

## Targets

The table records the evidence gathered for the migration
(`docs/MIGRATION_PLAN.md` §6, `docs/CLEANUP_INVENTORY.md` §11,
`docs/HA_MIGRATION_PLAN.md` §7); it is **not** a production-readiness claim — no
Secure Boot, flash-encryption or manufacturing step has been executed
(`docs/PRODUCTION_SECURITY.md`, `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8
are documentation only).

| Target          | Status |
|-----------------|--------|
| ESP32-WROOM-32D | Primary target, built from `sdkconfig.defaults` in **both** profiles: `scripts/ci/profile_builds.sh` reports `2 built, 0 failure(s)` (thingsboard 1151920 B, homeassistant 1118992 B). The ThingsBoard profile was flashed and booted (`--> online`, 0 backtraces) and its OTA boot confirmation and bootloader rollback were exercised with `tests/ota/hil_boot_confirm.py` (L5, `TESTING.md` §8.1); its default-configuration connect to the broker **fails** on this board (`docs/HA_MIGRATION_PLAN.md` §8.4 — a pre-existing defect, not fixed here). The Home Assistant profile was provisioned, flashed and validated on the board over four manual stages (§7.1a–§7.4a, summary below). ThingsBoard provisioning portal, claiming and server-side RPC were **not** exercised end to end |
| ESP32-S3        | `sdkconfig.defaults.esp32s3` profile: configure **and build** verified; no S3 board, so no hardware verification |
| ESP32-C6        | `sdkconfig.defaults.esp32c6` profile: **configure only**. The build fails in the pinned platform: `platform/hq_platform/src/connectivity/hq_mongoose/mongoose.h` includes `soc/rtc_cntl_reg.h`, which ESP-IDF 5.5.4/5.5.5 ships only for the Xtensa targets. Not hardware-verified |

Neither the S3 nor the C6 profile selects its own lamp type, so both inherit
the base RGB selection; the intended pins for those boards are still undecided
(`docs/CLEANUP_INVENTORY.md` §5.2).

### Home Assistant profile — on-device results, run and not run

Every row below is a **manual, device-dependent** stage on `/dev/ttyUSB1`
against `mqtts://home-assistance.local:8884` and a live Home Assistant.  They are
never part of an automated gate: the configured flash + 1-minute monitor +
`! grep -q 'Backtrace:'` loop is a smoke check, not acceptance evidence.

| Stage | Result | Evidence |
| --- | --- | --- |
| TASK-512 — backup, provision, flash, boot, gates, mTLS connect, OTA confirm-after-ONLINE, lamp stays off (D5) | **run, pass** (2026-12-12) | `docs/HA_MIGRATION_PLAN.md` §7.1a |
| TASK-513 — registration, availability, control matrix, invalid-command matrix, crash-free window; one product deviation found and fixed (RGB channels) | **run, pass after the fix** | §7.2a |
| TASK-514 — restart/power-cycle fail-off, broker loss, wrong CA, retained-document probe, crash-free window; one product defect found and fixed (profile-named failure line) | **run, pass after the fix**; 514.4 (clean-deinit availability) and 514.8 (held factory-reset blink) **not run** | §7.3a |
| TASK-515 — rollback drill, both paths (backup restore, same-tree ThingsBoard build), return to the HA profile | **run, pass with a recorded deviation** — the ThingsBoard profile does not connect on this board at its tracked defaults (§8.4) | §7.4a |
| Clean-deinit `offline` availability on the target | **not run** — the HA profile has no supervisor shutdown path that calls `session_deinit()` (D3 = (c)); the platform contract and its broker test cover it | §7.3a.3 |
| Operator-coupled fail-off release (held factory-reset blink, criterion 514.8) | **not run** — needs physical access to the button (GPIO 0, 5 s hold); the code path is unchanged and the release stays gated on the bridge | §7.3a.8 |
| Production readiness (Secure Boot, flash encryption, manufacturing fixture) | **not run** — documentation only | `docs/PRODUCTION_SECURITY.md`, `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 |

## License

MIT — see [LICENSE](LICENSE).
