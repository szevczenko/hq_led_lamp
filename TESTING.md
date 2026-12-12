# KLC Testing Guide

This document describes how to build, run, and interpret the Kitchen LED Controller test suites.
The device firmware uses `platform/hq_platform` for the HAL, OSAL, Wi-Fi, MQTT/TLS, ThingsBoard, and OTA layers.

## 1. Prerequisites

Run commands from the repository root:

```bash
cd ~/projects/hq_led_lamp
source ../esp-idf-v5.5.4/export.sh
```

The target test device is normally `/dev/ttyUSB1`. Stop `idf.py monitor` before flashing or provisioning the storage partition.

The local ThingsBoard CE test server is:

```text
http://home-assistance.local:8080
```

The tenant API key is read from `caredentials/thingboard_token`. Do not print or commit that value.
Wi-Fi and bootstrap provisioning values are read from `caredentials/device_env.sh`:

```bash
source caredentials/device_env.sh
```

## 2. Host Unit Tests

Each command creates an isolated build directory under `/tmp`.

### Lamp control

```bash
cmake -S tests/lamp_control -B /tmp/klc_lamp_control
cmake --build /tmp/klc_lamp_control
ctest --test-dir /tmp/klc_lamp_control --output-on-failure
```

Checks the hardware-independent lamp policy:

- brightness-to-duty conversion and rounding,
- active-high and active-low behavior,
- one-channel PWM behavior,
- three-channel RGB mapping,
- RGB state reporting,
- RGB colour kept at full duty resolution (e.g. `red=1` is not lost),
- initialization and deinitialization failures, including retrying only unreleased channels after partial deinit,
- grouped RGB fail-off that attempts every channel even when one fails,
- fail-off barriers and concurrent apply/fail-off behavior.

### Factory reset

```bash
cmake -S tests/factory_reset -B /tmp/klc_factory_reset
cmake --build /tmp/klc_factory_reset
ctest --test-dir /tmp/klc_factory_reset --output-on-failure
```

Checks debounce and long-press behavior:

- short presses are ignored,
- a hold longer than the configured duration triggers once,
- erase runs before restart,
- a failed erase is not retried until the button is released,
- the reset remains latched after triggering.

### ThingsBoard application, PWM mode

```bash
cmake -S tests/tb_application -B /tmp/klc_tb_application
cmake --build /tmp/klc_tb_application
ctest --test-dir /tmp/klc_tb_application --output-on-failure
```

Checks the device-side ThingsBoard application:

- shared-attribute synchronization,
- sync source priority: complete client attributes win over shared ones, partial client state falls back to shared, empty scopes use the safe default,
- one attribute request carrying both `clientKeys` and `sharedKeys`,
- applied state published as client attributes after an RPC change,
- `rssi` included in telemetry when an RSSI provider is configured,
- session and stale-response protection,
- strict JSON validation,
- RPC methods `setPower`, `setBrightness`, `setState`, and `getState`,
- RPC failure and disconnect handling,
- telemetry shape, values, rate limiting, and secret exclusion,
- OTA firmware hint handling.

The project builds two executables; the second pins the L6 decision:

- `tb_application_tests` — the behaviour checks above,
- `tb_integration_contract_tests` — the L5 broker contract per topic
  (`v1/devices/me/attributes`, `.../attributes/request/<id>`,
  `.../telemetry`, `.../rpc/request/+`, `.../rpc/response/<id>`, and no
  `hq/v1/...` topics) plus the evidence that the `hq_integration.h` contract
  is not an equivalent replacement: it owns the `tb_client` singleton, maps
  state publication onto telemetry only, installs a single global server-RPC
  subscription that displaces the `tb_state_sync` dispatcher, and its
  `READY` status is the connected transport rather than the applied desired
  state.  See `components/tb_application/README.md` ("Integration contract")
  for the recorded decision — no `hq_integration_*` API is adopted.

A third binary is the real-broker regression for the same three behaviours
(L6 acceptance). It needs an MQTT broker; the process plays the ThingsBoard
server on its own connection:

```bash
printf 'listener 1884 127.0.0.1\nallow_anonymous true\n' > /tmp/klc_tb_it.conf
mosquitto -c /tmp/klc_tb_it.conf -d
TB_IT_MQTT_URL=mqtt://127.0.0.1:1884 \
  ctest --test-dir /tmp/klc_tb_application --output-on-failure
```

