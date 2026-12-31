/* revo_budget.h - RevoFX V2.2 real GTA VI GPU VRAM budget telemetry (read-only + warning).
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from Swordpdf/ps5-fgng (loader/budget.c; GPL-3.0-or-later).
 * Self-decodes GTA VI's RIP-relative budget counters directly around the verified "gpumem"
 * immediate site (0x08880de4 on 01.002.001, mapped on 01.003.001 via GP_NOW) so it never
 * hardcodes private 01.003.001 data addresses. Fail-open on any byte mismatch.
 *
 * Policy (user confirmed): read-only telemetry + lightweight warning banner at >=95% or
 * refused > 0. NEVER auto-downgrades resolution or graphics settings.
 */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define REVO_BUDGET_FILE "/data/viceFx/ps5-framegen-logs/ps5-revo-budget.txt"
#define REVO_BUDGET_WARN_PCT 95u

struct revo_budget_addrs
{
    uint64_t in_use_va;
    uint64_t on_va;
    uint64_t refused_va;
    uint64_t budget_va;
    int valid;
};

struct revo_budget_state
{
    uint64_t in_use_bytes;
    uint64_t peak_bytes;
    uint64_t budget_bytes;
    uint32_t pct;
    uint8_t on;
    uint8_t refused_now;
    uint32_t refused_total;
    uint8_t warn;
    uint32_t polls;
    int valid;
};

static inline int32_t revo_budget_le32(const uint8_t *p)
{
    const uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)u;
}

static inline int revo_budget_va_plausible(uint64_t va, uint64_t base_va)
{
    return va >= base_va + 0x0a000000ull && va < base_va + 0x14000000ull;
}

/* Decode in_use, on, and refused RIP-relative operands around the 8-byte gpumem immediate at site_va.
 * code[0..len-1] is read starting at (site_va - mov_off). Returns 1 iff all 3 addresses decoded cleanly. */
static inline int revo_budget_decode_site(uint64_t site_va, uint64_t game_base,
                                          const uint8_t *code, size_t len, size_t mov_off,
                                          struct revo_budget_addrs *out)
{
    memset(out, 0, sizeof(*out));
    if (!code || mov_off >= len || len < 16u)
        return 0;
    const uint64_t win_va = site_va - (uint64_t)mov_off;
    uint64_t in_use = 0, on = 0, refused = 0;

    /* Backward scan for:
     *   48 03 15 <disp32>    add rdx, [rip+disp32]   (in_use)
     *   80 3d <disp32> 00    cmp byte [rip+disp32], 0 (on) */
    for (size_t i = 0; i + 7u <= mov_off; i++)
    {
        if (code[i] == 0x48u && code[i + 1u] == 0x03u && code[i + 2u] == 0x15u)
        {
            const uint64_t target = (uint64_t)((int64_t)(win_va + i + 7u) + (int64_t)revo_budget_le32(&code[i + 3u]));
            if (revo_budget_va_plausible(target, game_base))
                in_use = target;
        }
        else if (code[i] == 0x80u && code[i + 1u] == 0x3du && code[i + 6u] == 0x00u)
        {
            const uint64_t target = (uint64_t)((int64_t)(win_va + i + 7u) + (int64_t)revo_budget_le32(&code[i + 2u]));
            if (revo_budget_va_plausible(target, game_base))
                on = target;
        }
    }

    /* Forward scan for:
     *   c6 05 <disp32> 01    mov byte [rip+disp32], 1 (refused) */
    for (size_t i = mov_off; i + 7u <= len; i++)
    {
        if (code[i] == 0xc6u && code[i + 1u] == 0x05u && code[i + 6u] == 0x01u)
        {
            const uint64_t target = (uint64_t)((int64_t)(win_va + i + 7u) + (int64_t)revo_budget_le32(&code[i + 2u]));
            if (revo_budget_va_plausible(target, game_base))
            {
                refused = target;
                break;
            }
        }
    }

    if (!in_use || !on || !refused)
        return 0;
    out->in_use_va = in_use;
    out->on_va = on;
    out->refused_va = refused;
    out->budget_va = site_va;
    out->valid = 1;
    return 1;
}

/* Update state from one raw snapshot; returns 1 when warn state just transitioned 0 -> 1. */
static inline int revo_budget_update(struct revo_budget_state *st,
                                     uint64_t in_use, uint64_t budget,
                                     uint8_t on, uint8_t refused)
{
    if (!st)
        return 0;
    const uint8_t prev_warn = st->warn;
    st->in_use_bytes = in_use;
    if (in_use > st->peak_bytes && in_use < (UINT64_C(16) << 30))
        st->peak_bytes = in_use;
    st->budget_bytes = budget;
    st->on = on;
    st->refused_now = refused ? 1u : 0u;
    if (refused)
        st->refused_total++;
    st->pct = (budget > 0u) ? (uint32_t)((in_use >= budget) ? 100u : (in_use * 100ull) / budget) : 0u;
    st->warn = (on && (st->pct >= REVO_BUDGET_WARN_PCT || st->refused_total > 0u)) ? 1u : 0u;
    st->polls++;
    st->valid = (budget >= (UINT64_C(1024) << 20) && budget <= (UINT64_C(16) << 30)) ? 1 : 0;
    return (!prev_warn && st->warn) ? 1 : 0;
}

static inline size_t revo_budget_format(const struct revo_budget_state *st, char *buf, size_t cap)
{
    if (!st || !buf || cap == 0u)
        return 0u;
    const int n = snprintf(buf, cap,
                           "revo_budget: in_use=%lluMiB peak=%lluMiB budget=%lluMiB pct=%u%% refused=%u warn=%u\n",
                           (unsigned long long)(st->in_use_bytes >> 20),
                           (unsigned long long)(st->peak_bytes >> 20),
                           (unsigned long long)(st->budget_bytes >> 20),
                           (unsigned)st->pct,
                           (unsigned)st->refused_total,
                           (unsigned)st->warn);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}
