#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ARTIFACT="${1:-$ROOT_DIR/build/hello}"
KEY="${QNX_SSH_KEY:-$HOME/.ssh/tracklock-qnx-ed25519}"
REMOTE="qnxuser@localhost"
REMOTE_DIR="/data/home/qnxuser/tracklock/bin"
REMOTE_FILE="$REMOTE_DIR/$(basename "$ARTIFACT")"
REMOTE_STAGE="$REMOTE_DIR/.$(basename "$ARTIFACT").upload.$$"

if [[ ! -f "$ARTIFACT" ]]; then
    printf 'Artifact not found: %s\n' "$ARTIFACT" >&2
    exit 1
fi
if [[ ! -r "$KEY" ]]; then
    printf 'SSH key not found or unreadable: %s\n' "$KEY" >&2
    exit 1
fi

SSH=(ssh -p 2222 -i "$KEY" -o IdentitiesOnly=yes)
SCP=(scp -O -P 2222 -i "$KEY" -o IdentitiesOnly=yes)

"${SSH[@]}" "$REMOTE" "mkdir -p '$REMOTE_DIR'"
"${SCP[@]}" "$ARTIFACT" "$REMOTE:$REMOTE_STAGE"
if ! "${SSH[@]}" "$REMOTE" \
    "chmod 755 '$REMOTE_STAGE' && rm -f '$REMOTE_FILE' && mv '$REMOTE_STAGE' '$REMOTE_FILE'"; then
    if ! "${SSH[@]}" "$REMOTE" "rm -f '$REMOTE_STAGE'"; then
        printf 'Could not remove failed staging file %s\n' "$REMOTE_STAGE" >&2
    fi
    printf 'Could not install staged artifact at %s\n' "$REMOTE_FILE" >&2
    exit 1
fi
printf 'Deployed %s to %s:%s\n' "$ARTIFACT" "$REMOTE" "$REMOTE_FILE"
