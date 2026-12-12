#!/usr/bin/env bash
#
# scripts/ci/profile_builds.sh — build both product profiles (TASK-511)
#
# The single definition of "build the product" for this repository: the two
# product profiles of the tree (D7) are built here in turn, each into its own
# build directory with its own sdkconfig, so both images are produced from the
# same clean source tree and neither selection leaks into the other.
#
# The workflow (.github/workflows/build.yml, job `build-esp32`) calls this
# script, and TESTING.md §9 records it as the local equivalent of that job, so
# CI and a developer run are the same commands and not two diverging copies.
#
# Profiles (defconfig/ owns the component closure, HQ_PROFILE selects it):
#
#   thingsboard    defconfig/kitchen_led_controller.defconfig     (the default)
#   homeassistant  defconfig/kitchen_led_controller_ha.defconfig
#
# Every profile is built from a fullclean state: the profile selection changes
# configuration symbols, and a stale `build/` directory would otherwise carry a
# previous profile's objects into the next one.
#
# Usage:
#   source ~/esp-idf/export.sh
#   bash scripts/ci/profile_builds.sh              # both profiles
#   bash scripts/ci/profile_builds.sh homeassistant  # one of them
#
# Environment:
#   IDF_PATH         ESP-IDF location (required: the script builds firmware)
#   HQ_BUILD_ROOT    build directory root (default: <repo>/build/ci-profiles)
#   IDF_EXTRA_FLAGS  extra `idf.py` flags appended to each invocation
#
# Exit status 0 when every requested profile builds, 1 otherwise. A failing
# profile is attributed to its name instead of aborting the loop, so one run
# reports the state of both images and a failure in one cannot hide the other.

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(dirname "$(dirname "$SCRIPT_DIR")")"
cd "$REPO_ROOT" || exit 1

# Profile name -> defconfig. The order is the build order and the ThingsBoard
# profile comes first because it is the default of the root CMakeLists.txt
# (D1 closed as "retain both profiles" in TASK-517, so the default is
# unchanged; D7 keeps this mapping the only place profile -> defconfig lives).
PROFILE_NAMES=(thingsboard homeassistant)
declare -A PROFILE_DEFCONFIG=(
    [thingsboard]="defconfig/kitchen_led_controller.defconfig"
    [homeassistant]="defconfig/kitchen_led_controller_ha.defconfig"
)

BUILD_ROOT="${HQ_BUILD_ROOT:-$REPO_ROOT/build/ci-profiles}"
IDF_EXTRA_FLAGS="${IDF_EXTRA_FLAGS:-}"

failures=0
built=()

log() { printf '\n==> %s\n' "$*"; }
bad() { printf '    FAIL: %s\n' "$*" >&2; failures=$((failures + 1)); }

if [ -z "${IDF_PATH:-}" ]; then
    echo "IDF_PATH is not set: source the ESP-IDF export script first." >&2
    echo "  source ~/esp-idf/export.sh" >&2
    exit 1
fi

# Requested profile list: every profile when no argument is given.
requested=("$@")
if [ "${#requested[@]}" -eq 0 ]; then
    requested=("${PROFILE_NAMES[@]}")
fi

for profile in "${requested[@]}"; do
    defconfig="${PROFILE_DEFCONFIG[$profile]:-}"
    if [ -z "$defconfig" ]; then
        bad "unknown profile '$profile' (known: ${PROFILE_NAMES[*]})"
        continue
    fi
    if [ ! -f "$defconfig" ]; then
        bad "defconfig for profile '$profile' is missing: $defconfig"
        continue
    fi

    build_dir="$BUILD_ROOT/$profile"
    log "Profile '$profile' ($defconfig) into $build_dir"

    # Each profile owns its build directory and its sdkconfig: the selection
    # variable changes Kconfig symbols, so a shared directory would mix the two
    # images. fullclean on an existing directory removes the stale objects, and
    # on a fresh one it is a no-op (it reports the missing directory and exits
    # 0), which keeps the loop uniform.
    if ! idf.py -B "$build_dir" -DSDKCONFIG="$build_dir/sdkconfig" \
            -DHQ_PROFILE="$profile" $IDF_EXTRA_FLAGS fullclean; then
        bad "fullclean failed for profile '$profile'"
        continue
    fi
    if ! idf.py -B "$build_dir" -DSDKCONFIG="$build_dir/sdkconfig" \
            -DHQ_PROFILE="$profile" $IDF_EXTRA_FLAGS build; then
        bad "build failed for profile '$profile' ($defconfig)"
        continue
    fi

    image="$build_dir/kitchen_led_controller.bin"
    if [ ! -f "$image" ]; then
        bad "profile '$profile' built without producing $image"
        continue
    fi
    printf '    PASS: %s -> %s (%s bytes)\n' \
        "$profile" "$image" "$(wc -c < "$image")"
    built+=("$profile")
done

printf '\n== PROFILE BUILD SUMMARY: %d built, %d failure(s)\n' \
    "${#built[@]}" "$failures"
[ "$failures" -eq 0 ] || exit 1