Without a broker the test exits `77` and ctest reports it as **Skipped** — an
unavailable broker is never reported as a pass. It asserts, over the real
transport, that connect publishes one desired-state request (both scopes) plus
the connect telemetry record, that answering the request applies the state and
publishes it on the attribute topic, that a shared-attribute update re-applies
and reports, and that a server-side RPC is applied, answered on
`v1/devices/me/rpc/response/<id>` with `success`/`desired`/`applied`, and also
published as attribute + telemetry.

### ThingsBoard application, RGB mode

```bash
cmake -S tests/tb_application \
  -B /tmp/klc_tb_application_rgb \
  -DCMAKE_C_FLAGS=-DCONFIG_KLC_LAMP_TYPE_RGB=1
cmake --build /tmp/klc_tb_application_rgb
ctest --test-dir /tmp/klc_tb_application_rgb --output-on-failure
```

In addition to the PWM checks, this build checks:

- RGB attributes `red`, `green`, and `blue`,
- strict RGB channel validation in the range 0..255,
- `setColor` RPC behavior,
- RGB telemetry and RPC responses,
- backward-compatible white defaults when no RGB triplet is present.

### MQTT/TLS configuration

```bash
cmake -S tests/mqtt_cfg -B /tmp/klc_mqtt_cfg
cmake --build /tmp/klc_mqtt_cfg
ctest --test-dir /tmp/klc_mqtt_cfg --output-on-failure
```

Runs two test executables. They check:

- strict `mqtt.json` parsing,
- verified TLS-only policy,
- hostname and port validation,
- CA and client certificate path validation,
- skip-verify rejection,
- broker URL returned by `mqtt_cfg_get_server_url()` only after a verified apply (and bounded by the caller buffer),
- fail-off on configuration errors,
- trusted TLS connection,
- unknown CA and hostname mismatch failures,
- plaintext and invalid certificate-path rejection.

### Home Assistant application

```bash
cmake -S tests/ha_application -B /tmp/klc_ha_application
cmake --build /tmp/klc_ha_application
ctest --test-dir /tmp/klc_ha_application --output-on-failure
```

Runs five test executables. The first four are host unit suites over the
platform doubles; they check the state document (`light.on`,
`light.brightness`, `pwm_duty`, `connection_state`, `uptime_ms`), the overflow
suppression of an oversized document, the `set_light` / `set_brightness`
command contract including rejection of an out-of-range brightness, and the
conformance of the published entities with the platform discovery bundle (no
duplicate product entity, D2).

`ha_broker_integration_tests` (TASK-510, H5) is the product-level counterpart
of the ThingsBoard broker suite: it drives the real `ha_application` through
`mqtt_cfg_get_integration_params()`, the real platform `hq_integration` and the
real Mongoose transport against a local TLS broker that demands a client
certificate. On the wire it asserts the accepted and rejected lamp commands,
the correlated answers on `.../cmd/<name>/res`, the resulting state document,
no product publication while disconnected, the TASK-506A READY-triggered
release of the fail-off barrier (and its refusal when the parameters were never
exported), and that the applied transport is the verified snapshot of the
exported `/cert` paths with no unverified-TLS fallback. Verified mTLS,
discovery, availability and last-will behaviour are covered by the platform
suites and are deliberately not duplicated here.

The suite needs operator certificate material and a broker; it is not
self-contained. Point it at the certificate set and start a listener that
requires a client certificate (the exact commands are in
`docs/HA_MIGRATION_PLAN.md` §7.7):

```bash
HQ_HA_IT_CERT_DIR=/path/to/operator/certs \
  ctest --test-dir /tmp/klc_ha_application \
        -R ha_broker_integration_tests --output-on-failure
```

Without a reachable mTLS broker, or without the certificate set, it exits
**77** and ctest reports *Skipped* — never a pass. That is why the CI host
matrix runs it with no mTLS broker and stays green. Never copy, print or commit
`client.key`, `ca.key` or `server.key` (section 10).

### OTA manager

```bash
cmake -S tests/ota_manager -B /tmp/klc_ota_manager
cmake --build /tmp/klc_ota_manager
ctest --test-dir /tmp/klc_ota_manager --output-on-failure
```

Checks OTA lifecycle supervision, progress handling, indicator ownership, failure recovery, restart scheduling and updater initialization retries (`ota_manager_tests`), plus the OSAL-owned boot confirmation (`ota_boot_confirm_tests`, TASK-414): `osal_ota_init()` runs exactly once at boot and never confirms, the running image is confirmed only while the application is `ONLINE`, and a failed confirmation is retried on a bounded schedule. The ThingsBoard supervisor never confirms the image itself.

