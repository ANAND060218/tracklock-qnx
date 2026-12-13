#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "votetest_common.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>

static int send_input(int connection, uint32_t sequence, uint8_t request,
                      uint8_t reset, ilk_out_t *output)
{
    ilk_in_t input;
    long result;

    memset(&input, 0, sizeof(input));
    input.magic = ILK_IN_MAGIC;
    input.seq = sequence;
    input.inputs.point_det = 1u;
    input.inputs.req = request;
    input.inputs.reset = reset;
    input.inputs.valid = 1u;
    input.crc = crc32_ieee(
        &input, (uint32_t)offsetof(ilk_in_t, crc));
    memset(output, 0, sizeof(*output));
    result = MsgSend(connection, &input, sizeof(input), output,
                     sizeof(*output));
    if (result != 0L) {
        if (result == -1L) {
            perror("MsgSend voter");
        } else {
            fprintf(stderr, "voter returned status %ld\n", result);
        }
        return 0;
    }
    if (output->magic != ILK_OUT_MAGIC || output->seq != sequence ||
        output->crc != crc32_ieee(
            output, (uint32_t)offsetof(ilk_out_t, crc))) {
        fprintf(stderr, "invalid voter reply at sequence %u\n",
                (unsigned int)sequence);
        return 0;
    }
    return 1;
}

const char *votetest_mode_name(uint8_t mode)
{
    if (mode == VOTE_NORMAL) {
        return "NORMAL";
    }
    if (mode == VOTE_SAFE) {
        return "SAFE";
    }
    return "INIT";
}

void votetest_print_output(const ilk_out_t *output)
{
    printf("seq=%u mode=%s fault=%u green=%u point_cmd=%u locked=%u\n",
           (unsigned int)output->seq, votetest_mode_name(output->mode),
           (unsigned int)output->fault, (unsigned int)output->green,
           (unsigned int)output->point_cmd, (unsigned int)output->locked);
}

int votetest_send_sequence(int connection, uint32_t *sequence,
                           uint8_t request, uint8_t reset,
                           ilk_out_t *output)
{
    ++*sequence;
    if (!send_input(connection, *sequence, request, reset, output)) {
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    int connection;
    unsigned int index;
    uint32_t sequence = 0u;
    ilk_out_t output;
    const char *operation;
    uint8_t request = 0u;

    if (argc != 2) {
        fprintf(stderr, "usage: %s normal|green|status|recover|script\n",
                argv[0]);
        return 2;
    }
    operation = argv[1];
    if (strcmp(operation, "normal") != 0 &&
        strcmp(operation, "green") != 0 &&
        strcmp(operation, "status") != 0 &&
        strcmp(operation, "recover") != 0 &&
        strcmp(operation, "script") != 0) {
        fprintf(stderr, "unknown test operation: %s\n", operation);
        return 2;
    }
    connection = name_open(ILK_VOTER_NAME, 0);
    if (connection == -1) {
        perror("name_open voter");
        return 1;
    }
    if (strcmp(operation, "script") == 0) {
        int passed = votetest_run_fault_script(connection);
        if (name_close(connection) == -1) {
            perror("name_close voter");
            return 1;
        }
        return passed ? 0 : 1;
    }
    if (strcmp(operation, "green") == 0) {
        request = REQ_R1;
    }
    for (index = 0u; index < 5u; ++index) {
        uint8_t reset = strcmp(operation, "recover") == 0 && index == 0u;
        if (!votetest_send_sequence(connection, &sequence, request, reset,
                                    &output)) {
            (void)name_close(connection);
            return 1;
        }
        votetest_print_output(&output);
        if (strcmp(operation, "status") == 0) {
            break;
        }
    }
    if (name_close(connection) == -1) {
        perror("name_close voter");
        return 1;
    }
    if (strcmp(operation, "normal") == 0 &&
        output.mode != VOTE_NORMAL) {
        fprintf(stderr, "expected NORMAL, got %s\n",
                votetest_mode_name(output.mode));
        return 1;
    }
    if (strcmp(operation, "green") == 0 &&
        (output.mode != VOTE_NORMAL || (output.green & GREEN_R1) == 0u)) {
        fprintf(stderr, "expected NORMAL with R1 green\n");
        return 1;
    }
    if (strcmp(operation, "recover") == 0 &&
        output.mode != VOTE_NORMAL) {
        fprintf(stderr, "reset did not recover NORMAL\n");
        return 1;
    }
    if (strcmp(operation, "status") == 0) {
        printf("status mode=%s fault=%u\n", votetest_mode_name(output.mode),
               (unsigned int)output.fault);
    }
    return 0;
}
