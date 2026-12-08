# Module Map

Use this map to route feature work quickly to the nearest owning code.

- `platform/hq_platform/src/integrations/hq_thingsboard/tb_client.c`: core client lifecycle, MQTT session behavior, shared module coordination.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_firmware_update.c`: firmware metadata, chunk handling, OTA state flow, install decision path.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_attributes.c`: shared and client attribute requests, subscriptions, and update dispatch.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_rpc.c`: server RPC handling and client RPC request flow.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_telemetry.c`: telemetry publish behavior and payload shaping.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_claim.c`: claim request behavior.
- `platform/hq_platform/src/integrations/hq_thingsboard/tb_provision.c`: provisioning request and credential flow.
- `platform/hq_platform/tests/thingsboard/tb_tests.c`: current unit-test entry point.
- `platform/hq_platform/tests/thingsboard/mqtt_app_mock.c`: MQTT adapter mock behavior for ThingsBoard tests.
- `platform/hq_platform/examples/common/thingboard_firmware_update_demo.c`: current OTA demo behavior.
- `platform/hq_platform/examples/common/thingboard_rgb_lamp.c`: existing ThingsBoard example with runtime interaction.

When the owning logic only wires modules together, step one layer deeper to the code that computes, mutates, or decides the behavior.