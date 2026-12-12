#!/usr/bin/env bash
#
# scripts/ci/host_matrix.sh — the host test matrix (TASK-511)
#
# Runs the whole host job of the CI: every host project below tests/, the
# Python tooling checks and nothing that needs a device. The workflow
# (.github/workflows/build.yml, job `host-tests`) calls this script and
# TESTING.md §9 records it as the local equivalent, so CI and a developer run
# are the same commands instead of two copies that drift apart.
#
# The project list is discovered from the tree — every directory below tests/
# that has a CMakeLists.txt — instead of being written down here, so a new host
# project is part of the matrix the moment it exists. Gate 5 of
# scripts/ci/check_migration_gates.py keeps the workflow pointed at this
# script, so a workflow that stops calling it fails a gate.
#
# Broker-dependent suites run in the same matrix and keep their skip semantics:
# a test registered with SKIP_RETURN_CODE 77 reports *Skipped* in ctest when its
# broker is unavailable and never a pass:
#
#   tests/ha_application   ha_broker_integration_tests needs an mTLS listener
#                          and operator certificates (HQ_HA_IT_CERT_DIR,
#                          HQ_HA_IT_BROKER_URL)
#   tests/tb_application   tb_broker_integration_tests needs a plaintext broker
#                          at TB_IT_MQTT_URL (the workflow starts mosquitto on
#                          127.0.0.1:1884 for it)
#
# A skipped test does not fail the run — ctest exits 0 — and every skipped test
# is listed in the summary as NOT RUN, so an unavailable environment is never
# recorded as evidence. The platform's own transport/discovery/last-will broker
# behaviour is covered by the pinned platform's job
# (platform/hq_platform/scripts/validate_broker_integration_tests.sh) and is
# deliberately not duplicated here.
#
# Usage:
#   bash scripts/ci/host_matrix.sh          # build and run the whole matrix
#   bash scripts/ci/host_matrix.sh --list   # print the discovered projects
#
# Environment:
#   HQ_HOST_BUILD_ROOT   build directory root (default: <repo>/build/ci-host)
#   TB_IT_MQTT_URL       broker of tests/tb_application's broker suite
#   HQ_HA_IT_CERT_DIR    certificate set of tests/ha_application's mTLS suite
#   HQ_HA_IT_BROKER_URL  its endpoint
#
# Exit status 0 when every project configures, builds and its ctest run passes
# and every Python check passes, 1 otherwise.

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"
cd "$REPO_ROOT" || exit 1

BUILD_ROOT="${HQ_HOST_BUILD_ROOT:-$REPO_ROOT/build/ci-host}"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
case "$BUILD_ROOT" in
    /|"") echo "Refusing to use '$BUILD_ROOT' as the build root." >&2; exit 1 ;;
esac
mkdir -p "$BUILD_ROOT" || exit 1

discover_projects() {
    find tests -name CMakeLists.txt -print | sed 's|/CMakeLists.txt$||' \
        | sed 's|^tests/||' | sort
}

if [ "${1:-}" = "--list" ]; then
    discover_projects
    exit 0
fi

projects=()
while IFS= read -r project; do
    projects+=("$project")
done < <(discover_projects)

if [ "${#projects[@]}" -eq 0 ]; then
    echo "No host test project found below tests/." >&2
    exit 1
fi

failures=0
ran_tests=0
skipped_tests=()

log()   { printf '\n==> %s\n' "$*"; }
bad()   { printf '    FAIL: %s\n' "$*" >&2; failures=$((failures + 1)); }
notrun() { printf '    NOT RUN: %s\n' "$*"; skipped_tests+=("$*"); }

# ---------------------------------------------------------------------------
# The C host projects: configure, build and run each with ctest.
# ---------------------------------------------------------------------------
for project in "${projects[@]}"; do
    build_dir="$BUILD_ROOT/${project//\//_}"
    log "Host project tests/$project"

    # A nested project (tests/network_manager/concurrency) is its own CMake
    # project, so it gets its own build directory and cannot collide with the
    # parent's. The directory is recreated so no run reuses stale objects.
    rm -rf "$build_dir"
    if ! cmake -S "tests/$project" -B "$build_dir" \
            > "$build_dir.configure.log" 2>&1; then
        bad "configure failed: tests/$project (log: $build_dir.configure.log)"
        tail -n 40 "$build_dir.configure.log" >&2
        continue
    fi
    if ! cmake --build "$build_dir" --parallel "$JOBS" \
            > "$build_dir.build.log" 2>&1; then
        bad "build failed: tests/$project (log: $build_dir.build.log)"
        tail -n 60 "$build_dir.build.log" >&2
        continue
    fi

    ctest_log="$build_dir.ctest.log"
    if ! ctest --test-dir "$build_dir" --output-on-failure \
            > "$ctest_log" 2>&1; then
        bad "ctest failed: tests/$project (log: $ctest_log)"
        tail -n 60 "$ctest_log" >&2
        continue
    fi

    total="$(sed -n 's|^[0-9]*% tests passed, .* out of \([0-9]*\).*$|\1|p' \
             "$ctest_log" | head -1)"
    ran_tests=$((ran_tests + ${total:-0}))
    printf '    PASS: tests/%s (%s test(s))\n' "$project" "${total:-?}"

    # `The following tests did not run:` lists every SKIP_RETURN_CODE test, so
    # it is exactly the set that must be reported as not run.
    while IFS= read -r name; do
        [ -n "$name" ] || continue
        notrun "tests/$project: $name"
    done < <(awk '/The following tests did not run:/{flag=1; next}
                  flag && /^[[:space:]]+[0-9]+ - /{print}
                  flag && !/^[[:space:]]+[0-9]+ - /{flag=0}' "$ctest_log" \
             | sed 's/^[[:space:]]*[0-9]\+ - //; s/ (.*$//')
done

# ---------------------------------------------------------------------------
# The Python checks of the job. Each needs neither a device nor operator
# material, and each is the documented entry point of its own tooling.
# ---------------------------------------------------------------------------
log "Development PKI tooling (server/scripts/test_pki.py)"
if python3 server/scripts/test_pki.py; then
    printf '    PASS: PKI tooling tests\n'
else
    bad "server/scripts/test_pki.py failed"
fi

# TASK-508 / TASK-509: the provisioning and migration tools are gated here
# because they need neither a device nor littlefs_util nor operator
# certificates. Their self-tests mint throwaway material into a temporary
# directory; the migration fixtures they emit are the ones tests/ha_migration
# feeds to the real app_config and mqtt_cfg validators.
log "Manufacturing tooling self-tests (D6 provisioning, H4 migration)"
for script in scripts/manufacturing/provision_ha_device.py \
              scripts/manufacturing/generate_ha_payload.py; do
    if ! python3 -m py_compile "$script"; then
        bad "does not compile: $script"
        continue
    fi
    if ! python3 "$script" --self-test; then
        bad "self-test failed: $script --self-test"
    else
        printf '    PASS: %s --self-test\n' "$script"
    fi
done

printf '\n== HOST MATRIX SUMMARY: %d project(s), %d ctest test(s), %d failure(s)\n' \
    "${#projects[@]}" "$ran_tests" "$failures"
if [ "${#skipped_tests[@]}" -gt 0 ]; then
    printf '   Not run (%d test(s), no broker or no operator material):\n' \
        "${#skipped_tests[@]}"
    for entry in "${skipped_tests[@]}"; do
        printf '     - %s\n' "$entry"
    done
fi
[ "$failures" -eq 0 ] || exit 1
