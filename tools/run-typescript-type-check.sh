#!/bin/bash
# Type-check every tracked TypeScript utility with a pinned tsc installed into
# .cache/typescript, keeping package.json and tsconfig.json out of the repo.
# TypeScript 7.x installs a platform-specific native binary, so .cache/typescript
# is specific to the OS/architecture that installed it.
#
# Node's native type-stripping erases annotations without checking them, so
# this is what catches type errors in CI and tools/run-tests.sh.

set -e

# Pinned to exact releases so upstream TypeScript or @types/node updates cannot
# break CI without a commit here. @types/node tracks the Node 22 minimum so
# calls to APIs newer than 22 fail type checking even though CI runs on Node 26.
readonly TYPESCRIPT_VERSION="7.0.2"
readonly TYPES_NODE_VERSION="22.20.7"
readonly DEST=".cache/typescript"
readonly STAMP="${DEST}/.versions"
readonly EXPECTED_VERSIONS="typescript=${TYPESCRIPT_VERSION} @types/node=${TYPES_NODE_VERSION}"

cd "$(dirname "${BASH_SOURCE[0]}")/.."

if [ ! -x "${DEST}/node_modules/.bin/tsc" ] ||
   [ ! -f "${STAMP}" ] ||
   [ "$(cat "${STAMP}")" != "${EXPECTED_VERSIONS}" ]; then
    rm -rf "${DEST}"
    mkdir -p "${DEST}"
    npm install --prefix "${DEST}" --no-save --no-package-lock \
        --no-audit --no-fund \
        "typescript@${TYPESCRIPT_VERSION}" "@types/node@${TYPES_NODE_VERSION}"
    printf '%s\n' "${EXPECTED_VERSIONS}" > "${STAMP}"
fi

# Written for bash 3.2, the /bin/bash macOS ships, which has no mapfile.
ts_files=()
while IFS= read -r file; do
    ts_files+=("${file}")
done < <(git ls-files '*.ts')

if [ ${#ts_files[@]} -eq 0 ]; then
    exit 0
fi

"${DEST}/node_modules/.bin/tsc" \
    --noEmit \
    --strict \
    --target es2023 \
    --module esnext \
    --moduleResolution bundler \
    --erasableSyntaxOnly \
    --verbatimModuleSyntax \
    --allowImportingTsExtensions \
    --noUnusedLocals \
    --noUnusedParameters \
    --types node \
    --typeRoots "${DEST}/node_modules/@types" \
    "${ts_files[@]}"