`ota_profile_split_tests` (TASK-507) asserts the *profile split* of the OTA path against the tracked build files: the Home Assistant defconfig keeps `CONFIG_HQ_OTA_HTTP` off and the ThingsBoard integration out, both defconfigs keep `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, `components/ota_manager/CMakeLists.txt` compiles `ota_boot_confirm.c` in both profiles while it asks for `hq_thingsboard` (which carries `tb_ota_manager`) only in the ThingsBoard branch, `ota_boot_confirm.c` stays free of any ThingsBoard symbol, and `main/CMakeLists.txt` keeps `ota_manager`. This is the D3 = (c) decision made checkable — moving the ThingsBoard OTA supervisor into the HA image, or dropping the boot confirmation from it, fails here.

### Network manager

```bash
cmake -S tests/network_manager -B /tmp/klc_network_manager
cmake --build /tmp/klc_network_manager
ctest --test-dir /tmp/klc_network_manager --output-on-failure
```

Checks Wi-Fi adapter lifecycle, callback ownership, stale callback rejection, disconnect fail-off, RSSI reported only while started and connected, and credential erasure forcing onboarding (AP+STA) mode on the next start.

### Other component tests

The same pattern applies to the remaining standalone suites:

```bash
for test in app_config app_state device_identity lamp_fs wifi_provisioning_manager; do
  cmake -S "tests/$test" -B "/tmp/klc_$test"
  cmake --build "/tmp/klc_$test"
  ctest --test-dir "/tmp/klc_$test" --output-on-failure
done
```

These cover configuration schema validation, application state transitions and retry budgets, identity parsing and zeroization boundaries, LittleFS lifecycle, and Wi-Fi provisioning event handling. `tests/ota` contains on-target scripts (section 8), not a host CMake suite.

One known pre-existing, intermittent host failure was recorded in the audit:
`wifi_provisioning_manager_tests` segfaults rarely (about 1 run in 200 in the
audit, 0 in 200 after the cleanup) because the test double's `osal_log_printf`
is not thread-safe and the concurrency case drives it from several threads
(`docs/CLEANUP_INVENTORY.md` §6.1.7, owner: test maintainer). It is unrelated
to the migration; re-run the project before treating a failure as a
regression.  The full matrix was green in both PWM and RGB modes for every
migration stage, including the L7 verification.

## 3. hq_platform ThingsBoard Tests

Initialize the platform test dependency if needed:

```bash
git -C platform/hq_platform submodule update --init tests/unity
```

Build and run the complete platform ThingsBoard test binary.  `HQ_DEFCONFIG`
must be an **absolute** path: the platform configuration generator runs with
the platform root as its working directory.

```bash
cmake -S platform/hq_platform -B /tmp/hqp_build \
  -DHQ_DEFCONFIG=$PWD/platform/hq_platform/defconfig/posix.defconfig \
  -DHQ_BUILD_TESTS=ON
