#!/bin/bash
# Builds the ESP32-S3 benchmark firmware into build-esp32/<memory>-<hot>/<opt>
# and reports what it costs. Name optimization levels to build more than one:
#
#   ./build.sh            # -O3, guest RAM in PSRAM, hot path in IRAM
#   ./build.sh O2 O3      # both levels, to compare
#
# Environment:
#   YAX86_CORE_ROOT           Checkout whose core/ is compiled in, for A/B'ing
#                             two core revisions against the same harness.
#                             Defaults to this one.
#   YAX86_ESP32_GUEST_MEMORY  psram (640KB, the default) or sram (128KB).
#   YAX86_ESP32_HOT           iram (the default) or flash.
#   IDF_PATH                  Where ESP-IDF lives; its export.sh is sourced
#                             if idf.py is not already on the PATH.

set -e
cd "$(dirname "${BASH_SOURCE[0]}")"

BUILD_ROOT="$(cd ../.. && pwd)/build-esp32"
CORE_ROOT="$(cd "${YAX86_CORE_ROOT:-../..}" && pwd)"
GUEST_MEMORY="${YAX86_ESP32_GUEST_MEMORY:-psram}"
HOT="${YAX86_ESP32_HOT:-iram}"
OPT_LEVELS=()

for arg in "$@"; do
    case "$arg" in
        O2|O3) OPT_LEVELS+=("$arg") ;;
        *)
            echo "Usage: build.sh [O2] [O3]" >&2
            exit 1
            ;;
    esac
done
if [ ${#OPT_LEVELS[@]} -eq 0 ]; then
    OPT_LEVELS=(O3)
fi

if ! command -v idf.py >/dev/null 2>&1; then
    if [ -z "${IDF_PATH:-}" ]; then
        echo "!! idf.py is not on the PATH and IDF_PATH is not set" >&2
        exit 1
    fi
    # shellcheck disable=SC1091
    . "$IDF_PATH/export.sh" >/dev/null
fi

for opt in "${OPT_LEVELS[@]}"; do
    build="$BUILD_ROOT/$GUEST_MEMORY-$HOT/$opt"
    echo "==> Building -$opt ($GUEST_MEMORY, $HOT) from $CORE_ROOT"
    # The sdkconfig is generated per build directory from sdkconfig.defaults,
    # rather than written into the source tree.
    idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" \
        -DYAX86_ESP32_OPT="$opt" \
        -DYAX86_ESP32_GUEST_MEMORY="$GUEST_MEMORY" \
        -DYAX86_ESP32_HOT="$HOT" \
        -DYAX86_CORE_ROOT="$CORE_ROOT" \
        build
done

echo
for opt in "${OPT_LEVELS[@]}"; do
    build="$BUILD_ROOT/$GUEST_MEMORY-$HOT/$opt"
    echo "==> -$opt: $build"
    idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" size 2>/dev/null |
        grep -E 'Used stat|IRAM|DRAM|Flash Code|Flash Data|Total image' || true
done
