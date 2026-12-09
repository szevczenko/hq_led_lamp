# hq_led_lamp — migration plan to the target hq_platform architecture

Status: **plan only** (TASK-027). No `hq_led_lamp` source file is changed by
this document; the migration itself starts with stage L0/L1 below.

Location: `hq_led_lamp/docs/MIGRATION_PLAN.md` — the product repository's
`docs/` directory, which is the path `hq_platform/docs/MIGRATION_PLAN.md`
(§8.1) points at.

## 0. Target revision this plan is written against

**`hq_platform` commit `0726ba98255f27fa8146f57c6af58526cf85ea6e`**
(`0726ba9`, branch `migration`, “TASK-026: Final documentation and CI”,
2026-10-31).

* **No tag exists at that commit.** `git tag` in `hq_platform` is empty and
  `git describe --tags --always` prints `0726ba9`. The optional release tag
  `v0.1.0` from `hq_platform/docs/MIGRATION_PLAN.md` §4/M6 has not been
  created, so the plan is written against a commit, not a tag. If the tag is
  created later, it must point at `0726ba9` or at a descendant, and this
  section must name it.
* **Current `hq_led_lamp` pin:** `platform/hq_platform` =
  `bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f` (branch `feature/claiming`,
  `git submodule status`).
* **Known inconsistency:** `README.md` (“Platform submodule”) still claims
  `e2a6d1bbd975b006981ee7ab871dec6284c45a48`. Stage L1 fixes the pin and the
  README in one commit.

Sources of truth for the target state:

| Document | What it fixes |
| --- | --- |
| `hq_platform/docs/MIGRATION_PLAN.md` | platform migration stages, decisions, deferred CAN scope |
| `hq_platform/docs/ARCHITECTURE.md` | layer tree, dependency matrix, profiles, gates |
| `hq_platform/docs/KCONFIG_GUIDE.md` | Kconfig/defconfig model, negative configuration tests |
| `hq_platform/docs/HQ_PLATFORM_BUILD_SYSTEM.md` | build system, component registry, `hq_config.h` |
| `hq_platform/docs/DEVICE_INFO.md` | `device.json` schema 2 (`integration_id`) |
| `hq_platform/docs/SECURE_BOOT_AND_OTA_ARCHITECTURE.md`, `osal_ota.h` | OTA slot, boot confirmation and rollback |
| `c4_model/documentation/04-hq-platform-repo-layout.md`, `c4_model/decisions/0004-*.md` | normative repo layout and dependency matrix |

## 1. Scope and invariants

`hq_led_lamp` stays the product repository. Its current product-owned
components (`lamp_control`, `lamp_fs`, `app_config`, `device_identity`,
`network_manager`, `mqtt_cfg`, `wifi_provisioning_manager`, `tb_application`,
`tb_provisioning`, `ota_manager`, `factory_reset`, `app_state`) are reviewed
for necessity during the cleanup. Retained components are then adapted to the
platform without intentionally changing product behaviour.

Rules for every stage:

1. No compatibility shims, aliases or deprecation layers. There are no
   products and no releases; breaking changes are allowed.
2. Enablement is expressed only by Kconfig/defconfig. A component that is not
   enabled must be absent from the build; an inconsistent configuration must
   fail at configure/CMake time, never at link time.
3. Dependencies point downwards only (`core -> hal -> io -> domain`;
   connectivity/fieldbus depend on core and hal; integrations may depend on
   all lower layers). A lower layer never includes a higher one. This applies
   to the product components as well: no product component may bypass a
   platform component and reach into a layer below it.
4. One stage = one commit; the repository builds and the host test matrix
   passes after every stage.
5. CAN/fieldbus (`hq_can`, `hq_canopen`, J1939/ISOBUS, `hq_update_can`) is
   out of scope — deferred to `tasks/hq_platform-can-tasks.md`. This plan
   needs no CAN hardware.
6. The Home Assistant integration is not part of the first product profile;
   `hq_led_lamp` keeps ThingsBoard (`HQ_INTEGRATION_THINGSBOARD`).
7. Stages that are pure moves/renames do not change product logic.

## 2. Snapshots

### 2.1 What `hq_led_lamp` consumes today (submodule `bd8f26f`)

| Old component | Old path under `platform/hq_platform` | Used by (product files) |
| --- | --- | --- |
| `osal` | `src/osal` | every product component and `main/app_main.c` |
| `hq_storage` | `src/hq_storage` | `components/lamp_fs` |
| `hq_app_services` | `src/hq_app_services` | `app_state`, `app_config`, `device_identity` |
| `hq_hal` | `src/hal/hq_hal`, headers in `src/hal/include` | `lamp_control`, `factory_reset`, `network_manager` tests |
| `hq_input` | `src/hq_input` | `factory_reset` |
| `mongoose` | `src/mongoose` (`mongoose_process.h`, `mqtt_app.h`, `mqtt_config.h`) | `mqtt_cfg`, `wifi_provisioning_manager`, `main` |
| `wifi` | `src/wifi` (`wifi_managment.h`) | `wifi_provisioning_manager` |
| `hq_net` | `src/hq_net` | `network_manager` |
| `thingsboard` | `src/thingsboard` (`tb_*.h`) | `device_identity`, `ota_manager`, `tb_application`, `tb_provisioning` |
| `wifi_provisioning` | `src/wifi_provisioning` | `wifi_provisioning_manager` |

The root `CMakeLists.txt` hard-codes these directories in
`EXTRA_COMPONENT_DIRS` and pins `HQ_DEFCONFIG` to
`platform/hq_platform/defconfig/esp.defconfig`; that defconfig only controls
the old `osal`/`cmd`/`mongoose`/`wifi_provisioning` symbols, so every other
component is always compiled in.

### 2.2 Target components, paths and symbols (`hq_platform` @ `0726ba9`)

| Component (ESP-IDF name = POSIX target) | Target path | Kconfig symbol | Profile default |
| --- | --- | --- | --- |
| `hq_osal` | `src/core/hq_osal` | `HQ_OSAL` | `y` |
| `hq_storage` | `src/core/hq_storage` | `HQ_STORAGE` | `y` |
| `hq_app_services` | `src/core/hq_app_services` | `HQ_APP_SERVICES` | `y` |
| `hq_hal` | `src/hal/hq_hal` (headers in `src/hal/hq_hal/include`) | `HQ_HAL` | `y` |
| `hq_input` | `src/io/hq_input` | `HQ_INPUT` | `y` |
| `hq_safety` | `src/domain/hq_safety` | `HQ_SAFETY` | `y` (not used by the lamp) |
| `hq_puzzle` | `src/domain/hq_puzzle` | `HQ_PUZZLE` | `y` (not used by the lamp) |
| `hq_wifi` | `src/connectivity/hq_wifi` | `HQ_WIFI` | `y` |
| `hq_mongoose` | `src/connectivity/hq_mongoose` | `HQ_MONGOOSE` | `y` |
| `hq_net` | `src/connectivity/hq_net` | `HQ_NET`, backend `HQ_NET_WIFI` / `HQ_NET_ETH` | `y` |
| `hq_mqtt` | `src/connectivity/hq_mqtt` (`include/mqtt_app.h`, `include/mqtt_config.h`) | `HQ_MQTT`, `HQ_MQTT_BACKEND_MONGOOSE` | `y` |
| `hq_ota_http` | `src/connectivity/hq_ota_http` | `HQ_OTA_HTTP` | `y` (not used by the lamp) |
| `hq_wifi_provisioning` | `src/connectivity/hq_wifi_provisioning` | `HQ_WIFI_PROVISIONING` | `n` |
| `hq_integration` | `src/integrations/hq_integration` (header-only contract) | `HQ_INTEGRATION_API` | `y` |
| `hq_thingsboard` | `src/integrations/hq_thingsboard` | `HQ_THINGSBOARD` (derived from `HQ_INTEGRATION_THINGSBOARD`) | `y` |
| `hq_homeassistant` | `src/integrations/hq_homeassistant` | `HQ_HOMEASSISTANT` (choice `HQ_INTEGRATION`) | `n` |
| `hq_cmd` | `src/tools/hq_cmd` | `HQ_CMD` | `n` |

Two properties of the new tree matter for the product build:

* `cmake/hq_components.cmake` is the single component registry
  (`hq_register_component(<name> DIR <dir> SYMBOL <SYM>)`); a consuming
  project fills `EXTRA_COMPONENT_DIRS` with
  `hq_components_esp_dirs(... COMPONENTS ...)`. Naming a component that the
  configuration disables is a **configure-time** `FATAL_ERROR`.
* Every platform component puts `${HQ_CONFIG_DIR}` (the directory of the
  generated `hq_config.h`) into its **public** include directories, e.g.
  `src/core/hq_app_services/CMakeLists.txt` and
  `src/connectivity/hq_net/CMakeLists.txt`. A consumer that requires the
  component therefore sees `hq_config.h` without adding the path itself.

### 2.3 `hq_led_lamp` layout (unchanged by the migration)

```text
hq_led_lamp/
├─ CMakeLists.txt                  ESP-IDF project, HQ_REPO_ROOT, HQ_DEFCONFIG
├─ cmake/klc_validate.cmake        product PWM/GPIO/partition validation
├─ components/<12 product components>
├─ main/{CMakeLists.txt,Kconfig.projbuild,app_main.c}
├─ platform/hq_platform            git submodule
├─ partitions.csv                  2 OTA slots + littlefs "storage"
├─ sdkconfig.defaults{,.esp32s3,.esp32c6}
├─ scripts/thingsboard/generate_lamp_payload.py
├─ tests/<one host CMake project per component>
└─ .github/workflows/build.yml
```

## 3. Changes on the `hq_led_lamp` side

### 3.1 Platform pin and root build files

Files: `.gitmodules` (no change), submodule pointer, `CMakeLists.txt`,
`main/CMakeLists.txt`, every `components/*/CMakeLists.txt`,
`cmake/klc_validate.cmake` (comments only), `README.md`.

1. Bump `platform/hq_platform` to `0726ba9` (or a descendant) and update the
   README pin.
2. Replace the hand-written component list with the registry, exactly as
   `hq_platform/examples/smart_home_button/esp/CMakeLists.txt` does:

   ```cmake
   get_filename_component(HQ_REPO_ROOT
       "${CMAKE_CURRENT_LIST_DIR}/platform/hq_platform" ABSOLUTE)

   # Product profile: only the components the lamp uses.
   set(HQ_DEFCONFIG
       "${CMAKE_CURRENT_LIST_DIR}/defconfig/kitchen_led_controller.defconfig")

   include(${HQ_REPO_ROOT}/cmake/configure.cmake)
   include(${HQ_CONFIG_CMAKE})
   include(${HQ_REPO_ROOT}/cmake/esp.cmake)
   include(${HQ_REPO_ROOT}/cmake/modules.cmake)

   include(${HQ_REPO_ROOT}/cmake/hq_components.cmake)
   hq_components_esp_dirs(HQ_COMPONENT_DIRS COMPONENTS
       hq_osal hq_hal hq_storage hq_app_services hq_input
       hq_wifi hq_mongoose hq_mqtt hq_net hq_wifi_provisioning
       hq_integration hq_thingsboard)
   set(EXTRA_COMPONENT_DIRS ${HQ_COMPONENT_DIRS})

   include($ENV{IDF_PATH}/tools/cmake/project.cmake)
   project(kitchen_led_controller)
   ```

   The old list also repeated `${CMAKE_CURRENT_LIST_DIR}/components`, which is
   the default ESP-IDF project component directory and is discovered without
   an `EXTRA_COMPONENT_DIRS` entry; keeping or dropping that line both build,
   the registry call above is what replaces the ten hard-coded platform
   paths.
3. `hq_cmd`, `hq_safety`, `hq_puzzle`, `hq_ota_http` and
   `hq_homeassistant` are **not** requested; the product defconfig disables
   them so the registry never offers them.
4. Keep the product provisioning AP identity (`KLC_WIFI_AP_NAME` /
   `KLC_WIFI_AP_PASSWORD` → `WIFI_AP_NAME` / `WIFI_AP_PASSWORD`) in the root
   `CMakeLists.txt`; the new API still takes the AP identity in
   `hq_net_wifi_config_t` (section 3.4).
5. Keep `include(${CMAKE_CURRENT_LIST_DIR}/cmake/klc_validate.cmake)`; only
   its comments change (`src/hal/esp/hal_pwm_esp.c` →
   `src/hal/hq_hal/esp/hal_pwm_esp.c`).
6. `main/Kconfig.projbuild` stays: product symbols are ESP-IDF Kconfig
   symbols, not platform symbols (section 3.3).

### 3.2 Component names and `REQUIRES`

Product component names stay; only platform dependency entries change.

| File | Old entry | New entry |
| --- | --- | --- |
| `components/app_config/CMakeLists.txt` | `osal`, `json`, `hq_app_services` | `hq_osal`, `json`, `hq_app_services` |
| `components/app_state/CMakeLists.txt` | `hq_app_services` + priv `osal`, `lamp_control` | `hq_app_services` + priv `hq_osal`, `lamp_control` |
| `components/device_identity/CMakeLists.txt` | priv `osal`, `json`, `app_config`, `lamp_control`, `thingsboard` | priv `hq_osal`, `json`, `app_config`, `lamp_control`, `hq_thingsboard` |
| `components/factory_reset/CMakeLists.txt` | `hq_input`, `hq_hal` | unchanged (`factory_reset` wraps `hq_factory_reset` / `hq_button`) |
| `components/lamp_control/CMakeLists.txt` | `hq_hal` | unchanged |
| `components/lamp_fs/CMakeLists.txt` | `hq_storage` | unchanged |
| `components/mqtt_cfg/CMakeLists.txt` | priv `mongoose`, `osal`, `json`, `lamp_control`, `device_identity` | priv `hq_mqtt`, `hq_osal`, `json`, `lamp_control`, `device_identity` |
| `components/network_manager/CMakeLists.txt` | priv `hq_net`, `lamp_control`, `osal` | priv `hq_net`, `lamp_control`, `hq_osal` |
| `components/ota_manager/CMakeLists.txt` | priv `thingsboard`, `osal` | priv `hq_thingsboard`, `hq_osal` |
| `components/tb_application/CMakeLists.txt` | priv `thingsboard`, `lamp_control`, `osal`, `json` | priv `hq_thingsboard`, `lamp_control`, `hq_osal`, `json` |
| `components/tb_provisioning/CMakeLists.txt` | priv `osal`, `json`, `thingsboard` | priv `hq_osal`, `json`, `hq_thingsboard` |
| `components/wifi_provisioning_manager/CMakeLists.txt` | priv `wifi`, `mongoose`, `osal`, `wifi_provisioning` | priv `hq_wifi`, `hq_mongoose`, `hq_osal`, `hq_wifi_provisioning` |
| `main/CMakeLists.txt` | `osal`, `mongoose`, `thingsboard` (+ product components, `app_update`, `esp_app_format`) | `hq_osal`, `hq_mongoose`, `hq_thingsboard` |

Notes:

* `json` stays the **ESP-IDF** cJSON component; on the POSIX host build the
  platform exposes `hq_cjson`, which the product host tests already link.
  `mqtt_cfg` needs `hq_mqtt` (the public `mqtt_app.h` / `mqtt_config.h`
  moved there) and no longer needs `hq_mongoose` because it uses no Mongoose
  symbol.
* `wifi_provisioning_manager` keeps `hq_mongoose` because it calls
  `MongooseProcess_IsRunning()` / `MongooseProcess_Invoke()`.
* `hq_hal` headers moved from `src/hal/include` to `src/hal/hq_hal/include`.
  Since both builds derive the include path from the component name, only the
  test projects that hard-code platform directories need path edits
  (section 3.7).

### 3.3 Product defconfig and Kconfig symbols

Add `defconfig/kitchen_led_controller.defconfig` (in the `hq_led_lamp`
repository). It is the only place that defines the platform component
closure of the product; `HQ_DEFCONFIG` in the root `CMakeLists.txt` points
at it. Reference content:

```text
CONFIG_HQ_PLATFORM_POSIX=n
CONFIG_HQ_PLATFORM_ESP=y

# --- core / hal / io ------------------------------------------------------
CONFIG_HQ_OSAL=y
CONFIG_HQ_STORAGE=y
CONFIG_HQ_APP_SERVICES=y
CONFIG_HQ_HAL=y
CONFIG_HQ_INPUT=y

# --- domain and tools the product does not ship ---------------------------
# CONFIG_HQ_SAFETY is not set
# CONFIG_HQ_PUZZLE is not set
# CONFIG_HQ_CMD is not set

# --- connectivity ---------------------------------------------------------
CONFIG_HQ_WIFI=y
CONFIG_HQ_MONGOOSE=y
CONFIG_HQ_NET=y
CONFIG_HQ_NET_WIFI=y
CONFIG_HQ_MQTT=y
CONFIG_HQ_MQTT_BACKEND_MONGOOSE=y
# CONFIG_HQ_OTA_HTTP is not set

# --- Wi-Fi provisioning (HTTP portal + captive DNS) -----------------------
CONFIG_HQ_WIFI_PROVISIONING=y
CONFIG_HQ_WIFI_PROVISIONING_AUTO_FALLBACK=y
CONFIG_HQ_WIFI_PROVISIONING_FALLBACK_ATTEMPTS=2
CONFIG_HQ_WIFI_PROVISIONING_HTTP_URL="http://0.0.0.0:80"
CONFIG_HQ_WIFI_PROVISIONING_DNS_URL="udp://0.0.0.0:53"
CONFIG_HQ_WIFI_PROVISIONING_SUCCESS_GRACE_MS=2000

# --- integration ----------------------------------------------------------
CONFIG_HQ_INTEGRATION_THINGSBOARD=y
CONFIG_HQ_THINGSBOARD=y

# --- lifecycle gates (product profile) ------------------------------------
CONFIG_HQ_APP_GATE_NETWORK=y
CONFIG_HQ_APP_GATE_PROVISIONING=y
CONFIG_HQ_APP_GATE_TLS=y
CONFIG_HQ_APP_GATE_SYNC=y
# CONFIG_HQ_APP_GATE_HEARTBEAT is not set

# --- platform knobs -------------------------------------------------------
CONFIG_OSAL_LOG_LEVEL=0
CONFIG_MONGOOSE_LOG_LEVEL=2
CONFIG_LITTLEFS_MALLOC_STRATEGY_DEFAULT=y

# --- ESP-IDF symbol: recorded here, applied by sdkconfig.defaults --------
CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y
```

Kconfig facts the profile relies on (all enforced by
`hq_platform/scripts/validate_config.py` during `cmake/configure.cmake`):

* `HQ_NET` requires `HQ_NET_WIFI || HQ_NET_ETH`; `HQ_NET_WIFI` requires
  `HQ_WIFI`; `HQ_MQTT` requires `HQ_NET` and a backend;
  `HQ_WIFI_PROVISIONING` requires `HQ_OSAL && HQ_MONGOOSE && HQ_WIFI &&
  HQ_NET && HQ_NET_WIFI`; `HQ_THINGSBOARD` is derived from the
  `HQ_INTEGRATION` choice and requires `HQ_MQTT` + `HQ_APP_SERVICES`
  (`src/integrations/hq_thingsboard/Kconfig`).
* `HQ_APP_GATE_PROVISIONING` requires `HQ_APP_GATE_NETWORK`;
  `HQ_APP_GATE_SYNC` requires `HQ_THINGSBOARD`;
  `HQ_APP_GATE_TLS` requires `HQ_MQTT`. A missing dependency is a
  configure-time error naming the symbol (`scripts/validate_config.py`), and
  `hq_app_state.h` additionally fails to compile with
  `#error "HQ_APP_GATE_PROVISIONING requires HQ_APP_GATE_NETWORK"`.
* `HQ_APP_GATE_HEARTBEAT` is the local-liveness **alternative** to the
  network chain: `hq_app_state.h` defines
  `HQ_APP_HEARTBEAT_PATH_ACTIVE` only when no network stage is enabled, so
  with the four network gates above it is inert. The product has no
  heartbeat producer (no `hq_safety`), so the profile leaves it disabled.
* `HQ_SAFETY`, `HQ_PUZZLE` and `HQ_OTA_HTTP` default to `y`; the product must
  disable them explicitly or they are compiled into the image.
  `HQ_CMD` defaults to `n`.
* `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` is an ESP-IDF symbol, not part of
  the platform Kconfig tree. `scripts/validate_config.py` skips requested
  names that the Kconfig tree does not define, so keeping it in the profile
  is a documentation record; the value that counts is the one in
  `sdkconfig.defaults` (section 3.6).

Product symbols stay in `main/Kconfig.projbuild` and are applied through the
ESP-IDF `sdkconfig`/`sdkconfig.defaults*` path (the platform generator does
not read `Kconfig.projbuild`): `KLC_BOARD_*`, `KLC_LED_PWM_GPIO`,
`KLC_LAMP_TYPE_*`, `KLC_LED_RGB_GPIO_R/G/B`, `KLC_LED_PWM_FREQUENCY_HZ`,
`KLC_LED_PWM_RESOLUTION_BITS`, `KLC_LED_PWM_ACTIVE_LOW`,
`KLC_DEFAULT_BRIGHTNESS_PERCENT`, `KLC_FACTORY_RESET_*`,
`KLC_THINGSBOARD_SYNC_TIMEOUT_MS`, `KLC_THINGSBOARD_PROVISION_TIMEOUT_MS`,
`KLC_AUTH_REJECT_REPROVISION_THRESHOLD`, `KLC_REPROVISION_BACKOFF_MS`,
`KLC_TELEMETRY_PERIOD_MS`, `KLC_OTA_*`, `KLC_WIFI_DEFAULT_MODE_*`. They are
product policy and are **not** renamed in this migration; only the mapping to
the platform API changes (`KLC_WIFI_DEFAULT_MODE_APSTA/CLIENT` →
`HQ_NET_WIFI_STARTUP_MODE_PROVISIONING/STATION_ONLY`).

Remove the old platform symbols from `sdkconfig.defaults` and
`sdkconfig.defaults.esp32s3` (they no longer exist in the platform):

```text
CONFIG_WIFI_HTTP_PROVISIONING=y
CONFIG_WIFI_HTTP_PROVISIONING_AUTO_FALLBACK=y
CONFIG_WIFI_HTTP_PROVISIONING_FALLBACK_ATTEMPTS=2
CONFIG_WIFI_HTTP_PROVISIONING_SUCCESS_GRACE_MS=2000
```

They are replaced by the `CONFIG_HQ_WIFI_PROVISIONING_*` symbols above. The
generated `sdkconfig` is untracked; regenerate it (`idf.py fullclean` or
`idf.py reconfigure`) instead of editing it — the checked-out copy still has
`# CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set`.

Acceptance for this area: changing the product defconfig to
`CONFIG_HQ_MQTT=y` without `CONFIG_HQ_NET=y`, or enabling
`HQ_INTEGRATION_THINGSBOARD` together with `HQ_INTEGRATION_HOMEASSISTANT`,
fails during `cmake/configure.cmake` with the symbol and the missing
dependency named; disabling `CONFIG_HQ_WIFI` removes `hq_wifi` from the
configured component list (CMake status line “Components enabled: …”).

### 3.4 Product API adjustments

The platform API changes that touch product code (verified against `0726ba9`
with `diff -w` of the public headers):