cmake --build /tmp/hqp_build --target tb_tests
/tmp/hqp_build/tests/tb_tests
```

The platform suite covers 79 tests at the pinned commit, including:

- ThingsBoard client lifecycle,
- MQTT publish, subscribe, reconnect, and request handling,
- telemetry and attribute payload shapes,
- combined client/shared attribute request (`tb_attributes_request`),
- provisioning and claiming,
- firmware update protocol and checksum handling,
- RPC transport behavior,
- the `hq_integration` contract used by the L6 decision
  (`components/tb_application/README.md`).

## 4. ESP-IDF Firmware Build

```bash
source ../esp-idf-v5.5.4/export.sh
idf.py build
```

The active project configuration is RGB mode with three PWM pins:

```text
CONFIG_KLC_LAMP_TYPE_RGB=y
CONFIG_KLC_LED_RGB_GPIO_R=18
CONFIG_KLC_LED_RGB_GPIO_G=19
CONFIG_KLC_LED_RGB_GPIO_B=21
```

The generated application image is:

```text
build/kitchen_led_controller.bin
```

The build also verifies the partition table, OTA slot size, bootloader rollback configuration, and link-time integration of all product components.

## 5. Flash Application Firmware

The normal flash command updates the bootloader, partition table, OTA metadata, and application image. It does not overwrite LittleFS storage at `0x3A0000`:

```bash
idf.py flash -p /dev/ttyUSB1
```

Capture startup logs:

```bash
timeout 1m idf.py monitor -p /dev/ttyUSB1 | tee /tmp/klc_boot.log
```

Expected startup evidence includes:

```text
Firmware: title=kitchen_led_controller version=...
Filesystem ready: storage mounted at /littlefs
mqtt_cfg: verified transport configured: mqtts://...
```

## 6. Rebuild and Flash LittleFS Storage

**These ThingsBoard scripts are retained.** D1 was closed as *retain both
profiles* on 2026-12-12 (`docs/HA_MIGRATION_PLAN.md` §5.1/§11,
`docs/CLEANUP_INVENTORY.md` §13), so everything in this section and in
sections 7, 8 and 8.1 is the live procedure for the ThingsBoard profile — it is
not deprecated by the Home Assistant migration. The Home Assistant profile's
provisioning path is the separate serial channel of
`scripts/manufacturing/` (`docs/HA_MIGRATION_PLAN.md` §5.6).

Use this only when Wi-Fi, provisioning, certificates, or configuration documents change:

```bash
source caredentials/device_env.sh
./scripts/thingsboard/provision_lamp.sh
```

The script:

- creates `device.json`, `manufacturing.json`, `mqtt.json`, and `provisioning.json`,
- copies the ThingsBoard CA certificate,
- creates `wifi_ap.json` using the current Wi-Fi values,
- builds a 384 KiB LittleFS image,
- flashes only the storage partition at `0x3A0000`,
- resets the device.

Because the script removes the previous `identity.json`, the test ThingsBoard device must be deleted first when using `Allow creating new devices`:

```bash
python3 scripts/thingsboard/reset_provisioned_lamp.py \
  --api-key-file caredentials/thingboard_token \
  --device-name klc-kitchen-99
```

Then monitor the enrollment:

```bash
timeout 2m idf.py monitor -p /dev/ttyUSB1 | tee /tmp/klc_provisioning.log
```

Expected evidence:

```text
Network connected
/provision/response ... "status":"SUCCESS"
mqtt_cfg: verified transport configured
sync source=default
applied complete valid desired state
```

## 7. ThingsBoard REST/API Verification

```bash
export TB_BASE_URL=http://home-assistance.local:8080
export TB_API_KEY="$(cat caredentials/thingboard_token)"
export DEV_NAME=klc-kitchen-99

tb() {
  curl -sS -H "Content-Type: application/json" \
    -H "X-Authorization: ApiKey ${TB_API_KEY}" "$@"
}

export DEV_ID=$(tb "$TB_BASE_URL/api/tenant/devices?deviceName=$DEV_NAME" | jq -r .id.id)

tb "$TB_BASE_URL/api/plugins/telemetry/DEVICE/$DEV_ID/values/attributes/CLIENT_SCOPE"
tb "$TB_BASE_URL/api/plugins/telemetry/DEVICE/$DEV_ID/values/attributes/SHARED_SCOPE"
tb "$TB_BASE_URL/api/plugins/telemetry/DEVICE/$DEV_ID/values/timeseries?keys=power,brightness,red,green,blue,rssi,fw_state,current_fw_version"
```

For a two-way RPC test:

```bash
tb -X POST "$TB_BASE_URL/api/rpc/twoway/$DEV_ID" \
  -d '{"method":"setColor","params":{"red":255,"green":0,"blue":64},"timeout":10000}'
```

Then verify client attributes and telemetry again. A restart should restore the applied state from client attributes.

## 8. OTA Verification Through ThingsBoard

Note: bootloader rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`) lives in the bootloader, which OTA never updates. Rollback only works after the bootloader built with it has been flashed once over serial (`idf.py flash`).

Build the image and deploy it through the repository helper:

```bash
python3 scripts/thingsboard/ota_deploy.py deploy \
  --device klc-kitchen-99 \
  --file build/kitchen_led_controller.bin \
  --allow-shared-profile \
  --wait 0
```

Monitor while the device is online:

```bash
timeout 5m idf.py monitor -p /dev/ttyUSB1 | tee /tmp/klc_ota.log
```

Expected sequence:

```text
DOWNLOADING
progress
image activated
restarting into the new firmware
Firmware: ... version=<new-version>
last_state=UPDATED
```

For automated log assertions:

```bash
python3 tests/ota/on_target_ota_check.py \
  --expect update \
  --from-version 1.0.2 \
  --to-version 1.0.3 \
  --deploy-file build/kitchen_led_controller.bin \
  --device klc-kitchen-99 \
  --deploy-args "--allow-shared-profile" \
  --duration 300
```

Always clear the shared firmware assignment afterward:

```bash
python3 scripts/thingsboard/ota_deploy.py unassign --device klc-kitchen-99
```

## 8.1 OTA Boot Confirmation And Rollback (HIL)

The OSAL is the single owner of the bootloader handshake (TASK-414 /
`docs/MIGRATION_PLAN.md` §3.6): `osal_ota_init()` runs once during boot and
only reads the running slot's state, then `osal_ota_confirm_running_image()`
runs from the supervisor's `ONLINE` state.  `tb_ota_manager` drives only the
ThingsBoard download/apply lifecycle.  Since
`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` is set in all three
`sdkconfig.defaults*` files, an image that fails any gate before `ONLINE`
stays unconfirmed and the bootloader reverts to the previous slot.

Stable log markers:

```text
[osal_ota] Running OTA image pending verification
[ota_boot] Running OTA image pending confirmation; confirming only after online
[osal_ota] Running OTA image confirmed        <- follows "--> online"
[ota_boot] Running OTA image confirmed
[ota_boot] Running OTA image already confirmed <- boot after a confirmed image
```

`tests/ota/hil_boot_confirm.py stage` writes an image into an OTA slot and
selects it as `ESP_OTA_IMG_NEW`; the next boot is then the single
`PENDING_VERIFY` boot that can confirm it.  `check` asserts the markers of a
captured log (`--expect confirm|reboot|rollback`).

Rollback needs the bootloader that was built with the rollback symbol, so
flash once over serial (`idf.py flash`) before running these scenarios.

Normal confirmation across a reboot:

```bash
python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 --image /tmp/klc-ok.bin
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_confirm.log
python3 tests/ota/hil_boot_confirm.py check --expect confirm \
  --log /tmp/klc_confirm.log --version <new-version>

# reset the board
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_reboot.log
python3 tests/ota/hil_boot_confirm.py check --expect reboot \
  --log /tmp/klc_reboot.log --version <new-version>
```

Rollback after an image fails a gate before `ONLINE`:

```bash
python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 --image /tmp/klc-bad.bin
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_rb_boot1.log
# reset the board
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_rb_boot2.log
python3 tests/ota/hil_boot_confirm.py check --expect rollback \
  --log /tmp/klc_rb_boot1.log --log /tmp/klc_rb_boot2.log \
  --version <bad-version> --previous <old-version>
```

`--log` may be repeated: the consecutive boots of one run are validated in
the given order.  Both outcomes must be recorded before the stage is
considered complete.

### 8.1a The same L5 evidence under the Home Assistant profile (TASK-507)

The HA profile has no OTA download/apply path (D3 = (c) defer,
`docs/HA_MIGRATION_PLAN.md` §4.6b), so the only thing that can put a slot in
`PENDING_VERIFY` there is this helper — which makes it the right tool to prove
that the confirmation ownership did not move with the integration change.
Recorded on `/dev/ttyUSB1` (ESP32-WROOM-32D, `c0:49:ef:e8:24:b8`) while the
device's stored certificate was stale, i.e. the profile could never reach
`ONLINE`:

```bash
# build the HA profile at a new version, stage it, then boot it once
idf.py -DHQ_PROFILE=homeassistant fullclean
idf.py -DHQ_PROFILE=homeassistant -DPROJECT_VER=0.1.2 build
python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 \
  --image build/kitchen_led_controller.bin
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_hil_confirm.log
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_hil_rollback_boot2.log
python3 tests/ota/hil_boot_confirm.py check --expect rollback \
  --log /tmp/klc_hil_confirm.log --log /tmp/klc_hil_rollback_boot2.log \
  --version 0.1.2 --previous 0.1.1
```

Observed: the staged image reported `[osal_ota] Running OTA image pending
verification` and `[ota_boot] Running OTA image pending confirmation;
confirming only after online`, never reached `--> online`, and was never
confirmed; after the reset the bootloader selected the previous slot again
(`Firmware: ... version=0.1.1 partition=ota_0`).  The checker reports
`== 0 failure(s)`.  The `check --expect confirm` half needs a device that can
actually reach `ONLINE` (broker credentials per TASK-508); it is exercised by
TASK-512/TASK-515.

