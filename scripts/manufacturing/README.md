# manufacturing — D6 device provisioning and the HA data migration

Two scripts live here:

| Script | Task | Role |
| --- | --- | --- |
| `provision_ha_device.py` | TASK-508 (D6) | installs `/cert/*` and `/config/mqtt.json` on the storage partition |
| `generate_ha_payload.py` | TASK-509 | migrates an **existing** device's document set from the ThingsBoard set to the HA set |

The end-to-end order (backup → documents → image), the exact `esptool` and
`idf.py` commands, the backup location policy and the rollback procedure are in
`docs/HA_MIGRATION_PLAN.md` §8.3. This file documents the two tools.

## The data migration generator (TASK-509)

`generate_ha_payload.py` rewrites exactly one document —
`/config/mqtt.json` — and reuses the schema-2 device document's
`integration_id` unchanged:

| Device path | Migration |
| --- | --- |
| `/config/mqtt.json` | **rewritten** to the HA mTLS document (schema v1; the fixed contract below) |
| `/config/device.json` | unchanged (schema 2; `integration_id` is the device identity of both profiles) |
| `/config/manufacturing.json` | unchanged |
| `/config/identity.json` | unchanged — **never read**: the ThingsBoard access token |
| `/config/provisioning.json` | unchanged — **never read**: the ThingsBoard enrollment secret |
| `/cert/*` | owned by `provision_ha_device.py`, untouched here |

Reusing the stored `integration_id` (rather than taking a new device name) is
what keeps Home Assistant discovery, the ThingsBoard device entity and the
rollback pointing at the same device. `--client-id` can override the MQTT
client ID, but the default is the stored identifier.

```sh
# dry run against a stored device document, no device, no littlefs_util
python3 scripts/manufacturing/generate_ha_payload.py --dry-run \
    --device-doc /tmp/klc_storage_readback/config/device.json \
    --payload-dir /tmp/hq_mig_payload

# the migration of the attached device: unpack the read-back, rewrite
# /config/mqtt.json, rebuild the image and write it at 0x3A0000
python3 scripts/manufacturing/generate_ha_payload.py \
    --existing-image /tmp/klc_storage_readback.littlefs \
    --storage-image /tmp/klc_ha_storage.littlefs \
    --serial-port /dev/ttyUSB1
```

The report carries relative paths, byte sizes and SHA-256 prefixes only; no
document content, no certificate material and no token is ever printed. A
payload/image path inside the repository is refused (`--payload-dir`,
`--storage-image`, `--sample-json`), like `--cert-dir` above.

Validation is host-side and offline. The script validates the emitted broker
document against the `mqtt_cfg` schema v1 mirror and both product documents
against an `app_config` schema mirror (schema 2 device document, schema 1
manufacturing document), and its `--self-test` asserts that the fixtures under
`tests/ha_migration/fixtures/` are byte-identical to what it emits. Those
fixtures are then validated by `tests/ha_migration` with the **real** C
validators the device runs at boot (`app_config_validate_device_json()`,
`app_config_load_device()`, `app_config_load_manufacturing()`,
`mqtt_cfg_load()`, `mqtt_cfg_get_integration_params()`), which is how the "the
schema-2 device document needs no change" claim is proven rather than asserted.
A schema-1 device document stops the run with
`document rejected: migration` instead of being silently rewritten.

```sh
python3 -m py_compile scripts/manufacturing/generate_ha_payload.py
python3 scripts/manufacturing/generate_ha_payload.py --self-test
```

## Provisioning the HA profile (TASK-508, D6)

`provision_ha_device.py` is the D6 provisioning channel of the Home Assistant
profile (`docs/HA_MIGRATION_PLAN.md` §5.6, TASK-508). It installs the device
end of the mTLS profile on the lamp storage partition and nothing else:

| Device path         | Content                                               |
|---------------------|-------------------------------------------------------|
| `/cert/ca.crt`      | broker CA — the only trust anchor the device accepts  |
| `/cert/device.crt`  | device client certificate, issued by that CA          |
| `/cert/device.key`  | device client private key (never logged or committed) |
| `/config/mqtt.json` | broker document, strict `mqtt_cfg` schema v1          |

The generated document is the fixed HA contract:

