#include "explorer_internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static const uint8_t route_mask[ROUTE_COUNT] = MASK;
static const uint8_t required_point[ROUTE_COUNT] = REQUIRED;
static uint64_t transitions;

static int output_matches_state(const state_t *state, const outputs_t *output)
{
    return output->green == state->green &&
           output->point_cmd == state->point_cmd &&
           output->locked == state->locked && output->pad == 0u;
}

static int report_failure(const char *kind, violation_t violation,
                          explorer_t *explorer, uint32_t state_index,
                          uint16_t input_index)
{
    printf("%s violation=%s\n", kind, violation.name);
    explorer_print_trace(explorer, state_index, input_index);
    printf("states=%zu transitions=%" PRIu64 " violations=1\n",
           explorer->node_count, transitions);
    return 1;
}

static int check_transition(explorer_t *explorer, uint32_t state_index,
                            uint16_t input_index, const state_t *before,
                            const inputs_t *input, state_t *next_a,
                            outputs_t *out_a)
{
    state_t next_b;
    outputs_t out_b;
    violation_t violation;

    engine_step(before, input, next_a, out_a);
    engine_step_b(before, input, &next_b, &out_b);
    if (!explorer_same_results(next_a, out_a, &next_b, &out_b)) {
        return report_failure("VIOLATION", (violation_t){0u, "A/B"},
                              explorer, state_index, input_index);
    }
    if (!output_matches_state(next_a, out_a)) {
        return report_failure("VIOLATION", (violation_t){0u, "OUTPUT"},
                              explorer, state_index, input_index);
    }
    violation = explorer_check_properties(before, input, next_a);
    if (violation.id != 0u) {
        return report_failure("VIOLATION", violation, explorer,
                              state_index, input_index);
    }
    return 0;
}

static int run_bfs(explorer_t *explorer)
{
    state_t initial;
    uint32_t initial_index;
    size_t head;

    memset(&initial, 0, sizeof(initial));
    initial.point_cmd = 1u;
    if (explorer_add_state(explorer, &initial, -1, 0u, &initial_index) < 0) {
        fprintf(stderr, "cannot allocate explorer state table\n");
        return 1;
    }
    for (head = 0u; head < explorer->node_count; ++head) {
        uint16_t input_index;
        for (input_index = 0u;
             input_index <= EXPLORER_INVALID_INPUT_INDEX;
             ++input_index) {
            state_t next;
            outputs_t output;
            inputs_t input = explorer_decode_input(input_index);
            uint32_t next_index;
            int added;

            ++transitions;
            if (check_transition(explorer, (uint32_t)head, input_index,
                                 &explorer->nodes[head].state, &input,
                                 &next, &output)) {
                return 1;
            }
            added = explorer_add_state(explorer, &next, (int32_t)head,
                                       input_index, &next_index);
            if (added < 0) {
                fprintf(stderr, "state limit or allocation failure at %zu states\n",
                        explorer->node_count);
                return 1;
            }
        }
    }
    return 0;
}

static int run_boundary_sweep(size_t *states_checked, uint64_t *checked)
{
    unsigned int locked;
    unsigned int point;
    unsigned int green;
    unsigned int seen0;
    unsigned int seen1;

    *states_checked = 0u;
    *checked = 0u;
    for (locked = 0u; locked <= 2u; ++locked) {
        for (point = 1u; point <= 2u; ++point) {
            if ((locked == 1u && point != required_point[0]) ||
                (locked == 2u && point != required_point[1])) {
                continue;
            }
            for (green = 0u; green <= 3u; ++green) {
                if ((green & (uint8_t)~locked) != 0u) {
                    continue;
                }
                for (seen0 = 0u; seen0 <= UINT8_C(0x0F); ++seen0) {
                    if ((seen0 & (uint8_t)~route_mask[0]) != 0u ||
                        (locked == 0u && seen0 != 0u)) {
                        continue;
                    }
                    for (seen1 = 0u; seen1 <= UINT8_C(0x0F); ++seen1) {
                        state_t state;
                        uint16_t input_index;
                        if ((seen1 & (uint8_t)~route_mask[1]) != 0u ||
                            (locked == 0u && seen1 != 0u) ||
                            ((locked & LOCK_R1) == 0u && seen0 != 0u) ||
                            ((locked & LOCK_R2) == 0u && seen1 != 0u)) {
                            continue;
                        }
                        memset(&state, 0, sizeof(state));
                        state.locked = (uint8_t)locked;
                        state.green = (uint8_t)green;
                        state.point_cmd = (uint8_t)point;
                        state.seen[0] = (uint8_t)seen0;
                        state.seen[1] = (uint8_t)seen1;
                        ++*states_checked;
                        for (input_index = 0u;
                             input_index <= EXPLORER_INVALID_INPUT_INDEX;
                             ++input_index) {
                            inputs_t input = explorer_decode_input(input_index);
                            state_t next_a;
                            state_t next_b;
                            outputs_t out_a;
                            outputs_t out_b;
                            violation_t violation;

                            ++*checked;
                            engine_step(&state, &input, &next_a, &out_a);
                            engine_step_b(&state, &input, &next_b, &out_b);
                            if (!explorer_same_results(&next_a, &out_a,
                                                       &next_b, &out_b)) {
                                printf("BOUNDARY-CE channel_mismatch state=");
                                explorer_print_state(&state);
                                printf(" input=");
                                explorer_print_input(&input);
                                putchar('\n');
                                return 1;
                            }
                            if (!output_matches_state(&next_a, &out_a)) {
                                printf("BOUNDARY-CE violation=OUTPUT state=");
                                explorer_print_state(&state);
                                printf(" input=");
                                explorer_print_input(&input);
                                putchar('\n');
                                return 1;
                            }
                            violation = explorer_check_properties(
                                &state, &input, &next_a);
                            if (violation.id != 0u) {
                                printf("BOUNDARY-CE violation=%s state=",
                                       violation.name);
                                explorer_print_state(&state);
                                printf(" input=");
                                explorer_print_input(&input);
                                printf(" next=");
                                explorer_print_state(&next_a);
                                putchar('\n');
                                return 1;
                            }
                        }
                    }
                }
            }
        }
    }
    return 0;
}

int main(void)
{
    static const char crc_test[] = "123456789";
    explorer_t explorer = {0};
    size_t boundary_states;
    uint64_t boundary_transitions;
    int result = 1;

    if (crc32_ieee(crc_test, 9u) != UINT32_C(0xCBF43926)) {
        fprintf(stderr, "CRC32 IEEE self-test failed\n");
        goto done;
    }
    if (run_bfs(&explorer) != 0) {
        goto done;
    }
    if (run_boundary_sweep(&boundary_states, &boundary_transitions) != 0) {
        goto done;
    }
    printf("states=%zu transitions=%" PRIu64 " violations=0 "
           "boundary_states=%zu boundary_transitions=%" PRIu64
           " ab_equal=yes crc32=ok\n",
           explorer.node_count, transitions, boundary_states,
           boundary_transitions);
    result = 0;

done:
    explorer_destroy(&explorer);
    return result;
}
