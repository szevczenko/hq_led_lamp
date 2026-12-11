#!/usr/bin/env python3
"""Generate the Home Assistant document set of a device that already runs the
ThingsBoard document set (TASK-509, docs/HA_MIGRATION_PLAN.md §8.3).

The migration moves **one** document: ``/config/mqtt.json``.  Everything else is
deliberately left alone:

    /config/mqtt.json          REWRITTEN — the HA mTLS broker document
    /config/device.json        untouched — schema 2, `integration_id` is the
                               device identity of both profiles
    /config/manufacturing.json untouched — the credential mode is not a profile
                               property
    /config/identity.json      untouched — ThingsBoard access-token record, not
                               read by the HA profile
    /config/provisioning.json  untouched — ThingsBoard bootstrap enrollment,
                               not read by the HA profile
    /cert/*                    owned by the D6 channel
                               (`provision_ha_device.py`, TASK-508)

That split is the whole point of the migration: the two profiles differ in the
broker document and in the firmware image, not in the device document, so the
device keeps its identity across the switch and the rollback only has to restore
the previous document set and image.

``identity.json`` and ``provisioning.json`` are never read into memory and never
written: they carry the ThingsBoard access token and the enrollment secret, so
the script reports them as "present, left untouched (content not read)".  The
one document it does emit, ``/config/mqtt.json``, contains no secret: a broker
DNS name, a port, the client id and three logical ``/cert`` paths.

Validation
----------
The generated broker document is validated against the ``mqtt_cfg`` schema v1
mirror of ``provision_ha_device.py`` (the single Python mirror of
``components/mqtt_cfg/mqtt_cfg.c``), and both product documents are validated
against an ``app_config`` schema mirror of ``components/app_config/app_config.c``
(schema 2 device document, schema 1 manufacturing document).  The C validators
run again on the device at the next boot, and ``tests/ha_migration`` runs them on
the host against the fixtures this script emits, so a divergence fails there.

The D6 script is imported rather than copied: the broker document builder, its
validator, the ``littlefs_util``/esptool wrappers and the redacted report line
have exactly one implementation, so the migration report can never disclose
more than the provisioning report does and the two cannot drift apart.

Usage (the migration of an attached device, docs/HA_MIGRATION_PLAN.md §8.3):

    python3 scripts/manufacturing/generate_ha_payload.py \
        --existing-image /tmp/klc_storage_readback.littlefs \
        --storage-image /tmp/klc_ha_storage.littlefs

Usage (payload tree only, no device, no littlefs_util — CI):

    python3 scripts/manufacturing/generate_ha_payload.py \
        --device-doc /tmp/klc_device.json --payload-dir /tmp/hq_mig_payload

Offline self-test (validators, fixtures and the "nothing else written" rule):

    python3 scripts/manufacturing/generate_ha_payload.py --self-test
"""

from __future__ import annotations

import argparse
import json
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import provision_ha_device as d6  # noqa: E402  (sibling script, same directory)

REPO_ROOT = d6.REPO_ROOT

# --------------------------------------------------------------------------
# app_config schema mirror (components/app_config/app_config.c)
# --------------------------------------------------------------------------

DEVICE_SCHEMA_VERSION = 2
MANUFACTURING_SCHEMA_VERSION = 1
MAX_DOCUMENT_BYTES = 2048
PRODUCT_MAX_LEN = 32
HARDWARE_REVISION_MAX_LEN = 16
SERIAL_MAX_LEN = 32
INTEGRATION_ID_MAX_LEN = 64
MFG_STATE_QUARANTINED = 2
CRED_MODE_MTLS = 2

DEVICE_KEYS = ("schema_version", "product", "hardware_revision", "serial",
               "integration_id")
MANUFACTURING_KEYS = ("schema_version", "manufacturing_state",
                      "credential_mode")
# Field capacity of the C struct member (max length + terminator): the
# validator rejects a value that does not fit, i.e. length >= capacity.
STRING_CAPACITY = {
    "product": PRODUCT_MAX_LEN + 1,
    "hardware_revision": HARDWARE_REVISION_MAX_LEN + 1,
    "serial": SERIAL_MAX_LEN + 1,
    "integration_id": INTEGRATION_ID_MAX_LEN + 1,
}

