# TrackLock architecture

## Scope and boundaries

TrackLock is a single-junction software demonstration for QNX SDP 8.0,
x86_64, under QEMU. The host simulator owns the modeled trains, occupancy,
point travel, scenario events, independent output observers, and browser
view. It sends inputs to the QNX guest over the forwarded TCP bridge. No
field sensor or railway controller is connected.

```text
Windows host / WSL2 Ubuntu 24.04
+---------------------------------------------+
| host/sim.py                                 |
| trains, simulated occupancy, scenarios, UI  |
|        | TCP 5555 (QEMU forwards localhost)  |
| tools/explore, report.py                    |
+--------|------------------------------------+
         v
QNX 8.0 x86_64 guest
+----------------------------------------------------+
| ilk_io (priority 45) -- TCP / line validation      |
|        | tracklock/voter                           |
|        v                                            |
| ilk_vote (priority 55) -- compare, timeout, SAFE   |
|        | MsgSend             | MsgSend             |
|        v                      v                    |
| ilk_a (priority 50)        ilk_b (priority 50)      |
|        \                      /                    |
|         +-- committed output /dev/interlock        |
| sup (priority 40) -- spawn, wait, restart, epochs  |
+----------------------------------------------------+
```

The F6 load process `hog` runs at priority 20. Priorities are configured with
`pthread_setschedparam` in the QNX processes; these values and observed
behavior are for this QEMU image, not a deployment prescription.

## Engine and route model

`layout/junction.json` describes sections T1, T2, J, T3; point P; signals
S1/S2; and conflicting routes R1/R2. `tools/gen_layout.py` emits the
compile-time layout constants in `engine/layout_gen.h`. The engine itself is
portable C11: `engine_step` and `engine_step_b` transform the packed state and
input structures into next state and outputs. The two implementations use
different internal encodings, but are diversity-light, not independently
developed or qualified.

The host `tools/explore.c` breadth-first explores from the initial state over
the enumerated input space, checks P1-P6 and A/B equality at each transition,
and sweeps additional structurally valid boundary states. Its result is
20 reachable states / 15,380 transitions and 34 boundary states / 26,146
boundary transitions. The mutation runner applies ten small engine changes
and requires each to be caught.

## QNX process and message flow

The simulator sends one ASCII `IN` line at a nominal 50 ms interval to
`ilk_io` on guest TCP port 5555. The bridge validates the line (maximum
80 characters), turns malformed input into an invalid engine input, sends a
packed input message to the voter, and returns an `OUT` line. The line protocol
and packed message structures are documented in the native headers and
`docs/qnx-apis.md`.

The voter sends a request to channel A and then channel B. Each synchronous
QNX `MsgSend` has a 12 ms timeout. A reply is checked for its CRC, sequence,
and expected supervisor-assigned epoch; the two next states and outputs must
match byte-for-byte. The voter commits the matching state only in NORMAL.
Any rejected/failed round causes SAFE and forces green outputs to zero.

The voter also owns a 50 ms pulse timer. It compares elapsed `ClockCycles()`
age of the last valid bridge input and enters SAFE after 150 ms without valid
input. This is elapsed-time checking, so queued pulses do not count as if
they were the true age. QEMU scheduling and TCG timing remain noisy.

On startup the voter requires three matching rounds to enter NORMAL. SAFE is
latched: reset becomes eligible only after five matching valid rounds with
all modeled sections empty. The reset clears route state while preserving the
last point command. An occupied-section reset is rejected.

`sup` starts the voter, channels and bridge, waits for child exits, increments
the epoch on a channel restart, and updates the voter's expected epoch through
`/dev/interlock`. Restarts are rate-limited to five per child per ten seconds.
The voter resource manager exposes mode, fault, cycle and timing statistics
at `/dev/interlock`; it accepts reset, histogram reset, and epoch updates.
The browser UI sends requests and operator commands through the host-to-guest
bridge, not directly to the voter.

## Logs and observability

The current build captures process messages on standard output/error and
writes supervisor recovery timing to `/tmp/tracklock-recovery.log` in the
guest. The evidence runner saves the relevant output under
`docs/evidence/`. `ilk_vote` and `sup` also emit structured events to QNX `slog2`
(`tracklock_vote` and `tracklock_sup`), viewable via `slog2info | grep tracklock`;
the earlier M0–M6 evidence captures in `docs/evidence/` predate `slog2` integration.

The host simulator independently checks QNX output against its modeled
occupancy and tracks five observer conditions: conflicting green signals,
green over occupied route sections, point changes while a route is locked,
two trains in one modeled section, and green output while SAFE. The observer
is separate from the QNX engine decision, but it shares the simulator's model
and input truth; it is not an independent hardware monitor.

## Runtime and evidence

Builds use `qcc -Vgcc_ntox86_64 -std=c11 -Wall -Wextra -Werror`. The scripts
support a WSL-visible Windows SDK path and a Linux SDK with `qcc` on `PATH`.
QEMU uses TCG in the recorded environment because `/dev/kvm` is unavailable.
The recorded four-vCPU F6 run had no injected faults; its max round time was
11,932 us, compared with 4,310 us for F0. Earlier two-vCPU load testing
triggered a timeout. These are QEMU observations, not hard real-time
guarantees.

See the root README for the fresh-clone reproduction path and the evidence
map. See `docs/safety-case.md` for the bounded safety argument and its
limitations.
