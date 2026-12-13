# TrackLock

TrackLock is a QNX 8.0 railway-junction interlocking proof-of-concept. The
current implementation scope is M0 (QEMU/SSH setup and QNX hello-world), M1
(portable C engine, exhaustive host-side exploration, and mutation tests), M2
(native QNX message channels), and M3 (the voter, safe-state handling, operator
device, and channel supervisor).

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
for target in ilk_a ilk_b ilk_vote sup votetest; do
  bash scripts/build.sh "$target"
  bash scripts/deploy.sh "build/$target"
done
```

In the QNX guest, start the supervisor, then the voter:

```sh
nohup /data/home/qnxuser/tracklock/bin/sup \
  </dev/null >/tmp/tracklock-sup.log 2>&1 &
nohup sudo -n /data/home/qnxuser/tracklock/bin/ilk_vote \
  </dev/null >/tmp/tracklock-vote.log 2>&1 &
/data/home/qnxuser/tracklock/bin/votetest script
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

See `docs/evidence/` for the saved M0-M3 test output. The original build
contract is in `SPEC.md`.
