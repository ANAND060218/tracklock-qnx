# TrackLock safety case (demonstration only)

## Status and intended use

This document records the safety argument for the TrackLock hackathon
prototype. It is not a safety certification, hazard analysis, railway
operational approval, or evidence of EN 50126/50128/50129 compliance or SIL 4.
Do not connect this software to railway equipment.

The claim is limited to the defined finite engine model and the recorded
simulation/QNX guest runs. The QNX target is an x86_64 QEMU guest under TCG;
the host simulator supplies all occupancy and point-detection inputs. There
are no field sensors, real trains, railway data, or safety-rated output
devices.

## Top-level claim

**C0 — In the modeled junction and exercised test environment, TrackLock
rejects conflicting or invalid decisions and drives simulated signals to
red when the voter detects a fault.**

This is supported by the finite engine checks, planted mutants, QNX protocol
and fault tests, and host-side observers. It does not establish that the
software is safe for real railway operation.

## Claims, arguments, and evidence

| Claim | Argument | Evidence |
|---|---|---|
| C1: The engine does not grant both conflicting routes. | P1 is checked on every explored transition and boundary-state transition; route selection gives R1 priority when both requests are present and neither route is locked. | [M1-explore.txt](evidence/M1-explore.txt): 20 reachable states, 15,380 transitions, 34 boundary states, 26,146 boundary transitions, zero violations. [M1-mutants.txt](evidence/M1-mutants.txt): M01-M10 caught. [F5.txt](evidence/F5.txt): simultaneous requests. |
| C2: In the model, green requires a route lock, clear route sections, and point detection in the required position. | P2-P4 are checked across the explorer's transition/input space. The engine reverts green if occupancy is detected or point detection no longer matches. | [M1-explore.txt](evidence/M1-explore.txt), [F0.txt](evidence/F0.txt), [F4.txt](evidence/F4.txt), and the observer results in [F7.txt](evidence/F7.txt). |
| C3: Invalid input and voter-detected channel faults do not produce a green output in SAFE. | The engine makes green red for invalid input; the voter enters latched SAFE for rejected, malformed, timed-out, stale, or disagreeing rounds and sets output green to zero. | [M3-faults.txt](evidence/M3-faults.txt), [F1.txt](evidence/F1.txt), [F2.txt](evidence/F2.txt), [F3.txt](evidence/F3.txt), and [F7.txt](evidence/F7.txt). |
| C4: A route is not released merely because its request disappeared or a section became momentarily clear. | The engine remembers route occupancy and releases after the route's last section T3 has been observed occupied and all route sections are clear; an unused red route can be cancelled before a train is admitted. | [M1-explore.txt](evidence/M1-explore.txt), [M1-mutants.txt](evidence/M1-mutants.txt), and [F4.txt](evidence/F4.txt). |
| C5: A detected channel restart cannot silently reuse the old channel epoch. | The supervisor increments the restarted channel epoch and updates the voter's expected epoch; channel replies carry sequence, epoch, and CRC fields. | [M3-faults.txt](evidence/M3-faults.txt) and [F1-slog.txt](evidence/F1-slog.txt). |
| C6: Reset is an explicit operator action, not an automatic clearing of SAFE. | Reset is accepted only with empty modeled occupancy and five matching valid rounds. A new fault clears pending reset. | [M3-faults.txt](evidence/M3-faults.txt), [F1.txt](evidence/F1.txt), and [F4.txt](evidence/F4.txt). |
| C7: The finite engine checker is sensitive to representative rule regressions. | Ten small mutations are applied to the engine and each must produce a caught counterexample. | [M1-mutants.txt](evidence/M1-mutants.txt), [M5-host-check.txt](evidence/M5-host-check.txt). |
| C8: The documented F6 load run completed with no voter fault. | A priority-20 load process ran for 60 seconds; the report records the round-time histogram and F0 comparison. | [F6.txt](evidence/F6.txt), [F6-hist.csv](evidence/F6-hist.csv), [F6-comparison.txt](evidence/F6-comparison.txt). |

## Test evidence summary

- Host explorer: `states=20`, `transitions=15380`, `violations=0`,
  `boundary_states=34`, `boundary_transitions=26146`, `ab_equal=yes`.
- Mutation suite: all ten mutants M01-M10 were caught.
- QNX channel test: 1,000 deterministic requests agreed; eight malformed
  messages were rejected.
- M3 voter tests exercised mismatch, timeout, channel-down and reset recovery.
- F0-F7 are saved as raw terminal results. All recorded host observer
  violation counts are zero. F4's general train-completion flag is false,
  while its ghost hold/reset checks passed.
- F7 ran 600 seconds with seed 7 and ten scheduled injections. The log contains
  eleven SAFE fault entries because an additional TIMEOUT_B event occurred
  near 484 seconds; the extra event remains in the raw evidence.
- The recorded four-vCPU F6 run had F0/F6 p50 = 512/256 us, p99 =
  2048/2048 us, and max = 4310/11932 us. A prior two-vCPU load run timed out.
  QEMU TCG timing is noisy and does not demonstrate a hard real-time bound.

The offline [M5 report](evidence/report.html) is generated from the saved
scenario and proof evidence. The report's F4 `completed` field describes the
generic script's train-completion condition; it does not replace the explicit
F4 ghost hold/reset assertions.

## Assumptions and limitations

1. **Modeled inputs:** Occupancy and point detection are supplied by Python.
   The safety case does not cover sensor failure, stale physical track-circuit
   data, wiring, actuators, or proving that a real point moved.
2. **Finite model only:** The explorer proves properties only for the engine
   implementation, enumerated input values, reachable state space, and
   explicitly selected boundary states. It does not verify QNX kernel code,
   all process interleavings, memory corruption, compiler correctness, or the
   entire system.
3. **Common-mode risk:** Both engines implement the same specification and
   were written within the same project. Their implementation differences
   are diversity-light; the voter cannot detect a shared design error.
4. **Simplified release model:** The state remembers which route sections
   have been occupied and requires T3 to have been occupied before releasing
   when all route sections are clear. This is not a complete sequential
   track-circuit, train-integrity, or railway route-release model.
5. **Communication and timing:** CRC32, sequence and epoch checks detect
   selected message errors; CRC32 is not authentication. QNX timing under
   QEMU TCG is not a real-time guarantee. F6's 2-vCPU timeout demonstrates
   environment sensitivity.
6. **Fault coverage:** Fault injection exercises selected process and input
   failures. It does not establish coverage of all hardware faults,
   Byzantine behavior, power loss, or common-mode faults.
7. **Logging:** The build records process output and a recovery text log; it
   `ilk_vote` and `sup` now emit structured events to QNX `slog2`
   (`tracklock_vote`, `tracklock_sup`), while M0–M6 evidence captures predate
   `slog2` integration. M3 evidence also contains a
   `dispatch_handler` warning whose origin was not established.
8. **Operational controls:** `/dev/interlock` epoch writes are trusted within
   the guest account configuration; this prototype does not implement a
   production authorization model.

## Conclusion

The evidence supports a bounded demonstration that the specified engine
rules are exhaustively checked within their model and that selected QNX
fault scenarios drive the simulator to restrictive outputs. It does not
support deployment, certification, or a claim that all real railway hazards
are controlled.