| Area | Old use | New use |
| --- | --- | --- |
| `hq_net` start config | `hq_net_config_t.startup_mode`, `.provisioning_ap_name`, `.provisioning_ap_password` | `hq_net_config_t.backend = HQ_NET_BACKEND_WIFI`, `.backend_config = &wifi_cfg`, where `wifi_cfg` is `hq_net_wifi_config_t{startup_mode, provisioning_ap_name, provisioning_ap_password}` from `hq_net_wifi.h` |
| Wi-Fi RSSI | `hq_net_get_rssi()` | `hq_net_wifi_get_rssi()` (`hq_net_wifi.h`) |
| Link quality | `hq_net_get_link_quality()` | `hq_net_wifi_get_link_quality()` |
| Erase credentials | `hq_net_forget_credentials()` | `hq_net_wifi_forget_credentials()` |
| Startup mode enum | `HQ_NET_STARTUP_MODE_*` (`hq_net.h`) | `HQ_NET_WIFI_STARTUP_MODE_*` (`hq_net_wifi.h`) |
| State-machine owner | `HQ_APP_OWNER_THINGSBOARD` / alias `APP_OWNER_THINGSBOARD` | `HQ_APP_OWNER_INTEGRATION` (`hq_app_state.h`) |
| MQTT headers | `platform/…/src/mongoose/mqtt_app.h`, `mqtt_config.h` | `platform/…/src/connectivity/hq_mqtt/include/` (component `hq_mqtt`) |
| Mongoose process | `src/mongoose/mongoose_process.h` | `src/connectivity/hq_mongoose/mongoose_process.h` |
| ThingsBoard headers | `src/thingsboard/include/tb_*.h` | `src/integrations/hq_thingsboard/include/tb_*.h` (unchanged signatures) |
| Wi-Fi manager | `src/wifi/wifi_managment.h` | `src/connectivity/hq_wifi/wifi_managment.h` |
| Provisioning | `src/wifi_provisioning/wifi_provisioning.h`, `wifi_http_provisioning.h` | `src/connectivity/hq_wifi_provisioning/…` (unchanged signatures) |

The `tb_*`, `wifi_provisioning_*`, `wifi_http_provisioning_*`, `mqtt_app_*`,
`mqtt_config_*`, `osal_*`, `hal_*`, `hq_storage_*`, `hq_input`/`hq_button` and
`hq_device_info_*` C APIs keep their signatures; only the enum above, the
`hq_net` configuration structure and the header/component locations move.

Product files that must change:

* `components/network_manager/network_manager.c` — build an
  `hq_net_wifi_config_t` and pass it through `hq_net_config_t.backend_config`;
  `network_manager_get_rssi()` calls `hq_net_wifi_get_rssi()`.
  The test hook `extern osal_mutex_id_t hq_net_test_get_lock(void);` declared
  in this file remains valid (`src/connectivity/hq_net/hq_net.c` still
  exports `hq_net_test_get_lock()`), but it must not be part of the shipping
  path — keep it under the same guard the tests use.
* `components/app_state/include/app_state.h` — replace
  `#define APP_OWNER_THINGSBOARD HQ_APP_OWNER_THINGSBOARD` with
  `#define APP_OWNER_INTEGRATION HQ_APP_OWNER_INTEGRATION`; keep the
  `APP_STATE_*` / `APP_EVENT_*` aliases for the stages the profile enables
  (no `APP_STATE_HEARTBEAT` / `APP_EVENT_HEARTBEAT` alias exists today and
  none may be added while the heartbeat gate is off).
* `components/app_state/app_state.c` — no logic change (it forwards to
  `hq_app_state_*`).
* `main/app_main.c:1254` — `APP_OWNER_THINGSBOARD` →
  `APP_OWNER_INTEGRATION`; includes of `mongoose_process.h`, `mqtt_cfg.h`,
  `mqtt_app.h` / `mqtt_config.h`, `tb_*.h` continue to resolve through the
  new `REQUIRES`.
* `components/mqtt_cfg/mqtt_cfg.c`, `components/device_identity/device_identity_facade.c`,
  `components/tb_application/tb_application.c`,
  `components/tb_provisioning/tb_provisioning.c`,
  `components/ota_manager/ota_manager.c`,
  `components/wifi_provisioning_manager/wifi_provisioning_manager.c` —
  header/component names only.

### 3.5 `thingsboard_name` → `integration_id`

The platform device model is integration-neutral: `device.json` is schema
version 2 and names the identifier `integration_id`
(`hq_platform/docs/DEVICE_INFO.md`,
`src/core/hq_app_services/include/hq_device_info.h`:
`HQ_DEVICE_INFO_SCHEMA_VERSION 2U`,
`HQ_DEVICE_INFO_INTEGRATION_ID_MAX_LEN`, `char integration_id[...]`).
There is **no data migration** for v1: `hq_device_info_load()` rejects it
with `HQ_JSON_DOC_ERR_UNSUPPORTED`.

`hq_led_lamp` keeps its own `app_config` schema (it parses with
`hq_json_doc.h`, not with `hq_device_info`), so the product must make the
same change itself:

