# hq_led_lamp — repository cleanup inventory (L0A)

Status: **audit only**. This document records what the L0A stage of
`docs/MIGRATION_PLAN.md` asks for: an inventory of the tracked product files,
the cleanup candidates found by evidence, and a decision for each. No product
file is deleted, rewritten, reformatted or moved by this task, and
`platform/hq_platform` is read-only evidence, not cleanup scope.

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
| Parent repository HEAD | `5227740fa43bb05e951dba723b4bea12f0d84945` (`5227740`) | `git rev-parse HEAD` |
| Parent branch | `migration`, 1 commit ahead of `origin/migration` (`git rev-list --left-right --count origin/migration...HEAD` -> `0 1`) | `git branch -vv` |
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

`git status --porcelain -uall` was re-checked after every build and flash run
described in section 7 and stayed empty, so the audit did not dirty the
repository.

### 1.3 Tracked file census

`git ls-files | wc -l` -> **189** tracked entries: 188 files plus the
`platform/hq_platform` gitlink. Every one of the 188 files is accounted for in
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
| `docs/` | 5 |
| `device/` | 1 |
| `.github/` | 6 |
| **Total files** | **188** |
| `platform/hq_platform` gitlink | 1 |
| **Total tracked entries** | **189** |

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
| `tests/lamp_control/` | `CMakeLists.txt`, `lamp_control_test.c` (1108), `hal_pwm_mock.c/.h`, `README.md`, `unity/{unity.c,unity.h,unity_internals.h,UNITY_LICENSE.txt}` | CI host project `lamp_control` **and** the single vendored Unity 2.7.2 copy shared by 11 of 12 projects (`UNITY_DIR` points here) | KEEP; vendored dependency (C-29) |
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
| `scripts/thingsboard/README.md` | Harness manual for the whole directory; documents every script below | KEEP; REFACTOR (C-36) |
| `scripts/thingsboard/thingsboard_client.py` | REST + device HTTP/MQTT client library; imported by `provision_test_device.py`, `generate_lamp_payload.py`, `reset_provisioned_lamp.py`, `ota_deploy.py`, the claim scripts and `tests/thingsboard/test_functional.py` | KEEP; shared library (C-37) |
| `scripts/thingsboard/provision_test_device.py` | Ensures a test device and its token file; used by `tests/thingsboard/test_functional.py` and the README | KEEP (C-37) |
| `scripts/thingsboard/provision_lamp.sh` | Builds the LittleFS storage image and flashes it; calls `generate_lamp_payload.py`; sources `device/device_credentials.sh` | KEEP; protected provisioning (C-38) |
| `scripts/thingsboard/generate_lamp_payload.py` | Writes `/config/device.json` (schema 1, `thingsboard_name`), `/config/mqtt.json`, `/config/manufacturing.json`, `/config/identity.json`, `/config/provisioning.json` into the storage image | KEEP; schema change is L4 (C-39) |
| `scripts/thingsboard/reset_provisioned_lamp.py` | Erase/re-provision escape hatch | KEEP; protected recovery (C-40) |
| `scripts/thingsboard/ota_deploy.py` | Deploys a firmware file to a device through the ThingsBoard REST API | KEEP; protected OTA (C-41) |
| `scripts/thingsboard/claim_customer.sh` (648) | ThingsBoard PE claiming, customer side | KEEP; protected claiming (C-42) |
| `scripts/thingsboard/claim_handover.sh` (393) | ThingsBoard PE claiming, tenant side; calls `claim_customer.sh` | KEEP; protected claiming (C-42) |
| `scripts/manufacturing/.gitkeep` | Empty placeholder from the initial commit; nothing references `scripts/manufacturing` | candidate **C-43** |
| `scripts/server/.gitkeep` | Empty placeholder from the initial commit; nothing references `scripts/server` (the real server scripts live in `server/scripts/`) | candidate **C-44** |

### 2.7 `server/` (13)

