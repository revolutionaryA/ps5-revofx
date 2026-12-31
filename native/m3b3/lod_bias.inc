/* lod_bias.inc (included by mvview.inc) - the game's own texture LOD bias for a lower render size, live (2026-12,
 * AI-assisted). Below the output the game's samplers keep the output's mip bias, so textures are softer than the
 * render size needs. The game has the setting itself; this file only turns it on.
 *
 * DATA WRITES ONLY: one field of the fallback upscaler (MV_OBJ_FALLBACK); no game code is read or written.
 *  - The game's apply (0x62eae60, our slot-13 hook, the game's render thread) reads the mode +0xa8 every call
 *    (0x62ebac5): 0 -> bias 0; 1 -> log2(render w +0x44 / output w +0x4c) - 1 (0x62ecda5); 2 -> the float at +0xb0.
 *    When the result differs from the global 0xe392a48 it stores it and re-makes the sampler descriptors itself
 *    (0x62ecded..0x62ece65 -> 0x394d3f0): every sampler in use, the bias in 1/16 steps toward zero. No device reset.
 *  - With /data/viceFx/ps5-fg-lodbias-auto we write mode 1 from the apply hook right before the original apply (same
 *    thread, nothing races), only while render < output: 1080 -> 1440 gives -1.415 (-1.375 in the samplers). The
 *    game computes it from the sizes of each apply, so a live render change (upscale_live.inc) is followed by itself;
 *    if the game's reset puts its own mode back, the next apply writes ours again.
 *  - No switch, or render at the output size: the game's own mode back (nothing written if we never wrote). Before
 *    the first write the game's mode must be 0..2, else nothing is written this session (logged). */

#include "lod_bias_math.h"

#define LB_LOG "/data/viceFx/ps5-framegen-logs/ps5-worker.txt"
#define LB_FLAG "/data/viceFx/ps5-fg-lodbias-auto"
#define LB_FLAG_GAME "/data/viceFx/ps5-fg-lodbias-game" /* opt-in fallback to GTA VI's legacy mode 1 (log2 - 1.0) */
#define LB_BIAS_NOW (GAME_BASE + GB(0xe392a48ull)) /* float: the bias the samplers were last made with */

static volatile bool g_lb_want = false; /* worker -> hook */
static volatile bool g_lb_want_game = false; /* worker -> hook: force legacy mode 1 instead of RevoFX mode 2 */
static volatile bool g_lb_refused = false;
static volatile uint32_t g_lb_refused_mode = 0;
static volatile bool g_lb_mode2_refused = false;
static volatile uint32_t g_lb_mode2_bad = 0;
static volatile uint64_t g_lb_writes = 0;
static bool g_lb_active = false; /* the hook's own (render thread): our mode is in */
static bool g_lb_mode2_ok = true; /* render thread: original +0xb0 passed sanity check */
static uint32_t g_lb_saved_mode = 0;
static uint32_t g_lb_saved_bias = 0;

/* the apply hook (mvview.inc), right before the original apply */
static void lb_apply_before(uint64_t b)
{
    if (b != MV_OBJ_FALLBACK || !mv_plausible(b))
        return;
    volatile uint32_t *const mode = (volatile uint32_t *)(uintptr_t)(b + 0xa8);
    volatile uint32_t *const bias_f = (volatile uint32_t *)(uintptr_t)(b + 0xb0);
    bool on = !g_lb_refused && __atomic_load_n(&g_lb_want, __ATOMIC_ACQUIRE);
    uint32_t rw = 0u, ow = 0u;
    if (on) /* only below the output */
    {
        rw = *(const volatile uint32_t *)(uintptr_t)(b + 0x44);
        ow = *(const volatile uint32_t *)(uintptr_t)(b + 0x4c);
        on = rw != 0u && rw < ow;
    }
    if (!on)
    {
        if (g_lb_active) /* the game's own mode & custom bias back */
        {
            *mode = g_lb_saved_mode;
            if (g_lb_mode2_ok)
                *bias_f = g_lb_saved_bias;
            g_lb_active = false;
            __atomic_add_fetch(&g_lb_writes, 1u, __ATOMIC_RELEASE);
        }
        return;
    }
    if (!g_lb_active)
    {
        const uint32_t m0 = *mode;
        if (m0 > 2u)
        {
            g_lb_refused_mode = m0;
            __atomic_store_n(&g_lb_refused, true, __ATOMIC_RELEASE);
            return;
        }
        g_lb_saved_mode = m0;
        const uint32_t b0 = *bias_f;
        g_lb_saved_bias = b0;
        if (lb_bias_bits_sane(b0))
        {
            g_lb_mode2_ok = true;
        }
        else
        {
            g_lb_mode2_ok = false;
            g_lb_mode2_bad = b0;
            __atomic_store_n(&g_lb_mode2_refused, true, __ATOMIC_RELEASE);
        }
        g_lb_active = true;
    }
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
    if (g_lb_mode2_ok && !__atomic_load_n(&g_lb_want_game, __ATOMIC_ACQUIRE))
    {
        const uint32_t want_bits = lb_float_bits(lb_fsr4_bias(rw, ow));
        if (*mode != 2u || *bias_f != want_bits)
        {
            *bias_f = want_bits;
            *mode = 2u;
            __atomic_add_fetch(&g_lb_writes, 1u, __ATOMIC_RELEASE);
        }
        return;
    }
#endif
    if (*mode != 1u) /* the first write, or ours again after the game's reset */
    {
        if (g_lb_mode2_ok && *bias_f != g_lb_saved_bias)
            *bias_f = g_lb_saved_bias;
        *mode = 1u;
        __atomic_add_fetch(&g_lb_writes, 1u, __ATOMIC_RELEASE);
    }
}

