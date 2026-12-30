/* F4v (THIET-KE-F4V-SHOT.md): the two pure pieces of the remote screenshot, kept apart so the host test
 * (tests/f4v_pick_test.cpp) builds them without the payload.
 *
 * f4v_next_buf: take_buffer's round robin over our 4 display buffers, skipping the one a screenshot has pinned
 * (pin 0..3; -1: none - then exactly the old step, b = rr, rr = rr + 1 mod 4). The pinned buffer is the one just
 * flipped, so with one image copied and flipped at a time it is never the next in line; with F5d's copy first (the
 * round robin runs ahead of the flips, f5_pick.h f5p_take) it can be, and the skip passes over it. Either way the ring
 * is 3 buffers until the writer lets it go.
 *
 * f4v_kind_ok: does a frame of this kind (0 real, 1 generated) answer the switch that armed the shot. */
#pragma once
#include <stdint.h>

enum
{
    F4V_WANT_ANY = 0,  /* /data/viceFx/ps5-fg-shot */
    F4V_WANT_REAL = 1, /* /data/viceFx/ps5-fg-shot-real */
    F4V_WANT_GEN = 2   /* /data/viceFx/ps5-fg-shot-gen */
};

static inline uint32_t f4v_next_buf_n(uint32_t *rr, uint32_t nbuf, int pin, uint64_t *skips)
{
    if (nbuf == 0u || nbuf > 4u)
        nbuf = 4u;
    uint32_t b = *rr % nbuf;
    *rr = (b + 1u) % nbuf;
    if (nbuf > 1u && pin >= 0 && (uint32_t)pin < nbuf && b == (uint32_t)pin)
    {
        b = *rr % nbuf;
        *rr = (b + 1u) % nbuf;
        if (skips)
            (*skips)++;
    }
    return b;
}

static inline uint32_t f4v_next_buf(uint32_t *rr, int pin, uint64_t *skips)
{
    return f4v_next_buf_n(rr, 4u, pin, skips);
}

static inline bool f4v_kind_ok(int want, int kind)
{
    return want == F4V_WANT_ANY || (want == F4V_WANT_REAL && kind == 0) || (want == F4V_WANT_GEN && kind == 1);
}