| Path | Role / users | Decision |
| --- | --- | --- |
| `server/compose.yml` | Pinned ThingsBoard 4.3.1.3 / PostgreSQL 18.6 / Caddy 2.9.1 stack | KEEP; dev environment (C-45) |
| `server/Caddyfile` | HTTPS 443 -> ThingsBoard 9090 reverse proxy | KEEP (C-45) |
| `server/.env.example` | Non-secret environment template | KEEP (C-45) |
| `server/README.md` | 352-line stack manual | KEEP (C-45) |
| `server/PKI.md` | 358-line development-CA and production-custody procedure; cites all `server/scripts/*` | KEEP; security documentation (C-46) |
| `server/scripts/dev_pki_config.sh` | Shared PKI configuration sourced by the other PKI scripts | KEEP (C-46) |
| `server/scripts/gen_dev_ca.sh`, `gen_server_csr.sh`, `gen_server_cert.sh` | Root CA, server key + CSR, CSR signing | KEEP (C-46) |
| `server/scripts/gen_dev_tls.sh` | One-shot orchestrator; sources `dev_pki_config.sh`, calls the three above, prints the `check_endpoints.py` hint | KEEP (C-46) |
| `server/scripts/check_pki.py` | Certificate/chain/SAN/permission validation | KEEP (C-46) |
| `server/scripts/check_endpoints.py` | Credential-free HTTPS 443 and MQTT-TLS 8883 probe | KEEP (C-46) |
| `server/scripts/test_pki.py` | 6-test `unittest` suite over the PKI scripts; **run in CI** ("Run development PKI tests") | KEEP (C-46) |

### 2.8 `docs/` (5)

| Path | Role / users | Decision |
| --- | --- | --- |
| `docs/MIGRATION_PLAN.md` | 862-line migration plan (L0-L7, acceptance checklists); the source of this audit | KEEP; tracked, not edited here |
| `docs/THINGSBOARD_USER_MANUAL.md` | 1142-line operator manual; linked from `README.md` | KEEP (C-47) |
| `docs/PRODUCTION_SECURITY.md` | 58-line production-line security design (Secure Boot v2, flash encryption, key custody); **no inbound reference** from any tracked file | candidate **C-48** |
| `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` | 595-line PE claiming scenario; its status block states **NOT PASSED on PE** | KEEP; protected claiming evidence (C-49) |
| `docs/AI_ARCHITECT_PROMPT_THINGSBOARD_CUSTOMER_CLAIMING.md` | 152-line Polish-language prompt for an AI architect; cites `platform/hq_platform/src/thingsboard/tb_claim.c` (old path) | candidate **C-50** |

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
* **References / users**: none. No file sources or includes it; no document
  cites the root copy (`grep -rn 'Kconfig.projbuild'` over tracked non-platform
  files returns only `main/Kconfig.projbuild` references and the plan's own
  text, which names `main/`).
* **Evidence**: ESP-IDF collects `Kconfig.projbuild` **per component**
  (`tools/cmake/kconfig.cmake` `__kconfig_component_init`:
  `file(GLOB kconfig "${component_dir}/Kconfig.projbuild")`). The generated
  `build/kconfigs_projbuild.in` in this worktree lists six sources and the only
  project one is `.../hq_led_lamp/main/Kconfig.projbuild`; the root file is
  **absent** (`grep -c 'hq_led_lamp/Kconfig.projbuild' build/kconfigs_projbuild.in`
  -> `0`). The project root is not a component, so the file is never parsed.
  Its claim is also factually wrong for the root directory.
* **Risk**: none to build or runtime; the file has no effect today. The only
  risk is removing a file a future contributor expects to be a hook.
* **Required validation**: `idf.py fullclean && idf.py build` for `esp32`
  produces the same `Components:` list and the same `build/kconfigs_projbuild.in`
  content (six sources, `main/Kconfig.projbuild` present); all `CONFIG_KLC_*`
  symbols still appear in `build/config/sdkconfig.h`.
* **Actionable before migration**: **yes**.
* **Decision**: REMOVE. Classification is evidence-backed: the file is not
  parsed by the build and states an incorrect rule. If a root-level product
  menu is ever wanted, the correct home remains `main/Kconfig.projbuild`.

### C-25 / C-35 / C-43 / C-44 - placeholder `.gitkeep` files: REMOVE

* **Paths**: `components/.gitkeep`, `tests/.gitkeep`,
  `scripts/manufacturing/.gitkeep`, `scripts/server/.gitkeep` (all 0 bytes).
* **References / users**: none. `grep -rn 'scripts/manufacturing\|scripts/server'`
  over tracked non-platform files returns nothing. `README.md:106` describes
  `scripts/` as "Manufacturing and server helper scripts", but the scripts it
  refers to live in `scripts/thingsboard/` and `server/scripts/`.
* **Evidence**: all four were added in the initial commit (`01ab9ac`) to keep
  empty directories. `components/` now holds 12 real components and `tests/` 13
  subdirectories, so those two placeholders are obsolete. `scripts/manufacturing/`
  and `scripts/server/` are still empty on disk and are not used by any script,
  CI step, test or document; the real server tooling is `server/scripts/`.
