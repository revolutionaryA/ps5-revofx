/* revo_watersun.h - RevoFX V3.2 built-in Water Sun Fix (zero-FPS-cost shader patch).
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Ported cleanly from Diner0l/GTA6-Water-Sun-Fix (GPL-3.0, src/watersun.c).
 * Fixes the water lighting bug where sun specular reflection ignores cloud cover toward the sun:
 * in PS_ResolveDeferred_0..3, re-encodes one 8-byte SDWA v_cmpx instruction as its 4-byte
 * equivalent and places `v_mul_f32 shadow, shadow, cloud` in the freed 4 bytes.
 *
 * Safety invariant:
 *   - Enable (orig -> patch): writes HIGH 4 bytes (va + 4) BEFORE LOW 4 bytes (va), each read back.
 *   - Disable (patch -> orig): writes LOW 4 bytes (va) BEFORE HIGH 4 bytes (va + 4), each read back.
 *   This guarantees no GPU wave executes a torn 8-byte instruction clobbering the saved exec mask.
 * Pure C11 / C++20 header (zero PS5-specific deps; ASan/UBSan host-tested in revofx_test.cpp).
 */
#ifndef REVO_WATERSUN_H
#define REVO_WATERSUN_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REVO_WATERSUN_NSITES      4u
#define REVO_WATERSUN_MAX_HITS    16u
#define REVO_WATERSUN_OFF_FILE    "/data/viceFx/ps5-revo-watersun-off"
#define REVO_WATERSUN_STATUS_FILE "/data/viceFx/ps5-framegen-logs/ps5-revo-watersun.txt"

#define REVO_WS_PRI_START 0x1068000000ull
#define REVO_WS_PRI_END   0x1076000000ull
#define REVO_WS_ALL_START 0x1060000000ull
#define REVO_WS_ALL_END   0x10F4C00000ull

enum {
    REVO_WS_OFF = 0,
    REVO_WS_SCANNING = 1,
    REVO_WS_ACTIVE = 2,
    REVO_WS_PARTIAL = 3,
    REVO_WS_NOT_FOUND = 4
};

struct revo_ws_def {
    const char *name;
    uint8_t prefix[16];
    uint8_t orig[8];
    uint8_t patch[8];
    uint8_t suffix[8];
};

struct revo_ws_hit {
    int kind;
    uint64_t va;
};

typedef int (*revo_ws_rd_fn)(uint64_t va, void *dst, size_t n, void *ctx);
typedef int (*revo_ws_wr_fn)(uint64_t va, const void *src, size_t n, void *ctx);

static const struct revo_ws_def REVO_WS_DEFS[REVO_WATERSUN_NSITES] = {
    {
        "PS_ResolveDeferred_0",
        {0x6a,0x06,0x86,0x86, 0x03,0x00,0x41,0xd5, 0x12,0x07,0xae,0x01, 0x24,0x04,0xea,0xbe},
        {0xf9,0x00,0x39,0x7c, 0x03,0x00,0x06,0x86},
        {0x11,0x25,0x22,0x10, 0x80,0x06,0x32,0x7c},
        {0x1e,0x00,0x88,0xbf, 0x3f,0x07,0x08,0x06},
    },
    {
        "PS_ResolveDeferred_1",
        {0x6a,0x06,0x86,0x86, 0x00,0x00,0x41,0xd5, 0x21,0x01,0xae,0x01, 0x0c,0x04,0xea,0xbe},
        {0xf9,0x00,0x39,0x7c, 0x00,0x00,0x06,0x86},
        {0x20,0x43,0x40,0x10, 0x80,0x00,0x32,0x7c},
        {0x1e,0x00,0x88,0xbf, 0x23,0x01,0x02,0x06},
    },
    {
        "PS_ResolveDeferred_2",
        {0x6a,0x06,0x86,0x86, 0x05,0x00,0x41,0xd5, 0x0f,0x0b,0xae,0x01, 0x32,0x04,0xea,0xbe},
        {0xf9,0x00,0x39,0x7c, 0x05,0x00,0x06,0x86},
        {0x0e,0x1f,0x1c,0x10, 0x80,0x0a,0x32,0x7c},
        {0x1e,0x00,0x88,0xbf, 0x0d,0x0b,0x0c,0x06},
    },
    {
        "PS_ResolveDeferred_3",
        {0x6a,0x06,0x86,0x86, 0x00,0x00,0x41,0xd5, 0x11,0x01,0xae,0x01, 0x06,0x04,0xea,0xbe},
        {0xf9,0x00,0x39,0x7c, 0x00,0x00,0x06,0x86},
        {0x10,0x23,0x20,0x10, 0x80,0x00,0x32,0x7c},
        {0x1e,0x00,0x88,0xbf, 0x20,0x01,0x02,0x06},
    },
};

/* Returns 0 = original, 1 = patched, -1 = unknown / half-written / invalid index. */
static inline int revo_ws_classify_bytes(int k, const uint8_t cur[8]) {
    if (k < 0 || (uint32_t)k >= REVO_WATERSUN_NSITES || !cur)
        return -1;
    if (memcmp(cur, REVO_WS_DEFS[k].orig, 8u) == 0)
        return 0;
    if (memcmp(cur, REVO_WS_DEFS[k].patch, 8u) == 0)
        return 1;
    return -1;
}

/* Scans `len` usable bytes starting at `base_va` (caller must provide `len + 32` readable bytes in `buf`
 * so boundary matches are checked without overrun). Returns number of unique shader kinds seen in this call. */
