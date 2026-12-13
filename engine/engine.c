#include "engine.h"

#include <stddef.h>

static int input_is_usable(const inputs_t *in)
{
    return in->valid == 1u && in->occ <= UINT8_C(0x0F) &&
           in->point_det <= 2u && in->req <= UINT8_C(0x03) &&
           in->reset <= 1u && in->pad[0] == 0u && in->pad[1] == 0u &&
           in->pad[2] == 0u;
}

static void finish(const state_t *next, state_t *destination, outputs_t *out)
{
    *destination = *next;
    out->green = next->green;
    out->point_cmd = next->point_cmd;
    out->locked = next->locked;
    out->pad = 0u;
}

void engine_step(const state_t *state, const inputs_t *in,
                 state_t *next, outputs_t *out)
{
    const uint8_t route_mask[ROUTE_COUNT] = MASK;
    const uint8_t required_point[2] = REQUIRED;

    *next = *state;
    if (!input_is_usable(in)) {
        next->green = 0u;
        finish(next, next, out);
        return;
    }

    if (in->reset != 0u && in->occ == 0u) {
        next->locked = 0u;
        next->green = 0u;
        next->point_cmd = state->point_cmd;
        next->seen[0] = 0u;
        next->seen[1] = 0u;
        next->pad[0] = 0u;
        next->pad[1] = 0u;
        next->pad[2] = 0u;
        finish(next, next, out);
        return;
    }

    if ((state->locked & LOCK_R1) != 0u) {
        next->seen[0] |= (uint8_t)(in->occ & route_mask[0]);
    }
    if ((state->locked & LOCK_R2) != 0u) {
        next->seen[1] |= (uint8_t)(in->occ & route_mask[1]);
    }

    if ((state->locked & LOCK_R1) != 0u &&
        (next->seen[0] & LAST) != 0u &&
        (in->occ & route_mask[0]) == 0u) {
        next->locked &= (uint8_t)~LOCK_R1;
        next->green &= (uint8_t)~GREEN_R1;
        next->seen[0] = 0u;
    }
    if ((state->locked & LOCK_R2) != 0u &&
        (next->seen[1] & LAST) != 0u &&
        (in->occ & route_mask[1]) == 0u) {
        next->locked &= (uint8_t)~LOCK_R2;
        next->green &= (uint8_t)~GREEN_R2;
        next->seen[1] = 0u;
    }

    if ((next->locked & LOCK_R1) != 0u &&
        (next->green & GREEN_R1) == 0u && next->seen[0] == 0u &&
        (in->req & REQ_R1) == 0u) {
        next->locked &= (uint8_t)~LOCK_R1;
    }
    if ((next->locked & LOCK_R2) != 0u &&
        (next->green & GREEN_R2) == 0u && next->seen[1] == 0u &&
        (in->req & REQ_R2) == 0u) {
        next->locked &= (uint8_t)~LOCK_R2;
    }

    if ((next->green & GREEN_R1) != 0u && ((in->occ & route_mask[0]) != 0u || in->point_det != required_point[0])) {
        next->green &= (uint8_t)~GREEN_R1;
    }
    if ((next->green & GREEN_R2) != 0u && ((in->occ & route_mask[1]) != 0u || in->point_det != required_point[1])) {
        next->green &= (uint8_t)~GREEN_R2;
    }

    if (state->locked == 0u) {
        if ((in->req & REQ_R1) != 0u &&
            (in->occ & route_mask[0]) == 0u) {
            next->locked |= LOCK_R1;
            next->point_cmd = required_point[0];
            next->seen[0] = 0u;
        } else if ((in->req & REQ_R2) != 0u &&
                   (in->occ & route_mask[1]) == 0u) {
            next->locked |= LOCK_R2;
            next->point_cmd = required_point[1];
            next->seen[1] = 0u;
        }
    }

    if ((next->locked & LOCK_R1) != 0u && (next->green & GREEN_R1) == 0u && next->seen[0] == 0u && (in->req & REQ_R1) != 0u && in->point_det == required_point[0] && (in->occ & route_mask[0]) == 0u) {
        next->green |= GREEN_R1;
    }
    if ((next->locked & LOCK_R2) != 0u && (next->green & GREEN_R2) == 0u && next->seen[1] == 0u && (in->req & REQ_R2) != 0u && in->point_det == required_point[1] && (in->occ & route_mask[1]) == 0u) {
        next->green |= GREEN_R2;
    }

    finish(next, next, out);
}
