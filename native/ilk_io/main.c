#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "bridge.h"
#include "realtime.h"

#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define BRIDGE_PORT 5555
#define LINE_LIMIT 80u

int ilk_io_send_all(int descriptor, const char *text, size_t length)
{
    size_t sent = 0u;

    while (sent < length) {
        ssize_t result = send(descriptor, text + sent, length - sent, 0);
        if (result == -1) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (result == 0) {
            errno = EPIPE;
            return 0;
        }
        sent += (size_t)result;
    }
    return 1;
}

static line_result_t read_line(int descriptor, char line[LINE_LIMIT + 1u])
{
    size_t length = 0u;
    int too_long = 0;

    for (;;) {
        char character;
        ssize_t result = recv(descriptor, &character, 1u, 0);

        if (result == -1) {
            if (errno == EINTR) {
                continue;
            }
            return LINE_ERROR;
        }
        if (result == 0) {
            if (length == 0u && !too_long) {
                return LINE_EOF;
            }
            break;
        }
        if (character == '\n') {
            break;
        }
        if (length < LINE_LIMIT) {
            line[length++] = character;
        } else {
            too_long = 1;
        }
    }
    if (too_long) {
        return LINE_TOO_LONG;
    }
    if (length != 0u && line[length - 1u] == '\r') {
        --length;
    }
    line[length] = '\0';
    return LINE_OK;
}

static int handle_line(int client, int *voter_connection,
                       uint32_t *next_sequence, const char *line,
                       int too_long)
{
    ilk_in_t input;
    ilk_out_t output;
    int valid;

    if (!too_long && strncmp(line, "CMD ", 4u) == 0) {
        return ilk_io_process_command(client, line);
    }
    memset(&input, 0, sizeof(input));
    valid = !too_long && ilk_io_parse_input_line(line, &input);
    if (valid) {
        *next_sequence = input.seq;
    } else {
        input.seq = ++*next_sequence;
        input.inputs.valid = 0u;
    }
    if (!ilk_io_send_voter_input(voter_connection, &input, &output)) {
        static const char error[] = "ERR voter unavailable\n";
        return ilk_io_send_all(client, error, sizeof(error) - 1u);
    }
    return ilk_io_send_output(client, &output);
}

static int serve_client(int client, int *voter_connection,
                        uint32_t *next_sequence)
{
    for (;;) {
        char line[LINE_LIMIT + 1u];
        line_result_t result = read_line(client, line);

        if (result == LINE_EOF) {
            return 1;
        }
        if (result == LINE_ERROR) {
            perror("recv bridge client");
            return 0;
        }
        if (!handle_line(client, voter_connection, next_sequence, line,
                         result == LINE_TOO_LONG)) {
            return 0;
        }
    }
}

int main(void)
{
    struct sockaddr_in address;
    struct sigaction ignore_pipe;
    int server;
    int voter_connection = -1;
    uint32_t next_sequence = 0u;
    int option = 1;

    if (!tracklock_set_fifo_priority(45)) {
        return 1;
    }
    memset(&ignore_pipe, 0, sizeof(ignore_pipe));
    ignore_pipe.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &ignore_pipe, NULL) == -1) {
        perror("sigaction SIGPIPE");
        return 1;
    }
    server = socket(AF_INET, SOCK_STREAM, 0);
    if (server == -1) {
        perror("socket");
        return 1;
    }
    if (setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &option,
                   sizeof(option)) == -1) {
        perror("setsockopt SO_REUSEADDR");
        (void)close(server);
        return 1;
    }
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(BRIDGE_PORT);
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("bind bridge port 5555");
        (void)close(server);
        return 1;
    }
    if (listen(server, 4) == -1) {
        perror("listen bridge");
        (void)close(server);
        return 1;
    }
    printf("ilk_io listening port=%u voter=%s\n", BRIDGE_PORT,
           ILK_VOTER_NAME);
    fflush(stdout);
    for (;;) {
        int client = accept(server, NULL, NULL);
        if (client == -1) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept bridge");
            break;
        }
        if (!serve_client(client, &voter_connection, &next_sequence)) {
            fprintf(stderr, "bridge client disconnected after an error\n");
        }
        if (close(client) == -1) {
            perror("close bridge client");
        }
    }
    if (voter_connection != -1 && name_close(voter_connection) == -1) {
        perror("name_close voter");
    }
    if (close(server) == -1) {
        perror("close bridge server");
    }
    return 1;
}
