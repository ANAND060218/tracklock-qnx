# TrackLock: complete project guide

This guide is for someone who wants to understand what TrackLock is, how its
parts fit together, how to build and run it, what the tests show, and what
they do not show. The short setup and evidence index are in
[README.md](README.md); the detailed process flow is in
[docs/architecture.md](docs/architecture.md), and the bounded safety argument
is in [docs/safety-case.md](docs/safety-case.md).

## 1. TrackLock in one minute

TrackLock is a software demonstration of a small railway junction controller
on QNX SDP 8.0. Two tracks, T1 and T2, merge into a shared junction section J
and then continue through T3. Route R1 uses T1-J-T3 and point position
NORMAL; route R2 uses T2-J-T3 and point position REVERSE. They conflict
because both need J and T3.

The host-side simulator pretends to be the trains, track sensors, and point
detector. It sends those simulated inputs to QNX. On QNX, two separate
processes calculate the same next decision. A third process, the voter,
accepts a decision only when both channel replies are timely, valid, current,
and identical. When a fault or uncertainty is detected, the voter enters
latched SAFE mode and forces the simulated signals red. An operator must
request reset; reset is accepted only after the modeled route is clear and
the voter has seen five matching valid rounds.

The project also includes a pure-C engine, an exhaustive host checker, ten
planted engine mutations, eight guest scenarios, an HTML evidence report,
and a browser-based junction view.

**This is not railway signaling equipment.** It is a hackathon prototype
without sensors, actuators, certification, or a SIL claim. Never connect it
to a real railway.

## 2. What the junction model means

```text
T1 -- S1 --\
            \       J (point P) ---- T3
T2 -- S2 ----\
```

| Name | Meaning |
|---|---|
| T1, T2 | The two approach track sections, represented inside the model. |
| J | The shared junction/point zone. |
| T3 | The shared exit section. |
| P | Simulated point with NORMAL and REVERSE positions. |
| S1, S2 | Signals for R1 and R2; each is RED or GREEN. |
| R1 | T1, J, T3; requires P=NORMAL and controls S1. |
| R2 | T2, J, T3; requires P=REVERSE and controls S2. |

The layout is data in [layout/junction.json](layout/junction.json). The
generator [tools/gen_layout.py](tools/gen_layout.py) produces
[engine/layout_gen.h](engine/layout_gen.h), so the small C engine does not
need a JSON parser. Occupancy is a four-bit value in the order T1, T2, J,
T3. The point detector reports unknown/moving, NORMAL, or REVERSE.

A route request is a request to set up a route, not a command to turn a signal
green immediately. The controller first locks a clear route and commands
the required point. The simulator models a two-second point movement. A
signal can clear only when the point detector reports the required position
and all route sections are clear. A train enters the first section only on
green; it stops at red.

## 3. Safety rules in the engine

The portable engine stores the route locks, signal aspects, point command,
and route occupancy history. `engine_step()` is a pure transformation:

```text
old state + one input sample -> next state + outputs
```

It has no QNX calls, global mutable state, heap allocation, wall clock, or
input/output. Engine A is in [engine/engine.c](engine/engine.c); Engine B is
in [engine/engine_b.c](engine/engine_b.c). B uses a different internal
encoding and loop structure, but both were built by the same project team.
This is diversity-light redundancy, not independent safety qualification.

The model checker checks these properties on transitions:

1. **No conflicting locks:** R1 and R2 cannot both be locked.
2. **No green over occupied route:** green implies every section in that
   route is clear in the input sample.
3. **Points stay locked to the route:** a locked route requires its matching
   point command, and the point command cannot change while the prior state
   still had a route locked.
4. **Green requires proof of point position:** green implies the point
   detector reports the position required by that route.
5. **Invalid input is restrictive:** invalid input produces no green and
   does not create or remove route locks.
6. **Route release is controlled:** a used route releases only after T3 was
   observed occupied and all route sections are clear. An unused red route
   can be cancelled; an operator reset can clear routes only when occupancy
   is empty.

The engine also makes a green signal red in the same step if occupancy or
point detection contradicts the green indication. The ghost-occupancy
scenario demonstrates this: the signal goes red, but the route remains
locked until the route is safely cleared/reset.