```json
{"schema_version":1,"hostname":"home-assistance.local","port":8884,
 "tls_mode":"mqtts","ca_path":"/cert/ca.crt",
 "client_cert_path":"/cert/device.crt","client_key_path":"/cert/device.key",
 "client_id":"<client-id>","auth_mode":"mtls","skip_verify":false}
```

`skip_verify` is emitted as `false` (the `mqtt_cfg` validator rejects `true`
and accepts the member only as a boolean false), every path stays under
`/cert`, and the script validates the document against a Python mirror of the
`mqtt_cfg` schema v1 validators before it is written (`validate_mqtt_document`,
`components/mqtt_cfg/mqtt_cfg.c`). The device re-validates it on the next boot
with the real C validators, so a divergence between the mirror and the
firmware shows up as a `mqtt_cfg: mqtt.json rejected: …` boot log line.

`--hostname` (default `home-assistance.local`) and `--client-id` are validated
before the payload is written: the hostname check is a line-by-line
transcription of `mqtt_cfg_hostname_valid()` — leading, trailing and
consecutive dots, dash- or underscore-led and dash-ended labels, labels
without an alphanumeric, IPv6 and IPv4 literals are all rejected, and the
self-test exercises each of those cases.

## Secrets: what is printed, what is not

The script never prints, logs or embeds in an error message any key material,
token, or certificate content. Every progress line carries at most a device
path, a byte size and a SHA-256 prefix:

```
  /cert/ca.crt          2037 B  sha256:8f01c2283c62582f
  /cert/device.crt      1757 B  sha256:b701c015ce5ffc85
  /cert/device.key      1704 B  sha256:8486f8531c84b1fa
  /config/mqtt.json      255 B  sha256:bb6a91ca523ee2d1
```

Error messages name a path or an `openssl`/`esptool` exit code only. The
private key exists on the host only inside the mode-0700 temporary payload
directory, which is removed when the run ends, and inside the generated image,
which is created mode 0600. LittleFS stores no POSIX modes, so the on-device
key file carries no permission bits of its own: it is protected by the storage
partition and by flash encryption, a release gate of
`docs/PRODUCTION_SECURITY.md`. No certificate or key file belongs in this
repository: `.gitignore` refuses `*.key`/`*.pem` and the script rejects any
`--cert-dir` that resolves inside the repository tree.

## Operator material

Certificates are supplied through `--cert-dir`, an operator-local directory
outside the repository. The test material of this workspace lives in
`/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209`:

| Flag          | Default in `--cert-dir` | Installed as        |
|---------------|-------------------------|---------------------|
| `--ca-file`   | `ca.crt`                | `/cert/ca.crt`      |
| `--cert-file` | `client.crt`            | `/cert/device.crt`  |
| `--key-file`  | `client.key`            | `/cert/device.key`  |

`ca.key` and `server.key` are never read by this script — only the CA
certificate, the device certificate and the device key are inputs.

Before anything is written the script checks that each input is a non-empty
PEM file, that the CA certificate carries no private key, that the key file
does carry one, that `openssl verify` accepts the device certificate against
that CA, and that the key matches the certificate's public key
(`--skip-cert-check` bypasses the last two, for lab material only). The
verification ignores wall-clock validity (`openssl verify -no_check_time`):
the script checks the chain and the key pairing, and an expired certificate is
a broker-side handshake failure the operator sees on the device, not a
provisioning-time rejection.

## Dry run (CI, no device)

```sh
python3 scripts/manufacturing/provision_ha_device.py --dry-run \
    --cert-dir /home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209 \
    --client-id klc-kitchen-01 \
    --sample-json /tmp/hq_prov/mqtt.json
```

The dry run assembles the payload in a temporary directory, validates the
generated `mqtt.json`, prints the redacted report and touches neither the
device nor `littlefs_util`. `--sample-json` keeps the document (it carries no
secret) for inspection; keep that path outside the repository.

Without operator material, mint throwaway test material with `openssl`:

```sh
python3 scripts/manufacturing/provision_ha_device.py --dry-run \
    --generate-test-material --client-id selftest-01
```

The offline self-test — the schema-mirror rejection matrix, the redaction
guarantees and one full generated dry run — needs nothing but Python 3.10+
and `openssl`:

```sh
python3 -m py_compile scripts/manufacturing/provision_ha_device.py
python3 scripts/manufacturing/provision_ha_device.py --self-test
```

`--self-test` prints `self-test: 0 failure(s)` and exits 0 on success; any
failure prints a `FAIL …` line and exits 1. It needs neither a device, nor
`littlefs_util`, nor operator certificate material (`--generate-test-material`
mints its own with `openssl`).

Both commands run in CI: the `host-tests` job of
`.github/workflows/build.yml` carries them as the `Check the HA provisioning
tooling` step, `scripts/ci/check_migration_gates.py` asserts that the step is
present (`provision_ha_device.py --self-test`), and the step needs nothing the
runner does not already install. The self-test also covers the Python mirror of
the `mqtt_cfg_hostname_valid()` loop (leading/trailing/consecutive dots,
dash- or underscore-led and dash-ended labels, IP literals), so a divergence
from the firmware validator fails here rather than as a boot-time
`mqtt_cfg: mqtt.json rejected: …` on the device.

## Provisioning the attached device

The D6 channel is serial: the payload is packed into a LittleFS image with
the platform's `littlefs_util` and written at the `storage` partition offset
(`0x3A0000`, 384 KiB, 4096-byte blocks — `partitions.csv`).

1. **Read the current storage partition back** (outside the repository), so
   the other documents survive:

   ```sh
   python3 -m esptool --chip esp32 -p /dev/ttyUSB1 -b 460800 \
       read_flash 0x3A0000 0x60000 /tmp/klc_storage_readback.littlefs
   ```

2. **Build and write the image.** `--existing-image` unpacks that read-back
   and replaces only the four provisioning files; `/config/device.json`,
   `/config/manufacturing.json` and `/config/identity.json` are preserved:

   ```sh
   python3 scripts/manufacturing/provision_ha_device.py \
       --cert-dir /home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209 \
       --client-id klc-kitchen-01 \
       --existing-image /tmp/klc_storage_readback.littlefs \
       --storage-image /tmp/klc_ha_storage.littlefs \
       --serial-port /dev/ttyUSB1
   ```

   Stop `idf.py monitor` first: the port must be free. `--skip-flash` only
   builds the image and prints the `esptool` offset for a manual write.

3. **Verify.** Reset the device and watch the boot log: the configuration
   gate must accept the documents and the TLS gate must reach
   `verified TLS connected` instead of `X509 - Certificate verification
   failed`. A rejected document shows as `mqtt_cfg: mqtt.json rejected:` with
   a status name. Re-provisioning is idempotent: the same command with new
   material replaces all four files.

`littlefs_util` comes from the pinned platform
(`platform/hq_platform/tools/littlefs_util.c`, gitlink of this repository);
build it once and pass `--littlefs-tool /path/to/littlefs_util` when it is not
in `PATH`:

```sh
cd platform/hq_platform/tools
gcc -std=gnu99 -o /tmp/littlefs_util littlefs_util.c \
    ../third_party/littlefs/lfs.c ../third_party/littlefs/lfs_util.c \
    ../third_party/littlefs/bd/lfs_filebd.c \
    -I ../third_party/littlefs -I ../third_party/littlefs/bd
```

## Credential rotation and recovery

A device certificate is rotated by re-running this script with the new
material: the new `/cert/device.key` and `/cert/device.crt` are installed and
`/config/mqtt.json` is rewritten in the same image, so the device can never
boot with a key that does not match its certificate. That document read is
`mqtt_cfg`'s credential rotation path: `mqtt_cfg_load()` /
`mqtt_cfg_get_integration_params()` re-read and re-validate
`/config/mqtt.json` and the `/cert` paths on every boot and before every
session, so the rotated material takes effect on the next reset — no other
device state has to be cleared and no in-band enrolment step exists in this
profile.

Custody, revocation and the compromised-device procedure are recorded in
`SECURITY.md` ("Certificate provisioning and key custody").

## Boundary

`provision_ha_device.py` writes four files onto the storage partition.
`generate_ha_payload.py` rewrites one document and reads none of the
ThingsBoard records. Neither script flashes firmware, creates the CA, revokes a
certificate on the broker, or provisions Wi-Fi credentials (that is
`components/wifi_provisioning_manager`, see
`tests/wifi_provisioning_manager/README.md`).