static inline uint32_t revo_ws_scan_chunk(const uint8_t *buf,
                                          size_t usable_len,
                                          size_t buf_len,
                                          uint64_t base_va,
                                          struct revo_ws_hit *hits,
                                          uint32_t *nhits,
                                          uint32_t max_hits) {
    if (!buf || !hits || !nhits || buf_len < 32u)
        return 0u;
    const size_t limit = (usable_len + 32u <= buf_len) ? usable_len : (buf_len - 32u);
    uint32_t seen_mask = 0u;
    for (size_t i = 0u; i <= limit; i += 4u) {
        if (i + 32u > buf_len)
            break;
        if (buf[i] != 0x6au || buf[i + 1u] != 0x06u)
            continue;
        for (uint32_t k = 0u; k < REVO_WATERSUN_NSITES; k++) {
            if (memcmp(buf + i, REVO_WS_DEFS[k].prefix, 16u) != 0)
                continue;
            if (memcmp(buf + i + 24u, REVO_WS_DEFS[k].suffix, 8u) != 0)
                continue;
            if (revo_ws_classify_bytes((int)k, buf + i + 16u) < 0)
                continue;
            const uint64_t site_va = base_va + (uint64_t)i + 16u;
            int dup = 0;
            for (uint32_t h = 0u; h < *nhits; h++) {
                if (hits[h].kind == (int)k && hits[h].va == site_va) {
                    dup = 1;
                    break;
                }
            }
            if (!dup && *nhits < max_hits) {
                hits[*nhits].kind = (int)k;
                hits[*nhits].va = site_va;
                (*nhits)++;
            }
            seen_mask |= (1u << k);
        }
    }
    uint32_t cnt = 0u;
    for (uint32_t k = 0u; k < REVO_WATERSUN_NSITES; k++)
        if (seen_mask & (1u << k))
            cnt++;
    return cnt;
}

static inline int revo_ws_put4_verify(uint64_t va,
                                      const uint8_t want[4],
                                      revo_ws_rd_fn rd_fn,
                                      revo_ws_wr_fn wr_fn,
                                      void *ctx) {
    uint8_t chk[4] = {0, 0, 0, 0};
    if (wr_fn(va, want, 4u, ctx) != 0)
        return -1;
    if (rd_fn(va, chk, 4u, ctx) != 0)
        return -1;
    return memcmp(chk, want, 4u) == 0 ? 0 : -1;
}

/* Safely transitions one Water Sun shader site between orig (0) and patched (1).
 * Returns 0 on success (including already in desired state), -1 on refusal/error. */
static inline int revo_ws_apply_site(int k,
                                     uint64_t va,
                                     int enable,
                                     revo_ws_rd_fn rd_fn,
                                     revo_ws_wr_fn wr_fn,
                                     void *ctx) {
    if (k < 0 || (uint32_t)k >= REVO_WATERSUN_NSITES || !rd_fn || !wr_fn)
        return -1;
    uint8_t cur[8] = {0};
    if (rd_fn(va, cur, 8u, ctx) != 0)
        return -1;
    const int st = revo_ws_classify_bytes(k, cur);
    if (st < 0)
        return -1;
    const int want = enable ? 1 : 0;
    if (st == want)
        return 0;
    if (want == 1) {
        /* Enable: HIGH dword (+4) FIRST, then LOW dword (+0). */
        if (revo_ws_put4_verify(va + 4u, REVO_WS_DEFS[k].patch + 4u, rd_fn, wr_fn, ctx) != 0)
            return -1;
        if (revo_ws_put4_verify(va, REVO_WS_DEFS[k].patch, rd_fn, wr_fn, ctx) != 0)
            return -1;
    } else {
        /* Disable: LOW dword (+0) FIRST, then HIGH dword (+4). */
        if (revo_ws_put4_verify(va, REVO_WS_DEFS[k].orig, rd_fn, wr_fn, ctx) != 0)
            return -1;
        if (revo_ws_put4_verify(va + 4u, REVO_WS_DEFS[k].orig + 4u, rd_fn, wr_fn, ctx) != 0)
            return -1;
    }
    if (rd_fn(va, cur, 8u, ctx) != 0)
        return -1;
    return revo_ws_classify_bytes(k, cur) == want ? 0 : -1;
}

static inline size_t revo_ws_format_status(int state, uint32_t found, uint32_t fixed, char *buf, size_t cap) {
    if (!buf || cap == 0u)
        return 0u;
    const char *label = "UNKNOWN";
    switch (state) {
    case REVO_WS_OFF:       label = "OFF"; break;
    case REVO_WS_SCANNING:  label = "SCANNING"; break;
    case REVO_WS_ACTIVE:    label = "ACTIVE"; break;
    case REVO_WS_PARTIAL:   label = "PARTIAL"; break;
    case REVO_WS_NOT_FOUND: label = "NOT_FOUND"; break;
    default: break;
    }
    const int n = snprintf(buf, cap, "watersun: %s (%u/%u found, %u fixed)\n",
                           label, (unsigned)found, (unsigned)REVO_WATERSUN_NSITES, (unsigned)fixed);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}

static inline int revo_ws_parse_status_state(const char *line) {
    if (!line)
        return REVO_WS_NOT_FOUND;
    if (strstr(line, "ACTIVE"))    return REVO_WS_ACTIVE;
    if (strstr(line, "PARTIAL"))   return REVO_WS_PARTIAL;
    if (strstr(line, "SCANNING"))  return REVO_WS_SCANNING;
    if (strstr(line, "OFF"))       return REVO_WS_OFF;
    return REVO_WS_NOT_FOUND;
}

#ifdef __cplusplus
}
#endif

#endif /* REVO_WATERSUN_H */