## 4. Architecture: what runs where

### Host: Windows and WSL Ubuntu

- `host/sim.py` moves simulated trains, updates occupancy and point
  detection, sends inputs to QNX, checks returned outputs with observer
  rules, and can host the web view.
- `host/view.html` is a single-page 3D Digital Twin view. It shows the junction,
  multi-car trains, occupancy, 3-aspect signals, point command/detection, route
  locks, voter mode/fault, QNX pipeline/logs, Advisory AI health monitor,
  observer alerts, timing statistics, and operator controls.
- `tools/explore.c` and `tools/explore_support.c` perform the finite engine
  exploration on the host.
- `host/report.py` turns the saved scenario outputs and proof results into
  [docs/evidence/report.html](docs/evidence/report.html).

### QNX guest: QNX SDP 8.0, x86_64, QEMU

| Process | Role |
|---|---|
| `ilk_a` | Channel A; receives a packed request over a QNX named channel and runs Engine A. |
| `ilk_b` | Channel B; runs Engine B on the same request. |
| `ilk_vote` | Sends requests to both channels, checks replies, commits matching results, latches SAFE on faults, and exposes `/dev/interlock`. |
| `ilk_io` | Accepts the TCP line protocol on guest port 5555, validates host input, and forwards it to the voter. |
| `sup` | Starts and watches the other processes; restarts failed children and advances restarted-channel epochs. |
| `hog` | Optional priority-20 CPU load process for F6 only. |

The supervisor uses the configured process priorities: voter 55, channels
50, bridge 45, supervisor 40, and load generator 20. These are QEMU demo
settings, not a recommendation for a real interlocking.

### A complete data round

1. The Python simulator calculates simulated section occupancy and point
   detection, then sends one `IN` line to the QNX bridge on port 5555.
2. `ilk_io` parses and range-checks the line. A malformed line is represented
   as invalid input rather than trusted.
3. `ilk_vote` builds a sequence-numbered request with the current committed
   state, the input, CRC, and the expected channel epoch.
4. The voter synchronously asks A and B for the next state and outputs. Each
   `MsgSend` has a 12 ms timeout. The voter checks message integrity,
   sequence, epoch, and exact A/B agreement.
5. In NORMAL, the matching state is committed and an `OUT` line is returned.
   In SAFE, the voter returns no green aspect and retains its latched state
   until reset conditions are met.
6. The simulator updates the trains and UI from that actual QNX output, and
   its observers compare the output with the simulated ground truth.

The packed protocol uses fixed-size C structures, magic values, sequence
numbers, epochs, and CRC32. CRC32 detects selected accidental/corruption
cases; it is not encryption or authentication. API declarations checked
against the installed SDK are listed in [docs/qnx-apis.md](docs/qnx-apis.md).

## 5. Modes, faults, recovery, and operator interface

### Voter modes

- **INIT:** outputs are restrictive while channels start. Three consecutive
  accepted rounds are required before entering NORMAL.
- **NORMAL:** matching channel decisions are committed.
- **SAFE:** green outputs are forced off and the fault is latched. Matching
  “shadow” rounds do not clear SAFE by themselves.

SAFE can be reset only by an explicit operator request when all modeled
sections are clear and five consecutive valid rounds agree. A new fault
cancels a pending reset. If valid bridge inputs stop arriving for 150 ms,
the voter detects stale input and enters SAFE. The simulator also treats
missing output as red.

### Fault codes shown by the demo

| Code | Name |
|---:|---|
| 0 | NONE |
| 1 | MISMATCH |
| 2 | TIMEOUT_A |
| 3 | TIMEOUT_B |
| 4 | BAD_EPOCH |
| 5 | BAD_CRC |
| 6 | STALE_INPUT |
| 7 | MALFORMED_INPUT |
| 8 | CHANNEL_DOWN_A |
| 9 | CHANNEL_DOWN_B |
| 10 | NOT_READY |

The voter’s `/dev/interlock` resource manager returns status/timing and
accepts operator reset and statistics reset. It also accepts epoch updates
from the supervisor. In this image, epoch-write authorization is trusted
within the guest account; it is not hardened for production use.