* **Risk**: low for `components/` and `tests/`. For `scripts/manufacturing/`
  and `scripts/server/` the risk is that a manufacturing or server helper is
  planned but not yet written; removing the placeholder does not remove a
  directory that git tracks (git tracks no empty directories), so a future
  contributor simply re-creates the directory with the first real file.
* **Required validation**: `idf.py build` unchanged; every host project still
  configures/builds; `git ls-files` no longer lists the four paths and no
  remaining file references them.
* **Actionable before migration**: **yes**.
* **Decision**: REMOVE all four. `components/.gitkeep` and `tests/.gitkeep` are
  unambiguously obsolete. `scripts/manufacturing/.gitkeep` and
  `scripts/server/.gitkeep` are also REMOVE, but see **C-43/C-44 DEFER note**
  in section 5.1: whether a manufacturing script is still planned is a product
  decision owned by the maintainer, so the placeholder removal must not be read
  as "manufacturing tooling is cancelled".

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
* **Required validation**: the replacement target exists and covers §3.2/§22
  content; `grep -rn 'KITCHEN_LED_CONTROLLER_PRODUCTION_PLAN'` over tracked
  non-platform files returns nothing after the change (both `SECURITY.md` and
  `scripts/thingsboard/README.md` must be fixed together).
* **Actionable before migration**: **yes** (documentation-only edit against
  files that L1 does not move).
* **Decision**: REFACTOR - repoint both references at
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md` (stage 8) and/or
  `docs/PRODUCTION_SECURITY.md`. Do not invent a new plan document.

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
  or are removed; `grep -rn 'Server-side-api'` over tracked files returns
  nothing.
* **Actionable before migration**: **yes**.
* **Decision**: REFACTOR together with C-08.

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
  components exist; the "Targets" table labels S3/C6 "Planned (MR 023)" although
  `sdkconfig.defaults.esp32s3`/`.esp32c6` and the board choice exist and both
  targets configure and build (section 7.3); the provisioning section promises
  "`Bimbrownik:<MAC>`" once a product AP identity is wired, while the default
  build actually advertises `wifi_provisioning` because `KLC_WIFI_AP_NAME` is
  unset in `CMakeLists.txt`.
* **Risk**: low for documentation; the pin statement is the one that actively
  misleads. Changing the pin text **before** L1 would create a second mismatch,
  so it must be done in the same commit as the bump.
* **Required validation**: after L1, `git submodule status` and the README state
  the same commit (plan §6 item 10).
* **Actionable before migration**: **no for the pin line** (belongs to L1);
  **yes for the structure/targets/provisioning-identity wording**, which does
  not depend on the submodule revision.
* **Decision**: REFACTOR split - the pin line is DEFER to L1 (owner:
  migration implementer); the descriptive corrections are actionable in L0B.

### C-11 - `.gitignore` test-build coverage: REFACTOR

* **Path**: `.gitignore`.
* **Evidence**: the file ignores `/build*/` at the root and four explicit
  `tests/<project>/build/` paths (`mqtt_cfg`, `tb_application`, `app_state`,
  `wifi_provisioning_manager`). `git check-ignore` reports
  `tests/lamp_control/build/x.o`, `tests/app_config/build/x.o`,
  `tests/lamp_fs/build/x.o`, `tests/ota_manager/build/x.o`,
  `tests/factory_reset/build/x.o` and `tests/device_identity/build/x.o` as
  **not ignored**, so a developer who follows the documented per-project
  `cmake -B build` recipe for those projects leaves untracked build output.
  The CI workflow avoids this by building into `build/host-tests/<project>`.
* **Risk**: low - a dirty worktree risk only; the audit's own builds used
  `/tmp`, which is why the worktree stayed clean.
* **Required validation**: `git check-ignore -q tests/<project>/build/x.o` is
  true for all 12 projects; `git status --porcelain -uall` stays empty after
  building one project in-tree per the README recipe.
* **Actionable before migration**: **yes**.
* **Decision**: REFACTOR - replace the four explicit entries with one pattern
  that covers every host test project. Keep the existing root `/build*/` rule.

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
  Eleven of the twelve host projects set `UNITY_DIR` to this directory
  (`tests/{app_config,app_state,device_identity,mqtt_cfg,network_manager,
  network_manager/concurrency,ota_manager,tb_application,
  wifi_provisioning_manager,lamp_fs,factory_reset}`); only `lamp_control`
  itself references it as `CMAKE_CURRENT_LIST_DIR}/unity`. The platform also
  vendors Unity (`platform/hq_platform/tests/unity/`), but the host projects do
  not run the platform configure step and must stay self-contained.
* **Risk of removal**: all 12 host projects stop building; CI host job fails.
* **Required validation**: all 12 projects configure/build/pass.
* **Decision**: KEEP, with a REFACTOR note: the directory sits under
  `tests/lamp_control/` but is shared by the whole suite, which is misleading.
  Moving it to `tests/unity/` would touch 11 CMake files; the plan's L2 already
  rewrites those files, so the move is best evaluated there (owner: migration
  implementer). Do not move it in L0B for a cosmetic gain.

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

* **Evidence**: 31 `KLC_*` symbols are declared. Cross-referencing consumers in
  `main`, `components`, `cmake`, `tests` and the defaults files shows every
  symbol has at least a definition plus one consumer, except
  `KLC_LAMP_TYPE_PWM`, which has **no** `CONFIG_KLC_LAMP_TYPE_PWM` reference
  anywhere (the RGB alternative has 29 hits, the PWM symbol is the `choice`
  fallback and is never tested by name). `KLC_LED_PWM_GPIO` has 6 references,
  `KLC_THINGSBOARD_PROVISION_TIMEOUT_MS` one (`main/app_main.c:1016`),
  `KLC_WIFI_DEFAULT_MODE_CLIENT` two (`network_manager.c` and the `#error`
  guard), and every OTA symbol at least one (`main/app_main.c`).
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

