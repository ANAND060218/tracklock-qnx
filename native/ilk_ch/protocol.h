#ifndef TRACKLOCK_CHANNEL_PROTOCOL_H
#define TRACKLOCK_CHANNEL_PROTOCOL_H

#include "engine.h"

#include <stddef.h>
#include <stdint.h>

#define ILK_REQ_MAGIC UINT32_C(0x544C4B52)
#define ILK_REP_MAGIC UINT32_C(0x544C4B50)

typedef struct TRACKLOCK_PACKED {
    uint32_t magic;
    uint32_t seq;
    uint32_t epoch;
    state_t state;
    inputs_t inputs;
    uint32_t crc;
} ilk_req_t;

typedef struct TRACKLOCK_PACKED {
    uint32_t magic;
    uint32_t seq;
    uint32_t epoch;
    state_t next;
    outputs_t outputs;
    uint32_t crc;
} ilk_rep_t;

_Static_assert(sizeof(ilk_req_t) == 32u, "ilk_req_t must be 32 bytes");
_Static_assert(sizeof(ilk_rep_t) == 28u, "ilk_rep_t must be 28 bytes");

#endif
