#!/bin/bash
# Compiles each C file under shared/ in isolation with only the repository root
# on the include path (core's public headers and other shared/ components; no
# Pico SDK or ESP-IDF headers), checking C99 compliance and -Wall -Wextra
# -Wpedantic -Werror. FatFs adapter files (*_fatfs.c) also receive FatFs's
# unpacked source directory as a system include path.

cd "$(dirname "${BASH_SOURCE[0]}")/.."

set -e

CC="${CC:-gcc}"

FATFS_CACHE=".cache/fatfs"
if [ ! -f "${FATFS_CACHE}/source/ff.h" ]; then
  mkdir -p "${FATFS_CACHE}"
  (cd "${FATFS_CACHE}" && cmake -E tar xf ../../resources/FatFs/ff16.zip)
fi
cp shared/fatfs/ffconf.h "${FATFS_CACHE}/source/ffconf.h"

while IFS= read -r f; do
  case "$f" in
    *_fatfs.c)
      $CC -std=c99 -fsyntax-only -Wall -Wextra -Wpedantic -Werror \
        -I. -isystem "${FATFS_CACHE}/source" "$f"
      ;;
    *)
      $CC -std=c99 -fsyntax-only -Wall -Wextra -Wpedantic -Werror -I. "$f"
      ;;
  esac
done < <(find shared -name '*.c' | sort)
