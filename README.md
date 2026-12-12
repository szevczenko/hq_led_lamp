# Kitchen LED Controller

Kitchen LED controller firmware for ESP32-WROOM-32D.  The lamp output drives
MOSFETs through PWM.  The variant is a product Kconfig choice in
`main/Kconfig.projbuild` — **RGB** (three channels) or **PWM** (one channel);
the tracked `sdkconfig.defaults` selects RGB, while the Kconfig default is
PWM.  The device connects to a local ThingsBoard instance over MQTT with
verified TLS and a per-device access token.

ThingsBoard setup, shared attributes, dashboard controls, and troubleshooting
are documented in [docs/THINGSBOARD_USER_MANUAL.md](docs/THINGSBOARD_USER_MANUAL.md).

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
idf.py build
```

## Configuration: two Kconfig systems, one profile

The build reads two configurations, and each has exactly one home:

| Symbols | Declared in | Consumed by |
|---------|-------------|-------------|
| `CONFIG_HQ_*` — the platform component closure (OSAL, HAL, Wi-Fi, network, MQTT, provisioning, ThingsBoard, lifecycle gates) and the platform knobs (`OSAL_LOG_LEVEL`, `MONGOOSE_LOG_LEVEL`, `LITTLEFS_MALLOC_STRATEGY_DEFAULT`) | `platform/hq_platform/Kconfig` (read, never edited here) | `platform/hq_platform/cmake/configure.cmake`, which generates `hq_config.h` and `hq_config.cmake`; `cmake/hq_components.cmake` turns the closure into `EXTRA_COMPONENT_DIRS` |
| `CONFIG_KLC_*` — product policy (lamp type and pins, PWM frequency/resolution, factory reset, telemetry/sync budgets, OTA tuning, provisioning AP mode) plus the ESP-IDF symbols this product pins | `main/Kconfig.projbuild`, applied through `sdkconfig.defaults*` | the product components and `main/app_main.c` |

The single source of truth for the platform side is
`defconfig/kitchen_led_controller.defconfig`, selected by `HQ_DEFCONFIG` in the
root `CMakeLists.txt`.  A component disabled there is never offered to ESP-IDF,
so none of its sources is compiled; a component the product *requires* while
the defconfig disables it fails at configure time with a message naming the
symbol and the missing dependency
(`platform/hq_platform/scripts/validate_config.py`).  Symbols the platform
Kconfig does not know (the `CONFIG_KLC_*` and ESP-IDF names recorded in the
defconfig) are ignored by that generator and applied by ESP-IDF from
`sdkconfig.defaults*`.

`idf.py menuconfig` therefore only shows the product/ESP-IDF half.  To change
the platform component closure, edit the defconfig; to change product policy,
edit `main/Kconfig.projbuild` and the defaults files.

## Boot sequence

The application state machine (`components/app_state`, driven by
`main/app_main.c`) owns the full boot order:

```
boot -> safe-off -> filesystem -> configuration -> Wi-Fi
     -> provisioning (controller-driven: fresh device at init, or
        exhausted-credential fallback)
     -> verified MQTT/TLS -> state sync -> online
```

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

This flow is inherently radio-level and is verified on target: see
`tests/wifi_provisioning_manager/README.md` for the manual procedure, the
expected log signatures, the controller-driven failure-mode matrix (with
the on-target TASK-138/139 records as verification evidence) and the
automated monitor-log smoke check (`on_target_smoke_check.py`, part of the
standard flash/monitor loop).

## Platform submodule

`platform/hq_platform` is pinned to commit
`0ac5328b02ff3ea0811a3b683c3668e54a5aba73` (the same commit
`git submodule status` reports).  The platform provides the layered component
tree this product builds against:

```
platform/hq_platform/src/core/          hq_osal, hq_storage, hq_app_services
platform/hq_platform/src/hal/           hq_hal
platform/hq_platform/src/io/            hq_input
platform/hq_platform/src/connectivity/  hq_wifi, hq_mongoose, hq_mqtt,
                                        hq_net, hq_wifi_provisioning
