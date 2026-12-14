#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "core.h"
#include "protocol.h"
#include "realtime.h"
#include "tracklock_log.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>

#define PULSE_CODE_ROUND (_PULSE_CODE_MINAVAIL + 17)

static int parse_epoch(const char *text, uint32_t *epoch)
{
    char *end;
    unsigned long value;

    if (text[0] < '0' || text[0] > '9') {
        return 0;
    }
    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || value == 0ul ||
        value > UINT32_MAX) {
        return 0;
    }
    *epoch = (uint32_t)value;
    return 1;
}

int main(int argc, char **argv)
{
    vote_control_t control;
    voter_core_t voter;
    uint32_t expected_epoch[2] = {1u, 1u};
    name_attach_t *attach;
    struct sigevent event;
    struct itimerspec timer_spec;
    timer_t timer;
    int pulse_coid;
    uint64_t last_input_cycles = 0u;
    /* QNX qtime supplies the counter frequency used for stale-input age. */
    uint64_t cycles_per_second = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    int received_input = 0;
    int stale_reported = 0;
    int resmgr_started = 0;
    int result = 1;
    uint32_t prev_mode = VOTE_INIT;
    uint32_t prev_fault = 0u;

    if ((argc != 1 && argc != 3) ||
        (argc == 3 &&
         (!parse_epoch(argv[1], &expected_epoch[0]) ||
          !parse_epoch(argv[2], &expected_epoch[1])))) {
        fprintf(stderr, "usage: %s [epoch_a epoch_b]\n", argv[0]);
        return 2;
    }
    if (!tracklock_set_fifo_priority(55)) {
        return 1;
    }
    if (cycles_per_second == 0u) {
        fprintf(stderr, "SYSPAGE qtime cycles_per_sec is zero\n");
        return 1;
    }
    memset(&control, 0, sizeof(control));
    if (pthread_mutex_init(&control.mutex, NULL) != 0) {
        perror("pthread_mutex_init");
        return 1;
    }
    control.mode = VOTE_INIT;
    control.expected_epoch[0] = expected_epoch[0];
    control.expected_epoch[1] = expected_epoch[1];
    voter_core_init(&voter, &control);
    if (!interlock_resmgr_start(&control)) {
        goto cleanup;
    }
    resmgr_started = 1;
    attach = name_attach(NULL, ILK_VOTER_NAME, 0u);
    if (attach == NULL) {
        perror("name_attach voter");
        goto cleanup;
    }
    pulse_coid = ConnectAttach(0, 0, attach->chid, _NTO_SIDE_CHANNEL, 0u);
    if (pulse_coid == -1) {
        perror("ConnectAttach voter pulse");
        (void)name_detach(attach, 0u);
        goto cleanup;
    }
    SIGEV_PULSE_INIT(&event, pulse_coid, SIGEV_PULSE_PRIO_INHERIT,
                     PULSE_CODE_ROUND, 0);
    if (timer_create(CLOCK_MONOTONIC, &event, &timer) == -1) {
        perror("timer_create");
        (void)ConnectDetach(pulse_coid);
        (void)name_detach(attach, 0u);
        goto cleanup;
    }
    memset(&timer_spec, 0, sizeof(timer_spec));
    timer_spec.it_value.tv_nsec = 50000000L;
    timer_spec.it_interval.tv_nsec = 50000000L;
    if (timer_settime(timer, 0, &timer_spec, NULL) == -1) {
        perror("timer_settime");
        (void)timer_delete(timer);
        (void)ConnectDetach(pulse_coid);
        (void)name_detach(attach, 0u);
        goto cleanup;
    }
    printf("ilk_vote attached name=%s device=/dev/interlock\n",
           ILK_VOTER_NAME);
    fflush(stdout);
    tracklock_slog_init("tracklock_vote");
    tracklock_slog(SLOG2_INFO,
                   "ilk_vote started epoch_a=%u epoch_b=%u",
                   expected_epoch[0], expected_epoch[1]);

    for (;;) {
        union {
            ilk_in_t input;
            struct _pulse pulse;
        } message;
        struct _msg_info info;
        rcvid_t rcvid;

        memset(&message, 0, sizeof(message));
        rcvid = MsgReceive(attach->chid, &message, sizeof(message), &info);
        if (rcvid == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("MsgReceive voter");
            break;
        }
        if (rcvid == 0) {
            if (message.pulse.code == PULSE_CODE_ROUND && received_input &&
                !stale_reported &&
                /* QNX cycle age avoids counting pulses queued during a round. */
                ClockCycles() - last_input_cycles >=
                    cycles_per_second * 3u / 20u) {
                voter_core_stale(&voter);
                stale_reported = 1;
                tracklock_slog(SLOG2_WARNING,
                               "stale input watchdog triggered -> SAFE");
            }
            continue;
        }
        if (info.msglen != (ssize_t)sizeof(message.input) ||
            info.srcmsglen != (ssize_t)sizeof(message.input) ||
            message.input.magic != ILK_IN_MAGIC ||
            message.input.crc != crc32_ieee(
                &message.input, (uint32_t)offsetof(ilk_in_t, crc))) {
            if (MsgError(rcvid, EBADMSG) == -1) {
                perror("MsgError voter");
            }
            voter_core_malformed(&voter);
            tracklock_slog(SLOG2_WARNING,
                           "malformed input frame -> SAFE");
            continue;
        }
        received_input = 1;
        /* Record the QNX cycle counter only for a valid input message. */
        last_input_cycles = ClockCycles();
        stale_reported = 0;
        {
            ilk_out_t output;
            if (!voter_core_process(&voter, &message.input, &output)) {
                (void)MsgError(rcvid, EIO);
                continue;
            }
            if (output.mode != prev_mode || output.fault != prev_fault) {
                tracklock_slog(
                    output.mode == VOTE_SAFE ? SLOG2_ERROR : SLOG2_INFO,
                    "mode=%u fault=%u seq=%u green=%u locked=%u pt=%u",
                    output.mode, output.fault, output.seq,
                    output.green, output.locked, output.point_cmd);
                prev_mode = output.mode;
                prev_fault = output.fault;
            }
            if (MsgReply(rcvid, 0L, &output, sizeof(output)) == -1) {
                perror("MsgReply voter");
            }
        }
    }
    if (timer_delete(timer) == -1) {
        perror("timer_delete");
    }
    if (ConnectDetach(pulse_coid) == -1) {
        perror("ConnectDetach voter pulse");
    }
    if (name_detach(attach, 0u) == -1) {
        perror("name_detach voter");
    }
    result = 1;

cleanup:
    if (!resmgr_started && pthread_mutex_destroy(&control.mutex) != 0) {
        perror("pthread_mutex_destroy");
        result = 1;
    }
    return result;
}
