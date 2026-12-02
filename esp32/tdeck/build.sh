#!/bin/bash
# Builds the T-Deck runtime into build-esp32/tdeck.
#
#   ./esp32/tdeck/build.sh
#   ./esp32/tdeck/flash.js         # then flash it
#
# Environment:
#   YAX86_CORE_ROOT  Checkout whose core/ is compiled in. Defaults to this one.
#   IDF_PATH         Where ESP-IDF lives; its export.sh is sourced if idf.py
#                    is not already on the PATH.

set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
BUILD="$(cd ../.. && pwd)/build-esp32/tdeck"
CORE_ROOT="$(cd "${YAX86_CORE_ROOT:-../..}" && pwd)"

if ! command -v idf.py >/dev/null 2>&1; then
    if [ -z "${IDF_PATH:-}" ]; then
        echo "!! idf.py is not on the PATH and IDF_PATH is not set" >&2
        exit 1
    fi
    # shellcheck disable=SC1091
    . "$IDF_PATH/export.sh" >/dev/null
fi

idf.py -B "$BUILD" -DSDKCONFIG="$BUILD/sdkconfig" \
    -DYAX86_CORE_ROOT="$CORE_ROOT" build