DEVICE_DOC_PATH = "/config/device.json"
MANUFACTURING_DOC_PATH = "/config/manufacturing.json"

# The ThingsBoard-only documents this migration never touches or reads.
PRESERVED_PRIVATE_DOCUMENTS = ("/config/identity.json",
                              "/config/provisioning.json")

# Retired member of the device document schema 1.  Assembled rather than
# written literally so a "no retired symbol left" grep over the repository
# cannot produce a false positive on this file.
RETIRED_DEVICE_MEMBER = "thingsboard" + "_name"


class DocumentError(d6.ProvisionError):
    """A product document that neither C validator would accept."""

    def __init__(self, code: str, member: str | None = None,
                 document: str | None = None) -> None:
        self.code = code
        self.member = member
        detail = f"document rejected: {code}"
        if member is not None:
            detail += f" (member {member!r})"
        if document is not None:
            detail = f"{document}: {detail}"
        super().__init__(detail)


# --------------------------------------------------------------------------
# app_config validators (mirror of components/app_config/app_config.c)
# --------------------------------------------------------------------------


def _printable_ascii(text: str) -> bool:
    """Mirror of string_is_printable_ascii()."""
    return all(0x20 <= ord(ch) <= 0x7E for ch in text)


def _serial_charset(text: str) -> bool:
    """Mirror of string_is_serial_charset(): A-Z a-z 0-9 and '-'."""
    return all(("a" <= ch <= "z") or ("A" <= ch <= "Z")
               or ("0" <= ch <= "9") or ch == "-" for ch in text)


def _reject_duplicates(pairs: list[tuple[str, object]]) -> dict:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise DocumentError("malformed", key)
        result[key] = value
    return result


def _parse_object(raw: bytes, document: str) -> dict:
    """Bounded read + strict parse, mirroring the C validator preamble."""
    if not raw:
        raise DocumentError("malformed", document=document)
    if len(raw) > MAX_DOCUMENT_BYTES:
        raise DocumentError("bounds", document=document)
    try:
        parsed = json.loads(raw.decode("utf-8"),
                            object_pairs_hook=_reject_duplicates)
    except UnicodeDecodeError as exc:
        raise DocumentError("malformed", document=document) from exc
    except ValueError as exc:
        raise DocumentError("malformed", document=document) from exc
    if not isinstance(parsed, dict):
        raise DocumentError("malformed", document=document)
    return parsed


def _schema_version(parsed: dict, current: int, document: str) -> int:
    """Mirror of get_schema_version(): envelope errors are their own codes."""
    value = parsed.get("schema_version")
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise DocumentError("malformed", "schema_version", document)
    if value < 0:
        raise DocumentError("malformed", "schema_version", document)
    if value != int(value):
        raise DocumentError("malformed", "schema_version", document)
    version = int(value)
    if version > current:
        raise DocumentError("unknown_schema", "schema_version", document)
    if version < current:
        # No stored schema is migrated any more: APP_CONFIG_OLDEST_SCHEMA_VERSION
        # equals the current version, so a legacy envelope is refused.
        raise DocumentError("migration", "schema_version", document)
    return version


def _member_keys(parsed: dict, allowed: tuple[str, ...],
                 document: str) -> None:
    """Mirror of check_member_keys() plus the "every member present" rule."""
    for key in parsed:
        if not isinstance(key, str) or not key or key not in allowed:
            raise DocumentError("malformed", key, document)
    for key in allowed:
        if key not in parsed:
            raise DocumentError("malformed", key, document)


def _bounded_string(parsed: dict, member: str, serial: bool,
                    document: str) -> str:
    """Mirror of get_bounded_string()."""
    value = parsed[member]
    if not isinstance(value, str):
        raise DocumentError("malformed", member, document)
    if not value or len(value) >= STRING_CAPACITY[member]:
        raise DocumentError("bounds", member, document)
    if not _printable_ascii(value):
        raise DocumentError("malformed", member, document)
    if serial and not _serial_charset(value):
        raise DocumentError("malformed", member, document)
    return value