| File | Change |
| --- | --- |
| `components/app_config/include/app_config.h` | `APP_CONFIG_SCHEMA_VERSION` `1U` → `2U`; `APP_CONFIG_OLDEST_SCHEMA_VERSION` `0U` → `2U` (declares that no stored schema is supported any more; an older document is then below the oldest supported version); `APP_CONFIG_THINGSBOARD_NAME_MAX_LEN` → `APP_CONFIG_INTEGRATION_ID_MAX_LEN`; `app_config_device_doc_t.thingsboard_name` → `integration_id`; update the schema comment block. |
| `components/app_config/app_config.c` | strict member list `"thingsboard_name"` → `"integration_id"` (parser, serializer, validator, redaction table); keep `app_config_register_migration_handler()` as the generic hook but register no v1 handler. Any document with `schema_version < APP_CONFIG_SCHEMA_VERSION` is rejected with `APP_CONFIG_ERR_MIGRATION` (today's `check_commit_version()` / `validate_stored()` behaviour), a newer one with `APP_CONFIG_ERR_UNKNOWN_SCHEMA`. |
| `components/app_config/README.md` | schema table (`/config/device.json` members, constraints). |
| `main/app_main.c:765` | boot log uses `device.integration_id` and prints `integration='%s'`, not `tb='%s'`. |
| `scripts/thingsboard/generate_lamp_payload.py` | `config/device.json` becomes `{"schema_version": 2, "product": "HQ Lamp", "hardware_revision": "B", "serial": …, "integration_id": <TB_DEVICE_NAME>}`. `TB_DEVICE_NAME` stays the source of the identifier (it is the ThingsBoard device name by definition of this product) and `config/provisioning.json` keeps its own `device_name` field — it describes the enrollment request, not the device document. |
| `tests/app_config/app_config_test.c`, `tests/app_config/app_config_lfs_test.c` | every fixture and assertion (`"thingsboard_name":"klc-01"` → `"integration_id":"klc-01"`, schema 1 → 2, the migration test becomes “a v1 document is rejected with `APP_CONFIG_ERR_MIGRATION` and left untouched”). |
| `tests/wifi_provisioning_manager/README.md` | documented `/config/device.json` example and on-target procedure (today it shows the schema-1 member). |
| `FIRMWARE_PRODUCTION_READINESS_PLAN.md` | the “factory reset keeps …” list names `device.json`; update the document/schema description it refers to. |

Boundary rule: `components/device_identity` keeps its **identity record**
(`/config/identity.json`, `DEVICE_IDENTITY_FILE_PATH`,
`DEVICE_IDENTITY_SCHEMA_VERSION = 1`, `client_id` + access token) and
`components/tb_provisioning` keeps `device_name` in
`/config/provisioning.json` — both describe ThingsBoard access-token
material, not the device document. They are populated **from**
`integration_id`, never from a second product identifier.

Acceptance: `grep -R "thingsboard_name" main components tests scripts` is
empty; a schema-1 `device.json` is rejected by the product tests; a
schema-2 document written by `generate_lamp_payload.py` is accepted by
`app_config_validate_device_json()` and by the boot path; the boot log shows
`integration='…'` and never the old member name.

### 3.6 OTA rollback

Facts in the product tree today:

* `partitions.csv` already has the OTA layout the rollback needs:
  `otadata`, `ota_0` (`0x20000`, 1792 KiB), `ota_1` (`0x1E0000`,
  1792 KiB), `storage` (littlefs, 384 KiB); validated at configure time by
  `cmake/klc_validate.cmake`.
* `sdkconfig.defaults` sets `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` plus
  `CONFIG_PARTITION_TABLE_CUSTOM=y`,
  `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"`,
  `CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y`.
* `sdkconfig.defaults.esp32s3` and `sdkconfig.defaults.esp32c6` do **not**
  set the rollback symbol, although `main/Kconfig.projbuild` declares the
  S3 and C6 boards.
* The checked-out `sdkconfig` (untracked) has
  `# CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set`, i.e. it predates the
  `sdkconfig.defaults` entry.
* The product currently confirms the image through
  `ota_manager_request_image_confirmation()`
  (`components/ota_manager/ota_manager.c:103`) →
  `tb_ota_manager_request_image_confirmation()`, called from
  `main/app_main.c:1255`.

Required changes:

1. Keep the three ESP-IDF settings above in `sdkconfig.defaults`, and add
   `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` to
   `sdkconfig.defaults.esp32s3` and `sdkconfig.defaults.esp32c6`.
2. Make the **OSAL** the single owner of boot confirmation (the OTA HTTP
   transport moved to `hq_ota_http`; `osal_ota.h` owns slots, rollback and
   confirm):
   * call `osal_ota_init()` once during boot (BOOT/FILESYSTEM stage),
   * after `hq_app_state` reaches `ONLINE`, call
     `osal_ota_needs_confirmation()` and then
     `osal_ota_confirm_running_image()`,
   * keep `tb_ota_manager` responsible for the ThingsBoard download/apply
     lifecycle only (no bootloader confirmation).
3. Remove the `tb_ota_manager_request_image_confirmation()` call from
   `ota_manager_request_image_confirmation()` (delete the wrapper if no
   caller remains) and document the new owner in
   `components/ota_manager/` and `main/app_main.c`.
4. Regenerate `sdkconfig`; never commit it.

Acceptance: a freshly updated image is confirmed only after `ONLINE`; a
crash or a failed gate before confirmation makes the bootloader roll back to
the previous slot; `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` is present in
all three `sdkconfig.defaults*` files; the same on-target evidence that
`hq_platform/docs/THINGBOARD_ESP_HIL_CHECKLIST.md` requires for the platform
is recorded for the lamp (rollback and normal confirmation), for `esp32`.

### 3.7 Host tests and CI

Every host test project hard-codes platform paths; all of them move into the
layer directories. The complete mapping:

| Test project | Path/subject changes |
| --- | --- |
| `tests/app_config/CMakeLists.txt` | `src/osal` → `src/core/hq_osal`, `src/osal/include` → `src/core/hq_osal/include`, `src/osal/posix` → `src/core/hq_osal/posix`, `src/hq_app_services` → `src/core/hq_app_services` |
| `tests/app_state/CMakeLists.txt` | `src/hq_app_services` → `src/core/hq_app_services`, `src/osal*` → `src/core/hq_osal*`, `src/hal/include` → `src/hal/hq_hal/include` |
| `tests/device_identity/CMakeLists.txt` | `src/osal*` → `src/core/hq_osal*`, `src/hal/include` → `src/hal/hq_hal/include`, `src/hq_app_services` → `src/core/hq_app_services`, `src/thingsboard` → `src/integrations/hq_thingsboard` |
| `tests/factory_reset/CMakeLists.txt` | `src/hq_input` → `src/io/hq_input`, `src/hal/include` → `src/hal/hq_hal/include` |
| `tests/lamp_control/CMakeLists.txt` | `src/hal/include` → `src/hal/hq_hal/include` |
| `tests/lamp_fs/CMakeLists.txt` | `src/hq_storage` → `src/core/hq_storage`, `src/osal*` → `src/core/hq_osal*` |
| `tests/mqtt_cfg/CMakeLists.txt` | `src/osal*` → `src/core/hq_osal*`, `src/hal/include` → `src/hal/hq_hal/include`, `src/mongoose` → `src/connectivity/hq_mqtt/include` + `src/connectivity/hq_mongoose`, `cert/` unchanged |
| `tests/network_manager/CMakeLists.txt` and `tests/network_manager/concurrency/CMakeLists.txt` | `src/hq_net` → `src/connectivity/hq_net`, `src/wifi` → `src/connectivity/hq_wifi`, `src/osal*` → `src/core/hq_osal*`, `src/hal/include` → `src/hal/hq_hal/include`; additionally compile `src/connectivity/hq_net/backends/wifi/hq_net_backend_wifi.c` and add `src/connectivity/hq_net/private` to the include path (the service is backend-driven) |
| `tests/ota_manager/CMakeLists.txt` | `src/thingsboard` → `src/integrations/hq_thingsboard`, `src/osal*` → `src/core/hq_osal*` |
| `tests/tb_application/CMakeLists.txt` | `src/thingsboard` → `src/integrations/hq_thingsboard`, `src/osal*` → `src/core/hq_osal*`, `src/mongoose` → `src/connectivity/hq_mongoose`, `src/hal/include` → `src/hal/hq_hal/include`; the platform mock `platform/hq_platform/tests/thingsboard/mqtt_app_mock.c` keeps its path |
| `tests/wifi_provisioning_manager/CMakeLists.txt` | `src/wifi_provisioning` → `src/connectivity/hq_wifi_provisioning`, `src/wifi` → `src/connectivity/hq_wifi`, `src/mongoose` → `src/connectivity/hq_mongoose`, `src/osal*` → `src/core/hq_osal*` |

The hand-written configuration stubs must mirror the product profile:

* `tests/app_state/config/hq_config.h` — add `CONFIG_HQ_APP_GATE_NETWORK`,
  `_PROVISIONING`, `_TLS`, `_SYNC` (1) so the compiled `hq_app_state.c`
  exposes the same states/events the product uses, and keep
  `CONFIG_OSAL_LOG_LEVEL 0`.
* `tests/network_manager/config/hq_config.h`,
  `tests/mqtt_cfg/config/hq_config.h`,
  `tests/tb_application/config/hq_config.h`,
  `tests/ota_manager/config/hq_config.h`,
  `tests/wifi_provisioning_manager/config/hq_config.h` — add
  `CONFIG_HQ_PLATFORM_POSIX 1`, `CONFIG_HQ_NET_WIFI 1` where the net backend
  is compiled, `CONFIG_HQ_MQTT 1` + `CONFIG_HQ_MQTT_BACKEND_MONGOOSE 1`
  where `hq_mqtt` sources are compiled, and keep
  `CONFIG_MQTT_DEFAULT_*` / `CONFIG_MONGOOSE_LOG_LEVEL`.

`.github/workflows/build.yml` keeps its `projects=(…)` list (component
directories do not move) but must install `kconfiglib` in the host job as
well if any host project starts invoking `cmake/configure.cmake`; the ESP job
already installs it before `idf.py build`. The product host tests do not run
the platform configure step, which is why the stubs above exist.

Acceptance: every project in `projects=(lamp_control app_config app_state
device_identity lamp_fs mqtt_cfg network_manager network_manager/concurrency
tb_application wifi_provisioning_manager ota_manager factory_reset)`
configures, builds and passes `ctest --output-on-failure`; no test project
references a path that does not exist in `hq_platform@0726ba9`.

### 3.8 Documentation and scripts

Files that reference the old layout and must be updated in the same stages:

* `README.md` — platform pin, component/submodule section, build commands;
* `components/lamp_control/README.md` — `src/hal/include` → `src/hal/hq_hal/include`;
* `components/tb_application/include/tb_application.h` — comment pointing at
  `platform/hq_platform/src/thingsboard/include/tb_client.h`;
* `components/app_config/README.md` — `device.json` schema 2;
* `tests/wifi_provisioning_manager/README.md` — platform paths and
  `device.json` schema;
* `.github/skills/thingsboard-feature-implementation/SKILL.md` and
  `references/module-map.md` — `src/thingsboard/` →
  `platform/hq_platform/src/integrations/hq_thingsboard/`;
* `FIRMWARE_PRODUCTION_READINESS_PLAN.md` — `device.json`/platform path
  references;
* `docs/THINGSBOARD_USER_MANUAL.md` and
  `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md` —
  `platform/hq_platform/src/thingsboard/tb_claim.c` →
  `platform/hq_platform/src/integrations/hq_thingsboard/tb_claim.c`;
* `tests/*/README.md` — platform paths and the `device.json` schema.

## 4. Reuse of `hq_platform/examples/smart_home_*`

`examples/smart_home_button` and `examples/smart_home_ha` are the reference
wiring of the same stack; `hq_led_lamp` remains the full product.

### 4.1 `examples/smart_home_button` (profile `smart_home_wifi`)

Use as the pattern, not as code to copy:

* `examples/smart_home_button/esp/CMakeLists.txt` — the project skeleton from
  section 3.1 (`HQ_REPO_ROOT`, `HQ_DEFCONFIG`, `configure.cmake` →
  `HQ_CONFIG_CMAKE` → `esp.cmake` → `modules.cmake` →
  `hq_components.cmake` → `hq_components_esp_dirs(... COMPONENTS ...)` →
  `project()`).
* `defconfig/smart_home_wifi.defconfig` — the symbol set the product profile
  is derived from (Wi-Fi, provisioning, MQTT, ThingsBoard, the four network
  gates, `CONFIG_OSAL_LOG_LEVEL`, `CONFIG_LITTLEFS_MALLOC_STRATEGY_DEFAULT`).
* `examples/smart_home_button/esp/sdkconfig.defaults` +
  `examples/smart_home_button/esp/partitions.csv` — the
  `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` + two-OTA-slot pattern. The product
  already has its own `partitions.csv`; compare, do not copy.
* `examples/smart_home_button/smart_home_button.c` — `osal_ota_init()` /
  `osal_ota_needs_confirmation()` / `osal_ota_confirm_running_image()` after
  `ONLINE`, the `hq_app_state` supervisor loop, `hq_net_start()` with
  `hq_net_wifi_config_t`, and `hq_integration_*` for publication/commands.
* `examples/smart_home_button/smart_home_button_broker_test.py` — the model
  for a broker-backed smoke test that SKIPs when no broker is reachable.

### 4.2 `examples/smart_home_ha` (profiles `smart_home_ha`, `smart_home_ha_esp`)

Reference for the integration-selection model (`HQ_INTEGRATION` choice,
`HQ_INTEGRATION_HOMEASSISTANT`, a profile per integration) and for a
broker-less lifecycle test. The lamp’s desired-state policy
(`shared attributes power`/`brightness` are authoritative) is
ThingsBoard-specific, so its application logic is not reused; a future Home
Assistant profile for the lamp is a separate product decision, not part of
this migration.

### 4.3 `examples/common`

`device_info.template.json` (schema 2 with `integration_id`) and
`manufacturing.template.json` (schema 1) are the reference documents for the
`app_config` fixtures and for
`scripts/thingsboard/generate_lamp_payload.py`.

### 4.4 What must not be reused

The examples’ minimal application state, their button/light entity model and
their product Kconfig. `hq_led_lamp` keeps its own `lamp_control`,
`lamp_fs`, `app_config`, `device_identity`, `network_manager`, `mqtt_cfg`,
`wifi_provisioning_manager`, `tb_application`, `tb_provisioning`,
`ota_manager`, `factory_reset`, `app_state` and the `KLC_*` product Kconfig.

## 5. Stages and acceptance criteria

Each stage is one commit and leaves the repository buildable (ESP `esp32`
build + the full host test matrix).

### L0 — Baseline and freeze

Scope: no code change. Record the baseline at submodule `bd8f26f`.

Acceptance:

* `idf.py fullclean && idf.py build` passes for `esp32`.
* All host test projects from `.github/workflows/build.yml` build and pass.
* The baseline commit hash and the test summary are recorded in the
  migration MR description.

### L0A — Repository inventory and cleanup decisions

Scope: inventory before changing the platform submodule. Record the results in
`docs/CLEANUP_INVENTORY.md`, including the evidence and decision for each
candidate. Review:

* product components and public APIs, entry points, callbacks and
  configuration-dependent paths;
* build and configuration files, partition tables, generated files and
  artifacts, test fixtures and CI workflows;
* scripts, provisioning and manufacturing resources, examples, documentation
  and operational procedures.

For each candidate, identify its users and classify it as **keep**,
**move/merge**, **remove**, or **decision needed**. Check builds, tests,
references, scripts and CI, but also runtime registration, configuration gates,
hardware paths and externally invoked tools. Absence from the default build
alone is not evidence that something is unused. Do not treat generated or
ignored files as tracked source, and do not modify the platform submodule.

Pay particular attention to overlapping product/platform functionality,
obsolete configuration and documents, duplicate tests and artifacts. Preserve
security, provisioning, OTA, recovery and hardware-specific functionality unless
its replacement and verification are established. Resolve uncertain cases
before removing them; do not infer that a file is disposable.

Acceptance:

* The inventory covers the categories above, with concrete paths, reasons and
  evidence for each proposed move, merge or removal.
* Uncertain or externally used items are marked **decision needed** rather
  than assumed unused; no candidate is deleted in this stage.
* The inventory identifies which cleanup actions can be performed before the
  migration and which depend on L1–L6.

### L0B — Pre-migration cleanup

Scope: apply the verified pre-migration actions from L0A. Remove genuinely
unused files and stale configuration, and consolidate duplicates only when
their behaviour and callers remain covered. Update affected build files,
references, tests and documentation in the same change. Leave unresolved
candidates and cleanup that depends on the new platform for L7.

Acceptance:

* Every removed or consolidated item is traceable to an inventory decision;
  no tracked unrelated files, secrets, generated output or submodule content
  are removed.
* Existing ESP build and host tests from L0 pass. Relevant provisioning, OTA,
  recovery and hardware checks are run where affected; unavailable hardware
  checks are explicitly recorded as pending, not reported as passed.
* Retained behaviour and required entry points remain available; the inventory
  records completed actions and deferred items.

### L1 — Submodule bump and build-system rewire

Scope: bump `platform/hq_platform` to `0726ba9`; add
`defconfig/kitchen_led_controller.defconfig`; rewrite the root
`CMakeLists.txt` component registration; update `REQUIRES` in
`main/CMakeLists.txt` and all `components/*/CMakeLists.txt`; fix the comment
paths in `cmake/klc_validate.cmake`.

Acceptance:

* `idf.py fullclean && idf.py build` succeeds with the new submodule; the
  CMake log lists exactly the components of the product profile.
* Disabling a component in the product defconfig removes it from
  `Components enabled:` and from `EXTRA_COMPONENT_DIRS`.
* A negative defconfig (`HQ_MQTT=y` without `HQ_NET=y`) fails at configure
  time, before compilation.
* No file in `main/`, `components/` or `cmake/` includes a header from an old
  path or names a component that no longer exists.

### L2 — Mechanical test and documentation path updates

Scope: every `tests/*/CMakeLists.txt` and `tests/*/config/hq_config.h` update
of section 3.7; README/component comment path fixes of section 3.8. No
product logic change.

Acceptance:

* Every project in the CI `projects=(…)` list configures, builds and passes.
* `grep -R` over the repository (excluding `platform/`, `build/`, `server/`)
  finds no old platform path (`src/osal`, `src/thingsboard`, `src/mongoose`,
  `src/wifi/`, `src/wifi_provisioning`, `src/hal/include`, `src/hq_net`,
  `src/hq_app_services`, `src/hq_storage`, `src/hq_input`).
* The README pin equals `git submodule status`.

### L3 — API adaptation

Scope: section 3.4 — `hq_net_wifi_config_t` in `network_manager`,
`HQ_APP_OWNER_INTEGRATION`, header/component renames. Product behaviour
unchanged.

Acceptance:

* `tests/network_manager`, `tests/network_manager/concurrency`,
  `tests/app_state`, `tests/mqtt_cfg`, `tests/device_identity`,
  `tests/tb_application`, `tests/ota_manager`,
  `tests/wifi_provisioning_manager` pass.
* `grep -R "APP_OWNER_THINGSBOARD\|HQ_APP_OWNER_THINGSBOARD"` returns
  nothing.
* On target, the supervisor reaches `ONLINE` through
  `NETWORK → (PROVISIONING) → TLS → SYNC` with the product profile, and the
  provisioning portal still opens on the fallback budget
  (`HQ_WIFI_PROVISIONING_FALLBACK_ATTEMPTS=2`).

### L4 — Device schema `thingsboard_name` → `integration_id`

Scope: section 3.5.

Acceptance:

* `grep -R "thingsboard_name" main components tests scripts` returns
  nothing.
* `tests/app_config` accepts a schema-2 document with `integration_id` and
  rejects schema 1 with `APP_CONFIG_ERR_MIGRATION`, leaving the stored
  document untouched.
* The payload produced by `scripts/thingsboard/generate_lamp_payload.py` is
  accepted by `app_config_validate_device_json()` and by the boot path.
* The boot log prints `integration='<id>'`.

### L5 — OTA rollback

Scope: section 3.6.

Acceptance:

* `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` appears in `sdkconfig.defaults`,
  `sdkconfig.defaults.esp32s3` and `sdkconfig.defaults.esp32c6`.
* `osal_ota_init()` runs at boot; `osal_ota_confirm_running_image()` runs
  only after `ONLINE`; no `tb_ota_manager_*` call confirms the image.
* On target: an image that fails a gate before `ONLINE` is rolled back by the
  bootloader after the first reset; a healthy image confirms and survives a
  reboot.

### L6 — Optional adoption of the integration contract

Scope: replace direct glue with `hq_integration.h` where the contract is
equivalent (state publication, server-side commands, status). Keep
`tb_attributes` / `tb_state_sync` for the desired-state policy until the
contract grows an equivalent sync API.

Acceptance:

* ESP build and host test matrix pass.
* The broker test observes the same telemetry, desired-state synchronization
  and RPC behaviour as at L5.
* No behaviour change is hidden in this stage; where the contract is not
  sufficient, the direct `tb_*` usage stays and the reason is documented in
  the commit message and in `components/tb_application/README.md`.

### L7 — Cleanup, documentation and CI

Scope: final README/`docs/*` pass, `FIRMWARE_PRODUCTION_READINESS_PLAN.md`,
`.github/skills/*`, CI workflow review, removal of stale symbols, and the
remaining L0A cleanup actions that became verifiable during migration.
Recheck references and configuration-dependent or external uses before
removing or merging a deferred item; update the inventory with the outcome.

Acceptance:

* The final checklist in section 6 is green.
* CI builds the ESP image and runs every host project against the pinned
  submodule.
* `README.md` and every component README reference only the target layout and
  the actual submodule commit.
* Each inventory action is completed or explicitly deferred with a reason;
  no unresolved item is silently deleted.

Completion (TASK-416): the section 6 table is green with the exceptions it
records (the C6 build is a pinned-platform defect, so the C6 profile stays
configure-only).  `.github/workflows/build.yml` builds the product profile from
`defconfig/` with `idf.py fullclean && idf.py build`, installs `kconfiglib` in
both jobs, runs the 12 host projects with the broker regression and runs the
new source-level gates (`scripts/ci/check_migration_gates.py`).
`docs/CLEANUP_INVENTORY.md` §11 records the L7 outcome of every deferred item:
`C-52` closed (CI hardened), `C-53` closed (agent definitions updated),
`C-07`/`C-10`/`C-47` documentation pass done, and the security/claiming/board
decisions (`C-43`-`C-44`, `C-48`, `C-50`, `C-05`, `C-28`, `C-23`) left
deferred with owner, reason and required validation.

## 6. Final acceptance checklist

Run from the `hq_led_lamp` repository root, excluding `platform/`, `build*/`,
`server/`.  The status column is the **L7 (TASK-416)** verification at
`hq_led_lamp@5972c3c` + L7 changes, submodule
`platform/hq_platform@0726ba98255f27fa8146f57c6af58526cf85ea6e`; the evidence
per item follows the table.  `scripts/ci/check_migration_gates.py` automates
items 1-6, 8 (project list), 10 and the profile/CI half of 7 and runs in CI, so
a regression re-opens the item instead of being silently accepted.

| # | Item | Status |
| --- | --- | --- |
| 1 | `grep -R "thingsboard_name" main components tests scripts` → no hits | ✅ |
| 2 | `grep -R -E "src/(osal|thingsboard|mongoose|wifi/|wifi_provisioning|hal/include|hq_net|hq_app_services|hq_storage|hq_input)"` → no hits | ✅ |
| 3 | `grep -R "CONFIG_WIFI_HTTP_PROVISIONING" sdkconfig.defaults*` → no hits | ✅ |
| 4 | No pre-migration component name in a `REQUIRES` line under `main`/`components` | ✅ |
| 5 | `grep -R "APP_OWNER_THINGSBOARD\|HQ_APP_OWNER_THINGSBOARD"` → no hits | ✅ |
| 6 | `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` in all three defaults files; the OSAL confirmation runs after `ONLINE` only | ✅ |
| 7 | `idf.py fullclean && idf.py build` for `esp32`; S3 and C6 profiles still configure | ✅ (esp32 build, S3 configure+build, C6 **configure only** — the C6 build fails in the pinned platform, see below) |
| 8 | Every host test project configures, builds and passes `ctest --output-on-failure` | ✅ 12/12 projects, 18/18 CTest entries |
| 9 | A negative defconfig fails at configure time naming the symbol and the missing dependency | ✅ (see below) |
| 10 | `git submodule status` and the README state the same platform commit | ✅ `0726ba9` |
| 11 | The OTA rollback HIL procedure of L5 passes | ✅ on the attached ESP32 (`/dev/ttyUSB1`): confirmation across a reboot and rollback after a pre-`ONLINE` gate failure |
| 12 | `docs/CLEANUP_INVENTORY.md` records cleanup evidence, completed actions and the remaining decisions/deferred checks | ✅ inventory §11 |

**1-6. Source-level gates.**  `python3 scripts/ci/check_migration_gates.py`
reports `== 0 failure(s)` for all of them (retired device-document member,
retired platform paths, retired provisioning symbols, retired component names
in `REQUIRES`, retired state-machine owner, and the product OTA
boot-confirmation API).  Item 3 as literally written (`grep -R
"CONFIG_WIFI_HTTP_PROVISIONING" sdkconfig.defaults*`) still matches the three
explanatory comments that say the symbols *no longer exist*; the gate matches
`CONFIG_WIFI_HTTP_PROVISIONING[A-Z_]*=` (an assignment) instead, which is what
the item is about, and finds none.  Item 6 also verifies that
`osal_ota_confirm_running_image()` is called only from
`components/ota_manager/ota_boot_confirm.c`, and that the adapter calls
`osal_ota_needs_confirmation()` before it, from the supervisor's `ONLINE`
branch in `main/app_main.c`.  A seeded regression in a scratch clone (a
`thingsboard_name` string, an OSAL confirm call in `main/app_main.c`, a
mismatched README pin) turns the corresponding gates red.

**7. Builds.**  `idf.py fullclean && idf.py build` for `esp32` passes
(`kitchen_led_controller.bin` `0x118de0`, 37% of the smallest OTA slot free;
one submodule-only warning).  The configure log lists exactly the product
profile: `hq_osal;hq_hal;hq_storage;hq_app_services;hq_input;hq_wifi;
hq_mongoose;hq_mqtt;hq_net;hq_integration;hq_thingsboard;hq_wifi_provisioning`.
`idf.py -DIDF_TARGET=esp32s3 build` passes.  `idf.py -DIDF_TARGET=esp32c6
reconfigure` passes, but the C6 **build does not**: `platform/hq_platform/src/
connectivity/hq_mongoose/mongoose.h` includes `soc/rtc_cntl_reg.h`, which
ESP-IDF ships only for the Xtensa targets.  That is a platform defect at the
pinned commit (it failed identically before the migration, `CLEANUP_INVENTORY`
§6.1.7), not a product regression; the C6 profile stays configure-only and is
not production-ready (`README.md` "Targets", `CLEANUP_INVENTORY` §5.2).

**8. Host matrix.**  All 12 CI projects configure, build and pass: 18/18 CTest
entries (`lamp_control` 1, `app_config` 2, `app_state` 1, `device_identity` 1,
`lamp_fs` 1, `mqtt_cfg` 2, `network_manager` 1, `network_manager/concurrency` 1,
`tb_application` 3, `wifi_provisioning_manager` 2, `ota_manager` 2,
`factory_reset` 1).  `tests/tb_application` also passes in RGB mode
(`-DCMAKE_C_FLAGS=-DCONFIG_KLC_LAMP_TYPE_RGB=1`), and its broker regression
passes against a local broker (`TB_IT_MQTT_URL=mqtt://127.0.0.1:1884`); with no
broker it exits 77 and `ctest` reports **Skipped**, never Passed.
`python3 server/scripts/test_pki.py` passes (6 tests).  The pinned platform
suite (`tb_tests`) passes 79/79.

**9. Negative defconfig.**  The product profile with `CONFIG_HQ_NET` removed
fails at configure time (`cmake -S platform/hq_platform -B <dir>
-DHQ_DEFCONFIG=<negative>` exits 1) with `Invalid configuration:` followed by
`CONFIG_HQ_MQTT=y depends on HQ_OSAL && HQ_NET && HQ_MQTT_BACKEND_MONGOOSE;
unmet: CONFIG_HQ_NET=n.` — the symbol and the missing dependency.  The
platform's own negative fixtures (`tests/config_negative/`, nine cases) are
exercised by `platform/hq_platform/scripts/check_profiles.sh`.

**11. OTA HIL (L5 procedure, `TESTING.md` §8.1).**  Run on the attached
ESP32-WROOM-32D:

* *Confirmation across a reboot*: the staged image
  (`0.1.2-l7`, `ota_1`) booted once in `PENDING_VERIFY`, reached
  `sync --sync-complete(integration)--> online`, and only then logged
  `[osal_ota] Running OTA image confirmed` / `[ota_boot] Running OTA image
  confirmed`; the next boot reported `already confirmed` and reached `ONLINE`
  again without a second confirmation or a rollback.
  `hil_boot_confirm.py check --expect confirm` → 0 failures;
  `... --expect reboot` → 0 failures.
* *Rollback after a pre-`ONLINE` gate failure*: an image built with
  `APP_CONFIG_SCHEMA_VERSION 3` (`0.1.3-l7-bad`, `ota_1`) booted in
  `PENDING_VERIFY`, failed the configuration gate
  (`device.json unavailable: -7 (ERR_MIGRATION)` → `configuration
  --config-fail--> safe-off`), never reached `ONLINE` and was never confirmed;
  after the reset the bootloader selected the previous slot again (0.1.1 in
  `ota_0`).  `... --expect rollback` → 0 failures.
* No `Backtrace:` and no `Guru Meditation` in either capture.

Not covered by that procedure and **not** claimed as passed: a real OTA
download from ThingsBoard (stage 9 of
`FIRMWARE_PRODUCTION_READINESS_PLAN.md`), the provisioning portal on target,
ThingsBoard PE claiming, and any server-side RPC round trip.

## 7. Risks and open questions

| Risk | Mitigation |
| --- | --- |
| `hq_integration.h` has no desired-state sync API while the lamp relies on `tb_attributes`/`tb_state_sync`. | Keep the direct `tb_*` path (stage L6 is explicitly optional); extending the contract is a separate platform task. |
| The product defconfig lives in `hq_led_lamp`, outside `hq_platform/defconfig/`, so platform CI (`scripts/check_profiles.sh`) never builds it. | The product CI must build the profile (`idf.py build` with `HQ_DEFCONFIG`) on every change of the defconfig or of the submodule pointer. |
| Two Kconfig systems read the same profiles (platform `HQ_*` vs ESP-IDF `KLC_*`/`CONFIG_BOOTLOADER_*`). | Document the split in `README.md`: `HQ_*` in `defconfig/kitchen_led_controller.defconfig`, product/IDF symbols in `main/Kconfig.projbuild` + `sdkconfig.defaults*`. Unknown names in the defconfig are ignored by `scripts/validate_config.py`. |
| Hand-written `tests/*/config/hq_config.h` stubs can drift from the generated configuration. | Update them in L2 with the gate/platform macros; keep each stub minimal and name the product profile it mirrors. |
| The new `hq_net` backend indirection changes the adapter’s initialization order (backend config is read during `hq_net_start()`). | Adapt `network_manager.c` in L3 with the existing connect/disconnect/concurrency tests; keep the config structs static so the pointer stays valid for the call. |
| OTA confirmation could stay duplicated between `tb_ota_manager` and `osal_ota`. | `osal_ota_*` is the single owner of boot confirmation (L5); `tb_ota_manager` only drives download/apply. |
| The pinned submodule and the README disagree today (`bd8f26f` vs `e2a6d1b`). | L1 fixes both in the same commit as the submodule bump. |
| `HQ_SAFETY`, `HQ_PUZZLE`, `HQ_OTA_HTTP` default to `y` and would silently enlarge the image. | The product defconfig disables them explicitly; the configure log shows the enabled set. |

## 8. Traceability: concrete `hq_led_lamp` files and symbols

| Kind | Concrete items |
| --- | --- |
| Build | `CMakeLists.txt` (`HQ_REPO_ROOT`, `HQ_DEFCONFIG`, `EXTRA_COMPONENT_DIRS`, `cmake/configure.cmake`, `cmake/esp.cmake`, `cmake/modules.cmake`, `project(kitchen_led_controller)`), `main/CMakeLists.txt`, `components/*/CMakeLists.txt` |
| New files | `defconfig/kitchen_led_controller.defconfig` |
| Platform symbols | `CONFIG_HQ_PLATFORM_ESP`, `CONFIG_HQ_OSAL`, `CONFIG_HQ_STORAGE`, `CONFIG_HQ_APP_SERVICES`, `CONFIG_HQ_HAL`, `CONFIG_HQ_INPUT`, `CONFIG_HQ_WIFI`, `CONFIG_HQ_MONGOOSE`, `CONFIG_HQ_NET`, `CONFIG_HQ_NET_WIFI`, `CONFIG_HQ_MQTT`, `CONFIG_HQ_MQTT_BACKEND_MONGOOSE`, `CONFIG_HQ_WIFI_PROVISIONING*`, `CONFIG_HQ_INTEGRATION_THINGSBOARD`, `CONFIG_HQ_THINGSBOARD`, `CONFIG_HQ_APP_GATE_{NETWORK,PROVISIONING,TLS,SYNC,HEARTBEAT}` |
| Product symbols | `APP_CONFIG_SCHEMA_VERSION`, `APP_CONFIG_OLDEST_SCHEMA_VERSION`, `APP_CONFIG_THINGSBOARD_NAME_MAX_LEN` → `APP_CONFIG_INTEGRATION_ID_MAX_LEN`, `app_config_device_doc_t.thingsboard_name` → `integration_id`, `APP_OWNER_THINGSBOARD` → `APP_OWNER_INTEGRATION`, `DEVICE_IDENTITY_FILE_PATH`, `ota_manager_request_image_confirmation()`, `KLC_*` |
| Platform API | `hq_net_config_t`, `hq_net_wifi_config_t`, `HQ_NET_BACKEND_WIFI`, `HQ_NET_WIFI_STARTUP_MODE_*`, `hq_net_wifi_get_rssi()`, `hq_net_wifi_forget_credentials()`, `hq_net_test_get_lock()`, `HQ_APP_OWNER_INTEGRATION`, `hq_app_state_*`, `osal_ota_init()`, `osal_ota_needs_confirmation()`, `osal_ota_confirm_running_image()`, `hq_device_info_*`, `HQ_DEVICE_INFO_SCHEMA_VERSION` |
| Sources | `main/app_main.c`, `components/network_manager/network_manager.c`, `components/app_state/{app_state.c,include/app_state.h}`, `components/app_config/{app_config.c,include/app_config.h,README.md}`, `components/mqtt_cfg/mqtt_cfg.c`, `components/device_identity/device_identity_facade.c`, `components/tb_application/tb_application.c`, `components/tb_provisioning/tb_provisioning.c`, `components/ota_manager/ota_manager.c`, `components/wifi_provisioning_manager/wifi_provisioning_manager.c` |
| Config/flash | `sdkconfig.defaults`, `sdkconfig.defaults.esp32s3`, `sdkconfig.defaults.esp32c6`, `partitions.csv`, `cmake/klc_validate.cmake`, `main/Kconfig.projbuild` |
| Scripts | `scripts/thingsboard/generate_lamp_payload.py` (writes the LittleFS payload, including `/config/device.json`) |
| Tests | `tests/app_config/…`, `tests/app_state/…`, `tests/device_identity/…`, `tests/factory_reset/…`, `tests/lamp_control/…`, `tests/lamp_fs/…`, `tests/mqtt_cfg/…`, `tests/network_manager/…`, `tests/ota_manager/…`, `tests/tb_application/…`, `tests/wifi_provisioning_manager/…`, `.github/workflows/build.yml` |

This document deliberately contains no code migration: the actual changes
start with L0/L1 after the plan is reviewed.
