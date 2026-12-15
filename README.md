# TrackLock

TrackLock is a QNX 8.0 railway-junction interlocking proof-of-concept. The
current implementation scope is M0-M6: QEMU/SSH setup, a portable C engine and
host proof, QNX message channels, voter and supervisor, bridge and operator
view, fault scenarios and report, and project documentation.

For a full walkthrough of the design, source tree, behavior, tests, and
reproduction commands, see the [complete project guide](PROJECT_GUIDE.md),
the [QNX 8.0 Codelab](CODELAB.md), and the
[YouTube Demo Video](https://youtu.be/4O-WBW_wW94).

![TrackLock 3D Digital Twin and QNX Telemetry Console](docs/evidence/view-3d.png)

## Who this is for (Impact)

Commercial railway interlockings are closed and proprietary. TrackLock provides
an **open-source, reproducible 2-out-of-2 (2oo2) fail-safe control lab on
QNX 8.0** for:
- **University students & embedded engineers** learning QNX Neutrino IPC,
  `SCHED_FIFO` priority scheduling, resource managers (`/dev/interlock`), and
  `slog2` without proprietary railway hardware.
- **Safety-critical researchers** studying bounded state-space exploration,
  mutation testing, fault injection, and the separation between a deterministic
  safety core and a non-safety advisory monitor.

## Architecture at a glance

```mermaid
flowchart LR
  subgraph Host["Host Simulator & 3D Console (Python 3)"]
    SIM["host/sim.py<br/>Trains, Sensors, O1-O5 Observers"]
    UI["host/view.html<br/>3D Digital Twin + Auto-Traffic"]
    AI["AdvisoryMonitor<br/>Health & Z-Score (Non-Safety)"]
    UI <--> SIM
    SIM --> AI
  end

  subgraph QNX["QNX Neutrino RTOS 8.0 (x86_64 QEMU)"]
    IO["ilk_io (Prio 45)<br/>TCP :5555 Bridge"]
    VOTE["ilk_vote (Prio 55)<br/>2oo2 Voter + 150ms Watchdog"]
    CHA["ilk_a (Prio 50)<br/>Engine A"]
    CHB["ilk_b (Prio 50)<br/>Engine B"]
    SUP["sup (Prio 40)<br/>Spawn + Epochs + slog2"]
    DEV["/dev/interlock<br/>Resource Manager + slog2"]

    IO <-->|MsgSend| VOTE
    VOTE <-->|12ms MsgSend + CRC32| CHA
    VOTE <-->|12ms MsgSend + CRC32| CHB
    VOTE --> DEV
    SUP -->|epoch update| DEV
  end

  SIM <-->|"IN / OUT TCP :5555"| IO
```

## QNX-specific technologies (for judge verification)

| QNX Mechanism | Implementation | Evidence / Symbol |
|---|---|---|
| Microkernel process isolation | 5 separate QNX processes (`ilk_vote`, `ilk_a`, `ilk_b`, `ilk_io`, `sup`) | [native/](native/) |
| Deterministic `SCHED_FIFO` priorities | Voter `55`, Channels `50`, Bridge `45`, Supervisor `40`, Load `20` | [realtime.h](native/realtime.h) |
| Native IPC + 12 ms timeout | `name_attach`, `name_open`, `MsgSend` / `MsgReceive` / `MsgReply` | [channels.c](native/ilk_vote/channels.c) |
| Pulse timer + stale watchdog | `timer_create(CLOCK_MONOTONIC)` + `SIGEV_PULSE_INIT` (150 ms) | [native/ilk_vote/main.c](native/ilk_vote/main.c) |
| Custom Resource Manager | `/dev/interlock` (`resmgr_attach`, live histogram + epoch/reset control) | [resmgr.c](native/ilk_vote/resmgr.c) |
| QNX `slog2` system logging | `slog2_register` + `vslog2f` ([slog2-live.txt](docs/evidence/slog2-live.txt)) | [tracklock_log.h](native/tracklock_log.h) |
| Supervisor & channel epochs | `posix_spawn` + respawn epoch increments + `ClockCycles()` recovery | [native/sup/main.c](native/sup/main.c) |

## Quick check for judges (no QNX hardware required)

1. **Exhaustive C engine model exploration + 10 planted safety mutants** (requires GCC + Python 3):
   ```sh
   make check
   ```
2. **Host unit tests** (requires Python 3):
   ```sh
   python3 -m unittest discover -s host -p 'test_*.py' -v
   ```
3. **3D Digital Twin & Advisory AI UI preview** (built-in local dual-channel demo mode):
   ```sh
   python3 host/sim.py --demo --fault-hooks
   ```
   Open `http://127.0.0.1:8080`, click **Auto-Traffic: OFF → ON**, or inject **Flip B (Mismatch)** / **Stall A** / **Ghost (J)** and **Request Reset**.

The two engines are diverse only at the implementation level; this is not
independent safety certification. TrackLock is a hackathon prototype, not a
certified railway interlocking, and makes no SIL claim.

The implementation adds one conservative fail-safe reversion to the build
contract: if point detection becomes wrong or unknown while a signal is green,
the signal is made red in that cycle. This is required to satisfy P4 as written;
the listed step-5 rule only mentions occupancy and otherwise permits a P4
counterexample.

## Reproduce from a fresh clone

The tested environment is Windows 11, WSL2 Ubuntu 24.04, QNX SDP 8.0,
QEMU 8.2.2, and an x86_64 QNX guest. The current QNX setup has no `/dev/kvm`;
QEMU uses TCG, so timing results are noisy. The build helper uses `qcc` in WSL
when available, otherwise it invokes the Windows-hosted SDK. Set paths for
your installation rather than copying the example paths blindly.

1. Install WSL2 Ubuntu 24.04, QNX SDP 8.0, and the QNX QEMU image. In WSL,
   install the host tools `make`, GCC, Python 3, OpenSSH, and QEMU.
2. Clone this repository, then in WSL change to its directory. For the tested
   Windows-hosted SDK/image, configure:

   ```sh
   export QNX_SDP_WSL=/mnt/d/qnx800
   export QNX_QEMU_DIR=/mnt/d/qnx800/images/qemu/qemu
   export QNX_SSH_KEY="$HOME/.ssh/tracklock-qnx-ed25519"
   ```

   `QNX_SDP_WSL` must contain `qnxsdp-env.sh`; `QNX_QEMU_DIR` must contain
   the prepared `output/ifs.bin` and `output/disk-qemu.vmdk` image files.
   The build helper also supports a Linux-hosted SDK when its `qcc` is on
   `PATH`.
3. Configure SSH public-key access for the QNX guest's `qnxuser` account.
   Keep the private key outside the repository. The scripts use the key path
   in `QNX_SSH_KEY`, SSH port 2222, and the QNX guest's `/data` directory.
   The tested guest also permits non-interactive `sudo -n` for `qnxuser`;
   the scenario runner uses it to launch and inspect the demo processes.
   On first connection, verify the guest host key before accepting it; the
   QNX license or web-account credentials are not SSH credentials.
4. If the guest is not already running, start it from WSL:

   ```sh
   QNX_VCPUS=4 bash scripts/run_qemu.sh
   ssh -p 2222 -i "$QNX_SSH_KEY" -o IdentitiesOnly=yes \
     qnxuser@localhost uname -a
   ```

   The expected identity includes `QNX 8.0.0` and `x86_64`. Four vCPUs were
   used for the recorded M5 load test; the launcher defaults to two.
5. From the repository root in WSL, run the fresh-clone acceptance scenario:

   ```sh
   bash scripts/scenarios.sh F0
   ```

   This runs host checks, builds and deploys the QNX programs, starts the
   supervisor, waits for the bridge, and runs F0 end to end. Expected summary:
   `modes=NORMAL`, `faults=0`, and `observer_violations=0`. Raw output is saved
   to `docs/evidence/F0.txt`.

The full M5 suite, including its ten-minute F7 soak, is `bash
scripts/scenarios.sh all`. It takes longer than F0 and requires the QNX guest
and SSH key to remain available. On a guest already started with two vCPUs,
stop it cleanly and restart with `QNX_VCPUS=4` before reproducing the recorded
F6 timing run. The scripts refuse to silently reuse a running QEMU process.

For the interactive view, start the QNX supervisor (for example by running
F0), then run `python3 host/sim.py --fault-hooks` in another WSL terminal and
open `http://localhost:8080`. It runs continuously until stopped with
Ctrl+C. Fault-hook controls are for this demo only.

## M0 environment

- Host: Windows 11 with WSL2 Ubuntu 24.04
- QNX guest: QNX SDP 8.0, x86_64 under QEMU 8.2.2
- Toolchain: QNX `qcc`, GCC 12.2.0, `gcc_ntox86_64`
- Accelerator: TCG; `/dev/kvm` is unavailable, so QEMU timing is noisy

From WSL, `bash scripts/build.sh` compiles the QNX hello-world binary using the
Windows-hosted QNX toolchain. `bash scripts/deploy.sh` copies it to the guest
over the forwarded SSH port. `bash scripts/run_qemu.sh` starts the guest with
SSH on host port 2222, the bridge on port 5555, and the serial console
on port 5556.

## M1 host proof

Run `make check` with a C11 compiler and Python 3. The breadth-first explorer
checks P1-P6 and Engine A/Engine B equality across every reachable state and
all specified inputs. It also checks structurally valid boundary states,
including combinations that are invariant-safe but not reachable from the
initial state; this makes mutation tests detect release-path regressions that
are observationally equivalent on reachable states alone.

The mutation patches are deliberately tested as executable changes. M02 also
removes the `seen == 0` guard because it is redundant with the step-2 occupancy
accumulation; removing only its explicit occupancy check cannot change behavior.
M09's release-clear mutation is exercised by the boundary-state sweep.

## M2 QNX channels

The QNX-native `ilk_a` and `ilk_b` processes attach `tracklock/ch_a` and
`tracklock/ch_b`. Requests and replies use the packed layouts and CRC32 defined
in `native/ilk_ch/protocol.h`. A channel returns `EBADMSG` without computing
when the message size, magic, or CRC is invalid. The x86_64 `MsgReceive` length
check uses both `msglen` and `srcmsglen`; see the verified declarations and
references in `docs/qnx-apis.md`.

Build and deploy from WSL:

```sh
bash scripts/build.sh ilk_a
bash scripts/build.sh ilk_b
bash scripts/build.sh chtest
bash scripts/deploy.sh build/ilk_a
bash scripts/deploy.sh build/ilk_b
bash scripts/deploy.sh build/chtest
```

In the QNX guest, start both channels with epoch 1, then run `chtest`:

```sh
nohup /data/home/qnxuser/tracklock/bin/ilk_a 1 </dev/null >/tmp/ilk_a.log 2>&1 &
nohup /data/home/qnxuser/tracklock/bin/ilk_b 1 </dev/null >/tmp/ilk_b.log 2>&1 &
/data/home/qnxuser/tracklock/bin/chtest
```

`chtest` sends 1,000 deterministic requests to both channels and also verifies
that four malformed message forms per channel are rejected with `EBADMSG`.
Evidence is saved in `docs/evidence/M2-chtest.txt`.

## M3 voter and supervisor

The voter accepts the bridge input protocol at `tracklock/voter`, requires
matching channel replies, checks reply CRC/sequence/epoch, and exposes a
latched SAFE mode. Reset is accepted only after five matching, valid, empty
rounds; a new fault clears any pending reset. Its 50 ms pulse detects stale
input after three intervals. The `/dev/interlock` resource manager reports
mode/fault/epoch/timing statistics and accepts `reset`, `stats reset`, and
`epoch a|b <n>` writes.
`sup` starts both channels at epoch 1, respawns failed channels, and updates the
voter's expected epoch. Channel fault hooks are compiled into the M3 channel
targets: SIGUSR1 flips B's next green output; SIGUSR2 stalls A's next reply for
100 ms.
The voter, channels, and supervisor set their main threads to `SCHED_FIFO`
priorities 55, 50, and 40.

Build and deploy from WSL:

```sh
for target in ilk_a ilk_b ilk_vote ilk_io sup votetest; do
  bash scripts/build.sh "$target"
  bash scripts/deploy.sh "build/$target"
done
```

In the QNX guest, start the supervisor (it starts the voter and both channels):

```sh
nohup sudo -n /data/home/qnxuser/tracklock/bin/sup \
  </dev/null >/tmp/tracklock-sup.log 2>&1 &
sudo -n /data/home/qnxuser/tracklock/bin/votetest script
cat /dev/interlock
```

The voter needs permission to attach `/dev/interlock`; the QNX image used for
this project grants it through `sudo -n`. The device is assigned to `qnxuser`
for operator access. Epoch-write authorization is currently within the trusted
guest account rather than restricted to the supervisor PID.
`votetest script` verifies NORMAL/green operation, MISMATCH, TIMEOUT_A,
channel-down fault 9 or 3, and five-round reset recovery.
When no bridge is feeding inputs, the voter intentionally enters SAFE with
STALE_INPUT after 150 ms. QEMU TCG timing is noisy; the histogram is
observational evidence, not a hard-real-time guarantee.

See the evidence map below for saved M0-M5 output. The original build contract
is in `SPEC.md`.

## M4 bridge, simulator, and view

The supervisor launches the voter, channels A/B, and TCP bridge. The bridge
accepts validated `IN` lines on guest port 5555 and returns voter results as
`OUT` lines. The host simulator runs at 50 ms, moves both trains through
T1/T2, J, and T3, moves the points over two seconds, and runs O1-O5 safety
observers. - **3D Digital Twin & Telemetry Console:** An interactive browser-based 3D
  junction (`host/view.html`) with multi-car articulated trains, 3-aspect UI
  signals (`RED` / `GREEN` from QNX, plus a UI-only `AMBER` indicator while
  Point `P` is moving), animated switch blades, **Auto-Traffic** continuous
  dispatch, live QNX pipeline/wire-frame inspection, and fault-injection hooks.

Run the host unit tests and deploy the M4 programs from WSL:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s host -p 'test_*.py' -v
for target in ilk_a ilk_b ilk_vote ilk_io sup; do
  bash scripts/build.sh "$target"
  bash scripts/deploy.sh "build/$target"
done
```

In the QNX guest, start the supervisor:

```sh
nohup sudo -n /data/home/qnxuser/tracklock/bin/sup \
  </dev/null >/tmp/tracklock-sup.log 2>&1 &
```

From WSL, run the F0 acceptance scenario or launch the live operator view:

```sh
python3 host/sim.py --reset-before-script --script host/scenarios/F0.json
python3 host/sim.py --fault-hooks
```

The scripted reset option sends an empty occupancy sample, requests an
operator reset if the voter is SAFE, and confirms five matching recovery
rounds before starting F0. Use it only after confirming the junction is clear.
Open `http://localhost:8080` for the live junction. Request R1 and R2 one at a
time to animate trains through the junction; reset is accepted only with clear
occupancy. `--fault-hooks` exposes buttons for the bounded A-timeout and
B-output-flip injections. The interactive simulator runs continuously until
you stop it with Ctrl+C in its terminal; this is expected while the live view is
open. The view separates the latched fault, reset guidance, and simulator
uptime. M4 F0 evidence is saved in `docs/evidence/M4-F0.txt`.

## M5 scenarios and report

`scripts/scenarios.sh all` records F0-F7, runs the host unit tests and
exhaustive proof/mutants, builds and deploys the QNX programs, then generates
the offline report. The HTML has inline styling and an inline SVG histogram;
it needs no CDN or network access. The F7 evidence contains ten scheduled
fault injections and eleven SAFE fault entries: an additional
`TIMEOUT_B` event occurred near 484 seconds. The report preserves that
actual result rather than hiding it.

F4's generic `completed` flag is false because the scripted trains did not
both finish their journeys; its required ghost-occupancy checks nevertheless
passed (`hold_passed=true`, reset observed, no observer violations). Interpret
that row together with [F4.txt](docs/evidence/F4.txt), not as a failed ghost
assertion. F6's recorded four-vCPU run had F0/F6 p50 values of 512/256 us,
p99 values of 2048/2048 us, and maxima of 4310/11932 us. A separate earlier
two-vCPU load run produced a timeout; these QEMU measurements are
environment-specific observations, not real-time guarantees.

## Evidence map

| Milestone / test | Saved evidence |
|---|---|
| M0 environment, QNX hello world, guest identity | [M0-env.txt](docs/evidence/M0-env.txt), [M0-hello.txt](docs/evidence/M0-hello.txt), [M0-uname.txt](docs/evidence/M0-uname.txt) |
| M1 exhaustive proof and mutations | [M1-explore.txt](docs/evidence/M1-explore.txt), [M1-mutants.txt](docs/evidence/M1-mutants.txt) |
| M2 QNX channel protocol test | [M2-chtest.txt](docs/evidence/M2-chtest.txt) |
| M3 voter faults, recovery and resource manager | [M3-faults.txt](docs/evidence/M3-faults.txt) |
| M4 build, F0 and browser test/screenshot | [M4-build.txt](docs/evidence/M4-build.txt), [M4-F0.txt](docs/evidence/M4-F0.txt), [M4-browser-check.txt](docs/evidence/M4-browser-check.txt), [M4-view.png](docs/evidence/M4-view.png) |
| M5 F0-F7 guest runs | [F0.txt](docs/evidence/F0.txt), [F1.txt](docs/evidence/F1.txt), [F1-slog.txt](docs/evidence/F1-slog.txt), [F2.txt](docs/evidence/F2.txt), [F3.txt](docs/evidence/F3.txt), [F4.txt](docs/evidence/F4.txt), [F5.txt](docs/evidence/F5.txt), [F6.txt](docs/evidence/F6.txt), [F6-hist.csv](docs/evidence/F6-hist.csv), [F6-comparison.txt](docs/evidence/F6-comparison.txt), [F7.txt](docs/evidence/F7.txt) |
| M5 host checks and report | [M5-host-tests.txt](docs/evidence/M5-host-tests.txt), [M5-host-check.txt](docs/evidence/M5-host-check.txt), [M5-report.txt](docs/evidence/M5-report.txt), [M5-report-check.txt](docs/evidence/M5-report-check.txt), [report.html](docs/evidence/report.html) |
| Research / environment references | [collision.md](docs/evidence/collision.md), [qnx-apis.md](docs/qnx-apis.md) |
| M6 docs, `slog2` capture, and fresh-clone acceptance | [M6-doc-check.txt](docs/evidence/M6-doc-check.txt), [M6-fresh-clone-F0.txt](docs/evidence/M6-fresh-clone-F0.txt), [slog2-live.txt](docs/evidence/slog2-live.txt) |

## Architecture and safety notes

See [docs/architecture.md](docs/architecture.md) for the process/data-flow
overview and [docs/safety-case.md](docs/safety-case.md) for claims, evidence,
assumptions, and limitations. The QNX API signatures verified against the
installed SDK are recorded in [docs/qnx-apis.md](docs/qnx-apis.md).

## Submission status, attribution, and limits

M0-M7 implementation, documentation, `slog2` logging, and the public
[YouTube demo video](https://youtu.be/4O-WBW_wW94) are complete, and this
repository is public under the root [MIT license](LICENSE).

**Safety & Design Limitations (Stated Openly):**
- **Known gap — voter crash (`ilk_vote`):** Our safety claim covers faults detected by `ilk_vote`. We have not tested a crash of `ilk_vote` itself. A real system would need an independent hardware watchdog to force signals to red.
- **Common-mode limitation:** Both Engine A and Engine B share the same specification and authoring team (diversity-light); a common-mode bug in the specification could cause both channels to agree on a wrong output.
- **Timing interval (`11,932 µs` vs. `12 ms`):** The `12 ms` `TimerTimeout` applies per channel `MsgSend`, whereas `11,932 µs` in `F6` is the total voter round-trip under 4-vCPU QEMU TCG load—QEMU TCG timings are observational, not hard real-time guarantees.
- **20 reachable states:** The 20 reachable states are the engine's internal memory (such as route locks, point command, and which sections have been occupied). Occupancy and point detection are inputs, tried across all specified values (`15,380` transitions).
- **UI-only Amber signal:** The C engine outputs strictly `RED` or `GREEN`; the `AMBER` aspect exists only in the 3D UI (`host/view.html`) while a route is locked and waiting on point movement.
- **Simulation & AI disclosure:** Trains, sensors, and points are simulated on the host (`host/sim.py`). AI assistance was substantial: Copilot / Antigravity assisted with implementation, debugging, test tooling, and documentation, and Edge TTS / Google Flow assisted with demo video narration and intro visuals. No EN 50126/50128/50129 certification or SIL level is claimed. `ilk_vote` and `sup` emit structured events to QNX `slog2` (`tracklock_vote` and `tracklock_sup`, raw `slog2info` capture in [slog2-live.txt](docs/evidence/slog2-live.txt)), in addition to stdout/stderr and the recovery timing file.
