#include "explorer_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIRST_HASH_CAPACITY ((size_t)1024)

static const uint8_t route_mask[ROUTE_COUNT] = MASK;
static const uint8_t required_point[ROUTE_COUNT] = REQUIRED;
static const uint8_t route_bits[ROUTE_COUNT] = {LOCK_R1, LOCK_R2};

static uint32_t hash_state(const state_t *state)
{
    const uint8_t *bytes = (const uint8_t *)state;
    uint32_t hash = UINT32_C(2166136261);
    size_t index;

    for (index = 0u; index < sizeof(*state); ++index) {
        hash = (hash ^ bytes[index]) * UINT32_C(16777619);
    }
    return hash;
}

static int reserve_nodes(explorer_t *explorer, size_t required)
{
    explorer_node_t *grown;
    size_t capacity = explorer->node_capacity == 0u ?
                      FIRST_HASH_CAPACITY : explorer->node_capacity;

    while (capacity < required) {
        if (capacity > (size_t)EXPLORER_STATE_LIMIT / 2u) {
            capacity = EXPLORER_STATE_LIMIT;
            break;
        }
        capacity *= 2u;
    }
    if (capacity < required) {
        return 0;
    }
    if (capacity != explorer->node_capacity) {
        grown = (explorer_node_t *)realloc(
            explorer->nodes, capacity * sizeof(*explorer->nodes));
        if (grown == NULL) {
            return 0;
        }
        explorer->nodes = grown;
        explorer->node_capacity = capacity;
    }
    return 1;
}

static int rebuild_hash(explorer_t *explorer, size_t new_capacity)
{
    uint32_t *grown = (uint32_t *)calloc(new_capacity, sizeof(*grown));
    size_t index;

    if (grown == NULL) {
        return 0;
    }
    for (index = 0u; index < explorer->node_count; ++index) {
        size_t slot = (size_t)hash_state(&explorer->nodes[index].state) &
                      (new_capacity - 1u);
        while (grown[slot] != 0u) {
            slot = (slot + 1u) & (new_capacity - 1u);
        }
        grown[slot] = (uint32_t)index + 1u;
    }
    free(explorer->hash_slots);
    explorer->hash_slots = grown;
    explorer->hash_capacity = new_capacity;
    return 1;
}

int explorer_add_state(explorer_t *explorer, const state_t *state,
                       int32_t parent, uint16_t input_index,
                       uint32_t *index_out)
{
    size_t slot;
    uint32_t entry;

    if (explorer->hash_capacity == 0u ||
        (explorer->node_count + 1u) * 10u >=
            explorer->hash_capacity * 7u) {
        size_t new_capacity = explorer->hash_capacity == 0u ?
                              FIRST_HASH_CAPACITY :
                              explorer->hash_capacity * 2u;
        if (!rebuild_hash(explorer, new_capacity)) {
            return -1;
        }
    }
    slot = (size_t)hash_state(state) & (explorer->hash_capacity - 1u);
    while ((entry = explorer->hash_slots[slot]) != 0u) {
        uint32_t existing = entry - 1u;
        if (memcmp(&explorer->nodes[existing].state, state,
                   sizeof(*state)) == 0) {
            *index_out = existing;
            return 0;
        }
        slot = (slot + 1u) & (explorer->hash_capacity - 1u);
    }
    if (explorer->node_count >= (size_t)EXPLORER_STATE_LIMIT ||
        !reserve_nodes(explorer, explorer->node_count + 1u)) {
        return -1;
    }
    explorer->nodes[explorer->node_count].state = *state;
    explorer->nodes[explorer->node_count].parent = parent;
    explorer->nodes[explorer->node_count].input_index = input_index;
    explorer->hash_slots[slot] = (uint32_t)explorer->node_count + 1u;
    *index_out = (uint32_t)explorer->node_count;
    ++explorer->node_count;
    return 1;
}

inputs_t explorer_decode_input(uint16_t index)
{
    inputs_t input;
    unsigned int value = index;
    unsigned int valid;

    memset(&input, 0, sizeof(input));
    if (index == EXPLORER_INVALID_INPUT_INDEX) {
        input.occ = UINT8_C(0x10);
        input.valid = 1u;
        return input;
    }
    valid = value / 384u;
    value %= 384u;
    input.valid = (uint8_t)valid;
    input.occ = (uint8_t)(value / 24u);
    value %= 24u;
    input.point_det = (uint8_t)(value / 8u);
    value %= 8u;
    input.req = (uint8_t)(value / 2u);
    input.reset = (uint8_t)(value % 2u);
    return input;
}

int explorer_input_is_invalid(const inputs_t *input)
{
    return input->valid != 1u || input->occ > UINT8_C(0x0F) ||
           input->point_det > 2u || input->req > UINT8_C(0x03) ||
           input->reset > 1u || input->pad[0] != 0u ||
           input->pad[1] != 0u || input->pad[2] != 0u;
}