/* the worker (mvview_poll): the switch, and what the samplers were made with after a change */
static bool g_lb_want_seen = false, g_lb_want_game_seen = false, g_lb_refused_logged = false, g_lb_m2_refused_logged = false;
static uint64_t g_lb_writes_seen = 0;
static uint32_t g_lb_sizes_seen = 0;
static int g_lb_readback = 0; /* polls left before the read-back line */
static void lod_bias_poll(void)
{
    if (!g_ul_ready || !mv_plausible(MV_OBJ_FALLBACK))
        return;
    const uint64_t b = MV_OBJ_FALLBACK;
    if (g_lb_refused && !g_lb_refused_logged)
    {
        g_lb_refused_logged = true;
        flog(LB_LOG, "lodbias: REFUSED - +0xa8 %u (want 0..2): nothing written\n", g_lb_refused_mode);
    }
    if (g_lb_mode2_refused && !g_lb_m2_refused_logged)
    {
        g_lb_m2_refused_logged = true;
        flog(LB_LOG, "lodbias: +0xb0 initial bits %#x out of [-8, 8]: falling back to game mode 1\n", g_lb_mode2_bad);
    }
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
    const bool want = __atomic_load_n(&g_revo_live_tex_detail, __ATOMIC_ACQUIRE) != 0;
    const bool want_game = false;
#else
    const bool want = sw_on(LB_FLAG);
    const bool want_game = sw_on(LB_FLAG_GAME);
#endif
    if (want != g_lb_want_seen || want_game != g_lb_want_game_seen)
    {
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
        flog(LB_LOG, "lodbias: %s\n",
             !want       ? "OFF (the game's own)"
             : want_game ? "AUTO (game mode 1: log2(rw/ow) - 1.0 via ps5-fg-lodbias-game)"
                         : "AUTO (RevoFX FSR4 precision mode 2: clamp(log2(rw/ow) - 0.15, -1.50, 0.0))");
#else
        flog(LB_LOG, "lodbias: %s\n", want ? "AUTO (below the output)" : "OFF (the game's own)");
#endif
        __atomic_store_n(&g_lb_want_game, want_game, __ATOMIC_RELEASE);
        __atomic_store_n(&g_lb_want, want, __ATOMIC_RELEASE);
        g_lb_want_seen = want;
        g_lb_want_game_seen = want_game;
        g_lb_readback = 4;
    }
    const uint64_t wr = __atomic_load_n(&g_lb_writes, __ATOMIC_ACQUIRE);
    const uint32_t rw = *(const volatile uint32_t *)(uintptr_t)(b + 0x44);
    if ((wr != g_lb_writes_seen || (want && rw != g_lb_sizes_seen)) && g_lb_readback < 2)
        g_lb_readback = 2; /* a write of the hook's own, or a render change while AUTO is on */
    g_lb_writes_seen = wr, g_lb_sizes_seen = rw;
    if (g_lb_readback > 0 && --g_lb_readback == 0)
    {
        float bias;
        const uint32_t bb = *(const volatile uint32_t *)(uintptr_t)LB_BIAS_NOW;
        memcpy(&bias, &bb, 4);
        flog(LB_LOG, "lodbias: samplers made with %.3f (%.4f in 1/16 steps), mode %u, render %ux%u -> %ux%u, writes %llu\n",
             (double)bias, (double)((float)(int)(bias * 16.0f) / 16.0f), *(const volatile uint32_t *)(uintptr_t)(b + 0xa8),
             rw, *(const volatile uint32_t *)(uintptr_t)(b + 0x48), *(const volatile uint32_t *)(uintptr_t)(b + 0x4c),
             *(const volatile uint32_t *)(uintptr_t)(b + 0x50), (unsigned long long)wr);
    }
}
