# hq_led_lamp — repository cleanup inventory (L0A)

Status: **audit only, decisions finalized in TASK-402**. This document records
what the L0A stage of `docs/MIGRATION_PLAN.md` asks for: an inventory of the
tracked product files, the cleanup candidates found by evidence, and a decision
for each. No product file is deleted, rewritten, reformatted or moved by this
audit, and `platform/hq_platform` is read-only evidence, not cleanup scope.

**Follow-up tasks live outside this repository.** The actionable pre-migration
(L0B) cleanup tasks derived from this inventory are
`TASK-403` … `TASK-408` in
`/home/dima/projects/hq_workspace/tasks/hq_led_lamp-cleanup-tasks.md`. That file
is external to `hq_led_lamp`: it is not tracked here, is not part of this
document's commit or any `hq_led_lamp` diff, and must be reviewed separately by
an operator. This inventory remains the evidence of record; the external file
adds paths, dependencies and acceptance criteria per task. See §10 for the
mapping.

Classification vocabulary: **KEEP**, **REFACTOR**, **MERGE**, **REMOVE**,
**DEFER**. An item whose users or replacement cannot be established is
**DEFER** with an open question and an owner; nothing is assumed disposable.
"Actionable before migration" means the change can be made and verified while
the submodule stays at its current pin and the current root `CMakeLists.txt`
wiring stays in place. Everything else depends on a later stage (L1-L7).

---

## 1. Audit revisions and worktree state

### 1.1 Revisions

| Item | Value | How it was read |
| --- | --- | --- |
| Parent repository HEAD at audit start (TASK-401) | `5227740fa43bb05e951dba723b4bea12f0d84945` (`5227740`) | `git rev-parse HEAD` |
| Parent repository HEAD at decision review (TASK-402) | `d6000170ecf1fb5b65c74ccf274f0f8e5e971f12` (`d600017`, "TASK-401: Inventory repository and classify cleanup candidates") | `git rev-parse HEAD` |
| Parent branch | `migration`, 2 commits ahead of `origin/migration` at TASK-402 (`git rev-list --left-right --count origin/migration...HEAD` -> `0 2`); it was 1 ahead at TASK-401 | `git branch -vv` |
| Recorded submodule gitlink | `160000 commit bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f platform/hq_platform` | `git ls-tree HEAD platform/hq_platform` |
| Checked-out submodule revision | `bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f` | `git -C platform/hq_platform rev-parse HEAD` |
| Submodule branch / dirty state | detached `HEAD`; `status --porcelain -uall` empty (0 entries) | `git -C platform/hq_platform rev-parse --abbrev-ref HEAD` |
| Submodule refs seen locally | `origin/feature/claiming`, `feature/claiming`, `migration` all at `bd8f26f` | `git -C platform/hq_platform log --oneline -3` |
| `hq_platform` tags | none (`git tag` empty) | `git -C platform/hq_platform tag` |
| Migration-plan target revision | `0726ba98255f27fa8146f57c6af58526cf85ea6e` ("TASK-026: Final documentation and CI") - present in the object store, **not** checked out | `git -C platform/hq_platform cat-file -t 0726ba9...` -> `commit` |

The gitlink and the checked-out revision agree (`bd8f26f` in both), so the
submodule is not dirty in the gitlink sense. **The gitlink is not changed by
this task**, and the plan's target revision `0726ba9` is deliberately left
unchecked-out; bumping the pin is L1 work.

### 1.2 Worktree state at audit start

`git status --porcelain=v1 -uall` was **empty**: no modified, staged, deleted
or untracked path, and the submodule worktree was clean. This differs from the
precondition text in the task plan, which warns about an untracked
`docs/MIGRATION_PLAN.md` and a modified submodule checkout; in this worktree
`docs/MIGRATION_PLAN.md` is **tracked** (`git ls-files docs/` lists it) and the
submodule checkout is clean, so the precondition was satisfied and no operator
intervention was required.

Ignored entries present on disk (17, all correctly ignored, none a cleanup
candidate - generated output or local credentials):

```
build/   sdkconfig   device/device_credentials.sh
server/.env   server/certs/   server/data/
scripts/thingsboard/.klc-kitchen-01.token   scripts/thingsboard/.klc-test-01.token
scripts/thingsboard/__pycache__/   server/scripts/__pycache__/
tests/{app_state,mqtt_cfg,tb_application,wifi_provisioning_manager}/build/
tests/{ota,thingsboard,wifi_provisioning_manager}/__pycache__/
```

**TASK-402 correction.** `caredentials/` is **not** in that list, and it is
**not** an ignored path you should expect to find. `.gitignore:52` carries a
`/caredentials/**` rule, but the directory does not exist in this worktree
(`ls -d caredentials` -> no such file), so `git status --ignored` enumerates
nothing for it. The rule is still live: `FIRMWARE_PRODUCTION_READINESS_PLAN.md`,
`TESTING.md`, `scripts/thingsboard/README.md`,
`scripts/thingsboard/ota_deploy.py` and `tests/ota/on_target_ota_check.py`
all read `caredentials/thingboard_token` or `caredentials/device_env.sh`, so
the rule must stay. This is a secrets-bearing path: it is not a cleanup
candidate and must never be listed, copied or committed. See `C-57`.

`git status --porcelain -uall` was re-checked after every build and flash run
described in section 7 and stayed empty, so the audit did not dirty the
repository.

### 1.3 Tracked file census

`git ls-files | wc -l` -> **190** tracked entries **at TASK-402**: 189 files
plus the `platform/hq_platform` gitlink. TASK-401 recorded **189** entries
because `docs/CLEANUP_INVENTORY.md` did not exist when it counted; the inventory
itself is the 189th file. Both numbers are correct for their moment; the census
below is the current one and every one of the 189 files is accounted for in
section 2.

| Category | Tracked files |
| --- | --- |
| Repository root (build/config entry points, docs at root) | 16 |
| `cmake/` | 1 |
| `components/` (12 product components + `.gitkeep`) | 44 |
| `main/` | 3 |
| `tests/` (11 host project directories = 12 CI projects, + `ota`, `thingsboard`, `.gitkeep`) | 88 |
| `scripts/` (thingsboard 9, manufacturing 1, server 1) | 11 |
| `server/` (5 top-level + 8 `scripts/`) | 13 |
| `docs/` (5 pre-existing + this inventory) | 6 |
| `device/` | 1 |
| `.github/` | 6 |
| **Total files** | **189** |
| `platform/hq_platform` gitlink | 1 |
| **Total tracked entries** | **190** |

---

## 2. Tracked files by category

Each row is a single file or a group whose members are enumerated explicitly,
so no tracked product file is left unaccounted. The decision column points at
the candidate ID in sections 3-6 where a cleanup decision exists; `-` means the
file was reviewed and is a plain KEEP needing no candidate record beyond this
table.

### 2.1 Repository root (16)

