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
    return waited == pid && WIFEXITED(status);
}

int ilk_io_process_command(int client, const char *line)
{
    char response[256];
    char reply_line[320];
    const char *command = line + 4;
    const char *reply;
    int success;
    int length;

    if (strncmp(line, "CMD ", 4u) != 0) {
        return 0;
    }
    response[0] = '\0';
    if (strcmp(command, "reset") == 0 || strcmp(command, "stats") == 0) {
        success = write_device(command, response, sizeof(response));
        if (!success) {
            (void)snprintf(response, sizeof(response), "%s",
                           strerror(errno));
        }
        reply = success ? "ACK " : "ERR ";
#ifdef FAULT_HOOKS
    } else if (strcmp(command, "stall a 100") == 0) {
        success = run_slay("SIGUSR2", "ilk_a");
        reply = success ? "ACK stall a 100\n" : "ERR stall a 100\n";
        return ilk_io_send_all(client, reply, strlen(reply));
    } else if (strcmp(command, "flip b 3") == 0) {
        success = run_slay("SIGUSR1", "ilk_b");
        reply = success ? "ACK flip b 3\n" : "ERR flip b 3\n";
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