### 8.1b Staging and the restart/connection-loss rehearsal (TASK-514)

Two constraints of `hil_boot_confirm.py stage` that cost time and are not
obvious from its `--help`, both hit during TASK-514:

* `stage` leaves the chip in the ROM loader (`--after no_reset`), so the **next**
  reset is the only boot that can confirm. Capture it by opening the serial port
  *before* releasing reset — a reader started after the reset loses the ROM
  banner and the `Firmware:` line the checker anchors on. Open `/dev/ttyUSB1` at
  115200, hold `RTS` low ~250 ms, then read for ~40 s.
* `idf.py flash` rewrites `ota_data_initial.bin`, which re-selects `ota_0` as
  `VALID` and destroys the staged entry: flash first, then stage. Repeating the
  confirm case on a freshly flashed image therefore means flashing, staging, and
  only then resetting.

TASK-514 also rehearsed, on the same device and image, the connection-loss cases
no host test covers (`docs/HA_MIGRATION_PLAN.md` §7.3a.3–7.3a.6):

* **an unclean broker-side disconnect** — a second MQTT client taking the
  device's own client id, which is how a broker stop looks to the device when the
  broker host cannot be administered. The retained `offline` will fires, Home
  Assistant marks all three entities `unavailable` within the same second, and
  four consecutive backoff retries each republish discovery, the will and
  `online`;
* **a wrong trust anchor** — a storage image whose only change is
  `/cert/ca.crt`: every attempt ends `tls --tls-failed → safe-off` with an X.509
  error, `retry-due` keeps the 2 s/30 s backoff, and no `mqtt://` endpoint ever
  appears in the log;
* **retained documents as observed** — a fresh verified subscriber receives only
  the availability document, so the state/discovery retains (and the un-retained
  `online`) remain the platform gap of `docs/HA_MIGRATION_PLAN.md` §8.2.

The device must be left with the original storage image and the HA profile
flashed; TASK-514 verified the restore with a `read_flash` SHA-256 comparison
against the pre-case read-back.

**The `confirm` half has since passed** (TASK-512, after the device was
provisioned with the HA certificate material — `docs/HA_MIGRATION_PLAN.md`
§7.1a):

```bash
idf.py -DHQ_PROFILE=homeassistant fullclean && idf.py -DHQ_PROFILE=homeassistant build
idf.py -p /dev/ttyUSB1 flash
python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 \
  --image build/kitchen_led_controller.bin
timeout 1m idf.py monitor -p /dev/ttyUSB1 > /tmp/klc_hil_ota_confirm.log
python3 tests/ota/hil_boot_confirm.py check --expect confirm \
  --log /tmp/klc_hil_ota_confirm.log --version 0.1.1
```

Observed: `state=PENDING_VERIFY`, then the four HA gates, then
`tls --tls-connected(mqtt)--> online`, then `[osal_ota] Running OTA image
confirmed` / `[ota_boot] Running OTA image confirmed` — the confirmation
strictly after `ONLINE`, no confirmation before it, no `Backtrace:`; checker
`== 0 failure(s)`.  Both halves of L5 are therefore recorded on the target,
under the HA profile, with no `tb_ota_manager` in the image.

A **manual serial flash** (`idf.py flash`) is *not* a `PENDING_VERIFY` boot: it
writes the active slot and `ota_data_initial.bin`, so the image boots `VALID`
and confirmation is not owed.  The confirmation invariant is still the same one
above and it is what gates `ONLINE` in both cases; see `README.md`
§"Firmware updates under the Home Assistant profile" for the operator
procedure and `docs/HA_MIGRATION_PLAN.md` §4.6b for the risks of the option.

> On-target finding from this run (fixed in `sdkconfig.defaults`, do not
> regress it): the first HA-profile boot used to abort with
> `***ERROR*** A stack overflow in task Tmr Svc` and reboot, because the
> platform MQTT client builds a ~1.8 KiB command on a FreeRTOS
> software-timer callback stack that ESP-IDF defaults to 2048 B.  The product
> sets `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH=4096`; without it the
> flash/monitor gate fails with a `Backtrace:`.  The platform-side fix is
> recorded in `docs/HA_MIGRATION_PLAN.md` §8.2.

## 9. Full Regression Command