| Path | Role | Decision |
| --- | --- | --- |
| `CMakeLists.txt` | ESP-IDF project root: `HQ_REPO_ROOT`, `HQ_DEFCONFIG` (hard-coded `esp.defconfig`), ten hard-coded platform `EXTRA_COMPONENT_DIRS`, `KLC_WIFI_AP_NAME`/`KLC_WIFI_AP_PASSWORD` -> `WIFI_AP_NAME`/`WIFI_AP_PASSWORD` compile definitions, `project(kitchen_led_controller)`, `include(cmake/klc_validate.cmake)` | KEEP; rewired in L1 (C-01) |
| `Kconfig.projbuild` | 2-line comment-only stub claiming ESP-IDF loads a root `Kconfig.projbuild` | candidate **C-02** |
| `partitions.csv` | 7-partition OTA layout: `nvs`, `phy_init`, `otadata`, `coredump`, `ota_0`/`ota_1` (1792 KiB each), `storage` (littlefs, 384 KiB) | KEEP, protected (C-03) |
| `sdkconfig.defaults` | WROOM-32D defaults: RGB pins 18/19/21, 4 MB flash, custom partition table, `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, 32 KiB main-task stack, legacy `CONFIG_WIFI_HTTP_PROVISIONING*` block, `KLC_*` symbols | KEEP; partly REFACTOR in L1 (C-04) |
| `sdkconfig.defaults.esp32s3` | S3 placeholder profile: `CONFIG_KLC_BOARD_ESP32_S3`, PWM GPIO 4, legacy provisioning block | KEEP (C-04, C-05) |
| `sdkconfig.defaults.esp32c6` | C6 placeholder profile, same shape as S3 | KEEP (C-04, C-05) |
| `version.txt` | `0.1.1`; consumed by ESP-IDF `project.cmake` as `PROJECT_VER` (confirmed: `build/project_description.json` `project_version == "0.1.1"`) | KEEP, live build input (C-06) |
| `README.md` | Product overview, boot sequence, provisioning policy, repository structure, targets table | REFACTOR (C-07) |
| `SECURITY.md` | Security policy; cites `KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md`, which is not in the repository | REFACTOR (C-08) |
| `TESTING.md` | 396-line host/target test guide (sections 1-10) | KEEP (C-09) |
| `FIRMWARE_PRODUCTION_READINESS_PLAN.md` | 522-line production-readiness plan; cited by `scripts/thingsboard/*` and `docs/*` | KEEP (C-10) |
| `LICENSE` | MIT | KEEP |
| `CODEOWNERS` | `* @szevczenko` | KEEP |
| `.editorconfig` | Editor settings | KEEP |
| `.gitignore` | Ignore rules: build output, `sdkconfig`, certs, tokens, `server/` runtime material | KEEP; REFACTOR candidate (C-11) |
| `.gitmodules` | One submodule entry (`platform/hq_platform`) | KEEP, unchanged by the plan |

### 2.2 `cmake/` (1)

| Path | Role | Decision |
| --- | --- | --- |
| `cmake/klc_validate.cmake` | Configure-time validation: board-vs-`IDF_TARGET` check, LEDC 13-bit PWM clock budget, output-capable/unique/non-conflicting GPIO checks, and a full partition-table parser (exact names, types, subtypes, 256 KiB LittleFS minimum, gap/overlap/alignment/flash-fill checks). Included from the root `CMakeLists.txt`; runs on every configure (`-- KLC: partition table OK (7 partitions, ...)`). Its only stale content is the comment path `src/hal/esp/hal_pwm_esp.c` | KEEP, protected; comment-only REFACTOR in L1 (C-12) |

### 2.3 `components/` - 12 product components (44 files)

| Path group | Files | Role / users | Decision |
| --- | --- | --- | --- |
| `components/app_config/` | `CMakeLists.txt`, `app_config.c` (1755), `include/app_config.h` (422), `README.md` | Versioned `/config/device.json` + `/config/manufacturing.json` documents; used by `main/app_main.c` and `components/device_identity`; host-tested by `tests/app_config` | KEEP; `thingsboard_name` -> `integration_id` is L4 (C-13) |
| `components/app_state/` | `CMakeLists.txt`, `app_state.c` (130), `include/app_state.h` (123), `README.md` | Thin facade over platform `hq_app_state_*`; owns the supervisor states; used by `main/app_main.c`; host-tested | KEEP; `APP_OWNER_THINGSBOARD` alias is L3 (C-14) |
| `components/device_identity/` | `CMakeLists.txt`, `device_identity_facade.c` (142), `include/device_identity.h`, `README.md` | Loads `/config/identity.json` (client id + access token); used by `main/app_main.c` and `components/mqtt_cfg`; host-tested | KEEP (C-15) |
| `components/factory_reset/` | `CMakeLists.txt`, `factory_reset.c`, `include/factory_reset.h` | GPIO long-press factory reset over platform `hq_factory_reset`/`hq_button`; wired in `main/app_main.c` (`factory_reset_config_t` with erase/indicator/restart callbacks); host-tested | KEEP, protected recovery path (C-16) |
| `components/lamp_control/` | `CMakeLists.txt`, `lamp_control.c` (610), `include/lamp_control.h` (400), `README.md` | Hardware-independent lamp policy over `hal_pwm`; used by `main/app_main.c`, `app_state`, `network_manager`, `tb_application`, `device_identity`, `mqtt_cfg`; host-tested | KEEP (C-17) |
| `components/lamp_fs/` | `CMakeLists.txt`, `lamp_fs.c` (107), `include/lamp_fs.h`, `README.md` | LittleFS mount plus `/cert` `/config` `/state` bootstrap over `hq_storage`; used by `main/app_main.c`; host-tested | KEEP (C-18) |
| `components/mqtt_cfg/` | `CMakeLists.txt`, `mqtt_cfg.c` (1267), `include/mqtt_cfg.h`, `README.md` | `/config/mqtt.json` validation and verified-TLS transport setup through the platform `mqtt_config`/`mqtt_app` API; used by `main/app_main.c`; host-tested (2 entries incl. a real-TLS integration test) | KEEP; component names change in L1/L3 (C-19) |
| `components/network_manager/` | `CMakeLists.txt`, `network_manager.c`, `include/network_manager.h` (210) | Adapter over platform `hq_net`; owns the connected gate and the `KLC_WIFI_DEFAULT_MODE_*` mapping; used by `main/app_main.c`; host-tested (incl. concurrency project) | KEEP; `hq_net_wifi_config_t` is L3 (C-20) |
| `components/ota_manager/` | `CMakeLists.txt`, `ota_manager.c`, `include/ota_manager.h` | ThingsBoard OTA supervisor; confirms the image via `tb_ota_manager_request_image_confirmation()` (line 103); used by `main/app_main.c` | KEEP; confirmation ownership is L5 (C-21) |
| `components/tb_application/` | `CMakeLists.txt`, `tb_application.c` (1489), `include/tb_application.h` (513), `README.md` | Desired-state sync, server RPC, telemetry; used by `main/app_main.c`; host-tested (2118-line suite) | KEEP; `hq_integration` adoption is optional L6 (C-22) |
| `components/tb_provisioning/` | `CMakeLists.txt`, `tb_provisioning.c`, `include/tb_provisioning.h` | One-shot `/config/provisioning.json` enrollment and credential commit; used by `main/app_main.c` (`tb_provisioning_load`, `tb_provisioning_enroll`) | KEEP; no host test project exists (C-23) |
| `components/wifi_provisioning_manager/` | `CMakeLists.txt`, `wifi_provisioning_manager.c` (190), `include/wifi_provisioning_manager.h` (372) | Facade over the platform provisioning controller (start/stop/state/event polling); used by `main/app_main.c`; host-tested (2 entries) | KEEP, protected provisioning path (C-24) |
| `components/.gitkeep` | - | Placeholder from the initial commit; `components/` holds 12 real components | candidate **C-25** |

### 2.4 `main/` (3)

| Path | Role | Decision |
| --- | --- | --- |
| `main/app_main.c` | 1416-line entry point: boot order, state-machine wiring, provisioning event mapping, TLS/sync gates, OTA init, factory-reset callbacks, `APP_OWNER_THINGSBOARD` use, `device.thingsboard_name` boot log | KEEP, protected entry point; changes in L3/L4/L5 (C-26) |
| `main/CMakeLists.txt` | `idf_component_register` with `REQUIRES` naming `osal`, `mongoose`, `thingsboard` and the product components | KEEP; `REQUIRES` rename is L1 (C-27) |
| `main/Kconfig.projbuild` | The real product Kconfig: board choice, PWM/RGB pins, PWM frequency/resolution/polarity, brightness, factory-reset menu, ThingsBoard sync/provision timeouts, auth-reject threshold, re-provision backoff, telemetry period, OTA menu (7 symbols), Wi-Fi default-mode choice. **Confirmed loaded**: `build/kconfigs_projbuild.in` contains `source ".../hq_led_lamp/main/Kconfig.projbuild"` | KEEP, protected product configuration (C-28) |

### 2.5 `tests/` (88 files)

| Path group | Files | Role | Decision |
| --- | --- | --- | --- |
| `tests/app_config/` | `CMakeLists.txt`, `app_config_test.c` (1859), `app_config_lfs_test.c` (423), `osal_file_mock.c` (690), `osal_file_mock.h` | CI host project `app_config`; 2 CTest entries | KEEP; paths and `thingsboard_name` fixtures change in L2/L4 |
| `tests/app_state/` | `CMakeLists.txt`, `app_state_test.c` (1716), `config/hq_config.h`, `lamp_control_mock.c/.h`, `osal_test_support.c/.h` | CI host project `app_state`; 1 CTest entry | KEEP; `hq_config.h` stub extended in L2 |
| `tests/device_identity/` | `CMakeLists.txt`, `device_identity_test.c` (591), `lamp_control_mock.c/.h` | CI host project `device_identity`; 1 CTest entry | KEEP |
| `tests/factory_reset/` | `CMakeLists.txt`, `factory_reset_test.c`, `hal_gpio_mock.c` | CI host project `factory_reset`; 1 CTest entry | KEEP |
| `tests/lamp_control/` | `CMakeLists.txt`, `lamp_control_test.c` (1108), `hal_pwm_mock.c/.h`, `README.md`, `unity/{unity.c,unity.h,unity_internals.h,UNITY_LICENSE.txt}` | CI host project `lamp_control` **and** the single vendored Unity 2.7.2 copy consumed by the other 11 projects (as `UNITY_DIR`, `LAMP_CONTROL_UNITY_DIR` or a relative path) | KEEP; vendored dependency (C-29) |
| `tests/lamp_fs/` | `CMakeLists.txt`, `lamp_fs_test.c`, `osal_fs_mock.c/.h`, `README.md` | CI host project `lamp_fs`; 1 CTest entry | KEEP |
| `tests/mqtt_cfg/` | `CMakeLists.txt`, `mqtt_cfg_test.c` (1192), `mqtt_cfg_tls_it_test.c` (463), `config/hq_config.h`, `device_identity_mock.c`, `lamp_control_mock.c/.h`, `mqtt_app_mock.c/.h` | CI host project `mqtt_cfg`; 2 CTest entries (unit + in-process TLS broker) | KEEP; `mqtt_app_mock` is a local, smaller double than the platform one (C-30) |
| `tests/network_manager/` | `CMakeLists.txt`, `concurrency/CMakeLists.txt`, `concurrency/concurrency_first_use_test.c`, `network_manager_test.c` (1278), `config/hq_config.h`, `lamp_control_mock.c/.h`, `osal_test_support.c/.h`, `wifi_mgmt_mock.c/.h` | CI host projects `network_manager` and `network_manager/concurrency`; 1 CTest entry each | KEEP |
| `tests/ota_manager/` | `CMakeLists.txt`, `ota_manager_test.c` (453), `config/hq_config.h`, `tb_firmware_update_mock.c/.h` | CI host project `ota_manager`; 1 CTest entry | KEEP |
| `tests/tb_application/` | `CMakeLists.txt`, `tb_application_test.c` (2118), `config/hq_config.h`, `lamp_control_mock.c/.h`, `osal_ota_mock.c` | CI host project `tb_application`; compiles the platform's `tests/thingsboard/mqtt_app_mock.c` | KEEP; vendored-dependency path (C-31) |
| `tests/wifi_provisioning_manager/` | `CMakeLists.txt`, `README.md` (1238), `config/hq_config.h`, `wifi_provisioning_manager_test.c` (1154), `wifi_storage_overwrite_test.c` (474), `wifi_storage_osal_support.c/.h`, `mongoose_process_mock.c/.h`, `wifi_hal_mock_min.c/.h`, `wifi_mgmt_mock.c/.h`, `wifi_provisioning_mock.c/.h`, `wifi_provisioning_controller_mock.c/.h`, `osal_test_support.c/.h`, `on_target_smoke_check.py` (649), `on_target_stale_check.py` - 21 files | CI host project `wifi_provisioning_manager` (2 CTest entries) plus the on-target provisioning verification tooling documented in its README | KEEP; protected provisioning verification (C-32) |
| `tests/ota/on_target_ota_check.py` | 1 file | On-target OTA log checker (`--expect boot\|update\|failed`); cited by `TESTING.md` section 8 and `FIRMWARE_PRODUCTION_READINESS_PLAN.md` | KEEP; protected OTA verification (C-33) |
| `tests/thingsboard/test_functional.py` | 1 file | Opt-in (`RUN_TB_FUNCTIONAL_TESTS=1` plus `TB_API_KEY`) functional test against a real tenant; imports `scripts/thingsboard/provision_test_device.py` and `thingsboard_client.py`; referenced by `scripts/thingsboard/README.md:164` | KEEP; external entry point (C-34) |
| `tests/.gitkeep` | - | Placeholder; `tests/` has 13 subdirectories: 11 host project directories (the 12 CI projects, since `network_manager/concurrency` is nested) plus `ota` and `thingsboard` | candidate **C-35** |

### 2.6 `scripts/` (11)

| Path | Role / users | Decision |
| --- | --- | --- |
| `scripts/thingsboard/README.md` | Harness manual for the whole directory; documents every script below. Lines 4 and 6 cite a missing production plan and an out-of-repository `Server-side-api` | REFACTOR (C-36; task `TASK-405`) |
| `scripts/thingsboard/thingsboard_client.py` | REST + device HTTP/MQTT client library; imported by `provision_test_device.py`, `generate_lamp_payload.py`, `reset_provisioned_lamp.py`, `ota_deploy.py`, the claim scripts and `tests/thingsboard/test_functional.py`. Its module docstring (line 6) cites the out-of-repository `Server-side-api` | KEEP as a library (C-37); docstring REFACTOR (C-55; task `TASK-406`) |
| `scripts/thingsboard/provision_test_device.py` | Ensures a test device and its token file; used by `tests/thingsboard/test_functional.py` and the README | KEEP (C-37) |
| `scripts/thingsboard/provision_lamp.sh` | Builds the LittleFS storage image and flashes it; calls `generate_lamp_payload.py`; sources `device/device_credentials.sh` | KEEP; protected provisioning (C-38) |
| `scripts/thingsboard/generate_lamp_payload.py` | Writes `/config/device.json` (schema 1, `thingsboard_name`), `/config/mqtt.json`, `/config/manufacturing.json`, `/config/identity.json`, `/config/provisioning.json` into the storage image | KEEP; schema change is L4 (C-39) |
| `scripts/thingsboard/reset_provisioned_lamp.py` | Erase/re-provision escape hatch | KEEP; protected recovery (C-40) |
| `scripts/thingsboard/ota_deploy.py` | Deploys a firmware file to a device through the ThingsBoard REST API | KEEP; protected OTA (C-41) |
| `scripts/thingsboard/claim_customer.sh` (648) | ThingsBoard PE claiming, customer side | KEEP; protected claiming (C-42) |
| `scripts/thingsboard/claim_handover.sh` (393) | ThingsBoard PE claiming, tenant side; calls `claim_customer.sh` | KEEP; protected claiming (C-42) |
| `scripts/manufacturing/.gitkeep` | Empty placeholder from the initial commit; nothing references `scripts/manufacturing` | candidate **C-43** - **DEFER**, kept in place (product-owner decision, §5.1) |
| `scripts/server/.gitkeep` | Empty placeholder from the initial commit; nothing references `scripts/server` (the real server scripts live in `server/scripts/`) | candidate **C-44** - **DEFER**, kept in place (product-owner decision, §5.1) |

### 2.7 `server/` (13)

| Path | Role / users | Decision |
| --- | --- | --- |
| `server/compose.yml` | Pinned ThingsBoard 4.3.1.3 / PostgreSQL 18.6 / Caddy 2.9.1 stack | KEEP; dev environment (C-45) |
| `server/Caddyfile` | HTTPS 443 -> ThingsBoard 9090 reverse proxy | KEEP (C-45) |
| `server/.env.example` | Non-secret environment template | KEEP (C-45) |
| `server/README.md` | 352-line stack manual; its `See also` block (line 348) cites the missing production plan | KEEP (C-45); link REFACTOR (C-56; task `TASK-406`) |
| `server/PKI.md` | 358-line development-CA and production-custody procedure; cites all `server/scripts/*`; its `See also` block (line 354) cites the missing production plan | KEEP; security documentation (C-46); link REFACTOR (C-56; task `TASK-406`) |
| `server/scripts/dev_pki_config.sh` | Shared PKI configuration sourced by the other PKI scripts | KEEP (C-46) |
| `server/scripts/gen_dev_ca.sh`, `gen_server_csr.sh`, `gen_server_cert.sh` | Root CA, server key + CSR, CSR signing | KEEP (C-46) |
| `server/scripts/gen_dev_tls.sh` | One-shot orchestrator; sources `dev_pki_config.sh`, calls the three above, prints the `check_endpoints.py` hint | KEEP (C-46) |
| `server/scripts/check_pki.py` | Certificate/chain/SAN/permission validation | KEEP (C-46) |
| `server/scripts/check_endpoints.py` | Credential-free HTTPS 443 and MQTT-TLS 8883 probe | KEEP (C-46) |
| `server/scripts/test_pki.py` | 6-test `unittest` suite over the PKI scripts; **run in CI** ("Run development PKI tests") | KEEP (C-46) |

### 2.8 `docs/` (6)

| Path | Role / users | Decision |
| --- | --- | --- |
| `docs/MIGRATION_PLAN.md` | 862-line migration plan (L0-L7, acceptance checklists); the source of this audit | KEEP; tracked, not edited here |
| `docs/THINGSBOARD_USER_MANUAL.md` | 1142-line operator manual; linked from `README.md` | KEEP (C-47) |
| `docs/PRODUCTION_SECURITY.md` | 58-line production-line security design (Secure Boot v2, flash encryption, key custody); **no inbound reference** from any tracked file | candidate **C-48** |
| `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` | 595-line PE claiming scenario; its status block states **NOT PASSED on PE** | KEEP; protected claiming evidence (C-49) |
| `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md` | 152-line Polish-language prompt for an AI architect; cites `platform/hq_platform/src/thingsboard/tb_claim.c` (old path) | candidate **C-50** |
| `docs/CLEANUP_INVENTORY.md` | This document; the L0A evidence of record, updated in TASK-402 | KEEP |

`docs/` holds 6 tracked files at TASK-402 (5 pre-existing plus this inventory);
TASK-401 counted 5 because the inventory did not exist yet. See §1.3.

### 2.9 `device/` (1)

| Path | Role | Decision |
| --- | --- | --- |
| `device/device_credentials.example.sh` | Non-secret template for the git-ignored `device/device_credentials.sh`; exports `WIFI_SSID`, `WIFI_PASSWORD`, `TB_DEVICE_NAME`, `TB_PROVISION_DEVICE_KEY`, `TB_PROVISION_DEVICE_SECRET`; sourced by `provision_lamp.sh` | KEEP; required provisioning entry point (C-51) |

### 2.10 `.github/` (6)

| Path | Role / users | Decision |
| --- | --- | --- |
| `.github/workflows/build.yml` | The only CI: ESP32 build job (`espressif/idf:v5.5.4`, `idf.py build`) and a host-test job over the 12-project `projects=(...)` list plus `python3 server/scripts/test_pki.py` | KEEP; REFACTOR in L7 (C-52) |
| `.github/agents/embedded-feature-implementer.agent.md` | Copilot agent definition | candidate **C-53** |
| `.github/agents/embedded-test-writer.agent.md` | Copilot agent definition | candidate **C-53** |
| `.github/skills/thingsboard-feature-implementation/SKILL.md` | Skill definition; lines 21-23 claim "Core modules are under `src/thingsboard/`", "Primary tests and mocks are under `tests/thingsboard/`" and "ThingsBoard demos under `examples/common/`" - none of those paths exists at the repository root | REFACTOR (C-54) |
| `.github/skills/thingsboard-feature-implementation/references/module-map.md` | Lines 5-12 map `src/thingsboard/tb_*.c` and `tests/thingsboard/tb_tests.c`; the real files are under `platform/hq_platform/src/thingsboard/` and `platform/hq_platform/tests/thingsboard/` | REFACTOR (C-54) |
| `.github/skills/thingsboard-feature-implementation/references/implementation-checklist.md` | Implementation checklist; makes no path claims | KEEP (C-54) |

---

## 3. Candidates: actionable before migration

These candidates were verified against the **current** pin (`bd8f26f`) and the
current root `CMakeLists.txt` wiring. Each one can be applied and verified in
L0B without bumping the submodule or changing the platform.

### C-02 - `Kconfig.projbuild` (root): REMOVE

* **Path**: `Kconfig.projbuild` (2 lines, comment only).
* **Content**: "ESP-IDF automatically loads Kconfig.projbuild from the project
  root and from component directories. Product options live in
  `main/Kconfig.projbuild`."
* **References / users**: none. Nothing sources or includes it. `TASK-402`
  correction: a `grep -rn 'Kconfig.projbuild'` over tracked non-platform files
  is **not** clean - it returns the file itself, three `main/Kconfig.projbuild`
  references in `FIRMWARE_PRODUCTION_READINESS_PLAN.md` (215, 267, 351), two
  comments in `tests/network_manager{,/concurrency}/CMakeLists.txt` (62, 54)
  and the migration plan. **Every one of those names `main/Kconfig.projbuild`,
  not the root copy**, so the conclusion holds, but the check must be stated
  accurately: the evidence that matters is the generated Kconfig tree, not the
  grep.
* **Evidence**: ESP-IDF builds its Kconfig tree from `__ROOT_KCONFIG`, which
  `__kconfig_init` sets to `${IDF_PATH}/Kconfig` (`tools/cmake/kconfig.cmake`
  line 6), and then appends one `Kconfig.projbuild` **per component**
  (`__kconfig_component_init`: `file(GLOB kconfig "${component_dir}/Kconfig.projbuild")`).
  The project root is not a component, so a root `Kconfig.projbuild` is never
  sourced. The generated `build/kconfigs_projbuild.in` in this worktree lists
  six sources and the only project one is
  `.../hq_led_lamp/main/Kconfig.projbuild`; the root file is **absent**
  (`grep -c 'hq_led_lamp/Kconfig.projbuild' build/kconfigs_projbuild.in`
  -> `0`). The file's own first sentence ("ESP-IDF automatically loads
  Kconfig.projbuild from the project root") therefore does not hold for this
  project, which is why the file misleads a contributor who edits it expecting
  an effect.
* **Risk**: none to build or runtime; the file has no effect today. The only
  risk is removing a file a future contributor expects to be a hook.
* **Required validation**: `idf.py fullclean && idf.py build` for `esp32`
  produces the same `Components:` list and the same `build/kconfigs_projbuild.in`
  content (six sources, `main/Kconfig.projbuild` present); the count of
  `#define CONFIG_KLC_` lines in `build/config/sdkconfig.h` is identical before
  and after.
* **Actionable before migration**: **yes**.
* **Decision**: REMOVE. Classification is evidence-backed: the file is not
  sourced by the build and its stated rule does not hold for the project root.
  If a root-level product menu is ever wanted, the correct home remains
  `main/Kconfig.projbuild`. **TASK-402 confirmed** the decision and the
  evidence; the action is `TASK-403` in the external follow-up file.

### C-25 / C-35 - placeholder `.gitkeep` files: REMOVE (split in TASK-402)

* **Paths**: `components/.gitkeep` and `tests/.gitkeep` (both 0 bytes).
  Formerly grouped with `scripts/manufacturing/.gitkeep` and
  `scripts/server/.gitkeep`; see the split below.
* **References / users**: none. Nothing references either file, and
  `git grep -n 'gitkeep'` over tracked files returns only the four `.gitkeep`
  paths themselves.
* **Evidence**: both were added in the initial commit (`01ab9ac`) to keep empty
  directories. `components/` now holds 12 real components and `tests/` 13
  subdirectories, so the placeholders have nothing left to hold.
* **Risk**: none. Git does not track empty directories, so removing the file
  cannot remove a directory that contains tracked content. Neither path is in a
  build, test, CI or documentation reference.
* **Required validation**: `idf.py fullclean && idf.py build` unchanged (same 12
  product components in `-- Components:`); all 12 host projects still
  configure/build/pass with 15 CTest entries; `git ls-files | grep -c gitkeep`
  -> `2`.
* **Actionable before migration**: **yes**.
* **Decision**: **REMOVE** both. `TASK-402` narrowed the group: the original
  entry classified all four placeholders as REMOVE while simultaneously
  deferring the manufacturing/server *intent* to §5.1, which is contradictory -
  an item cannot be both actionable now and deferred. The split is therefore:
  `components/.gitkeep` + `tests/.gitkeep` are **REMOVE now** (`TASK-404` in the
  external follow-up file), while `scripts/manufacturing/.gitkeep` and
  `scripts/server/.gitkeep` are **DEFER** and are **not** removed
  (`C-43`/`C-44`, §5.1). The empty `.gitkeep` removal must never be read as
  "manufacturing tooling is cancelled".

### C-54 - `.github/skills/thingsboard-feature-implementation/` path claims: REFACTOR

* **Paths**: `SKILL.md` (lines 21-23) and `references/module-map.md` (lines
  5-12).
* **Content today**: "Core modules are under `src/thingsboard/`", "Primary
  tests and mocks are under `tests/thingsboard/`", "Current examples include
  ThingsBoard demos under `examples/common/`", and a module map naming
  `src/thingsboard/{tb_client,tb_firmware_update,tb_attributes,tb_rpc,tb_telemetry,tb_claim,tb_provision}.c`
  plus `tests/thingsboard/tb_tests.c`.
* **References / users**: agent/skill instructions read by a human or a coding
  agent; no build or test consumes them.
* **Evidence**: none of `src/`, `tests/thingsboard/` (as a ThingsBoard *client*
  source tree - the directory exists but holds only `test_functional.py`) or
  `examples/` exists at the repository root (`ls examples` -> no such
  directory). The real sources are
  `platform/hq_platform/src/thingsboard/tb_*.c` at the current pin, and will be
  `platform/hq_platform/src/integrations/hq_thingsboard/` after L1. The plan
  (§3.8) already schedules this file for the L1/L2 documentation pass.
* **Risk**: low - documentation only. The concrete risk is an agent following a
  non-existent path and editing the wrong tree.
* **Required validation**: after editing, `grep -rn 'src/thingsboard\|examples/common'`
  over `.github/` returns no bare-repository-relative claim; the referenced
  paths resolve.
* **Actionable before migration**: **partly** - the correction to the *current*
  pin (`platform/hq_platform/src/thingsboard/...`) is actionable now; the
  final form depends on the L1 layout, so the file must be touched again in L2.
* **Decision**: REFACTOR. Preferred sequencing is a single edit in L2 after the
  submodule moves, to avoid writing a path that L1 immediately invalidates. If
  L0B touches it, it must use the current pin's path only.

### C-08 - `SECURITY.md` dangling reference: REFACTOR

* **Path**: `SECURITY.md` line 17: "See `KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md`
  §3.2 and §22."
* **References / users**: the security policy itself is referenced by
  repository convention only; nothing links to it.
* **Evidence**: `KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md` does not exist
  (`git ls-files | grep KITCHEN` -> nothing; `ls` at root -> absent). The same
  dangling name appears in `scripts/thingsboard/README.md:4`. The content the
  sentence needs (plaintext credentials on flash, flash-encryption plan) is
  present in `docs/PRODUCTION_SECURITY.md` and in
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8.
* **Risk**: low - a reader following the pointer finds nothing. No security
  behaviour depends on the file.
* **Required validation**: the replacement target exists and covers the
  plaintext-credential/flash-encryption constraint; **`TASK-402` correction -
  the grep must be scoped per file.** The original criterion
  (`grep -rn 'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN'` over tracked non-platform
  files returns nothing) is unsatisfiable: `FIRMWARE_PRODUCTION_READINESS_PLAN.md:3`
  names the same missing document deliberately, as provenance ("This plan comes
  from comparing `KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md` with the current
  code"), and that mention must stay. There are in fact **five** dangling sites,
  not two, so the criterion becomes:
  `git grep -n 'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN' -- SECURITY.md
  scripts/thingsboard/README.md scripts/thingsboard/thingsboard_client.py
  server/README.md server/PKI.md` -> no hits, with
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md:3` intentionally left as the only
  remaining repository-wide match.
* **Actionable before migration**: **yes** (documentation-only edit against
  files that L1 does not move).
* **Decision**: REFACTOR - repoint the references at
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md` (stage 8) and/or
  `docs/PRODUCTION_SECURITY.md`. Do not invent a new plan document.
  `TASK-402` confirmed the decision and split the work into `TASK-405`
  (`SECURITY.md` + `scripts/thingsboard/README.md`) and `TASK-406`
  (`thingsboard_client.py` + `server/README.md` + `server/PKI.md`, see `C-55`
  and `C-56`) in the external follow-up file.

### C-36 - `scripts/thingsboard/README.md` stale pointers: REFACTOR

* **Paths**: line 4 (`../../KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md`),
  line 6 (`../../Server-side-api`).
* **References / users**: the harness manual for the nine scripts in the
  directory.
* **Evidence**: neither `KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md` nor
  `Server-side-api` exists inside this repository. (`Server-side-api` is a file
  in the *parent workspace* `/home/dima/projects/hq_workspace/`, outside the
  repository, so the relative path is wrong from any clone.)
* **Risk**: low - documentation only.
* **Required validation**: the edited references resolve inside the repository
  or are removed. **`TASK-402` correction**: the original criterion
  (`grep -rn 'Server-side-api'` over tracked files returns nothing) can only be
  met if `scripts/thingsboard/thingsboard_client.py:6` is fixed in the same
  pass - the original entry did not notice that second site. The scoped
  criterion is `git grep -n 'Server-side-api'` over tracked files returns
  nothing, with both files touched.
* **Actionable before migration**: **yes**.
* **Decision**: REFACTOR. `TASK-402` confirmed and split it: the
  `scripts/thingsboard/README.md` half is `TASK-405`; the
  `thingsboard_client.py` half is `TASK-406`, because it was not in the original
  candidate's path list (recorded as `C-55`).

### C-07 - `README.md` platform pin, structure and MR references: REFACTOR (partly DEFER)

* **Path**: `README.md`.
* **Evidence (mismatch, recorded as context only)**: the "Platform submodule"
  section states the pin is `e2a6d1bbd975b006981ee7ab871dec6284c45a48`.
  `git submodule status` and `git ls-tree HEAD platform/hq_platform` both report
  `bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f`. The claimed commit **exists** in
  the submodule (`git -C platform/hq_platform cat-file -t e2a6d1b...` ->
  `commit`, "Merge pull request #14 from szevczenko/feature/thinboard-demos"),
  so the README is stale rather than fictional. The plan (§3.1) schedules the
  pin fix together with the L1 bump. **This audit neither changes the pin nor
  the README**, per the task constraints.
* **Other stale content found**: the "Repository structure" block says
  "`components/` Product domain components (added in later MRs)" although 12
  components exist (line 103); it says `scripts/` holds "Manufacturing and
  server helper scripts" although the real helpers are `scripts/thingsboard/`
  and `server/scripts/` and `scripts/manufacturing/`+`scripts/server/` are empty
  placeholders (line 106); the "Targets" table labels S3/C6 "Planned (MR 023)"
  although `sdkconfig.defaults.esp32s3`/`.esp32c6` and the board choice exist
  and the S3 configures **and builds** (section 7.3, while the C6 only
  configures); the provisioning section (lines 53-57) describes
  "`Bimbrownik:<MAC>`" as the documented demo identity while the default build
  actually advertises `wifi_provisioning:<MAC>` because `KLC_WIFI_AP_NAME` is
  unset in `CMakeLists.txt`.
* **Risk**: low for documentation; the pin statement is the one that actively
  misleads. Changing the pin text **before** L1 would create a second mismatch,
  so it must be done in the same commit as the bump.
* **Required validation**: after L1, `git submodule status` and the README state
  the same commit (plan §6 item 10). For the L0B half: `git diff -U0 README.md`
  contains no line mentioning `e2a6d1b` or `bd8f26f`, and every path named in
  the revised structure block resolves in `git ls-files`.
* **Actionable before migration**: **no for the pin line** (belongs to L1);
  **yes for the structure/targets/provisioning-identity wording**, which does
  not depend on the submodule revision.
* **Decision**: REFACTOR split - the pin line is DEFER to L1 (owner:
  migration implementer); the descriptive corrections are actionable in L0B as
  `TASK-408` in the external follow-up file. `TASK-402` confirmed this split and
  kept the pin line out of the cleanup task. Note that `TASK-408` depends on
  `TASK-403` and `TASK-404` because it rewrites the same structure block that
  those removals change.

### C-11 - `.gitignore` test-build coverage: REFACTOR

* **Path**: `.gitignore` lines 4-7.
* **Evidence**: the file ignores `/build*/` at the root and four explicit
  `tests/<project>/build/` paths (`mqtt_cfg`, `tb_application`, `app_state`,
  `wifi_provisioning_manager`). **`TASK-402` correction - the original entry
  under-counted the gap.** `git check-ignore` reports **8** of the 12 CI
  projects as **not ignored**, not 6:
  `tests/{lamp_control,app_config,lamp_fs,ota_manager,factory_reset,device_identity,network_manager}/build/x.o`
  plus the nested project
  `tests/network_manager/concurrency/build/x.o`. The original list omitted
  `network_manager` and `network_manager/concurrency`. A developer who follows
  the documented per-project `cmake -B build` recipe for any of those eight
  leaves untracked build output. The CI workflow avoids this by building into
  `build/host-tests/<project>`.
* **Risk**: low - a dirty worktree risk only; the audit's own builds used
  `/tmp`, which is why the worktree stayed clean. One real hazard to guard
  against: a broad `tests/**/build/`-style rule must not shadow
  `tests/*/config/hq_config.h` (six such stubs are tracked and required) - any
  new pattern must be proven with `git check-ignore` before it lands.
* **Required validation**: `git check-ignore -q tests/<project>/build/x.o` is
  true for **all 12** projects including `tests/network_manager/concurrency/`;
  `git check-ignore -q tests/app_config/config/hq_config.h` is **false**;
  `git check-ignore -q build/x.bin` is still true; `git status --porcelain
  -uall` shows only the `.gitignore` edit after building one project in-tree per
  the README recipe.
* **Actionable before migration**: **yes**.
* **Decision**: REFACTOR - replace the four explicit entries with one pattern
  that covers every host test project. Keep the existing root `/build*/` rule.
  `TASK-402` verified in a throwaway repository that `/tests/**/build/` covers
  all 12 projects including the nested one, and that it does **not** match
  `tests/*/config/hq_config.h`; the action is `TASK-407` in the external
  follow-up file.

### C-31 - `tests/tb_application` dependency on the platform test tree: REFACTOR (narrow)

* **Path**: `tests/tb_application/CMakeLists.txt` lines 63, 105, 151:
  `TB_TEST_MOCK_DIR = ../../platform/hq_platform/tests/thingsboard`, compiling
  `mqtt_app_mock.c` from the platform.
* **Evidence**: the platform mock exists at the current pin and at `0726ba9`
  (`git -C platform/hq_platform ls-tree --name-only 0726ba9 tests/thingsboard/`
  lists `mqtt_app_mock.c`/`.h`), so this dependency survives the migration.
  `tests/mqtt_cfg` deliberately uses its **own** 279-line double instead of the
  598-line platform one, because it only needs the connect surface.
* **Risk**: the product host suite breaks if the platform test tree is
  reorganised or its mock's contract changes; there is no local copy to fall
  back on.
* **Required validation**: the project configures, builds and passes both
  before and after any change; if a local copy is introduced it must be shown to
  be behaviourally equivalent (the 2118-line suite must still pass unchanged).
* **Actionable before migration**: **yes**, but not recommended before L2,
  because L2 already rewrites every `tests/*/CMakeLists.txt` platform path.
* **Decision**: REFACTOR in L2 (keep the cross-repository mock reference, but
  pin it to the post-L1 path and document it); **not** a REMOVE candidate - the
  mock is live test infrastructure, not a vendored duplicate to delete.

### C-30 - `tests/mqtt_cfg/mqtt_app_mock.{c,h}`: KEEP

* **Paths**: `tests/mqtt_cfg/mqtt_app_mock.c` (279), `.h`.
* **Evidence**: `diff` against `platform/hq_platform/tests/thingsboard/mqtt_app_mock.h`
  shows different files (different header text, different declared surface);
  the local copy is 279 lines vs the platform's 598. It is compiled only by
  `tests/mqtt_cfg/CMakeLists.txt:53` for the unit test that must **not** start a
  real transport, while real TLS is covered by `mqtt_cfg_tls_it_test.c`.
* **Risk of a merge**: collapsing the two would pull Mongoose/TLS behaviour into
  a test that is deliberately transport-free.
* **Required validation**: if ever merged, both `mqtt_cfg` CTest entries must
  still pass and the unit test must still not perform a handshake.
* **Decision**: KEEP - a purpose-built, smaller double; not a duplicate.

### C-29 - `tests/lamp_control/unity/` vendored framework: KEEP

* **Paths**: `unity.c` (2848), `unity.h` (710), `unity_internals.h` (1340),
  `UNITY_LICENSE.txt`.
* **Evidence**: Unity 2.7.2 (`UNITY_VERSION_MAJOR 2`, `_MINOR 7`, `_BUILD 2`).
  Eleven of the twelve host projects point at this directory -
  `tests/{app_config,device_identity,mqtt_cfg,ota_manager,tb_application,
  wifi_provisioning_manager}` via `UNITY_DIR`,
  `tests/{app_state,lamp_fs,network_manager}` via `LAMP_CONTROL_UNITY_DIR`,
  `tests/network_manager/concurrency` via `../../lamp_control/unity`, and
  `tests/factory_reset` via a literal `../lamp_control/unity` - while
  `lamp_control` itself uses `${CMAKE_CURRENT_LIST_DIR}/unity`. **`TASK-402`
  correction**: the original entry said all eleven "set `UNITY_DIR`", which is
  only true for six; the directory is shared by all twelve either way. The
  platform also vendors Unity (`platform/hq_platform/tests/unity/`), but the
  host projects do not run the platform configure step and must stay
  self-contained.
* **Risk of removal**: all 12 host projects stop building; CI host job fails.
* **Required validation**: all 12 projects configure/build/pass.
* **Decision**: KEEP, with a REFACTOR note: the directory sits under
  `tests/lamp_control/` but is shared by the whole suite, which is misleading.
  Moving it to `tests/unity/` would touch **12** test `CMakeLists.txt` files
  (11 consumers plus `lamp_control`'s own); the plan's L2 already rewrites those
  files, so the move is best evaluated there (owner: migration implementer).
  Do not move it in L0B for a cosmetic gain - this stays **DEFER to L2** and is
  deliberately **not** a `TASK-40x` cleanup task.

**Candidates added by the TASK-402 review.** `C-55`, `C-56` and `C-57` were
not in the TASK-401 inventory. `C-55` and `C-56` are dangling references to
files that do not exist in the repository (documentation-only, actionable
before migration); `C-57` is a secrets-ignore rule that must be kept.

### C-55 - `scripts/thingsboard/thingsboard_client.py` dangling `Server-side-api`: REFACTOR

* **Path**: `scripts/thingsboard/thingsboard_client.py` line 6, module
  docstring: ``See `../../Server-side-api` for the endpoint reference.``
* **References / users**: the module is the shared REST/HTTP client imported by
  `provision_test_device.py`, `generate_lamp_payload.py`,
  `reset_provisioned_lamp.py`, `ota_deploy.py`, the claim scripts and
  `tests/thingsboard/test_functional.py`. The *docstring* is read by humans
  only; the import surface is unaffected.
* **Evidence**: `Server-side-api` is a file in the parent workspace
  (`/home/dima/projects/hq_workspace/Server-side-api`), outside the repository,
  so `../../Server-side-api` resolves nowhere in any clone. TASK-401 recorded
  this file as a plain `KEEP` under `C-37` and only noticed the identical
  reference in `scripts/thingsboard/README.md` (`C-36`).
* **Risk**: low - documentation only, no import or runtime path changes.
* **Required validation**: `git grep -n 'Server-side-api'` over tracked files
  returns nothing; `python3 -m py_compile
  scripts/thingsboard/thingsboard_client.py` exits 0; the module's classes and
  functions are unchanged.
* **Actionable before migration**: **yes**.
* **Decision**: REFACTOR - repoint at the public
  `https://thingsboard.io/docs/reference/http-api/` reference already used at
  line 9 of the same docstring, or delete the pointer. Executed as `TASK-406`.

