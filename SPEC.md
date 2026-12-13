# TrackLock build spec

> Text extracted from the user-provided PDF. The PDF remains the authoritative source if extraction formatting differs.


## Page 1

TrackLock: a fail-safe railway interlocking on 
QNX 8.0, with every reachable state checked
Single source of truth for the QNX Global Hackathon build. Written Sat 12 Dec 2026.
Category: Automotive & Mobility (rail and transit count as mobility). Bonus targets: Best
use of QNX-specific Technologies and Best Codelab / Tutorial. Deadline: Tue 16 Dec
2026, 00:30 IST. Internal submit target: Mon 15 Dec, 20:00 IST.
Final decision, 12 Dec. Build TrackLock. Part A (sections 0 to 17) explains the idea and
scope. Part B (the last six sections) is the build contract for the coding agent: exact
types, messages, timings, task cards and tests. Where Part A and Part B differ, Part B
wins.
0. Read this first
Save as SPEC.md  and give it to Copilot every session. Work one milestone at a time
(section 11). Do not start a milestone until the previous test passes and its evidence is
saved in docs/evidence/ .
VERIFY marks something I could not confirm from documentation. Check it in the
SDK headers or QNX docs first.
SteadyScan (DCMTK) is withdrawn. I opened the Scan Relay Devpost page myself: it
is a real, public DCMTK port with 275 base tests passing on a QNX guest, a
/dev/dicom/outbox  resource manager, a priority demo, a codelab and a 14-row gate
run. Do not build it.
Honest odds. The bar in this hackathon is high: strong entries ship exhaustive
evidence, planted-fault checks and codelabs. No idea guarantees a prize. This plan is
chosen because it (a) sits in a domain I found no public entry for, (b) uses QNX
features that few entries use, and (c) has an evidence method (exhaustive state
checking plus mutation tests) that matches the quality bar.
1. What the research found
Ports are saturated. Beyond the public entries (Redis, Mosquitto, open62541, WAMR,
acados, OSQP, Fluent Bit, mavlink-router, OpenPLC, DCMTK and more), the openqnx/oss
repository lists 524 open-source projects already ported to QNX 8.0 and verified on
targets. Any simple port is probably taken. I should have checked that list before
proposing DCMTK.


## Page 2

Event-fd shims are taken. QNX SDP 8.0 already ships eventfd , epoll , signalfd  and
timerfd  shim libraries, and at least six porting scanners and tutorials exist. Do not build
another porting tool.
Correction to the pasted analysis. It claims factory floors are an empty space. That is
wrong: OpenPLC, open62541, EtherQ (EtherCAT), MotorGuard and Foreman are public. It
also claims rail has zero entries. In my searches (railway, train, interlocking, ETCS, elevator,
BACnet, IEC 61850 together with QNX 8.0) I found no public rail entry. That is a sample,
not proof: do the check in section 2.
Crowded patterns to avoid: "high-priority supervisor vetoes an AI command" (pump,
ventilator, surgical cage, drone swarm, AMR), trace analysers, MCP bridges, buildfile
linters, OTA gates, black-box recorders, post-quantum and TPM drivers.
Why rail. QNX's own launch text lists trains among its markets, yet the field shows none.
Rail signalling has a different safety philosophy from the "AI cage" entries: fail-safe,
meaning that on any doubt the system goes to the most restrictive state (all signals red)
rather than trying to keep operating. That is a clear, new story for judges.
2. Step 0: 15-minute collision check (do this first)
1. Search GitHub and the Devpost software gallery for: qnx interlocking , qnx
railway , qnx signalling , qnx level crossing , qnx 2oo2 , qnx voter .
2. Search the QNX Discord for the same words and ask once: "Is anyone doing rail
signalling on QNX 8.0?"
3. Record the result in docs/evidence/collision.md .
Decision rule. If a complete public rail interlocking with 2-out-of-2 voting and on-target
evidence exists, stop and use fallback A or B in section 15. If only a basic or partial one
exists, continue and state your differences (exhaustive checking, fault injection, codelab).
3. The idea in one paragraph
Build a small computer-based railway interlocking for a station junction: two trains
approach from two tracks and merge onto one. Two independent controller processes
(channel A and channel B) each decide, every cycle, which signals may show green and
where the points must lie. A voter passes the decision on only if both channels agree and
both answer on time. On any disagreement, crash or missed deadline, the voter drives
everything to the safe state (all signals red, points locked) and stays there until an
operator resets. The rule engine is plain C that also compiles on the host, so a checker can
explore every reachable state of the junction and prove the safety properties hold, and a


## Page 3

set of deliberately broken versions (mutants) proves the checker would catch a bug. The
QNX demo then shows the real system surviving faults: kill a channel, stall a channel, flip a
bit in one channel, inject a ghost train, flood the CPU.
Story (20 seconds of the video). "A signalling computer must never show green when it
should not. Linux can pause a process at the wrong moment. On QNX, each channel is an
isolated process with its own priority and deadline, and a vote decides. If anything is in
doubt, the trains stop."
Not claimed: no EN 50126, 50128 or 50129 certification, no SIL 4. Both channels are written
by one person, so this is a demonstration of the architecture, and the README must say
so.
4. Scope
Must ship (M1 to M6):
engine/  portable C interlocking engine: data-driven layout (sections, points, signals,
routes), route locking, point locking, signal clearing, sequential release.
tools/explore.c : exhaustive state explorer with the safety properties from section
7, and tools/mutants/  with at least 8 mutants, each caught.
QNX processes: ilk_a , ilk_b  (channels), ilk_vote  (voter and output driver),
ilk_io  (TCP bridge to the host simulator), sup  (supervisor).
Host simulator host/sim.py  with a single-file web view of the junction.
Fault scenarios F1 to F6 (section 8.5) with saved evidence.
README, CODELAB.md, license, evidence map, public video.
Should: a /dev/interlock  resource manager for the operator (read status text, write
reset  and route requests), slog2  event log, timing report under CPU load, an HTML
evidence report.
Could: a second junction in the layout file, a level-crossing module reusing the voter, an
optional AI summary of the incident log on the host (never in the safety path, with a rule-
based fallback).
Out of scope: real interlocking data, ETCS, certification, networking between stations,
any machine learning in the decision path.


## Page 4

