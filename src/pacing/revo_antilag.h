/* revo_antilag.h - passive, zero-polling GPU completion tracking for RevoFX Anti-Lag.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from Swordpdf/ps5-fgng (core/antilag.c, ng_al_look; GPL-3.0-or-later).
 * Instead of polling g_label every 100 us on the frame worker thread (10,000 wakeups/s
 * burning PS5 Slim Zen 2 SmartShift power budget), Anti-Lag passively records the GPU
 * completion marker whenever flip_hook() or scePadReadState() already runs. A marker
 * that advanced since the previous look finished no later than the previous look, so
 * stamping prev_tsc gives a conservative lower bound on GPU completion time without
 * ever stalling or waking a background thread.
 */
#ifndef REVO_ANTILAG_H
#define REVO_ANTILAG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REVO_AL_DEFAULT_DT_NS 33366000ull
#define REVO_AL_MIN_DT_NS      5000000ull
#define REVO_AL_MAX_DT_NS    100000000ull

struct revo_al_look {
    uint32_t look_label;
    uint64_t look_tsc;
    uint64_t last_gpu_seq;
    uint64_t last_gpu_tsc;
    uint64_t gpu_dt_ns;
    uint64_t samples;
};

static inline uint64_t revo_tsc_to_ns(uint64_t delta, uint64_t hz) {
    if (hz == 0)
        return 0;
    return (delta / hz) * 1000000000ull + (delta % hz) * 1000000000ull / hz;
}

static inline void revo_al_look_init(struct revo_al_look *st) {
    st->look_label = 0;
    st->look_tsc = 0;
    st->last_gpu_seq = 0;
    st->last_gpu_tsc = 0;
    st->gpu_dt_ns = REVO_AL_DEFAULT_DT_NS;
    st->samples = 0;
}

static inline void revo_al_look_on_done(struct revo_al_look *st, uint32_t seq, uint64_t now_tsc, uint64_t hz) {
    const uint64_t seq64 = (uint64_t)seq;
    if (st->last_gpu_seq != 0 && seq64 > st->last_gpu_seq && (seq64 - st->last_gpu_seq) <= 3u &&
        now_tsc > st->last_gpu_tsc) {
        const uint64_t span = seq64 - st->last_gpu_seq;
        const uint64_t dt_ns = revo_tsc_to_ns(now_tsc - st->last_gpu_tsc, hz) / span;
        if (dt_ns >= REVO_AL_MIN_DT_NS && dt_ns <= REVO_AL_MAX_DT_NS)
            st->gpu_dt_ns = (st->gpu_dt_ns * 3ull + dt_ns) / 4ull;
    }
    st->last_gpu_seq = seq64;
    st->last_gpu_tsc = now_tsc;
}

/* Observe `label` at `now_tsc`. Returns 1 when an advance produced a GPU-done update, 0 otherwise. */
static inline int revo_al_look_sample(struct revo_al_look *st, uint32_t label, uint64_t now_tsc, uint64_t hz) {
    if (st->look_tsc == 0) {
        st->look_label = label;
        st->look_tsc = now_tsc;
        return 0;
    }
    const int32_t diff = (int32_t)(label - st->look_label);
    if (now_tsc >= st->look_tsc && diff >= 0) {
        if (label != st->look_label) {
            revo_al_look_on_done(st, label, st->look_tsc, hz);
            st->samples++;
            st->look_label = label;
            st->look_tsc = now_tsc;
            return 1;
        }
        st->look_tsc = now_tsc;
        return 0;
    }
    if (diff < -16) {
        /* Counter reset (new session or stage restart): forget stale timestamps. */
        st->look_label = label;
        st->look_tsc = now_tsc;
        st->last_gpu_seq = 0;
        return 0;
    }
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* REVO_ANTILAG_H */
