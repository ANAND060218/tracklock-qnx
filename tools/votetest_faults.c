#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "votetest_common.h"

#include <errno.h>
#include <stdio.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static int warm_green(int connection, uint32_t *sequence,
                      ilk_out_t *output)
{
    unsigned int index;

    for (index = 0u; index < 5u; ++index) {
        if (!votetest_send_sequence(connection, sequence, REQ_R1, 0u,
                                    output)) {
            return 0;
        }
    }
    if (output->mode != VOTE_NORMAL ||
        (output->green & GREEN_R1) == 0u) {
        fprintf(stderr, "expected NORMAL with R1 green before fault\n");
        return 0;
    }
    return 1;
}

static int recover_normal(int connection, uint32_t *sequence,
                          ilk_out_t *output)
{
    unsigned int index;

    for (index = 0u; index < 5u; ++index) {
        if (!votetest_send_sequence(connection, sequence, 0u,
                                    index == 0u ? 1u : 0u, output)) {
            return 0;
        }
    }
    if (output->mode != VOTE_NORMAL || output->fault != FAULT_NONE) {
        fprintf(stderr, "reset failed to restore NORMAL after five rounds\n");
        return 0;
    }
    return 1;
}

static int expect_fault(int connection, uint32_t *sequence,
                        const char *option, const char *signal_name,
                        const char *target, uint8_t expected_fault,
                        uint8_t alternate_fault, ilk_out_t *output)
{
    char *arguments[5];
    struct timespec delay = {0, 10000000L};
    pid_t slay_pid;
    pid_t waited;
    int status;
    int error;
    int slay_done = 0;
    int status_valid = 0;
    int fault_seen = 0;
    unsigned int attempt;

    arguments[0] = "slay";
    arguments[1] = (char *)option;
    if (signal_name != NULL) {
        arguments[2] = (char *)signal_name;
        arguments[3] = (char *)target;
        arguments[4] = NULL;
    } else {
        arguments[2] = (char *)target;
        arguments[3] = NULL;
    }
    error = posix_spawn(&slay_pid, "/system/bin/slay", NULL, NULL,
                        arguments, environ);
    if (error != 0) {
        errno = error;
        perror("posix_spawn slay");
        return 0;
    }
    for (attempt = 0u; attempt < 40u; ++attempt) {
        waited = waitpid(slay_pid, &status, WNOHANG);
        if (waited == -1) {
            if (errno == ECHILD) {
                slay_done = 1;
            } else {
                perror("waitpid slay");
                return 0;
            }
        } else if (waited == slay_pid) {
            slay_done = 1;
            status_valid = 1;
        }
        ++*sequence;
        if (!votetest_send_sequence(connection, sequence, REQ_R1, 0u,
                                    output)) {
            return 0;
        }
        if (!fault_seen && output->mode == VOTE_SAFE &&
            (output->fault == expected_fault ||
             output->fault == alternate_fault)) {
            votetest_print_output(output);
            fault_seen = 1;
        }
        if (slay_done && fault_seen) {
            break;
        }
        if (nanosleep(&delay, &delay) == -1 && errno != EINTR) {
            perror("nanosleep");
            return 0;
        }
        delay.tv_sec = 0;
        delay.tv_nsec = 10000000L;
    }
    if (!slay_done || !fault_seen ||
        (status_valid && (!WIFEXITED(status) || WEXITSTATUS(status) == 0))) {
        fprintf(stderr, "fault %s %s %s produced mode=%s code=%u\n",
                option, signal_name == NULL ? "" : signal_name, target,
                votetest_mode_name(output->mode),
                (unsigned int)output->fault);
        return 0;
    }
    return 1;
}

static int signal_process(const char *signal_name, const char *target)
{
    char *arguments[] = {"slay", "-s", (char *)signal_name,
                         (char *)target, NULL};
    pid_t pid;
    pid_t waited;
    int status;
    int error = posix_spawn(&pid, "/system/bin/slay", NULL, NULL,
                            arguments, environ);

    if (error != 0) {
        errno = error;
        perror("posix_spawn slay");
        return 0;
    }
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);
    if (waited == -1) {
        perror("waitpid slay");
        return 0;
    }
    if (waited != pid || !WIFEXITED(status)) {
        fprintf(stderr, "slay %s %s did not exit normally\n",
                signal_name, target);
        return 0;
    }
    return 1;
}

static int verify_new_fault_cancels_reset(int connection,
                                          uint32_t *sequence,
                                          ilk_out_t *output)
{
    unsigned int index;

    if (!votetest_send_sequence(connection, sequence, 0u, 1u, output) ||
        output->mode != VOTE_SAFE) {
        fprintf(stderr, "reset did not remain latched during SAFE\n");
        return 0;
    }
    if (!signal_process("SIGUSR2", "ilk_a") ||
        !votetest_send_sequence(connection, sequence, REQ_R1, 0u, output) ||
        output->mode != VOTE_SAFE ||
        output->fault != FAULT_TIMEOUT_A) {
        fprintf(stderr, "new timeout fault did not cancel pending reset\n");
        return 0;
    }
    votetest_print_output(output);
    for (index = 0u; index < 5u; ++index) {
        if (!votetest_send_sequence(connection, sequence, 0u, 0u, output)) {
            return 0;
        }
    }
    if (output->mode != VOTE_SAFE) {
        fprintf(stderr, "new fault did not require a fresh reset request\n");
        return 0;
    }
    return recover_normal(connection, sequence, output);
}

int votetest_run_fault_script(int connection)
{
    uint32_t sequence = 0u;
    ilk_out_t output;

    printf("scenario MISMATCH\n");
    if (!warm_green(connection, &sequence, &output) ||
        !expect_fault(connection, &sequence, "-s", "SIGUSR1", "ilk_b",
                      FAULT_MISMATCH, FAULT_MISMATCH, &output)) {
        return 0;
    }
    printf("scenario RESET_CANCELED_BY_NEW_FAULT\n");
    if (!verify_new_fault_cancels_reset(connection, &sequence, &output)) {
        return 0;
    }
    printf("scenario TIMEOUT_A\n");
    if (!warm_green(connection, &sequence, &output) ||
        !expect_fault(connection, &sequence, "-s", "SIGUSR2", "ilk_a",
                      FAULT_TIMEOUT_A, FAULT_TIMEOUT_A, &output) ||
        sleep(1u) != 0 ||
        !recover_normal(connection, &sequence, &output)) {
        return 0;
    }
    printf("scenario CHANNEL_DOWN_B\n");
    if (!warm_green(connection, &sequence, &output) ||
        !expect_fault(connection, &sequence, "-9", NULL, "ilk_b",
                      FAULT_CHANNEL_DOWN_B, FAULT_TIMEOUT_B, &output)) {
        return 0;
    }
    sleep(1u);
    if (!recover_normal(connection, &sequence, &output)) {
        return 0;
    }
    printf("M3 PASS: mismatch, timeout, channel-down and reset recovery\n");
    return 1;
}
