# mqtt_cfg — MQTT/TLS broker configuration (TASK-110)

Loads and validates the strict broker/TLS document `/config/mqtt.json`.
Platform `mqtt_config` owns verified transport application, immutable
snapshots, reconnect gating and URL retrieval; this product adapter retains
schema validation, identity-token resolution and product fail-off callbacks.

## Document (`/config/mqtt.json`, schema v1)

```json
{
  "schema_version": 1,
  "hostname": "home-assistance.local",
  "port": 8883,
  "tls_mode": "mqtts",
  "ca_path": "/cert/ca.crt",
  "client_cert_path": "/cert/device.crt",
  "client_key_path": "/cert/device.key",
  "client_id": "klc-kitchen-01",
  "auth_mode": "access_token",
  "skip_verify": false
}
```

- `hostname` — broker DNS name (1..128 chars); **IP literals are rejected** —
  the endpoint is a stable DNS name, never a changing raw IP.
- `port` — 1..65535 (the development endpoint is `mqtts://home-assistance.local:8883`).
- `tls_mode` — only `"mqtts"` is accepted; plaintext MQTT is rejected.
- `ca_path` — mandatory, under the logical `/cert` directory.
- `client_cert_path` / `client_key_path` — optional, under `/cert`; both
  required for `auth_mode: "mtls"`.
- `client_id` — 1..64 printable ASCII.
- `auth_mode` — `"none"` | `"access_token"` | `"runtime"` | `"mtls"`; `runtime`
  is used while bootstrap credentials are supplied before enrollment.
- `skip_verify` — optional; `true` is rejected (`mqtts` always verifies the
  private CA and the DNS hostname).

Unknown or duplicate members are rejected (strict schema).  Field/file
sizes are bounded (file ≤ 2048 bytes).

## Verified-transport guarantees

`mqtt_cfg_apply()` delegates transport setup to `mqtt_config_apply_verified()`,
which enforces and retains:

- address `mqtts://<hostname>:<port>`,
- SSL enabled, skip-verify explicitly disabled (hostname verification on),
- the CA from the logical `/cert` path — resolved by the OSAL backend onto
  the LittleFS mount consistently (the component never re-bases paths),
- mTLS client cert/key only for `auth_mode: "mtls"` (cleared otherwise),
- a platform-owned snapshot of the address, client ID and resolved certificate
  material, checked both before connect and before generic config-triggered
  reconnects.

## Fail-off

Every load, validation, apply or TLS-connection failure forces the lamp
output inactive (`lamp_control_force_inactive()`) before the error status
is returned — TLS configuration failures can never enable the output.

## External verified-session bridge (D8 / TASK-504B)

A profile whose platform integration owns the single MQTT session
(`hq_integration` / `ha_integration.c` under `CONFIG_HQ_INTEGRATION_HOMEASSISTANT`)
must not call `mqtt_cfg_connect()`: that function starts its own
`mqtt_app_init()` transport, which would be a second MQTT client.  The
fail-off release therefore moves to two dedicated entry points:

| Function | Does | Never does |
| --- | --- | --- |
| `mqtt_cfg_get_integration_params()` | loads and validates `/config/mqtt.json` with the same validators as `mqtt_cfg_load()`, and exports `endpoint` (`mqtts://<hostname>:<port>`, identical to `mqtt_cfg_get_server_url()`), `ca_path`, `client_cert_path`, `client_key_path`; records that a validated parameter set was exported in this boot | applies anything to `mqtt_config`, calls `mqtt_app_init()`, starts a transport, returns certificate or key material |
| `mqtt_cfg_release_for_external_session()` | calls `lamp_control_release_fail_off()` — only when all three conditions below hold | starts/stops/reconfigures the transport, calls an `mqtt_config_set_*()` setter, applies a configuration, registers a callback |

Release preconditions (all required, checked under the module lock):

1. a validated parameter set was exported in this boot by
   `mqtt_cfg_get_integration_params()` (a failed export clears it);
2. `mqtt_app_is_connected()` reports a connected session;
3. the applied `mqtt_config` snapshot is a **verified one for exactly these
   parameters**: SSL on, skip-verify off, a file-path CA under `/cert`,
   address byte-equal to the exported endpoint, and the same client
   cert/key presence and paths as the exported document — the same
   `mqtt_cfg_applied_transport_matches()` evidence `mqtt_cfg_connect()`
   requires, extended with the identity of the exported parameter set.

Otherwise the output stays latched off and the call returns
`MQTT_CFG_ERR_NOT_APPLIED`.  Any doubt resolves as "keep the lamp off".

Every rejected document that closes the local connect gate (`mqtt_cfg_load()`,
`mqtt_cfg_validate()`) or a local `mqtt_cfg_apply()` also drops the export, so
a stale parameter set can never authorize a lamp.  `mqtt_cfg_connect()` is
unchanged: exporting does not set its verified-apply latch, so the
ThingsBoard-profile gate still refuses to start the transport until a local
apply succeeds.

### Can the bridge and `mqtt_cfg_connect()` coexist?

Yes, and they are deliberately kept independent:

