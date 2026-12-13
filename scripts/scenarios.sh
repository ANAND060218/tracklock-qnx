#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP_WSL="${QNX_SDP_WSL:-/mnt/d/qnx800}"
KEY="${QNX_SSH_KEY:-$HOME/.ssh/tracklock-qnx-ed25519}"
REMOTE="qnxuser@localhost"
RUN_ID="$(date +%s)"
REMOTE_LOG="/tmp/tracklock-sup-m5-${RUN_ID}.log"
REMOTE_HOG_LOG="/tmp/tracklock-hog-m5-${RUN_ID}.log"
REMOTE_HOG_PID="/tmp/tracklock-hog-m5-${RUN_ID}.pid"
EVIDENCE="$ROOT_DIR/docs/evidence"
HOG_STARTED=0
SSH=(ssh -p 2222 -i "$KEY" -o IdentitiesOnly=yes -o BatchMode=yes)
SCENARIOS=()

if [[ ! -f "$SDP_WSL/qnxsdp-env.sh" ]]; then
    printf 'QNX SDP environment not found: %s\n' "$SDP_WSL/qnxsdp-env.sh" >&2
    exit 1
fi
if [[ ! -r "$KEY" ]]; then
    printf 'QNX SSH key not found or unreadable: %s\n' "$KEY" >&2
    exit 1
fi
source "$SDP_WSL/qnxsdp-env.sh"