### C-56 - `server/README.md` and `server/PKI.md` dangling plan links: REFACTOR

* **Paths**: `server/README.md` line 348
  (``- `../KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md` - section 9 (TLS/LAN plan), section 16.1 (REST functional tests).``)
  and `server/PKI.md` line 354
  (``- `../KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN.md` §9 - TLS/LAN plan and certificate strategy.``).
* **References / users**: the "See also" blocks of the two `server/` operations
  documents. `server/README.md` is the stack manual; `server/PKI.md` is the
  development-CA and production-custody procedure (protected security
  documentation).
* **Evidence**: the cited file does not exist in the repository
  (`git grep -n 'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN'` -> no `git ls-files`
  match), so both links are broken. TASK-401 recorded the `server/` "See also"
  blocks as plain `KEEP` (`C-45`/`C-46`) without checking the targets, although
  it did record the same dangling name for `SECURITY.md` (`C-08`) and
  `scripts/thingsboard/README.md` (`C-36`).
* **Risk**: low - documentation only. The real risk is scope creep: these
  files carry security procedures, so an edit must not restructure or shorten
  the procedure itself.
* **Required validation**: `git grep -n
  'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN' -- server/` returns nothing; both
  files still document every procedure they documented before; the "See also"
  lists keep the same number of substantive entries; `python3
  server/scripts/test_pki.py` still passes.
