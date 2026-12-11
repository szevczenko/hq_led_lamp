#!/usr/bin/env python3
"""Repository gates of the hq_platform migration (docs/MIGRATION_PLAN.md §6).

Every check reads tracked files only (``git grep`` / ``git ls-files``), so the
result is reproducible in a clean clone and in CI. The ESP-IDF build, the host
test matrix and the on-target HIL are separate gates; this script covers the
source-level ones a build cannot see:

1. the README platform pin equals the submodule gitlink,
2. no retired schema/API/path symbol is left in a product file,
3. the OTA rollback symbol is enabled in all three board profiles,
4. the OSAL is the only owner of the boot confirmation,
5. every host test project in the tree is listed in the CI workflow,
6. the product profile the root project builds still requests the whole
   component closure that exists in the pinned platform,
7. the CI workflow builds the configured profile and installs the tooling both
   jobs need,
8. the Home Assistant profile keeps the OTA download/apply path out (D3 = (c)
   defer) while keeping the rollback symbol and the integration-neutral boot
   confirmation,
9. `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH` stays large enough for the platform
   MQTT command frame, which its software-timer callbacks build on the FreeRTOS
   timer task (the TASK-507 on-target finding).

Usage:
    python3 scripts/ci/check_migration_gates.py [--repo-root DIR]

Exit status 0 when every gate passes, 1 otherwise (each failure is printed).
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

DEFAULT_PROFILE = "defconfig/kitchen_led_controller.defconfig"

# The Home Assistant profile of TASK-502.  D3 (OTA under the HA profile) is
# adopted as "(c) defer" (docs/HA_MIGRATION_PLAN.md §5.3), so this profile must
# keep the platform HTTP OTA transport out, keep the ThingsBoard integration
# (and with it `tb_ota_manager`) out, and still carry the bootloader rollback
# symbol that the OSAL-owned confirmation relies on.
HA_PROFILE = "defconfig/kitchen_led_controller_ha.defconfig"

# Symbols the HA profile must keep disabled; each one would bring an OTA
# download/apply path back into an image that has no update trigger.
HA_PROFILE_FORBIDDEN_SYMBOLS = (
    "CONFIG_HQ_OTA_HTTP=y",
    "CONFIG_HQ_THINGSBOARD=y",
    "CONFIG_HQ_INTEGRATION_THINGSBOARD=y",
)

# The OSAL boot confirmation (TASK-414, L5) is integration neutral and must
# stay compiled in the HA image: `components/ota_manager/CMakeLists.txt` gates
# only the ThingsBoard download/apply half on the profile.
OTA_MANAGER_CMAKE = "components/ota_manager/CMakeLists.txt"
OTA_CONFIRM_SOURCE = "components/ota_manager/ota_boot_confirm.c"

# On-target finding of TASK-507 (docs/HA_MIGRATION_PLAN.md §4.6b): the platform
# MQTT client queues its commands from FreeRTOS software-timer callbacks and
# builds a ~1.8 KiB `mqtt_cmd_t` on that stack, which the ESP-IDF default
# (2048 B) cannot hold — the HA image used to abort with "A stack overflow in
# task Tmr Svc".  The product raises the timer task stack; this gate keeps the
# setting (and a floor above the command frame) from silently disappearing.
TIMER_TASK_STACK_SYMBOL = "CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH"
TIMER_TASK_STACK_MIN = 4096

DEFAULTS_FILES = (
    "sdkconfig.defaults",
    "sdkconfig.defaults.esp32s3",
    "sdkconfig.defaults.esp32c6",
)

# (gate name, POSIX ERE pattern, search roots) of every symbol and path the
# migration removed. The migration plan and the cleanup inventory quote them on
# purpose, so both are excluded, as is this script and the platform submodule
# (read-only evidence, not a product file).
RETIRED_PATTERNS = (
    ("device document schema 1 member",
     r"(^|[^A-Za-z0-9_])thingsboard_name",
     (".",)),
    ("pre-migration platform path",
     r"src/(osal|thingsboard|mongoose|wifi/|wifi_provisioning"
     r"|hal/include|hq_net|hq_app_services|hq_storage|hq_input)",
     (".",)),
    ("legacy provisioning symbol",
     r"CONFIG_WIFI_HTTP_PROVISIONING[A-Z_]*=",
     (".",)),
    ("pre-migration component name in REQUIRES",
     r"(REQUIRES|REQUIRES_|PRIV_REQUIRES)[^\n]*"
     r"(^|[^A-Za-z0-9_])(osal|thingsboard|mongoose|wifi_provisioning|wifi)"
     r"([^A-Za-z0-9_]|$)",
     ("main", "components")),
    ("pre-migration state-machine owner",
     r"(^|[^A-Za-z0-9_])(HQ_)?APP_OWNER_THINGSBOARD([^A-Za-z0-9_]|$)",
     (".",)),
    # The platform keeps `tb_firmware_update_confirm_health()` for its own
    # `tb_ota_manager`; the product must not drive boot confirmation with it
    # any more (L5). Product trees only, so the platform SDK is not a hit.
    ("product OTA boot-confirmation API",
     r"(ota_manager_request_image_confirmation"
     r"|tb_firmware_update_confirm_health)[[:space:]]*\(",
     ("main", "components", "defconfig", "cmake", "sdkconfig.defaults",
      "sdkconfig.defaults.esp32s3", "sdkconfig.defaults.esp32c6")),
)

# Paths excluded from the retired-symbol search, as git pathspecs.
EXCLUDED_PATHS = (
    ":(exclude)platform",
    ":(exclude)build*",
    ":(exclude)tests/**/build",
    ":(exclude)server",
    ":(exclude)docs/MIGRATION_PLAN.md",
    ":(exclude)docs/CLEANUP_INVENTORY.md",
    ":(exclude)scripts/ci/check_migration_gates.py",
    # TASK-509: the migration test must *contain* a schema-1 device document
    # (with the retired member) to prove that the configuration gate refuses it
    # and leaves it byte-identical.  That single test file is the only product
    # file allowed to name the retired member; nothing it emits reaches the
    # device, and no other file in the tree may name it.
    ":(exclude)tests/ha_migration/ha_migration_test.c",
)

# The product profile must keep the closure the product code needs: a symbol
# the Kconfig graph silently drops would otherwise surface as a link error or
# as a missing feature rather than as a configuration error.
REQUIRED_PROFILE_SYMBOLS = (
    "CONFIG_HQ_PLATFORM_ESP=y",
    "CONFIG_HQ_OSAL=y",
    "CONFIG_HQ_STORAGE=y",
    "CONFIG_HQ_APP_SERVICES=y",
    "CONFIG_HQ_HAL=y",
    "CONFIG_HQ_INPUT=y",
    "CONFIG_HQ_WIFI=y",
    "CONFIG_HQ_MONGOOSE=y",
    "CONFIG_HQ_NET=y",
    "CONFIG_HQ_NET_WIFI=y",
    "CONFIG_HQ_MQTT=y",
    "CONFIG_HQ_MQTT_BACKEND_MONGOOSE=y",
    "CONFIG_HQ_WIFI_PROVISIONING=y",
    "CONFIG_HQ_INTEGRATION_THINGSBOARD=y",
    "CONFIG_HQ_THINGSBOARD=y",
    "CONFIG_HQ_APP_GATE_NETWORK=y",
    "CONFIG_HQ_APP_GATE_PROVISIONING=y",
    "CONFIG_HQ_APP_GATE_TLS=y",
    "CONFIG_HQ_APP_GATE_SYNC=y",
)

PLATFORM_COMPONENTS = (
    "hq_osal", "hq_hal", "hq_storage", "hq_app_services", "hq_input",
    "hq_wifi", "hq_mongoose", "hq_mqtt", "hq_net", "hq_wifi_provisioning",
    "hq_integration", "hq_thingsboard",
)

README_PIN = re.compile(r"pinned to commit\s+`([0-9a-f]{40})`")

# TASK-509: the document fixtures of the data migration.  They are the ones
# `scripts/manufacturing/generate_ha_payload.py` emits (its self-test asserts
# byte equality) and `tests/ha_migration` validates with the real app_config and
# mqtt_cfg validators, so a missing fixture would silently widen the gap between
# the generator and the firmware validators.
HA_MIGRATION_FIXTURES = (
    "device_v2.json",
    "manufacturing_v1.json",
    "ha_mqtt.json",
    "tb_mqtt_v1.json",
)

CONFIRMATION_OWNER = "components/ota_manager/ota_boot_confirm.c"

_COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)


def strip_comments(text: str) -> str:
    """Remove C comments while keeping the line count (and the line numbers)."""
    return _COMMENT.sub(lambda match: "\n" * match.group(0).count("\n"), text)


class Gates:
    def __init__(self, repo_root: Path) -> None:
        self.root = repo_root
        self.failures = 0

    def git(self, *args: str) -> str:
        result = subprocess.run(["git", *args], cwd=self.root, check=False,
                                capture_output=True, text=True)
        if result.returncode not in (0, 1):
            raise SystemExit(f"git {' '.join(args)} failed:\n{result.stderr}")
        return result.stdout

    def check(self, ok: bool, message: str, detail: str = "") -> bool:
        print(("PASS: " if ok else "FAIL: ") + message)
        if not ok:
            self.failures += 1
            if detail:
                print("\n".join("  " + line for line in detail.splitlines()))
        return ok

    def read(self, relative: str) -> str:
        return (self.root / relative).read_text(encoding="utf-8")

    def grep(self, pattern: str, *roots: str) -> str:
        return self.git("grep", "-I", "-n", "-E", pattern, "--", *roots)

    # -- gate 1 -----------------------------------------------------------
    def gate_readme_pin(self) -> None:
        pin = README_PIN.search(self.read("README.md"))
        gitlink = self.git("ls-files", "-s", "platform/hq_platform").split()
        recorded = gitlink[1] if len(gitlink) > 1 else ""
        expected = pin.group(1) if pin else ""
        self.check(bool(expected) and expected == recorded,
                   f"README pin equals the gitlink ({recorded[:12] or 'missing'})",
                   f"README: {expected or 'no pinned commit line'}\n"
                   f"gitlink: {recorded or 'missing'}")

    # -- gate 2 -----------------------------------------------------------
    def gate_retired_symbols(self) -> None:
        for name, pattern, roots in RETIRED_PATTERNS:
            hits = self.grep(pattern, *roots, *EXCLUDED_PATHS)
            self.check(not hits, f"no {name} left in a product file", hits)

    # -- gate 3 -----------------------------------------------------------
    def gate_rollback_symbol(self) -> None:
        for relative in DEFAULTS_FILES:
            self.check("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y"
                       in self.read(relative),
                       f"CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y in {relative}")

    # -- gate 4 -----------------------------------------------------------
    def gate_confirmation_owner(self) -> None:
        # Comments and the header contract name the function on purpose, so the
        # call sites are searched in comment-stripped product C sources: the
        # boot-confirm adapter must be the only caller.
        call = re.compile(r"osal_ota_confirm_running_image\s*\(")
        offenders = []
        for path in sorted((self.root / "main").rglob("*.c")) + sorted(
                (self.root / "components").rglob("*.c")):
            relative = str(path.relative_to(self.root))
            if relative == CONFIRMATION_OWNER:
                continue
            code = strip_comments(path.read_text(encoding="utf-8"))
            for number, line in enumerate(code.splitlines(), 1):
                if call.search(line):
                    offenders.append(f"{relative}:{number}:{line.strip()}")
        self.check(not offenders,
                   "calls to the OSAL confirmation come only from "
                   f"{CONFIRMATION_OWNER}", "\n".join(offenders))

        adapter = self.read(CONFIRMATION_OWNER)
        online = adapter.find("osal_ota_needs_confirmation")
        confirm = adapter.find("osal_ota_confirm_running_image")
        self.check(0 <= online < confirm,
                   "the adapter confirms only after the online predicate")

        main = self.read("main/app_main.c")
        poll = main.find("ota_boot_confirm_poll(")
        online_branch = main.find("APP_STATE_ONLINE")
        self.check(poll >= 0, "the supervisor polls the boot confirmation")
        self.check(poll >= 0 and online_branch >= 0,
                   "app_main.c wires the ONLINE state and the poll")

    # -- gate 5 -----------------------------------------------------------
    def gate_host_projects(self) -> None:
        disk = {str(path.parent.relative_to(self.root / "tests"))
                for path in (self.root / "tests").rglob("CMakeLists.txt")}
        workflow = self.read(".github/workflows/build.yml")
        block = re.search(r"projects=\((.*?)\n\s*\)", workflow, re.S)
        listed = set(block.group(1).split()) if block else set()
        self.check(bool(listed), "the CI workflow lists host test projects")
        missing = sorted(disk - listed)
        extra = sorted(listed - disk)
        self.check(not missing,
                   f"CI runs every host test project ({len(disk)} in tree)",
                   "not listed: " + ", ".join(missing))
        self.check(not extra, "CI lists no host project that does not exist",
                   "not in tree: " + ", ".join(extra))

    # -- gate 6 -----------------------------------------------------------
    def gate_profile(self) -> None:
        self.check(DEFAULT_PROFILE in self.read("CMakeLists.txt"),
                   f"the root project builds {DEFAULT_PROFILE}")
        profile = self.read(DEFAULT_PROFILE)
        missing = [symbol for symbol in REQUIRED_PROFILE_SYMBOLS
                   if symbol not in profile]
        self.check(not missing,
                   "the product profile keeps its component closure",
                   "\n".join(f"missing: {symbol}" for symbol in missing))

        kconfig = self.read("platform/hq_platform/cmake/hq_components.cmake")
        unknown = [name for name in PLATFORM_COMPONENTS
                   if not re.search(rf"hq_register_component\({name}\b", kconfig)]
        self.check(not unknown,
                   "every requested component exists in the pinned platform "
                   "registry",
                   "unknown: " + ", ".join(unknown))

    # -- gate 7 -----------------------------------------------------------
    def gate_ci_workflow(self) -> None:
        workflow = self.read(".github/workflows/build.yml")
        self.check("idf.py build" in workflow,
                   "the ESP job builds the configured profile")
        self.check("fullclean" in workflow,
                   "the ESP job builds from a clean tree")
        self.check("HQ_DEFCONFIG" not in workflow,
                   "the ESP job does not override the product defconfig")
        self.check("kconfiglib" in workflow,
                   "the ESP job installs kconfiglib for the profile generator")
        host_job = workflow.split("host-tests:", 1)
        self.check(len(host_job) == 2 and "kconfiglib" in host_job[1],
                   "the host job installs kconfiglib, which the platform "
                   "configure step requires")
        self.check("server/scripts/test_pki.py" in workflow,
                   "the host job runs the PKI tests")
        self.check("provision_ha_device.py --self-test" in workflow,
                   "the host job runs the D6 provisioning self-test")
        # TASK-509: the data-migration generator is gated the same way, and the
        # fixtures it emits are the ones tests/ha_migration feeds to the real C
        # validators, so the whole migration document set is validated on every
        # change without a device.
        self.check("generate_ha_payload.py --self-test" in workflow,
                   "the host job runs the migration generator self-test")
        fixtures = self.root / "tests" / "ha_migration" / "fixtures"
        missing_fixtures = [name for name in HA_MIGRATION_FIXTURES
                            if not (fixtures / name).is_file()]
        self.check(not missing_fixtures,
                   "the migration fixtures exist for the host test",
                   "missing: " + ", ".join(missing_fixtures))

    # -- gate 8 -----------------------------------------------------------
    def gate_ha_profile_ota(self) -> None:
        """The HA profile keeps D3 (c): no OTA trigger, L5 confirmation kept."""
        profile = self.read(HA_PROFILE)

        present = [symbol for symbol in HA_PROFILE_FORBIDDEN_SYMBOLS
                   if symbol in profile]
        self.check(not present,
                   "the HA profile keeps the OTA download/apply path out",
                   "\n".join(f"unexpected: {symbol}" for symbol in present))
        self.check("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y" in profile,
                   "the HA profile keeps the bootloader rollback symbol")

        cmake = self.read(OTA_MANAGER_CMAKE)
        self.check(OTA_CONFIRM_SOURCE.rsplit("/", 1)[1]
                   in self.read(OTA_CONFIRM_SOURCE) and
                   "ota_boot_confirm.c" in cmake,
                   "the HA image keeps the integration-neutral boot "
                   "confirmation source", cmake)
        # `tb_ota_manager` must stay a ThingsBoard-only requirement: the
        # component may only ask for `hq_thingsboard` (which carries it) inside
        # the profile gate.
        tb_gate = cmake.split("CONFIG_HQ_INTEGRATION_THINGSBOARD", 1)
        self.check(len(tb_gate) == 2 and "hq_thingsboard" in tb_gate[1],
                   "ota_manager requests hq_thingsboard only under the "
                   "ThingsBoard profile gate", cmake)

    # -- gate 9 -----------------------------------------------------------
    def gate_timer_task_stack(self) -> None:
        """The FreeRTOS timer task stack must hold the MQTT command frame."""
        text = self.read("sdkconfig.defaults")
        match = re.search(rf"^{TIMER_TASK_STACK_SYMBOL}=(\d+)$", text, re.M)
        value = int(match.group(1)) if match else 0
        self.check(value >= TIMER_TASK_STACK_MIN,
                   f"{TIMER_TASK_STACK_SYMBOL} >= {TIMER_TASK_STACK_MIN} in "
                   "sdkconfig.defaults (the MQTT command queue is built on the "
                   "timer task; TASK-507)",
                   f"found: {value or 'unset'}")

    def run(self) -> int:
        self.gate_readme_pin()
        self.gate_retired_symbols()
        self.gate_rollback_symbol()
        self.gate_confirmation_owner()
        self.gate_host_projects()
        self.gate_profile()
        self.gate_ci_workflow()
        self.gate_ha_profile_ota()
        self.gate_timer_task_stack()
        print(f"== {self.failures} failure(s)")
        return 1 if self.failures else 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument(
        "--repo-root", default=str(Path(__file__).resolve().parents[2]),
        help="repository root (default: two levels above this script)")
    args = parser.parse_args(argv)
    return Gates(Path(args.repo_root)).run()


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
