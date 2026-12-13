#include "engine.h"

static int input_is_usable_b(const inputs_t *in)
{
    return in->valid == 1u && in->occ <= UINT8_C(0x0F) &&
           in->point_det <= 2u && in->req <= UINT8_C(0x03) &&
           in->reset <= 1u && in->pad[0] == 0u && in->pad[1] == 0u &&
           in->pad[2] == 0u;
}

void engine_step_b(const state_t *state, const inputs_t *in,
                   state_t *next, outputs_t *out)
{
    const uint8_t route_mask[ROUTE_COUNT] = MASK;
    const uint8_t required_point[ROUTE_COUNT] = REQUIRED;
    uint8_t inv_locked = (uint8_t)~state->locked;
    uint8_t inv_green = (uint8_t)~state->green;
    uint8_t inv_seen[ROUTE_COUNT] = {
        (uint8_t)~state->seen[0],
        (uint8_t)~state->seen[1]
    };
    const uint8_t route_bits[ROUTE_COUNT] = {LOCK_R1, LOCK_R2};
    uint8_t next_point = state->point_cmd;
    uint8_t next_pad[3] = {state->pad[0], state->pad[1], state->pad[2]};
    unsigned int route;

    if (!input_is_usable_b(in)) {
        next->locked = state->locked;
        next->green = 0u;
        next->point_cmd = state->point_cmd;
        next->seen[0] = state->seen[0];
        next->seen[1] = state->seen[1];
        next->pad[0] = state->pad[0];
        next->pad[1] = state->pad[1];
        next->pad[2] = state->pad[2];
        out->green = next->green;
        out->point_cmd = next->point_cmd;
        out->locked = next->locked;
        out->pad = 0u;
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
        out->green = next->green;
        out->point_cmd = next->point_cmd;
        out->locked = next->locked;
        out->pad = 0u;
        return;
    }

    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((inv_locked & route_bits[route]) == 0u) {
            inv_seen[route] &= (uint8_t)~(in->occ & route_mask[route]);
        }
    }

    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((inv_locked & route_bits[route]) == 0u &&
            (((uint8_t)~inv_seen[route] & LAST) != 0u) &&
            (in->occ & route_mask[route]) == 0u) {
            inv_locked |= route_bits[route];
            inv_green |= route_bits[route];
            inv_seen[route] = UINT8_MAX;
        }
    }

    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((inv_locked & route_bits[route]) == 0u &&
            (inv_green & route_bits[route]) != 0u &&
            inv_seen[route] == UINT8_MAX &&
            (in->req & route_bits[route]) == 0u) {
            inv_locked |= route_bits[route];
        }
    }

    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((inv_green & route_bits[route]) == 0u &&
            ((in->occ & route_mask[route]) != 0u ||
             in->point_det != required_point[route])) {
            inv_green |= route_bits[route];
        }
    }

    if (state->locked == 0u) {
        for (route = 0u; route < ROUTE_COUNT; ++route) {
            if ((in->req & route_bits[route]) != 0u &&
                (in->occ & route_mask[route]) == 0u) {
                inv_locked &= (uint8_t)~route_bits[route];
                next_point = required_point[route];
                inv_seen[route] = UINT8_MAX;
                break;
            }
        }
    }

    for (route = 0u; route < ROUTE_COUNT; ++route) {
        if ((inv_locked & route_bits[route]) == 0u &&
            (inv_green & route_bits[route]) != 0u &&
            inv_seen[route] == UINT8_MAX &&
            (in->req & route_bits[route]) != 0u &&
            in->point_det == required_point[route] &&
            (in->occ & route_mask[route]) == 0u) {
            inv_green &= (uint8_t)~route_bits[route];
        }
    }

    next->locked = (uint8_t)~inv_locked;
    next->green = (uint8_t)~inv_green;
    next->point_cmd = next_point;
    next->seen[0] = (uint8_t)~inv_seen[0];
    next->seen[1] = (uint8_t)~inv_seen[1];
    next->pad[0] = next_pad[0];
    next->pad[1] = next_pad[1];
    next->pad[2] = next_pad[2];
    out->green = next->green;
    out->point_cmd = next->point_cmd;
    out->locked = next->locked;
    out->pad = 0u;
}