* **Actionable before migration**: **yes** - the target documents
  (`server/PKI.md` itself, `docs/PRODUCTION_SECURITY.md`,
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md`) all exist at the current pin and are
  not moved by L1.
* **Decision**: REFACTOR - repoint or drop the clause. Executed as `TASK-406`
  together with `C-55`.

### C-57 - `.gitignore` `/caredentials/**` rule: KEEP

* **Path**: `.gitignore` line 52.
* **References / users**: the rule protects a local-only secrets directory read
  by `FIRMWARE_PRODUCTION_READINESS_PLAN.md` (61, 71, 78),
  `TESTING.md` (23-27, 248, 265, 289, 396),
  `scripts/thingsboard/README.md:62`,
  `scripts/thingsboard/ota_deploy.py` (17, 39) and
  `tests/ota/on_target_ota_check.py:19`.
* **Evidence**: the directory does not exist in this worktree, so nothing is
  actually ignored by the rule today, and `git status --ignored` does not list
  it. The rule is nonetheless live and load-bearing: six tracked files read
  `caredentials/thingboard_token` or `caredentials/device_env.sh`, and
  `TESTING.md:396` states the directory holds Wi-Fi and bootstrap secrets and
  must remain local-only.
* **Risk of removal**: a developer following the documented recipes would
  create the directory in-tree and `git add` a tenant API key and Wi-Fi
  credentials. That is a secret-disclosure risk, not a tidiness issue.
* **Required validation**: none needed - no change is proposed.
* **Actionable before migration**: no, and it must not become one.
* **Decision**: **KEEP**. Recorded explicitly because `TASK-401` listed the
  ignore file under a REFACTOR candidate (`C-11`) without distinguishing this
  security rule from the test-build coverage rules; `C-11`/`TASK-407` may add a
  test-build pattern but must not touch line 52. TASK-402 deliberately did
  **not** open, list or copy anything under `caredentials/`.

---

## 4. Candidates that depend on a later migration stage

Each item below needs the submodule bump (L1) or a subsequent API stage before
a cleanup can be applied and verified. None of them is actionable in L0B.

### C-01 - root `CMakeLists.txt` hard-coded platform component list: REFACTOR (L1)

* **Path**: `CMakeLists.txt` lines 7-19.
* **Evidence**: `EXTRA_COMPONENT_DIRS` hard-codes ten old platform directories
  (`src/osal`, `src/hq_storage`, `src/hq_app_services`, `src/hq_input`,
  `src/hal/hq_hal`, `src/thingsboard`, `src/mongoose`, `src/wifi`, `src/hq_net`,
  `src/wifi_provisioning`) plus `${CMAKE_CURRENT_LIST_DIR}/components`.
  `HQ_DEFCONFIG` is pinned to `platform/hq_platform/defconfig/esp.defconfig`.
  The build log confirms all ten are discovered
  (`-- Component paths: .../platform/hq_platform/src/osal ...`) and that the
  component set is *not* gated: the pinned `esp.defconfig` only controls
  `osal`/`cmd`/`mongoose`/`wifi_provisioning`, so every other platform
  component is always compiled in. All ten paths exist at `bd8f26f`; at
  `0726ba9` they are replaced by `src/core/*`, `src/hal/hq_hal`,
  `src/io/hq_input`, `src/connectivity/*`, `src/integrations/*`
  (verified with `git ls-tree -d 0726ba9 src/`).
* **Risk**: high if changed in isolation - the list is the only thing wiring
  the platform into the build; a partial edit breaks every configure.
* **Required validation**: plan §6 item 7 (`idf.py fullclean && idf.py build`
  for `esp32`, `reconfigure` for S3/C6) plus a negative-defconfig configure-time
  failure (item 9).
* **Actionable before migration**: **no** - depends on L1.
* **Decision**: REFACTOR in L1, replaced by `hq_components_esp_dirs(...)` from
  `cmake/hq_components.cmake` and a product defconfig
  (`defconfig/kitchen_led_controller.defconfig`, a new file). Keep the
  `KLC_WIFI_AP_NAME`/`KLC_WIFI_AP_PASSWORD` -> `WIFI_AP_NAME`/`WIFI_AP_PASSWORD`
  definitions and the `include(cmake/klc_validate.cmake)` call.

### C-27 - `main/CMakeLists.txt` `REQUIRES` old component names: REFACTOR (L1)

* **Evidence**: `REQUIRES lamp_control lamp_fs app_config network_manager
  mqtt_cfg device_identity app_state osal wifi_provisioning_manager mongoose
  thingsboard tb_application tb_provisioning ota_manager factory_reset
  app_update esp_app_format`. `osal`, `mongoose` and `thingsboard` are old
  names; at `0726ba9` they are `hq_osal`, `hq_mongoose`, `hq_thingsboard`
  (plan §3.2). `app_update` and `esp_app_format` are ESP-IDF components and
  stay.
* **Risk**: medium - a wrong name is a configure-time failure, not a silent
  behaviour change.
* **Required validation**: configure succeeds; the plan's final checklist item 4
  (`grep -E "(REQUIRES|PRIV_REQUIRES).*\b(osal|thingsboard|mongoose|...)\b"`)
  returns nothing.
* **Actionable before migration**: **no** - the new names do not exist at
  `bd8f26f`.
* **Decision**: REFACTOR in L1.

### C-19 / C-20 / C-14 - product component `CMakeLists.txt` and API names: REFACTOR (L1/L3)

* **Paths**: all twelve `components/*/CMakeLists.txt`; the `hq_net` start
  config and RSSI calls in `components/network_manager/network_manager.c`; the
  `APP_OWNER_THINGSBOARD` alias in `components/app_state/include/app_state.h`
  and its use at `main/app_main.c`.
* **Evidence**: each product component names at least one old platform
  component (`osal`, `mongoose`, `thingsboard`, `wifi`, `wifi_provisioning`).
  `network_manager.c` builds `hq_net_config_t.startup_mode` /
  `.provisioning_ap_name` / `.provisioning_ap_password` and calls
  `hq_net_get_rssi()`; at `0726ba9` these become
  `hq_net_config_t.backend` + `backend_config = &hq_net_wifi_config_t{...}` and
  `hq_net_wifi_get_rssi()`. `grep -rn 'APP_OWNER_THINGSBOARD'` over
  `main components tests` returns `main/app_main.c:1254` plus the alias
  definition.
* **Risk**: medium - these are behaviour-adjacent API changes, not renames.
* **Required validation**: plan L3 acceptance - the eight named host projects
  pass, `grep -R "APP_OWNER_THINGSBOARD"` is empty, and the on-target
  `NETWORK -> (PROVISIONING) -> TLS -> SYNC -> ONLINE` sequence still holds.
* **Actionable before migration**: **no** - depends on L1 (component names) and
  L3 (API shapes).
* **Decision**: REFACTOR, staged as plan §3.2 (L1) and §3.4 (L3). No product
  component is a REMOVE or MERGE candidate: each has a distinct
  responsibility and at least one live caller (section 2.3).

### C-13 - `app_config` schema 1 -> 2 (`thingsboard_name` -> `integration_id`): REFACTOR (L4)

* **Paths**: `components/app_config/{app_config.c,include/app_config.h,README.md}`,
  `main/app_main.c:765`, `scripts/thingsboard/generate_lamp_payload.py`,
  `tests/app_config/{app_config_test.c,app_config_lfs_test.c}`,
  `tests/wifi_provisioning_manager/README.md:89`,
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md`.
* **Evidence**: `grep -rn 'thingsboard_name' main components tests scripts`
  returns 46 hits across those files (plus the ignored `__pycache__` copy);
  the platform's target device model is schema 2 with `integration_id`
  (`git -C platform/hq_platform show 0726ba9:src/core/hq_app_services/include/hq_device_info.h`
  -> `HQ_DEVICE_INFO_SCHEMA_VERSION 2U`,
  `char integration_id[HQ_DEVICE_INFO_INTEGRATION_ID_MAX_LEN + 1U]`). The
  product keeps its own parser (`app_config` uses `hq_json_doc.h`, not
  `hq_device_info`), so the change is the product's own.
* **Risk**: high - a stored schema-1 `device.json` on a deployed device would
  be rejected after the change. The plan explicitly accepts this (no data
  migration; `APP_CONFIG_OLDEST_SCHEMA_VERSION` moves to `2U`) and the
  provisioning flow rewrites the document.
* **Required validation**: plan L4 acceptance - the grep is empty, schema-2
  documents are accepted, schema 1 is rejected with `APP_CONFIG_ERR_MIGRATION`
  and left untouched, the `generate_lamp_payload.py` output is accepted by
  `app_config_validate_device_json()` and by the boot path, and the boot log
  prints `integration='<id>'`.
* **Actionable before migration**: **no** - the new member name comes from the
  target platform model.
* **Decision**: REFACTOR in L4.

### C-21 - OTA boot-confirmation ownership: REFACTOR (L5)

* **Paths**: `components/ota_manager/ota_manager.c:103` (wrapper) and
  `main/app_main.c:1255` (caller).
* **Evidence**: `ota_manager_request_image_confirmation()` forwards to
  `tb_ota_manager_request_image_confirmation()`, so the ThingsBoard client owns
  bootloader confirmation today. The target platform makes `osal_ota_*` the
  single owner (`osal_ota_init()`, `osal_ota_needs_confirmation()`,
  `osal_ota_confirm_running_image()`), and the boot log shows the platform
  already reports `[osal_ota] Running partition=... state=VALID` /
  `Confirmation not required for state=VALID` — i.e. the two mechanisms coexist
  today.
* **Risk**: high - this is the rollback safety net. Removing the wrapper without
  adding the `osal_ota_*` calls would leave an updated image unconfirmed and
  therefore rolled back by the bootloader.
* **Required validation**: plan L5 acceptance - rollback symbol in all three
  `sdkconfig.defaults*`, `osal_ota_init()` at boot, confirmation only after
  `ONLINE`, no `tb_ota_manager_*` confirmation, plus the on-target rollback and
  confirmation HIL run.
* **Actionable before migration**: **no** - depends on the target `osal_ota`
  contract.
* **Decision**: REFACTOR in L5. `components/ota_manager` stays; only the
  confirmation call moves.

### C-04 / C-05 - legacy platform symbols in the defaults files: REFACTOR (L1), plus one DEFER

* **Paths**: `sdkconfig.defaults` lines 51-59 and the mirrored blocks in
  `sdkconfig.defaults.esp32s3` / `sdkconfig.defaults.esp32c6`.
* **Evidence**: the three files set `CONFIG_WIFI_HTTP_PROVISIONING`,
  `_AUTO_FALLBACK`, `_FALLBACK_ATTEMPTS=2`, `_SUCCESS_GRACE_MS=2000`. Those
  symbols exist at `bd8f26f` (`platform/hq_platform/src/wifi_provisioning/Kconfig`)
  and the fresh-config test shows them applied
  (`CONFIG_WIFI_HTTP_PROVISIONING=y` in `/tmp/klc_fresh/sdkconfig`). At
  `0726ba9` they are renamed to `HQ_WIFI_PROVISIONING*`
  (`git show 0726ba9:src/connectivity/hq_wifi_provisioning/Kconfig`). Plan §3.3
  removes them and replaces them with the `CONFIG_HQ_WIFI_PROVISIONING_*` set.
* **Separate finding (context, not a cleanup action)**: the three defaults files
  do **not** set `CONFIG_KLC_LED_PWM_GPIO` consistently - `sdkconfig.defaults`
  selects RGB with pins 18/19/21, while the S3/C6 files set
  `CONFIG_KLC_LED_PWM_GPIO=4` but inherit `CONFIG_KLC_LAMP_TYPE_RGB=y` from the
  base file, so the effective S3/C6 configuration is RGB on the default pins
  (`/tmp/klc_s3_default/sdkconfig`: `CONFIG_KLC_LAMP_TYPE_RGB=y`,
  `CONFIG_KLC_LED_RGB_GPIO_R=18`). The S3/C6 profiles are documented as
  "placeholder - not production-ready", so this is recorded, not fixed.
* **Also recorded**: the checked-out `sdkconfig` (untracked, ignored) still says
  `# CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set` at line 286 while the
  tracked `sdkconfig.defaults` sets it to `y`. A fresh defaults-only configure
  produces `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`
  (`/tmp/klc_fresh/sdkconfig:286`), so the tracked source of truth is correct
  and the local file is simply older than the defaults. Plan §3.3 says to
  regenerate rather than edit it. **This audit regenerated nothing in-tree**;
  its fresh builds wrote to `/tmp`.
* **Risk**: medium - the legacy symbols silently do nothing after L1, so a
  provisioning policy change could appear applied when it is not.
* **Required validation**: plan §6 item 3 (`grep -R "CONFIG_WIFI_HTTP_PROVISIONING"
  sdkconfig.defaults*` -> no hits) and a fresh configure showing the
  `CONFIG_HQ_WIFI_PROVISIONING_*` values applied.
* **Actionable before migration**: **no** - the replacement symbols do not exist
  at the current pin.
* **Decision**: REFACTOR in L1. The S3/C6 board-profile inconsistency is
  **DEFER** (section 5.2) because those profiles are explicitly placeholders.

### C-12 - `cmake/klc_validate.cmake` comment path: REFACTOR (L1)

* **Evidence**: the PWM budget comment names
  `platform/hq_platform/src/hal/esp/hal_pwm_esp.c`. That file exists at
  `bd8f26f` and moves to `src/hal/hq_hal/esp/hal_pwm_esp.c` at `0726ba9`
  (verified with `git ls-tree 0726ba9 src/hal/hq_hal/esp/`). Plan §3.1 item 5
  limits the change to comments.
* **Risk**: low - comment only. The validator logic itself (partition parser,
  GPIO/PWM checks) must not change; it is exercised on every configure and
  reported `KLC: partition table OK (7 partitions, ...)` in all four
  configure runs of section 7.
* **Required validation**: configure still prints the partition-table status
  line for esp32, esp32s3 and esp32c6.
* **Actionable before migration**: **no** (the new path does not exist yet).
* **Decision**: REFACTOR, comments only, in L1.

### C-28 - `main/Kconfig.projbuild` symbol inventory: KEEP (two DEFER sub-items)

* **Evidence**: 31 `KLC_*` symbols are declared (`grep -cE '^\s*config KLC_'
  main/Kconfig.projbuild` -> `31`). Cross-referencing consumers in `main`,
  `components`, `cmake`, `tests` and the defaults files shows every symbol has
  at least a definition plus one consumer, except `KLC_LAMP_TYPE_PWM`, which has
  **no** `CONFIG_KLC_LAMP_TYPE_PWM` reference anywhere
  (`grep -rn CONFIG_KLC_LAMP_TYPE_PWM main components cmake tests
  sdkconfig.defaults*` -> `0` hits). **`TASK-402` correction**: the RGB
  alternative has **26** hits across those paths (`grep -rn
  CONFIG_KLC_LAMP_TYPE_RGB ...` -> `26`), not the 29 the original entry stated.
  `KLC_LED_PWM_GPIO` has 6 references, `KLC_THINGSBOARD_PROVISION_TIMEOUT_MS`
  one (`main/app_main.c:1016`), `KLC_WIFI_DEFAULT_MODE_CLIENT` two in
  `components/network_manager/network_manager.c` (line 17 and the `#error` guard
  at line 55), and every OTA symbol at least one (`main/app_main.c`).
* **Risk**: removing `KLC_LAMP_TYPE_PWM` would break the `choice` (a Kconfig
  `choice` needs all its members) and the non-RGB build path.
* **Required validation**: a non-RGB (`KLC_LAMP_TYPE_PWM`) configure+build must
  still succeed if any symbol is touched.
* **Actionable before migration**: not needed - no removal is justified.
* **Decision**: KEEP. `KLC_LAMP_TYPE_PWM` is a live `choice` member, not dead
  configuration; its lack of `CONFIG_` references is expected because the code
  tests the RGB alternative. `KLC_LED_PWM_RESOLUTION_BITS` is documented as
  effectively fixed at 13 (the HAL backend ignores it) - **DEFER** to section
  5.3, because turning it into a constant would change a user-visible Kconfig
  contract.

### C-23 - `components/tb_provisioning` has no host test project: DEFER

* **Paths**: `components/tb_provisioning/*`.
* **Evidence**: `ls -d tests/tb_provisioning` -> does not exist; the CI
  `projects=(...)` list has no entry. The component is live: `main/app_main.c`
  calls `tb_provisioning_load()` (lines 927, 994) and
  `tb_provisioning_enroll()` (line 1014) and includes `tb_provisioning.h`.
  Its only verification today is the on-target provisioning flow documented in
  `tests/wifi_provisioning_manager/README.md`.
* **Risk of treating it as dead**: removing it would remove one-shot
  ThingsBoard enrollment, a protected provisioning path.
* **Open question**: should `tb_provisioning` get a host test project of its
  own (like `tests/ota_manager`), or is the on-target enrollment path
  sufficient coverage? Adding a project means a new CI entry and a new mock for
  `tb_enrollment`/`osal_file`; that is net-new work, not cleanup.
* **Owner**: migration implementer / product maintainer.
* **Required validation**: none until the question is answered; if a project is
  added it must configure, build and pass in the CI list.
* **Actionable before migration**: **no** - adding tests is not a cleanup
  action.
* **Decision**: DEFER. The component is KEEP; the coverage gap is recorded.

### C-22 - `tb_application` and the optional `hq_integration` contract: DEFER (L6)

* **Paths**: `components/tb_application/*`.
* **Evidence**: `tb_application.c` uses `tb_attributes`/`tb_state_sync`
  directly. The target platform offers `hq_integration.h`
  (`git ls-tree 0726ba9 src/integrations/hq_integration/include/` ->
  `hq_integration.h`), but the plan itself notes the contract has no
  desired-state sync API while the lamp depends on
  `tb_attributes`/`tb_state_sync`.
* **Open question**: does `hq_integration` ever grow an equivalent sync API, and
  is adopting it a product requirement or a platform-alignment nicety?
* **Owner**: platform maintainer (contract design) with the migration
  implementer.
* **Required validation**: plan L6 acceptance - identical telemetry,
  desired-state and RPC behaviour observed on the broker.
* **Decision**: DEFER to L6, which the plan marks explicitly optional. Do not
  merge `tb_application` into a platform component before that.

---

## 5. Deferred decisions (open question + owner)

These are items where the evidence does not establish that a change is safe,
or where the decision belongs to someone other than the auditor. None of them
is deleted or rewritten.

### 5.1 C-43 / C-44 - are manufacturing and server helpers still planned?

* **Paths**: `scripts/manufacturing/.gitkeep` and `scripts/server/.gitkeep`
  (both 0 bytes; the containing directories are empty).
* **What is established**: nothing in the repository references either
  directory (`git grep -n 'scripts/manufacturing\|scripts/server'` over tracked
  files -> no hits). `README.md:106` advertises `scripts/` as "Manufacturing and
  server helper scripts", and the actual server helpers live in
  `server/scripts/` (8 files). Both placeholders date from the initial commit
  `01ab9ac`.
* **Open question**: is a manufacturing-line script (provisioning at scale,
  credential injection, test-fixture programming) still planned under
  `scripts/manufacturing/`, and is `scripts/server/` meant to hold anything
  distinct from `server/scripts/`? If yes, the placeholder should stay and the
  README should say what belongs there; if no, both placeholders and the README
  line could go.
* **Owner**: product maintainer (`CODEOWNERS`: `@szevczenko`).
* **Required validation before removal**: the maintainer confirms no
  manufacturing or server tooling is pending; `README.md:106` is updated in the
  same change so the structure block does not promise a directory that no longer
  exists; the ESP build and the 12-project host matrix stay green (they are
  unaffected, which proves the placeholder has no consumer).
* **Decision**: **DEFER**. `TASK-402` changed this from the earlier
  "REMOVE + DEFER on intent" wording, which was self-contradictory. Both files
  stay in the repository, and they are **not** part of `TASK-404`. The
  distinction is deliberate: `components/.gitkeep` and `tests/.gitkeep`
  (`C-25`/`C-35`) hold nothing and guard no open question, so they are removed
  now; these two placeholders stand for an unresolved product decision, so they
  stay until `@szevczenko` answers. `TASK-408` may correct the `README.md:106`
  description to match what exists today, but it must not delete these
  placeholders.

### 5.2 C-05 - S3/C6 board profiles are placeholders with an inconsistent lamp type

* **Paths**: `sdkconfig.defaults.esp32s3`, `sdkconfig.defaults.esp32c6`.
* **What is established**: both files declare `CONFIG_KLC_BOARD_ESP32_S3`/`_C6`
  and `CONFIG_KLC_LED_PWM_GPIO=4` (single-channel intent) but do not set
  `CONFIG_KLC_LAMP_TYPE_PWM`, so they inherit `CONFIG_KLC_LAMP_TYPE_RGB=y`
  from the base `sdkconfig.defaults`. A fresh S3 configure confirms
  `CONFIG_KLC_LAMP_TYPE_RGB=y` with `CONFIG_KLC_LED_RGB_GPIO_R=18/G=19/B=21`,
  and the C6 configure behaves the same. Both targets nevertheless configure
  and **build** (section 7.3), because `cmake/klc_validate.cmake` only applies
  the ESP32-WROOM-32D input-only GPIO restriction and the pins are valid on all
  three parts.
* **Open question**: what is the intended lamp type and pin set for S3 and C6?
  The files are labelled "placeholder board profile - not production-ready" and
  say "Pin assignments and flash size must be confirmed before this profile is
  used in production", so the mismatch may be intentional and harmless.
* **Owner**: hardware owner / product maintainer (`@szevczenko`), with the
  schematic as the source of truth (the Kconfig help text already says "The
  final pin must be confirmed from the schematic before PCB release").
* **Required validation**: once the real pins are known, an S3 and a C6
  configure+build plus an on-target check of the lamp output; a
  `cmake/klc_validate.cmake` GPIO check extended to S3/C6 if those parts get
  input-only pins in use.
* **Actionable before migration**: **no** - it needs a hardware decision, and
  the profiles are explicitly not production.
* **Decision**: DEFER. Recorded because "configures and builds" is not the same
  as "correct for the board".

### 5.3 C-28 - `KLC_LED_PWM_RESOLUTION_BITS` is a no-op knob

* **Path**: `main/Kconfig.projbuild` (`KLC_LED_PWM_RESOLUTION_BITS`, range
  8-15, default 13), `cmake/klc_validate.cmake` (validates against a fixed
  13-bit budget), and the Kconfig help text that already says the backend "runs
  LEDC at a fixed 13-bit duty resolution regardless of this value".
* **What is established**: the symbol is defined, appears in
  `sdkconfig.defaults.esp32s3`/`.esp32c6` (both `=13`) and is validated by
  CMake, but the HAL backend ignores it. Changing it to anything other than 13
  does not change behaviour and is not rejected.
* **Open question**: should the knob be removed (one fewer misleading option),
  clamped to exactly 13, or left as documentation of the backend's fixed
  resolution?
* **Owner**: product maintainer with the platform HAL owner (the fixed 13-bit
  choice lives in `platform/hq_platform/src/hal/hq_hal/esp/hal_pwm_esp.c`).
* **Required validation**: a configure+build with the symbol removed or
  clamped, plus confirmation that the PWM duty mapping
  (`components/lamp_control`) is unchanged; the host `lamp_control` tests must
  still pass.
* **Actionable before migration**: **yes in principle** (product-only file),
  but it changes a user-visible Kconfig contract and the HAL fix would land in
  the submodule, which is out of scope. Not proposed for L0B.
* **Decision**: DEFER.

### 5.4 C-48 - `docs/PRODUCTION_SECURITY.md` has no inbound reference

* **Path**: `docs/PRODUCTION_SECURITY.md` (58 lines).
* **What is established**: it is a coherent production-line security design
  (Secure Boot v2, flash encryption, key custody/rotation, provisioning
  secrets, "do not run on the test board"). **No tracked file links to it**:
  `grep -rn -i 'PRODUCTION_SECURITY'` over tracked non-platform files matches
  only the file's own title. `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8
  ("Production security (documentation only)") and `SECURITY.md` both discuss
  the same subject without pointing at it.
* **Open question**: is this the intended home for the production security
  procedure (in which case `SECURITY.md` and the readiness plan should link to
  it), or has it been superseded by the readiness plan's stage 8 (in which case
  it is a duplicate to merge)?
* **Owner**: security owner / product maintainer (`@szevczenko`).
* **Required validation**: whichever way it goes, `SECURITY.md`,
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 and the surviving document
  must agree, and no security guidance may be lost. This is a documentation
  merge, not a deletion of security content.
* **Actionable before migration**: **no** - it needs an ownership decision, and
  the content is security-relevant, so it is protected by the audit rules.
* **Decision**: DEFER. It is **not** a REMOVE candidate.
* **L7 update (`TASK-416`)**: the ownership decision is still open, so nothing
  was merged or deleted. The "no inbound reference" part of the evidence is
  now stale: `SECURITY.md`, `FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8,
  `server/README.md`, `server/PKI.md` and `README.md` all link to the document.
  The open question is therefore narrowed to "which of the two is canonical"
  (§11.2).

### 5.5 C-50 - `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md`

* **Path**: 152-line Polish-language prompt instructing an AI architect to plan
  ThingsBoard **PE** claiming; it cites `platform/hq_platform/src/thingsboard/tb_claim.c`
  (correct at the current pin, wrong after L1) and describes the repository
  state as it was before claiming was implemented.
* **What is established**: it is the origin document for the claiming work that
  `scripts/thingsboard/claim_{customer,handover}.sh`,
  `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` and the user manual section 13 now
  implement. `docs/MIGRATION_PLAN.md:565` already lists it for the L1/L2
  documentation pass. Nothing links to it from code or CI.
* **Open question**: is a historical prompt document still wanted in the
  product repository once claiming is implemented and documented in
  `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` + `docs/THINGSBOARD_USER_MANUAL.md`
  §13, or should it move out of the repository (or be deleted) as a superseded
  planning artefact?
* **Owner**: product maintainer (`@szevczenko`); the claiming feature owner
  should confirm nothing in it is still the only record of a requirement.
* **Required validation**: if removed, every requirement it states must be
  traceable to `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` or the user manual;
  the stale `src/thingsboard/tb_claim.c` path disappears either way.
* **Actionable before migration**: the **path fix** is L1/L2 work; the
  keep/remove decision is **not** actionable now.
* **Decision**: DEFER (keep for now). Protected as claiming documentation.

### 5.6 C-53 - `.github/agents/*.agent.md`

* **Paths**: `.github/agents/embedded-feature-implementer.agent.md`,
  `.github/agents/embedded-test-writer.agent.md`.
* **What is established**: both are Copilot agent definitions describing an
  analysis-first workflow for this repository. They make **no** path claims, so
  they do not break after the migration. Nothing in the repository references
  them; they are consumed by an external tool that reads `.github/agents/`.
* **Open question**: are these agent definitions still in use, and should they
  be updated to mention the `hq_platform` layer rules (downward-only
  dependencies, defconfig enablement) that L1 introduces? Their "Constraints"
  sections predate the migration.
* **Owner**: repository maintainer (`@szevczenko`).
* **Required validation**: none for build/test; if edited, the described
  workflow must still match the repository (paths, commands).
* **Actionable before migration**: **no** - it is a tooling-policy decision,
  and the content is consumed outside the repository.
* **Decision**: DEFER (KEEP as files). The plan already schedules
  `.github/skills/*` for the L7 pass; the agents should be reviewed there too.

### 5.7 C-52 - CI workflow hardening

* **Path**: `.github/workflows/build.yml`.
* **What is established**: the ESP job uses `espressif/idf:v5.5.4` and runs
  `pip install kconfiglib --quiet && idf.py build`; the host job installs
  `build-essential cmake libssl-dev`, builds the 12 projects into
  `build/host-tests/<project>` and runs `ctest`, then runs
  `python3 server/scripts/test_pki.py`. **Neither job builds or tests the
  `server/` Compose stack, the on-target scripts, or `tests/thingsboard`**, and
  no job runs `idf.py fullclean`. The local ESP-IDF in this environment is
  `v5.5.5` while CI pins `v5.5.4` (recorded in section 7.1 as a difference).
* **Open question**: after L1 the host projects must not silently depend on the
  pinned submodule's old paths, and the plan notes `kconfiglib` may be needed in
  the host job if any host project starts invoking `cmake/configure.cmake`.
  Whether CI should also gain an S3/C6 reconfigure job and a negative-defconfig
  job (plan §6 items 7 and 9) is a CI-scope decision.
* **Owner**: migration implementer with the repository maintainer.
* **Required validation**: the workflow still builds and tests the same
  component set after L1/L2; any new job must be shown green.
* **Actionable before migration**: **no** - the CI changes are only meaningful
  once the component names and test paths move.
* **Decision**: DEFER to L7 (the plan's own stage for CI review). No CI change
  is proposed by this audit.

---

## 6. Summary of decisions

Every row below is the **final** decision after the `TASK-402` review. The
"Task" column names the task in the external follow-up file
(`/home/dima/projects/hq_workspace/tasks/hq_led_lamp-cleanup-tasks.md`); a `-`
means no cleanup task, either because the item is `KEEP` or because it is
deferred to a later migration stage or an owner decision.

| ID | Path(s) | Class | Before migration? | Stage | Task |
| --- | --- | --- | --- | --- | --- |
| C-01 | `CMakeLists.txt` | REFACTOR | no | L1 | - |
| C-02 | `Kconfig.projbuild` (root) | **REMOVE** | **yes** | L0B | TASK-403 |
| C-03 | `partitions.csv` | KEEP (protected) | - | - | - |
| C-04 | `sdkconfig.defaults*` legacy provisioning symbols | REFACTOR | no | L1 | - |
| C-05 | `sdkconfig.defaults.esp32{s3,c6}` lamp type | DEFER | no | hardware decision | - |
| C-06 | `version.txt` | KEEP (live build input) | - | - | - |
| C-07 | `README.md` | REFACTOR (pin line DEFER to L1) | partly | L0B + L1 | TASK-408 |
| C-08 | `SECURITY.md` dangling plan reference | REFACTOR | **yes** | L0B | TASK-405 |
| C-09 | `TESTING.md` | KEEP | - | - | - |
| C-10 | `FIRMWARE_PRODUCTION_READINESS_PLAN.md` | KEEP | - | L7 text pass | - |
| C-11 | `.gitignore` test-build coverage | REFACTOR | **yes** | L0B | TASK-407 |
| C-12 | `cmake/klc_validate.cmake` comment path | REFACTOR (comments) | no | L1 | - |
| C-13 | `app_config` schema 2 (`integration_id`) | REFACTOR | no | L4 | - |
| C-14 | `app_state` `APP_OWNER_*` alias | REFACTOR | no | L3 | - |
| C-15 | `device_identity` | KEEP | - | - | - |
| C-16 | `factory_reset` | KEEP (protected recovery) | - | - | - |
| C-17 | `lamp_control` | KEEP | - | - | - |
| C-18 | `lamp_fs` | KEEP | - | - | - |
| C-19 | `mqtt_cfg` component names | REFACTOR | no | L1/L3 | - |
| C-20 | `network_manager` `hq_net` config | REFACTOR | no | L3 | - |
| C-21 | `ota_manager` confirmation ownership | REFACTOR | no | L5 | - |
| C-22 | `tb_application` / `hq_integration` | DEFER | no | L6 (optional) | - |
| C-23 | `tb_provisioning` missing host test | DEFER (KEEP component) | no | owner decision | - |
| C-24 | `wifi_provisioning_manager` | KEEP (protected provisioning) | - | - | - |
| C-25 | `components/.gitkeep` | **REMOVE** | **yes** | L0B | TASK-404 |
| C-26 | `main/app_main.c` | KEEP (protected entry point) | - | L3/L4/L5 edits | - |
| C-27 | `main/CMakeLists.txt` `REQUIRES` | REFACTOR | no | L1 | - |
| C-28 | `main/Kconfig.projbuild` | KEEP (`KLC_LED_PWM_RESOLUTION_BITS` DEFER) | no | owner decision | - |
| C-29 | `tests/lamp_control/unity/` | KEEP (shared vendored dep) | - | L2 move review | - |
| C-30 | `tests/mqtt_cfg/mqtt_app_mock.*` | KEEP (distinct double) | - | - | - |
| C-31 | `tests/tb_application` platform mock dep | REFACTOR (narrow) | no | L2 | - |
| C-32 | `tests/wifi_provisioning_manager/*` | KEEP (protected provisioning) | - | - | - |
| C-33 | `tests/ota/on_target_ota_check.py` | KEEP (protected OTA) | - | - | - |
| C-34 | `tests/thingsboard/test_functional.py` | KEEP (external entry point) | - | - | - |
| C-35 | `tests/.gitkeep` | **REMOVE** | **yes** | L0B | TASK-404 |
| C-36 | `scripts/thingsboard/README.md` stale pointers | REFACTOR | **yes** | L0B | TASK-405 |
| C-37 | `scripts/thingsboard/{thingsboard_client,provision_test_device}.py` | KEEP (`thingsboard_client.py` docstring REFACTOR) | **yes** | L0B | TASK-406 |
| C-38 | `scripts/thingsboard/provision_lamp.sh` | KEEP (protected provisioning) | - | - | - |
| C-39 | `scripts/thingsboard/generate_lamp_payload.py` | KEEP (schema change is L4) | - | L4 | - |
| C-40 | `scripts/thingsboard/reset_provisioned_lamp.py` | KEEP (protected recovery) | - | - | - |
| C-41 | `scripts/thingsboard/ota_deploy.py` | KEEP (protected OTA) | - | - | - |
| C-42 | `scripts/thingsboard/claim_{customer,handover}.sh` | KEEP (protected claiming) | - | - | - |
| C-43 | `scripts/manufacturing/.gitkeep` | **DEFER** (kept in place) | no | owner decision | - |
| C-44 | `scripts/server/.gitkeep` | **DEFER** (kept in place) | no | owner decision | - |
| C-45 | `server/{compose.yml,Caddyfile,.env.example,README.md}` | KEEP (`README.md` link REFACTOR) | **yes** | L0B | TASK-406 |
| C-46 | `server/scripts/*` + `server/PKI.md` | KEEP (protected security; `PKI.md` link REFACTOR) | **yes** | L0B | TASK-406 |
| C-47 | `docs/THINGSBOARD_USER_MANUAL.md` | KEEP | - | L7 text pass | - |
| C-48 | `docs/PRODUCTION_SECURITY.md` | DEFER | no | owner decision | - |
| C-49 | `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` | KEEP (protected claiming) | - | - | - |
| C-50 | `docs/AI_ARCHITECT_PROMPT_...md` | DEFER (path fix L1/L2) | no | owner decision | - |
| C-51 | `device/device_credentials.example.sh` | KEEP (provisioning entry point) | - | - | - |
| C-52 | `.github/workflows/build.yml` | DEFER | no | L7 | - |
| C-53 | `.github/agents/*.agent.md` | DEFER (KEEP as files) | no | L7 | - |
| C-54 | `.github/skills/.../{SKILL.md,module-map.md}` | REFACTOR | partly | L2 | - |
| C-55 | `scripts/thingsboard/thingsboard_client.py:6` `Server-side-api` | REFACTOR (**new in TASK-402**) | **yes** | L0B | TASK-406 |
| C-56 | `server/README.md:348`, `server/PKI.md:354` dangling plan links | REFACTOR (**new in TASK-402**) | **yes** | L0B | TASK-406 |
| C-57 | `.gitignore:52` `/caredentials/**` rule | KEEP (live secrets path) | - | - | - |

Counts: 6 pre-migration actions across 8 candidates (`C-02`, `C-07` partly,
`C-08`, `C-11`, `C-25`, `C-35`, `C-36`, `C-55`, `C-56`), mapped to
`TASK-403` … `TASK-408`. Everything else is `KEEP` or `DEFER`.

### 6.1 Completion record — L0B applied, post-cleanup L0 baseline (TASK-409)

Every pre-migration action in the table above is now **done**, and the L0B
stage closes with a green baseline at the unchanged pin. This subsection is the
stage's completion record; it is also the repository copy of the migration MR
baseline notes that `docs/MIGRATION_PLAN.md` §5 L0 asks to record. Nothing here
is a migration result: L1-L7 have not started, and no product source,
configuration, build input or submodule content was changed to produce it.

#### 6.1.1 What was applied

| Task | Candidates | Commit | Action taken |
| --- | --- | --- | --- |
| `TASK-403` | `C-02` | `2170298` | Root `Kconfig.projbuild` deleted (inert stub) |
| `TASK-404` | `C-25`, `C-35` | `d54064b` | `components/.gitkeep`, `tests/.gitkeep` deleted |
| `TASK-405` | `C-08`, `C-36` | `7d26c68` | Dangling production-plan references fixed in `SECURITY.md`, `scripts/thingsboard/README.md` |
| `TASK-406` | `C-55`, `C-56` | `15f3cfe` | `Server-side-api` docstring plus the `server/README.md` / `server/PKI.md` links fixed |
| `TASK-407` | `C-11` | `806ba32` | `.gitignore` ignores `build/x.o` for all 12 host-test projects, nested one included |
| `TASK-408` | `C-07` descriptive half | `3787a72` | `README.md` structure, target status and AP identity corrected; the pin line is left for L1 |

No candidate was removed beyond `C-02`, `C-25` and `C-35`; every `DEFER` in §5
stays deferred, and no product source file was deleted.

#### 6.1.2 Baseline revisions

Both baselines used the migration plan's current pin
`bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f`:

| | Pre-cleanup | Post-cleanup |
| --- | --- | --- |
| Parent commit | `06ec1438d2a533dade47fa72e0bac0c72fe640aa` (`06ec143`, immediately before L0B) | `3787a72417f099f37b9625c4148df00c31fae7a1` (`3787a72`, after TASK-408) |
| Tree hash | `fce6dd84bc5dd0dc7c77649f08d826de7950a1b7` | `712927abf65b4372c929c6b20915969ed9fa4d2c` |
| Gitlink | `160000 commit bd8f26f...` | `160000 commit bd8f26f...` — unchanged |
| Checked-out `hq_platform` | `bd8f26f`, detached, clean | `bd8f26f`, detached, clean — unchanged |
| Nested submodules | `tests/unity` `3a6eb6d`, `cJSON` `6d9f244`, `embedded-cli` `8e796cb`, `littlefs` `adad0fb`, `mbedtls` `0fe989b`, `mongoose` `02bdbb9` | identical to pre-cleanup |
| Migration-plan target | `0726ba9` present in the object store, **not** checked out (that is L1) | same |

`06ec143` is the commit **immediately before** L0B: `git merge-base
--is-ancestor 06ec143 2170298` succeeds, and the L0B chain is `06ec143` ->
`2170298` -> `d54064b` -> `7d26c68` -> `15f3cfe` -> `806ba32` -> `3787a72`.

Both baselines were built in **isolated worktrees outside the working copy**
(`git worktree add /tmp/klc_pre 06ec143`, `git worktree add /tmp/klc_post
3787a72`), populated with the submodule at `bd8f26f` and its nested submodules
before building. The primary worktree was never built in, cleaned, stashed or
modified; it stayed clean (`git status --porcelain -uall` empty) throughout.

Environment: ESP-IDF **v5.5.5**, CMake 4.3.0, host `GCC 16.2.1` via
`/usr/lib64/ccache/cc`, 24 cores, OpenSSL headers present, one attached
ESP32-D0WD-V3 (rev v3.0) on `/dev/ttyUSB1`.

#### 6.1.3 Exact commands

Pre-cleanup; the post-cleanup run is identical with `/tmp/klc_post`:

```bash
git worktree add /tmp/klc_pre 06ec143
cd /tmp/klc_pre && git -c protocol.file.allow=always \
  -c submodule.platform/hq_platform.url=<primary-worktree>/platform/hq_platform \
  submodule update --init
cd /tmp/klc_pre/platform/hq_platform && git submodule update --init
source /home/dima/projects/esp-idf/export.sh
cd /tmp/klc_pre && rm -rf build sdkconfig sdkconfig.old && idf.py fullclean && idf.py build
cd /tmp/klc_pre && idf.py -p /dev/ttyUSB1 flash
cd /tmp/klc_pre && timeout 65 idf.py -p /dev/ttyUSB1 monitor > /tmp/pre_monitor.log 2>&1
grep -c 'Backtrace:' /tmp/pre_monitor.log

projects=(lamp_control app_config app_state device_identity lamp_fs mqtt_cfg \
          network_manager network_manager/concurrency tb_application \
          wifi_provisioning_manager ota_manager factory_reset)
for project in "${projects[@]}"; do
  bd="/tmp/host_pre/${project//\//_}"
  cmake -S "tests/$project" -B "$bd"
  cmake --build "$bd" --parallel
  ctest --test-dir "$bd" --output-on-failure
done

python3 server/scripts/test_pki.py
```

`rm -rf build sdkconfig` before the build is deliberate: it forces the ESP
project to derive `sdkconfig` from **tracked** `sdkconfig.defaults` instead of
the untracked local `sdkconfig` that §7.1 warns about. The 12 projects are
exactly the array in `.github/workflows/build.yml`; the loop was also replayed
verbatim with CI's in-tree `build/host-tests/<project>` paths, then those
directories were removed and the worktree re-checked.

That warning was confirmed rather than assumed. The primary worktree still
carries an untracked `sdkconfig` whose line 286 reads
`# CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set`, and building it produces
`kitchen_led_controller.bin` at **`0x1182f0`** — exactly the §7.1 figure, not
the `0x118450` that the tracked defaults produce. So §7.1 and §7.2 really do
describe two different configurations, and only the defaults-derived one is
reproducible from tracked inputs. §6.1.4's `0x118450` figures are the
defaults-derived ones (rollback **enabled**), which is what a clean clone and
CI build.

#### 6.1.4 Results

| Check | Pre-cleanup `06ec143` | Post-cleanup `3787a72` |
| --- | --- | --- |
| `idf.py fullclean` | **PASS**, exit 0 | **PASS**, exit 0 |
| `idf.py build` (`esp32`) | **PASS**, exit 0, `Project build complete.` | **PASS**, exit 0 |
| Configure validation | **PASS** `-- KLC: partition table OK (7 partitions, LittleFS storage 393216 bytes, flash 4 MB).` | same |
| `sdkconfig` origin | generated from tracked `sdkconfig.defaults`; line 286 `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`; `CONFIG_IDF_TARGET="esp32"`; `CONFIG_ESPTOOLPY_FLASHSIZE="4MB"` | same |
| `kitchen_led_controller.bin` | `0x118450` bytes, `0xa7bb0` (**37%**) free | **identical** |
| bootloader | `0x6660` bytes, **9%** free | **identical** |
| `CONFIG_KLC_*` definitions | **26** | **26** |
| Compiler warnings | **1**, submodule-only: `platform/hq_platform/src/mongoose/captive_dns_server.c:34:17: warning: 'be16' defined but not used` | same single warning |
| Flash | **PASS**, `Hash of data verified.` x4, `Hard resetting via RTS pin...`, `Done` | **PASS**, same |
| Monitor capture | exit 124 (the expected `timeout` kill), `grep -c 'Backtrace:'` -> **0**, `Guru Meditation` -> **0** | same: **0** / **0** |
| Boot evidence | `Firmware: title=kitchen_led_controller version=0.1.1 partition=ota_0 ... idf=v5.5.5`; `mqtt_cfg: verified TLS connection established (mqtts://home-assistance.local:8883)`; `[tb_app] applied complete valid desired state: power=off brightness=100`; `[hq_app_state] sync --sync-complete(thingsboard)--> online (session 1)` | also `[osal_ota] Running partition=0x00020000 subtype=0x10 state=VALID`; otherwise same |
| 12 CI host projects | **PASS**, 12/12 built, **15/15** CTest entries | **PASS**, 12/12, **15/15** |
| `python3 server/scripts/test_pki.py` | **PASS**, `Ran 6 tests`, `OK` | **PASS**, `Ran 6 tests`, `OK` |
| `python3 -m py_compile` (11 tracked Python files) | **PASS**, exit 0 | **PASS** |
| `bash -n` (9 tracked shell scripts) | **PASS** | **PASS** |
| `git diff --check` | **PASS**, exit 0 | **PASS** |
| Worktree after the runs | `git status --porcelain -uall` empty | empty |

Per-project CTest totals, identical in both trees: `lamp_control` 1, `app_config`
2, `app_state` 1, `device_identity` 1, `lamp_fs` 1, `mqtt_cfg` 2,
`network_manager` 1, `network_manager/concurrency` 1, `tb_application` 1,
`wifi_provisioning_manager` 2, `ota_manager` 1, `factory_reset` 1 — 15 entries,
0 failures.

**The cleanup is build-neutral, verified by bytes rather than by size alone.**
The two `kitchen_led_controller.bin` images are the same length and differ in
only **72 bytes**, in four regions that are all build-time metadata:
`0x000073`-`0x000077` (4, app description build time), `0x0000b0`-`0x0000cf`
(32, compile stamp), `0x01b888`/`0x01b8a0`/`0x01b8b8` (3, per-object stamps),
and `0x11842f`-`0x11844f` (33, the appended SHA-256, different because the
timestamps are). Masking those four regions makes the images byte-identical.

#### 6.1.5 What the cleanup demonstrably did and did not do

Confirmed in the post-cleanup worktree: the root `Kconfig.projbuild` is gone
while `build/kconfigs_projbuild.in` still sources exactly **6** files and the
only project one is `main/Kconfig.projbuild`, so `C-02` was truly inert as
predicted; both `.gitkeep` files are gone; `git check-ignore -q` reports
**IGNORED** for `build/x.o` under all 12 projects including the nested
`network_manager/concurrency`, while `tests/app_config/config/hq_config.h` is
still **UNIGNORED**, so `C-11`'s pattern does not shadow the tracked stubs.

#### 6.1.6 What §7 now means

§7.1-§7.6 remain the **TASK-401** record and §7.7 the **TASK-402** record.
Neither was re-run by L0B and neither is restated here as a new result. §7's
historical numbers happen to agree with the fresh pre-cleanup run above
(`0x118450`, 37% free, 15/15 CTest, 6 PKI tests); that agreement is expected,
because the only change between `d600017` and `06ec143` is this document
(`git diff --name-only d600017 06ec143` -> one path). The fresh run is what
this stage certifies.

§7's coverage was checked against `.github/workflows/build.yml` rather than
taken on trust: its 12-row table and 15 CTest entries do cover every CI
project. Two gaps were found and are closed or recorded below — the **ESP32-C6
build**, which §7.3 recorded as not run and which §6.1.7 now runs and finds
**failing**, and the **untracked `sdkconfig`** that §7.1's flash/monitor check
depended on, which the fresh runs avoid by deleting `sdkconfig` first.

#### 6.1.7 Anomalies found — reported, not repaired

Both are outside a verification-only task to fix, and repairing either would
mean editing product tests or the read-only submodule.

**ESP32-C6 does not build at this pin — pre-existing, unrelated to L0B.**
`idf.py -DIDF_TARGET=esp32c6 -B <dir> -DSDKCONFIG=<dir>/sdkconfig reconfigure`
passes (`-- KLC: partition table OK (7 partitions, ...)`), but `idf.py -B <dir>
build` **fails identically at `06ec143` and at `3787a72`**: 6 compilation units
in the submodule's Mongoose component fail with
`platform/hq_platform/src/mongoose/mongoose.h:322:10: fatal error:
soc/rtc_cntl_reg.h: No such file or directory`. `mongoose.h` includes that
header, and ESP-IDF 5.5.5 ships it only for the Xtensa targets
(`esp32/esp32c2/esp32c3/esp32s2/esp32s3`), not for the RISC-V C6. This is a
**platform defect at `bd8f26f`**, not a cleanup regression: L0B changed no C
source and no build input. It is **not** a baseline requirement — §5 L0 and
`.github/workflows/build.yml` require the **`esp32`** build, which passes — and
`C-05` already defers the S3/C6 profiles to a hardware-owner decision. It is
recorded so the gap is not mistaken for a green C6 build, and so L1's platform
bump is on notice. The S3 profile, by contrast, **does** configure and build
(both trees; re-verified: `CONFIG_KLC_BOARD_ESP32_S3=y`,
`CONFIG_KLC_LED_PWM_GPIO=4`).

**`wifi_provisioning_manager_tests` has a rare pre-existing segfault.** One
`ctest` run in the pre-cleanup worktree reported
`***Exception: SegFault`. It is **not** caused by L0B: the four relevant
sources are byte-identical in both trees
(`tests/wifi_provisioning_manager/osal_test_support.c`,
`tests/wifi_provisioning_manager/wifi_provisioning_manager_test.c`,
`components/wifi_provisioning_manager/wifi_provisioning_manager.c`,
`platform/hq_platform/src/wifi_provisioning/wifi_provisioning.c`), and the
system journal shows the **same** signature from builds of unrelated trees
earlier the same day (`/tmp/hq_t408_build`, a TASK-408 build, and
`/tmp/base_host`) with identical offsets. Symbolized, both stacks land in
`test_concurrent_start_stop_is_serialized`'s worker threads calling
`wifi_provisioning_manager_stop` -> `wifi_provisioning_stop` -> `take_lock` ->
`osal_mutex_take` while another thread is inside `osal_log_printf`; that host
double appends to a shared static `s_log` buffer with **no locking**, so 8
concurrent threads race on `s_log_len`/`s_log`. Measured rate: **1 crash in
200** consecutive runs of the pre-cleanup binary, **0 in 200** of the
post-cleanup binary, and 0 in 40+ back-to-back `ctest` and
`--repeat until-fail:30` runs. It does not invalidate the baseline — the matrix
passes 15/15 in both trees on every full re-run — but it could turn CI red
without a real regression. **Recommended follow-up (own task, owner: test
maintainer):** make `osal_log_printf` thread-safe in
`tests/wifi_provisioning_manager/osal_test_support.c`, or keep the concurrency
test off the logging path.

**Toolchain gap, still open.** ESP-IDF **v5.5.5** was used; CI pins
**v5.5.4**. This baseline does not certify CI's exact toolchain. Carried over
from §7 and unchanged by L0B; closing it needs an `espressif/idf:v5.5.4`
container run, which this environment does not provide.

#### 6.1.8 Not run — explicitly marked, not claimed as passing

* **OTA rollback HIL** (a failed-gate image rolled back by the bootloader; a
  healthy image confirming and surviving a reboot) — not run. Needs two
  deliberate firmware variants and a controlled reset sequence; that is L5
  acceptance, and `tests/ota/on_target_ota_check.py` still has no
  `--expect rollback` mode.
* **Provisioning on-target flows** (`on_target_smoke_check.py`,
  `on_target_stale_check.py`, the interactive portal join) — not run.
* **ThingsBoard PE claiming** (`claim_customer.sh`, `claim_handover.sh`) — not
  run; no PE licence or tenant here, and `docs/THINGSBOARD_CLAIMING_E2E_TEST.md`
  already records PE as **NOT PASSED**.
* **`tests/thingsboard/test_functional.py`** — not run; opt-in by design
  (`RUN_TB_FUNCTIONAL_TESTS=1`, `TB_API_KEY`, reachable tenant).
* **ESP32-C6 build** — run and **failed** (§6.1.7), not a baseline requirement.
  **ESP32-C6 runtime** — not run (no C6 board, and no working C6 build).
* **ESP32-S3 runtime** — not run (no S3 board attached); the S3 **build** was
  run and passed.
* **`server/` Compose stack** (ThingsBoard/PostgreSQL/Caddy) — not started or
  probed; `server/scripts/check_endpoints.py` not run.
* **CI's exact ESP-IDF v5.5.4** — not run (§6.1.7).
* **Migration stages L1-L7 acceptance** — not run; out of scope.

The attached board is a single ESP32-WROOM-class device. Nothing here claims
that provisioning, OTA, recovery, claiming, S3 or C6 behaviour is verified end
to end.

#### 6.1.9 Conclusion

**The L0 baseline is green at the pre-migration pin
`bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f`, before and after the L0B
cleanup.** Pre-cleanup (`06ec143`) and post-cleanup (`3787a72`) both build,
flash and boot to `ONLINE` with 0 backtraces, pass all 12 CI host projects
(15/15 CTest) and pass `test_pki.py`, with identical image sizes, partition
validation, `CONFIG_KLC_*` counts and a byte-identical image once build
timestamps are masked. The submodule gitlink and checkout are unchanged at
`bd8f26f`, no product source or configuration was edited, and every unavailable
check is marked not run above. **L1 (TASK-410) may proceed on this baseline.**

## 7. Checks actually run, and their outcomes

> **Historical record.** Everything in §7 was run during **TASK-401** (§7.1-§7.6)
> and **TASK-402** (§7.7), before any L0B cleanup. None of it is a
> post-cleanup result and none of it was re-run by L0B. For the current,
> post-cleanup L0 baseline at the same pin — including the ESP32 build, the
> full host matrix, the flash/boot check and every check that was *not* run —
> see **§6.1**.

Everything in section 7.1-7.5 was executed during the **TASK-401** audit.
Nothing here is reported as passing unless it was run. Where a check was **not**
run, that is stated explicitly.

**TASK-402 did not re-run the full matrix.** The decision review was primarily a
documentation and evidence exercise; it re-verified individual facts (§7.7) and
ran one `idf.py fullclean && idf.py build` for `esp32` (§7.7), but did not
repeat the host matrix, the flash/monitor run, the S3/C6 builds or any hardware
check. Section 7.1-7.6 therefore remains the TASK-401 record and must not be
read as a fresh certification of the tree after the TASK-402 edits - those edits
touch only this Markdown file, so no build input changed, and the single rebuild
is consistent with that, but the host and hardware evidence is still TASK-401's.

Environment: ESP-IDF **v5.5.5** at `/home/dima/projects/esp-idf`
(`idf.py --version`), CMake 4.3.0, host GCC from `/usr/lib64/ccache/gcc`.
CI pins ESP-IDF `v5.5.4`; the one-version difference is recorded, not hidden.

### 7.1 Baseline ESP-IDF build and flash (current pin `bd8f26f`)

| Check | Command | Outcome |
| --- | --- | --- |
| Whitespace/conflict check | `git diff --check` | **PASS**, exit 0, no output |
| Clean | `idf.py fullclean` | **PASS**, exit 0 (`Executing action: fullclean` / `remove_managed_components` / `Done`) |
| ESP32 build | `idf.py build` | **PASS**, exit 0. `kitchen_led_controller.bin` 0x1182f0 bytes, 37% of the smallest OTA slot free; bootloader 0x6610 bytes, 9% free. One compiler warning, in the submodule: `platform/hq_platform/src/mongoose/captive_dns_server.c:34: warning: 'be16' defined but not used` (not a product file) |
| Configure-time validation | (part of the configure step) | **PASS**: `-- KLC: partition table OK (7 partitions, LittleFS storage 393216 bytes, flash 4 MB).` |
| Component discovery | (part of the configure step) | All ten old platform paths resolved: `.../platform/hq_platform/src/{osal,hq_storage,hq_app_services,hq_input,hal/hq_hal,thingsboard,mongoose,wifi,hq_net,wifi_provisioning}` appear in `-- Component paths:`; product components `app_config app_state device_identity factory_reset lamp_control lamp_fs mqtt_cfg network_manager ota_manager tb_application tb_provisioning wifi_provisioning_manager` all appear in `-- Components:` |
| Flash | `idf.py flash -p /dev/ttyUSB1` | **PASS**, exit 0 (`Hash of data verified` … `Hard resetting via RTS pin` … `Done`) |
| Boot / no-backtrace monitor | `timeout 60 idf.py -p /dev/ttyUSB1 monitor` | **PASS**: `grep -c 'Backtrace:'` -> `0`. Boot log reached `[hq_app_state] sync --sync-complete(thingsboard)--> online (session 1)`, `mqtt_cfg: verified TLS connection established`, `[tb_app] applied complete valid desired state: power=off brightness=100`, `[ota] firmware is up to date`. No `Guru Meditation`, no `abort()` |

Note on the flashed image: this build used the **checked-out** (untracked)
`sdkconfig`, which predates the `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` line
in `sdkconfig.defaults` and still says
`# CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set` (line 286). So the
successful flash/monitor above proves the **application** boots and reaches
`ONLINE`; it does **not** exercise the bootloader rollback path. See 7.2 for the
defaults-derived build.

### 7.2 Defaults-derived ESP32 build, flash and boot

| Check | Command | Outcome |
| --- | --- | --- |
| Fresh configure from tracked defaults | `idf.py -B /tmp/klc_fresh -DSDKCONFIG=/tmp/klc_fresh/sdkconfig reconfigure` | **PASS**, exit 0. `/tmp/klc_fresh/sdkconfig:286` -> `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`; `CONFIG_ESPTOOLPY_FLASHSIZE="4MB"`; RGB pins 18/19/21 as in `sdkconfig.defaults` |
| ESP32 build | `idf.py -B /tmp/klc_fresh build` | **PASS**, exit 0. `kitchen_led_controller.bin` 0x118450 bytes (37% free), bootloader 0x6660 bytes (9% free); same single submodule warning |
| Flash | `idf.py -B /tmp/klc_fresh -p /dev/ttyUSB1 flash` | **PASS**, exit 0 |
| Boot / no-backtrace monitor | `timeout 60 idf.py -B /tmp/klc_fresh -p /dev/ttyUSB1 monitor` | **PASS**: `grep -c 'Backtrace:'` -> `0`; `Firmware: title=kitchen_led_controller version=0.1.1 partition=ota_0 built=... idf=v5.5.5`; `[osal_ota] Running partition=0x00020000 subtype=0x10 state=VALID`; reached `sync --sync-complete(thingsboard)--> online (session 1)` |

**Not run**: the OTA rollback HIL procedure (an image that fails a gate before
`ONLINE` being rolled back by the bootloader, and a healthy image confirming and
surviving a reboot). That is plan L5 acceptance, needs two deliberate firmware
variants and a controlled reset sequence, and is **not** claimed here. The
`tests/ota/on_target_ota_check.py` script has no `--expect rollback` mode yet
(`grep -n rollback tests/ota/on_target_ota_check.py` -> no hits), which matches
the plan's note that the mode is still to be added.

### 7.3 Per-target configure and build

| Check | Command | Outcome |
| --- | --- | --- |
| ESP32-S3 configure | `idf.py -DIDF_TARGET=esp32s3 -B /tmp/klc_s3_default -DSDKCONFIG=... reconfigure` | **PASS**, exit 0. Loads `sdkconfig.defaults` **and** `sdkconfig.defaults.esp32s3`; `CONFIG_KLC_BOARD_ESP32_S3=y`, `CONFIG_KLC_LED_PWM_GPIO=4`, `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, `-- KLC: partition table OK (7 partitions, ...)` |
| ESP32-S3 build | `idf.py -B /tmp/klc_s3_default build` | **PASS**, exit 0, image produced |
| ESP32-C6 configure | `idf.py -DIDF_TARGET=esp32c6 -B /tmp/klc_c6 -DSDKCONFIG=... reconfigure` | **PASS**, exit 0, `-- KLC: partition table OK (7 partitions, ...)` |
| ESP32-C6 build | not run | **NOT RUN** - the C6 was only reconfigured, not built. Recorded as not verified. |

**Not run**: no S3 or C6 hardware check. No S3/C6 device is attached, so "the
S3/C6 profile builds" is the only claim, and only for S3.

### 7.4 Host test matrix (all 12 CI projects)

Run exactly as CI does, but into `/tmp` so the worktree stays clean:
`cmake -S tests/<project> -B /tmp/hq_audit_build/<project>` ->
`cmake --build ... --parallel` -> `ctest --test-dir ... --output-on-failure`.

| # | Project | Configure | Build | `ctest` |
| --- | --- | --- | --- | --- |
| 1 | `lamp_control` | PASS | PASS | **PASS**, 1/1 |
| 2 | `app_config` | PASS | PASS | **PASS**, 2/2 |
| 3 | `app_state` | PASS | PASS | **PASS**, 1/1 |
| 4 | `device_identity` | PASS | PASS | **PASS**, 1/1 |
| 5 | `lamp_fs` | PASS | PASS | **PASS**, 1/1 |
| 6 | `mqtt_cfg` | PASS | PASS | **PASS**, 2/2 (unit + TLS integration) |
| 7 | `network_manager` | PASS | PASS | **PASS**, 1/1 |
| 8 | `network_manager/concurrency` | PASS | PASS | **PASS**, 1/1 |
| 9 | `tb_application` | PASS | PASS | **PASS**, 1/1 |
| 10 | `wifi_provisioning_manager` | PASS | PASS | **PASS**, 2/2 |
| 11 | `ota_manager` | PASS | PASS | **PASS**, 1/1 |
| 12 | `factory_reset` | PASS | PASS | **PASS**, 1/1 |

15 CTest entries, 15 passed, 0 failed. This is the L0 baseline host result at
pin `bd8f26f`; it says nothing about the post-migration tree.

**Not run**: no host test for `components/tb_provisioning` exists (C-23); the
`tests/thingsboard/test_functional.py` suite was **not** run (it needs
`RUN_TB_FUNCTIONAL_TESTS=1` plus a `TB_API_KEY` and a reachable tenant, and is
opt-in by design); the on-target provisioning scripts
(`on_target_smoke_check.py`, `on_target_stale_check.py`) and
`tests/ota/on_target_ota_check.py` were **not** run.

### 7.5 Other checks

| Check | Command | Outcome |
| --- | --- | --- |
| Development PKI suite (the CI step) | `python3 server/scripts/test_pki.py` | **PASS**, `Ran 6 tests in 1.517s / OK` |
| Python syntax, all tracked Python | `python3 -m py_compile scripts/thingsboard/*.py tests/ota/on_target_ota_check.py tests/thingsboard/test_functional.py tests/wifi_provisioning_manager/on_target_{smoke,stale}_check.py server/scripts/*.py` | **PASS**, exit 0 |
| Shell syntax, all tracked shell | `bash -n` on `scripts/thingsboard/*.sh`, `server/scripts/*.sh`, `device/device_credentials.example.sh` | **PASS**, exit 0 for all 9 files |
| Kconfig load proof | inspect `build/kconfigs_projbuild.in` | `main/Kconfig.projbuild` is sourced; the **root** `Kconfig.projbuild` is absent (0 matches) |
| `version.txt` consumption | read `build/project_description.json` | `project_version == "0.1.1"`, i.e. `version.txt` is a live build input |
| Secret scan of tracked files | `git grep -nE '(BEGIN (RSA \|EC )?PRIVATE KEY\|sk-[A-Za-z0-9]{20,}\|password[[:space:]]*=[[:space:]]*"[^"]{8,}")'` | No hits after excluding documented placeholders (`replace-with-*`, `YOUR_*`) |
| Worktree cleanliness after all of the above | `git status --porcelain -uall` | **empty** (only this new, not-yet-added document differs) |
| Staging | `git diff --cached --name-only` | contains only `docs/CLEANUP_INVENTORY.md` |

### 7.6 Checks that were not run (explicitly)

* **OTA rollback HIL** (bootloader rollback after a failed gate; confirmation
  after `ONLINE`; survival across a reboot) - not run.
* **Provisioning on-target flows** (`on_target_smoke_check.py`,
  `on_target_stale_check.py`, the interactive portal join) - not run.
* **ThingsBoard PE claiming** (`claim_customer.sh`, `claim_handover.sh`) - not
  run; `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` already records that PE is
  **NOT PASSED** and that no PE licence is available in this environment.
* **`tests/thingsboard/test_functional.py`** - not run (opt-in, needs a live
  tenant and API key).
* **ESP32-C6 build**, and any S3/C6 **hardware** check - not run.
* **`server/` Compose stack** (ThingsBoard/PostgreSQL/Caddy) - not started or
  probed; `server/scripts/check_endpoints.py` was not run.
* **Migration validations** (L1-L7 acceptance) - out of scope; this is an audit.

Because of the above, this document does **not** claim that the firmware,
provisioning, OTA or hardware behaviour is verified end to end. It claims only
what section 7.1-7.5 shows.

### 7.7 Evidence re-verified during the TASK-402 decision review

These are the read-only checks the decision review actually ran. Every
correction in §10.4 is based on one of them; none is based on an assumption.

| Check | Command | Outcome |
| --- | --- | --- |
| Worktree clean at review start | `git status --porcelain -uall` | **empty** |
| Parent HEAD / branch position | `git rev-parse HEAD`, `git branch -vv` | `d600017`, `migration` 2 ahead of `origin/migration` |
| Submodule unchanged | `git -C platform/hq_platform rev-parse HEAD` | `bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f` - unchanged before and after |
| Gitlink unchanged | `git ls-tree HEAD platform/hq_platform` | `160000 commit bd8f26f...` |
| Census | `git ls-files \| wc -l`; per-directory counts | 190 entries / 189 files; root 16, `cmake` 1, `components` 44, `main` 3, `tests` 88, `scripts` 11, `server` 13, `docs` 6, `device` 1, `.github` 6 |
| Root Kconfig not sourced | `grep -n 'Kconfig.projbuild' build/kconfigs_projbuild.in` | 6 sources; only `.../hq_led_lamp/main/Kconfig.projbuild`. Root copy absent |
| Root Kconfig semantics | `grep -n 'ROOT_KCONFIG\|file(GLOB kconfig' /home/dima/projects/esp-idf/tools/cmake/kconfig.cmake` | `__ROOT_KCONFIG` = `${IDF_PATH}/Kconfig`; `Kconfig.projbuild` globbed **per component** only |
| Kconfig refs to the root file | `git grep -n 'Kconfig.projbuild'` | 6 hits, all naming `main/Kconfig.projbuild`; none names the root copy |
| Dangling production-plan refs | `git grep -n 'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN'` | **5** live sites: `SECURITY.md:17`, `scripts/thingsboard/README.md:4`, `server/README.md:348`, `server/PKI.md:354`, plus the intentional provenance note at `FIRMWARE_PRODUCTION_READINESS_PLAN.md:3` |
| Dangling `Server-side-api` refs | `git grep -n 'Server-side-api'` | **2** live sites: `scripts/thingsboard/README.md:6`, `scripts/thingsboard/thingsboard_client.py:6` |
| Ignore coverage | `git check-ignore -q tests/<project>/build/x.o` for all 12 projects | **8** unignored: `lamp_control`, `app_config`, `lamp_fs`, `ota_manager`, `factory_reset`, `device_identity`, `network_manager`, `network_manager/concurrency` |
| Tracked stubs not shadowed | `git check-ignore -q tests/app_config/config/hq_config.h`; `git ls-files \| grep 'config/hq_config.h'` | **not** ignored; 6 tracked stubs |
| Candidate ignore pattern | throwaway repo in `/tmp/gitignore_probe` with `/tests/**/build/` | matches all three probed projects including the nested one; does not match `tests/*/config/hq_config.h` |
| No tracked file under a test build dir | `git ls-files \| grep -E '^tests/.*/build/'` | no hits, so the pattern cannot shadow tracked content |
| Kconfig symbol counts | `grep -cE '^\s*config KLC_' main/Kconfig.projbuild`; grep of `CONFIG_KLC_LAMP_TYPE_{PWM,RGB}` | **31** symbols; PWM **0** refs; RGB **26** refs |
| Unity consumers | `grep -rn 'UNITY_DIR\|LAMP_CONTROL_UNITY_DIR\|lamp_control/unity' tests/*/CMakeLists.txt tests/*/*/CMakeLists.txt` | 6 use `UNITY_DIR`, 3 use `LAMP_CONTROL_UNITY_DIR`, 1 relative, 1 literal, `lamp_control` its own dir - 12 projects total |
| Unity directory contents | `ls tests/lamp_control/unity/` | `unity.c`, `unity.h`, `unity_internals.h`, `UNITY_LICENSE.txt` |
| Ignored entries | `git status --porcelain --ignored=matching -uall` | 17 entries; none is `caredentials/`, which does not exist on disk |
| `caredentials` consumers | `git grep -n 'caredentials'` | 10 hits across 6 tracked files: the rule is live and must stay |
| `scripts/` placeholders still empty | `ls -d scripts/manufacturing scripts/server` | both exist and hold only `.gitkeep` |
| Placeholder origin | `git log --diff-filter=A -- <each placeholder>` | all four added in `01ab9ac` ("Init project") |
| `tb_provisioning` test absence | `ls -d tests/tb_provisioning` | absent - `C-23` gap confirmed |
| Tooling gate can actually fail | read `configs/hq_led_lamp.yml` `test_commands` | **no** - the chain ends `... && stty sane && reset \|\| true`, so `\|\| true` applies to the whole chain and the command always exits 0 |
| Whitespace/conflict check | `git diff --check` | **PASS**, exit 0 |
| Follow-up task headings parse | `dev_automation.task_parser.parse_tasks` on the external file | **6** tasks, `TASK-403` … `TASK-408`, all incomplete, context block 5903 chars, `find_next_task` -> `TASK-403` |
| ESP32 clean (run in TASK-402) | `idf.py fullclean` | **PASS**, exit 0 |
| ESP32 build (run in TASK-402) | `idf.py build` | **PASS**, exit 0. `-- KLC: partition table OK (7 partitions, LittleFS storage 393216 bytes, flash 4 MB).`; `kitchen_led_controller.bin` 0x1182f0 bytes, 37% free - identical to the TASK-401 size in §7.1, which is expected because TASK-402 changed only this Markdown file |
| `CONFIG_KLC_*` in build output | `grep -c '#define CONFIG_KLC_' build/config/sdkconfig.h` | **26** - unchanged |
| Worktree after the build | `git status --porcelain -uall` | only `M docs/CLEANUP_INVENTORY.md`; the build wrote nothing tracked |

**Not re-run in TASK-402**, deliberately: `idf.py build` for `esp32s3`/
`esp32c6`, `idf.py flash`, the monitor/backtrace check, the 12-project host
matrix, `python3 server/scripts/test_pki.py`, every on-target script, the
`server/` Compose stack, and every hardware, OTA, provisioning and claiming
check. None of them is claimed as re-verified. The one build that **was** run
proves only that the `esp32` project still configures and compiles; it says
nothing about behaviour, because no product file changed.

**The automation gate for this task is audit-only.** The configured build gate
is `git diff --check` plus the commands recorded above; it is deliberately
limited to audit documents and must **not** be read as certifying a cleanup, a
firmware build or a deployment. Real build and test gates (the ESP build, the
12-project host matrix, the on-target checks) have to be restored in the
automation configuration before any L0B cleanup or migration task runs. Note
that the configured `test_commands` cannot fail at all (see the table above),
so "the gate passed" currently means only "the commands ran".

---

## 8. Overlap with the target platform (reviewed, not changed)

`platform/hq_platform` was read as evidence only. The target revision `0726ba9`
is present in the object store but was never checked out, so nothing below
changed the submodule, the gitlink or any product file.

| Product file | Platform counterpart at `0726ba9` | Overlap assessment |
| --- | --- | --- |
| `components/app_state/*` | `src/core/hq_app_services/hq_app_state.{c,h}` | **Facade, not a duplicate.** `app_state.c` is 130 lines that map product types onto `hq_app_state_*` and forward every call; `include/app_state.h` is 123 lines of aliases. It adds the product's `APP_STATE_*`/`APP_EVENT_*` names and the fail-off callback. KEEP; only the `APP_OWNER_*` alias changes (L3). |
| `components/device_identity/*` | `src/core/hq_app_services/hq_device_info.{c,h}` | **Different documents.** `device_identity` reads `/config/identity.json` (client id + ThingsBoard access token); `hq_device_info` reads the schema-2 device document with `integration_id`. The product does not call `hq_device_info_*` at all (`grep -rn 'hq_device_info' main components tests` -> no hits), so there is no duplicated parser to merge today. KEEP. |
| `components/app_config/*` | `src/core/hq_app_services/hq_json_doc.{c,h}` | **Shared codec, distinct schema.** `app_config` is the product's own versioned document service (1755 lines, two documents, atomic replace, migration hooks) built on `hq_json_doc`. The platform has no equivalent product-document service. KEEP; the schema-2 member rename (C-13) aligns the *data* with `hq_device_info`, not the code. |
| `components/factory_reset/*` | `src/io/hq_input/hq_factory_reset.c`, `hq_button.c` | **Thin wrapper.** The product component registers callbacks and policy; the platform owns the button/GPIO mechanics. KEEP (protected recovery). |
| `components/lamp_fs/*` | `src/core/hq_storage/*` | **Bootstrap on top of the platform service.** `lamp_fs.c` is 107 lines: mount plus three `osal_mkdir` calls. The platform owns mount/format. KEEP. |
| `components/lamp_control/*` | `src/hal/hq_hal/*` (`hal_pwm.h`) | **Product policy over the HAL contract.** 610 lines of brightness/polarity/fail-off policy; the platform has no lamp policy. KEEP. |
| `components/network_manager/*` | `src/connectivity/hq_net/*` | **Narrowing adapter.** The product contract is `network_callbacks_t` + a connected gate; the platform owns the backend-driven service. KEEP; the config struct changes in L3. |
| `components/mqtt_cfg/*` | `src/connectivity/hq_mqtt/*` (`mqtt_app.h`, `mqtt_config.h`) | **Product document + policy.** `mqtt_cfg` validates `/config/mqtt.json` and drives the platform transport; the platform owns the transport. KEEP. |
| `components/tb_application/*` | `src/integrations/hq_thingsboard/*` (`tb_attributes`, `tb_state_sync`, `tb_rpc`, `tb_telemetry`) | **Product desired-state policy.** The platform supplies primitives; the "shared attributes are authoritative, apply only complete states, fail off otherwise" policy is the product's. `hq_integration.h` is the only possible consolidation and it lacks a sync API -> DEFER (C-22). |
| `components/tb_provisioning/*` | `src/integrations/hq_thingsboard/tb_provision.h`, `tb_enrollment.h` | **Product wrapper with its own document.** `tb_provisioning` owns `/config/provisioning.json` (schema 1, `device_name` + provision key/secret) and commits the returned credentials to `/config/identity.json`; the platform owns the request/callback. KEEP; DEFER on test coverage (C-23). |
| `components/ota_manager/*` | `src/integrations/hq_thingsboard/tb_ota_manager.h`, `tb_firmware_update.h`, and `osal_ota.h` | **Split ownership is the defect.** The product supervises the ThingsBoard download/apply lifecycle but also confirms the boot image, which the target gives to `osal_ota`. KEEP the component, move the confirmation in L5 (C-21). |
| `components/wifi_provisioning_manager/*` | `src/connectivity/hq_wifi_provisioning/*` (`wifi_provisioning.h`, `wifi_provisioning_controller.h`, `wifi_http_provisioning.h`) | **Status/event facade.** 190 lines preserving the product's status/state/event enums while the platform owns controller callbacks and portal lifecycle. KEEP (protected provisioning). |
| `scripts/thingsboard/*` | `platform/hq_platform/scripts/thingboard_*.sh`, `scripts/validate_wifi_provisioning_races.sh` | **Different layers.** The platform scripts run *platform* integration tests against a broker; the product scripts create a real device, build the LittleFS image, deploy OTA and perform claiming. No functional duplication; KEEP both. |
| `tests/tb_application` (mock) | `platform/hq_platform/tests/thingsboard/mqtt_app_mock.c` | **One deliberate cross-repository reuse** (C-31); survives the migration because the platform test tree keeps the file. |
| `tests/mqtt_cfg/mqtt_app_mock.*` | same platform mock | **Not a duplicate**: 279 vs 598 lines, different declared surface, transport-free by design (C-30). |
| `tests/lamp_control/unity/` | `platform/hq_platform/tests/unity/` | **Two independent vendored copies**, deliberately: the host projects do not run the platform configure step and must stay self-contained. KEEP (C-29). |
| `server/*` | `platform/hq_platform/docker/thingboard/` | **Different purpose.** The product `server/` is the LAN development stack with its own PKI procedure; the platform directory is a platform test fixture. KEEP both; no merge proposed. |

**Pin and README mismatch (context only)**: the gitlink and the checked-out
submodule are `bd8f26f`, the README says `e2a6d1b`, and the plan targets
`0726ba9`. All three commits exist. This audit records the mismatch (C-07) and
**changes neither the pin nor the README**, as required; the reconciliation is
L1 work.

---

## 9. What this document does not do

* It does not delete, rewrite, reformat or move any product file. The only new
  file is this document.
* It does not change the `platform/hq_platform` gitlink or checkout, and it does
  not bump the pin to `0726ba9`.
* It does not edit `README.md`, `sdkconfig*`, `CMakeLists.txt` or any other
  tracked file, even where section 3 recommends a change; those changes belong
  to L0B or a later stage and need their own task and validation.
* It does not claim that firmware, provisioning, OTA, claiming or hardware
  behaviour was verified beyond what section 7 reports.
* It does not create cleanup tasks. `TASK-402` owns the follow-up task file,
  and that file is **outside this repository** (see §10). It does not implement
  any cleanup, does not delete a product file and does not generate migration
  tasks.

---

## 10. Follow-up: pre-migration cleanup tasks (TASK-402 output)

**The follow-up file is external to this repository.**

```
/home/dima/projects/hq_workspace/tasks/hq_led_lamp-cleanup-tasks.md
```

It is **not** tracked by `hq_led_lamp`, it is **not** in this commit, it is
**not** in any `hq_led_lamp` diff, and no `tasks/` directory was created inside
`hq_led_lamp`. It must be reviewed separately, by its absolute path, by an
operator - a reviewer looking only at the repository diff will not see it.
This section exists so the repository itself records that the file exists and
which task IDs it proposes.

### 10.1 Proposed task IDs and the candidates they cover

| Task | Covers | Paths touched | Depends on |
| --- | --- | --- | --- |
| `TASK-403` | `C-02` | delete `Kconfig.projbuild` | - |
| `TASK-404` | `C-25`, `C-35` | delete `components/.gitkeep`, `tests/.gitkeep` | - |
| `TASK-405` | `C-08`, `C-36` | `SECURITY.md`, `scripts/thingsboard/README.md` | - |
| `TASK-406` | `C-55`, `C-56` | `scripts/thingsboard/thingsboard_client.py`, `server/README.md`, `server/PKI.md` | `TASK-405` |
| `TASK-407` | `C-11` | `.gitignore` (lines 4-7 only; line 52 untouched) | after `TASK-403`, `TASK-404` |
| `TASK-408` | `C-07` (descriptive half only) | `README.md` (lines 53-57, 103, 106, 118-120 only; the pin line is untouched) | `TASK-403`, `TASK-404` |

Six small tasks, one concern each. **No task modifies
`platform/hq_platform`**; the external file states this as a hard rule and each
task repeats it in its acceptance criteria. **No task deletes a product source
file** - the only removals are `Kconfig.projbuild` (proved inert, `C-02`) and
two empty `.gitkeep` placeholders (`C-25`, `C-35`).

### 10.2 What stays deferred and therefore has no task

`C-43`/`C-44` (manufacturing/server placeholders - owner decision, §5.1),
`C-05` (S3/C6 board profile - hardware owner, §5.2), `C-28`
(`KLC_LED_PWM_RESOLUTION_BITS` - §5.3), `C-48` (`docs/PRODUCTION_SECURITY.md`
ownership - §5.4), `C-50` (`docs/AI_ARCHITECT_PROMPT_...` keep/remove - §5.5),
`C-53` (agent definitions - §5.6), `C-52` (CI hardening - §5.7), `C-29` (Unity
relocation - L2), `C-54` (skill path claims - L2, deliberately not written
against the current pin), `C-31` (`tb_application` mock dependency - L2), and
`C-22`/`C-23` (platform contract and test coverage). Each keeps its owner, open
question and required validation in §5. **None of them is a `TASK-40x`.**

### 10.3 Operator prerequisites recorded in the external file

The external file states, before its first task, that an operator must:

1. review the file itself (it is outside every repository diff);
2. point `tasks_file` in `configs/hq_led_lamp.yml` at its absolute path
   (`/home/dima/projects/hq_workspace/tasks/hq_led_lamp-cleanup-tasks.md`)
   instead of the audit plan, keeping the audit plan for traceability;
3. configure real build and test commands for the chosen baseline, because the
   audit-only config is **not** sufficient for cleanup - in particular the
   configured `test_commands` entry ends with `... && stty sane && reset || true`,
   so the `|| true` swallows every earlier failure and the gate can never fail;
4. start from a clean worktree and re-confirm the submodule revision
   (`bd8f26f`) before and after each task;
5. record any unavailable hardware, OTA, provisioning or claiming check as not
   run rather than passed.

### 10.4 TASK-402 review log - what changed in this document

This section records exactly what the decision review altered, so a reader can
see that every change is a correction of evidence, not a change of mind without
cause.

| Item | TASK-401 said | TASK-402 correction |
| --- | --- | --- |
| §1.1 revisions | HEAD `5227740`, 1 commit ahead | Added the TASK-402 HEAD (`d600017`) and the 2-commits-ahead state; the audit values are kept as historical |
| §1.2 ignored paths | 17 entries listed | Confirmed 17; clarified that `caredentials/` is **not** among them because it does not exist, although its ignore rule is live (`C-57`) |
| §1.3 census | 189 entries / 188 files | 190 entries / 189 files - the inventory itself is the 189th file; `docs/` is 6, not 5 |
| `C-02` references | grep "returns only `main/` references" | The grep is not clean: 6 hits, all naming `main/Kconfig.projbuild`. Evidence restated as the generated Kconfig tree |
| `C-02` evidence | "per component" glob | Added the `__ROOT_KCONFIG = ${IDF_PATH}/Kconfig` line that makes the argument airtight |
| `C-25`/`C-35`/`C-43`/`C-44` | REMOVE all four **and** DEFER on intent | Split: `C-25`/`C-35` **REMOVE now**; `C-43`/`C-44` **DEFER**, kept in place. The original classification was self-contradictory |
| `C-08` validation | repository-wide grep returns nothing | Unsatisfiable - `FIRMWARE_PRODUCTION_READINESS_PLAN.md:3` cites the same name deliberately. Scoped to the five live sites; `TASK-401` also missed **three** of them |
| `C-36` validation | `Server-side-api` grep returns nothing | Only satisfiable if `thingsboard_client.py:6` is fixed too; recorded as `C-55` |
| `C-07` | "both targets configure and build" | Only **S3** builds; C6 is configure-only (§7.3). Targets table wording constrained accordingly |
| `C-11` evidence | 6 of 12 projects unignored | **8** of 12 - `network_manager` and `network_manager/concurrency` were omitted. Pattern verified in a throwaway repo, with a guard against shadowing `tests/*/config/hq_config.h` |
| `C-28` evidence | RGB alternative has 29 hits | **26** hits; the PWM symbol has **0**, which is unchanged |
| `C-29` evidence | "eleven projects set `UNITY_DIR`" | Only six use `UNITY_DIR`; three use `LAMP_CONTROL_UNITY_DIR`, one a relative path, one a literal; all twelve consume the directory. Move count is 12 CMake files, not 11 |
| `C-55`, `C-56`, `C-57` | absent | Added: two dangling-reference sites TASK-401 missed and the secrets-ignore rule it conflated with test-build ignores |
| §6 | 5 columns | Added a `Task` column mapping each candidate to its `TASK-40x`, or `-` |
| §10 | "TASK-402 owns the follow-up task file" | Names the external file by absolute path, lists the task IDs and records that it is outside the repository and outside the commit |

No decision was reversed without new evidence. The only classification changes
are the `C-43`/`C-44` split (from an inconsistent REMOVE+DEFER to a plain
DEFER) and the three added candidates.

### 10.5 What this task did not do

* It did not implement any cleanup: no file was deleted or edited except this
  inventory.
* It did not change, bump or inspect the `platform/hq_platform` submodule
  beyond read-only evidence; `git -C platform/hq_platform rev-parse HEAD` is
  still `bd8f26f5e4206aedf2f6c43fd26edd72a59fec8f` and the gitlink is unchanged.
* It did not generate migration tasks. `TASK-403` … `TASK-408` are L0B
  cleanup only; L1-L7 remain the migration plan's own work.
* It did not re-run the 12-project host matrix, the flash/monitor check, the
  S3/C6 builds or any hardware, OTA, provisioning or claiming check. Section
  7.1-7.6 is the TASK-401 record and is not re-certified here; the one
  `esp32` `fullclean && build` that TASK-402 did run is recorded in §7.7. The
  gate for this task is audit-document-only.

## 11. L7 outcome — every deferred item revisited (TASK-416)

The migration removed the reason most deferrals existed: the platform layout
and API are now the target ones, the CI job builds the product profile, and
the sources that referenced the old paths are gone.  Every `DEFER` of §5 and
§10.2 was therefore revisited by reading its current users again — never by
assuming the migration made it disposable.  Nothing below was deleted, merged
or silently resolved; a `DEFER` that stays deferred names its owner and the
evidence that would settle it.

### 11.1 Closed in L7

| ID | Was | L7 outcome and evidence |
| --- | --- | --- |
| `C-52` | CI workflow hardening, DEFER to L7 | **Closed.** `.github/workflows/build.yml` now (a) builds the product profile from `defconfig/kitchen_led_controller.defconfig` with `idf.py fullclean && idf.py build` after `pip install kconfiglib`, so a defconfig or submodule-pointer change is built by this repository's CI (the platform `scripts/check_profiles.sh` never sees a defconfig that lives here); (b) installs `kconfiglib` in the host job as well, which the platform configure step requires if any host project starts invoking it; (c) keeps the 12-project list and the broker regression; (d) runs `scripts/ci/check_migration_gates.py`, a new source-level gate over the §6 checklist (README pin vs gitlink, retired schema/API/path symbols, rollback symbol in all three defaults files, the single OSAL confirmation owner, the CI project list vs the tree, the product profile closure and this workflow's own contract); (e) runs `python3 server/scripts/test_pki.py`. The workflow was checked statically (the new gates run locally: `== 0 failure(s)`); a green CI run is not claimed because this environment has no GitHub runner. Still out of CI scope, unchanged by this task: the `server/` Compose stack, the on-target scripts and `tests/thingsboard` (opt-in by design), and an S3/C6 or negative-defconfig job (they need ESP-IDF images; the negative case is covered by the platform gate and re-verified locally, §6 item 9 of the migration plan) |
| `C-53` | `.github/agents/*.agent.md`, DEFER (KEEP as files) | **Closed.** Both files are kept and now state the target layout: no edits inside `platform/hq_platform`, enable a component through the defconfig, no second OTA boot-confirmation owner, the two Kconfig systems, `idf.py fullclean` with `kconfiglib`, and the `tests/*/config/hq_config.h` stubs mirroring the profile. The files still make no path claims that break after the migration |
| `C-07` | `README.md` (pin half was L1) | **Closed.** The pin was fixed in L1; L7 rewrote the header (RGB/PWM variant), added the two-Kconfig-systems section the plan's §7 risk table asks for, the layered platform tree, the structure block (now incl. `defconfig/` and `scripts/ci/`), and the per-target evidence table with the C6 build defect and the "not a production-readiness claim" warning |
| `C-10` | `FIRMWARE_PRODUCTION_READINESS_PLAN.md` text pass | **Closed.** §0.4 now runs the CI-shaped host matrix, the platform suite with an absolute `HQ_DEFCONFIG` (the path documented before was relative and fails from the platform root), the migration gates and the PKI tests; stage 8 points at `docs/PRODUCTION_SECURITY.md` and says explicitly that nothing in it was executed and that no image here is production-ready; the known-failure note now records what was actually observed |
| `C-47` | `docs/THINGSBOARD_USER_MANUAL.md` text pass | **Closed.** The expected transition is `sync --sync-complete(integration)--> online` (L3 renamed the owner), and the historical quoting still carries the old `thingsboard` owner name with a note saying why |
| `C-54` | `.github/skills/thingsboard-feature-implementation/` path claims | **Closed.** The skill and its module map name the target integration paths, the `hq_integration` contract and the product-side glue, and add the migration rules plus `scripts/ci/check_migration_gates.py` as the validation step |
| `C-29` | `tests/lamp_control/unity/` shared vendored Unity, DEFER to L2 | **Reviewed in L2, deliberately not moved.** L2 rewrote every test `CMakeLists.txt`; moving the directory would have been a 12-file rename with no behavioural gain and would have touched the same files twice. It stays where it is, referenced by all 12 projects; the only cost is that the path is misleading, which each project's header comment now makes explicit. Reopening it is a cosmetic change with no owner for it, so it is **closed as won't-fix** rather than deferred |
| `C-31` | `tests/tb_application` dependency on the platform test tree, REFACTOR (narrow) in L2 | **Closed in L2** by narrowing it to `platform/hq_platform/tests/thingsboard/mqtt_app_mock.{c,h}` (kept path) plus the platform sources the test compiles; L6 added two more binaries to the same project without widening the dependency |

