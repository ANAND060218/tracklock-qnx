#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CC="${CC:-cc}"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
PATCHES=("$ROOT_DIR"/tools/mutants/M*.patch)

if [[ ${#PATCHES[@]} -ne 10 ]]; then
    printf 'Expected 10 mutation patches, found %s\n' "${#PATCHES[@]}" >&2
    exit 1
fi

for patch_file in "${PATCHES[@]}"; do
    mutant="$(basename "$patch_file" .patch)"
    rm -rf "$TMP_DIR/engine" "$TMP_DIR/tools"
    mkdir -p "$TMP_DIR/engine" "$TMP_DIR/tools"
    cp "$ROOT_DIR"/engine/* "$TMP_DIR/engine/"
    cp "$ROOT_DIR/tools/explore.c" "$TMP_DIR/tools/explore.c"
    cp "$ROOT_DIR/tools/explorer_internal.h" "$TMP_DIR/tools/explorer_internal.h"
    if ! (
        cd "$TMP_DIR"
        patch --silent -p1 < "$patch_file"
    ); then
        printf 'FAIL %s: mutation patch did not apply\n' "$mutant" >&2
        exit 1
    fi
    if ! "$CC" -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror \
        -I"$TMP_DIR/engine" -o "$TMP_DIR/explore" \
        "$TMP_DIR/engine/engine.c" "$TMP_DIR/engine/engine_b.c" \
        "$TMP_DIR/engine/crc32.c" "$ROOT_DIR/tools/explore_support.c" \
        "$TMP_DIR/tools/explore.c"; then
        printf 'FAIL %s: mutant did not compile\n' "$mutant" >&2
        exit 1
    fi
    set +e
    "$TMP_DIR/explore" >"$TMP_DIR/output.txt" 2>&1
    status=$?
    set -e
    if [[ $status -ne 0 ]] &&
       grep -Eq '^(VIOLATION|BOUNDARY-CE)' "$TMP_DIR/output.txt"; then
        printf 'CAUGHT %s\n' "$mutant"
    else
        printf 'FAIL %s: explorer did not produce a counterexample\n' "$mutant" >&2
        cat "$TMP_DIR/output.txt" >&2
        exit 1
    fi
done
