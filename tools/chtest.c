#include "ilk_ch/protocol.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>

#define REQUEST_COUNT 1000u
#define RANDOM_SEED UINT32_C(0x5EED1234)

static const uint8_t route_mask[ROUTE_COUNT] = MASK;
static const uint8_t required_point[ROUTE_COUNT] = REQUIRED;

static uint32_t random_next(uint32_t *value)
{
    uint32_t result = *value;
    result ^= result << 13u;
    result ^= result >> 17u;
    result ^= result << 5u;
    *value = result;
    return result;
}

static void make_request(ilk_req_t *request, uint32_t sequence,
                         uint32_t *random_state)
{
    unsigned int route;
    unsigned int locked;
    uint32_t random_value;

    memset(request, 0, sizeof(*request));
    locked = random_next(random_state) % 3u;
    request->state.locked = (uint8_t)locked;
    if (locked == LOCK_R1) {
        request->state.point_cmd = required_point[0];
    } else if (locked == LOCK_R2) {
        request->state.point_cmd = required_point[1];
    } else {
        request->state.point_cmd =
            (uint8_t)(1u + (random_next(random_state) & 1u));
    }
    request->state.green =
        (uint8_t)(random_next(random_state) & request->state.locked);
    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((request->state.locked & (uint8_t)(1u << route)) != 0u) {
            request->state.seen[route] =
                (uint8_t)(random_next(random_state) & route_mask[route]);
        }
    }

    random_value = random_next(random_state);
    request->inputs.occ = (uint8_t)(random_value % 17u);
    request->inputs.point_det =
        (uint8_t)(random_next(random_state) % 4u);
    request->inputs.req = (uint8_t)(random_next(random_state) % 5u);
    request->inputs.reset = (uint8_t)(random_next(random_state) % 3u);
    request->inputs.valid =
        (uint8_t)((random_next(random_state) & 7u) == 0u ? 0u : 1u);
    request->magic = ILK_REQ_MAGIC;
    request->seq = sequence;
    request->epoch = 1u;
    request->crc = crc32_ieee(
        request, (uint32_t)offsetof(ilk_req_t, crc));
}

static int send_request(int coid, const ilk_req_t *request,
                        const char *channel, ilk_rep_t *reply)
{
    long result;

    memset(reply, 0, sizeof(*reply));
    result = MsgSend(coid, request, sizeof(*request), reply, sizeof(*reply));
    if (result != 0L) {
        if (result == -1L) {
            perror("MsgSend");
        } else {
            fprintf(stderr, "%s returned status %ld\n", channel, result);
        }
        return 0;
    }
    if (reply->magic != ILK_REP_MAGIC || reply->seq != request->seq ||
        reply->epoch != request->epoch ||
        reply->crc != crc32_ieee(reply, (uint32_t)offsetof(ilk_rep_t, crc))) {
        fprintf(stderr, "%s returned invalid reply for seq=%u\n", channel,
                (unsigned int)request->seq);
        return 0;
    }
    return 1;
}

static int expect_bad_message(int coid, const void *message, size_t length,
                              const char *case_name)
{
    ilk_rep_t reply;
    long result;

    errno = 0;
    result = MsgSend(coid, message, length, &reply, sizeof(reply));
    if (result == -1L && errno == EBADMSG) {
        return 1;
    }
    fprintf(stderr, "%s was not rejected with EBADMSG (result=%ld errno=%d)\n",
            case_name, result, errno);
    return 0;
}

static int malformed_requests_rejected(int coid)
{
    ilk_req_t request;
    ilk_req_t bad_magic;
    ilk_req_t bad_crc;
    uint8_t oversized[sizeof(ilk_req_t) + 1u];

    memset(&request, 0, sizeof(request));
    request.magic = ILK_REQ_MAGIC;
    request.seq = UINT32_C(0xFFFFFFFE);
    request.epoch = 1u;
    request.inputs.valid = 1u;
    request.crc = crc32_ieee(
        &request, (uint32_t)offsetof(ilk_req_t, crc));

    bad_magic = request;
    bad_magic.magic ^= 1u;
    bad_magic.crc = crc32_ieee(
        &bad_magic, (uint32_t)offsetof(ilk_req_t, crc));
    bad_crc = request;
    bad_crc.crc ^= 1u;
    memcpy(oversized, &request, sizeof(request));
    oversized[sizeof(request)] = 0u;

    return expect_bad_message(coid, &bad_magic, sizeof(bad_magic),
                              "bad magic") &&
           expect_bad_message(coid, &bad_crc, sizeof(bad_crc), "bad CRC") &&
           expect_bad_message(coid, &request, sizeof(request) - 1u,
                              "short message") &&
           expect_bad_message(coid, oversized, sizeof(oversized),
                              "oversized message");
}

int main(void)
{
    int channel_a = name_open("tracklock/ch_a", 0);
    int channel_b;
    uint32_t random_state = RANDOM_SEED;
    unsigned int index;
    int result = 1;

    if (channel_a == -1) {
        perror("name_open tracklock/ch_a");
        return 1;
    }
    channel_b = name_open("tracklock/ch_b", 0);
    if (channel_b == -1) {
        perror("name_open tracklock/ch_b");
        if (name_close(channel_a) == -1) {
            perror("name_close tracklock/ch_a");
        }
        return 1;
    }

    for (index = 0u; index < REQUEST_COUNT; ++index) {
        ilk_req_t request;
        ilk_rep_t reply_a;
        ilk_rep_t reply_b;

        make_request(&request, index + 1u, &random_state);
        if (!send_request(channel_a, &request, "ilk_a", &reply_a) ||
            !send_request(channel_b, &request, "ilk_b", &reply_b)) {
            goto done;
        }
        if (memcmp(&reply_a, &reply_b, sizeof(reply_a)) != 0) {
            fprintf(stderr, "A/B mismatch at seq=%u\n", index + 1u);
            goto done;
        }
    }
    if (!malformed_requests_rejected(channel_a) ||
        !malformed_requests_rejected(channel_b)) {
        goto done;
    }
    printf("A==B requests=%u seed=0x%08X malformed_rejected=8\n",
           REQUEST_COUNT, RANDOM_SEED);
    result = 0;

done:
    if (name_close(channel_b) == -1) {
        perror("name_close tracklock/ch_b");
        result = 1;
    }
    if (name_close(channel_a) == -1) {
        perror("name_close tracklock/ch_a");
        result = 1;
    }
    return result;
}
