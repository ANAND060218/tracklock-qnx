#!/usr/bin/env bash
set -euo pipefail

QNX_QEMU_DIR="${QNX_QEMU_DIR:-/mnt/d/qnx800/images/qemu/qemu}"
QEMU_BIN="${QEMU_BIN:-qemu-system-x86_64}"
QNX_VCPUS="${QNX_VCPUS:-2}"
SERIAL_PORT="${QNX_SERIAL_PORT:-5556}"

if [[ ! -d "$QNX_QEMU_DIR/output" ]]; then
    printf 'QNX QEMU image not found: %s\n' "$QNX_QEMU_DIR" >&2
    exit 1
fi
if ! command -v "$QEMU_BIN" >/dev/null 2>&1; then
    printf 'QEMU executable not found: %s\n' "$QEMU_BIN" >&2
    exit 1
fi

cd "$QNX_QEMU_DIR"
if [[ -s output/qemu.pid ]]; then
    pid="$(cat output/qemu.pid)"
    if kill -0 "$pid" 2>/dev/null; then
        printf 'QEMU is already running with PID %s\n' "$pid" >&2
        exit 1
    fi
fi

exec "$QEMU_BIN" \
    -accel tcg,thread=multi \
    -cpu max \
    -smp "$QNX_VCPUS" \
    -m 2G \
    -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
    -netdev user,id=n0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:5555-:5555 \
    -device virtio-net-pci,netdev=n0,mac=52:54:00:cf:bf:ed \
    -object rng-random,filename=/dev/urandom,id=rng0 \
    -device virtio-rng-pci,rng=rng0 \
    -display none \
    -monitor none \
    -serial "tcp:127.0.0.1:${SERIAL_PORT},server,nowait" \
    -kernel output/ifs.bin \
    -pidfile output/qemu.pid \
    -daemonize