violation_t explorer_check_properties(const state_t *before,
                                      const inputs_t *input,
                                      const state_t *after)
{
    unsigned int route;

    if (after->locked == UINT8_C(0x03)) {
        return (violation_t){1u, "P1"};
    }
    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((after->green & route_bits[route]) != 0u &&
            (((after->locked & route_bits[route]) == 0u) ||
             (input->occ & route_mask[route]) != 0u)) {
            return (violation_t){2u, "P2"};
        }
    }
    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((after->locked & route_bits[route]) != 0u &&
            after->point_cmd != required_point[route]) {
            return (violation_t){3u, "P3"};
        }
    }
    if (after->point_cmd != before->point_cmd && before->locked != 0u) {
        return (violation_t){3u, "P3"};
    }
    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((after->green & route_bits[route]) != 0u &&
            input->point_det != required_point[route]) {
            return (violation_t){4u, "P4"};
        }
    }
    if (explorer_input_is_invalid(input) &&
        (after->green != 0u || after->locked != before->locked)) {
        return (violation_t){5u, "P5"};
    }
    for (route = 0u; route < ROUTE_COUNT; ++route) {
        uint8_t bit = route_bits[route];
        uint8_t seen_after = (uint8_t)(before->seen[route] |
                                       (input->occ & route_mask[route]));
        int released = (seen_after & LAST) != 0u &&
                       (input->occ & route_mask[route]) == 0u;
        int cancelled = (before->green & bit) == 0u &&
                        before->seen[route] == 0u &&
                        (input->req & bit) == 0u && seen_after == 0u;
        int reset = !explorer_input_is_invalid(input) &&
                    input->reset != 0u && input->occ == 0u;
        if ((before->locked & bit) != 0u &&
            (after->locked & bit) == 0u &&
            !released && !cancelled && !reset) {
            return (violation_t){6u, "P6"};
        }
    }
    return (violation_t){0u, "none"};
}

void explorer_print_state(const state_t *state)
{
    printf("{locked=%u green=%u point_cmd=%u seen=[%u,%u]}",
           (unsigned int)state->locked, (unsigned int)state->green,
           (unsigned int)state->point_cmd, (unsigned int)state->seen[0],
           (unsigned int)state->seen[1]);
}

void explorer_print_input(const inputs_t *input)
{
    printf("{occ=%u pd=%u req=%u reset=%u valid=%u}",
           (unsigned int)input->occ, (unsigned int)input->point_det,
           (unsigned int)input->req, (unsigned int)input->reset,
           (unsigned int)input->valid);
}

void explorer_print_trace(const explorer_t *explorer, uint32_t from,
                          uint16_t input_index)
{
    uint32_t *path = (uint32_t *)malloc(explorer->node_count * sizeof(*path));
    size_t count = 0u;
    int32_t cursor = (int32_t)from;
    size_t step = 0u;

    if (path == NULL) {
        printf("counterexample trace unavailable: allocation failed\n");
        return;
    }
    while (cursor >= 0) {
        path[count++] = (uint32_t)cursor;
        cursor = explorer->nodes[(uint32_t)cursor].parent;
    }
    printf("COUNTEREXAMPLE length=%zu shortest=yes\n", count);
    while (count > 1u) {
        uint32_t node_index = path[count - 2u];
        const explorer_node_t *node = &explorer->nodes[node_index];
        inputs_t input = explorer_decode_input(node->input_index);
        printf("step=%zu state=", step++);
        explorer_print_state(&explorer->nodes[path[count - 1u]].state);
        printf(" input=");
        explorer_print_input(&input);
        printf(" next=");
        explorer_print_state(&node->state);
        putchar('\n');
        --count;
    }
    {
        inputs_t input = explorer_decode_input(input_index);
        state_t next;
        outputs_t output;
        state_t source = explorer->nodes[from].state;
        engine_step(&source, &input, &next, &output);
        printf("step=%zu state=", step);
        explorer_print_state(&source);
        printf(" input=");
        explorer_print_input(&input);
        printf(" next=");
        explorer_print_state(&next);
        putchar('\n');
    }
    free(path);
}

int explorer_same_results(const state_t *next_a, const outputs_t *out_a,
                          const state_t *next_b, const outputs_t *out_b)
{
    return memcmp(next_a, next_b, sizeof(*next_a)) == 0 &&
           memcmp(out_a, out_b, sizeof(*out_a)) == 0;
}

void explorer_destroy(explorer_t *explorer)
{
    free(explorer->nodes);
    free(explorer->hash_slots);
    memset(explorer, 0, sizeof(*explorer));
}