Everything CI does is a script in `scripts/ci/`, and the scripts are what you
run locally: there is no second copy of the commands in the workflow. The only
differences between a CI run and a local run are the material the environment
provides (brokers, operator certificates) and the platform suite, which the
product repository does not own.

```bash
set -e
cd ~/projects/hq_led_lamp
source ../esp-idf/export.sh          # the profile builds below need it

# 1. Both product profiles, fullclean, one build directory per profile.
#    (workflow job `build-esp32`: scripts/ci/profile_builds.sh)
bash scripts/ci/profile_builds.sh

# 2. The host matrix: every project under tests/, discovered from the tree, plus
#    the Python tooling checks. (workflow job `host-tests`:
#    scripts/ci/host_matrix.sh)
bash scripts/ci/host_matrix.sh

# 3. The source-level migration gates (README pin vs gitlink, retired
#    symbols, rollback symbol, single OSAL confirmation owner, host matrix vs
#    the tree, both product profile closures, the workflow contract, the
#    FreeRTOS timer-task stack floor, and the retained ThingsBoard disposition
#    of D1).
python3 scripts/ci/check_migration_gates.py
```

The host matrix is broker-aware instead of broker-dependent. Two suites are
registered with `SKIP_RETURN_CODE 77` and report *Skipped* — listed as
**NOT RUN** in the matrix summary, never as a pass — unless their environment
exists:

| Suite | Environment | In CI |
| --- | --- | --- |
| `tests/tb_application` → `tb_broker_integration_tests` | `TB_IT_MQTT_URL` (plaintext broker) | the workflow starts `mosquitto` on `127.0.0.1:1884`, so it **runs** |
| `tests/ha_application` → `ha_broker_integration_tests` (TASK-510) | `HQ_HA_IT_CERT_DIR` + `HQ_HA_IT_BROKER_URL` (mTLS listener, operator certificates) | **not run**: no operator material in CI. The platform's own transport, discovery and last-will broker behaviour is covered by the pinned platform's job (`platform/hq_platform/scripts/validate_broker_integration_tests.sh`) |

To run the product mTLS suite locally, start the listener of
`docs/HA_MIGRATION_PLAN.md` §7.7 (it needs the `server.crt`/`server.key` of the
operator set, so it stays outside the repository) and pass the material:

```bash
CERT_DIR=/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209
TB_IT_MQTT_URL=mqtt://127.0.0.1:1884 HQ_HA_IT_CERT_DIR="$CERT_DIR" \
  bash scripts/ci/host_matrix.sh
```

Two checks of the matrix are not part of the workflow at all and are run only
when the operator has the material: the mTLS broker suite above, and every
on-target stage of sections 8 and 8.1. The serial/HIL checks (flash, monitor,
`Backtrace:` grep, OTA confirmation) are **not run** by CI — no runner has a
device — and they are recorded as not run, never as passed. They were run by
hand at TASK-512 (`docs/HA_MIGRATION_PLAN.md` §7.1a: boot gates, verified mTLS
connect, `ONLINE`, the `confirm` half of section 8.1a, no `Backtrace:`), whose
log is the operator record, not a CI artefact.

The platform suite is the pinned platform's own gate, not the product's; it is
run here against the same tree for a full local verification:

```bash
# platform suite; the defconfig path must be absolute (see section 3)
cmake -S platform/hq_platform -B /tmp/hqp_build \
  -DHQ_DEFCONFIG=$PWD/platform/hq_platform/defconfig/posix.defconfig \
  -DHQ_BUILD_TESTS=ON
cmake --build /tmp/hqp_build --target tb_tests
/tmp/hqp_build/tests/tb_tests

# the RGB variant of the ThingsBoard application suite
cmake -S tests/tb_application -B /tmp/klc_tb_application_rgb \
  -DCMAKE_C_FLAGS=-DCONFIG_KLC_LAMP_TYPE_RGB=1
cmake --build /tmp/klc_tb_application_rgb
ctest --test-dir /tmp/klc_tb_application_rgb --output-on-failure
```

On-target checks are separate and cannot be automated from this command:
section 8 (OTA through ThingsBoard) and section 8.1 (boot confirmation and
rollback via `tests/ota/hil_boot_confirm.py`).

## 10. Security Notes

`caredentials/device_env.sh` contains Wi-Fi and bootstrap secrets and must remain local-only. Do not paste its contents into logs, issue trackers, or commits. Production deployments should use per-device secrets, flash encryption, Secure Boot, and a secure manufacturing process.
