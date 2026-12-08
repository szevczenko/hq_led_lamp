#!/usr/bin/env python3
"""On-target HIL helper for the OSAL-owned OTA boot confirmation (TASK-414).

Two sub-commands implement the two halves of the L5 acceptance evidence:

``stage``
    Write an application image into an OTA slot and select it as the next boot
    partition with the ``ESP_OTA_IMG_NEW`` state — exactly what the product's
    OTA path (``esp_ota_set_boot_partition()`` under
    ``CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE``) and therefore
    ``osal_ota_finish(apply)`` do.  On the next reset the bootloader moves the
    slot to ``ESP_OTA_IMG_PENDING_VERIFY``; only a confirmation from the
    application makes it ``ESP_OTA_IMG_VALID``.

``check``
    Assert the log markers of a captured serial log:

    ``confirm``
        the new image booted pending verification, the application reached
        ``ONLINE``, and the OSAL confirmed the running image only after that
        (``[ota_boot] Running OTA image confirmed`` follows the
        ``--> online`` transition).
    ``reboot``
        the confirmed image booted again after a reset, reported that the
        running image is already confirmed and reached ``ONLINE``: the
        confirmation survived the reboot instead of being rolled back.
    ``rollback``
        the staged image booted pending verification, never reached
        ``ONLINE`` and never confirmed itself, and after the reset the
        bootloader selected the previous slot again.

Usage::

    # normal confirmation, then the same image across a reboot
    python3 tests/ota/hil_boot_confirm.py stage --slot ota_1 \\
        --image /tmp/klc_0.1.2.bin
    idf.py -p /dev/ttyUSB1 flash && idf.py -p /dev/ttyUSB1 monitor   # capture
    python3 tests/ota/hil_boot_confirm.py check --expect confirm \\
        --log /tmp/klc_hil_confirm.log --version 0.1.2
    python3 tests/ota/hil_boot_confirm.py check --expect reboot \\
        --log /tmp/klc_hil_reboot.log --version 0.1.2

    # rollback: the staged image cannot reach ONLINE.  --log may be repeated
    # for the consecutive boots of one run; they are validated in that order.
    python3 tests/ota/hil_boot_confirm.py check --expect rollback \\
        --log /tmp/klc_hil_rollback_boot1.log \\
        --log /tmp/klc_hil_rollback_boot2.log \\
        --version 0.1.3 --previous 0.1.2

Exit status 0 when every assertion passes.
"""
from __future__ import annotations

import argparse
import binascii
import struct
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TITLE = "kitchen_led_controller"

OTADATA_OFFSET = 0x10000
OTADATA_SIZE = 0x2000
SECTOR = 0x1000

ESP_OTA_IMG_NEW = 0x0
ESP_OTA_IMG_PENDING_VERIFY = 0x1
ESP_OTA_IMG_VALID = 0x2
ESP_OTA_IMG_INVALID = 0x3
ESP_OTA_IMG_ABORTED = 0x4
ESP_OTA_IMG_UNDEFINED = 0xFFFFFFFF

UINT32_MAX = 0xFFFFFFFF

# The partition table's OTA slots, in subtype order (partitions.csv):
# ota_0 @ 0x20000, ota_1 @ 0x1E0000.
OTA_SLOTS = {"ota_0": (0, 0x20000), "ota_1": (1, 0x1E0000)}
OTA_APP_COUNT = len(OTA_SLOTS)

READY = "firmware updater ready"
CONFIRM_MARKER = "[ota_boot] Running OTA image confirmed"
ALREADY_MARKER = "[ota_boot] Running OTA image already confirmed"
PENDING_MARKER = "[osal_ota] Running OTA image pending verification"
ONLINE_MARKER = "--> online"


def otadata_crc(seq_bytes: bytes) -> int:
    """CRC of the ota_seq field, as bootloader_common_ota_select_crc()."""
    return binascii.crc32(seq_bytes, UINT32_MAX) & UINT32_MAX


def parse_otadata(blob: bytes) -> list[dict]:
    entries = []
    for index in range(2):
        sector = blob[index * SECTOR:(index + 1) * SECTOR]
        seq, = struct.unpack("<I", sector[0:4])
        state, = struct.unpack("<I", sector[24:28])
        crc, = struct.unpack("<I", sector[28:32])
        entries.append({
            "index": index,
            "seq": seq,
            "state": state,
            "crc": crc,
            "valid": (seq != UINT32_MAX and
                      state not in (ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED)
                      and crc == otadata_crc(sector[0:4])),
        })
    return entries


def active_otadata(entries: list[dict]) -> int:
    """Index of the active otadata entry, or -1 (bootloader_common_get_active_otadata)."""
    valid = [entry for entry in entries if entry["valid"]]
    if len(valid) == 2:
        return 0 if entries[0]["seq"] >= entries[1]["seq"] else 1
    if len(valid) == 1:
        return valid[0]["index"]
    return -1


def esptool_cmd() -> list[str]:
    return [sys.executable, "-m", "esptool"]