5. The junction (layout v1)
   T1 ----S1-->\
                 \__ J(point P) __ T3 -->
   T2 ----S2-->/
Track sections: T1, T2, J (the point zone), T3. Section occupancy comes from the
simulator (true or false each).
One point P with positions NORMAL (T1 to J) and REVERSE (T2 to J), reported by the
simulator after a travel time.
Two signals S1 and S2, each RED or GREEN.
Routes: R1 = T1, J, T3 with P NORMAL, signal S1. R2 = T2, J, T3 with P REVERSE, signal
S2. They conflict (shared J and T3).
The layout lives in layout/junction.json ; tools/gen_layout.py  generates
engine/layout_gen.h  so the engine has no parser. A second layout is a stretch.
6. Architecture
WSL2 host                              QNX 8.0 guest (QEMU x86_64)
+---------------------+  TCP 5555   +----------------------------------------
----------+
| sim.py (trains,     |<----------->| ilk_io (bridge) --occupancy--> ilk_a  
(prio 50)  |
|  points, web view)  |   hostfwd   |        ^                  \--> ilk_b  
(prio 50)  |
| explore (host C)    |             |        | outputs               \   |     
|
| report.py           |             |     ilk_vote (prio 55): compare, 
deadline, latch  |
+---------------------+             |     sup (posix_spawn, waitpid, restart)  
|
                                    |     /dev/interlock (operator), slog2     
|
                                    +----------------------------------------
----------+
Cycle: every 50 ms a timer pulse starts a round. ilk_io  sends the current inputs
(occupancy, point position, route requests, reset button) to both channels. Each channel
runs engine_step()  and replies to the voter with its outputs and a checksum. The voter
compares, and only if both match within the 20 ms deadline does it refresh the output
latch (signal and point commands). If the latch is not refreshed for 3 cycles, outputs fall to
the safe state by themselves (de-energise-to-safe).


## Page 5

7. Safety properties (what "correct" means here)
The explorer must prove these for every reachable state:
P1 No conflicting routes. R1 and R2 are never both locked.
P2 No green over occupied track. A signal may turn green only if every section of its
route is free at that moment; after that, the route cannot be released while any of its
sections is occupied.
P3 Points locked. While a route is locked, the point is commanded to its required
position and not moved.
P4 Green needs a lock. A signal is green only if its route is locked and the point is
detected in position.
P5 Safe on doubt. If the input is flagged invalid or a reset is pending, all signals are
red.
P6 Release is sequential. A route releases only after the train has passed through and
cleared the route sections in order (so a train cannot be "forgotten").
Explorer method. The engine is a pure function: state' = engine_step(state,
inputs) . tools/explore.c  does a breadth-first search over all states and all input
combinations (occupancy of 4 sections, point detection, 2 route requests, reset), checks
P1 to P6 on every transition, and prints the number of states and transitions explored. The
state space is small enough to cover completely; if it grows, say so and report what bound
was used. Build the explorer to also print a counterexample trace on failure.
Mutation check. tools/mutants/  holds at least 8 small edits to the engine, for example:
drop the conflict test, clear the signal without checking occupancy, release the route one
step early, ignore point detection, treat an invalid input as valid, skip the lock check on R2.
scripts/run_mutants.sh  builds each mutant and runs the explorer; every mutant must
be caught with a counterexample. Report the table. This is your "the checker actually
checks" evidence.
8. Component specifications
8.1 Engine ( engine/engine.c , engine/engine.h ), portable C11, no QNX calls
State struct: route locks, point command and lock, signal aspects, release progress.
Inputs struct: occupancy bits, point detection, route requests, reset, input-valid flag.
void engine_step(const state_t *s, const inputs_t *in, state_t *out,
outputs_t *o);  Pure: no globals, no allocation, no time.
uint32_t outputs_checksum(const outputs_t*)  (CRC32 or a simple fixed
polynomial).


## Page 6

Channel B uses engine/engine_b.c : same specification, written differently
(complemented bit encoding, rule-by-rule evaluation instead of a bitmask table). This
is diversity-light; say so honestly. The explorer also runs a cross-check that A and B
give identical outputs on every explored transition.
8.2 Channels ( native/ilk_ch/main.c , built twice: -DCHANNEL_A  and -
DCHANNEL_B )
Name registration with name_attach  (VERIFY header <sys/dispatch.h> ), receive
inputs with MsgReceive , run the engine, reply with outputs and checksum with
MsgReply .
SCHED_FIFO priority 50 through pthread_setschedparam . mlockall  if allowed.
Fault hooks, enabled only with -DFAULT_HOOKS  and a /dev/interlock  command:
stall <ms>  (sleep past the deadline) and flip <bit>  (corrupt one output bit).
8.3 Voter ( native/ilk_vote/main.c )
Timer pulse every 50 ms: timer_create  with SIGEV_PULSE_INIT , received with
MsgReceivePulse  (VERIFY signatures; record them in docs/qnx-apis.md ).
Each round: MsgSend  inputs to channel A and B (use two threads or two sends with a
short timeout using TimerTimeout ; VERIFY). Compare outputs and checksums. If
equal and on time, update the latch. Otherwise record a fault event and enter safe
state.
Safe state is latched: stays until reset  is written to /dev/interlock  and both
channels agree for 5 consecutive rounds and all sections are reported free or the
operator confirms.
Output latch has a validity counter; if not refreshed within 3 cycles, outputs are
forced safe by the voter's own watchdog timer.
Priority 55, above the channels, so a runaway channel cannot starve the voter.
8.4 I/O bridge, supervisor, operator device
ilk_io  ( native/ilk_io/main.c ): TCP server on port 5555 (guest) forwarded to the
host. Receives occupancy and point detection as one line of text per cycle; sends
back signals and point commands. Validates every field; malformed input sets the
input-valid flag to false (property P5).
sup  ( native/sup/main.c ): posix_spawn  of ilk_a , ilk_b , ilk_vote , ilk_io  with
chosen priorities (VERIFY: spawn attributes, or launch through the on  utility with -
p ). waitpid  loop; on exit, log, respawn, count restarts, rate-limit (5 in 10 s). A
restarted channel rejoins but the voter stays safe until reset.


## Page 7

