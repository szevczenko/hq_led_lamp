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
5. the CI host matrix (``scripts/ci/host_matrix.sh``) covers every host test
   project in the tree,
6. both product profiles the tree ships keep the component closure that exists
   in the pinned platform,
7. the CI workflow delegates its work to ``scripts/ci/`` and contains neither
   secret material nor a hardware-dependent step,
8. the Home Assistant profile keeps the OTA download/apply path out (D3 = (c)
   defer) while keeping the rollback symbol and the integration-neutral boot
   confirmation,
9. `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH` stays large enough for the platform
   MQTT command frame, which its software-timer callbacks build on the FreeRTOS
   timer task (the TASK-507 on-target finding),
10. the ThingsBoard disposition D1 (closed as **retain** by TASK-517,
    `docs/HA_MIGRATION_PLAN.md` §5.1/§11) is still the delivered state: the
    retained components, the ThingsBoard session module, the host project and
    the operator scripts exist and are wired, both defconfigs are still built,
    and the decision is still recorded with its date and approver.  A silent
    deletion of the retained profile fails here instead of surfacing later as a
    dangling reference.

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

# The two CI scripts the workflow calls. They are also what a developer runs
# locally (TESTING.md §9), so the gates below check the scripts, not a copy of
# their content inside the workflow.
PROFILE_BUILDS_SCRIPT = "scripts/ci/profile_builds.sh"
HOST_MATRIX_SCRIPT = "scripts/ci/host_matrix.sh"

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

# TASK-517 closed D1 as "retain both profiles" (docs/HA_MIGRATION_PLAN.md
# §5.1/§11, docs/CLEANUP_INVENTORY.md §13).  The retained state is a delivered
# artifact, not documentation: if one of these paths disappears the tree has
# silently moved to the remove branch without its own task, approval and cleanup
# record.  Each entry is (path, what breaks without it).
DISPOSITION_RETAINED_PATHS = (
    ("components/tb_application/CMakeLists.txt",
     "ThingsBoard application layer component"),
    ("components/tb_application/include/tb_application.h",
     "ThingsBoard application layer public header"),
    ("components/tb_application/README.md",
     "retained-profile status record of the component"),
    ("components/tb_provisioning/CMakeLists.txt",
     "ThingsBoard bootstrap-enrollment component"),
    ("main/session_thingsboard.c",
     "ThingsBoard-profile integration session module"),
    ("tests/tb_application/CMakeLists.txt",
     "ThingsBoard application host test project"),
    ("scripts/thingsboard/README.md",
     "ThingsBoard operator/test script suite"),
    ("scripts/ci/profile_builds.sh",
     "the script that builds both product profiles"),
)

# The date the product owner closed D1 (TASK-517).  It is pinned so the
# disposition cannot lose its date in a later documentation edit.
DISPOSITION_DATE = "2026-12-12"

