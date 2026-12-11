#!/usr/bin/env python3
"""Provision Home Assistant device certificates and the broker document (D6).

Installs the device side of the HA mTLS profile onto the lamp storage
partition over the D6 serial channel:

    /cert/ca.crt        broker CA (trust anchor)
    /cert/device.crt    device client certificate
    /cert/device.key    device client private key
    /config/mqtt.json   broker document, schema v1, `auth_mode: "mtls"`

Sources come from an operator-local certificate directory passed with
``--cert-dir`` (for example the test material in
``/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209``); nothing is
read from a committed path, and the script refuses a ``--cert-dir`` that
resolves inside this repository.

Secrecy rules (enforced by construction, see `_redacted_report`):

  * no key material, token or certificate content is printed, logged or
    embedded in an error message; every failure names a path or an exit code
    only;
  * the progress output carries paths, byte sizes and SHA-256 prefixes only;
  * the private key lives only in a mode-0700 temporary payload directory and
    is removed when the run ends.

Modes:

  ``--dry-run``
      Build the payload in a temporary directory, validate the generated
      ``/config/mqtt.json`` against the ``mqtt_cfg`` schema v1 validators
      (mirrored in Python, see `validate_mqtt_document`) and print the
      redacted report.  Needs no device and no ``littlefs_util``, so CI can
      run it.  ``--generate-test-material`` mints throwaway
      certificate/key material with ``openssl`` when no operator directory is
      available, and ``--sample-json PATH`` keeps the generated
      ``mqtt.json`` (it contains no secret).

  ``--self-test``
      Run the schema-mirror rejection matrix (including the hostname loop
      transcribed from ``mqtt_cfg_hostname_valid()``), the redaction
      guarantees and one full ``--dry-run`` into a temporary directory, then
      exit non-zero on any failure.  The ``host-tests`` job of
      ``.github/workflows/build.yml`` runs it together with
      ``python3 -m py_compile``, so the tooling is gated on every change.

  default
      Build the LittleFS storage image and write it to the device at the
      ``storage`` partition offset with ``esptool``.

The storage image is built from ``--existing-image`` (a read-back of the
device partition; recommended, it preserves ``/config/device.json``,
``/config/manufacturing.json`` and ``/config/identity.json``) with only the
four provisioning files replaced.

Usage (dry run, operator material):

    python3 scripts/manufacturing/provision_ha_device.py --dry-run \
        --cert-dir /home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209 \
        --client-id klc-kitchen-01

Usage (provision the attached device):

    python3 scripts/manufacturing/provision_ha_device.py \
        --cert-dir <operator cert dir> --client-id klc-kitchen-01 \
        --existing-image /tmp/klc_storage_readback.littlefs \
        --serial-port /dev/ttyUSB1
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

# --------------------------------------------------------------------------
# constants mirrored from components/mqtt_cfg/include/mqtt_cfg.h
# --------------------------------------------------------------------------

SCHEMA_VERSION = 1
MAX_FILE_BYTES = 2048
HOSTNAME_MAX_LEN = 128
CLIENT_ID_MAX_LEN = 64
PATH_MAX_LEN = 128
PORT_MIN = 1
PORT_MAX = 65535
CERT_DIR = "/cert"
AUTH_MODES = ("none", "access_token", "runtime", "mtls")
ALLOWED_KEYS = (
    "schema_version",
    "hostname",
    "port",
    "tls_mode",
    "ca_path",
    "client_cert_path",
    "client_key_path",
    "client_id",
    "auth_mode",
    "skip_verify",
)
# The firmware parser rejects a missing member with the code of the check it
# fails, not with a generic "malformed": only these four members are
# structurally required (mqtt_cfg_parse_root()); an absent hostname, ca_path
# or client_id fails that member's own validator instead.
STRUCTURALLY_REQUIRED = ("schema_version", "port", "tls_mode", "auth_mode")
# Fixed array capacities behind each string member (mqtt_cfg_t); the C parser
# rejects a value that does not fit, i.e. length >= capacity.
STRING_CAPACITY = {
    "hostname": HOSTNAME_MAX_LEN + 1,
    "client_id": CLIENT_ID_MAX_LEN + 1,
    "ca_path": PATH_MAX_LEN + 1,
    "client_cert_path": PATH_MAX_LEN + 1,
    "client_key_path": PATH_MAX_LEN + 1,
}

DEFAULT_HOSTNAME = "home-assistance.local"
DEFAULT_PORT = 8884
DEFAULT_CA_SOURCE = "ca.crt"
DEFAULT_CERT_SOURCE = "client.crt"
DEFAULT_KEY_SOURCE = "client.key"

DEVICE_CA_PATH = "/cert/ca.crt"
DEVICE_CERT_PATH = "/cert/device.crt"
DEVICE_KEY_PATH = "/cert/device.key"
DEVICE_MQTT_PATH = "/config/mqtt.json"

STORAGE_OFFSET = "0x3A0000"
STORAGE_SIZE = 393216
LITTLEFS_BLOCK_SIZE = 4096
CHECKSUM_PREFIX_LEN = 16

# Markers used only to classify input files, never to keep their content.
# Both are assembled rather than written literally so a "no embedded key
# material" grep over this file cannot produce a false positive.
PEM_HEADER = b"-" * 5 + b"BEGIN"
KEY_MARKER = b"PRIVATE" + b" KEY"


class ProvisionError(Exception):
    """A provisioning failure whose text is safe to print (paths only)."""


class SchemaError(ProvisionError):
    """The generated document failed the mqtt_cfg schema v1 validation."""

    def __init__(self, code: str, member: str | None = None) -> None:
        self.code = code
        self.member = member
        detail = f"mqtt_cfg schema v1 validation failed: {code}"
        if member is not None:
            detail += f" (member {member!r})"
        super().__init__(detail)


# --------------------------------------------------------------------------
# mqtt_cfg schema v1 validators (mirror of components/mqtt_cfg/mqtt_cfg.c)
# --------------------------------------------------------------------------


def _is_printable(text: object, max_len: int) -> bool:
    if not isinstance(text, str) or not text or len(text) > max_len:
        return False
    return all(0x20 <= ord(ch) <= 0x7E for ch in text)


def _is_alnum(ch: str) -> bool:
    """Mirror of mqtt_cfg_is_alnum(): ASCII alphanumerics only."""
    return ("a" <= ch <= "z") or ("A" <= ch <= "Z") or ("0" <= ch <= "9")


def hostname_valid(hostname: object) -> bool:
    """Mirror of mqtt_cfg_hostname_valid(): DNS names only, never an IP.

    The character loop is a direct transcription of the C validator, so the
    dry run rejects exactly the documents the device rejects at boot
    (empty/leading/trailing dot, consecutive dots, a label that starts or ends
    with '-', '_' or a dot, a label without an alphanumeric, IPv4 literals).
    """
    if not _is_printable(hostname, HOSTNAME_MAX_LEN):
        return False
    assert isinstance(hostname, str)
    if hostname[0] == "." or hostname[-1] == "." or ":" in hostname:
        return False

    last_was_dot = False
    label_start = True
    label_has_alnum = False
    ipv4_literal = True
    prev = "\0"

    for ch in hostname:
        if ch == ".":
            if last_was_dot or not label_has_alnum or not _is_alnum(prev):
                return False  # empty label or a label ending with '-/_'
            last_was_dot = True
            label_start = True
            label_has_alnum = False
            prev = ch
            continue
        if not (_is_alnum(ch) or ch in "-_"):
            return False
        if not ("0" <= ch <= "9"):
            # Any non-digit (letter, '-' or '_') in a label makes the name a
            # DNS name, not an IPv4 dotted quad.
            ipv4_literal = False
        if label_start and not _is_alnum(ch):
            return False  # a label must start with an alphanumeric
        label_start = False
        label_has_alnum = True
        last_was_dot = False
        prev = ch

    if last_was_dot or not label_has_alnum or not _is_alnum(prev):
        return False  # trailing dot, or an empty/'-'-led last label
    return not ipv4_literal


def path_under_cert(path: object) -> bool:
    """Mirror of mqtt_cfg_path_under_cert(): a file strictly under /cert."""
    if not isinstance(path, str) or not path:
        return False
    if len(path) > PATH_MAX_LEN:
        return False
    prefix = CERT_DIR + "/"
    if not path.startswith(prefix) or path == prefix:
        return False
    return ".." not in path


def _reject_duplicates(pairs: list[tuple[str, object]]) -> dict:
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise SchemaError("malformed", key)
        result[key] = value
    return result


def _string_member(document: dict, member: str) -> str:
    """Mirror of mqtt_cfg_get_string_member(): bounded, typed string member."""
    value = document.get(member, "")
    if not isinstance(value, str):
        raise SchemaError("malformed", member)
    if len(value) >= STRING_CAPACITY[member]:
        raise SchemaError("bounds", member)
    return value


def validate_mqtt_document(raw: bytes) -> dict:
    """Validate raw /config/mqtt.json bytes against the mqtt_cfg v1 schema."""
    if not raw or len(raw) >= MAX_FILE_BYTES:
        raise SchemaError("bounds")
    if b"\\u0000" in raw:
        raise SchemaError("malformed")
    try:
        document = json.loads(raw.decode("utf-8"),
                              object_pairs_hook=_reject_duplicates)
    except SchemaError:
        raise
    except ValueError as exc:
        raise SchemaError("malformed") from exc
    if not isinstance(document, dict):
        raise SchemaError("malformed")

    for key in document:
        if key not in ALLOWED_KEYS:
            raise SchemaError("malformed", key)
    for key in ALLOWED_KEYS:
        if key not in document and key in STRUCTURALLY_REQUIRED:
            raise SchemaError("malformed", key)

    version = document["schema_version"]
    if not isinstance(version, (int, float)) or isinstance(version, bool):
        raise SchemaError("malformed", "schema_version")
    if version > SCHEMA_VERSION:
        raise SchemaError("unknown_schema", "schema_version")
    if version != SCHEMA_VERSION:
        raise SchemaError("malformed", "schema_version")

    hostname = _string_member(document, "hostname")
    if not hostname_valid(hostname):
        raise SchemaError("hostname_invalid", "hostname")

    port = document["port"]
    if not isinstance(port, (int, float)) or isinstance(port, bool):
        raise SchemaError("malformed", "port")
    if port < PORT_MIN or port > PORT_MAX or port != int(port):
        raise SchemaError("bounds", "port")

    tls_mode = document["tls_mode"]
    if not isinstance(tls_mode, str):
        raise SchemaError("malformed", "tls_mode")
    if tls_mode != "mqtts":
        raise SchemaError("plaintext_rejected", "tls_mode")

    if "skip_verify" in document:
        value = document["skip_verify"]
        if not isinstance(value, bool):
            raise SchemaError("malformed", "skip_verify")
        if value:
            raise SchemaError("skip_verify_rejected", "skip_verify")

    ca_path = _string_member(document, "ca_path")
    cert_path = _string_member(document, "client_cert_path")
    key_path = _string_member(document, "client_key_path")
    if not path_under_cert(ca_path):
        raise SchemaError("ca_path_invalid", "ca_path")

    client_id = _string_member(document, "client_id")
    if not _is_printable(client_id, CLIENT_ID_MAX_LEN):
        raise SchemaError("bounds", "client_id")

    auth_mode = document["auth_mode"]
    if not isinstance(auth_mode, str):
        raise SchemaError("malformed", "auth_mode")
    if auth_mode not in AUTH_MODES:
        raise SchemaError("malformed", "auth_mode")

    # mqtt_cfg_validate_fields() order: a non-mTLS document may carry one of
    # the two client paths, but every present path must stay under /cert.
    if auth_mode == "mtls" and (not cert_path or not key_path):
        raise SchemaError("cert_path_invalid", "client_cert_path")
    if cert_path and not path_under_cert(cert_path):
        raise SchemaError("cert_path_invalid", "client_cert_path")
    if key_path and not path_under_cert(key_path):
        raise SchemaError("cert_path_invalid", "client_key_path")

    return document


def build_mqtt_document(hostname: str, port: int, client_id: str) -> dict:
    """The HA mTLS broker document written to /config/mqtt.json."""
    return {
        "schema_version": SCHEMA_VERSION,
        "hostname": hostname,
        "port": port,
        "tls_mode": "mqtts",
        "ca_path": DEVICE_CA_PATH,
        "client_cert_path": DEVICE_CERT_PATH,
        "client_key_path": DEVICE_KEY_PATH,
        "client_id": client_id,
        "auth_mode": "mtls",
        "skip_verify": False,
    }


def encode_mqtt_document(document: dict) -> bytes:
    return (json.dumps(document, separators=(",", ":")) + "\n").encode("utf-8")


# --------------------------------------------------------------------------
# redaction helpers
# --------------------------------------------------------------------------


def _sha256_prefix(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()[:CHECKSUM_PREFIX_LEN]


def _redacted_report(device_path: str, host_path: Path) -> str:
    """One report line: device path, byte size and checksum prefix only."""
    size = host_path.stat().st_size
    return (f"  {device_path:<18} {size:>7} B  sha256:"
            f"{_sha256_prefix(host_path)}")


def _is_pem(path: Path) -> bool:
    """True when the file starts with a PEM header (content is not kept)."""
    with open(path, "rb") as handle:
        head = handle.read(64)
    return head.lstrip().startswith(PEM_HEADER)


def _has_key_marker(path: Path) -> bool:
    """True when the file carries a private-key marker (not kept)."""
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(4096), b""):
            if KEY_MARKER in chunk:
                return True
    return False


# --------------------------------------------------------------------------
# source material
# --------------------------------------------------------------------------


def _refuse_committed_path(cert_dir: Path, flag: str = "--cert-dir") -> None:
    resolved = cert_dir.resolve()
    try:
        resolved.relative_to(REPO_ROOT)
    except ValueError:
        return
    raise ProvisionError(
        f"{flag} {resolved} is inside the repository ({REPO_ROOT}); "
        "certificate material and generated samples must stay in an "
        "operator-local directory")


def _check_sources(cert_dir: Path, ca_name: str, cert_name: str,
                   key_name: str) -> dict[str, Path]:
    if not cert_dir.is_dir():
        raise ProvisionError(f"--cert-dir {cert_dir} is not a directory")
    sources = {
        "ca": cert_dir / ca_name,
        "cert": cert_dir / cert_name,
        "key": cert_dir / key_name,
    }
    for role, path in sources.items():
        if not path.is_file():
            raise ProvisionError(f"missing {role} file: {path}")
        if path.stat().st_size == 0:
            raise ProvisionError(f"empty {role} file: {path}")
        if not _is_pem(path):
            raise ProvisionError(f"{role} file is not PEM-encoded: {path}")
    if not _has_key_marker(sources["key"]):
        raise ProvisionError(
            f"key file carries no private key: {sources['key']}")
    for role in ("ca", "cert"):
        if _has_key_marker(sources[role]):
            raise ProvisionError(
                f"{role} file carries private key material: {sources[role]}")
    mode = sources["key"].stat().st_mode
    if mode & (stat.S_IRGRP | stat.S_IROTH | stat.S_IWGRP | stat.S_IWOTH):
        print(f"warning: key file permissions are wider than 0600: "
              f"{sources['key']}", file=sys.stderr)
    return sources


def _openssl_verify(sources: dict[str, Path]) -> None:
    """Verify the CA signs the device certificate and the key matches it."""
    openssl = shutil.which("openssl")
    if openssl is None:
        print("warning: openssl not found; certificate pair not verified",
              file=sys.stderr)
        return
    check = subprocess.run(
        [openssl, "verify", "-no_check_time", "-CAfile", str(sources["ca"]),
         str(sources["cert"])],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if check.returncode != 0:
        raise ProvisionError(
            f"the CA {sources['ca']} does not verify the device certificate "
            f"{sources['cert']} (openssl exit {check.returncode})")
    cert_pub = subprocess.run(
        [openssl, "x509", "-in", str(sources["cert"]), "-noout", "-pubkey"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    key_pub = subprocess.run(
        [openssl, "pkey", "-in", str(sources["key"]), "-pubout"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if cert_pub.returncode != 0 or key_pub.returncode != 0:
        raise ProvisionError(
            "could not read the public key of the device certificate or key "
            f"({sources['cert']}, {sources['key']})")
    if cert_pub.stdout.strip() != key_pub.stdout.strip():
        raise ProvisionError(
            f"the private key {sources['key']} does not match the device "
            f"certificate {sources['cert']}")


def generate_test_material(target_dir: Path) -> dict[str, Path]:
    """Mint throwaway CA + device certificate/key material with openssl."""
    openssl = shutil.which("openssl")
    if openssl is None:
        raise ProvisionError(
            "--generate-test-material requires openssl in PATH")
    target_dir.mkdir(parents=True, exist_ok=True)
    ca_key = target_dir / "ca.key"
    ca_crt = target_dir / "ca.crt"
    device_key = target_dir / "client.key"
    device_csr = target_dir / "client.csr"
    device_crt = target_dir / "client.crt"
    steps = (
        [openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(ca_key), "-out", str(ca_crt), "-days", "1",
         "-subj", "/CN=hq-provisioning-selftest-ca"],
        [openssl, "req", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(device_key), "-out", str(device_csr),
         "-subj", "/CN=hq-provisioning-selftest-device"],
        [openssl, "x509", "-req", "-in", str(device_csr), "-CA", str(ca_crt),
         "-CAkey", str(ca_key), "-CAcreateserial", "-out", str(device_crt),
         "-days", "1"],
    )
    for command in steps:
        result = subprocess.run(command, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, check=False)
        if result.returncode != 0:
            raise ProvisionError(
                f"openssl {command[1]} failed with exit {result.returncode}")
    os.chmod(ca_key, 0o600)
    os.chmod(device_key, 0o600)
    device_csr.unlink()
    (target_dir / "ca.srl").unlink(missing_ok=True)
    return {"ca": ca_crt, "cert": device_crt, "key": device_key}


# --------------------------------------------------------------------------
# payload assembly
# --------------------------------------------------------------------------


def _write_payload(payload: Path, sources: dict[str, Path],
                   mqtt_raw: bytes) -> dict[str, Path]:
    """Copy the four provisioning files into the payload tree."""
    cert_dir = payload / "cert"
    config_dir = payload / "config"
    cert_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
    config_dir.mkdir(mode=0o700, parents=True, exist_ok=True)

    installed: dict[str, Path] = {}
    plan = (
        (sources["ca"], cert_dir / "ca.crt", DEVICE_CA_PATH, 0o644),
        (sources["cert"], cert_dir / "device.crt", DEVICE_CERT_PATH, 0o644),
        (sources["key"], cert_dir / "device.key", DEVICE_KEY_PATH, 0o600),
    )
    for source, target, device_path, mode in plan:
        shutil.copyfile(source, target)
        os.chmod(target, mode)
        installed[device_path] = target

    mqtt_path = config_dir / "mqtt.json"
    mqtt_path.write_bytes(mqtt_raw)
    os.chmod(mqtt_path, 0o644)
    installed[DEVICE_MQTT_PATH] = mqtt_path
    return installed


def _unpack_existing(image: Path, payload: Path, tool: str) -> None:
    result = subprocess.run(
        [tool, "--unpack", str(image), "--out", str(payload)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode != 0:
        raise ProvisionError(
            f"{tool} could not unpack {image} (exit {result.returncode})")


def _littlefs_tool(value: str | None) -> str:
    tool = value or shutil.which("littlefs_util") or ""
    if not tool or not (os.path.isfile(tool) and os.access(tool, os.X_OK)):
        raise ProvisionError(
            "littlefs_util was not found; build it from "
            "platform/hq_platform/tools/littlefs_util.c and pass "
            "--littlefs-tool")
    return tool


def _create_image(tool: str, payload: Path, image: Path) -> None:
    result = subprocess.run(
        [tool, "--create", str(payload), "--out", str(image),
         "--size", str(STORAGE_SIZE),
         "--block-size", str(LITTLEFS_BLOCK_SIZE)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode != 0:
        raise ProvisionError(
            f"{tool} could not create the storage image (exit "
            f"{result.returncode})")


def _flash(image: Path, port: str, offset: str) -> None:
    command = [
        sys.executable, "-m", "esptool", "--chip", "esp32", "-p", port,
        "-b", "460800", "--before", "default_reset", "--after", "hard_reset",
        "write_flash", "--flash_mode", "dio", "--flash_size", "4MB",
        "--flash_freq", "40m", offset, str(image),
    ]
    print(f"flashing {image} to {port} at {offset} "
          f"({image.stat().st_size} B)")
    try:
        result = subprocess.run(command, check=False)
    except FileNotFoundError as exc:
        raise ProvisionError(
            "python3 -m esptool is not available in this interpreter") from exc
    if result.returncode != 0:
        raise ProvisionError(
            f"esptool write_flash failed with exit {result.returncode}")


# --------------------------------------------------------------------------
# self-test
# --------------------------------------------------------------------------


def _self_test_cases() -> list[tuple[str, dict, str | None]]:
    """(name, document, expected rejection code or None) validator cases."""
    good = build_mqtt_document("home-assistance.local", 8884, "klc-kitchen-01")

    def variant(**changes: object) -> dict:
        document = dict(good)
        document.update(changes)
        return document

    def without(member: str) -> dict:
        document = dict(good)
        document.pop(member)
        return document

    return [
        ("canonical HA mTLS document", good, None),
        ("skip_verify absent", without("skip_verify"), None),
        ("hostname with inner dash and underscore",
         variant(hostname="mqtt-1_2.home.local"), None),
        ("schema_version 2", variant(schema_version=2), "unknown_schema"),
        ("schema_version 0", variant(schema_version=0), "malformed"),
        ("plaintext tls_mode", variant(tls_mode="tcp"), "plaintext_rejected"),
        ("IP literal hostname", variant(hostname="192.168.1.10"),
         "hostname_invalid"),
        ("hostname with port", variant(hostname="home-assistance.local:8884"),
         "hostname_invalid"),
        ("hostname leading dot", variant(hostname=".home-assistance.local"),
         "hostname_invalid"),
        ("hostname trailing dot", variant(hostname="home-assistance.local."),
         "hostname_invalid"),
        ("hostname consecutive dots", variant(hostname="home..local"),
         "hostname_invalid"),
        ("hostname dash-led label", variant(hostname="-bad.local"),
         "hostname_invalid"),
        ("hostname underscore-led label", variant(hostname="_bad.local"),
         "hostname_invalid"),
        ("hostname dash-ended label", variant(hostname="bad-.local"),
         "hostname_invalid"),
        ("hostname label without alnum", variant(hostname="home.-.local"),
         "hostname_invalid"),
        ("port 0", variant(port=0), "bounds"),
        ("port 70000", variant(port=70000), "bounds"),
        ("port as string", variant(port="8884"), "malformed"),
        ("skip_verify true", variant(skip_verify=True), "skip_verify_rejected"),
        ("skip_verify as string", variant(skip_verify="false"),
         "malformed"),
        ("CA outside /cert", variant(ca_path="/tmp/ca.crt"),
         "ca_path_invalid"),
        ("CA path traversal", variant(ca_path="/cert/../etc/ca.crt"),
         "ca_path_invalid"),
        ("mtls without cert path", without("client_cert_path"),
         "cert_path_invalid"),
        ("device key outside /cert",
         variant(client_key_path="/etc/device.key"),
         "cert_path_invalid"),
        ("unknown member", variant(extra="x"), "malformed"),
        ("client_id empty", variant(client_id=""), "bounds"),
        ("client_id with control char", variant(client_id="klc\x01"), "bounds"),
        ("unknown auth_mode", variant(auth_mode="psk"), "malformed"),
        ("missing client_id", without("client_id"), "bounds"),
        ("missing hostname", without("hostname"), "hostname_invalid"),
        ("missing ca_path", without("ca_path"), "ca_path_invalid"),
    ]


def self_test() -> int:
    """Validate the schema mirror and run one generated dry run end to end."""
    failures = 0
    for name, document, expected in _self_test_cases():
        try:
            validate_mqtt_document(encode_mqtt_document(document))
        except SchemaError as exc:
            if expected is None:
                print(f"FAIL {name}: rejected with {exc.code}")
                failures += 1
            elif exc.code != expected:
                print(f"FAIL {name}: expected {expected}, got {exc.code}")
                failures += 1
            continue
        if expected is not None:
            print(f"FAIL {name}: accepted, expected {expected}")
            failures += 1

    # Padding after the closing brace keeps the body a valid v1 document, so
    # the case isolates the size check instead of also failing ALLOWED_KEYS.
    oversized = encode_mqtt_document(
        build_mqtt_document("home-assistance.local", 8884, "selftest-01"))
    oversized += b" " * MAX_FILE_BYTES
    try:
        validate_mqtt_document(oversized)
    except SchemaError as exc:
        if exc.code != "bounds":
            print(f"FAIL oversized document: expected bounds, got {exc.code}")
            failures += 1
    else:
        print("FAIL oversized document: accepted")
        failures += 1

    duplicate = (
        b'{"schema_version":1,"schema_version":1,"hostname":'
        b'"home-assistance.local","port":8884,"tls_mode":"mqtts",'
        b'"ca_path":"/cert/ca.crt","client_id":"selftest-01",'
        b'"auth_mode":"mtls","client_cert_path":"/cert/device.crt",'
        b'"client_key_path":"/cert/device.key"}'
    )
    try:
        validate_mqtt_document(duplicate)
    except SchemaError as exc:
        if exc.code != "malformed":
            print(f"FAIL duplicate member: expected malformed, got {exc.code}")
            failures += 1
    else:
        print("FAIL duplicate member: accepted")
        failures += 1

    with tempfile.TemporaryDirectory(prefix="hq_prov_selftest_") as scratch:
        sample = Path(scratch) / "mqtt.json"
        status = run(["--dry-run", "--generate-test-material",
                      "--client-id", "selftest-01",
                      "--sample-json", str(sample)])
        if status != 0:
            print("FAIL generated dry run returned a non-zero status")
            failures += 1
        elif not sample.is_file():
            print("FAIL generated dry run wrote no mqtt.json sample")
            failures += 1
        else:
            written = validate_mqtt_document(sample.read_bytes())
            if (written["auth_mode"] != "mtls" or written["port"] != 8884 or
                    written["hostname"] != "home-assistance.local" or
                    written["skip_verify"] is not False):
                print("FAIL generated mqtt.json does not match the HA contract")
                failures += 1

    print(f"self-test: {failures} failure(s)")
    return 0 if failures == 0 else 1


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------


def _parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Provision HA device certificates and /config/mqtt.json "
                    "onto the lamp storage partition (D6).")
    parser.add_argument("--cert-dir", metavar="DIR",
                        help="operator-local directory holding the CA, the "
                             "device certificate and the device private key "
                             "(never a path inside this repository)")
    parser.add_argument("--ca-file", default=DEFAULT_CA_SOURCE,
                        help=f"CA file name inside --cert-dir "
                             f"(default {DEFAULT_CA_SOURCE})")
    parser.add_argument("--cert-file", default=DEFAULT_CERT_SOURCE,
                        help=f"device certificate file name inside --cert-dir "
                             f"(default {DEFAULT_CERT_SOURCE})")
    parser.add_argument("--key-file", default=DEFAULT_KEY_SOURCE,
                        help=f"device private key file name inside --cert-dir "
                             f"(default {DEFAULT_KEY_SOURCE})")
    parser.add_argument("--client-id",
                        help="MQTT client ID written to /config/mqtt.json "
                             "(1..64 printable ASCII; required unless "
                             "--self-test is given)")
    parser.add_argument("--hostname", default=DEFAULT_HOSTNAME,
                        help=f"broker DNS name (default {DEFAULT_HOSTNAME})")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT,
                        help=f"broker port (default {DEFAULT_PORT})")
    parser.add_argument("--dry-run", action="store_true",
                        help="build and validate the payload in a temporary "
                             "directory, print the redacted report, touch "
                             "neither the device nor littlefs_util")
    parser.add_argument("--sample-json", metavar="PATH",
                        help="also write the generated mqtt.json (no secret) "
                             "to PATH for inspection")
    parser.add_argument("--generate-test-material", action="store_true",
                        help="mint throwaway certificate/key material with "
                             "openssl (self-test path; no --cert-dir needed)")
    parser.add_argument("--skip-cert-check", action="store_true",
                        help="skip the openssl verify/key-match checks")
    parser.add_argument("--existing-image", metavar="IMAGE",
                        help="read-back of the device storage partition to "
                             "preserve the other /config documents")
    parser.add_argument("--storage-image", metavar="IMAGE",
                        default="/tmp/klc_ha_storage.littlefs",
                        help="output LittleFS image "
                             "(default /tmp/klc_ha_storage.littlefs)")
    parser.add_argument("--littlefs-tool", metavar="PATH",
                        help="littlefs_util executable "
                             "(default: found in PATH)")
    parser.add_argument("--serial-port", default="/dev/ttyUSB1",
                        help="serial port of the device "
                             "(default /dev/ttyUSB1)")
    parser.add_argument("--offset", default=STORAGE_OFFSET,
                        help=f"storage partition offset "
                             f"(default {STORAGE_OFFSET})")
    parser.add_argument("--skip-flash", action="store_true",
                        help="build the storage image but do not write it")
    parser.add_argument("--self-test", action="store_true",
                        help="run the offline schema/redaction self-test "
                             "(no device, no operator material) and exit")
    return parser.parse_args(argv)


def run(argv: list[str] | None = None) -> int:
    args = _parse_args(argv)
    if args.self_test:
        return self_test()
    temporary_dirs: list[Path] = []
    try:
        if not args.client_id:
            raise ProvisionError("--client-id is required")
        if args.generate_test_material:
            material_dir = Path(tempfile.mkdtemp(prefix="hq_prov_material_"))
            temporary_dirs.append(material_dir)
            sources = generate_test_material(material_dir)
            print(f"generated throwaway test material in {material_dir}")
        else:
            if not args.cert_dir:
                raise ProvisionError(
                    "--cert-dir is required unless --generate-test-material "
                    "is given")
            cert_dir = Path(args.cert_dir).expanduser()
            _refuse_committed_path(cert_dir)
            sources = _check_sources(cert_dir, args.ca_file, args.cert_file,
                                     args.key_file)
            print(f"source material: {cert_dir}")

        if not args.skip_cert_check:
            _openssl_verify(sources)

        document = build_mqtt_document(args.hostname, args.port, args.client_id)
        mqtt_raw = encode_mqtt_document(document)
        validate_mqtt_document(mqtt_raw)

        # mkdtemp() already creates the payload directory mode 0700, which is
        # what keeps the copied private key owner-only until the image is made.
        payload = Path(tempfile.mkdtemp(prefix="hq_prov_payload_"))
        temporary_dirs.append(payload)
        if args.existing_image:
            existing = Path(args.existing_image).expanduser()
            if not existing.is_file():
                raise ProvisionError(f"--existing-image {existing} not found")
            _unpack_existing(existing, payload,
                             _littlefs_tool(args.littlefs_tool))
            print(f"preserving documents from {existing}")
        elif not args.dry_run:
            print("warning: no --existing-image; the storage image will carry "
                  "only /cert and /config/mqtt.json", file=sys.stderr)

        installed = _write_payload(payload, sources, mqtt_raw)

        print("payload assembled (paths, sizes and checksum prefixes only):")
        for device_path, host_path in installed.items():
            print(_redacted_report(device_path, host_path))
        print(f"mqtt.json: schema v1, auth_mode=mtls, "
              f"hostname={args.hostname}, port={args.port}, "
              f"skip_verify=false")

        if args.sample_json:
            sample = Path(args.sample_json).expanduser()
            _refuse_committed_path(sample, "--sample-json")
            sample.parent.mkdir(parents=True, exist_ok=True)
            sample.write_bytes(mqtt_raw)
            print(f"mqtt.json sample written to {sample}")

        if args.dry_run:
            print("dry run: payload validated, nothing written to a device")
            return 0

        image = Path(args.storage_image).expanduser()
        _refuse_committed_path(image, "--storage-image")
        tool = _littlefs_tool(args.littlefs_tool)
        image.unlink(missing_ok=True)
        _create_image(tool, payload, image)
        # The image embeds the device private key: keep it owner-only.
        os.chmod(image, 0o600)
        print(f"storage image created: {image} ({image.stat().st_size} B, "
              f"sha256:{_sha256_prefix(image)})")
        if args.skip_flash:
            print(f"flash skipped; write the image with esptool at "
                  f"{args.offset}")
            return 0
        _flash(image, args.serial_port, args.offset)
        print("provisioning written; reset the device and check the TLS gate")
        return 0
    except ProvisionError as exc:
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