def flash_args(port: str, after: str = "hard_reset") -> list[str]:
    return ["--chip", "esp32", "-p", port, "-b", "460800",
            "--before", "default_reset", "--after", after]


def read_otadata(port: str) -> bytes:
    tmp = Path("/tmp/klc_hil_otadata.bin")
    subprocess.check_call(
        esptool_cmd() + flash_args(port) + [
            "read_flash", hex(OTADATA_OFFSET), hex(OTADATA_SIZE), str(tmp)],
        cwd=REPO, stdout=subprocess.DEVNULL)
    return tmp.read_bytes()


def write_region(port: str, offset: int, path: Path,
                 after: str = "hard_reset") -> None:
    subprocess.check_call(
        esptool_cmd() + flash_args(port, after) + [
            "write_flash", "--flash_mode", "dio", "--flash_size", "4MB",
            "--flash_freq", "40m", hex(offset), str(path)],
        cwd=REPO, stdout=subprocess.DEVNULL)


def read_region(port: str, offset: int, size: int, path: Path) -> None:
    subprocess.check_call(
        esptool_cmd() + flash_args(port) + [
            "read_flash", hex(offset), hex(size), str(path)],
        cwd=REPO, stdout=subprocess.DEVNULL)


def cmd_stage(args: argparse.Namespace) -> int:
    slot = OTA_SLOTS[args.slot]
    subtype_index, slot_offset = slot
    image = Path(args.image)
    if not image.is_file():
        print(f"error: {image} is missing", file=sys.stderr)
        return 2

    otadata = read_otadata(args.port)
    entries = parse_otadata(otadata)
    active = active_otadata(entries)
    active_desc = (f"otadata[{active}] seq={entries[active]['seq']} "
                   f"state=0x{entries[active]['state']:x}") if active >= 0 \
        else "none (both slots unusable)"

    if entries[subtype_index]["seq"] != UINT32_MAX and active == subtype_index:
        print(f"error: {args.slot} is currently the active slot; stage the "
              f"other slot", file=sys.stderr)
        return 2

    if active >= 0:
        seq = entries[active]["seq"]
        bump = 0
        while seq > (subtype_index + 1) % OTA_APP_COUNT + bump * OTA_APP_COUNT:
            bump += 1
        new_seq = (subtype_index + 1) % OTA_APP_COUNT + bump * OTA_APP_COUNT
        next_entry = (~active) & 1
    else:
        new_seq = subtype_index + 1
        next_entry = 0

    print(f"active: {active_desc}")
    print(f"staging {image} -> {args.slot} @ 0x{slot_offset:x}, "
          f"otadata[{next_entry}] seq={new_seq} state=NEW")

    # --after no_reset keeps the chip in the ROM loader so the staging writes
    # do not consume the new image's single PENDING_VERIFY boot: the harness
    # (idf.py monitor, or a manual reset) performs the first app boot and can
    # observe/confirm it.
    write_region(args.port, slot_offset, image, after="no_reset")

    updated = bytearray(otadata)
    base = next_entry * SECTOR
    updated[base:base + SECTOR] = b"\xff" * SECTOR
    seq_bytes = struct.pack("<I", new_seq)
    updated[base:base + 4] = seq_bytes
    updated[base + 24:base + 28] = struct.pack("<I", ESP_OTA_IMG_NEW)
    updated[base + 28:base + 32] = struct.pack("<I", otadata_crc(seq_bytes))

    otadata_file = Path("/tmp/klc_hil_otadata_new.bin")
    otadata_file.write_bytes(bytes(updated))
    write_region(args.port, OTADATA_OFFSET, otadata_file, after="no_reset")

    for entry in parse_otadata(bytes(updated)):
        print(f"otadata[{entry['index']}] seq={entry['seq']} "
              f"state=0x{entry['state']:x} valid={entry['valid']}")
    print("staged: the chip is held in reset; the FIRST boot after this "
          "command runs the image in PENDING_VERIFY and is the only boot "
          "that can confirm it")
    return 0


class Checker:
    def __init__(self, text: str) -> None:
        self.text = text
        self.failures = 0

    def expect(self, ok: bool, message: str) -> bool:
        print(("PASS: " if ok else "FAIL: ") + message)
        if not ok:
            self.failures += 1
        return ok

    def find(self, needle: str, start: int = 0) -> int:
        return self.text.find(needle, start)


def firmware_line(version: str) -> str:
    return f"Firmware: title={TITLE} version={version} "


def boot_window_end(text: str, start: int) -> int:
    """End of the boot window that begins at @p start (the next app boot)."""
    next_boot = text.find(f"Firmware: title={TITLE} ", start + 1)
    return len(text) if next_boot < 0 else next_boot


def boots(text: str, version: str) -> list[int]:
    needle = firmware_line(version)
    positions, start = [], 0
    while True:
        index = text.find(needle, start)
        if index < 0:
            return positions
        positions.append(index)
        start = index + 1