# The two paths that must name the retain decision in prose, so the disposition
# cannot be silently reversed by a documentation edit either: (path, pattern).
DISPOSITION_RECORDS = (
    ("components/tb_application/README.md", r"Profile status"),
    ("docs/HA_MIGRATION_PLAN.md", r"5\.1 D1 .*retain"),
    ("docs/HA_MIGRATION_PLAN.md", r"11\. ThingsBoard disposition executed"),
    ("docs/CLEANUP_INVENTORY.md", r"13\. ThingsBoard disposition"),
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

# The product profiles must keep the closure the product code needs: a symbol
# the Kconfig graph silently drops would otherwise surface as a link error or
# as a missing feature rather than as a configuration error.
#
# TASK-511 pins both profiles, not only the default one: the two images are
# built by the same CI job, so a profile that stops requesting a component the
# product code uses would otherwise fail as a link error in one image only, and
# only when someone builds that profile. The closures differ in exactly the
# integration: the ThingsBoard profile needs its integration, its application
# layer and the SYNC gate, the Home Assistant profile needs `hq_homeassistant`
# (which the product's `ha_application` reaches through the `hq_integration`
# contract) and no SYNC gate - HQ_APP_GATE_SYNC depends on HQ_THINGSBOARD,
# which this profile does not build, and D5 keeps the fail-off default instead.
PROFILE_SYMBOL_CLOSURES = {
    DEFAULT_PROFILE: (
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
    ),
    HA_PROFILE: (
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
        "CONFIG_HQ_INTEGRATION_HOMEASSISTANT=y",
        "CONFIG_HQ_HOMEASSISTANT=y",
        "CONFIG_HQ_APP_GATE_NETWORK=y",
        "CONFIG_HQ_APP_GATE_PROVISIONING=y",
        "CONFIG_HQ_APP_GATE_TLS=y",
        # D5: no desired-state synchronization under Home Assistant, so the
        # SYNC gate is out of the closure - and must stay out, because the
        # symbol depends on HQ_THINGSBOARD.
        "# CONFIG_HQ_APP_GATE_SYNC is not set",
    ),
}

# The profile selection variable of D7. The root CMakeLists.txt resolves it to
# a defconfig and the ESP job passes it per profile (scripts/ci/profile_builds.sh
# maps the profile name to its defconfig, so the mapping exists in one place
# only).
PROFILE_SELECTION_VARIABLE = "HQ_PROFILE"

# Profile name -> defconfig of the ESP job. Read from the script so the gate
# follows the same single source the workflow calls.
PROFILE_BUILD_NAMES = ("thingsboard", "homeassistant")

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

    def executable_workflow(self) -> str:
        """The workflow without its comment lines.

        The gates below ask whether the workflow *does* something (runs a
        script, or holds a copy of a command) - not whether it mentions it. Its
        comments name the scripts and the checks on purpose, to say where they
        run, so only the executable lines count.
        """
        return "\n".join(
            line for line in self.read(".github/workflows/build.yml").splitlines()
            if not line.lstrip().startswith("#"))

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
        """The host matrix script covers every host project in the tree."""
        disk = {str(path.parent.relative_to(self.root / "tests"))
                for path in (self.root / "tests").rglob("CMakeLists.txt")}
        script = self.read(HOST_MATRIX_SCRIPT)
        self.check("discover_projects" in script,
                   f"{HOST_MATRIX_SCRIPT} discovers the projects from the tree")
        # The script has to *discover* the projects, so the gate proves that its
        # discovery and the tree agree instead of trusting a list: it asks the
        # script itself (`--list`) and compares the answer with the tree.
        listed = subprocess.run(
            ["bash", HOST_MATRIX_SCRIPT, "--list"], cwd=self.root, check=False,
            capture_output=True, text=True)
        found = set(listed.stdout.split())
        self.check(listed.returncode == 0 and bool(found),
                   f"{HOST_MATRIX_SCRIPT} --list returns the host projects",
                   listed.stderr)
        missing = sorted(disk - found)
        self.check(not missing,
                   f"the host matrix runs every host test project "
                   f"({len(disk)} in tree)",
                   "not discovered: " + ", ".join(missing))

        workflow = self.executable_workflow()
        self.check(HOST_MATRIX_SCRIPT in workflow,
                   f"the workflow runs {HOST_MATRIX_SCRIPT} instead of an "
                   "inlined project list")

    # -- gate 6 -----------------------------------------------------------
    def gate_profile(self) -> None:
        self.check(DEFAULT_PROFILE in self.read("CMakeLists.txt"),
                   f"the root project builds {DEFAULT_PROFILE}")
        self.check(HA_PROFILE in self.read("CMakeLists.txt"),
                   f"the root project builds {HA_PROFILE}")
        root_cmake = self.read("CMakeLists.txt")
        self.check(PROFILE_SELECTION_VARIABLE in root_cmake,
                   f"the root project selects the profile with "
                   f"{PROFILE_SELECTION_VARIABLE}")

        # Both closures, through the script that builds both profiles: the
        # mapping profile -> defconfig must name both defconfigs, so building
        # "every profile" cannot silently mean only one of them.
        builds = self.read(PROFILE_BUILDS_SCRIPT)
        for profile in PROFILE_BUILD_NAMES:
            self.check(re.search(rf"\[\s*{profile}\s*\]=", builds) is not None,
                       f"{PROFILE_BUILDS_SCRIPT} maps the '{profile}' profile "
                       "to a defconfig")
            self.check(re.search(rf"\[\s*{profile}\s*\]=\"?\S*defconfig/"
                                 rf"kitchen_led_controller[^\"]*\"?", builds)
                       is not None,
                       f"{PROFILE_BUILDS_SCRIPT} names the '{profile}' defconfig")
        for defconfig in (DEFAULT_PROFILE, HA_PROFILE):
            self.check(defconfig in builds,
                       f"{PROFILE_BUILDS_SCRIPT} builds {defconfig}")

        for profile, symbols in PROFILE_SYMBOL_CLOSURES.items():
            text = self.read(profile)
            missing = [symbol for symbol in symbols if symbol not in text]
            self.check(not missing,
                       f"the profile {profile} keeps its component closure",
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
        """The workflow delegates to scripts/ci and stays secret/hardware free."""
        workflow = self.read(".github/workflows/build.yml")
        executable = self.executable_workflow()

        self.check(PROFILE_BUILDS_SCRIPT in executable,
                   f"the ESP job runs {PROFILE_BUILDS_SCRIPT} instead of an "
                   "inlined single-profile build")
        self.check("idf.py build" not in executable,
                   "the ESP job holds no divergent copy of the profile build")
        self.check("HQ_DEFCONFIG" not in executable,
                   "the ESP job does not override the product defconfig")
        self.check("kconfiglib" in workflow,
                   "the ESP job installs kconfiglib for the profile generator")
        host_job = workflow.split("host-tests:", 1)
        self.check(len(host_job) == 2 and "kconfiglib" in host_job[1],
                   "the host job installs kconfiglib, which the platform "
                   "configure step requires (TASK-416)")

        # The Python checks live in the host matrix script, which the workflow
        # calls; they are asserted there rather than copied into the workflow.
        matrix = self.read(HOST_MATRIX_SCRIPT)
        for check, what in (
                ("server/scripts/test_pki.py", "the PKI tests"),
                ("provision_ha_device.py", "the D6 provisioning self-test"),
                ("generate_ha_payload.py", "the migration generator self-test"),
        ):
            self.check(check in matrix,
                       f"the host matrix runs {what}")
            self.check(check not in executable,
                       f"the workflow does not duplicate {what}")

        fixtures = self.root / "tests" / "ha_migration" / "fixtures"
        missing_fixtures = [name for name in HA_MIGRATION_FIXTURES
                            if not (fixtures / name).is_file()]
        self.check(not missing_fixtures,
                   "the migration fixtures exist for the host test",
                   "missing: " + ", ".join(missing_fixtures))

        # Neither secret material nor a hardware-dependent step may reach the
        # workflow: the CI has no device and no operator certificates, so a step
        # that needs them could only fail (or, worse, pass on a checked-in key).
        secret_patterns = (
            ("private key block", r"-----BEGIN [A-Z ]*PRIVATE KEY-----"),
            ("HA long-lived token", r"HQ_HA_TOKEN"),
            ("certificate material path", r"hq-mqtt-certs"),
            ("serial device", r"/dev/tty(USB|ACM)"),
            ("flash step", r"\bidf\.py\b[^\n]*\bflash\b"),
            ("monitor step", r"\bidf\.py\b[^\n]*\bmonitor\b"),
            ("esptool invocation", r"\besptool(\.py)?\b"),
        )
        for name, pattern in secret_patterns:
            hits = [f"{number}:{line.strip()}"
                    for number, line in enumerate(workflow.splitlines(), 1)
                    if re.search(pattern, line)]
            self.check(not hits,
                       f"the workflow has no {name}",
                       "\n".join(hits))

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

    # -- gate 10 ----------------------------------------------------------
    def gate_thingsboard_disposition(self) -> None:
        """D1 stays closed as retain: the retained profile is still delivered."""
        missing = [f"{path} ({what})" for path, what in
                   DISPOSITION_RETAINED_PATHS
                   if not (self.root / path).is_file()]
        self.check(not missing,
                   "the retained ThingsBoard profile has every delivered path "
                   "(D1 = retain, TASK-517)",
                   "\n".join(f"missing: {entry}" for entry in missing))

        # Both defconfigs must still be built: retention means the two images,
        # not only the one the tree happens to build by default.
        builds = self.read(PROFILE_BUILDS_SCRIPT)
        absent = [defconfig for defconfig in (DEFAULT_PROFILE, HA_PROFILE)
                  if defconfig not in builds]
        self.check(not absent,
                   f"{PROFILE_BUILDS_SCRIPT} still builds both retained profiles",
                   "\n".join(f"missing: {defconfig}" for defconfig in absent))

        # The profile session split is what keeps the two application layers
        # mutually exclusive; dropping the ThingsBoard branch would delete the
        # retained profile's wiring without removing its files.
        main_cmake = self.read("main/CMakeLists.txt")
        self.check("session_thingsboard.c" in main_cmake
                   and "tb_application" in main_cmake,
                   "main/CMakeLists.txt still wires the ThingsBoard session and "
                   "its application component")

        # The decision itself: a date, an approver and the prose records, so a
        # silent reversal is a gate failure rather than an undocumented change.
        for relative, pattern in DISPOSITION_RECORDS:
            self.check(re.search(pattern, self.read(relative)) is not None,
                       f"{relative} still records the D1 retain disposition "
                       f"(/{pattern}/)")

        plan = self.read("docs/HA_MIGRATION_PLAN.md")
        disposition = plan.split("## 11. ThingsBoard disposition executed", 1)
        self.check(len(disposition) == 2, "the disposition section exists")
        recorded = disposition[1] if len(disposition) == 2 else ""
        self.check(DISPOSITION_DATE in recorded and "Approver" in recorded,
                   f"the disposition records the decision date "
                   f"({DISPOSITION_DATE}) and its approver")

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
        self.gate_thingsboard_disposition()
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
