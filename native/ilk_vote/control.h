#ifndef TRACKLOCK_VOTE_CONTROL_H
#define TRACKLOCK_VOTE_CONTROL_H

#include <pthread.h>
#include <stdint.h>

#define VOTE_HISTOGRAM_BUCKETS 32u

typedef struct {
    pthread_mutex_t mutex;
    uint8_t mode;
    uint8_t fault;
    uint8_t latest_occ;
    uint8_t reset_pending;
    uint32_t cycle;
    uint32_t expected_epoch[2];
    uint64_t fault_count;
    uint64_t histogram[VOTE_HISTOGRAM_BUCKETS];
    uint64_t samples;
    uint64_t max_us;
} vote_control_t;

int interlock_resmgr_start(vote_control_t *control);

#endif