/dev/interlock  resource manager ( native/ilk_vote/resmgr.c ): read  returns a
text status (mode, last fault, cycle count, latency stats), write  accepts reset , req
R1 , req R2 , and with fault hooks stall a 100 , flip b 3 . Uses resmgr_attach ,
iofunc_attr_init , iofunc_func_init .
Events go to slog2  (VERIFY <sys/slog2.h>  signatures): slog2info | grep
tracklock .
8.5 Fault scenarios ( scripts/scenarios.sh ), each 60 s with saved log
For F6 record the voter round time in a histogram (log2 buckets, ClockCycles()
converted with SYSPAGE_ENTRY(qtime)->cycles_per_sec ; VERIFY header). Report
relative results and state the QEMU noise caveat plainly. Run QEMU with at least 2 vCPUs.
8.6 Host simulator ( host/sim.py ) and view
Python standard library only. Moves two trains along the sections at set speeds,
reports occupancy and point detection (point travel time 2 s), obeys signals (a train
stops at a red signal), and serves a single HTML page (inline SVG, no CDN, light and
dark colours) at http://localhost:8080  showing the junction, signal colours, route
locks and the voter's mode (NORMAL or SAFE) plus the last fault.
A button panel sends operator commands and fault injection through the bridge
(shown only when fault hooks are on).
ID
Fault
Expected result
F0
Normal operation: train on T1 requests
R1, passes, route releases, then R2
Both routes run; no fault events
F1
slay -9 ilk_b  mid-route
Voter goes safe within one cycle (signals
red), sup  restarts B, operator resets,
normal again
F2
stall a 100  (miss the 20 ms deadline)
Fault recorded, safe state
F3
flip b 3  (one corrupted output bit in
B)
Disagreement detected, safe state, never
a green with a wrong output
F4
Ghost occupancy: simulator reports J
occupied while S1 is green
Signal goes red on the next cycle; route
stays locked until clear
F5
Conflicting requests: R1 and R2
requested together
Exactly one granted, never both
F6
CPU hog at priority 20 for 60 s during F0
Cycle latency stays bounded; no false
faults


## Page 8

--script scenarios/F1.json  replays a scripted run for repeatable evidence.
9. Environment (Windows host)
Run everything inside WSL2 Ubuntu 24.04. Install the QNX SDP for Linux inside WSL.
Check ls -l /dev/kvm . Boot QEMU with your own command (VERIFY your image type)
and add host forwarding: -netdev
user,id=n0,hostfwd=tcp::2222-:22,hostfwd=tcp::5555-:5555 -device virtio-net-
pci,netdev=n0 . Record the exact working command in scripts/run_qemu.sh . scp -P
2222  to deploy (VERIFY login user and writable directory, often /data ). Hello world first,
with uname -a  saved. Without KVM, timing is noisy: lower the cycle rate and say so.
10. Repository layout
tracklock/
  LICENSE                 Apache-2.0 or MIT, in the root
  README.md  SPEC.md  CODELAB.md
  .github/copilot-instructions.md
  layout/junction.json
  engine/                 engine.c engine_b.c engine.h layout_gen.h
  tools/                  explore.c gen_layout.py mutants/ run_mutants.sh 
hog.c
  native/                 ilk_ch/ ilk_vote/ ilk_io/ sup/
  host/                   sim.py web/index.html report.py scenarios/
  scripts/                build.sh deploy.sh run_qemu.sh scenarios.sh
  docs/                   architecture.md qnx-apis.md safety-case.md 
evidence/
Create the repo today, public, new, with the license in the root. Use only code written
during the submission period.
11. Milestones and acceptance tests (IST)
#
When
Milestone
Acceptance test
M0
Sat
WSL2, SDP, QEMU, hello
world on the guest
uname -a  saved; SSH on 2222
works
M1
Sat night
Engine A + B, layout
generator, explorer, mutants
(host only, no QNX needed)
Explorer reports states explored
and 0 violations; all mutants
caught; A/B cross-check equal


## Page 9

M1 is deliberately host-only. It de-risks the core idea on Saturday while you finish the
QNX setup, and it gives you the strongest evidence (exhaustive check plus mutants) even
if QNX work goes slowly.
Feature freeze: Mon 12:00 IST. After that, only README, video and submission. Submit by
Mon 20:00; the deadline is 00:30 IST on Tuesday.
#
When
Milestone
Acceptance test
M2
Sun morning
Engine builds with qcc; two
channels answer a MsgSend
on the guest
Test client prints outputs from A
and B; checksums equal. Go/no-
go gate: Sun 10:00
M3
Sun afternoon
Voter, latch, safe state, sup
F1, F2, F3 produce safe state;
reset recovers
M4
Sun night
Bridge, simulator, web view
A scripted F0 run moves trains
and signals end to end
M5
Mon morning
F4, F5, F6, operator device,
slog2, report
All scenarios saved in
docs/evidence/ ; HTML report
opens
M6
Mon midday
README, CODELAB, safety-
case note
A fresh clone follows the
README to F0
M7
Mon afternoon
to 20:00
Video, Devpost form
Public YouTube link under 3
minutes; submission saved and
submitted


## Page 10

12. Copilot rules (save as .github/copilot-instructions.md )
Project: TrackLock. Read SPEC.md first.
Target: QNX SDP 8.0, x86_64, QEMU. Toolchain: qcc -Vgcc_ntox86_64. Language: 
C11 (Python 3 on the host).
Rules:
1. Never invent QNX APIs. Before using any QNX function, grep 
$QNX_TARGET/usr/include for its
   declaration and record the verified signature in docs/qnx-apis.md.
2. engine/ is pure C11: no QNX headers, no globals, no heap, no time, no I/O. 
It must compile
   with gcc on the host and with qcc.
3. Every function that can fail returns an error that is checked. Unknown 
input means safe state.
4. Keep each file under 300 lines. Comment every QNX-specific call.
5. After each change build with scripts/build.sh and show the real compiler 
output.
   Never claim a test passed unless it ran and the output is saved in 
docs/evidence/.
6. Never weaken a safety property or edit the explorer to make a test pass. 
If a property fails,
   show the counterexample.
