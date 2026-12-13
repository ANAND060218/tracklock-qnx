#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "protocol.h"
#include "realtime.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/types.h>
#include <signal.h>
#include <time.h>

#if defined(CHANNEL_A) == defined(CHANNEL_B)
#error "Build with exactly one of CHANNEL_A or CHANNEL_B"
#endif

#if defined(CHANNEL_A)
#define CHANNEL_NAME "tracklock/ch_a"
#define CHANNEL_LABEL "ilk_a"
#else
#define CHANNEL_NAME "tracklock/ch_b"
#define CHANNEL_LABEL "ilk_b"
#endif

#ifdef FAULT_HOOKS
static volatile sig_atomic_t flip_next_reply;
static volatile sig_atomic_t stall_next_reply;

static void fault_signal(int signal_number)
{
#if defined(CHANNEL_B)
    if (signal_number == SIGUSR1) {
        flip_next_reply = 1;
    }
#endif
#if defined(CHANNEL_A)
    if (signal_number == SIGUSR2) {
        stall_next_reply = 1;
    }
#endif
}

static int install_fault_hooks(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = fault_signal;
    if (sigemptyset(&action.sa_mask) == -1) {
        perror("sigemptyset");
        return 0;
    }
#if defined(CHANNEL_B)
    if (sigaction(SIGUSR1, &action, NULL) == -1) {
        perror("sigaction SIGUSR1");
        return 0;
    }
#endif
#if defined(CHANNEL_A)
    if (sigaction(SIGUSR2, &action, NULL) == -1) {
        perror("sigaction SIGUSR2");
        return 0;
    }
#endif
    return 1;
}
#endif

static int parse_epoch(const char *text, uint32_t *epoch)
{
    char *end;
    unsigned long value;

    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || text[0] == '\0' || *end != '\0' ||
        value == 0ul || value > UINT32_MAX) {
        return 0;
    }
    *epoch = (uint32_t)value;
    return 1;
}

static int reject_request(rcvid_t rcvid)
{
    if (MsgError(rcvid, EBADMSG) == -1) {
        perror("MsgError");
        return 0;
    }
    return 1;
}

static int request_is_valid(const ilk_req_t *request)
{
    return request->magic == ILK_REQ_MAGIC &&
           request->crc == crc32_ieee(
               request, (uint32_t)offsetof(ilk_req_t, crc));
}

static void calculate_reply(const ilk_req_t *request, uint32_t channel_epoch,
                            ilk_rep_t *reply)
{
    reply->magic = ILK_REP_MAGIC;
    reply->seq = request->seq;
    reply->epoch = channel_epoch;
#if defined(CHANNEL_A)
    engine_step(&request->state, &request->inputs, &reply->next,
                &reply->outputs);
#else
    engine_step_b(&request->state, &request->inputs, &reply->next,
                  &reply->outputs);
#endif
    reply->crc = crc32_ieee(reply, (uint32_t)offsetof(ilk_rep_t, crc));
}

int main(int argc, char **argv)
{
    name_attach_t *attach;
    uint32_t channel_epoch;

    if (argc != 2 || !parse_epoch(argv[1], &channel_epoch)) {
        fprintf(stderr, "usage: %s <positive-epoch>\n", argv[0]);
        return 2;
    }
    if (!tracklock_set_fifo_priority(50)) {
        return 1;
    }
#ifdef FAULT_HOOKS
    if (!install_fault_hooks()) {
        return 1;
    }
#endif
    attach = name_attach(NULL, CHANNEL_NAME, 0u);
    if (attach == NULL) {
        perror("name_attach");
        return 1;
    }
    printf("%s attached name=%s epoch=%u\n", CHANNEL_LABEL, CHANNEL_NAME,
           (unsigned int)channel_epoch);
    fflush(stdout);

    for (;;) {
        ilk_req_t request;
        ilk_rep_t reply;
        struct _msg_info info;
        rcvid_t rcvid;

        memset(&request, 0, sizeof(request));
        rcvid = MsgReceive(attach->chid, &request, sizeof(request), &info);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("MsgReceive");
            break;
        }
        if (rcvid == 0) {
            continue;
        }
        if (info.msglen != (ssize_t)sizeof(request) ||
            info.srcmsglen != (ssize_t)sizeof(request)) {
            (void)reject_request(rcvid);
            continue;
        }
        if (!request_is_valid(&request)) {
            (void)reject_request(rcvid);
            continue;
        }

        memset(&reply, 0, sizeof(reply));
        calculate_reply(&request, channel_epoch, &reply);
#ifdef FAULT_HOOKS
#if defined(CHANNEL_A)
        if (stall_next_reply != 0) {
            struct timespec delay = {0, 100000000L};
            stall_next_reply = 0;
            while (nanosleep(&delay, &delay) == -1 && errno == EINTR) {
            }
        }
#else
        if (flip_next_reply != 0) {
            flip_next_reply = 0;
            reply.outputs.green ^= 1u;
            reply.crc = crc32_ieee(
                &reply, (uint32_t)offsetof(ilk_rep_t, crc));
        }
#endif
#endif
        if (MsgReply(rcvid, 0L, &reply, sizeof(reply)) == -1) {
            perror("MsgReply");
        }
    }

    if (name_detach(attach, 0u) == -1) {
        perror("name_detach");
        return 1;
    }
    return 1;
}
