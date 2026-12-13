#ifndef TRACKLOCK_VOTE_PROTOCOL_H
#define TRACKLOCK_VOTE_PROTOCOL_H

#include "ilk_ch/protocol.h"

#define ILK_IN_MAGIC UINT32_C(0x544C4B49)
#define ILK_OUT_MAGIC UINT32_C(0x544C4B4F)
#define ILK_VOTER_NAME "tracklock/voter"

enum {
    VOTE_INIT = 0u,
    VOTE_NORMAL = 1u,
    VOTE_SAFE = 2u
};

enum {
    FAULT_NONE = 0u,
    FAULT_MISMATCH = 1u,
    FAULT_TIMEOUT_A = 2u,
    FAULT_TIMEOUT_B = 3u,
    FAULT_BAD_EPOCH = 4u,
    FAULT_BAD_CRC = 5u,
    FAULT_STALE_INPUT = 6u,
    FAULT_MALFORMED_INPUT = 7u,
    FAULT_CHANNEL_DOWN_A = 8u,
    FAULT_CHANNEL_DOWN_B = 9u,
    FAULT_NOT_READY = 10u
};

typedef struct TRACKLOCK_PACKED {
    uint32_t magic;
    uint32_t seq;
    inputs_t inputs;
    uint32_t crc;
} ilk_in_t;

typedef struct TRACKLOCK_PACKED {
    uint32_t magic;
    uint32_t seq;
    uint8_t mode;
    uint8_t green;
    uint8_t point_cmd;
    uint8_t locked;
    uint8_t fault;
    uint8_t pad[3];
    uint32_t crc;
} ilk_out_t;

_Static_assert(sizeof(ilk_in_t) == 20u, "ilk_in_t must be 20 bytes");
_Static_assert(sizeof(ilk_out_t) == 20u, "ilk_out_t must be 20 bytes");

#endif
