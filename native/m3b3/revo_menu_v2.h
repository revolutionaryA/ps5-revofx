/* revo_menu_v2.h - RevoFX V2.1 single-source-of-truth menu layout, switches, and pure helpers.
 *
 * Shared by menu_draw.h, menu.inc, menu_lk.inc, upscale_live.inc, fsr4_f4.inc, and revofx_test.cpp.
 * Pure C/C++ with zero PS5 dependencies so every rule is ASan/UBSan host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* ---- Unified stats / FPS overlay enum (replaces separate IT_OVERLAY + IT_OVLPOS rows) ---- */
enum
{
    REVO_OVL_OFF = 0,
    REVO_OVL_TOP = 1,
    REVO_OVL_BOTTOM = 2,
    REVO_OVL_GAME = 3,
    REVO_OVL_COUNT = 4
};

static inline int revo_ovl_from_switches(bool stats, bool game_fps, bool bottom)
{
    if (game_fps)
        return REVO_OVL_GAME;
    if (stats)
        return bottom ? REVO_OVL_BOTTOM : REVO_OVL_TOP;
    return REVO_OVL_OFF;
}

static inline void revo_ovl_to_switches(int val, bool *stats, bool *game_fps, bool *bottom)
{
    if (stats)
        *stats = (val == REVO_OVL_TOP || val == REVO_OVL_BOTTOM);
    if (game_fps)
        *game_fps = (val == REVO_OVL_GAME);
    if (bottom)
        *bottom = (val == REVO_OVL_BOTTOM);
}

/* ---- Independent visual cleanup switches (all absent = OFF by default) ---- */
#define REVO_SW_VIG_ON   "revo-vig-on"
#define REVO_SW_CA_ON    "revo-ca-on"
#define REVO_SW_GRAIN_ON "revo-grain-on"

/* ---- Hidden best-practice locks (A5): default ON, emergency opt-out via Phone WebUI (:6160) ---- */
#define REVO_SW_RUN_TAA       "fsr4-run-taa"
#define REVO_SW_UPSCALE_RESET "upscale-reset"

/* ---- Stale V1.x graphics override switches cleared by V2.1 (stock PS5 graphics only) ---- */
#define REVO_SW_WEATHER_OFF "patch-weather-off"

static inline bool revo_skip_taa_effective(bool run_taa_flag)
{
    return !run_taa_flag;
}

static inline bool revo_keep_upscale_effective(bool reset_flag)
{
    return !reset_flag;
}

/* Convert the 3 independent visual flags (absent=OFF, present=GAME original) to Timecycle look fields. */
static inline void revo_visual_flags_to_lk(bool vig_on, bool ca_on, bool grain_on,
                                           int *gvig, int *glens, int *ggrain)
{
    if (gvig)
        *gvig = vig_on ? 100 : 0;
    if (glens)
        *glens = ca_on ? 1 : 0;
    if (ggrain)
        *ggrain = grain_on ? 1 : 0;
}

/* True when all three visual cleanup flags are at game original (so no look tick is needed next launch). */
static inline bool revo_visual_all_stock(bool vig_on, bool ca_on, bool grain_on)
{
    return vig_on && ca_on && grain_on;
}

/* ---- Minimal 2-page layout builders (<= 10 rows per page, shared by menu_draw.h & tests) ---- */
#define REVO_V2_MAX_ROWS 10

static inline int revo_v2_build_page0(bool has_render,
                                      int it_upscaler, int it_output, int it_render, int it_lodbias,
                                      int it_rcas, int it_revo2k, int it_revohz, int it_antilag,
                                      int it_tuning, int it_lang,
                                      int out_ids[REVO_V2_MAX_ROWS])
{
    int n = 0;
    out_ids[n++] = it_upscaler;
    out_ids[n++] = it_output;
    if (has_render)
    {
        out_ids[n++] = it_render;
        out_ids[n++] = it_lodbias;
    }
    out_ids[n++] = it_rcas;
    out_ids[n++] = it_revo2k;
    out_ids[n++] = it_revohz;
    out_ids[n++] = it_antilag;
    out_ids[n++] = it_tuning;
    out_ids[n++] = it_lang;
    return n;
}

static inline int revo_v2_build_page1(int it_vignette, int it_ca, int it_grain,
                                      int it_blur, int it_weather, int it_fov,
                                      int it_skipintro, int it_overlay,
                                      int it_menukey, int it_xml,
                                      int out_ids[REVO_V2_MAX_ROWS])
{
    int n = 0;
    out_ids[n++] = it_vignette;
    out_ids[n++] = it_ca;
    out_ids[n++] = it_grain;
    out_ids[n++] = it_blur;
    out_ids[n++] = it_weather;
    out_ids[n++] = it_fov;
    out_ids[n++] = it_skipintro;
    out_ids[n++] = it_overlay;
    out_ids[n++] = it_menukey;
    out_ids[n++] = it_xml;
    return n;
}