* **Different profiles (D8).** The HA profile never calls
  `mqtt_cfg_connect()`/`mqtt_cfg_apply()`/`mqtt_cfg_load_and_apply()`; the
  ThingsBoard profile never calls the bridge.  Both products are compile-time
  selections, so no image runs both.
* **`mqtt_app_set_safety_callbacks()` is additive.** It is the platform's
  safety-observer slot (fan-out: it is invoked *in addition to* the client
  callbacks, never instead of them) and registration is legal before
  `mqtt_app_init()` and while the transport is stopped.  `mqtt_cfg_connect()`
  installs `mqtt_cfg_on_connect/_disconnect/_connect_failure`, which only do
  fail-off bookkeeping.  The bridge **registers no callback at all**: it
  observes `mqtt_app_is_connected()` and the `mqtt_config` snapshot that the
  platform integration already installed.  So neither path can clear,
  inherit or weaken the other's observer slot.
* **Order safety.** The bridge is safe before *and* after
  `hq_integration_init()`: called before, precondition 2 fails
  (`mqtt_app_is_connected()` is false) and nothing is released; called after,
  the integration's own `mqtt_config_apply_verified()` is exactly what
  preconditions 2 and 3 observe.  Likewise, exporting before or after the
  integration's apply does not matter, because the release compares the
  applied values against the exported ones rather than assuming an order.
  `mqtt_cfg_get_integration_params()` is the step that supplies the values the
  integration applies, so the documented order is export → integrate →
  release (TASK-506A); the other orders simply keep the lamp off.
* **No second client, no `skip_verify`.** The bridge never reaches
  `mqtt_config_apply_verified()`, `mqtt_config_set_*()` or
  `mqtt_app_init()`, so the platform stays the single transport owner and the
  verified TLS policy (SSL on, skip-verify off, `/cert` paths) has no bypass.
  The `skip_verify` document member is still accepted only as `false`.

No platform change was required for this bridge; the platform requirements
were already met by the pinned gitlink (`hq_integration_init()` applying
`mqtt_config_apply_verified()`, `mqtt_app_set_safety_callbacks()` being
additive and legal before init, and `mqtt_config_verified_is_current()`
exposing the applied snapshot).

## Tests

`tests/mqtt_cfg`:

- `mqtt_cfg_tests` — component against the real POSIX OSAL + LittleFS and
  the real `mqtt_config` codec (verified-TLS values asserted), with a
  mqtt_app double and a lamp-control double: plaintext rejection, skip
  verify rejection, empty CA path, paths outside `/cert`, missing CA file
  (invalid path), IP-literal hostname rejection, bounded fields, unknown
  schema, fail-off on config/apply/connect failure.
- `mqtt_cfg_tls_it_tests` — component end-to-end against the real Mongoose
  transport (`MG_TLS_OPENSSL`) with an in-process TLS MQTT broker: trusted
  CA success, unknown CA failure, hostname mismatch failure, plaintext
  rejection (transport never starts), invalid path rejection.

The external-session bridge (D8) is covered by `mqtt_cfg_tests` against the
real `mqtt_config` codec and the mqtt_app/lamp doubles.  The platform session
is modelled exactly as `hq_integration_init()` performs it
(`mqtt_config_apply_verified()` with the exported values, then a connected
transport), so no test lets the component under test touch the transport:

* `test_export_valid_parameters`, `test_export_mtls_paths` — the export
  reports `mqtts://<hostname>:<port>` (byte-identical to
  `mqtt_cfg_get_server_url()`) and the logical `/cert` paths;
* `test_export_never_touches_transport` — every `mqtt_config` value, the
  verified-snapshot state and the transport are unchanged by the export (no
  `mqtt_app_init()` call, no session, no apply);
* `test_export_rejects_same_invalid_documents_as_load`,
  `test_export_missing_document_and_null_argument` — the export rejects the
  same documents with the same status as `mqtt_cfg_load()` (plaintext,
  `skip_verify` true and wrong-typed, empty/outside-`/cert`/traversing/
  mount-prefixed CA paths, IP-literal and empty hostnames, out-of-range
  port, unknown schema, unknown/duplicate members, malformed JSON, mtls
  without client paths, missing document, NULL output);
* `test_release_refused_before_export`, `..._while_disconnected`,
  `..._with_unverified_snapshot`, `..._for_a_different_endpoint`,
  `..._for_a_different_ca_path`, `..._for_leftover_mtls_identity` — no
  release and no `lamp_control_release_fail_off()` call unless all three
  preconditions hold;
* `test_release_lifts_barrier_for_verified_session`,
  `..._is_idempotent_for_one_session`, `..._failure_is_reported`,
  `..._refused_after_session_loss_and_lifts_again` — exactly the documented
  release transitions, including the returned status and the lamp result;
* `test_export_does_not_open_the_local_connect_gate`,
  `..._keeps_the_local_connect_path_unchanged`,
  `test_local_apply_invalidates_the_export` — the existing
  `mqtt_cfg_connect()` behavior is unchanged and the two paths stay
  independent;
* `test_exported_parameters_carry_no_secret` — no PEM header, `PRIVATE`
  marker or over-bound string can appear in the exported parameter set.