#ifndef TRACKLOCK_BRIDGE_H
#define TRACKLOCK_BRIDGE_H

#include "ilk_vote/protocol.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    LINE_ERROR = -1,
    LINE_EOF = 0,
    LINE_OK = 1,
    LINE_TOO_LONG = 2
} line_result_t;

int ilk_io_send_all(int descriptor, const char *text, size_t length);
int ilk_io_parse_input_line(const char *line, ilk_in_t *input);
int ilk_io_send_voter_input(int *connection, ilk_in_t *input,
                            ilk_out_t *output);
int ilk_io_send_output(int client, const ilk_out_t *output);
int ilk_io_process_command(int client, const char *line);

#endif