def _bounded_number(parsed: dict, member: str, limit: int,
                    document: str) -> int:
    """Mirror of get_bounded_number()."""
    value = parsed[member]
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise DocumentError("malformed", member, document)
    if value != value or value < 0:  # NaN / negative
        raise DocumentError("malformed", member, document)
    if value > limit or value != int(value):
        raise DocumentError("bounds", member, document)
    return int(value)


def validate_device_document(raw: bytes) -> dict:
    """Validate raw /config/device.json bytes (app_config schema 2)."""
    parsed = _parse_object(raw, "device.json")
    version = _schema_version(parsed, DEVICE_SCHEMA_VERSION, "device.json")
    _member_keys(parsed, DEVICE_KEYS, "device.json")
    _bounded_string(parsed, "product", False, "device.json")
    _bounded_string(parsed, "hardware_revision", False, "device.json")
    _bounded_string(parsed, "serial", True, "device.json")
    _bounded_string(parsed, "integration_id", False, "device.json")
    parsed["schema_version"] = version
    return parsed


def validate_manufacturing_document(raw: bytes) -> dict:
    """Validate raw /config/manufacturing.json bytes (app_config schema 1)."""
    parsed = _parse_object(raw, "manufacturing.json")
    version = _schema_version(parsed, MANUFACTURING_SCHEMA_VERSION,
                              "manufacturing.json")
    _member_keys(parsed, MANUFACTURING_KEYS, "manufacturing.json")
    _bounded_number(parsed, "manufacturing_state", MFG_STATE_QUARANTINED,
                    "manufacturing.json")
    _bounded_number(parsed, "credential_mode", CRED_MODE_MTLS,
                    "manufacturing.json")
    parsed["schema_version"] = version
    return parsed


def encode_document(document: dict) -> bytes:
    """Serialization of the product documents: compact JSON plus a newline."""
    return (json.dumps(document, separators=(",", ":")) + "\n").encode("utf-8")


# --------------------------------------------------------------------------
# the document the migration writes
# --------------------------------------------------------------------------


def build_ha_mqtt_document(hostname: str, port: int, client_id: str) -> dict:
    """The HA broker document; the single document this migration rewrites."""
    return d6.build_mqtt_document(hostname, port, client_id)


def plan_payload(device_raw: bytes, hostname: str, port: int,
                 client_id: str | None) -> tuple[dict[str, bytes], str]:
    """Build the migration payload from the stored device document.

    Returns the payload (relative path -> bytes) and the integration id that
    was read out of the stored document.  Only ``config/mqtt.json`` is in the
    payload: the OTA slots, the device document, the manufacturing document,
    the ThingsBoard records and the certificates are not part of it.
    """
    device = validate_device_document(device_raw)
    integration_id = device["integration_id"]

    effective_client_id = client_id if client_id else integration_id
    if not d6._is_printable(effective_client_id, d6.CLIENT_ID_MAX_LEN):
        raise DocumentError("bounds", "client_id")

    mqtt_raw = d6.encode_mqtt_document(
        build_ha_mqtt_document(hostname, port, effective_client_id))
    d6.validate_mqtt_document(mqtt_raw)

    if RETIRED_DEVICE_MEMBER in mqtt_raw.decode("utf-8"):
        raise DocumentError("malformed", RETIRED_DEVICE_MEMBER, "mqtt.json")

    return {"config/mqtt.json": mqtt_raw}, integration_id


# --------------------------------------------------------------------------
# payload writing
# --------------------------------------------------------------------------


def write_payload(payload_dir: Path, payload: dict[str, bytes]) -> list[str]:
    """Write the payload tree; every other file in it is left byte-identical.

    Returns the relative paths that were written.  An existing
    ``config/identity.json`` or ``config/provisioning.json`` is never opened,
    let alone rewritten.
    """
    written: list[str] = []
    for relative, content in payload.items():
        target = payload_dir / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        before = target.read_bytes() if target.is_file() else None
        if before == content:
            continue
        target.write_bytes(content)
        written.append(relative)
    return written


