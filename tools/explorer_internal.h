#ifndef TRACKLOCK_EXPLORER_INTERNAL_H
#define TRACKLOCK_EXPLORER_INTERNAL_H

#include "engine.h"

#include <stddef.h>
#include <stdint.h>

#define EXPLORER_STATE_LIMIT UINT32_C(10000000)
#define EXPLORER_INVALID_INPUT_INDEX UINT16_C(768)

typedef struct {
    state_t state;
    int32_t parent;
    uint16_t input_index;
} explorer_node_t;

typedef struct {
    explorer_node_t *nodes;
    size_t node_count;
    size_t node_capacity;
    uint32_t *hash_slots;
    size_t hash_capacity;
} explorer_t;

typedef struct {
    unsigned int id;
    const char *name;
} violation_t;

int explorer_add_state(explorer_t *explorer, const state_t *state,
                       int32_t parent, uint16_t input_index,
                       uint32_t *index_out);
inputs_t explorer_decode_input(uint16_t index);
int explorer_input_is_invalid(const inputs_t *input);
violation_t explorer_check_properties(const state_t *before,
                                      const inputs_t *input,
                                      const state_t *after);
void explorer_print_state(const state_t *state);
void explorer_print_input(const inputs_t *input);
void explorer_print_trace(const explorer_t *explorer, uint32_t from,
                          uint16_t input_index);
int explorer_same_results(const state_t *next_a, const outputs_t *out_a,
                          const state_t *next_b, const outputs_t *out_b);
void explorer_destroy(explorer_t *explorer);

#endif