* **Paths**: `scripts/manufacturing/` (empty), `scripts/server/` (empty).
* **What is established**: nothing in the repository references either
  directory; `README.md:106` advertises `scripts/` as "Manufacturing and server
  helper scripts", and the actual server helpers live in `server/scripts/`.
  Both placeholders date from the initial commit.
* **Open question**: is a manufacturing-line script (provisioning at scale,
  credential injection, test-fixture programming) still planned under
  `scripts/manufacturing/`, and is `scripts/server/` meant to hold anything
  distinct from `server/scripts/`? If yes, the placeholder should stay and the
  README should say what belongs there; if no, both directories and the README
  line should go.
* **Owner**: product maintainer (`CODEOWNERS`: `@szevczenko`).
* **Required validation before removal**: the maintainer confirms no
  manufacturing or server tooling is pending; `README.md:106` is updated in the
  same change so the structure block does not promise a directory that no longer
  exists.
* **Interim decision**: DEFER for the *intent*; the empty `.gitkeep` files
  themselves are REMOVE-safe (git does not track empty directories) and are
  listed under C-25/C-35/C-43/C-44 in section 3.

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

| ID | Path(s) | Class | Before migration? | Stage |
| --- | --- | --- | --- | --- |
| C-01 | `CMakeLists.txt` | REFACTOR | no | L1 |
| C-02 | `Kconfig.projbuild` (root) | **REMOVE** | **yes** | L0B |
| C-03 | `partitions.csv` | KEEP (protected) | - | - |
| C-04 | `sdkconfig.defaults*` legacy provisioning symbols | REFACTOR | no | L1 |
| C-05 | `sdkconfig.defaults.esp32{s3,c6}` lamp type | DEFER | no | hardware decision |
| C-06 | `version.txt` | KEEP (live build input) | - | - |
| C-07 | `README.md` | REFACTOR (pin line DEFER to L1) | partly | L0B + L1 |
| C-08 | `SECURITY.md` dangling plan reference | REFACTOR | **yes** | L0B |
| C-09 | `TESTING.md` | KEEP | - | - |
| C-10 | `FIRMWARE_PRODUCTION_READINESS_PLAN.md` | KEEP | - | L7 text pass |
| C-11 | `.gitignore` test-build coverage | REFACTOR | **yes** | L0B |
| C-12 | `cmake/klc_validate.cmake` comment path | REFACTOR (comments) | no | L1 |
| C-13 | `app_config` schema 2 (`integration_id`) | REFACTOR | no | L4 |
| C-14 | `app_state` `APP_OWNER_*` alias | REFACTOR | no | L3 |
| C-15 | `device_identity` | KEEP | - | - |
| C-16 | `factory_reset` | KEEP (protected recovery) | - | - |
| C-17 | `lamp_control` | KEEP | - | - |
| C-18 | `lamp_fs` | KEEP | - | - |
| C-19 | `mqtt_cfg` component names | REFACTOR | no | L1/L3 |
| C-20 | `network_manager` `hq_net` config | REFACTOR | no | L3 |
| C-21 | `ota_manager` confirmation ownership | REFACTOR | no | L5 |
| C-22 | `tb_application` / `hq_integration` | DEFER | no | L6 (optional) |
| C-23 | `tb_provisioning` missing host test | DEFER (KEEP component) | no | owner decision |
| C-24 | `wifi_provisioning_manager` | KEEP (protected provisioning) | - | - |
| C-25 | `components/.gitkeep` | **REMOVE** | **yes** | L0B |
| C-26 | `main/app_main.c` | KEEP (protected entry point) | - | L3/L4/L5 edits |
| C-27 | `main/CMakeLists.txt` `REQUIRES` | REFACTOR | no | L1 |
| C-28 | `main/Kconfig.projbuild` | KEEP (`KLC_LED_PWM_RESOLUTION_BITS` DEFER) | no | owner decision |
| C-29 | `tests/lamp_control/unity/` | KEEP (shared vendored dep) | - | L2 move review |
| C-30 | `tests/mqtt_cfg/mqtt_app_mock.*` | KEEP (distinct double) | - | - |
| C-31 | `tests/tb_application` platform mock dep | REFACTOR (narrow) | no | L2 |
| C-32 | `tests/wifi_provisioning_manager/*` | KEEP (protected provisioning) | - | - |
| C-33 | `tests/ota/on_target_ota_check.py` | KEEP (protected OTA) | - | - |
| C-34 | `tests/thingsboard/test_functional.py` | KEEP (external entry point) | - | - |
| C-35 | `tests/.gitkeep` | **REMOVE** | **yes** | L0B |
| C-36 | `scripts/thingsboard/README.md` stale pointers | REFACTOR | **yes** | L0B |
| C-37 | `scripts/thingsboard/{thingsboard_client,provision_test_device}.py` | KEEP | - | - |
| C-38 | `scripts/thingsboard/provision_lamp.sh` | KEEP (protected provisioning) | - | - |
| C-39 | `scripts/thingsboard/generate_lamp_payload.py` | KEEP (schema change is L4) | - | L4 |
| C-40 | `scripts/thingsboard/reset_provisioned_lamp.py` | KEEP (protected recovery) | - | - |
| C-41 | `scripts/thingsboard/ota_deploy.py` | KEEP (protected OTA) | - | - |
| C-42 | `scripts/thingsboard/claim_{customer,handover}.sh` | KEEP (protected claiming) | - | - |
| C-43 | `scripts/manufacturing/.gitkeep` | **REMOVE** + DEFER on intent | yes / DEFER | L0B + owner |
| C-44 | `scripts/server/.gitkeep` | **REMOVE** + DEFER on intent | yes / DEFER | L0B + owner |
| C-45 | `server/{compose.yml,Caddyfile,.env.example,README.md}` | KEEP | - | - |
| C-46 | `server/scripts/*` + `server/PKI.md` | KEEP (protected security) | - | - |
| C-47 | `docs/THINGSBOARD_USER_MANUAL.md` | KEEP | - | L7 text pass |
| C-48 | `docs/PRODUCTION_SECURITY.md` | DEFER | no | owner decision |
| C-49 | `docs/THINGSBOARD_CLAIMING_E2E_TEST.md` | KEEP (protected claiming) | - | - |
| C-50 | `docs/AI_ARCHITECT_PROMPT_...md` | DEFER (path fix L1/L2) | no | owner decision |
| C-51 | `device/device_credentials.example.sh` | KEEP (provisioning entry point) | - | - |
| C-52 | `.github/workflows/build.yml` | DEFER | no | L7 |
| C-53 | `.github/agents/*.agent.md` | DEFER (KEEP as files) | no | L7 |
| C-54 | `.github/skills/.../{SKILL.md,module-map.md}` | REFACTOR | partly | L2 |

---

## 7. Checks actually run, and their outcomes

Everything in this section was executed during this audit. Nothing here is
reported as passing unless it was run. Where a check was **not** run, that is
stated explicitly.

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

**The automation gate for this task is audit-only.** The configured build gate
is `git diff --check` plus the commands recorded above; it is deliberately
limited to audit documents and must **not** be read as certifying a cleanup, a
firmware build or a deployment. Real build and test gates (the ESP build, the
12-project host matrix, the on-target checks) have to be restored in the
automation configuration before any L0B cleanup or migration task runs.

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
* It does not create cleanup tasks. TASK-402 owns the follow-up task file.