### 11.2 Still deferred — owner, reason, required validation

| ID | Item | Owner | Why it stays deferred after L7 | What would close it |
| --- | --- | --- | --- | --- |
| `C-43`/`C-44` | `scripts/manufacturing/.gitkeep`, `scripts/server/.gitkeep` (both 0 bytes) | product maintainer (`@szevczenko`) | The migration changed nothing about whether a manufacturing/server helper line is still planned; `README.md` still describes them as empty placeholders, so the structure block promises nothing that does not exist. Deleting them would silently resolve a product decision | Maintainer confirms no tooling is pending; delete both and the README lines in one change |
| `C-05` | `sdkconfig.defaults.esp32{s3,c6}` lamp type / pins | hardware owner (`@szevczenko`), schematic as source of truth | Needs a hardware decision, not a code change. Both targets still inherit `CONFIG_KLC_LAMP_TYPE_RGB`; the S3 builds and the C6 does not (platform `mongoose.h` → `soc/rtc_cntl_reg.h`, §6.1.7 — unchanged at the new pin) | Real pins known → set the lamp type/pins, re-run configure+build for that target and verify the lamp output on the board |
| `C-23` | `components/tb_provisioning` has no host test project | migration implementer / product maintainer | Adding a project is net-new work, not cleanup; the component is still live (`main/app_main.c` calls `tb_provisioning_load()`/`_enroll()`), and its only coverage remains the on-target provisioning flow | A decided test plan plus a new `tests/tb_provisioning` entry in the CI list that configures, builds and passes |
| `C-28` | `KLC_LED_PWM_RESOLUTION_BITS` is a no-op knob | product maintainer + platform HAL owner | Changing it alters a user-visible Kconfig contract, and the fixed 13-bit choice lives in the submodule (out of scope for every task here) | A platform-side configurable resolution (or a documented clamp) plus a `lamp_control` duty-mapping check |
| `C-48` | `docs/PRODUCTION_SECURITY.md` ownership | security owner (`@szevczenko`) | Security content: L7 only added inbound links (`SECURITY.md`, the readiness plan, `server/README.md`, `server/PKI.md`, `README.md`), which removes the "no inbound reference" evidence without merging or deleting anything. Whether it is the canonical procedure or a duplicate of readiness stage 8 is still an ownership call | The owner states which document is canonical; the other one is reduced to a pointer, with no security guidance lost |
| `C-50` | `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md` | product maintainer + claiming feature owner | It is the origin document of the claiming work; the path fix is done (L2), but whether a historical prompt stays in the product repository is a product decision, and the file is protected as claiming documentation | Every requirement it states is traceable to `THINGSBOARD_CLAIMING_E2E_TEST.md`/the user manual, and the owner agrees to move or delete it |