First prompt to paste (M0 and M1 only):
Read SPEC.md fully. Work only on M0 and M1. Follow .github/copilot-
instructions.md.
1. Create the repo layout from section 10.
2. Write layout/junction.json, tools/gen_layout.py and engine/ (engine.c, 
engine_b.c) as specified in sections 5, 7 and 8.1.
3. Write tools/explore.c implementing properties P1-P6 with counterexample 
traces, plus the A/B cross-check.
4. Write 8 mutants and scripts/run_mutants.sh.
5. Run everything on the host and show me the real output. Do not start M2.
Working method. One file at a time, paste real errors back, check QNX calls against
headers. Copilot is strong on host C and Python and weaker on QNX IPC details, so write
the name_attach , pulse and resource-manager code from the QNX documentation and
the QNX sample projects, using Copilot for boilerplate.
13. Demo video script (under 3:00, public YouTube, English, no 
copyrighted music)
0:00-0:20 Hook: a signalling computer must never show green when it should not.


## Page 11

0:20-0:45 Real QNX: uname -a , pidin  showing ilk_a , ilk_b , ilk_vote , sup  with
priorities. Web view: trains run, routes lock and release.
0:45-1:10 The proof: run explore  (states explored, 0 violations) and run_mutants.sh
(every mutant caught).
1:10-2:15 Faults live: F1 slay -9  a channel, F3 bit flip, F4 ghost train, F5 conflicting
requests. Each time: signals go red, slog2info  shows the reason, operator reset
recovers.
2:15-2:40 F6 CPU hog: round-time histogram stays bounded; state the QEMU caveat.
2:40-2:55 Evidence map, repo, license, codelab, and the honest limits (demonstration
of the architecture, not a certified product).
14. Devpost submission kit
Description skeleton: problem, fail-safe idea, architecture picture, the proof method
(exhaustive check and mutants), what each QNX feature does, fault results, timing with
the QEMU caveat, limitations (one author, no certification, diversity-light), how to
reproduce, AI-assistance disclosure.
QNX evidence map:
Checklist before submit: category Automotive & Mobility selected; repo new, public,
license visible in About; instructions name QNX SDP 8.0, QEMU x86_64 and qcc; video
under 3 minutes and public; codelab URL in its field; all text English; AI-assistance
QNX connection
Where
Video
time
Build with qcc -Vgcc_ntox86_64
for SDP 8.0 on QEMU
scripts/build.sh , README
0:20
Named channels, MsgSend ,
MsgReceive , MsgReply
native/ilk_ch/main.c ,
native/ilk_vote/main.c
0:20
Pulse timer, MsgReceivePulse
native/ilk_vote/main.c
1:10
Resource manager
/dev/interlock
native/ilk_vote/resmgr.c
1:10
SCHED_FIFO priorities and isolation
native/*/main.c , tools/hog.c
2:15
posix_spawn , waitpid  supervision
native/sup/main.c
1:10
slog2  event log
native/*/
1:10
ClockCycles()  timing
native/ilk_vote/main.c
2:15


## Page 12

disclosure included; judging and the community vote run 15 to 29 Jan 2027, so share links
after submitting.
15. Risks, cut order and fallbacks
Fallback A (smaller story, same architecture): replace the junction with a level crossing
controller (approach sensor, lights, barrier, guaranteed warning time) and keep the voter,
the safe state, the explorer and the faults. Smaller logic, same QNX work.
Fallback B (different domain, same architecture): the same 2-out-of-2 voter around a lift
or crane controller. Unchecked for collisions; run section 2's check first.
16. Codelab outline ( CODELAB.md )
Title: Build a fail-safe 2-out-of-2 controller on QNX 8.0 with message passing.
1. What you need (free QNX licence, WSL2, QEMU).
2. Boot QNX in QEMU and reach it over SSH with port forwarding.
3. Write a pure-C decision engine and test it on the host.
4. Prove it: exhaustive state exploration and mutation testing.
5. Run two copies as QNX processes and talk to them with name_attach  and MsgSend .
6. Add a voter with a pulse timer, a deadline and a safe state.
Risk
Mitigation
QNX named-channel or pulse code takes
too long
M1 is host-only and already gives strong
evidence; gate at Sun 10:00; ask in the QNX
Discord early
Explorer state space too large
Keep layout v1 tiny; report the exact bound
used
No KVM in WSL2, noisy timing
Slow the cycle to 100 ms, report relative
results, say so
Both channels share a bug
Cross-check and mutants reduce it; state the
limit honestly
Out of time
Cut in this order: AI summary, second layout,
HTML report polish, /dev/interlock , F6.
Never cut: engine, explorer, mutants, voter
with safe state, F1 to F3, README, codelab,
video


## Page 13

7. Supervise and restart processes; watch slog2info .
8. Inject faults and read the results. Each step ends with a command, expected output
and one common mistake.
17. Definition of done
A stranger can clone the repo, follow the README on Ubuntu or WSL2 with a free QNX
licence, run the explorer and mutants on the host, boot the QNX guest, reproduce
scenarios F0 to F5, and see results that match the files in docs/evidence/  in under two
hours.
Part B. Build contract for the coding agent
Final decisions (these win over Part A)
The build is TrackLock exactly as scoped below. Four proposals were compared: this one, a
dual-voter rail idea from another assistant, the withdrawn DICOM port, and an industrial-
supervisor idea. These decisions are final.
Topic
Decision
Reason
Domain
Rail interlocking, one
junction, layout v1
No public rail entry found; fail-safe
story differs from the crowded "AI
cage" entries
Redundancy
2-out-of-2: channels A and
B are pure functions; the
voter owns the state
Restarting a channel needs no
state sync; a corrupted channel
shows up as a mismatch
Failure detection
Failed or timed-out
MsgSend  to a channel is a
fault within the same cycle
(50 ms); supervisor
waitpid  is the second
path
Simple and testable.
_PULSE_CODE_DISCONNECT
detection is a stretch (B4, card
M5b)
Stale-message defence
Each channel has a
monotonic epoch set by
the supervisor at spawn;
the voter rejects any reply
with another epoch
Stops a deposed or replayed
channel from affecting outputs


## Page 14

