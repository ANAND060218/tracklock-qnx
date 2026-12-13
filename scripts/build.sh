#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP_WSL="${QNX_SDP_WSL:-/mnt/d/qnx800}"
SDP_WIN="$(wslpath -w "$SDP_WSL")"
SOURCE_WIN="$(wslpath -w "$ROOT_DIR/native/hello/main.c")"
OUTPUT="$ROOT_DIR/build/hello"
OUTPUT_WIN="$(wslpath -w "$OUTPUT")"

mkdir -p "$ROOT_DIR/build"

if command -v qcc >/dev/null 2>&1; then
    qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror \
        -o "$OUTPUT" "$ROOT_DIR/native/hello/main.c"
else
    cmd.exe /d /c "call ${SDP_WIN}\\qnxsdp-env.bat && qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o ${OUTPUT_WIN} ${SOURCE_WIN}"
fi

printf 'Built QNX binary: %s\n' "$OUTPUT"