### 11.3 Re-checked and kept, no action due

`C-02` (root `Kconfig.projbuild`), `C-25` and `C-35` (the two empty `.gitkeep`
files) were removed by L0B (`TASK-403`/`TASK-404`); `C-08`, `C-36`, `C-55` and
`C-56` were the L0B documentation fixes (`TASK-405`/`TASK-406`); `C-11` was the
L0B `.gitignore` coverage fix (`TASK-407`).  `C-01`, `C-04`, `C-12`, `C-13`,
`C-14`, `C-19`-`C-21`, `C-27`, `C-39` were the migration's own work and are
done in L1-L5.  `C-03` (`partitions.csv`), `C-06` (`version.txt`), `C-09`
(`TESTING.md`), `C-15`-`C-18`, `C-24`, `C-26`, `C-30`, `C-32`-`C-34`, `C-37`,
`C-38`, `C-40`-`C-42`, `C-45`, `C-46`, `C-49`, `C-51`, `C-57` stay `KEEP`:
each is a live build input, a protected provisioning/OTA/recovery/security/
claiming path, an external entry point or an ignore rule for a real secrets
path.  L7 verified their references still resolve at the new pin (`grep` for
the old paths finds nothing outside this inventory and the migration plan,
§6 items 1-2 of the migration plan).

