#!/bin/bash
# Compiles each C file under shared/ in isolation with only the repository root
# on the include path (core's public headers and other shared/ components; no
# Pico SDK or ESP-IDF headers), checking C99 compliance and -Wall -Wextra
# -Wpedantic -Werror.

cd "$(dirname "${BASH_SOURCE[0]}")/.."

set -e

CC="${CC:-gcc}"

while IFS= read -r f; do
  $CC -std=c99 -fsyntax-only -Wall -Wextra -Wpedantic -Werror -I. "$f"
done < <(find shared -name '*.c' | sort)
