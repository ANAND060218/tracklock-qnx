#ifndef TRACKLOCK_ENGINE_H
#define TRACKLOCK_ENGINE_H

#include <stdint.h>

#include "layout_gen.h"

#if defined(__GNUC__)
#define TRACKLOCK_PACKED __attribute__((__packed__))
#else
#define TRACKLOCK_PACKED
#endif

typedef struct TRACKLOCK_PACKED {
    uint8_t locked;
    uint8_t green;
    uint8_t point_cmd;
    uint8_t seen[2];
    uint8_t pad[3];
} state_t;

typedef struct TRACKLOCK_PACKED {
    uint8_t occ;
    uint8_t point_det;
    uint8_t req;
    uint8_t reset;
    uint8_t valid;
    uint8_t pad[3];
} inputs_t;

typedef struct TRACKLOCK_PACKED {
    uint8_t green;
    uint8_t point_cmd;
    uint8_t locked;
    uint8_t pad;
} outputs_t;

_Static_assert(sizeof(state_t) == 8u, "state_t must be 8 bytes");
_Static_assert(sizeof(inputs_t) == 8u, "inputs_t must be 8 bytes");
_Static_assert(sizeof(outputs_t) == 4u, "outputs_t must be 4 bytes");

void engine_step(const state_t *state, const inputs_t *input,
                 state_t *next, outputs_t *output);
void engine_step_b(const state_t *state, const inputs_t *input,
                   state_t *next, outputs_t *output);
uint32_t crc32_ieee(const void *data, uint32_t length);

#endif
