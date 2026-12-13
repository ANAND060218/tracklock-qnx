# TrackLock

TrackLock is a QNX 8.0 railway-junction interlocking proof-of-concept. The
current implementation scope is M0 (QEMU/SSH setup and QNX hello-world), M1
(portable C engine, exhaustive host-side exploration, and mutation tests), and
M2 (native QNX message channels and their comparison test).

The two engines are diverse only at the implementation level; this is not
independent safety certification. TrackLock is a hackathon prototype, not a
certified railway interlocking, and makes no SIL claim.

The implementation adds one conservative fail-safe reversion to the build
contract: if point detection becomes wrong or unknown while a signal is green,
the signal is made red in that cycle. This is required to satisfy P4 as written;
the listed step-5 rule only mentions occupancy and otherwise permits a P4
counterexample.

## M0 environment

- Host: Windows 11 with WSL2 Ubuntu 24.04
- QNX guest: QNX SDP 8.0, x86_64 under QEMU 8.2.2
- Toolchain: QNX `qcc`, GCC 12.2.0, `gcc_ntox86_64`
- Accelerator: TCG; `/dev/kvm` is unavailable, so QEMU timing is noisy

From WSL, `bash scripts/build.sh` compiles the QNX hello-world binary using the
Windows-hosted QNX toolchain. `bash scripts/deploy.sh` copies it to the guest
over the forwarded SSH port. `bash scripts/run_qemu.sh` starts the guest with
SSH on host port 2222, the future bridge on port 5555, and the serial console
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

See `docs/evidence/` for the raw M0 and M1 test output. The original build
contract is in `SPEC.md`.