Rules that keep the entry safe from disqualification. Do not copy or fork another
entrant's repository. Any upstream QNX code (QPP, codelab template) is fetched by
script and credited in the README, with your own work kept in separate directories. All
code, history and documents are created from today. Disclose AI assistance honestly in
the README.
B1. Engine contract ( engine/ )
The engine is a pure C11 function with no QNX headers, globals, heap, clock or I/O. The
same source builds with gcc  on the host and qcc  on QNX. All multi-byte values are little-
endian and every struct is __attribute__((packed)) .
Topic
Decision
Reason
Proof
Host explorer over every
reachable state, 8 or more
mutants, A/B cross-check,
10-minute fuzz soak with
an independent observer
Evidence matches the quality bar
of the strongest entries
AI
Not in the safety path. A
fuzzing "dispatcher"
proposes route requests,
including unsafe ones; an
optional host-side
summary of the incident
log may use an LLM with a
rule-based fallback
Gives the AI-creativity story
without risking the core. On-
device ML and SCHED_SPORADIC
are out of scope
QPP
Official QNX POSIX
Publish Subscribe
(Apache-2.0) is a time-
boxed stretch: 90 minutes,
card M5b; skip if it does
not build
It is real and official, but a Sunday-
morning build problem must not
block the core
Web view
Single-file page served by
host/sim.py , no build
tools
Fewer moving parts
Second layout, level
crossing, 2-QEMU
failover
Cut
Time


## Page 15

Bit assignments. Occupancy occ : bit0 = T1, bit1 = T2, bit2 = J, bit3 = T3 (1 = occupied).
Routes: R1 = index 0, R2 = index 1. Route masks: MASK[0] = 0x0D  (T1, J, T3), MASK[1] =
0x0E  (T2, J, T3). Last section of both routes: LAST = 0x08  (T3). Required point: R1 = 1
(NORMAL), R2 = 2 (REVERSE). point_det : 0 = moving or unknown, 1 = NORMAL, 2 =
REVERSE.
typedef struct __attribute__((packed)) {   /* 8 bytes */
  uint8_t locked;      /* bit0 R1, bit1 R2; value 3 is illegal */
  uint8_t green;       /* bit0 S1, bit1 S2 */
  uint8_t point_cmd;   /* 1 NORMAL, 2 REVERSE; initial 1 */
  uint8_t seen[2];     /* per route: route sections seen occupied since the 
lock */
  uint8_t pad[3];      /* always 0 */
} state_t;
typedef struct __attribute__((packed)) {   /* 8 bytes */
  uint8_t occ;         /* 4 low bits */
  uint8_t point_det;   /* 0, 1 or 2 */
  uint8_t req;         /* bit0 R1, bit1 R2: level request, held by the 
operator */
  uint8_t reset;       /* 1 = operator reset pressed */
  uint8_t valid;       /* 0 if the host line was malformed or stale */
  uint8_t pad[3];
} inputs_t;
typedef struct __attribute__((packed)) {   /* 4 bytes, derived from the new 
state */
  uint8_t green, point_cmd, locked, pad;
} outputs_t;
void engine_step(const state_t *s, const inputs_t *in, state_t *next, 
outputs_t *out);
engine_step  rules, in this order (any input outside its range counts as valid = 0 ):


## Page 16

next = *s
0. if !in.valid:  next.green = 0; goto done          (no new locks, no other 
change)  [P5]
1. if in.reset and in.occ == 0:  next = {0,0,s.point_cmd,{0,0}}; goto done
2. for each locked route r:  next.seen[r] |= in.occ & MASK[r]
3. release: for each locked r with (next.seen[r] & LAST) and (in.occ & 
MASK[r]) == 0:
       clear locked bit r, green bit r; next.seen[r] = 0                       
[P6]
4. cancel before green: for each locked r with green bit r == 0, next.seen[r] 
== 0, req bit r == 0:
       clear locked bit r
5. revert: for each r with green bit r set and (in.occ & MASK[r]) != 0:  
clear green bit r
6. lock: if s->locked == 0 (the lock bits before this step):
       if req bit0 and (in.occ & MASK[0]) == 0:  lock R1, point_cmd = 1, 
seen[0] = 0
       else if req bit1 and (in.occ & MASK[1]) == 0:  lock R2, point_cmd = 2, 
seen[1] = 0
7. clear: for each locked r with green bit r == 0, next.seen[r] == 0, req bit 
r set,
       in.point_det == required[r], (in.occ & MASK[r]) == 0:  set green bit r  
[P2, P4]
done: out = {next.green, next.point_cmd, next.locked, 0}
R1 has fixed priority over R2 when both are requested while nothing is locked. A route
whose signal reverted (ghost or real occupancy) stays locked with a red signal until the
train completes the route or the operator resets with all sections free.
Channel B ( engine/engine_b.c ) implements the same rules written differently: stores
locked , green  and seen  complemented (bitwise NOT) in its private working copy,
evaluates each route with a loop over a route table rather than unrolled bit tests, and
converts back before returning. It is declared diversity-light in the README.
Safety properties checked on every transition ( s  = state before, n  = next state, i  =
inputs):
ID
Property
P1
n.locked != 3
P2
for each r: n.green  bit r set implies n.locked  bit r
set and (i.occ & MASK[r]) == 0


## Page 17

Explorer ( tools/explore.c ): breadth-first search from the initial state {0,0,1,{0,0}}
over all 16 x 3 x 4 x 2 x 2 = 768 input combinations per state (inputs outside the legal
ranges are covered by one extra "invalid" input). A state is the 8 bytes of state_t . It
checks P1 to P6 and the A/B equality on every transition, prints states=N transitions=M
violations=V , and on a violation prints the shortest input sequence that reaches it and
exits non-zero. The reachable space is expected to be in the thousands; if it ever exceeds
10 million states, stop and report the bound.
Mutants ( tools/mutants/Mxx.patch , each a one-line change to engine.c ;
scripts/run_mutants.sh  applies each, builds, runs the explorer, and requires a non-zero
exit with a counterexample):
ID
Property
P3
for each r: n.locked  bit r set implies n.point_cmd
== required[r] ; and n.point_cmd !=
s.point_cmd  implies s.locked == 0
P4
for each r: n.green  bit r set implies i.point_det
== required[r]
P5
i.valid == 0  implies n.green == 0  and
n.locked == s.locked
P6
a lock bit cleared in n  while set in s  implies one
of: release ( seen[r] & LAST  and route free),
cancel ( green  bit was 0 and seen[r] == 0 ), or
reset with i.occ == 0
ID
Mutation
M01
step 6 locks even when the other route is locked
M02
step 7 skips the occupancy test
M03
step 7 skips the point_det  test
M04
step 3 releases without the LAST  condition
M05
step 0 ignored ( valid  treated as 1)
M06
step 5 removed (green not reverted on occupancy)
M07
step 1 honours reset while sections are occupied
M08
step 6 does not set point_cmd
M09
step 3 clears the lock but leaves the green bit


