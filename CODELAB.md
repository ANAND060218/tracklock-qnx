id: CODELAB
title: Build a Fail-Safe 2-out-of-2 Controller on QNX 8.0
summary: Reproduce TrackLock, a small railway-junction interlocking demonstration, and explore how a portable C engine, two QNX channels, and a fail-safe voter work together.
categories: Automotive & Mobility, QNX
tags: intermediate
platforms: QNX SDP 8.0, QEMU x86_64, WSL2 Ubuntu 24.04
published: 2026-12-14
featured: false
status: published
authors: TrackLock project contributors
feedback_link: https://github.com/ANAND060218/tracklock-qnx/issues

# Build a Fail-Safe 2-out-of-2 Controller on QNX 8.0

## Overview
Duration: 2:00

This codelab reproduces TrackLock, a QNX 8.0 proof-of-concept for a
single railway junction. Two decision channels calculate the same route
decision. A voter accepts it only when their replies match and arrive within
the configured per-channel timeout. A detected fault makes the outputs
restrictive: signals red, with SAFE latched until an operator reset is
accepted.

You will run the host-side engine proof, boot the QNX guest, exercise the
bridge and simulator, and inspect fault evidence. The result is a software
demonstration, not a railway product or certified safety system.

### What you'll need

- Windows 11 with WSL2 and Ubuntu 24.04, or an equivalent Linux host.
- QNX SDP 8.0 for x86_64 and a prepared QNX QEMU image.
- QEMU, GCC, Make, Python 3, OpenSSH, and access to QNX public headers/docs.
- A QNX guest configured for SSH public-key access as `qnxuser` on port 2222.
- The tested QNX image's non-interactive `sudo -n` access for `qnxuser`.
- A clone of this project. Keep the SSH private key outside the project.

Use the official QNX Codelabs repository and its authoring guide when preparing
this draft for an upstream codelab submission. This file is project-authored;
the metadata fields and Markdown structure follow the QNX codelab convention.

## Step 1: Configure WSL and boot QNX
Duration: 5:00

Open Ubuntu from PowerShell with `wsl -d Ubuntu-24.04`, then go to the
repository. Adjust these paths to match the installed SDK and QEMU image:

```sh
cd /mnt/d/Qnx
export QNX_SDP_WSL=/mnt/d/qnx800
export QNX_QEMU_DIR=/mnt/d/qnx800/images/qemu/qemu
export QNX_SSH_KEY="$HOME/.ssh/tracklock-qnx-ed25519"
```

`QNX_SDP_WSL` contains `qnxsdp-env.sh`. The QEMU directory contains
`output/ifs.bin` and `output/disk-qemu.vmdk`. Configure the guest to authorize
the matching public SSH key; never copy the private key into the repository.
The tested guest image must also permit the runner's required non-interactive
`sudo -n` commands for `qnxuser`.

Start the guest and verify the target:

```sh
QNX_VCPUS=4 bash scripts/run_qemu.sh
ssh -p 2222 -i "$QNX_SSH_KEY" -o IdentitiesOnly=yes \
  qnxuser@localhost uname -a
```

Expected: the output identifies QNX 8.0.0 on x86_64. The first SSH connection
may ask you to verify the guest host key. Verify it from your own guest setup
before accepting. Do not enter a QNX web-account password as an SSH key.

Common mistake: if the launcher reports that QEMU is already running, verify
the current guest before starting another one. If SSH fails, check the guest's
public-key setup and port forwarding rather than changing the project's SSH
identity to an account password.

## Step 2: Run the portable engine proof
Duration: 3:00

The engine is C11 and contains no QNX headers, heap allocation, clock, or I/O.
The host explorer breadth-first searches the reachable state space, checks
P1-P6 and Engine A/Engine B equality, and also checks structurally valid
boundary states.

```sh
make check
```

Expected summary:

```text
states=20 transitions=15380 violations=0 boundary_states=34 boundary_transitions=26146 ab_equal=yes crc32=ok
CAUGHT M01
...
CAUGHT M10
```

Common mistake: run the command from the repository root with GCC and Python 3
available. A failed explorer or uncaught mutant is a real test failure; do not
edit the explorer or weaken a property to turn it green.

## Step 3: Build and run the QNX hello world
Duration: 3:00