def check_confirm(checker: Checker, version: str) -> None:
    boots_of_version = boots(checker.text, version)
    if not checker.expect(len(boots_of_version) == 1,
                          f"the updated image booted exactly once ({version})"):
        return
    boot = boots_of_version[0]
    end = boot_window_end(checker.text, boot)

    pending = checker.find(PENDING_MARKER, boot)
    checker.expect(0 <= pending < end,
                   "the bootloader left the new image in PENDING_VERIFY")

    online = checker.find(ONLINE_MARKER, boot)
    confirmed = checker.find(CONFIRM_MARKER, boot)
    checker.expect(0 <= online < end, "the application reached ONLINE")
    if not (0 <= online < end):
        return
    checker.expect(online < confirmed < end,
                   "confirmation follows the ONLINE transition")

    # Nothing before ONLINE may confirm: the OSAL must not confirm in
    # osal_ota_init() or from any gate.
    early = checker.find(CONFIRM_MARKER, boot)
    checker.expect(not (0 <= early < online), "no confirmation before ONLINE")

    for pattern in ("Backtrace:", "Guru Meditation"):
        checker.expect(pattern not in checker.text, f"no {pattern!r} in the log")


def check_reboot(checker: Checker, version: str) -> None:
    """The confirmed image boots again and stays confirmed (no rollback)."""
    boots_of_version = boots(checker.text, version)
    if not checker.expect(len(boots_of_version) == 1,
                          f"the confirmed image booted exactly once ({version}; "
                          f"{len(boots_of_version)} boot(s))"):
        return
    boot = boots_of_version[0]
    end = boot_window_end(checker.text, boot)

    already = checker.find(ALREADY_MARKER, boot)
    checker.expect(0 <= already < end,
                   "the running image is reported as already confirmed")

    pending = checker.find(PENDING_MARKER, boot)
    checker.expect(not (0 <= pending < end),
                   "the bootloader did not boot it in PENDING_VERIFY again")

    confirmed = checker.find(CONFIRM_MARKER, boot)
    checker.expect(not (0 <= confirmed < end),
                   "no second confirmation was needed after the reboot")

    online = checker.find(ONLINE_MARKER, boot)
    checker.expect(0 <= online < end, "the image reached ONLINE after the reboot")

    for pattern in ("Backtrace:", "Guru Meditation"):
        checker.expect(pattern not in checker.text, f"no {pattern!r} in the log")


def check_rollback(checker: Checker, version: str, previous: str) -> None:
    boots_of_version = boots(checker.text, version)
    if not checker.expect(len(boots_of_version) == 1,
                          f"the failing image booted exactly once ({version}; "
                          f"{len(boots_of_version)} boot(s))"):
        return
    failing_boot = boots_of_version[0]
    end = boot_window_end(checker.text, failing_boot)

    pending = checker.find(PENDING_MARKER, failing_boot)
    checker.expect(0 <= pending < end,
                   "the failing image booted in PENDING_VERIFY")
    online = checker.find(ONLINE_MARKER, failing_boot)
    if not checker.expect(not (0 <= online < end),
                          "the failing image never reached ONLINE"):
        return
    confirmed = checker.find(CONFIRM_MARKER, failing_boot)
    checker.expect(not (0 <= confirmed < end),
                   "the failing image was never confirmed")

    rolled_back = checker.find(firmware_line(previous), failing_boot)
    checker.expect(rolled_back > failing_boot,
                   f"the bootloader rolled back to the previous image "
                   f"({previous}) after the reset")

    for pattern in ("Backtrace:", "Guru Meditation"):
        checker.expect(pattern not in checker.text, f"no {pattern!r} in the log")


def parse_args(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    stage = sub.add_parser("stage", help="write an image and select it as NEW")
    stage.add_argument("--slot", choices=sorted(OTA_SLOTS), required=True)
    stage.add_argument("--image", required=True)
    stage.add_argument("--port", default="/dev/ttyUSB1")
    stage.set_defaults(func=cmd_stage)

    check = sub.add_parser("check", help="assert the captured log markers")
    check.add_argument("--expect", choices=["confirm", "reboot", "rollback"],
                       required=True)
    check.add_argument("--log", required=True, action="append",
                       help="serial capture; repeat for consecutive boots of "
                            "one run (validated in the given order)")
    check.add_argument("--version", required=True,
                       help="version of the newly staged image")
    check.add_argument("--previous", help="previous version for --expect rollback")
    check.set_defaults(func=cmd_check)
    return parser.parse_args(argv)


def cmd_check(args: argparse.Namespace) -> int:
    text = "".join(
        Path(name).read_text(encoding="utf-8", errors="replace")
        for name in args.log)
    checker = Checker(text)
    if args.expect == "confirm":
        check_confirm(checker, args.version)
    elif args.expect == "reboot":
        check_reboot(checker, args.version)
    else:
        if not args.previous:
            raise SystemExit("error: --previous is required for rollback")
        check_rollback(checker, args.version, args.previous)
    print(f"== {checker.failures} failure(s)")
    return 0 if checker.failures == 0 else 1


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