### 11.4 What this section is not

It is not a re-run of §7 or §6.1: those remain the TASK-401/TASK-402/TASK-409
records at the old pin.  The post-migration evidence is in
`docs/MIGRATION_PLAN.md` §6 and in the per-stage commit messages; this section
records only the **cleanup outcomes** of the items those stages unblocked.
No check that needs hardware, a broker, a tenant or a runner was upgraded from
"not run" to "passed" here: the L7 evidence that needed the attached board is
the L5 HIL rerun recorded in the migration plan's §6.

---

## 12. Home Assistant migration closeout — cleanup outcomes (TASK-516)

This section records what the Home Assistant migration changed about the cleanup
inventory, what it deliberately left deferred, and which checks produced the
evidence.  It adds no new candidate and closes no deferral by assertion: every
row below points at the record that owns the evidence.  **Nothing here is a
production-readiness claim** — no Secure Boot, flash-encryption or manufacturing
step has been executed (`docs/PRODUCTION_SECURITY.md`,
`FIRMWARE_PRODUCTION_READINESS_PLAN.md` stage 8 are documentation only).

### 12.1 Items the migration closed or reclassified

| ID | Was (L7 outcome) | After the HA migration | Evidence |
| --- | --- | --- | --- |
| `C-07` | **Closed** at L7 for the pin, the header, the two-Kconfig section, the structure block and the targets table | **Re-opened and closed again by TASK-516** for the two-profile half: `README.md` now documents both profiles (defconfig/`HQ_PROFILE` mapping, the `mqtts://home-assistance.local:8884` broker document, the D6 serial provisioning channel, the native dimmable light control surface, the last-will and clean-`offline` availability behaviour, the D5/D8 fail-off rules) and lists the Home Assistant HIL stages with their run/not-run status. The structure block now names 13 components with their profile membership and the real `scripts/manufacturing/` content | `README.md` §"Home Assistant profile", §"Verification", §"Targets"; `docs/HA_MIGRATION_PLAN.md` §10.3 |
| `C-22` | `DEFER` (L6): `tb_application` and the optional `hq_integration` contract | **Unchanged for the ThingsBoard profile, decided for the HA one.** The HA profile adopts the contract platform-side (the integration owns the session) and the product implements it through `components/ha_application`; `tb_application` keeps its direct glue (L6 decision stands). This is not a cleanup of `C-22`; it is the counterpart the L6 decision implicitly predicted. **D1 closed as retain** (§13) keeps this row exactly as it is: both profiles stay | `components/tb_application/README.md` (L6 section and "Profile status"), `components/ha_application/README.md` |
| `C-28`, `C-30`, `C-31`, `C-29` | kept / reviewed at L7 | **Unchanged.** The HA profile reuses the same `mqtt_cfg`, the same shared Unity tree and the same platform mocks; `tests/ha_application` follows the `tests/tb_application` harness pattern without widening the platform test-tree dependency | `tests/ha_application/CMakeLists.txt` header comment |
| `C-43` | `DEFER`: `scripts/manufacturing/.gitkeep` is an empty placeholder, no tooling exists there | **Partially resolved, still not deletable by this inventory.** TASK-508/TASK-509 added real tooling (`provision_ha_device.py`, `generate_ha_payload.py`, `README.md`) beside the placeholder, so the "no manufacturing tooling exists" half of the deferral is now false — but deleting the placeholder is still the product owner's decision and this task changes documentation only | `README.md` structure block; `scripts/manufacturing/README.md`; §5.1 |
| `C-44` | `DEFER`: `scripts/server/.gitkeep` | **Unchanged.** Still an empty placeholder; the real server scripts live in `server/scripts/` | §5.1 |

