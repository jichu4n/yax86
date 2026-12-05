#!/bin/bash
# Compiles each C file under shared/ in isolation with only the repository root
# on the include path (core's public headers and other shared/ components; no
# Pico SDK or ESP-IDF headers), checking C99 compliance and -Wall -Wextra
# -Wpedantic -Werror. FatFs adapter files (*_fatfs.c) also receive FatFs's
# unpacked source directory as a system include path.

cd "$(dirname "${BASH_SOURCE[0]}")/.."

set -e

CC="${CC:-gcc}"

FATFS_ARCHIVE="resources/FatFs/ff16.zip"
FATFS_CACHE=".cache/fatfs"
if command -v sha256sum >/dev/null 2>&1; then
  FATFS_SHA="$(sha256sum "${FATFS_ARCHIVE}" | awk '{print $1}')"
else
  FATFS_SHA="$(shasum -a 256 "${FATFS_ARCHIVE}" | awk '{print $1}')"
fi
CACHED_SHA=""
if [ -f "${FATFS_CACHE}/.sha256" ]; then
  CACHED_SHA="$(cat "${FATFS_CACHE}/.sha256")"
fi
if [ ! -f "${FATFS_CACHE}/source/ff.h" ] || [ "${CACHED_SHA}" != "${FATFS_SHA}" ]; then
  rm -rf "${FATFS_CACHE}"
  mkdir -p "${FATFS_CACHE}"
  (cd "${FATFS_CACHE}" && cmake -E tar xf "../../${FATFS_ARCHIVE}")
  printf '%s\n' "${FATFS_SHA}" > "${FATFS_CACHE}/.sha256"
fi
cp shared/fatfs/ffconf.h "${FATFS_CACHE}/source/ffconf.h"

COMMON_FLAGS="-std=c99 -D_POSIX_C_SOURCE=200809L -fsyntax-only -Wall -Wextra -Wpedantic -Werror -I."

while IFS= read -r f; do
  case "$f" in
    *_fatfs.c)
      $CC $COMMON_FLAGS -isystem "${FATFS_CACHE}/source" "$f"
      ;;
    *)
      $CC $COMMON_FLAGS "$f"
      ;;
  esac
done < <(find shared -name '*.c' | sort)
