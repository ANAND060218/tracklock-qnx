#define _QNX_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "core.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

#define RESET_MATCHES_REQUIRED 5u
#define INIT_MATCHES_REQUIRED 3u

static int control_lock(vote_control_t *control)
{
    int error = pthread_mutex_lock(&control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_lock");
        return 0;
    }
    return 1;
}

static void control_unlock(vote_control_t *control)
{
    int error = pthread_mutex_unlock(&control->mutex);
    if (error != 0) {
        errno = error;
        perror("pthread_mutex_unlock");
    }
}

static int inputs_are_valid(const inputs_t *inputs)
{
    return inputs->valid == 1u && inputs->occ <= 0x0Fu &&
           inputs->point_det <= 2u && inputs->req <= 3u &&
           inputs->reset <= 1u && inputs->pad[0] == 0u &&
           inputs->pad[1] == 0u && inputs->pad[2] == 0u;
}

static void update_histogram(vote_control_t *control, uint64_t microseconds)
{
    unsigned int bucket = 0u;
    uint64_t value = microseconds;

    while (value > 1u && bucket + 1u < VOTE_HISTOGRAM_BUCKETS) {
        value >>= 1u;
        ++bucket;
    }
    if (control_lock(control)) {
        ++control->histogram[bucket];
        ++control->samples;
        if (microseconds > control->max_us) {
            control->max_us = microseconds;
        }
        control_unlock(control);
    }
}

static void force_safe(vote_control_t *control, uint8_t fault)
{
    int report_fault = 0;

    if (!control_lock(control)) {
        return;
    }
    if (control->mode != VOTE_SAFE || control->fault != fault) {
        control->mode = VOTE_SAFE;
        control->fault = fault;
        ++control->fault_count;
        report_fault = 1;
    }
    control->reset_pending = 0u;
    control_unlock(control);
    if (report_fault) {
        fprintf(stderr, "mode -> SAFE fault=%u\n", (unsigned int)fault);
    }
}

static int handle_input(voter_core_t *voter, const ilk_in_t *input,
                        uint8_t *mode, uint8_t *fault)
{
    vote_control_t *control = voter->control;
    state_t next;
    inputs_t round_inputs = input->inputs;
    uint8_t round_fault;
    uint32_t cycle;
    uint64_t started = ClockCycles();
    uint64_t ended;
    uint64_t cycles_per_second = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    if (!inputs_are_valid(&input->inputs)) {
        voter->init_matches = 0u;
        voter->reset_matches = 0u;
        force_safe(control, FAULT_MALFORMED_INPUT);
        *mode = VOTE_SAFE;
        *fault = FAULT_MALFORMED_INPUT;
        return 1;
    }
    if (control_lock(control)) {
        control->latest_occ = input->inputs.occ;
        if (input->inputs.reset != 0u && input->inputs.occ == 0u) {
            control->reset_pending = 1u;
        }
        cycle = ++control->cycle;
        *mode = control->mode;
        *fault = control->fault;
        if (*mode == VOTE_NORMAL && control->reset_pending != 0u &&
            input->inputs.occ == 0u) {
            round_inputs.reset = 1u;
            control->reset_pending = 0u;
        }
        control_unlock(control);
    } else {
        return 0;
    }
    round_fault = voter_round(control, input->seq, &voter->committed,
                              &round_inputs, &next);
    ended = ClockCycles();
    if (cycles_per_second == 0u) {
        fprintf(stderr, "SYSPAGE qtime cycles_per_sec is zero\n");
        force_safe(control, FAULT_NOT_READY);
        *mode = VOTE_SAFE;
        *fault = FAULT_NOT_READY;
        return 1;
    }
    update_histogram(control,
        (ended - started) * UINT64_C(1000000) / cycles_per_second);
    if (round_fault != FAULT_NONE) {
        force_safe(control, round_fault);
        *mode = VOTE_SAFE;
        if (control_lock(control)) {
            *fault = control->fault;
            control_unlock(control);
        }
        voter->init_matches = 0u;
        voter->reset_matches = 0u;
        return 1;
    }
    if (*mode == VOTE_INIT) {
        if (++voter->init_matches >= INIT_MATCHES_REQUIRED) {
            *mode = VOTE_NORMAL;
            memset(&voter->committed, 0, sizeof(voter->committed));
            voter->committed.point_cmd = 1u;
            if (control_lock(control)) {
                control->mode = VOTE_NORMAL;
                control->fault = FAULT_NONE;
                control_unlock(control);
            }
            fprintf(stderr, "mode INIT->NORMAL cycle=%u\n", cycle);
        }
    } else if (*mode == VOTE_SAFE) {
        int reset_pending;
        if (control_lock(control)) {
            reset_pending = control->reset_pending != 0u;
            control_unlock(control);
        } else {
            return 0;
        }
        if (reset_pending && input->inputs.valid == 1u &&
            input->inputs.occ == 0u) {
            if (++voter->reset_matches >= RESET_MATCHES_REQUIRED) {
                uint8_t point = voter->committed.point_cmd;
                memset(&voter->committed, 0, sizeof(voter->committed));
                voter->committed.point_cmd = point;
                *mode = VOTE_NORMAL;
                *fault = FAULT_NONE;
                voter->reset_matches = 0u;
                if (control_lock(control)) {
                    control->mode = VOTE_NORMAL;
                    control->fault = FAULT_NONE;
                    control->reset_pending = 0u;
                    control_unlock(control);
                }
                fprintf(stderr, "reset accepted; mode SAFE->NORMAL\n");
            }
        } else {
            voter->reset_matches = 0u;
        }
    } else {
        voter->committed = next;
    }
    if (*mode != VOTE_SAFE) {
        *fault = FAULT_NONE;
    }
    return 1;
}

void voter_core_init(voter_core_t *voter, vote_control_t *control)
{
    memset(voter, 0, sizeof(*voter));
    voter->control = control;
    voter->committed.point_cmd = 1u;
}

void voter_core_stale(voter_core_t *voter)
{
    uint8_t fault;

    voter->init_matches = 0u;
    voter->reset_matches = 0u;
    if (!control_lock(voter->control)) {
        return;
    }
    fault = voter->control->mode == VOTE_SAFE ?
            voter->control->fault : FAULT_STALE_INPUT;
    control_unlock(voter->control);
    force_safe(voter->control, fault);
}

void voter_core_malformed(voter_core_t *voter)
{
    voter->init_matches = 0u;
    voter->reset_matches = 0u;
    force_safe(voter->control, FAULT_MALFORMED_INPUT);
}

int voter_core_process(voter_core_t *voter, const ilk_in_t *input,
                       ilk_out_t *output)
{
    uint8_t mode;
    uint8_t fault;

    if (!control_lock(voter->control)) {
        return 0;
    }
    mode = voter->control->mode;
    fault = voter->control->fault;
    control_unlock(voter->control);
    if (!handle_input(voter, input, &mode, &fault)) {
        return 0;
    }
    memset(output, 0, sizeof(*output));
    output->magic = ILK_OUT_MAGIC;
    output->seq = input->seq;
    output->mode = mode;
    output->green = mode == VOTE_NORMAL ? voter->committed.green : 0u;
    output->point_cmd = voter->committed.point_cmd;
    output->locked = voter->committed.locked;
    output->fault = fault;
    output->crc = crc32_ieee(
        output, (uint32_t)offsetof(ilk_out_t, crc));
    return 1;
}