### 12.2 Still deferred — owner, reason, required validation

Every item keeps the owner and the open question it had; the migration narrowed
some of them and made none of them disposable.

| ID | Item | Owner | Why it stays deferred after the HA migration | What would close it |
| --- | --- | --- | --- | --- |
| — | **D1** — keep both profiles or remove the ThingsBoard glue (`tb_application`, `tb_provisioning`, the ThingsBoard session, `scripts/thingsboard/` consumers) | product owner | **closed by TASK-517 as retain** — see §13. Kept in this table as history: what remains open is **§8.4** (the profile's tracked-default connect defect) and `C-50`, both with their own owners | *Closed*: the approved D1 action, recorded with date and approver in `docs/HA_MIGRATION_PLAN.md` §5.1/§11 and §13 below |
| — | **R7 / platform task** — retained `state`, discovery **and `online` availability** | platform (never this submodule) | `mqtt_app_post_data()` cannot express retain, so only the broker will is retained. Confirmed on the wire twice (§7.1a and §7.3a.6) | A platform retain path plus a broker assertion that a fresh subscriber receives state, discovery and `online` |
| — | **D3 = (c)** — OTA under the HA profile | product owner | the HA image has no download/apply path; firmware changes are a documented manual serial flash. Moving to option (a) needs a platform `hq_ota_http` trigger | A platform OTA trigger for the HA profile and a re-run of the rollback drill |
| `C-05` | `sdkconfig.defaults.esp32{s3,c6}` lamp type / pins | hardware owner | still a hardware decision; both targets inherit the base RGB selection and the C6 does not build (`mongoose.h` → `soc/rtc_cntl_reg.h`, unchanged at this pin) | Real pins known → set the lamp type/pins, re-run configure+build for that target and verify the output |
| `C-23` | `components/tb_provisioning` has no host test project | migration implementer / product maintainer | unchanged by the HA work; the component is still ThingsBoard-profile-only and its only coverage remains the on-target provisioning flow | A decided test plan plus a `tests/tb_provisioning` entry in the CI matrix |
| `C-28` | `KLC_LED_PWM_RESOLUTION_BITS` is a no-op knob | product maintainer + platform HAL owner | unchanged; the fixed 13-bit choice lives in the submodule | A platform-side configurable resolution plus a `lamp_control` duty-mapping check |
| `C-43`/`C-44` | the two `scripts/*/.gitkeep` placeholders | product maintainer (`@szevczenko`) | `C-43`'s premise partly fell (real manufacturing tooling exists now) but the delete decision is still the owner's; `C-44` is unchanged | Maintainer confirms no further tooling is pending; delete the placeholder(s) and the matching README lines in one change |
| `C-48` | `docs/PRODUCTION_SECURITY.md` ownership | security owner (`@szevczenko`) | unchanged; whether it is canonical or a duplicate of readiness stage 8 is still an ownership call. The HA profile adds no new security document and reuses the same verified-TLS gate | The owner states which document is canonical |
| `C-50` | `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md` | product maintainer + claiming owner | unchanged; claiming is a ThingsBoard feature and the ThingsBoard profile is **retained** (D1 closed, §13), so the document's subject is still part of the product | Every requirement traceable to the claiming documents, owner agrees to move or delete |
| `C-53` | `.github/agents/*.agent.md` | product maintainer | unchanged; the agent definitions still describe the two-Kconfig/two-profile layout (checked by gate 7 of `check_migration_gates.py` in the sense that the workflow holds no divergent copy) | A review of the agent text against the delivered profiles |
| `C-52` | CI workflow hardening | product maintainer | unchanged; the workflow now calls `scripts/ci/profile_builds.sh` (both profiles) and `scripts/ci/host_matrix.sh`, and a green run on a real runner is still not claimed | A green GitHub Actions run on a real runner |
| `C-27` | `main/CMakeLists.txt` `REQUIRES` | migration implementer | **narrowed**: the file now selects the session per profile and the HA branch requires `hq_homeassistant ha_application`, so a ThingsBoard component is never requested by the HA image. The remaining item (whether the per-profile branch belongs in `main/`) stays as it was | A decide-and-record on the per-profile CMake split, or leave it as the accepted shape |

### 12.3 Checks that produced the evidence for this section

Status is exactly what was run; nothing is upgraded from "not run" to "passed".

| Check | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — 14 projects, 26 CTest tests, 0 failures; 1 test *not run* (`tests/ha_application:ha_broker_integration_tests`, no mTLS broker in this shape) |
| `bash scripts/ci/profile_builds.sh` | **run, pass** — `2 built, 0 failure(s)`: thingsboard 1151920 B, homeassistant 1118992 B |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)` |
| The full HIL matrix TASK-512–TASK-515 | **run by the operator on the target on 2026-12-12**, recorded in `docs/HA_MIGRATION_PLAN.md` §7.1a–§7.4a and summarised in §10.1. **Not run by this task**: it needs the board, the broker and the operator material, and this task changes documentation only |
| Criteria 514.4 (clean-deinit `offline`) and 514.8 (held factory-reset blink) | **not run** — unreachable without a product change and without physical button access, respectively (§7.3a.3, §7.3a.8) |
| ThingsBoard-profile connect at the tracked defaults | **run, fails on this board** (§8.4) — recorded by TASK-515, not fixed, not adopted |
| Secure Boot / flash encryption / manufacturing fixture | **not run** — documentation only (`docs/PRODUCTION_SECURITY.md`) |
| A green GitHub Actions run | **not run** — no runner in this environment; the workflow is static-checked and every command it runs was executed locally (§7.8.1) |

### 12.4 What this section is not

It is not a re-audit of §1–§11 and it does not re-classify anything those
sections decided.  It records only the cleanup consequences of the Home
Assistant migration: which items the delivered documentation closes, which keep
their deferral (with the owner and the open question), and which checks produced
the evidence quoted here.  The production-readiness posture of the repository is
unchanged: no image produced by this tree is production-ready.

## 13. ThingsBoard disposition — D1 closed as retain (TASK-517)

This section records the executed D1 disposition.  D1 was the last item the
migration left to a product decision: keep the ThingsBoard glue as a second
compile-time profile, or remove it after the HA HIL was accepted.  It is
**closed as retain**, and **no product file is deleted** by this task.

### 13.1 The decision

| Field | Value |
| --- | --- |
| Decision | **retain both profiles** — `tb_application`, `tb_provisioning`, the ThingsBoard session module, `tests/tb_application` and `scripts/thingsboard/` all stay in the tree |
| Date | **2026-12-12** |
| Approver | **project owner / product owner** — the role the task list names as D1's owner and the only party that can override an adopted default. `CODEOWNERS` records that owner as `@szevczenko`. The action executed is the standing adopted default of `docs/HA_MIGRATION_PLAN.md` §5.1 ("keep both profiles"); no override was recorded before TASK-517, and no separate sign-off exists for the removal branch |
| Executed by | TASK-517 |
| Record | `docs/HA_MIGRATION_PLAN.md` §5.1 (decision) and §11 (disposition, kept paths, why the remove branch was not taken, checks run); this section |
| Premise satisfied | the HA HIL stages D1 gated on are accepted (§12.3; `docs/HA_MIGRATION_PLAN.md` §10.1: TASK-512 pass, TASK-513 pass after a product fix, TASK-514 pass after a product fix, TASK-515 pass with a recorded deviation) |

### 13.2 Why retain is the supported outcome — and what it does not claim

Retention is supported by the decision record, not by an assumption about the
profile's runtime behaviour:

* the adopted D1 default was "keep both profiles until HIL passes, then decide",
  no owner override reached the task list or the plan before TASK-517, and the
  HIL precondition is met — so the adopted default is the approved action;
* every retained path has a live user in the retained profile
  (`docs/HA_MIGRATION_PLAN.md` §11.2 pins each one), so no removal would have
  satisfied the cleanup rule's "users" and "replacement" conditions without a
  replacement being named first;
* one item the remove branch lists, `tb_ota_manager`, is **platform-side**
  (`hq_thingsboard` in the pinned submodule, `platform/hq_platform`), not a
  product component this repository may delete; the HA profile already excludes
  it by not selecting `CONFIG_HQ_INTEGRATION_THINGSBOARD`
  (`scripts/ci/check_migration_gates.py` gate 8).

**It does not claim the profile works as shipped.** The ThingsBoard profile does
not reach ThingsBoard on this board at the tracked `sdkconfig.defaults`
(`docs/HA_MIGRATION_PLAN.md` §8.4, a pre-existing buffer-headroom defect proven
by a one-symbol A/B).  Retention neither fixes nor hides it: the defect keeps
its own owner and its own task, and it is the reason a future removal could not
be justified by "the profile was fine anyway".

### 13.3 Effect on the inventory rows

| Row | Effect |
| --- | --- |
| **D1** (§12.2) | **closed** as retain; the row is kept as history. The open remainder is §8.4, which is a different item |
| `C-22` — `tb_application` / `hq_integration` contract | **unchanged**: L6's "keep the direct glue" decision stands for the retained profile; the HA counterpart is `ha_application` |
| `C-23` — `tb_provisioning` has no host test project | **unchanged and still live**: the component is retained, so the coverage gap is retained with it |
| `C-31` — `tests/tb_application` dependency on the platform test tree | **unchanged**: the project stays in the matrix exactly as it was; nothing is dropped, so the narrowing done in L2 is untouched |
| `C-50` — the ThingsBoard claiming prompt document | **unchanged**: its subject is still part of the retained product; the keep/remove call stays with its owner |
| `C-43`/`C-44`, `C-48`, `C-52`, `C-53`, `C-27`, `C-05`, `C-28` | **unchanged** — this task deletes nothing and adds no candidate |
| §12.2 **D3**, **R7/§8.2**, **R8/D6**, **§8.4**, production readiness | **unchanged** — no OTA, provisioning, recovery, availability or security item is closed by a disposition about which profiles ship |

### 13.4 Evidence the retained state is the verified state

The retain state is recorded as consistent because this working tree was checked
in exactly that state (no `|| true`, no hardware step, no masking):

| Check | Result |
| --- | --- |
| `bash scripts/ci/host_matrix.sh` | **run, pass** — `14 project(s), 26 ctest test(s), 0 failure(s)`; the one **NOT RUN** is `tests/ha_application:ha_broker_integration_tests` (no mTLS broker in this shape), reported as not run, never as a pass |
| `bash scripts/ci/host_matrix.sh --list` | **run** — `tests/tb_application` still discovered, so the retained project is still in the matrix |
| `bash scripts/ci/profile_builds.sh` | **run, pass** — `2 built, 0 failure(s)`: `thingsboard` and `homeassistant`, each from its own build directory and its own `sdkconfig` |
| `python3 scripts/ci/check_migration_gates.py` | **run, pass** — `== 0 failure(s)` (README pin vs gitlink, retired symbols, rollback symbol, single OSAL confirmation owner, host matrix vs tree, both profile closures, the workflow contract, D3 (c) in the HA profile, the timer-task stack floor, and **gate 10**, which pins the retained ThingsBoard paths and this very record) |
| Dead references | **none** — nothing is deleted, so no reference can dangle; the documentation changes add cross-references that resolve (`docs/HA_MIGRATION_PLAN.md` §5.1/§10.4/§11, this §13) |
| Security / provisioning / OTA / recovery / hardware behaviour | **unchanged** — the changes are documentation, code comments and the added gate 10; no C source, defconfig symbol, Kconfig option or `sdkconfig.defaults` line changed. `mqtt_cfg`'s verified-TLS gate with `skip_verify` rejected, the D6 serial provisioning tooling, `osal_ota` confirmation-only-after-ONLINE, the `factory_reset` recovery path and `lamp_control` are byte-identical |
| `idf.py flash` + 1-minute monitor + `! grep -q 'Backtrace:'` | **run, pass** — the configured loop ran on `/dev/ttyUSB1` with the default (ThingsBoard) profile: exit 0, no `Backtrace:`, no `Guru Meditation`; the board was then flashed back to the HA profile and booted to `online` (0 crash markers), so the accepted final device state of TASK-515 is preserved |

### 13.5 What this section is not

It is not a re-audit, not a production-readiness claim, and not a statement that
the ThingsBoard profile is usable as shipped.  It records one closed decision,
with its date, its approver, the rows it affects and the checks that verified the
tree in the retained state.