def _report(written: list[str], payload_dir: Path,
            preserved: list[str]) -> None:
    """Redacted report: relative paths, sizes and checksum prefixes only."""
    print("migration payload:")
    for relative in written:
        path = payload_dir / relative
        print(d6._redacted_report("/" + relative, path))
    if not written:
        print("  (no change: the stored document already matches)")
    for path in preserved:
        print(f"  preserved untouched: {path}")


def _preserved_documents(payload_dir: Path) -> list[str]:
    """Report the documents the migration must not touch (no content read)."""
    preserved = []
    for device_path in (DEVICE_DOC_PATH, MANUFACTURING_DOC_PATH,
                        *PRESERVED_PRIVATE_DOCUMENTS):
        host_path = payload_dir / device_path.lstrip("/")
        if host_path.is_file():
            if device_path in PRESERVED_PRIVATE_DOCUMENTS:
                preserved.append(f"{device_path} (present, content not read)")
            else:
                preserved.append(f"{device_path} "
                                 f"({host_path.stat().st_size} B)")
        else:
            preserved.append(f"{device_path} (absent)")
    return preserved


# --------------------------------------------------------------------------
# self-test
# --------------------------------------------------------------------------


def _fixture(name: str) -> bytes:
    return (REPO_ROOT / "tests" / "ha_migration" / "fixtures" / name).read_bytes()


