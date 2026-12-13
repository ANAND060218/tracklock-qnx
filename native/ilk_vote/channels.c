#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "core.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

#define ROUND_TIMEOUT_NS UINT64_C(12000000)

static int channel_coid[2] = {-1, -1};

static int control_lock(vote_control_t *control)
{
    int error = pthread_mutex_lock(&control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_lock");
        return 0;
    }
    return 1;
}

static void control_unlock(vote_control_t *control)
{
    int error = pthread_mutex_unlock(&control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_unlock");
    }
}

static uint8_t query_channel(unsigned int index, ilk_req_t *request,
                             ilk_rep_t *reply, uint32_t expected_epoch)
{
    const char *name = index == 0u ? "tracklock/ch_a" : "tracklock/ch_b";
    uint8_t timeout_fault = index == 0u ? FAULT_TIMEOUT_A : FAULT_TIMEOUT_B;
    uint8_t down_fault = index == 0u ? FAULT_CHANNEL_DOWN_A :
                                      FAULT_CHANNEL_DOWN_B;
    uint64_t timeout_ns = ROUND_TIMEOUT_NS;
    uint64_t cycles_per_second = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    uint64_t started;
    long result;
    struct sigevent timeout_event;

    if (channel_coid[index] == -1) {
        channel_coid[index] = name_open(name, 0);
        if (channel_coid[index] == -1) {
            return down_fault;
        }
    }
    request->epoch = expected_epoch;
    request->crc = crc32_ieee(
        request, (uint32_t)offsetof(ilk_req_t, crc));
    memset(reply, 0, sizeof(*reply));
    if (cycles_per_second == 0u) {
        return FAULT_NOT_READY;
    }
    started = ClockCycles();
    memset(&timeout_event, 0, sizeof(timeout_event));
    timeout_event.sigev_notify = SIGEV_UNBLOCK;
    if (TimerTimeout(CLOCK_MONOTONIC,
                     _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                     &timeout_event, &timeout_ns, NULL) == -1) {
        perror("TimerTimeout");
        return timeout_fault;
    }
    result = MsgSend(channel_coid[index], request, sizeof(*request),
                     reply, sizeof(*reply));
    if (result == 0L &&
        (ClockCycles() - started) * UINT64_C(1000000) /
            cycles_per_second > (ROUND_TIMEOUT_NS / 1000u)) {
        return timeout_fault;
    }
    if (result != 0L) {
        if (result == -1L && errno == ETIMEDOUT) {
            return timeout_fault;
        }
        if (result == -1L) {
            perror("MsgSend channel");
        }
        if (name_close(channel_coid[index]) == -1) {
            perror("name_close channel");
        }
        channel_coid[index] = -1;
        return down_fault;
    }
    if (reply->magic != ILK_REP_MAGIC ||
        reply->crc != crc32_ieee(
            reply, (uint32_t)offsetof(ilk_rep_t, crc))) {
        return FAULT_BAD_CRC;
    }
    if (reply->epoch != expected_epoch) {
        return FAULT_BAD_EPOCH;
    }
    if (reply->seq != request->seq) {
        return FAULT_MISMATCH;
    }
    return FAULT_NONE;
}

uint8_t voter_round(vote_control_t *control, uint32_t sequence,
                    const state_t *committed, const inputs_t *inputs,
                    state_t *next)
{
    ilk_req_t request;
    ilk_rep_t reply_a;
    ilk_rep_t reply_b;
    uint32_t epoch_a;
    uint32_t epoch_b;
    uint8_t fault;

    memset(&request, 0, sizeof(request));
    request.magic = ILK_REQ_MAGIC;
    request.seq = sequence;
    request.state = *committed;
    request.inputs = *inputs;
    if (!control_lock(control)) {
        return FAULT_NOT_READY;
    }
    epoch_a = control->expected_epoch[0];
    epoch_b = control->expected_epoch[1];
    control_unlock(control);
    fault = query_channel(0u, &request, &reply_a, epoch_a);
    if (fault != FAULT_NONE) {
        return fault;
    }
    fault = query_channel(1u, &request, &reply_b, epoch_b);
    if (fault != FAULT_NONE) {
        return fault;
    }
    if (memcmp(&reply_a.next, &reply_b.next, sizeof(reply_a.next)) != 0 ||
        memcmp(&reply_a.outputs, &reply_b.outputs,
               sizeof(reply_a.outputs)) != 0) {
        return FAULT_MISMATCH;
    }
    *next = reply_a.next;
    return FAULT_NONE;
}