The browser UI exposes `Request R1`, `Request R2`, `Request reset`, and
`Refresh stats`. When started with `--fault-hooks`, it also offers `Stall A`
(100 ms delay) and `Flip B` (corrupt one B output bit). These hooks exist
only to demonstrate fault detection.

## 6. Repository map

| Path | What to find there |
|---|---|
| [SPEC.md](SPEC.md) | Original, detailed build contract and milestone acceptance requirements. |
| [README.md](README.md) | Setup, short reproduction steps, evidence index, limits, and attribution. |
| [CODELAB.md](CODELAB.md) | QNX Codelabs-style tutorial draft; it is not published upstream. |
| [PROJECT_GUIDE.md](PROJECT_GUIDE.md) | This guided project explanation. |
| [engine/](engine/) | Pure C engine A/B, CRC32 helper, generated layout constants, packed data types. |
| [layout/](layout/) | Junction layout input for code generation. |
| [tools/](tools/) | Explorer, generator, channel/voter test clients, CPU hog, and ten mutation patches. |
| [native/ilk_ch/](native/ilk_ch/) | QNX channel server and request/reply protocol. |
| [native/ilk_vote/](native/ilk_vote/) | QNX voter, channel query logic, core state, and `/dev/interlock` resource manager. |
| [native/ilk_io/](native/ilk_io/) | QNX TCP bridge, input parser, and operator/fault commands. |
| [native/sup/](native/sup/) | QNX child-process supervisor and epoch/recovery handling. |
| [host/](host/) | Python simulator, browser view, scenarios, unit tests, and HTML report generator. |
| [scripts/](scripts/) | QNX build/deploy, QEMU launch, mutation test, and scenario runner scripts. |
| [docs/qnx-apis.md](docs/qnx-apis.md) | Verified QNX API declarations and implementation notes. |
| [docs/architecture.md](docs/architecture.md) | Architecture summary and communication flow. |
| [docs/safety-case.md](docs/safety-case.md) | Claims, supporting evidence, assumptions, and limitations. |
| [docs/evidence/](docs/evidence/) | Raw milestone/scenario outputs, screenshot, timing data, and report. |

## 7. Build and run it

### Requirements

The tested setup was Windows 11, WSL2 Ubuntu 24.04, QNX SDP 8.0,
QEMU 8.2.2, and an x86_64 QNX guest. Host tools are GCC, Make, Python 3,
OpenSSH, and QEMU. The QNX target compiler is
`qcc -Vgcc_ntox86_64`.

The tested QEMU configuration had no `/dev/kvm`, so it ran using TCG
emulation. Expect noisy timing. The scenario runner uses public-key SSH as
`qnxuser` on port 2222 and uses non-interactive `sudo -n` inside the tested
guest. The QNX web-account password is not the SSH password/key.

### 7.1 Clone and configure in WSL

From PowerShell:

```powershell
wsl -d Ubuntu-24.04
```

Then in Ubuntu (adjust paths for your installation):

```sh
git clone https://github.com/ANAND060218/tracklock-qnx.git
cd tracklock-qnx
export QNX_SDP_WSL=/mnt/d/qnx800
export QNX_QEMU_DIR=/mnt/d/qnx800/images/qemu/qemu
export QNX_SSH_KEY="$HOME/.ssh/tracklock-qnx-ed25519"
source "$QNX_SDP_WSL/qnxsdp-env.sh"
```

`QNX_SDP_WSL` must contain `qnxsdp-env.sh`. `QNX_QEMU_DIR` must contain the
prepared `output/ifs.bin` and `output/disk-qemu.vmdk`. Configure the matching
SSH public key for the QNX guest user; do not copy private keys into the
repository.

### 7.2 Start QNX and verify the guest

If QEMU is not already running:

```sh
QNX_VCPUS=4 bash scripts/run_qemu.sh
ssh -p 2222 -i "$QNX_SSH_KEY" -o IdentitiesOnly=yes \
  qnxuser@localhost uname -a
```

The identity should include QNX 8.0.0 and x86_64. The launcher defaults to
two virtual CPUs; four were used in the recorded M5 load test. It refuses to
start a second QEMU when its recorded PID is still alive.

### 7.3 Run host-only verification

This does not need a running guest:

```sh
make check
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover \
  -s host -p 'test_*.py' -v
```

`make check` verifies generated layout freshness, compiles/runs the explorer,
and applies all ten mutants. The saved result is 20 reachable states and
15,380 transitions with zero violations; the boundary sweep covers 34
structurally valid states and 26,146 more transitions; A/B agree; M01-M10
are all caught.

### 7.4 Build a single QNX target

After sourcing the SDK environment:

```sh
bash scripts/build.sh hello
bash scripts/build.sh ilk_a
bash scripts/build.sh ilk_b
bash scripts/build.sh ilk_vote
bash scripts/build.sh ilk_io
bash scripts/build.sh sup
```

The output binaries are in `build/`. `scripts/build.sh` passes the QNX x86_64
variant and warning flags to `qcc`. It uses a WSL-visible SDK environment
when available and can fall back to the Windows-hosted SDK.

### 7.5 Run the end-to-end happy path

With the guest booted, SSH configured, and the environment variables set:

```sh
bash scripts/scenarios.sh F0
```

The runner does the following:

1. Runs Python unit tests and `make check`.
2. Builds the QNX processes.
3. Stops matching earlier TrackLock processes in the guest.
4. Deploys binaries over SSH.
5. Starts `sup`, which starts voter, channels, and bridge.
6. Waits for the bridge to answer, then runs the F0 train sequence.
7. Saves raw output to `docs/evidence/F0.txt`.

The expected acceptance summary contains `completed=True`,
`modes=NORMAL`, `fault_events=0`, and `observer_violations=0`.

### 7.6 Open the interactive browser view

After F0 or another runner has started the QNX supervisor, open a second WSL
terminal in the repository and run:

```sh
python3 host/sim.py --fault-hooks
```

Then open `http://localhost:8080` in the Windows browser. The view requests
the QNX bridge at `localhost:5555` and updates the display four times per
second. Use the route buttons to start a train, wait for the other route to
be released before requesting it, and use reset only when the modeled track
is clear. The view server continues until Ctrl+C in its terminal.

If the header reports that the QNX bridge is unavailable, the view is still
showing a local page but the end-to-end demo is not connected. Start or
diagnose the guest processes before interpreting it as a QNX run.

### 7.7 Run the fault scenarios

Run one scenario:

```sh
bash scripts/scenarios.sh F3
```

Run the complete saved suite (F7 takes ten minutes):

```sh
bash scripts/scenarios.sh all
```

The runner requires the configured SSH key and live QNX guest. It saves logs
in `docs/evidence/`, writes the F6 histogram/comparison, then creates
`docs/evidence/report.html`. The report has inline styling and an inline SVG;
it has no external assets.

## 8. What each scenario demonstrates

| Scenario | Injected situation | Expected/recorded behavior |
|---|---|---|
| F0 | Requests R1, then R2 after the first route can clear. | Both trains complete the simulated routes, NORMAL throughout, zero faults and observer violations. |
| F1 | Kills channel B while R1 is green. | SAFE/red; `sup` restarts B at epoch 2; operator reset recovers after clear/matching rounds. |
| F2 | Stalls A for 100 ms. | TIMEOUT_A, SAFE/red, then automatic reset in the scripted scenario. |
| F3 | Flips one B output bit. | MISMATCH, SAFE/red; observer reports no unsafe green. |
| F4 | Reports ghost occupancy in J while S1 is green. | S1 goes red, R1 stays locked while ghost occupancy remains, then reset clears it. Its general `completed` flag is false because both trains do not finish; the explicit ghost hold/reset assertions pass. |
| F5 | Requests R1 and R2 simultaneously. | At most one route is locked; the model gives R1 priority when both are eligible. |
| F6 | Runs F0 actions while a priority-20 CPU hog runs for 60 seconds. | Recorded four-vCPU run had no fault; p50 F0/F6 512/256 us, p99 2048/2048 us, max 4310/11932 us. |
| F7 | Seeded dispatcher plus a ten-minute fault soak and automatic reset. | Ten scheduled fault injections all produced SAFE, zero observer violations, and eleven SAFE entries (one additional TIMEOUT_B near 484 seconds). |

