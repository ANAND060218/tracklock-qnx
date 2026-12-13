# Verified QNX APIs

Checked against QNX SDP 8.0 x86_64 headers in
`D:\qnx800\target\qnx\usr\include` before implementing M2.

From `sys/dispatch.h`:

```c
name_attach_t *name_attach(dispatch_t *dpp, const char *path, unsigned flags);
int name_detach(name_attach_t *attach, unsigned flags);
int name_open(const char *name, int flags);
int name_close(int fd);
```

`name_attach_t` contains the server channel id in its `chid` field.

From `sys/neutrino.h`:

```c
long MsgSend(int coid, const void *smsg, _Sizet sbytes,
             void *rmsg, _Sizet rbytes);
rcvid_t MsgReceive(int chid, void *msg, _Sizet bytes,
                   struct _msg_info *info);
int MsgReply(rcvid_t rcvid, long status, const void *msg, _Sizet bytes);
int MsgError(rcvid_t rcvid, int err);
```

On the x86_64 target, `_msg_info` resolves to `_msg_info64`. QNX 8.0's
`MsgReceive()` documentation says the number of bytes copied is the minimum of
the sender and receiver buffer sizes. `_msg_info.srcmsglen` retains the sender's
original message length, while `msglen` reports the number received. The
channel checks both before reading fields or invoking an engine, so oversized
messages truncated to the receive buffer are still rejected. `MsgError` is
used with `EBADMSG` for bad-size, bad-magic, or bad-CRC requests.

Reference: [QNX 8.0 MsgReceive()](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgreceive.html) and
[_msg_info](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/_msg_info.html).

## M3 voter, device and supervisor

From `sys/neutrino.h`:

```c
int ConnectAttach(_Uint32t node, pid_t pid, int chid, unsigned index,
                  int flags);
int ConnectDetach(int coid);
int TimerTimeout(clockid_t id, _Uint32t flags,
                 const struct sigevent *notify, const _Uint64t *ntime,
                 _Uint64t *otime);
```

The voter uses a side-channel connection to its name-attach channel as the
destination for the periodic timer pulse. `TimerTimeout` bounds each
synchronous channel send to 12 ms. It uses `MsgReceive()` to multiplex timer
pulses and input messages on the same channel; pulse deliveries have `rcvid`
zero. The cycle timestamp is sampled before `TimerTimeout()`, which is placed
immediately before `MsgSend()` because the timeout applies only to the next
kernel call made by that thread.

From `time.h` and `sys/syspage.h`:

```c
int timer_create(clockid_t clock_id, struct sigevent *event,
                 timer_t *timer_id);
int timer_settime(timer_t timer_id, int flags,
                  const struct itimerspec *value,
                  struct itimerspec *old_value);
int timer_delete(timer_t timer_id);
_Uint64t ClockCycles(void);
```

`SYSPAGE_ENTRY(qtime)->cycles_per_sec` converts `ClockCycles()` deltas into
microseconds. The voter uses `timer_create`/`timer_settime` for a 50 ms
staleness pulse and checks the `ClockCycles()` age of the last valid input
before declaring it stale. This avoids treating timer pulses queued during a
slow channel round as elapsed periods.

From `sys/dispatch.h`, `sys/iofunc.h`, and `sys/resmgr.h`:

```c
dispatch_t *dispatch_create(void);
dispatch_context_t *dispatch_context_alloc(dispatch_t *dpp);
dispatch_context_t *dispatch_block(dispatch_context_t *ctp);
int dispatch_handler(dispatch_context_t *ctp);
int dispatch_destroy(dispatch_t *dpp);
int resmgr_attach(dispatch_t *dpp, resmgr_attr_t *attr, const char *path,
                  enum _file_type file_type, unsigned flags,
                  const resmgr_connect_funcs_t *connect_funcs,
                  const resmgr_io_funcs_t *io_funcs,
                  RESMGR_HANDLE_T *handle);
void iofunc_func_init(unsigned nconnect, resmgr_connect_funcs_t *connect,
                      unsigned nio, resmgr_io_funcs_t *io);
void iofunc_attr_init(iofunc_attr_t *attr, mode_t mode,
                      iofunc_attr_t *default_attr,
                      struct _client_info *info);
int iofunc_read_verify(resmgr_context_t *ctp, io_read_t *msg,
                       iofunc_ocb_t *ocb, int *nonblock);
int iofunc_write_verify(resmgr_context_t *ctp, io_write_t *msg,
                        iofunc_ocb_t *ocb, int *nonblock);
ssize_t resmgr_msgread(resmgr_context_t *ctp, void *msg, size_t size,
                       size_t offset);
```

The QNX image denies an unprivileged `resmgr_attach()` to `/dev/interlock`
with `EPERM`; the voter therefore needs the image's authorized elevated
launcher. It assigns the created device to the `qnxuser` account for normal
operator reads and reset writes.

From `spawn.h`:

```c
int posix_spawn(pid_t *pid, const char *path,
                const posix_spawn_file_actions_t *file_actions,
                const posix_spawnattr_t *attributes,
                char *const argv[], char *const envp[]);
```

From `pthread.h` and `sched.h`:

```c
int pthread_setschedparam(pthread_t thread, int policy,
                          const struct sched_param *param);
```

The voter, channels, and supervisor call `pthread_setschedparam()` on their
main thread to set `SCHED_FIFO` priorities 55, 50, and 40, respectively. The
resource-manager thread inherits the voter thread's scheduling parameters.

## M5 timing and load evidence

Verified in the QNX SDP 8.0 x86_64 headers
`D:\qnx800\target\qnx\usr\include\x86_64\neutrino.h` and
`D:\qnx800\target\qnx\usr\include\sys\syspage.h`:

```c
static __inline _Uint64t ClockCycles(void);
struct qtime_entry {
    _Uint64t cycles_per_sec;
    /* additional fields */
};
#define SYSPAGE_ENTRY(__field) (_SYSPAGE_ENTRY(_syspage_ptr, __field))
```

`ClockCycles()` returns the x86_64 timestamp counter; the voter and the
priority-20 F6 load use `SYSPAGE_ENTRY(qtime)->cycles_per_sec` to convert
elapsed cycles. The supervisor uses the same conversion to log channel
`recovery_us`. These are diagnostic timings under QEMU TCG, not deadlines or
certification evidence.

The supervisor checks the `posix_spawn()` return code, waits with
`waitpid(-1, ...)`, advances the corresponding channel epoch, and writes the
new epoch to `/dev/interlock`.