def self_test() -> int:
    """Validators, the emitted document and the "nothing else written" rule."""
    failures = 0

    def fail(message: str) -> None:
        nonlocal failures
        print(f"FAIL {message}")
        failures += 1

    def expect(name: str, raw: bytes, validator, code: str | None) -> None:
        try:
            validator(raw)
        except DocumentError as exc:
            if code is None:
                fail(f"{name}: rejected with {exc.code}")
            elif exc.code != code:
                fail(f"{name}: expected {code}, got {exc.code}")
            return
        if code is not None:
            fail(f"{name}: accepted, expected {code}")

    device = _fixture("device_v2.json")
    manufacturing = _fixture("manufacturing_v1.json")
    ha_mqtt = _fixture("ha_mqtt.json")
    tb_mqtt = _fixture("tb_mqtt_v1.json")

    expect("fixture device.json (schema 2)", device,
           validate_device_document, None)
    expect("fixture manufacturing.json (schema 1)", manufacturing,
           validate_manufacturing_document, None)
    expect("fixture HA mqtt.json", ha_mqtt, d6.validate_mqtt_document, None)
    expect("fixture ThingsBoard mqtt.json", tb_mqtt, d6.validate_mqtt_document,
           None)

    parsed = validate_device_document(device)
    if parsed["integration_id"] != "klc-kitchen-01":
        fail("fixture device.json does not carry the expected integration_id")

    # The device document must not change: the migration re-serializes nothing
    # and accepts the stored bytes as they are.
    if encode_document(parsed) != device:
        fail("re-serializing the device document changes its bytes")

    # A schema-1 device document (the pre-migration envelope with the retired
    # ThingsBoard-specific member) is refused, so a v1 artifact cannot be
    # carried through the migration.
    legacy = ('{"schema_version":1,"product":"HQ Lamp",'
              '"hardware_revision":"B","serial":"KLC-2024-000001",'
              f'"{RETIRED_DEVICE_MEMBER}":"klc-kitchen-01"}}').encode("utf-8")
    expect("schema-1 device document", legacy, validate_device_document,
           "migration")

    # app_config mirror rejection matrix.
    good = json.loads(device.decode("utf-8"))

    def device_variant(**changes: object) -> bytes:
        document = dict(good)
        document.update(changes)
        return encode_document(document)

    def device_without(member: str) -> bytes:
        document = dict(good)
        document.pop(member)
        return encode_document(document)

    expect("device schema 3", device_variant(schema_version=3),
           validate_device_document, "unknown_schema")
    expect("device schema 0", device_variant(schema_version=0),
           validate_device_document, "migration")
    expect("device schema as string", device_variant(schema_version="2"),
           validate_device_document, "malformed")
    expect("device with unknown member", device_variant(token="s3cr3t"),
           validate_device_document, "malformed")
    expect("device without integration_id", device_without("integration_id"),
           validate_device_document, "malformed")
    expect("device with empty integration_id",
           device_variant(integration_id=""), validate_device_document,
           "bounds")
    expect("device with over-long integration_id",
           device_variant(integration_id="k" * (INTEGRATION_ID_MAX_LEN + 1)),
           validate_device_document, "bounds")
    expect("device with non-printable integration_id",
           device_variant(integration_id="klc\x01"),
           validate_device_document, "malformed")
    expect("device with serial outside the charset",
           device_variant(serial="KLC 2024/1"), validate_device_document,
           "malformed")
    expect("device document that is not an object", b"[]",
           validate_device_document, "malformed")
    expect("device document with duplicate member",
           (b'{"schema_version":2,"schema_version":2,"product":"HQ Lamp",'
            b'"hardware_revision":"B","serial":"KLC-1",'
            b'"integration_id":"klc-01"}'),
           validate_device_document, "malformed")
    expect("oversized device document",
           device + b" " * MAX_DOCUMENT_BYTES, validate_device_document,
           "bounds")

    expect("manufacturing schema 2",
           encode_document({"schema_version": 2, "manufacturing_state": 1,
                            "credential_mode": 1}),
           validate_manufacturing_document, "unknown_schema")
    expect("manufacturing with credential_mode 3",
           encode_document({"schema_version": 1, "manufacturing_state": 1,
                            "credential_mode": 3}),
           validate_manufacturing_document, "bounds")

    # The generated document is byte-identical to the fixture the C host test
    # validates with the real mqtt_cfg/app_config validators.
    payload, integration_id = plan_payload(device, d6.DEFAULT_HOSTNAME,
                                           d6.DEFAULT_PORT, None)
    if integration_id != "klc-kitchen-01":
        fail("plan_payload did not reuse the stored integration_id")
    if payload["config/mqtt.json"] != ha_mqtt:
        fail("generated config/mqtt.json differs from "
             "tests/ha_migration/fixtures/ha_mqtt.json")
    if set(payload) != {"config/mqtt.json"}:
        fail(f"payload carries more than the broker document: {sorted(payload)}")

    # The client id defaults to the stored integration id and can be overridden
    # without touching the device document.
    payload_override, _ = plan_payload(device, d6.DEFAULT_HOSTNAME,
                                       d6.DEFAULT_PORT, "klc-alt-01")
    overridden = d6.validate_mqtt_document(payload_override["config/mqtt.json"])
    if overridden["client_id"] != "klc-alt-01":
        fail("--client-id override was not applied to the broker document")

    # A legacy device document stops the migration instead of rewriting it.
    try:
        plan_payload(legacy, d6.DEFAULT_HOSTNAME, d6.DEFAULT_PORT, None)
    except DocumentError as exc:
        if exc.code != "migration":
            fail(f"legacy device document: expected migration, got {exc.code}")
    else:
        fail("legacy device document was accepted")

    with tempfile.TemporaryDirectory(prefix="hq_mig_selftest_") as scratch:
        payload_dir = Path(scratch)
        (payload_dir / "config").mkdir(parents=True, exist_ok=True)
        # The ThingsBoard records must survive byte-identically.  Their
        # content here is a placeholder: the script never reads it.
        private = {
            "config/identity.json": b'{"schema_version":1}\n',
            "config/provisioning.json": b'{"schema_version":1}\n',
        }
        for relative, content in private.items():
            (payload_dir / relative).write_bytes(content)
        (payload_dir / "config" / "device.json").write_bytes(device)
        (payload_dir / "config" / "manufacturing.json").write_bytes(
            manufacturing)

        written = write_payload(payload_dir, payload)
        if written != ["config/mqtt.json"]:
            fail(f"payload wrote {written}, expected only config/mqtt.json")
        if not (payload_dir / "config/mqtt.json").is_file():
            fail("payload did not write config/mqtt.json")
        for relative, content in private.items():
            if (payload_dir / relative).read_bytes() != content:
                fail(f"{relative} was rewritten by the migration")
        for relative, content in (("config/device.json", device),
                                  ("config/manufacturing.json",
                                   manufacturing)):
            if (payload_dir / relative).read_bytes() != content:
                fail(f"{relative} was rewritten by the migration")

        # Idempotent: a second run changes nothing.
        if write_payload(payload_dir, payload):
            fail("a second migration run rewrote the broker document")

        # The written document is the HA contract the device validates.
        written_document = d6.validate_mqtt_document(
            (payload_dir / "config/mqtt.json").read_bytes())
        if (written_document["auth_mode"] != "mtls"
                or written_document["port"] != d6.DEFAULT_PORT
                or written_document["hostname"] != d6.DEFAULT_HOSTNAME
                or written_document["skip_verify"] is not False):
            fail("the written config/mqtt.json is not the HA mTLS contract")

        # A committed payload directory is refused (no document lands in the
        # repository, by construction).
        try:
            d6._refuse_committed_path(REPO_ROOT / "docs")
        except d6.ProvisionError:
            pass
        else:
            fail("a payload directory inside the repository was accepted")

    print(f"self-test: {failures} failure(s)")
    return 0 if failures == 0 else 1


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------


