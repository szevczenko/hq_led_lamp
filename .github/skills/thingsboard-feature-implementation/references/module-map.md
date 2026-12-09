# Module Map

Use this map to route feature work quickly to the nearest owning code.  All
module paths are relative to the pinned submodule
`platform/hq_platform@0726ba98255f27fa8146f57c6af58526cf85ea6e`.

## ThingsBoard integration (`platform/hq_platform/src/integrations/hq_thingsboard/`)

- `tb_client.c`: core client lifecycle, MQTT session behavior, shared module coordination.
- `tb_firmware_update.c`: firmware metadata, chunk handling, OTA state flow, install decision path.
- `tb_ota_manager.c`: ThingsBoard-side OTA supervisor (download/apply only — it never confirms the bootloader image).
- `tb_attributes.c`: shared and client attribute requests, subscriptions, and update dispatch.
- `tb_rpc.c`: server RPC handling and client RPC request flow.
- `tb_telemetry.c`: telemetry publish behavior and payload shaping.
- `tb_claim.c`: claim request behavior.
- `tb_provision.c`: provisioning request and credential flow.
- `tb_enrollment.c`, `tb_identity.c`: enrollment and device-identity helpers.
- `tb_state_sync.c`, `tb_integration.c`: the product-facing state synchronizer and the `hq_integration` contract adapter.
- `include/`: the public headers of the component (`tb_*.h`).

## Integration contract (`platform/hq_platform/src/integrations/hq_integration/`)

- `include/hq_integration.h`: the integration-neutral contract.  This product
  does **not** adopt it (`components/tb_application/README.md`, stage L6).

## Tests and examples

- `platform/hq_platform/tests/thingsboard/tb_tests.c`: unit-test entry point of the platform suite.
- `platform/hq_platform/tests/thingsboard/mqtt_app_mock.c`: MQTT adapter mock for the ThingsBoard tests.
- `platform/hq_platform/examples/common/thingboard_firmware_update_demo.c`: OTA demo.
- `platform/hq_platform/examples/common/thingboard_rgb_lamp.c`: ThingsBoard example with runtime interaction.
- `tests/tb_application/`: the product host suite (desired-state sync, RPC,
  telemetry, the per-topic wire contract and the broker-backed regression).
- `tests/ota_manager/`: OTA supervision and the OSAL-owned boot confirmation.

## Platform layers (dependency direction is downward only)

- `src/core/` — `hq_osal`, `hq_storage`, `hq_app_services`
- `src/hal/`, `src/io/` — `hq_hal`, `hq_input`
- `src/connectivity/` — `hq_wifi`, `hq_mongoose`, `hq_mqtt`, `hq_net`, `hq_wifi_provisioning`

When the owning logic only wires modules together, step one layer deeper to the code that computes, mutates, or decides the behavior.