F6 and F7 results are specific to the tested QEMU TCG host. A prior
two-vCPU F6 load run triggered a timeout; the safety deadline was not raised
to hide it. Timing is observational, not hard-real-time performance evidence.

## 9. How to read the proof and evidence

The explorer is a bounded proof of the engine model—not of every QNX process
interleaving or of railway operation. It explores the finite input
combinations and all states reachable from the defined initial state, then
checks additional structurally valid boundary states. If it finds a rule
violation or A/B disagreement, it prints a counterexample and exits nonzero.

Mutation testing changes the engine in ten small ways—for example skipping a
conflict, occupancy, point-detection, reset, or release rule. The test only
passes when every mutant is caught. This is evidence that the checker can
detect those representative regressions; it is not proof the checker catches
every possible bug.

The Python observers independently compare actual voter outputs with the
simulator's current occupancy and track state. They check:

- both signals are never green together;
- a route signal is not green over an occupied route;
- point command does not change while a route is locked;
- two simulated trains do not share one section;
- SAFE mode never has a green output.

The observers share the simulator's model and inputs; they are not physical
sensors or independent hardware.

The evidence index in [README.md](README.md) links to the M0-M6 raw outputs.
Noteworthy files:

- [M1-explore.txt](docs/evidence/M1-explore.txt) and
  [M1-mutants.txt](docs/evidence/M1-mutants.txt): host proof and mutations.
- [M2-chtest.txt](docs/evidence/M2-chtest.txt): 1,000 deterministic A/B
  requests and malformed-message rejection.
- [M3-faults.txt](docs/evidence/M3-faults.txt): voter mismatch, timeout,
  channel-down, and reset behavior.
- [F0.txt](docs/evidence/F0.txt) through [F7.txt](docs/evidence/F7.txt):
  guest scenario results.
- [F6-hist.csv](docs/evidence/F6-hist.csv) and
  [F6-comparison.txt](docs/evidence/F6-comparison.txt): load timing data.
- [report.html](docs/evidence/report.html): standalone M5 report.
- [M6-fresh-clone-F0.txt](docs/evidence/M6-fresh-clone-F0.txt): successful
  clean-clone QNX F0 acceptance run.

## 10. Current status and known limits

- M0-M6 are implemented, evidenced, committed, and tagged. The repository is
  public at <https://github.com/ANAND060218/tracklock-qnx>.
- The M6 fresh-clone F0 acceptance run passed. After that test, a QEMU
  restart did not restore SSH; the unresponsive guest was stopped. At the
  time this guide was written, QEMU was left off rather than leaving an
  unresponsive VM running.
- M7 is not complete: no public sub-three-minute demo video is recorded or
  uploaded, and the Devpost project has not been submitted.
- `CODELAB.md` is a draft in this repository; it has not been published to
  the QNX Codelabs site.
- `ilk_vote` and `sup` emit structured events to QNX `slog2` (`tracklock_vote`
  and `tracklock_sup` via `native/tracklock_log.h`), in addition to
  stdout/stderr and the recovery text log; earlier M0–M6 evidence files predate
  `slog2` integration.
- The host simulator supplies synthetic occupancy and point detection;
  actual railway sensors, signals, points, routes, and fail-safe actuators
  are out of scope.
- The two engines share the same design and team; their diversity is limited.
- No EN 50126, EN 50128, EN 50129 certification or Safety Integrity Level is
  claimed.

## 11. Short glossary

| Term | Plain-language meaning |
|---|---|
| Interlocking | Rules that prevent conflicting routes and unsafe signal clearances. |
| Route lock | Reservation of the sections and point position needed by a train. |
| Voter | Process that compares two channel decisions and decides whether to commit. |
| Channel | One independent QNX process calculating a proposed next state. |
| SAFE | Latched restrictive mode; simulated signals are forced red. |
| Epoch | Channel generation number, changed on restart to reject stale replies. |
| CRC | Check value used here to detect selected message corruption; not security/authentication. |
| QEMU TCG | Software CPU emulation; convenient for tests but timing is noisy. |
| Explorer | Host program that enumerates the modeled engine states and checks safety rules. |
| Mutant | Deliberately altered engine implementation used to test whether the explorer catches a defect. |