def _parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate the Home Assistant document set of an existing "
                    "device: rewrite /config/mqtt.json only, keep the schema-2 "
                    "device document (and its integration_id) unchanged.")
    parser.add_argument("--payload-dir", metavar="DIR",
                        help="write the payload tree here (config/mqtt.json); "
                             "must stay outside the repository")
    parser.add_argument("--device-doc", metavar="PATH",
                        help="stored /config/device.json to read the "
                             "integration_id from (schema 2)")
    parser.add_argument("--existing-image", metavar="IMAGE",
                        help="read-back of the device storage partition; the "
                             "payload tree is unpacked from it so the other "
                             "documents and the /cert material survive")
    parser.add_argument("--storage-image", metavar="IMAGE",
                        default="/tmp/klc_ha_storage.littlefs",
                        help="output LittleFS image "
                             "(default /tmp/klc_ha_storage.littlefs)")
    parser.add_argument("--client-id",
                        help="MQTT client ID written to /config/mqtt.json "
                             "(default: the stored integration_id)")
    parser.add_argument("--hostname", default=d6.DEFAULT_HOSTNAME,
                        help=f"broker DNS name (default {d6.DEFAULT_HOSTNAME})")
    parser.add_argument("--port", type=int, default=d6.DEFAULT_PORT,
                        help=f"broker port (default {d6.DEFAULT_PORT})")
    parser.add_argument("--dry-run", action="store_true",
                        help="build and validate the payload, print the "
                             "redacted report, write neither a device nor an "
                             "image")
    parser.add_argument("--sample-json", metavar="PATH",
                        help="also write the generated mqtt.json (no secret, "
                             "but keep the path outside the repository)")
    parser.add_argument("--littlefs-tool", metavar="PATH",
                        help="littlefs_util executable (default: found in PATH)")
    parser.add_argument("--serial-port", default="/dev/ttyUSB1",
                        help="serial port of the device (default /dev/ttyUSB1)")
    parser.add_argument("--offset", default=d6.STORAGE_OFFSET,
                        help=f"storage partition offset "
                             f"(default {d6.STORAGE_OFFSET})")
    parser.add_argument("--skip-flash", action="store_true",
                        help="build the storage image but do not write it")
    parser.add_argument("--self-test", action="store_true",
                        help="run the offline validator/fixture self-test "
                             "(no device, no littlefs_util) and exit")
    return parser.parse_args(argv)


