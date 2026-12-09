---
name: thingsboard-feature-implementation
description: 'Plan and implement ThingsBoard device-client and OTA features in this repo. Use for tb_firmware_update, tb_client, telemetry, attributes, RPC, claim, provisioning, MQTT reconnect behavior, checksum verification, signature validation, OSAL-backed OTA flows, and focused unit-test updates.'
argument-hint: 'Describe the feature, affected behavior, constraints, and expected validation.'
user-invocable: true
---

# ThingsBoard Feature Implementation

Use this skill when the task is to add or change a ThingsBoard device-client or OTA capability in this repository.

## When To Use

- Implement firmware update, checksum, signature, rollback, or OTA state behavior.
- Add or change telemetry, attributes, RPC, claim, or provisioning behavior.
- Improve reconnect handling, pending-request cleanup, or protocol validation.
- Update unit tests or mocks for ThingsBoard features.

## Repository Focus

- Core modules are under `platform/hq_platform/src/integrations/hq_thingsboard/`.
- The integration-neutral contract is
  `platform/hq_platform/src/integrations/hq_integration/include/hq_integration.h`;
  this product does **not** adopt it (see
  `components/tb_application/README.md`, migration stage L6) and keeps its
  direct `tb_*` glue.
- Primary tests and mocks are under `platform/hq_platform/tests/thingsboard/`.
- ThingsBoard demos are under `platform/hq_platform/examples/common/`.
- The product-side glue is `components/tb_application` (desired-state sync,
  RPC dispatch, telemetry), `components/tb_provisioning` (enrollment) and
  `components/ota_manager` (download/apply supervision).
- OTA changes should preserve the OSAL boundary: `osal_ota_init()` and
  `osal_ota_confirm_running_image()` are the single boot-confirmation owner
  (`components/ota_manager/ota_boot_confirm.c`), and the confirmation runs only
  after the supervisor reaches `ONLINE`.  `tb_ota_manager` drives the
  download/apply lifecycle only.

For the repository map, load [module map](./references/module-map.md).
For the implementation checklist, load [implementation checklist](./references/implementation-checklist.md).

## Procedure

1. Identify the owning module before exploring adjacent code.
2. Read only enough nearby code to form one falsifiable local hypothesis.
3. Determine the cheapest focused validation that can disconfirm that hypothesis.
4. Summarize the affected files, intended change, risks, and validation plan.
5. Ask for approval before editing if the request is broad, risky, or architecture-affecting.
6. Implement the smallest change that satisfies the requirement at the root cause.
7. Add or update focused tests for success and failure paths.
8. Run narrow validation before widening scope.
9. Report the outcome, any remaining risks, and follow-up work.

## Project Rules

- Prefer OSAL abstractions over direct platform networking or socket code.
- Prefer the existing Mongoose-based transport path when transport behavior changes.
- Avoid generated build directories.
- Do not introduce broad refactors unless they are required to unlock the feature.
- For OTA changes, keep checksum, signature, abort, finish, and rollback behavior explicit and testable.
- Enable a platform component through `defconfig/kitchen_led_controller.defconfig`,
  never by editing the platform tree or by assuming it is always built: a
  component the defconfig disables is absent from the build.
- Product policy stays in `main/Kconfig.projbuild` + `sdkconfig.defaults*`
  (the `CONFIG_KLC_*` half of the two Kconfig systems, see `README.md`).
- Keep the dependency direction downward (`app -> integration -> transport ->
  osal/hal`); a product component must not reach into another layer's private
  headers.
- Run `python3 scripts/ci/check_migration_gates.py` before reporting the change:
  it fails on a retired schema/API/path symbol, a second OTA confirmation
  owner, a README pin that disagrees with the gitlink, and a stale CI project
  list.

## Expected Output

Before editing:

- Owning files and modules
- Local implementation hypothesis
- Minimal edit plan
- Focused validation plan

After editing:

- What changed
- Tests or builds run
- Remaining gaps or risks