/* revo_hitch.h - 30fps frame-time hitch attribution ring buffer for RevoFX.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Inspired by Swordpdf/ps5-fgng (core/hitch.c + loader/blackbox.c; GPL-3.0-or-later).
 * Pure C/C++ with zero syscalls and zero allocations: safe to call inside flip_hook()
 * under a non-blocking try-lock; formatted and fsync'd to disk by hk_thread().
 */
#ifndef REVO_HITCH_H
#define REVO_HITCH_H

#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REVO_HITCH_RING       64u
#define REVO_HITCH_MILD_US    37500u
#define REVO_HITCH_SEVERE_US  50000u
#define REVO_HITCH_PAUSE_US   2000000u

#define REVO_HF_SEVERE  (1u << 0) /* >= 50.0 ms (1.5x 33.33 ms budget) */
#define REVO_HF_QUEUE   (1u << 1) /* VideoOut back-pressure / pending queue wait */
#define REVO_HF_RESET   (1u << 2) /* upscaler / device reset epoch changed */
#define REVO_HF_FOCUS   (1u << 3) /* odd upscaler dispatch shape (e.g. L3+R3 Focus) */
#define REVO_HF_MENU    (1u << 4) /* immediately after exiting 60/120fps menu */

struct revo_hitch_entry {
    uint32_t at_ms;
    uint32_t frame_us;
    uint32_t flags;
    uint32_t seq;
};

struct revo_hitch {
    uint64_t gameplay_frames;
    uint64_t mild_drops;
    uint64_t severe_hitches;
    uint64_t worst_us;
    uint64_t sum_us;
    uint64_t last_tsc;
    uint64_t last_reset_epoch;
    /* 250 us upper bounds through 128 ms. The final bin indicates overflow. */
    uint32_t timings[514];
    uint32_t hist[5]; /* <=34ms, <=37.5ms, <=50ms, <=67ms, >67ms */
    uint32_t ring_head;
    uint32_t post_menu_skip;
    uint32_t post_menu_tag;
    uint8_t prev_in_menu;
    struct revo_hitch_entry ring[REVO_HITCH_RING];
};

static inline void revo_hitch_init(struct revo_hitch *h) {
    memset(h, 0, sizeof(*h));
}

/* Returns 1 when a mild/severe hitch entry was recorded, 0 otherwise. */
static inline int revo_hitch_record(struct revo_hitch *h,
                                    uint64_t now_tsc,
                                    uint64_t tsc_hz,
                                    uint32_t at_ms,
                                    uint32_t seq,
                                    int in_menu,
                                    int queue_wait,
                                    uint64_t reset_epoch,
                                    int focus_odd) {
    if (in_menu) {
        h->prev_in_menu = 1;
        h->last_tsc = 0;
        h->last_reset_epoch = reset_epoch;
        return 0;
    }
    if (h->prev_in_menu) {
        h->prev_in_menu = 0;
        h->post_menu_skip = 2u;
        h->post_menu_tag = 4u;
        h->last_tsc = now_tsc;
        h->last_reset_epoch = reset_epoch;
        return 0;
    }
    if (h->last_tsc == 0 || now_tsc <= h->last_tsc || tsc_hz == 0) {
        h->last_tsc = now_tsc;
        h->last_reset_epoch = reset_epoch;
        return 0;
    }
    const uint64_t delta = now_tsc - h->last_tsc;
    const uint64_t us64 = (delta / tsc_hz) * 1000000ull + (delta % tsc_hz) * 1000000ull / tsc_hz;
    h->last_tsc = now_tsc;

    if (h->post_menu_skip > 0u) {
        h->post_menu_skip--;
        h->last_reset_epoch = reset_epoch;
        return 0;
    }
    if (us64 > REVO_HITCH_PAUSE_US) {
        /* Ignore PS Home / suspend / debugger pauses (> 2 s). */
        h->last_reset_epoch = reset_epoch;
        return 0;
    }

    const uint32_t us = us64 > 0xffffffffull ? 0xffffffffu : (uint32_t)us64;
    const uint32_t bucket = (us + 249u) / 250u;
    h->timings[bucket > 512u ? 513u : bucket]++;
    h->gameplay_frames++;
    h->sum_us += us64;
    if (us64 > h->worst_us)
        h->worst_us = us64;

    if (us <= 34000u)
        h->hist[0]++;
    else if (us <= REVO_HITCH_MILD_US)
        h->hist[1]++;
    else if (us <= REVO_HITCH_SEVERE_US)
        h->hist[2]++;
    else if (us <= 67000u)
        h->hist[3]++;
    else
        h->hist[4]++;

    uint32_t flags = 0u;
    if (us >= REVO_HITCH_SEVERE_US)
        flags |= REVO_HF_SEVERE;
    if (queue_wait)
        flags |= REVO_HF_QUEUE;
    if (reset_epoch != h->last_reset_epoch)
        flags |= REVO_HF_RESET;
    if (focus_odd)
        flags |= REVO_HF_FOCUS;
    if (h->post_menu_tag > 0u) {
        flags |= REVO_HF_MENU;
        h->post_menu_tag--;
    }
    h->last_reset_epoch = reset_epoch;

    if (us >= REVO_HITCH_MILD_US) {
        h->mild_drops++;
        if (flags & REVO_HF_SEVERE)
            h->severe_hitches++;
        struct revo_hitch_entry *e = &h->ring[h->ring_head % REVO_HITCH_RING];
        e->at_ms = at_ms;
        e->frame_us = us;
        e->flags = flags;
        e->seq = seq;
        h->ring_head++;
        return 1;
    }
    return 0;
}

