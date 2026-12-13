#ifndef TRACKLOCK_VOTER_CORE_H
#define TRACKLOCK_VOTER_CORE_H

#include "control.h"
#include "protocol.h"

typedef struct {
    vote_control_t *control;
    state_t committed;
    unsigned int init_matches;
    unsigned int reset_matches;
} voter_core_t;

void voter_core_init(voter_core_t *voter, vote_control_t *control);
int voter_core_process(voter_core_t *voter, const ilk_in_t *input,
                       ilk_out_t *output);
void voter_core_stale(voter_core_t *voter);
void voter_core_malformed(voter_core_t *voter);
uint8_t voter_round(vote_control_t *control, uint32_t sequence,
                    const state_t *committed, const inputs_t *inputs,
                    state_t *next);

#endif