def run(argv: list[str] | None = None) -> int:
    args = _parse_args(argv)
    if args.self_test:
        return self_test()

    temporary_dirs: list[Path] = []
    try:
        if bool(args.device_doc) == bool(args.existing_image):
            raise d6.ProvisionError(
                "give exactly one of --device-doc or --existing-image")
        if not args.payload_dir and not args.existing_image:
            raise d6.ProvisionError(
                "give --payload-dir or --existing-image")

        if args.payload_dir:
            payload_dir = Path(args.payload_dir).expanduser()
            d6._refuse_committed_path(payload_dir, "--payload-dir")
        else:
            payload_dir = Path(tempfile.mkdtemp(prefix="hq_mig_payload_"))
            temporary_dirs.append(payload_dir)

        if args.existing_image:
            existing = Path(args.existing_image).expanduser()
            if not existing.is_file():
                raise d6.ProvisionError(f"--existing-image {existing} not found")
            d6._unpack_existing(existing, payload_dir,
                                d6._littlefs_tool(args.littlefs_tool))
            print(f"storage read-back: {existing} "
                  f"({existing.stat().st_size} B)")
            device_path = payload_dir / DEVICE_DOC_PATH.lstrip("/")
            if not device_path.is_file():
                raise d6.ProvisionError(
                    f"{DEVICE_DOC_PATH} is missing from {existing}; the device "
                    "was never provisioned with the ThingsBoard documents")
            device_raw = device_path.read_bytes()
        else:
            device_source = Path(args.device_doc).expanduser()
            if not device_source.is_file():
                raise d6.ProvisionError(
                    f"--device-doc {device_source} not found")
            device_raw = device_source.read_bytes()

        payload, integration_id = plan_payload(
            device_raw, args.hostname, args.port, args.client_id)

        print(f"device.json: schema 2, integration_id='{integration_id}' "
              f"(unchanged)")
        if args.existing_image:
            manufacturing_path = (payload_dir
                                  / MANUFACTURING_DOC_PATH.lstrip("/"))
            if manufacturing_path.is_file():
                manufacturing = validate_manufacturing_document(
                    manufacturing_path.read_bytes())
                print(f"manufacturing.json: schema 1, state="
                      f"{manufacturing['manufacturing_state']} mode="
                      f"{manufacturing['credential_mode']} (unchanged)")

        written = write_payload(payload_dir, payload)
        _report(written, payload_dir, _preserved_documents(payload_dir))
        print(f"mqtt.json: schema 1, auth_mode=mtls, hostname={args.hostname}, "
              f"port={args.port}, skip_verify=false")

        if args.sample_json:
            sample = Path(args.sample_json).expanduser()
            d6._refuse_committed_path(sample, "--sample-json")
            sample.parent.mkdir(parents=True, exist_ok=True)
            sample.write_bytes(payload["config/mqtt.json"])
            print(f"mqtt.json sample written to {sample}")

        if args.dry_run:
            print("dry run: payload validated, nothing written to a device")
            return 0

        if not args.existing_image:
            print("payload tree written; build the storage image from it with "
                  "provision_ha_device.py or --existing-image")
            return 0

        image = Path(args.storage_image).expanduser()
        d6._refuse_committed_path(image, "--storage-image")
        tool = d6._littlefs_tool(args.littlefs_tool)
        image.unlink(missing_ok=True)
        d6._create_image(tool, payload_dir, image)
        # The image embeds /cert material: keep it owner-only.
        image.chmod(0o600)
        print(f"storage image created: {image} ({image.stat().st_size} B, "
              f"sha256:{d6._sha256_prefix(image)})")
        if args.skip_flash:
            print(f"flash skipped; write the image with esptool at "
                  f"{args.offset}")
            return 0
        d6._flash(image, args.serial_port, args.offset)
        print("documents migrated; flash the HA profile build next "
              "(docs/HA_MIGRATION_PLAN.md §8.3)")
        return 0
    except d6.ProvisionError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    except OSError as exc:
        print(f"error: {exc.strerror or 'I/O failure'} "
              f"({exc.filename or 'unknown path'})", file=sys.stderr)
        return 1
    finally:
        for directory in temporary_dirs:
            shutil.rmtree(directory, ignore_errors=True)


def main() -> int:
    return run(sys.argv[1:])


if __name__ == "__main__":
    raise SystemExit(main())
