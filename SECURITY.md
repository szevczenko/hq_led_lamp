# Security Policy

## Supported versions

Only the latest tagged release receives security fixes.

## Reporting a vulnerability

Report security issues privately to the repository maintainers.
Do not open a public issue for a vulnerability.

## Certificate provisioning and key custody (D6)

The Home Assistant profile authenticates every device with an mTLS client
certificate (`auth_mode: "mtls"` in `/config/mqtt.json`); there is no
enrolment token and no bootstrap document. The provisioning channel is the
serial script `scripts/manufacturing/provision_ha_device.py` (D6,
`docs/HA_MIGRATION_PLAN.md` §5.6), documented in
`scripts/manufacturing/README.md`.

### Who holds what

| Material | Holder | Rules |
| --- | --- | --- |
| CA private key (`ca.key`) | the CA operator / provisioning workstation, offline or in an HSM | never on a device, never in this repository, never in a firmware image, never readable by the provisioning script |
| CA certificate (`ca.crt`) | the CA operator, and every device (`/cert/ca.crt`) | it is the single trust anchor the device accepts; it is public material but still not committed here |
| Device private key (`device.key`) | the device (`/cert/device.key`) and the issuing workstation's operator-local directory | never committed, never logged, never printed, never sent over any channel other than the physical D6 serial write; LittleFS stores no POSIX modes, so on the device it is protected only by the storage partition and by flash encryption (`docs/PRODUCTION_SECURITY.md`) |
| Device certificate (`device.crt`) | the device (`/cert/device.crt`) | public material; issued per device, never shared between devices |
| Broker document (`/config/mqtt.json`) | the device | contains no secret: hostname, port, `/cert` paths, client ID, `auth_mode`, `skip_verify: false` |

The provisioning script consumes an **operator-local** certificate directory
passed as `--cert-dir` (for example
`/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209`) and refuses a
directory that resolves inside this repository. No certificate or key path is
ever taken from a committed file, and no certificate or key file is tracked
by git (`.gitignore` refuses `*.key` and `*.pem`).

### How device certificates are issued

1. The CA operator keeps `ca.key` outside the repository and off the device.
2. For each device, a key pair and a CSR are produced on the provisioning
   workstation (or in the HSM) — the private key never leaves that machine.
3. The CA signs the CSR with `ca.key` into a device certificate; one
   certificate per device, never a shared certificate.
4. The provisioning script verifies `openssl verify` against the CA and that
   the key matches the certificate, then installs `/cert/ca.crt`,
   `/cert/device.crt`, `/cert/device.key` and `/config/mqtt.json` over the D6
   channel in one storage image.
5. The device validates `/config/mqtt.json` with the `mqtt_cfg` schema v1
   validators at boot; a rejected document fails the configuration gate and
   keeps the lamp off.

### Keys are never committed or logged

- No certificate, private key or token content appears in the script's
  progress output, log lines or error messages: only device paths, byte
  sizes and SHA-256 prefixes are printed.
- Failure messages name a path or a tool exit code, never file content.
- The private key exists on the host only in a mode-`0700` temporary payload
  directory that is deleted when the run ends.
- Do not paste key material or certificate content into task records, issues,
  commit messages, CI artifacts or chat transcripts.

### Rotating a compromised device credential

A device credential is compromised when its private key, its certificate or
the provisioning workstation holding them is exposed, or when the device is
lost.

1. **Revoke at the broker.** Remove the device certificate from the broker's
   accepted client credentials so the old certificate can no longer open an
   mTLS session. The device then fails the handshake, stays fail-off and
   parks in the safe-off state — the correct state for a compromised unit.
2. **Issue a new device key and certificate** from the CA (§"How device
   certificates are issued"). Never re-use the old key.
3. **Re-provision over the D6 channel** with
   `scripts/manufacturing/provision_ha_device.py`, passing the new material
   and an `--existing-image` read-back so `/config/device.json`,
   `/config/manufacturing.json` and `/config/identity.json` survive. The
   image replaces `/cert/device.key`, `/cert/device.crt`, `/cert/ca.crt` and
   rewrites `/config/mqtt.json`.
4. **Reset the device.** `mqtt_cfg` re-reads and re-validates
   `/config/mqtt.json` and the `/cert` paths on the next boot and hands them
   to the single verified session, so the rotated material takes effect with
   no further device state change. This document re-read is the credential
   rotation path referenced by TASK-508.
5. **Record the rotation** in the operator log (device identity, date, new
   certificate serial) — never the key or certificate content.

If the CA key itself is compromised, every device certificate it signed is
suspect: generate a new CA, re-provision every device over the D6 channel and
update the broker trust anchor. If a device cannot be re-provisioned (in the
field, no serial access), it must be treated as untrusted and replaced — the
HA profile deliberately has no in-band re-enrolment path (risk R3/R8 in
`docs/HA_MIGRATION_PLAN.md`).

## Known constraints

- Wi-Fi credentials and MQTT configuration are stored in plaintext on
  the device filesystem. Physical access to flash is a known risk.
  Flash encryption will be evaluated before production deployment, which is
  gated on the release checks in `docs/PRODUCTION_SECURITY.md` (key and image
  ownership, device provisioning, fuse sequence) and on stage 8 of
  `FIRMWARE_PRODUCTION_READINESS_PLAN.md`.

- Development CA roots must never appear in production firmware images.

- Private keys, access tokens, and provisioning secrets must never be
  logged, committed to version control, or included in CI artifacts.