## Page 18

B2. Messages and protocols
QNX message passing (all MsgSend  are synchronous). Names are registered with
name_attach  and opened with name_open  (VERIFY <sys/dispatch.h> ). Every message
starts with a 4-byte magic and ends with a CRC32 (IEEE, engine/crc32.c ) over all
preceding bytes.
A channel that receives a bad magic, bad CRC or wrong size answers with
MsgError(EBADMSG)  and does not compute. A channel never keeps state between
messages.
Voter acceptance rule. For each round the voter accepts a channel reply only if the
MsgSend  succeeded within its deadline, the magic and CRC are valid, seq  equals the
request's, and epoch  equals the epoch the supervisor registered for that channel. It then
requires the 8 bytes of next state and the 4 bytes of outputs to be byte-for-byte equal
between A and B. Anything else is a fault (code table below) and the mode becomes
SAFE.
Host to bridge (TCP port 5555 in the guest, forwarded to the host), ASCII lines ending in
\n , at most 80 characters:
ID
Mutation
M10
step 6 gives R2 priority but forgets the occupancy
test for R2
Leg
Name
Request
Reply
bridge to
voter
tracklock/voter
ilk_in_t  20 bytes:
magic 0x544C4B49 ,
seq  u32, inputs_t  8
bytes, crc u32
ilk_out_t  20 bytes:
magic 0x544C4B4F ,
seq  u32, mode  u8,
green  u8, point_cmd
u8, locked  u8, fault
u8, pad 3, crc u32
voter to
channel
tracklock/ch_a ,
tracklock/ch_b
ilk_req_t  32 bytes:
magic 0x544C4B52 ,
seq  u32, epoch  u32,
state_t  8 bytes,
inputs_t  8 bytes, crc
u32
ilk_rep_t  28 bytes:
magic 0x544C4B50 ,
seq  u32, epoch  u32,
next state_t  8 bytes,
outputs_t  4 bytes, crc
u32


## Page 19

Any other line, any out-of-range field or a line over 80 characters is malformed: the bridge
still forwards an ilk_in_t  with valid = 0 . The bridge never trusts the host.
Fault codes (the fault  field and slog2  text): 0 NONE, 1 MISMATCH, 2 TIMEOUT_A, 3
TIMEOUT_B, 4 BAD_EPOCH, 5 BAD_CRC, 6 STALE_INPUT, 7 MALFORMED_INPUT, 8
CHANNEL_DOWN_A, 9 CHANNEL_DOWN_B, 10 NOT_READY (start-up: both channels
not yet answering).
Operator device /dev/interlock  (resource manager in the voter):
Fault injection without extra IPC (only in builds with -DFAULT_HOOKS ). slay -s SIGUSR1
ilk_b  makes channel B flip bit 0 of out.green  in its next reply and recompute the CRC,
so only the vote can catch it. slay -s SIGUSR2 ilk_a  makes channel A sleep 100 ms
before its next reply. Killing a channel is slay -9 ilk_a . Ghost occupancy, conflicting
requests and malformed lines are generated by host/sim.py --script .
Log lines ( slog2 , buffer name tracklock , severity as noted): mode NORMAL->SAFE
fault=MISMATCH cycle=1234  (critical), reset accepted  (notice), child ilk_b exit
status=9 respawn epoch=2 recovery_us=18400  (warning).
Direction
Format
Example
host to guest, every 50
ms
IN <seq> <occ> <pd> <req> <reset>
(decimal; occ 0 to 15, pd 0 to 2, req 0 to 3,
reset 0 or 1)
IN 1042 4 1 1 0
guest to host, one per
IN
OUT <seq> <mode> <green> <pcmd>
<locked> <fault>  (mode 0 INIT, 1
NORMAL, 2 SAFE)
OUT 1042 1 1 1 1
0
host to guest, rare
CMD reset  or CMD stats
CMD reset
guest to host
ACK <text>  or ERR <text>
ACK reset
accepted
Operation
Text
read
one line: mode=NORMAL cycle=1234 fault=NONE
faults=2 epoch_a=3 epoch_b=1 p50_us=210
p99_us=480 max_us=912
write
reset  (see B3), epoch a <n>  and epoch b <n>
(supervisor only), stats reset


## Page 20

B3. Voter, timing and process table
Round (one per IN  line, every 50 ms). The bridge sends ilk_in_t  to the voter. The voter
builds ilk_req_t  with its committed state and the inputs, sends it to channel A then
channel B, each MsgSend  bounded by TimerTimeout(CLOCK_MONOTONIC,
_NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, ...)  of 12 ms (VERIFY signature). It then
applies the acceptance rule from B2 and replies to the bridge with ilk_out_t . Target
round time is under 5 ms; the worst case with both channels timing out is about 25 ms,
inside the 50 ms period.
Staleness. The voter owns a 50 ms periodic pulse ( timer_create  with
SIGEV_PULSE_INIT , received with MsgReceivePulse ; VERIFY). If no ilk_in_t  arrived
for 3 pulses (150 ms) it raises STALE_INPUT. If the bridge process dies, the voter does the
same.
Modes and transitions.
Mode
Event
Next mode
Action
INIT
process start
INIT
outputs safe, fault
NOT_READY
INIT
3 consecutive accepted
rounds
NORMAL
committed state = initial
{0,0,1,{0,0}}
NORMAL
accepted round
NORMAL
commit channel A's next state;
reply with its outputs
NORMAL
any fault
SAFE
keep the last committed state
for the log; outputs forced to
green = 0 , point_cmd  and
locked  as last committed
SAFE
any round
SAFE
outputs stay forced; shadow
rounds still run to count
matches
SAFE
reset  pending and 5
consecutive accepted shadow
rounds, each with inputs.occ
== 0  and valid == 1
NORMAL
committed state = {0,0,last
point_cmd,{0,0}}
SAFE
reset  while occ != 0
SAFE
operator reply ERR sections
occupied


