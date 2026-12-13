# TrackLock coding rules

Read `SPEC.md` fully. Implement one milestone at a time and do not start a later
milestone until the previous acceptance test passes and its evidence is saved.

Target: QNX SDP 8.0, x86_64, QEMU. QNX toolchain: `qcc -Vgcc_ntox86_64`.
Host language: Python 3. Engine language: portable C11.

- Never invent a QNX API. Verify declarations under `$QNX_TARGET/usr/include`
  and record verified signatures in `docs/qnx-apis.md`.
- `engine/` is pure C11: no QNX headers, globals, heap, time, or I/O.
- Check every fallible function result. Unknown or malformed input must be safe.
- Keep each source file under 300 lines. Explain QNX-specific calls inline.
- Run the required build and tests after each card. Save actual command output in
  `docs/evidence/`; never claim a test passed unless it ran.
- Never weaken a safety property or edit the explorer to make a test pass. Show
  counterexamples and fix the engine.
- Use only code written for this project. Disclose AI assistance honestly.
- Do not claim railway safety certification or SIL 4 compliance.