Build with the QNX x86_64 compiler, copy the binary to the guest, and run it:

```sh
bash scripts/build.sh hello
bash scripts/deploy.sh build/hello
ssh -p 2222 -i "$QNX_SSH_KEY" -o IdentitiesOnly=yes \
  qnxuser@localhost /data/home/qnxuser/tracklock/bin/hello
```

Expected output:

```text
Hello TrackLock on QNX 8.0!
```

The build command selects `qcc -Vgcc_ntox86_64`. The deploy helper uses the
SSH key and forwards through port 2222.

Common mistake: ensure the guest is reachable and the authorized public key
belongs to `qnxuser`. Do not put credentials or private keys in a shell script
or evidence file.

## Step 4: Start the channels, voter, and bridge with F0
Duration: 5:00

The scenario runner builds and deploys `ilk_a`, `ilk_b`, `ilk_vote`, `ilk_io`,
and `sup`; it starts the supervisor, waits for the bridge to become NORMAL,
then drives both trains through the junction:

```sh
bash scripts/scenarios.sh F0
```

Expected summary fields include `modes=NORMAL`, `faults=0`, and
`observer_violations=0`. The raw terminal output is written to
`docs/evidence/F0.txt`.

Common mistake: if the bridge never becomes ready, check the QNX supervisor
log and confirm that the guest port 5555 is forwarded. Do not continue by
pretending the host-only simulator is a QNX run.

## Step 5: Inspect the operator view
Duration: 3:00

After F0 leaves the QNX supervisor running, launch the local web view in a
second WSL terminal:

```sh
python3 host/sim.py --fault-hooks
```

Open `http://localhost:8080`. The 3D Digital Twin view shows T1, T2, J and T3,
3-aspect signals (S1/S2), animated point P, multi-car trains, Auto-Traffic mode,
the QNX dual-channel pipeline, live wire frames, the host-side Advisory AI
health monitor (strictly outside the safety path), and round-time statistics.
To stream QNX kernel `slog2` events from the voter and supervisor in another
terminal:

```sh
ssh -p 2222 -i "$QNX_SSH_KEY" -o IdentitiesOnly=yes qnxuser@localhost "sudo -n slog2info -w | grep tracklock"
```

The train simulation continues until you stop the process with Ctrl+C. The fault
buttons are demo hooks, not an interface for real equipment. (To preview the
3D UI without a QNX guest, pass `--demo --fault-hooks`.)

Common mistake: a stopped QNX bridge is shown as disconnected/all-red. Start
or recover the guest processes before interpreting the live view.

## Step 6: Run fault scenarios and open the report
Duration: 15:00

Run all eight guest scenarios. This includes the ten-minute seeded F7 soak:

```sh
bash scripts/scenarios.sh all
```

Expected evidence includes F0-F7 text logs, host tests, explorer/mutant
results, F6 timing comparison, and `docs/evidence/report.html`. The HTML
report is self-contained with an inline SVG histogram.

The saved F7 run has ten scheduled injected faults and eleven SAFE fault
entries: an additional `TIMEOUT_B` event occurred near 484 seconds. F4's
generic train-completion flag is false, but its ghost occupancy hold/reset
assertion passed and its observer violation count is zero. Read the raw
scenario evidence as well as the summary report.

Common mistake: recorded M5 timing used four QEMU vCPUs. QEMU TCG has noisy,
environment-specific timings; do not describe the histogram as a hard
real-time guarantee.

## What this demonstrates—and what it doesn't
Duration: 2:00

The host model exhaustively checks its finite engine state space and catches
ten planted engine mutations. The QNX demo exercises message passing,
priority configuration, the voter, a pulse timer, a `/dev/interlock`
resource manager, supervisor restart, and simulator-observed fault scenarios.
The evidence is in `docs/evidence/`, with an overview in the project README.

Both engines are diversity-light and were produced by the same project team.
The model has no field sensors or railway hardware, and the proof does not
verify QNX kernel scheduling, all process interleavings, or real-world
interlocking requirements. TrackLock is not certified and makes no SIL claim.

QNX Codelabs format references:
[QNX Codelabs repository](https://github.com/qnx/codelabs) and
[Create your own codelab](https://qnx.github.io/codelabs/codelab-to-create-codelab/).
