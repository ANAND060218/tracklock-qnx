#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP_WSL="${QNX_SDP_WSL:-/mnt/d/qnx800}"
SDP_WIN="$(wslpath -w "$SDP_WSL")"
TARGET="${1:-hello}"
SOURCES=()
DEFINES=()
LIBS=()
OUTPUT="$ROOT_DIR/build/$TARGET"
OUTPUT_WIN="$(wslpath -w "$OUTPUT")"
INCLUDE_WSL="$ROOT_DIR/engine"
INCLUDE_WIN="$(wslpath -w "$INCLUDE_WSL")"
NATIVE_INCLUDE_WSL="$ROOT_DIR/native"
NATIVE_INCLUDE_WIN="$(wslpath -w "$NATIVE_INCLUDE_WSL")"

mkdir -p "$ROOT_DIR/build"

case "$TARGET" in
    hello)
        SOURCES=("$ROOT_DIR/native/hello/main.c")
        ;;
    ilk_a)
        SOURCES=("$ROOT_DIR/native/ilk_ch/main.c"
                 "$ROOT_DIR/engine/engine.c"
                 "$ROOT_DIR/engine/crc32.c")
        DEFINES=(-DCHANNEL_A -DFAULT_HOOKS)
        ;;
    ilk_b)
        SOURCES=("$ROOT_DIR/native/ilk_ch/main.c"
                 "$ROOT_DIR/engine/engine_b.c"
                 "$ROOT_DIR/engine/crc32.c")
        DEFINES=(-DCHANNEL_B -DFAULT_HOOKS)
        ;;
    chtest)
        SOURCES=("$ROOT_DIR/tools/chtest.c" "$ROOT_DIR/engine/crc32.c")
        ;;
    ilk_vote)
        SOURCES=("$ROOT_DIR/native/ilk_vote/main.c"
                 "$ROOT_DIR/native/ilk_vote/channels.c"
                 "$ROOT_DIR/native/ilk_vote/core.c"
                 "$ROOT_DIR/native/ilk_vote/resmgr.c"
                 "$ROOT_DIR/engine/engine.c"
                 "$ROOT_DIR/engine/crc32.c")
        LIBS=(-lslog2)
        ;;
    sup)
        SOURCES=("$ROOT_DIR/native/sup/main.c")
        LIBS=(-lslog2)
        ;;
    ilk_io)
        SOURCES=("$ROOT_DIR/native/ilk_io/main.c"
                 "$ROOT_DIR/native/ilk_io/protocol.c"
                 "$ROOT_DIR/native/ilk_io/commands.c"
                 "$ROOT_DIR/engine/crc32.c")
        DEFINES=(-DFAULT_HOOKS)
        LIBS=(-lsocket)
        ;;
    votetest)
        SOURCES=("$ROOT_DIR/tools/votetest.c"
                 "$ROOT_DIR/tools/votetest_faults.c"
                 "$ROOT_DIR/engine/crc32.c")
        ;;
    hog)
        SOURCES=("$ROOT_DIR/tools/hog.c")
        ;;
    *)
        printf 'Unknown build target: %s (hello, ilk_a, ilk_b, chtest, ilk_vote, sup, ilk_io, votetest, hog)\n' \
            "$TARGET" >&2
        exit 2
        ;;
esac

if command -v qcc >/dev/null 2>&1; then
    qcc -Vgcc_ntox86_64 -std=c11 -Wall -Wextra -Werror \
        -I "$INCLUDE_WSL" -I "$NATIVE_INCLUDE_WSL" \
        "${DEFINES[@]}" -o "$OUTPUT" "${SOURCES[@]}" "${LIBS[@]}"
else
    SOURCE_WIN_ARGS=""
    for source in "${SOURCES[@]}"; do
        SOURCE_WIN_ARGS+=" $(wslpath -w "$source")"
    done
    DEFINE_ARGS="${DEFINES[*]}"
    LIB_ARGS="${LIBS[*]}"
    cmd.exe /d /c "call ${SDP_WIN}\\qnxsdp-env.bat >nul && qcc -Vgcc_ntox86_64 -std=c11 -Wall -Wextra -Werror -I ${INCLUDE_WIN} -I ${NATIVE_INCLUDE_WIN} ${DEFINE_ARGS} -o ${OUTPUT_WIN}${SOURCE_WIN_ARGS} ${LIB_ARGS}"
fi

printf 'Built QNX target %s: %s\n' "$TARGET" "$OUTPUT"
