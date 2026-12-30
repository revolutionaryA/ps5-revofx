/* SPDX-License-Identifier: GPL-3.0-or-later */
/* lod_bias_math.h - Pure IEEE-754 precision FSR4 texture LOD bias math (host-tested).
 * Zero libm dependency, safe on GTA VI's render thread (lod_bias.inc).
 *
 * GTA VI's fallback upscaler (+0xa8 mode 1) uses log2(rw/ow) - 1.0, which produces overly harsh negative mip
 * bias (-1.78 at 1260p->4K, -2.0 at 1080p->4K) and causes distant foliage/wire shimmering under ML upscalers.
 * Mode 2 (+0xa8 = 2, +0xb0 = float) lets RevoFX supply AMD FSR4's recommended bias:
 *     clamp(log2(rw / ow) - 0.15, -1.50, 0.0)
 * quantized by the game's sampler builder into 1/16 steps toward zero. */
#pragma once

#include <stdint.h>
#include <string.h>

static inline float lb_log2f(float x)
{
    if (x <= 0.0f)
        return 0.0f;
    uint32_t u = 0u;
    memcpy(&u, &x, 4);
    const int exp = (int)((u >> 23) & 0xffu) - 127;
    u = (u & 0x007fffffu) | 0x3f800000u; /* mantissa m in [1, 2) */
    float m = 1.0f;
    memcpy(&m, &u, 4);
    /* Pade/atanh series: ln(m) = 2*t*(1 + t^2/3 + t^4/5), t = (m-1)/(m+1) in [0, 1/3). Max error < 0.00025. */
    const float t = (m - 1.0f) / (m + 1.0f);
    const float t2 = t * t;
    const float frac = 2.88539008f * t * (1.0f + t2 * (0.33333334f + t2 * 0.2f));
    return (float)exp + frac;
}

static inline float lb_fsr4_bias(uint32_t rw, uint32_t ow)
{
    if (rw == 0u || ow == 0u || rw >= ow)
        return 0.0f;
    float b = lb_log2f((float)rw / (float)ow) - 0.15f;
    if (b < -1.50f)
        b = -1.50f;
    if (b > 0.0f)
        b = 0.0f;
    return b;
}

static inline uint32_t lb_float_bits(float v)
{
    uint32_t u = 0u;
    memcpy(&u, &v, 4);
    return u;
}

static inline int lb_bias_bits_sane(uint32_t bits)
{
    const uint32_t exp = (bits >> 23) & 0xffu;
    if (exp == 0xffu) /* NaN / Inf */
        return 0;
    float v = 0.0f;
    memcpy(&v, &bits, 4);
    return v >= -8.0f && v <= 8.0f;
}