if [[ $# -eq 0 || "$1" == "all" ]]; then
    SCENARIOS=(F0 F1 F2 F3 F4 F5 F6 F7)
elif [[ $# -eq 1 && "$1" =~ ^F[0-7]$ ]]; then
    SCENARIOS=("$1")
else
    printf 'Usage: %s [all|F0|F1|F2|F3|F4|F5|F6|F7]\n' "$0" >&2
    exit 2
fi

cleanup()
{
    if [[ "$HOG_STARTED" == 1 ]]; then
        if ! "${SSH[@]}" "$REMOTE" \
            "sudo -n /system/bin/slay -9 hog"; then
            printf 'Could not stop the priority-20 hog after a failed run\n' >&2
        fi
    fi
}
trap cleanup EXIT

stop_guest_process()
{
    local name="$1"
    local executable="/data/home/qnxuser/tracklock/bin/$name"
    local process_table
    local pids
    local pid
    local output
    local after_stop
    local command_status
    process_table=$("${SSH[@]}" "$REMOTE" \
        "sudo -n /proc/boot/pidin ar")
    pids="$(awk -v executable="$executable" \
        '$2 == executable { print $1 }' <<<"$process_table")"
    if [[ -z "$pids" ]]; then
        printf 'No previous %s process\n' "$name"
        return 0
    fi
    while IFS= read -r pid; do
        if [[ ! "$pid" =~ ^[0-9]+$ ]]; then
            printf 'Invalid PID while stopping %s: %s\n' "$name" "$pid" >&2
            return 1
        fi
        command_status=0
        if output=$("${SSH[@]}" "$REMOTE" \
            "sudo -n /system/bin/slay -9 '$pid'" 2>&1); then
            command_status=0
        else
            command_status=$?
        fi
        after_stop=$("${SSH[@]}" "$REMOTE" \
            "sudo -n /proc/boot/pidin ar")
        if awk -v pid="$pid" '$1 == pid { found = 1 } END { exit !found }' \
            <<<"$after_stop"; then
            printf 'Could not stop %s PID %s: %s\n' "$name" "$pid" \
                "${output:-process remains active}" >&2
            return 1
        fi
        if [[ "$command_status" -eq 0 ]]; then
            printf 'Stopped %s PID %s\n' "$name" "$pid"
        else
            printf 'Process %s PID %s exited during stop (slay status=%s): %s\n' \
                "$name" "$pid" "$command_status" "${output:-no output}"
        fi
    done <<<"$pids"
}

mkdir -p "$EVIDENCE"
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover \
    -s "$ROOT_DIR/host" -p 'test_*.py' -v 2>&1 |
    tee "$EVIDENCE/M5-host-tests.txt"
make -C "$ROOT_DIR" check 2>&1 | tee "$EVIDENCE/M5-host-check.txt"

for target in ilk_a ilk_b ilk_vote ilk_io sup hog; do
    bash "$ROOT_DIR/scripts/build.sh" "$target"
done

for process in sup ilk_io ilk_a ilk_b ilk_vote; do
    stop_guest_process "$process"
done

for target in ilk_a ilk_b ilk_vote ilk_io sup hog; do
    bash "$ROOT_DIR/scripts/deploy.sh" "$ROOT_DIR/build/$target"
done

"${SSH[@]}" "$REMOTE" "
nohup sudo -n /data/home/qnxuser/tracklock/bin/sup \
  </dev/null >'$REMOTE_LOG' 2>&1 &
"

python3 -c 'import socket,time
deadline=time.monotonic()+30
last_error="not ready"
while time.monotonic()<deadline:
    try:
        with socket.create_connection(("127.0.0.1",5555),timeout=1) as sock:
            sock.settimeout(2)
            sock.sendall(b"CMD stats\n")
            data=bytearray()
            while not data.endswith(b"\n") and len(data)<2048:
                data.extend(sock.recv(1))
            response=data.decode("ascii").strip()
            if response.startswith("ACK mode="):
                print("QNX bridge ready: "+response)
                raise SystemExit(0)
            last_error=response
    except (OSError,UnicodeError) as error:
        last_error=str(error)
    time.sleep(0.5)
raise SystemExit("QNX bridge did not reach NORMAL: "+last_error)'

run_scenario()
{
    local scenario="$1"
    local evidence_file="$EVIDENCE/$scenario.txt"
    local extra=()
    if [[ "$scenario" == F1 || "$scenario" == F3 ]]; then
        extra+=(--fault-hooks)
    fi
    if [[ "$scenario" == F7 ]]; then
        extra+=(--dispatcher fuzz --seed 7)
    fi
    if [[ "$scenario" == F6 ]]; then
        "${SSH[@]}" "$REMOTE" "
nohup sudo -n /data/home/qnxuser/tracklock/bin/hog 60 \
  </dev/null >'$REMOTE_HOG_LOG' 2>&1 &
echo \$! >'$REMOTE_HOG_PID'
"
        HOG_STARTED=1
    fi
    printf 'Command: python3 host/sim.py --script host/scenarios/%s.json --reset-before-script --reset-stats %s\n' \
        "$scenario" "${extra[*]}" | tee "$evidence_file"
    PYTHONDONTWRITEBYTECODE=1 python3 "$ROOT_DIR/host/sim.py" \
        --script "$ROOT_DIR/host/scenarios/$scenario.json" \
        --reset-before-script --reset-stats "${extra[@]}" 2>&1 |
        tee -a "$evidence_file"
    if [[ "$scenario" == F1 ]]; then
        printf '\nSupervisor process log:\n' |
            tee "$EVIDENCE/F1-slog.txt"
        "${SSH[@]}" "$REMOTE" "cat '$REMOTE_LOG'" |
            tee -a "$EVIDENCE/F1-slog.txt"
        printf '\nDedicated supervisor recovery timing log:\n' |
            tee -a "$EVIDENCE/F1-slog.txt"
        "${SSH[@]}" "$REMOTE" "cat /tmp/tracklock-recovery.log" |
            tee -a "$EVIDENCE/F1-slog.txt"
        grep -Eq 'recovery child=ilk_b epoch=2 recovery_us=[0-9]+' \
            "$EVIDENCE/F1-slog.txt"
    fi
    if [[ "$scenario" == F6 ]]; then
        "${SSH[@]}" "$REMOTE" "
while kill -0 \$(cat '$REMOTE_HOG_PID') 2>/dev/null; do sleep 1; done
cat '$REMOTE_HOG_LOG'
" | tee -a "$evidence_file"
        grep -Fq 'hog complete: priority=20 duration=60 s' "$evidence_file"
        HOG_STARTED=0
        comparison="$(python3 - "$EVIDENCE/F0.txt" "$evidence_file" <<'PY'
import json
import sys

def result(path):
    with open(path, encoding="utf-8") as evidence:
        for line in evidence:
            if line.startswith("RESULT_JSON "):
                return json.loads(line[len("RESULT_JSON "):])
    raise SystemExit("missing RESULT_JSON in " + path)

baseline = result(sys.argv[1])["stats"]
loaded = result(sys.argv[2])["stats"]
for key in ("p50_us", "p99_us", "max_us"):
    print("{}: F0={} us F6={} us".format(
        key, baseline.get(key, "missing"), loaded.get(key, "missing")))
PY
)"
        printf '%s\n' "$comparison" |
            tee "$EVIDENCE/F6-comparison.txt" | tee -a "$evidence_file"
    fi
}

for scenario in "${SCENARIOS[@]}"; do
    run_scenario "$scenario"
done

if [[ "${SCENARIOS[*]}" == "F0 F1 F2 F3 F4 F5 F6 F7" ]]; then
    python3 "$ROOT_DIR/host/report.py"
fi
