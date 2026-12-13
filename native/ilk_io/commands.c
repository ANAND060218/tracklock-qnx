#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "bridge.h"

#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static pid_t pending_slay_pid = -1;

static int write_device(const char *command, char *response,
                        size_t response_size)
{
    int descriptor;
    ssize_t amount;

    if (strcmp(command, "stats") == 0) {
        descriptor = open("/dev/interlock", O_RDONLY);
        if (descriptor == -1) {
            return 0;
        }
        amount = read(descriptor, response, response_size - 1u);
        if (amount == -1) {
            (void)close(descriptor);
            return 0;
        }
        response[amount] = '\0';
        if (amount != 0 && response[amount - 1] == '\n') {
            response[amount - 1] = '\0';
        }
        if (close(descriptor) == -1) {
            return 0;
        }
        return 1;
    }
    descriptor = open("/dev/interlock", O_WRONLY);
    if (descriptor == -1) {
        return 0;
    }
    amount = write(descriptor, command, strlen(command));
    if (amount != (ssize_t)strlen(command)) {
        (void)close(descriptor);
        return 0;
    }
    if (close(descriptor) == -1) {
        return 0;
    }
    (void)snprintf(response, response_size, "%s requested", command);
    return 1;
}

static int run_slay(const char *signal_name, const char *target)
{
    char *arguments[] = {"slay", "-s", (char *)signal_name,
                         (char *)target, NULL};
    pid_t pid;
    int error;

    if (pending_slay_pid != -1) {
        fprintf(stderr, "fault command already active pid=%ld\n",
                (long)pending_slay_pid);
        errno = EBUSY;
        return 0;
    }
    /* posix_spawn keeps the bridge's 50 ms input loop non-blocking. */
    error = posix_spawn(&pid, "/system/bin/slay", NULL, NULL,
                        arguments, environ);
    if (error != 0) {
        errno = error;
        perror("posix_spawn slay");
        return 0;
    }
    pending_slay_pid = pid;
    return 1;
}

static int reap_slay_child(void)
{
    pid_t waited;
    int status;

    if (pending_slay_pid == -1) {
        return 1;
    }
    /* waitpid with WNOHANG reaps the injected command without stalling IN. */
    do {
        waited = waitpid(pending_slay_pid, &status, WNOHANG);
    } while (waited == -1 && errno == EINTR);
    if (waited == -1) {
        perror("waitpid slay");
        pending_slay_pid = -1;
        return 0;
    }
    if (waited == 0) {
        return 1;
    }
    pending_slay_pid = -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "slay command exited unsuccessfully\n");
        return 0;
    }
    return 1;
}

int ilk_io_process_command(int client, const char *line)
{
    char response[1024];
    char reply_line[1100];
    const char *command = line + 4;
    const char *reply;
    int success;
    int length;

    if (strncmp(line, "CMD ", 4u) != 0) {
        return 0;
    }
    if (!reap_slay_child()) {
        return ilk_io_send_all(client, "ERR fault command failed\n",
                               sizeof("ERR fault command failed\n") - 1u);
    }
    response[0] = '\0';
    if (strcmp(command, "reset") == 0 ||
        strcmp(command, "stats") == 0 ||
        strcmp(command, "stats reset") == 0) {
        success = write_device(command, response, sizeof(response));
        if (!success) {
            (void)snprintf(response, sizeof(response), "%s",
                           strerror(errno));
        }
        reply = success ? "ACK " : "ERR ";
#ifdef FAULT_HOOKS
    } else if (strcmp(command, "stall a 100") == 0) {
        success = run_slay("SIGUSR2", "ilk_a");
        reply = success ? "ACK stall a 100 queued\n" :
                          "ERR stall a 100\n";
        return ilk_io_send_all(client, reply, strlen(reply));
    } else if (strcmp(command, "flip b 3") == 0) {
        success = run_slay("SIGUSR1", "ilk_b");
        reply = success ? "ACK flip b 3 queued\n" : "ERR flip b 3\n";
        return ilk_io_send_all(client, reply, strlen(reply));
    } else if (strcmp(command, "kill b") == 0) {
        success = run_slay("SIGKILL", "ilk_b");
        reply = success ? "ACK kill b queued\n" : "ERR kill b\n";
        return ilk_io_send_all(client, reply, strlen(reply));
#endif
    } else {
        reply = "ERR ";
        (void)snprintf(response, sizeof(response), "unsupported command");
    }
    length = snprintf(reply_line, sizeof(reply_line), "%s%s\n",
                      reply, response);
    if (length < 0 || (size_t)length >= sizeof(reply_line)) {
        return 0;
    }
    return ilk_io_send_all(client, reply_line, (size_t)length);
}
