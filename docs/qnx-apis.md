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
