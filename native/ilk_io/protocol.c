#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "bridge.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#define LINE_LIMIT 80u
#define VOTER_TIMEOUT_NS UINT64_C(30000000)

static void skip_spaces(const char **cursor)
{
    while (**cursor == ' ' || **cursor == '\t') {
        ++*cursor;
    }
}

static int parse_number(const char **cursor, uint32_t *value)
{
    const char *start;
    char *end;
    unsigned long long parsed;

    skip_spaces(cursor);
    start = *cursor;
    if (*start < '0' || *start > '9') {
        return 0;
    }
    errno = 0;
    parsed = strtoull(start, &end, 10);
    if (errno != 0 || end == start || parsed > UINT32_MAX ||
        (*end != '\0' && *end != ' ' && *end != '\t')) {
        return 0;
    }
    *value = (uint32_t)parsed;
    *cursor = end;
    return 1;
}

int ilk_io_parse_input_line(const char *line, ilk_in_t *input)
{
    const char *cursor = line;
    uint32_t fields[5];
    unsigned int index;

    if (strncmp(cursor, "IN", 2u) != 0 ||
        (cursor[2] != ' ' && cursor[2] != '\t')) {
        return 0;
    }
    cursor += 2;
    for (index = 0u; index < 5u; ++index) {
        if (!parse_number(&cursor, &fields[index])) {
            return 0;
        }
    }
    skip_spaces(&cursor);
    if (*cursor != '\0' || fields[1] > 0x0Fu || fields[2] > 2u ||
        fields[3] > 3u || fields[4] > 1u) {
        return 0;
    }
    input->seq = fields[0];
    input->inputs.occ = (uint8_t)fields[1];
    input->inputs.point_det = (uint8_t)fields[2];
    input->inputs.req = (uint8_t)fields[3];
    input->inputs.reset = (uint8_t)fields[4];
    input->inputs.valid = 1u;
    return 1;
}

int ilk_io_send_voter_input(int *connection, ilk_in_t *input,
                            ilk_out_t *output)
{
    long result;
    uint64_t timeout_ns = VOTER_TIMEOUT_NS;
    struct sigevent timeout_event;

    if (*connection == -1) {
        *connection = name_open(ILK_VOTER_NAME, 0);
        if (*connection == -1) {
            return 0;
        }
    }
    input->magic = ILK_IN_MAGIC;
    input->crc = crc32_ieee(
        input, (uint32_t)offsetof(ilk_in_t, crc));
    memset(output, 0, sizeof(*output));
    memset(&timeout_event, 0, sizeof(timeout_event));
    timeout_event.sigev_notify = SIGEV_UNBLOCK;
    if (TimerTimeout(CLOCK_MONOTONIC,
                     _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                     &timeout_event, &timeout_ns, NULL) == -1) {
        perror("TimerTimeout voter bridge");
        return 0;
    }
    result = MsgSend(*connection, input, sizeof(*input), output,
                     sizeof(*output));
    if (result != 0L) {
        if (result == -1L) {
            perror("MsgSend voter");
        } else {
            fprintf(stderr, "voter returned status %ld\n", result);
        }
        if (name_close(*connection) == -1) {
            perror("name_close voter");
        }
        *connection = -1;
        return 0;
    }
    if (output->magic != ILK_OUT_MAGIC || output->seq != input->seq ||
        output->crc != crc32_ieee(
            output, (uint32_t)offsetof(ilk_out_t, crc))) {
        fprintf(stderr, "invalid voter reply for sequence %u\n",
                (unsigned int)input->seq);
        return 0;
    }
    return 1;
}

int ilk_io_send_output(int client, const ilk_out_t *output)
{
    char line[80];
    int length = snprintf(
        line, sizeof(line), "OUT %u %u %u %u %u %u\n",
        (unsigned int)output->seq, (unsigned int)output->mode,
        (unsigned int)output->green, (unsigned int)output->point_cmd,
        (unsigned int)output->locked, (unsigned int)output->fault);

    if (length < 0 || (size_t)length >= sizeof(line)) {
        fprintf(stderr, "OUT response exceeded line buffer\n");
        return 0;
    }
    return ilk_io_send_all(client, line, (size_t)length);
}
