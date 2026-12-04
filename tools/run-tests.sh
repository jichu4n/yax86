#!/bin/bash

cd "$(dirname "${BASH_SOURCE[0]}")/.."

set -ex

tools/check-unbundled.sh
tools/check-shared.sh
tools/check-public-symbols.sh
tools/check-namespace.ts
tools/run-typescript-type-check.sh
node --test pico/common/serial.test.ts shared/logfmt.test.ts shared/debug/client.test.ts

# Must run before ctest, which enumerates the downloaded opcodes at discovery
# time.
tools/download-cpu-hardware-tests.sh

ctest --test-dir build-native/core -j"$(getconf _NPROCESSORS_ONLN)" --output-on-failure
ctest --test-dir build-native/shared -j"$(getconf _NPROCESSORS_ONLN)" --output-on-failure
core/tests/cpu/cpu_demo_test.sh