static inline void revo_hitch_flags_str(uint32_t flags, char *buf, size_t cap) {
    if (cap == 0)
        return;
    buf[0] = '\0';
    size_t pos = 0;
    const struct { uint32_t bit; const char *name; } map[] = {
        {REVO_HF_SEVERE, "SEVERE"},
        {REVO_HF_QUEUE,  "QUEUE"},
        {REVO_HF_RESET,  "RESET"},
        {REVO_HF_FOCUS,  "FOCUS"},
        {REVO_HF_MENU,   "MENU"},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (flags & map[i].bit) {
            const int n = snprintf(buf + pos, cap - pos, "%s%s", pos ? "," : "", map[i].name);
            if (n > 0 && (size_t)n < cap - pos)
                pos += (size_t)n;
        }
    }
    if (pos == 0)
        snprintf(buf, cap, "GPU");
}

static inline uint32_t revo_hitch_percentile(const struct revo_hitch *h, unsigned pct) {
    if (!h->gameplay_frames || !pct || pct > 100) return 0;
    const uint64_t rank = (h->gameplay_frames * pct + 99u) / 100u;
    uint64_t scanned = 0;
    for (uint32_t i = 0; i <= 512u; ++i) {
        scanned += h->timings[i];
        if (scanned >= rank) return i * 250u;
    }
    return UINT32_MAX;
}

static inline size_t revo_hitch_format(const struct revo_hitch *h, char *out, size_t cap) {
    if (cap == 0)
        return 0;
    const uint64_t avg_us = h->gameplay_frames ? h->sum_us / h->gameplay_frames : 0ull;
    const unsigned long long avg_ms_i = (unsigned long long)(avg_us / 1000ull);
    const unsigned long long avg_ms_f = (unsigned long long)((avg_us % 1000ull) / 100ull);
    const unsigned long long worst_i = (unsigned long long)(h->worst_us / 1000ull);
    const unsigned long long worst_f = (unsigned long long)((h->worst_us % 1000ull) / 100ull);
    const uint32_t p95 = revo_hitch_percentile(h, 95), p99 = revo_hitch_percentile(h, 99);
    const uint64_t fps = h->sum_us ? h->gameplay_frames * 100000000ull / h->sum_us : 0;
    const uint64_t bad = h->gameplay_frames ? h->severe_hitches * 100000ull / h->gameplay_frames : 0;
    size_t pos = 0;
    int n = snprintf(
        out, cap,
        "revo_hitch: frames=%llu avg=%llu.%llums worst=%llu.%llums mild=%llu severe=%llu "
        "fps=%llu.%02llu p95%s%u.%02ums p99%s%u.%02ums ge50=%llu.%03llu%% "
        "hist=[<=34:%u,<=37.5:%u,<=50:%u,<=67:%u,>67:%u]\n",
        (unsigned long long)h->gameplay_frames,
        avg_ms_i, avg_ms_f, worst_i, worst_f,
        (unsigned long long)h->mild_drops,
        (unsigned long long)h->severe_hitches,
        (unsigned long long)(fps / 100), (unsigned long long)(fps % 100),
        p95 == UINT32_MAX ? ">" : "<=", p95 == UINT32_MAX ? 128 : p95 / 1000, p95 == UINT32_MAX ? 0 : p95 % 1000 / 10,
        p99 == UINT32_MAX ? ">" : "<=", p99 == UINT32_MAX ? 128 : p99 / 1000, p99 == UINT32_MAX ? 0 : p99 % 1000 / 10,
        (unsigned long long)(bad / 1000), (unsigned long long)(bad % 1000),
        h->hist[0], h->hist[1], h->hist[2], h->hist[3], h->hist[4]);
    if (n <= 0)
        return 0;
    pos = (size_t)n < cap ? (size_t)n : cap - 1;

    const uint32_t total = h->ring_head;
    const uint32_t avail = total < REVO_HITCH_RING ? total : REVO_HITCH_RING;
    const uint32_t show = avail < 16u ? avail : 16u;
    const uint32_t start = total - show;
    for (uint32_t i = start; i < total && pos + 64 < cap; i++) {
        const struct revo_hitch_entry *e = &h->ring[i % REVO_HITCH_RING];
        char fbuf[64];
        revo_hitch_flags_str(e->flags, fbuf, sizeof(fbuf));
        n = snprintf(out + pos, cap - pos, "  at=%ums seq=%u ft=%u.%ums flags=%s\n",
                     e->at_ms, e->seq, e->frame_us / 1000u, (e->frame_us % 1000u) / 100u, fbuf);
        if (n <= 0)
            break;
        pos += (size_t)n < cap - pos ? (size_t)n : cap - pos - 1;
    }
    return pos;
}

#ifdef __cplusplus
}
#endif

#endif /* REVO_HITCH_H */
