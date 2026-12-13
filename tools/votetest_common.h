#ifndef TRACKLOCK_VOTETEST_COMMON_H
#define TRACKLOCK_VOTETEST_COMMON_H

#include "ilk_vote/protocol.h"

const char *votetest_mode_name(uint8_t mode);
void votetest_print_output(const ilk_out_t *output);
int votetest_send_sequence(int connection, uint32_t *sequence,
                           uint8_t request, uint8_t reset,
                           ilk_out_t *output);
int votetest_run_fault_script(int connection);

#endif