platform/hq_platform/src/integrations/  hq_integration (header-only contract),
                                        hq_thingsboard
```

To bump the platform, update the submodule in a dedicated MR and update this
pin line in the same change; `scripts/ci/check_migration_gates.py` fails when
the two disagree.

## Repository structure

```
components/          12 product components: app_config, app_state,
                     device_identity, factory_reset, lamp_control, lamp_fs,
                     mqtt_cfg, network_manager, ota_manager, tb_application,
                     tb_provisioning, wifi_provisioning_manager
main/                ESP-IDF application entry point and product Kconfig
defconfig/           kitchen_led_controller.defconfig and
                     kitchen_led_controller_ha.defconfig — the two product
                     profiles the root project selects with HQ_PROFILE
cmake/               klc_validate.cmake — product board and pin validation
platform/hq_platform Git submodule — OSAL, HAL, Wi-Fi, MQTT, ThingsBoard
scripts/ci/          CI-side scripts, and what a local run uses: the two
                     profile builds, the host matrix, the source-level
                     migration gates
scripts/thingsboard/ ThingsBoard helpers: provisioning, claiming, OTA deploy,
                     device reset, payload generation, REST client
scripts/manufacturing/, scripts/server/
                     Empty placeholder directories (each holds only a
                     `.gitkeep`); no manufacturing or server tooling exists
                     there today
server/              Local ThingsBoard Docker Compose stack; its helper
                     scripts live in server/scripts/
tests/               Host-side unit and integration tests (14 CMake projects,
                     every one of them in the CI matrix) plus the on-target
                     scripts under tests/ota and the opt-in ThingsBoard suite
CMakeLists.txt       Root project
partitions.csv       OTA-capable partition table
sdkconfig.defaults   WROOM-32D build defaults
```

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

Both images are built from the same tree; only the profile selection differs:

```bash
source ~/esp-idf/export.sh

# ThingsBoard profile (the default)
idf.py fullclean && idf.py build

# Home Assistant profile
idf.py -DHQ_PROFILE=homeassistant fullclean
idf.py -DHQ_PROFILE=homeassistant build
```

`idf.py fullclean` plus removing the generated `sdkconfig` is what switches
profiles cleanly; `sdkconfig` is never committed (`.gitignore` covers it).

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

## Targets

The table records the evidence gathered for the migration
(`docs/MIGRATION_PLAN.md` §6, `docs/CLEANUP_INVENTORY.md` §11); it is **not**
a production-readiness claim — no Secure Boot, flash-encryption or
manufacturing step has been executed (`docs/PRODUCTION_SECURITY.md`,
`FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 are documentation only).

| Target          | Status |
|-----------------|--------|
| ESP32-WROOM-32D | Primary target, built from `sdkconfig.defaults`: `idf.py fullclean && idf.py build` verified, flashed and booted on a WROOM-32D (`--> online`, 0 backtraces). OTA boot confirmation across a reboot and bootloader rollback after a pre-`ONLINE` gate failure were exercised on the board with `tests/ota/hil_boot_confirm.py` (L5, `TESTING.md` §8.1). Provisioning portal, claiming and server-side RPC were **not** exercised end to end |
| ESP32-S3        | `sdkconfig.defaults.esp32s3` profile: configure **and build** verified; no S3 board, so no hardware verification |
| ESP32-C6        | `sdkconfig.defaults.esp32c6` profile: **configure only**. The build fails in the pinned platform: `platform/hq_platform/src/connectivity/hq_mongoose/mongoose.h` includes `soc/rtc_cntl_reg.h`, which ESP-IDF 5.5.4/5.5.5 ships only for the Xtensa targets. Not hardware-verified |

Neither the S3 nor the C6 profile selects its own lamp type, so both inherit
the base RGB selection; the intended pins for those boards are still undecided
(`docs/CLEANUP_INVENTORY.md` §5.2).

## License

MIT — see [LICENSE](LICENSE).