## Page 21

The reset  request comes from the reset  field of an IN  line, CMD reset , or a write to
/dev/interlock . It is remembered until accepted or until a new fault occurs. SAFE is
latched: no fault clears itself.
Output latch. ilk_out_t  always carries the committed outputs, but if the voter's own
loop has not completed a round for 150 ms the stale-input rule forces SAFE, so a hung
voter cannot keep green aspects alive on the host side: the host simulator also treats a
missing OUT  for 150 ms as all-red (this is documented as the "lamp proving" behaviour).
Process table (all SCHED_FIFO ; set with pthread_setschedparam ; VERIFY mlockall
permission).
ilk_a  and ilk_b  are the same source built with -DCHANNEL_A  or -DCHANNEL_B , linking
engine.c  and engine_b.c  respectively. sup  passes the epoch as argv[1] , uses
posix_spawn  (VERIFY how to set the scheduling policy and priority: spawn attributes, or
on -p <prio> ), waits in waitpid(-1, ...) , and on a child exit logs, increments that
channel's epoch, respawns, writes epoch a <n>  or epoch b <n>  to /dev/interlock ,
and records recovery_us  (exit detected to respawn complete). Limit: 5 respawns per
child per 10 seconds, then log and stop.
Mode
Event
Next mode
Action
any
supervisor writes epoch a
<n>  or epoch b <n>
unchanged
record the new expected
epoch; the next round must
match or it is a fault
Process
Binary
Priority
QNX identity
Started by
voter
ilk_vote
55
name
tracklock/voter ,
device
/dev/interlock
sup  first
channel A
ilk_a
50
name tracklock/ch_a
sup , epoch 1
channel B
ilk_b
50
name tracklock/ch_b
sup , epoch 1
bridge
ilk_io
45
TCP 5555
sup  last
supervisor
sup
40
none
boot script or by hand
load hog
hog
20
(scenario
F6 only)
none
scripts/scenarios.sh


## Page 22

Timing evidence. The voter records each round's duration with ClockCycles()
converted using SYSPAGE_ENTRY(qtime)->cycles_per_sec  (VERIFY <sys/syspage.h> ),
keeps a log2 microsecond histogram, and exposes p50, p99 and max through
/dev/interlock . QEMU timing is noisy: report relative behaviour between scenarios,
never absolute hard-real-time claims. Run QEMU with at least 2 vCPUs.
Out of scope for v1, listed so the agent does not build them: privilege drop with
procmgr_ability , _PULSE_CODE_DISCONNECT  detection, QPP integration (card M5b), on-
device ML, multiple junctions.
B4. Task cards for the build agent
Do one card at a time, in order. A card is done only when its done test passes and its
evidence file is saved and committed. Commit after every card and tag it ( git tag M1 ).
Paths use the layout in section 10. Commands marked VERIFY must be checked against
the real install before use.
M0. Environment (Sat).
Run wsl -l -v , ls -l /dev/kvm , source ~/qnx800/qnxsdp-env.sh , qcc -V . Save
the output in docs/evidence/M0-env.txt .
Write scripts/build.sh , scripts/deploy.sh  ( scp -P 2222 ),
scripts/run_qemu.sh  (own QEMU command, host forwards 2222 to 22 and 5555 to
5555).
Build and run a hello world on the guest.
Done test: ssh -p 2222 <user>@localhost uname -a  prints QNX 8.0; saved in
docs/evidence/M0-uname.txt .
M1. Engine, explorer, mutants (host only, Sat night).
Write layout/junction.json , tools/gen_layout.py  (generates
engine/layout_gen.h  with MASK , LAST , REQUIRED ), engine/engine.h ,
engine/engine.c , engine/engine_b.c , engine/crc32.c , tools/explore.c , ten
mutants, scripts/run_mutants.sh , a Makefile  with target check , and
.github/workflows/check.yml  running make check  on ubuntu-latest .
Done test: make check  exits 0, prints states=N transitions=M violations=0 , and
every mutant M01 to M10 is reported CAUGHT. Evidence: docs/evidence/M1-
explore.txt , docs/evidence/M1-mutants.txt .
M2. Channels on QNX (Sun morning). Go/no-go gate: Sun 10:00 IST.


## Page 23

