/* revo_hdr_detect.h - RevoFX V2.1 standalone 10-bit HDR10 vs 8-bit SDR display-buffer detector.
 *
 * Extracted from mvfg.inc (mvfg_detect_hdr) so RevoFX can strip G6_MVFG (mvfg.inc, mvfg_spv.h,
 * lsfg_hdr.inc, post_rcas.inc) completely while preserving automatic HDR10 detection for the
 * in-game menu overlay, loading progress card, and FSR4 RCAS/color paths.
 *
 * Host-testable: define REVO_HOST_TEST before including to compile only the pure classifier and
 * hysteresis state machine without PS5 buffer globals.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

/* Classify a sampled display buffer from its top bytes (byte 3 of each 32-bit pixel):
 *   8-bit SDR: alpha byte is nearly always 0xff (or mostly < 0xc0).
 *   10-bit HDR (2:10:10:10): 2-bit opaque alpha keeps byte >= 0xc0 while top 6 bits of a color
 *   channel vary with the picture (so not nearly all 0xff).
 * Returns: 1 = 10-bit HDR, 0 = 8-bit SDR, -1 = undecided. */
static inline int revo_hdr_classify(uint32_t ge_c0, uint32_t ff, uint32_t n)
{
    if (n == 0u)
        return -1;
    if (ge_c0 >= n * 19u / 20u && ff < n * 9u / 10u)
        return 1;
    if (ff >= n * 19u / 20u || ge_c0 < n / 2u)
        return 0;
    return -1;
}

#define REVO_HDR_VOTES_NEEDED 3

/* Pure vote hysteresis step.
 * force: 1 = forced HDR (/data/viceFx/ps5-fg-hdr), 0 = forced SDR (/data/viceFx/ps5-fg-sdr), -1 = auto.
 * sample: output of revo_hdr_classify() (1, 0, or -1).
 * Updates *hdr and *votes; returns true when *hdr changed. */
static inline bool revo_hdr_vote_step(int force, int sample, bool *hdr, int *votes)
{
    const bool prev = *hdr;
    if (force == 1)
    {
        *hdr = true;
        *votes = 0;
        return *hdr != prev;
    }
    if (force == 0)
    {
        *hdr = false;
        *votes = 0;
        return *hdr != prev;
    }
    if (sample < 0)
    {
        *votes = 0;
        return false;
    }
    const bool want = (sample == 1);
    if (want == *hdr)
    {
        *votes = 0;
        return false;
    }
    if (++(*votes) >= REVO_HDR_VOTES_NEEDED)
    {
        *hdr = want;
        *votes = 0;
        return true;
    }
    return false;
}

#ifndef REVO_HOST_TEST
/* Runtime state (compatible with menu.inc / fsr4_f4.inc references to g_fg_hdr). */
static volatile bool g_fg_hdr = false;
static int g_revo_hdr_votes = 0;
static volatile bool g_revo_hdr_voted = false;

static inline int revo_hdr_sample_buf(const volatile uint8_t *b)
{
    if (!b)
        return -1;
    const uint32_t npx = 3840u * 2176u, n = 4096u;
    uint32_t ge_c0 = 0, ff = 0;
    for (uint32_t i = 0; i < n; i++)
    {
        const uint32_t px = (uint32_t)(((uint64_t)i * 2654435761ull + 12345ull) % npx);
        const uint8_t top = b[(size_t)px * 4u + 3u];
        ge_c0 += top >= 0xc0u;
        ff += top == 0xffu;
    }
    return revo_hdr_classify(ge_c0, ff, n);
}

static inline void revo_hdr_poll(void)
{
    struct stat st;
    const bool force_hdr = (stat("/data/viceFx/ps5-fg-hdr", &st) == 0);
    const bool force_sdr = (stat("/data/viceFx/ps5-fg-sdr", &st) == 0);
    const int force = force_hdr ? 1 : force_sdr ? 0 : -1;
    const int sample = (force >= 0) ? force : revo_hdr_sample_buf((const volatile uint8_t *)(uintptr_t)game_buf(0));
    bool cur = __atomic_load_n(&g_fg_hdr, __ATOMIC_RELAXED);
    const bool changed = revo_hdr_vote_step(force, sample, &cur, &g_revo_hdr_votes);
    if (sample >= 0)
        __atomic_store_n(&g_revo_hdr_voted, true, __ATOMIC_RELEASE);
    if (changed)
    {
        __atomic_store_n(&g_fg_hdr, cur, __ATOMIC_RELEASE);
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "hdr: display buffer switched to %s (%s)\n",
             cur ? "10-bit HDR10" : "8-bit SDR",
             force == 1 ? "forced hdr" : force == 0 ? "forced sdr" : "auto-detected");
    }
}
#endif