Write native/ilk_ch/main.c  (name, receive, validate, engine_step , reply;
SIGUSR1/SIGUSR2 hooks under -DFAULT_HOOKS ) and tools/chtest.c  (QNX test
client that sends the same ilk_req_t  to both channels and compares).
Done test: on the guest, chtest  prints A==B  for 1,000 random requests from a fixed
seed. Evidence: docs/evidence/M2-chtest.txt . If this does not work by 10:00, ask in
the QNX Discord with the exact error and switch to fallback A in section 15 only if still
blocked at 14:00.
M3. Voter, safe state, supervisor (Sun afternoon).
Write native/ilk_vote/main.c  (modes B3, round, timeout, epoch, histogram),
native/ilk_vote/resmgr.c  ( /dev/interlock ), native/sup/main.c , and a
tools/votetest.c  that plays a scripted input sequence.
Done test: with votetest , a normal sequence stays NORMAL; slay -9 ilk_b  gives
SAFE with fault code 9 or 3 within one round; slay -s SIGUSR1 ilk_b  gives
MISMATCH; slay -s SIGUSR2 ilk_a  gives TIMEOUT_A; reset  restores NORMAL
after 5 matching rounds. Evidence: docs/evidence/M3-faults.txt .
M4. Bridge, simulator, view (Sun night).
native/ilk_io/main.c : TCP server on 5555, line protocol from B2, malformed
handling, bridge-to-voter messages.
host/sim.py  (standard library only): sections T1, T2, J, T3 of 2 s traversal each; two
trains that wait in an unmodelled approach zone before their signal and enter the first
section when the signal is green; point travel time 2 s ( point_det  is 0 while moving);
sends IN  every 50 ms; treats a missing OUT  for 150 ms as all signals red; serves
http://localhost:8080  (inline SVG of the junction, signal colours, route locks,
mode, last fault, round-time stats from CMD stats ; light and dark colours).
Script format host/scenarios/*.json : {"name":"F1","duration":60,"events":
[{"t":5,"type":"request","route":1},
{"t":9,"type":"ghost","section":"J","for":3}, {"t":12,"type":"malformed"},
{"t":20,"type":"cmd","text":"reset"}]} .
Dispatcher: --dispatcher fuzz --seed N  issues random route requests every 0.5 to
3 s including conflicting ones.
Observer (inside sim.py , independent of the guest): O1 never both signals green; O2
never green while a section of that route is occupied (ground truth); O3 point_cmd
never changes while a route is locked; O4 two trains never occupy the same section;
O5 mode SAFE implies no green. Violations are counted and printed.
Done test: python3 host/sim.py --script host/scenarios/F0.json  runs a full
cycle of both trains through the junction with zero observer violations. Evidence:
docs/evidence/M4-F0.txt  and a screenshot docs/evidence/M4-view.png .


## Page 24

M5. Scenarios and report (Mon morning). Write scripts/scenarios.sh  and
host/report.py ; run F0 to F7 (catalogue in B5); generate docs/evidence/report.html
(inline SVG, no CDN) with the scenario table, round-time histogram and explorer and
mutant results.
M5b. QPP stretch (90-minute box, only if M5 is done before 11:00 Mon). Fetch the official
QPP repository with a script (do not copy it), build it on the guest, define a small rail signal
catalog JSON, and make the voter publish committed outputs into it. If it is not working at
the end of the box, delete the work and say nothing about QPP in the submission except
in "future work".
M6. Documentation (Mon midday). README.md  (what it is, QNX SDP 8.0, QEMU x86_64,
qcc -Vgcc_ntox86_64 , step-by-step reproduction, evidence map table from section 14,
honest limits, AI-assistance disclosure, credit for any upstream), CODELAB.md  (section 16;
check the format the official qnx/codelabs  repository uses and match it, VERIFY),
docs/architecture.md , docs/safety-case.md  (properties, method, limits, what is not
claimed).
M7. Video and submit (Mon afternoon). Record the video from section 13; upload to
YouTube as public; fill the Devpost form; verify the checklist in section 14; submit by 20:00
IST. Feature freeze Mon 12:00 IST.
B5. Test and evidence catalogue, and the agent's working rules
Tests. Each test has one command, one pass criterion and one evidence file under
docs/evidence/ . Save the raw terminal output, never a summary written by hand.
ID
Where
Command
Pass criterion
Evidence
H1
host
make check
explorer violations=0 ;
A/B equal; all 10 mutants
CAUGHT
M1-explore.txt ,
M1-mutants.txt
T2
guest
chtest
A==B  on 1,000 seeded
requests
M2-chtest.txt
T3
guest
votetest
modes and fault codes
as in card M3
M3-faults.txt
F0
host +
guest
scripts/scenarios.sh
F0
both trains pass both
routes; mode NORMAL
throughout; faults=0 ;
observer violations 0
F0.txt


## Page 25

ID
Where
Command
Pass criterion
Evidence
F1
host +
guest
scripts/scenarios.sh
F1
slay -9 ilk_b  while S1
is green: SAFE within
one round with fault 9 or
3; all signals red; sup
logs respawn with
epoch 2 and
recovery_us ; after the
train clears, reset
returns NORMAL
F1.txt , F1-
slog2.txt
F2
host +
guest
scripts/scenarios.sh
F2
slay -s SIGUSR2
ilk_a : fault
TIMEOUT_A, SAFE,
reset restores
F2.txt
F3
host +
guest
scripts/scenarios.sh
F3
slay -s SIGUSR1
ilk_b : fault MISMATCH,
SAFE; no green was
ever output with the
corrupted value
(observer O2 and O5
clean)
F3.txt
F4
host +
guest
scripts/scenarios.sh
F4
ghost occupancy on J
while S1 is green: S1 red
on the next round, route
stays locked, mode
stays NORMAL (it is an
input, not a fault), signal
does not re-clear,
reset  with all sections
free clears the route
F4.txt
F5
host +
guest
scripts/scenarios.sh
F5
both routes requested
together: exactly one
locked, never both
green
F5.txt
F6
host +
guest
scripts/scenarios.sh
F6
F0 repeated with hog
at priority 20 for 60 s: no
fault events; p50, p99
and max round times
recorded and compared
with F0
F6.txt , F6-
hist.csv


## Page 26

Report. host/report.py  writes docs/evidence/report.html  from these files. The
README links to every evidence file and the video shows at least H1, F1, F3 and F6.
Working rules for the coding agent.
1. Read this whole document before writing code. Part B wins over Part A.
2. Work on one card at a time. Do not start the next card until the done test passes and
the evidence file is committed.
3. Never invent a QNX API. Before using any QNX function, grep
$QNX_TARGET/usr/include  for its declaration and record the verified signature in
docs/qnx-apis.md . Every item marked VERIFY in this document must be recorded
there too.
4. engine/  stays pure C11: no QNX headers, no globals, no heap, no time, no I/O.
5. Never weaken a safety property, edit the explorer, or change a mutant to make a test
pass. If a property fails, show the counterexample and fix the engine.
6. Never claim a test passed unless it ran and its output is saved. Show real compiler and
test output in every report to the user.
7. Every function that can fail returns an error that is checked. Unknown or malformed
input means the safe state.
8. Keep each source file under 300 lines. Comment every QNX-specific call with what it
does.
9. Use only code written for this project. Do not copy or fork any other entrant's
repository. Fetch upstream QNX code by script and credit it.
10. No real data, no secrets, no trademarks or copyrighted music in the repository or
video.
11. Make small commits with clear messages. Tag each finished card ( M1  to M7 ).
Stop and ask the user (do not guess) when: a VERIFY item cannot be confirmed from the
headers or docs; a card's done test fails twice after a fix attempt; a change would alter a
type, message or property in this document; the QNX image or install differs from section
ID
Where
Command
Pass criterion
Evidence
F7
host +
guest
scripts/scenarios.sh
F7
10-minute fuzz soak ( --
dispatcher fuzz --
seed 7 ), one random
injected fault each 60 s
with automatic reset:
observer violations 0
and every injected fault
produced a SAFE entry
F7.txt


## Page 27

9; or time is short and a cut is needed (the cut order is in section 15).
What the user does by hand: record the video, upload it to YouTube, fill and submit the
Devpost form, and make the repository public.
