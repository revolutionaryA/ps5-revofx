/* revofx_test.cpp - host test for RevoFX pure 30fps native ultra-quality mode (REVO_QUALITY_ONLY=1).
 *
 * Verifies:
 *   1. All 3 RevoFX presets (2K30 ULTRA, 4K30 MAX, EXTREME) build valid 99-row tables that pass ss_table_check_ex.
 *   2. Bidirectional upward SS_OP_SET works for unlocked rows (DirectionalShadowQuality 0..3, AnisotropicFiltering 16x,
 *      SmallCullThreshold, AmbientLightingQuality, HairQuality, TerrainQuality, VolumetricsRaymarchQuality, Water*).
 *   3. Safety fuse: without SS_F_UP_OK, upward sets are refused; values above r->max are rejected.
 *   4. menu_draw.h under REVO_QUALITY_ONLY=1 + G6_FSR4_F4=1:
 *      - Main page has 7 rows with zero frame-generation rows (IT_MODE / IT_F4FG / IT_FGMULT / IT_GEN absent);
 *      - Tuning page has 5 rows with zero frame-generation rows;
 *      - Game graphics hub has 5 presets (2K30 ULTRA, 4K30 MAX, EXTREME, GAME, SERIES X);
 *      - Every page <= MD_MAX_ITEMS (10) rows, every label <= 520 px, every help text has 2 lines <= 848 px;
 *      - md_render renders every RevoFX page cleanly under ASan + UBSan.
 *
 *   bash native/one/tests/run_revofx_test.sh */
#ifndef REVO_QUALITY_ONLY
#define REVO_QUALITY_ONLY 1
#endif
#ifndef G6_FSR4_F4
#define G6_FSR4_F4 1
#endif

#include <arpa/inet.h>
#include <dirent.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../seriess_build.h"
#include "../gamegfx_file.h"
#include "../revo_guard.h"
#include "../revo_budget.h"
#include "../../auto/revo_web.h"
#include "../../m3b3/lod_bias_math.h"
#include "../../m3b3/revo_antilag.h"
#include "../../m3b3/revo_hitch.h"
#include "../../m3b3/revo_pace.h"
#define REVO_HOST_TEST 1
#include "../../m3b3/revo_hdr_detect.h"
#include "../../m3b3/revo_menu_v2.h"
#include "../../m3b3/revo_rest.h"
#include "../../m3b3/revo_vrr.h"
#include "../../m3b3/revo_config.h"
#include "../../m3b3/revo_display_policy.h"
#include "../../../src/ui/locale/revo_locale.h"
#include "../../m3b3/revo_stab.h"
#include "../../m3b3/menu_draw.h"
#include "../../../src/graphics/revo_watersun.h"

static int g_fails = 0;
static int g_checks = 0;

#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        g_checks++;                                                                                                    \
        if (!(c)) {                                                                                                    \
            g_fails++;                                                                                                 \
            printf("FAIL (line %d): ", __LINE__);                                                                      \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static const ss_row *find_row(const char *name)
{
    for (int i = 0; i < SS3_NROWS; i++)
        if (strcmp(k_ss_rows[i].name, name) == 0)
            return &k_ss_rows[i];
    return nullptr;
}

static const uint8_t *find_tab_row(const uint8_t *tab, int nrows, unsigned bit)
{
    for (int i = 0; i < nrows; i++)
        if (tab[i * SS_ROW_LEN + 3] == bit)
            return tab + i * SS_ROW_LEN;
    return nullptr;
}

static void check_help(const char *h, const char *where)
{
    CHECK(h && *h, "%s: empty help", where);
    if (!h)
        return;
    int nl = 0;
    for (const char *p = h; *p; p++)
        nl += *p == '\n';
    CHECK(nl == 1, "%s: expected 2 lines (1 newline), got %d in \"%s\"", where, nl, h);
    char line[256];
    for (const char *p = h; *p;)
    {
        const char *e = strchr(p, '\n');
        const size_t n = e ? (size_t)(e - p) : strlen(p);
        snprintf(line, sizeof(line), "%.*s", (int)n, p);
        const float w = md_text_w(MF_HELP, line, 0.f);
        CHECK(w <= (float)(MD_W - 2 * MD_L), "%s: %.1f px > 848: \"%s\"", where, w, line);
        p += n + (e ? 1 : 0);
    }
}

static void test_revo_tables(void)
{
    static uint8_t tab[SS3_TAB_LEN];
    const ss_bits none = {{0, 0}};

    /* Unlocked rows present in RevoFX k_ss_rows */
    const ss_row *dsq = find_row("DirectionalShadowQuality");
    const ss_row *af = find_row("AnisotropicFiltering");
    const ss_row *amb = find_row("AmbientLightingQuality");
    const ss_row *vrm = find_row("VolumetricsRaymarchQuality");
    const ss_row *wref = find_row("WaterReflectionQuality");
    const ss_row *cull = find_row("SmallCullThreshold");
    CHECK(dsq && dsq->nchoices == 4, "DirectionalShadowQuality unlocked to 4 levels");
    CHECK(af && af->manual && af->nchoices == 5 && af->choice_val[4] == 16u, "AnisotropicFiltering unlocked to 16x");
    CHECK(amb && amb->manual && amb->page == SS_PAGE_LIGHTING, "AmbientLightingQuality on lighting page");
    CHECK(vrm && vrm->manual && vrm->page == SS_PAGE_MORE, "VolumetricsRaymarchQuality on more page");
    CHECK(wref && wref->manual && wref->page == SS_PAGE_MORE, "WaterReflectionQuality on more page");
    CHECK(cull && cull->manual && cull->nchoices == 6, "SmallCullThreshold unlocked");

    /* Verify all 3 RevoFX presets build clean 99-row tables and pass validation */
    const unsigned presets[3] = {SS_F_REVO_2K30, SS_F_REVO_4K30, SS_F_REVO_EXTREME};
    for (int k = 0; k < 3; k++)
    {
        const unsigned fl = SS_F_FULL | SS_F_UNTESTED | SS_F_UP_OK | SS_F_ALLOW_UP | presets[k];
        const int w = ss_table_build_ex(tab, SS3_NROWS, 0, 0, fl, nullptr, 0, &none, 1);
        CHECK(w >= 45, "RevoFX preset %d writes %d rows (expected >= 45)", k, w);
        const char *why = ss_table_check_ex(tab, SS3_NROWS, 0, fl);
        CHECK(!why, "RevoFX preset %d passes ss_table_check_ex: %s", k, why ? why : "");

        const uint8_t *p_dsq = find_tab_row(tab, SS3_NROWS, dsq->bit);
        const uint8_t *p_af = find_tab_row(tab, SS3_NROWS, af->bit);
        uint32_t v_dsq = 0, v_af = 0;
        memcpy(&v_dsq, p_dsq + 4, 4);
        memcpy(&v_af, p_af + 4, 4);
        CHECK((p_dsq[2] >> 1) == SS_OP_SET && v_dsq == (k == 1 ? 2u : 3u),
              "preset %d sun shadows = %u (2K30/Ext=3 Ultra, 4K30=2 High)", k, v_dsq);
        CHECK((p_af[2] >> 1) == SS_OP_SET && v_af == 16u, "preset %d AF = 16x", k);
    }

    /* Safety fuse: without SS_F_UP_OK, RevoFX presets must not emit upward sets */
    {
        const unsigned fl_tripped = SS_F_FULL | SS_F_UNTESTED | SS_F_ALLOW_UP | SS_F_REVO_2K30;
        const int w = ss_table_build_ex(tab, SS3_NROWS, 0, 0, fl_tripped, nullptr, 0, &none, 1);
        CHECK(w == 0, "fuse tripped (no SS_F_UP_OK): 0 rows written (got %d)", w);
    }

    /* Manual user choice in gamegfx_file.h with GG_FULL | GG_UNTESTED */
    {
        const char *ini = "directional_shadow_quality = ultra\nanisotropic_filtering = 16\n"
                          "volumetrics_raymarch_quality = ultra\nsmall_cull_threshold = 0.5\n";
        ss_own own[SS3_NROWS];
        char rep[GG_REPORT_FULL];
        const int n = gg_parse_ex(ini, strlen(ini), own, SS3_NROWS, rep, sizeof(rep), GG_FULL | GG_UNTESTED);
        CHECK(n == 4, "parsed 4 RevoFX manual keys (got %d: %s)", n, rep);
        const unsigned fl = SS_F_FULL | SS_F_UNTESTED | SS_F_UP_OK | SS_F_ALLOW_UP;
        const int w = ss_table_build_ex(tab, SS3_NROWS, 0, 0, fl, own, n, &none, 1);
        CHECK(w == 4 && !ss_table_check_ex(tab, SS3_NROWS, 0, fl), "4 manual upward keys valid");
    }
}

static uint16_t g_cv[(size_t)MD_W * MD_H * 4u];

static void test_revo_menu(void)
{
    md_state s = {};
    s.gamegfx_row = true;
    s.npresets = 3;
    s.preset_names[0] = "2K30 FSR4.1.2";
    s.preset_names[1] = "4K30 1260P MAX";
    s.preset_names[2] = "4K30 SOLIZ";
    s.preset_names[3] = "CUSTOM";
    md_build_pages(s);

    /* RevoFX V2.1 minimal 2-page menu checks (with render_top = 0 -> 10 rows on Page 0) */
    CHECK(g_md_rcount[0] == 10, "V2.1 main page has 10 rows with render (got %d)", g_md_rcount[0]);
    CHECK(md_row_of(0, IT_UPSCALER) == 0 && md_row_of(0, IT_OUTPUT) == 1 && md_row_of(0, IT_RENDER) == 2 &&
              md_row_of(0, IT_LODBIAS) == 3 && md_row_of(0, IT_RCAS) == 4 && md_row_of(0, IT_REVO2K) == 5 &&
              md_row_of(0, IT_REVOHZ) == 6 && md_row_of(0, IT_ANTILAG) == 7 && md_row_of(0, IT_TUNING) == 8 &&
              md_row_of(0, IT_LANG) == 9,
          "V2.1 Page 0 exact order");
    /* Verify removed rows are absent everywhere on Page 0 & Page 1 */
    const int removed_ids[] = {IT_MODE, IT_F4FG, IT_FGMULT, IT_GEN, IT_PRESET, IT_GAMEGFX, IT_SAVE,
                               IT_FAN, IT_F4TAA, IT_ULKEEP, IT_OVLPOS, IT_LOOKWORLD, IT_ORIGGAME,
                               IT_F4K_CMP, IT_F4K_FG, IT_F4R_KIT, IT_RES, IT_F4LUP, IT_AUTO, IT_WSTORY};
    for (size_t k = 0; k < sizeof(removed_ids) / sizeof(removed_ids[0]); k++)
    {
        CHECK(md_row_of(0, removed_ids[k]) < 0 && md_row_of(1, removed_ids[k]) < 0,
              "removed item %d must not appear on Page 0 or Page 1", removed_ids[k]);
    }
    CHECK(g_md_rcount[1] == 10, "V2.1 Page 1 (Visuals & system) has 10 rows (got %d)", g_md_rcount[1]);
    CHECK(md_row_of(1, IT_VIGNETTE) == 0 && md_row_of(1, IT_CA) == 1 && md_row_of(1, IT_GRAIN) == 2 &&
              md_row_of(1, IT_BLUR) == 3 && md_row_of(1, IT_WEATHER) == 4 && md_row_of(1, IT_FOV) == 5 &&
              md_row_of(1, IT_SKIPINTRO) == 6 && md_row_of(1, IT_OVERLAY) == 7 && md_row_of(1, IT_MENUKEY) == 8 &&
              md_row_of(1, IT_XML) == 9,
          "V2.1 Page 1 exact order");
    CHECK(g_md_rcount[2] == 0 && g_md_rcount[4] == 0, "V2.1 legacy pages 2 & 4 are empty");
    /* Verify Page 0 without render row drops cleanly to 8 rows */
    s.render_top = -1;
    md_build_pages(s);
    CHECK(g_md_rcount[0] == 8 && md_row_of(0, IT_RENDER) < 0 && md_row_of(0, IT_LODBIAS) < 0,
          "V2.1 Page 0 has 8 rows when render_top < 0 (got %d)", g_md_rcount[0]);
    s.render_top = 0;
    md_build_pages(s);

    /* Validate help text widths and labels across Page 0 & Page 1 */
    for (int p = 0; p < 2; p++)
    {
        for (int i = 0; i < g_md_rcount[p]; i++)
        {
            char where[64], caps[128];
            snprintf(where, sizeof(where), "V2.1 page %d row %d", p, i);
            check_help(g_md_rows[p][i].help, where);
            const char *l = md_caps(g_md_rows[p][i].label, caps, sizeof(caps));
            CHECK(md_text_w(MF_ROW, l, 0.f) <= 520.f, "%s label \"%s\" > 520 px", where, l);
        }
    }
    check_help(MD_IT[IT_REVOHZ].help, "IT_REVOHZ help");
    check_help(MD_IT[IT_REVO2K].help, "IT_REVO2K help");
    check_help(MD_IT[IT_VIGNETTE].help, "IT_VIGNETTE help");
    check_help(MD_IT[IT_CA].help, "IT_CA help");
    check_help(MD_IT[IT_GRAIN].help, "IT_GRAIN help");
    check_help(MD_IT[IT_OVERLAY].help, "IT_OVERLAY help");

    /* Render Page 0 & Page 1 under ASan + UBSan */
    for (int p = 0; p < 2; p++)
    {
        md_view v = {};
        v.page = p;
        v.sel = 0;
        v.real_fps = 30;
        v.gen_fps = 0;
        md_render(g_cv, v);
    }
}

static void test_revo_lodbias(void)
{
    /* Verify pure IEEE-754 lb_log2f accuracy across [0.25, 2.0] (< 0.001 max error vs libm log2f) */
    const float samples[] = {0.25f, 0.33333334f, 0.5f, 0.58333331f, 0.66666669f, 0.75f, 1.0f, 1.5f, 2.0f};
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++)
    {
        const float got = lb_log2f(samples[i]);
        const float ref = log2f(samples[i]);
        CHECK(fabsf(got - ref) < 0.001f, "lb_log2f(%f) = %.5f vs %.5f", (double)samples[i], (double)got, (double)ref);
    }
    /* Verify RevoFX precision FSR4 mip bias across real PS5 resolution pairs */
    CHECK(lb_fsr4_bias(2560u, 2560u) == 0.0f, "Native AA 1440->1440 bias == 0.0");
    CHECK(fabsf(lb_fsr4_bias(2560u, 3840u) - (-0.735f)) < 0.005f, "1440->4K bias ~= -0.735 (got %.4f)",
          (double)lb_fsr4_bias(2560u, 3840u));
    CHECK(fabsf(lb_fsr4_bias(2240u, 3840u) - (-0.928f)) < 0.005f, "1260->4K bias ~= -0.928 (got %.4f)",
          (double)lb_fsr4_bias(2240u, 3840u));
    CHECK(fabsf(lb_fsr4_bias(2048u, 3840u) - (-1.057f)) < 0.005f, "1152->4K bias ~= -1.057 (got %.4f)",
          (double)lb_fsr4_bias(2048u, 3840u));
    CHECK(fabsf(lb_fsr4_bias(1920u, 3840u) - (-1.150f)) < 0.005f, "1080->4K bias ~= -1.150 (got %.4f)",
          (double)lb_fsr4_bias(1920u, 3840u));
    CHECK(fabsf(lb_fsr4_bias(2240u, 2560u) - (-0.343f)) < 0.005f, "1260->1440 bias ~= -0.343 (got %.4f)",
          (double)lb_fsr4_bias(2240u, 2560u));
    CHECK(fabsf(lb_fsr4_bias(1920u, 2560u) - (-0.565f)) < 0.005f, "1080->1440 bias ~= -0.565 (got %.4f)",
          (double)lb_fsr4_bias(1920u, 2560u));
    CHECK(lb_fsr4_bias(1280u, 3840u) == -1.50f, "720->4K bias clamped to -1.50 (got %.4f)",
          (double)lb_fsr4_bias(1280u, 3840u));
    /* Sanity filter on original +0xb0 float bits */
    CHECK(lb_bias_bits_sane(0x00000000u) == 1 && lb_bias_bits_sane(0xbf800000u) == 1, "sane floats pass");
    CHECK(lb_bias_bits_sane(0x7fc00000u) == 0 && lb_bias_bits_sane(0x7f800000u) == 0 &&
              lb_bias_bits_sane(0x60000000u) == 0,
          "NaN / Inf / huge non-bias values rejected");
}

static void test_revo_pace(void)
{
    revo_menu_fps st = {};
    /* Normal 3D gameplay: mv_calls advances every flip -> always locked to 30fps */
    CHECK(!revo_menu_fps_step(&st, true, 10u), "gameplay frame 1 locked 30fps");
    CHECK(!revo_menu_fps_step(&st, true, 11u), "gameplay frame 2 locked 30fps");
    /* Single flip with no mv_calls (transient hitch) -> still locked 30fps */
    CHECK(!revo_menu_fps_step(&st, true, 11u), "1 stale flip stays locked 30fps");
    /* 2nd consecutive flip with no mv_calls (Pause Menu / Map / Settings) -> unlocks to 60/120fps */
    CHECK(revo_menu_fps_step(&st, true, 11u), "2 stale flips unlock menu/map to 60/120fps");
    CHECK(revo_menu_fps_step(&st, true, 11u), "continued menu/map stays unlocked");
    /* First 3D gameplay frame returning -> immediately re-locks to 30fps on frame #1 */
    CHECK(!revo_menu_fps_step(&st, true, 12u), "returning to gameplay re-locks 30fps immediately");
    /* Safety guard: when smart_ok is false (stock step, unhooked, or 30 ALL), never unlock */
    CHECK(!revo_menu_fps_step(&st, false, 12u), "smart_ok=false stays locked (1)");
    CHECK(!revo_menu_fps_step(&st, false, 12u), "smart_ok=false stays locked (2)");
    CHECK(!revo_menu_fps_step(&st, false, 12u), "smart_ok=false stays locked (3)");
}

static void test_revo_antilag(void)
{
    const uint64_t hz = 1596000000ull; /* ~PS5 TSC */
    const uint64_t f_ticks = (hz * 33333333ull) / 1000000000ull;
    struct revo_al_look st;
    revo_al_look_init(&st);
    CHECK(st.gpu_dt_ns == REVO_AL_DEFAULT_DT_NS, "al_look initial dt = 33.366 ms");

    /* First sample records baseline only */
    CHECK(revo_al_look_sample(&st, 30u, 1000ull, hz) == 0, "al_look first sample returns 0");
    /* Same label advances look_tsc without creating a GPU-done sample */
    CHECK(revo_al_look_sample(&st, 30u, 1000ull + f_ticks / 2, hz) == 0, "al_look unchanged returns 0");
    /* Advancing label stamps conservative previous look_tsc */
    CHECK(revo_al_look_sample(&st, 31u, 1000ull + f_ticks, hz) == 1, "al_look advance returns 1");
    CHECK(st.last_gpu_seq == 31u && st.last_gpu_tsc == 1000ull + f_ticks / 2, "al_look stamps prev look_tsc");
    /* Next advance updates EWMA */
    CHECK(revo_al_look_sample(&st, 32u, 1000ull + f_ticks * 2, hz) == 1, "al_look 2nd advance returns 1");
    CHECK(st.gpu_dt_ns >= 15000000ull && st.gpu_dt_ns <= 35000000ull, "al_look dt EWMA updated");
    CHECK(st.samples == 2u, "al_look samples count == 2");
    /* Small backward jitter (-2 >= -16) is ignored without resetting state */
    CHECK(revo_al_look_sample(&st, 30u, 1000ull + f_ticks * 3, hz) == 0, "al_look small backward ignored");
    CHECK(st.last_gpu_seq == 32u && st.look_label == 32u, "al_look small backward keeps state");
    /* Large backward jump (-31 < -16) resets stale state */
    CHECK(revo_al_look_sample(&st, 1u, 1000ull + f_ticks * 4, hz) == 0, "al_look wrap reset returns 0");
    CHECK(st.last_gpu_seq == 0 && st.look_label == 1u, "al_look wrap forgot stale gpu_seq");

    /* Direct completion helper (multi-frame step <= 3) */
    revo_al_look_on_done(&st, 5u, 1000ull + f_ticks * 4, hz);
    const uint64_t prev_dt = st.gpu_dt_ns;
    revo_al_look_on_done(&st, 7u, 1000ull + f_ticks * 6, hz);
    CHECK(st.last_gpu_seq == 7u && st.gpu_dt_ns > 0 && st.gpu_dt_ns != prev_dt, "al_look_on_done 2-frame EWMA");
    /* Overflow-safe ns conversion */
    CHECK(revo_tsc_to_ns(0, 0) == 0, "revo_tsc_to_ns handles hz=0");
    CHECK(revo_tsc_to_ns(hz * 2, hz) == 2000000000ull, "revo_tsc_to_ns 2s exact");
}

static void test_revo_hitch(void)
{
    const uint64_t hz = 1000000000ull; /* 1 tick = 1 ns for exact test math */
    struct revo_hitch h;
    revo_hitch_init(&h);
    uint64_t t = 1000000000ull;

    /* Baseline frame */
    CHECK(revo_hitch_record(&h, t, hz, 0, 1, 0, 0, 1, 0) == 0, "hitch baseline");
    /* Normal 33.3 ms gameplay frame */
    t += 33333000ull;
    CHECK(revo_hitch_record(&h, t, hz, 33, 2, 0, 0, 1, 0) == 0, "hitch normal 33ms");
    /* Mild drop 40 ms with queue wait */
    t += 40000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 73, 3, 0, 1, 1, 0) == 1, "hitch mild 40ms recorded");
    CHECK((h.ring[0].flags & (REVO_HF_SEVERE | REVO_HF_QUEUE)) == REVO_HF_QUEUE, "mild flag QUEUE only");
    /* Severe hitch 60 ms with reset epoch change + focus odd */
    t += 60000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 133, 4, 0, 0, 2, 1) == 1, "hitch severe 60ms recorded");
    CHECK((h.ring[1].flags & (REVO_HF_SEVERE | REVO_HF_RESET | REVO_HF_FOCUS)) ==
              (REVO_HF_SEVERE | REVO_HF_RESET | REVO_HF_FOCUS),
          "severe flags SEVERE|RESET|FOCUS");
    /* Ignore suspend (> 2 s) */
    t += 5000000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 5133, 5, 0, 0, 2, 0) == 0, "hitch >2s ignored");
    /* Menu transition skips 2 settle frames and tags next frames MENU */
    CHECK(revo_hitch_record(&h, t, hz, 5200, 6, 1, 0, 2, 0) == 0, "hitch in menu");
    t += 16000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 5216, 7, 0, 0, 2, 0) == 0, "hitch exit menu frame 0");
    t += 80000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 5296, 8, 0, 0, 2, 0) == 0, "hitch post-menu skip 1");
    t += 80000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 5376, 9, 0, 0, 2, 0) == 0, "hitch post-menu skip 2");
    t += 55000000ull;
    CHECK(revo_hitch_record(&h, t, hz, 5431, 10, 0, 0, 2, 0) == 1, "hitch post-menu tagged frame");
    CHECK((h.ring[2].flags & REVO_HF_MENU) != 0, "post-menu flag MENU set");
    /* Formatter sanity */
    char out[2048];
    const size_t n = revo_hitch_format(&h, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "SEVERE,RESET,FOCUS") != NULL && strstr(out, "MENU") != NULL,
          "hitch format includes summary & cause tags");
    /* Ring wrap test (> 64 entries) */
    for (int i = 0; i < 80; i++)
    {
        t += 52000000ull;
        (void)revo_hitch_record(&h, t, hz, 6000u + (uint32_t)i * 52u, 100u + (uint32_t)i, 0, 0, 2, 0);
    }
    CHECK(h.ring_head == 83u, "ring wraps cleanly past 64");
}

struct fake_fence_ctx
{
    int alive;
    int rd_rc;
    uint64_t magic;
};
static int fake_alive_cb(pid_t, void *c) { return ((struct fake_fence_ctx *)c)->alive; }
static int fake_rd_cb(pid_t, uint64_t, void *dst, size_t n, void *c)
{
    struct fake_fence_ctx *fc = (struct fake_fence_ctx *)c;
    if (fc->rd_rc != 0)
        return fc->rd_rc;
    memcpy(dst, &fc->magic, n);
    return 0;
}

static void test_revo_guard(void)
{
    struct revo_fence f;
    revo_fence_arm(&f, 42, 0x1000ull, 0xdeadbeef12345678ull);
    struct fake_fence_ctx fc = {1, 0, 0xdeadbeef12345678ull};
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 1, "fence allows live valid magic");
    /* Transient read error refuses write without permanently losing fence */
    fc.rd_rc = -1;
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 0 && f.lost == 0 && f.unread == 1,
          "fence transient read failure");
    fc.rd_rc = 0;
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 1, "fence recovers after transient error");
    /* Corrupted/unmapped magic permanently latches lost */
    fc.magic = 0;
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 0 && f.lost == 1, "fence catches bad magic");
    fc.magic = 0xdeadbeef12345678ull;
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 0, "fence stays permanently latched");
    /* Dead pid latches lost */
    revo_fence_arm(&f, 43, 0x2000ull, 0x55ull);
    fc.alive = 0;
    CHECK(revo_fence_allow(&f, fake_alive_cb, fake_rd_cb, &fc) == 0 && f.lost == 1, "fence catches dead pid");

    /* Multi-thread stop hold */
    struct revo_stop_passes sp = {};
    revo_stop_pass(&sp, 1, 0);
    CHECK(!revo_stop_held_now(&sp) && !revo_stop_held_final(&sp), "stop hold rejects running thread");
    revo_stop_pass(&sp, 1, 2);
    CHECK(!revo_stop_held_now(&sp) && revo_stop_held_final(&sp), "stop hold accepts SSTOP/SSLEEP at end");
    revo_stop_pass(&sp, 1, 1);
    CHECK(revo_stop_held_now(&sp) && revo_stop_held_final(&sp), "stop hold accepts all SSTOP immediately");
    struct revo_stop_passes spu = {};
    for (int i = 0; i < REVO_STOP_UNREAD; i++)
        revo_stop_pass(&spu, 1, -1);
    CHECK(revo_stop_unreadable(&spu) && revo_stop_held_final(&spu), "stop hold fallback after 10 unreadable passes");

    /* 300-frame health & early crash fuse */
    CHECK(!revo_launch_healthy(299L) && revo_launch_healthy(300L), "300-frame healthy threshold");
    CHECK(revo_launch_unhealthy(1, 0, 0), "early crash after launch write trips fuse");
    CHECK(revo_launch_unhealthy(1, 1, 0), "crash before 300 frames trips fuse");
    CHECK(!revo_launch_unhealthy(1, 1, 1), "healthy >=300f launch clears fuse");
    CHECK(!revo_launch_unhealthy(0, 0, 0), "unwritten launch does not trip fuse");
}

static int web_exchange_g(struct revo_web *w, const char *req, char *resp, size_t cap, int game_running)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)w->port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0)
    {
        close(fd);
        return -1;
    }
    const ssize_t sent = send(fd, req, strlen(req), 0);
    if (sent <= 0)
    {
        close(fd);
        return -1;
    }
    size_t got = 0;
    for (int i = 0; i < 40; i++)
    {
        revo_web_wait_ms(w, 15u, game_running, 1);
        struct pollfd pfd = {fd, POLLIN, 0};
        if (poll(&pfd, 1, 5) > 0 && (pfd.revents & (POLLIN | POLLHUP)))
        {
            const ssize_t r = recv(fd, resp + got, cap - 1 - got, 0);
            if (r > 0)
                got += (size_t)r;
            else if (r == 0)
                break;
        }
    }
    resp[got] = '\0';
    close(fd);
    return (int)got;
}

static int web_exchange(struct revo_web *w, const char *req, char *resp, size_t cap)
{
    return web_exchange_g(w, req, resp, cap, 1);
}

static void test_revo_web(void)
{
    char tmpl[] = "/tmp/revofx-web-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL, "mkdtemp for WebUI test");
    if (!dir)
        return;
    char ldir[256];
    snprintf(ldir, sizeof(ldir), "%s/ps5-framegen-logs", dir);
    (void)mkdir(ldir, 0777);
    char hpath[320];
    snprintf(hpath, sizeof(hpath), "%s/ps5-revo-hitch.txt", ldir);
    FILE *hf = fopen(hpath, "w");
    if (hf)
    {
        fputs("revo_hitch: frames=300 avg=33.3ms worst=36.0ms mild=0 severe=0\n", hf);
        fclose(hf);
    }

    struct revo_web w;
    CHECK(revo_web_init(&w, dir, 0) == 1 && w.port > 0, "WebUI binds ephemeral port");
    snprintf(w.vrr_dir, sizeof(w.vrr_dir), "%s/vrr-unlock", dir);
    snprintf(w.vrr_log, sizeof(w.vrr_log), "%s/vrr-lfcd.txt", dir);
    {
        FILE *vf = fopen(w.vrr_log, "w");
        if (vf) { fputs("lfcd: VRR active 48-120Hz\n", vf); fclose(vf); }
    }
    char req[512], resp[16384];

    /* 1. GET / serves V3.1 HTML without PIN, containing all 17 items, help, locking & restoreDef */
    CHECK(web_exchange(&w, "GET / HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "RevoFX V3.2") &&
              strstr(resp, "/api/config") && strstr(resp, "/api/restore") &&
              strstr(resp, "/api/cache-clear") && strstr(resp, "/api/vrr") &&
              strstr(resp, "restoreDef") && strstr(resp, "prefer_hfr_visible") &&
              strstr(resp, "prefer_hfr_enabled") && strstr(resp, "effective_upscaling") &&
              strstr(resp, "Defaults Restored") && strstr(resp, "恢复默认设置"),
          "WebUI GET / serves V3.1 17-item parity HTML");
    /* 1b. Verify HTML fits comfortably in static response buffer without truncation */
    CHECK(strlen(k_revo_web_html) < 14000u, "WebUI HTML size %zu fits static buffer", strlen(k_revo_web_html));
    /* 2. Missing PIN returns 401 */
    CHECK(web_exchange(&w, "GET /api/state HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof(resp)) > 0 &&
              strstr(resp, "401 Unauthorized"),
          "WebUI rejects missing PIN with 401");
    /* 3. Valid PIN returns unified V3.2 JSON state */
    snprintf(req, sizeof(req), "GET /api/state?k=%s HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"version\":\"3.2\"") &&
              strstr(resp, "\"game_running\":1") && strstr(resp, "\"config\":") &&
              strstr(resp, "\"status\":") && strstr(resp, "\"cache\":") &&
              strstr(resp, "\"budget\":") && strstr(resp, "\"vrr\":") &&
              strstr(resp, "revo_hitch: frames=300"),
          "WebUI /api/state returns unified V3.2 JSON");
    /* 4. POST /api/config saves unified revofx.cfg atomically */
    snprintf(req, sizeof(req), "POST /api/config?k=%s&key=perf_overlay&v=2 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"perf_overlay\":2"),
          "WebUI /api/config sets perf_overlay=BOTTOM");
    snprintf(req, sizeof(req), "POST /api/config?k=%s&key=antilag&v=1 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"antilag\":1"),
          "WebUI /api/config enables antilag");
    /* 5. Reject invalid setting key/value */
    snprintf(req, sizeof(req), "POST /api/config?k=%s&key=../evil&v=1 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 && strstr(resp, "400 Bad Request"),
          "WebUI rejects disallowed config key");
    snprintf(req, sizeof(req), "POST /api/config?k=%s&key=sharpness&v=99 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 && strstr(resp, "400 Bad Request"),
          "WebUI rejects out-of-range config value");
    /* 5b. Restore defaults requires confirm=1 */
    snprintf(req, sizeof(req), "POST /api/restore?k=%s HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 && strstr(resp, "400 Bad Request"),
          "WebUI /api/restore rejects unconfirmed call");
    snprintf(req, sizeof(req), "POST /api/restore?k=%s&confirm=1 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"perf_overlay\":0") && strstr(resp, "\"antilag\":0"),
          "WebUI /api/restore resets defaults on confirm=1");
    /* 5b2. Zero legacy ps5-fg-* switch files created by /api/config or /api/restore */
    {
        DIR *dp = opendir(dir);
        int legacy_cnt = 0;
        if (dp) {
            struct dirent *de;
            while ((de = readdir(dp)) != NULL)
                if (strncmp(de->d_name, "ps5-fg-", 7) == 0 && strcmp(de->d_name, "ps5-fg") != 0)
                    legacy_cnt++;
            closedir(dp);
        }
        CHECK(legacy_cnt == 0, "WebUI creates zero legacy ps5-fg-* files (found %d)", legacy_cnt);
    }
    /* 5c. Cache clear rejects 409 while game is running, succeeds when closed */
    {
        char cdir[256], cbin[384], ckeep[384];
        snprintf(cdir, sizeof(cdir), "%s/ps5-shader-cache", dir);
        (void)mkdir(cdir, 0777);
        snprintf(cbin, sizeof(cbin), "%s/0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bin", cdir);
        snprintf(ckeep, sizeof(ckeep), "%s/keep.txt", cdir);
        FILE *f1 = fopen(cbin, "wb");
        if (f1) { fputs("abcd", f1); fclose(f1); }
        FILE *f2 = fopen(ckeep, "wb");
        if (f2) { fputs("stay", f2); fclose(f2); }
        CHECK(web_exchange(&w, "POST /api/cache-clear HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof(resp)) > 0 &&
                  strstr(resp, "401 Unauthorized"),
              "WebUI /api/cache-clear rejects missing PIN with 401");
        snprintf(req, sizeof(req), "POST /api/cache-clear?k=%s HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
        CHECK(web_exchange_g(&w, req, resp, sizeof(resp), 1) > 0 &&
                  strstr(resp, "409 Conflict"),
              "WebUI /api/cache-clear returns 409 while game is running");
        CHECK(web_exchange_g(&w, req, resp, sizeof(resp), 0) > 0 &&
                  strstr(resp, "200 OK") && strstr(resp, "\"cleared\":1"),
              "WebUI /api/cache-clear deletes cached shader bin when exited");
        struct stat st;
        CHECK(stat(cbin, &st) != 0 && stat(ckeep, &st) == 0, "WebUI /api/cache-clear preserves unrelated file");
    }
    /* 5d. V2.4 POST /api/vrr toggles allowlisted lfc-even / lfc-off and rejects bad flags */
    snprintf(req, sizeof(req), "POST /api/vrr?k=%s&sw=lfc-even&v=1 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"vrr_even\":1"),
          "WebUI /api/vrr enables lfc-even");
    snprintf(req, sizeof(req), "POST /api/vrr?k=%s&sw=lfc-even&v=0 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "\"vrr_even\":0"),
          "WebUI /api/vrr disables lfc-even");
    snprintf(req, sizeof(req), "POST /api/vrr?k=%s&sw=badflag&v=1 HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 && strstr(resp, "400 Bad Request"),
          "WebUI /api/vrr rejects disallowed flag");
    /* 6. GET /api/log?f=hitch and f=vrr return log contents */
    snprintf(req, sizeof(req), "GET /api/log?k=%s&f=hitch HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "frames=300"),
          "WebUI /api/log?f=hitch works");
    snprintf(req, sizeof(req), "GET /api/log?k=%s&f=vrr HTTP/1.1\r\nHost: x\r\n\r\n", w.key);
    CHECK(web_exchange(&w, req, resp, sizeof(resp)) > 0 &&
              strstr(resp, "200 OK") && strstr(resp, "lfcd: VRR active 48-120Hz"),
          "WebUI /api/log?f=vrr works");
    /* 7. Brute-force lockout after 5 wrong PINs -> 429 */
    for (int i = 0; i < 4; i++)
        (void)web_exchange(&w, "GET /api/state?k=000000 HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof(resp));
    CHECK(web_exchange(&w, "GET /api/state?k=000000 HTTP/1.1\r\nHost: x\r\n\r\n", resp, sizeof(resp)) > 0 &&
              strstr(resp, "429 Too Many Requests"),
          "WebUI locks out after 5 wrong PINs");

    revo_web_stop(&w);
}

static void test_revo_load_ui(void)
{
    CHECK(REVO_HZ_AUTO120 == 0 && REVO_HZ_60 == 1 && REVO_HZ_FIXED30 == 2,
          "default Menu FPS / Hz is boot auto-120Hz REVO_HZ_AUTO120");
    CHECK(strcmp(MD_IT[IT_REVOHZ].vals[0], "AUTO 120HZ") == 0 &&
              strcmp(MD_IT[IT_REVOHZ].vals[1], "60HZ (FORCE)") == 0,
          "IT_REVOHZ[0..1] labels");
    static uint16_t cv[MS_W * MS_H * 4];
    static uint32_t col[MS_W * MS_H];
    static uint8_t alpha[MS_W * MS_H];
    const md_revo_load cases[] = {
        {0, 0, 16, 1, 0},
        {0, 0, 16, 1, 7},
        {1, 6, 16, 1, 12},
        {1, 14, 16, 0, 21},
        {2, 16, 16, 1, 30},
        {3, 3, 16, 0, 35},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        md_render_revo_load(cv, cases[i]);
        size_t lit = 0;
        for (size_t p = 0; p < (size_t)MS_W * MS_H; p++)
            if (cv[p * 4 + 3] > 0)
                lit++;
        CHECK(lit > 20000u, "load card case %zu has visible pixels (got %zu)", i, lit);
        md_convert(cv, col, alpha, false, MS_W, MS_H);
        md_convert(cv, col, alpha, true, MS_W, MS_H);
    }
}

static void test_revo_v2_helpers(void)
{
    /* Unified overlay round-trip */
    for (int v = 0; v < REVO_OVL_COUNT; v++)
    {
        bool st = false, gf = false, bot = false;
        revo_ovl_to_switches(v, &st, &gf, &bot);
        CHECK(revo_ovl_from_switches(st, gf, bot) == v, "overlay round-trip %d", v);
    }
    /* 3 independent visual flags -> g_lk */
    int vig = -1, lens = -1, grain = -1;
    revo_visual_flags_to_lk(false, false, false, &vig, &lens, &grain);
    CHECK(vig == 0 && lens == 0 && grain == 0 && !revo_visual_all_stock(false, false, false),
          "visual defaults all OFF");
    revo_visual_flags_to_lk(true, false, true, &vig, &lens, &grain);
    CHECK(vig == 100 && lens == 0 && grain == 1 && !revo_visual_all_stock(true, false, true),
          "independent visual toggles");
    CHECK(revo_visual_all_stock(true, true, true), "all stock detected");
    /* A5 locked defaults */
    CHECK(revo_skip_taa_effective(false) && !revo_skip_taa_effective(true), "A5 skip-taa lock");
    CHECK(revo_keep_upscale_effective(false) && !revo_keep_upscale_effective(true), "A5 keep lock");
    /* HDR10/SDR classifier & 3-poll hysteresis */
    CHECK(revo_hdr_classify(4096u, 0u, 4096u) == 1, "10-bit HDR10 classified as 1");
    CHECK(revo_hdr_classify(4096u, 4096u, 4096u) == 0, "8-bit SDR (alpha=0xff) classified as 0");
    CHECK(revo_hdr_classify(0u, 0u, 4096u) == 0, "8-bit SDR (alpha=0x00) classified as 0");
    CHECK(revo_hdr_classify(3000u, 100u, 4096u) == -1, "mixed sample undecided");
    CHECK(revo_hdr_classify(0u, 0u, 0u) == -1, "zero sample undecided");
    bool hdr = false;
    int votes = 0;
    CHECK(!revo_hdr_vote_step(-1, 1, &hdr, &votes) && !hdr && votes == 1, "hdr vote 1/3");
    CHECK(!revo_hdr_vote_step(-1, 1, &hdr, &votes) && !hdr && votes == 2, "hdr vote 2/3");
    CHECK(revo_hdr_vote_step(-1, 1, &hdr, &votes) && hdr && votes == 0, "hdr vote 3/3 flips ON");
    CHECK(revo_hdr_vote_step(0, 1, &hdr, &votes) && !hdr, "force SDR overrides immediately");
    CHECK(revo_hdr_vote_step(1, 0, &hdr, &votes) && hdr, "force HDR overrides immediately");
}

struct fake_rest_ctx
{
    int open_rc;
    int poll_rc[2];
    uint64_t val[2];
};
static int fake_rest_open(void *c, intptr_t *ef, const char *)
{
    struct fake_rest_ctx *fc = (struct fake_rest_ctx *)c;
    if (fc->open_rc != 0)
        return fc->open_rc;
    *ef = 7;
    return 0;
}
static int fake_rest_poll(void *c, intptr_t, uint64_t, unsigned, uint64_t *res)
{
    struct fake_rest_ctx *fc = (struct fake_rest_ctx *)c;
    static int call = 0;
    const int idx = (call++) & 1;
    *res = fc->val[idx];
    return fc->poll_rc[idx];
}
static int fake_rest_close(void *, intptr_t) { return 0; }

static void test_revo_rest(void)
{
    struct fake_rest_ctx fc = {0, {0, (int)REVO_REST_EBUSY}, {1000u, 0u}};
    struct revo_rest_ops ops = {&fc, fake_rest_open, fake_rest_poll, fake_rest_close};
    struct revo_rest_mon m;
    revo_rest_init(&m, &ops);
    CHECK(m.state == REVO_REST_RUNNING, "rest init RUNNING");
    CHECK(revo_rest_poll(&m, 100u) == REVO_REST_RUNNING && m.seen_ok == 1, "rest normal EBUSY status -> RUNNING");
    /* Suspend bit triggers SUSPENDING */
    fc.poll_rc[1] = 0;
    fc.val[1] = 0x40000ull;
    CHECK(revo_rest_poll(&m, 200u) == REVO_REST_SUSPENDING && m.pause_count == 1, "rest suspend bit -> SUSPENDING");
    /* Back to normal -> RESUMING -> RUNNING */
    fc.val[1] = 0u;
    CHECK(revo_rest_poll(&m, 300u) == REVO_REST_RESUMING, "rest cleared -> RESUMING");
    CHECK(revo_rest_poll(&m, 400u) == REVO_REST_RUNNING, "rest resumed -> RUNNING");
    /* Lock 2: persistent false alarm >= 3000 ms adds offending bit to ignored_bits and resumes */
    fc.val[1] = 0x80000ull;
    CHECK(revo_rest_poll(&m, 1000u) == REVO_REST_SUSPENDING, "rest warn starts");
    CHECK(revo_rest_poll(&m, 3999u) == REVO_REST_SUSPENDING, "rest warn holds before 3000ms");
    CHECK(revo_rest_poll(&m, 4000u) == REVO_REST_RUNNING && (m.ignored_bits & 0x80000ull),
          "rest Lock 2 ignores spurious bit after 3000ms");
    /* Lock 1: 8 weird init reads disable monitor */
    struct fake_rest_ctx fc1 = {0, {0, 0}, {999u, 0u}};
    struct revo_rest_ops ops1 = {&fc1, fake_rest_open, fake_rest_poll, fake_rest_close};
    struct revo_rest_mon m1;
    revo_rest_init(&m1, &ops1);
    for (int i = 0; i < 7; i++)
        CHECK(revo_rest_poll(&m1, (uint64_t)i) == REVO_REST_RUNNING, "Lock 1 tolerates %d", i + 1);
    CHECK(revo_rest_poll(&m1, 8u) == REVO_REST_UNSUPPORTED && m1.disabled_weird == 1, "Lock 1 disables at 8th");
    /* Fail-open when flags unavailable */
    struct fake_rest_ctx fcf = {-1, {0, 0}, {0u, 0u}};
    struct revo_rest_ops opsf = {&fcf, fake_rest_open, fake_rest_poll, fake_rest_close};
    struct revo_rest_mon mf;
    revo_rest_init(&mf, &opsf);
    CHECK(mf.state == REVO_REST_UNSUPPORTED && revo_rest_poll(&mf, 10u) == REVO_REST_UNSUPPORTED,
          "rest fail-open when unavailable");
}

static void test_revo_budget(void)
{
    /* Synthetic x86-64 code window around site_va = base + 0x08880de4 (mov_off = 32) */
    const uint64_t base = 0x00400000ull;
    const uint64_t site_va = base + 0x08880de4ull;
    const uint64_t win_va = site_va - 32u;
    const uint64_t want_in_use = base + 0x0e55d3a0ull;
    const uint64_t want_on = base + 0x0e55d398ull;
    const uint64_t want_refused = base + 0x0e55d390ull;
    uint8_t code[96];
    memset(code, 0x90, sizeof(code));
    /* at off 8: 48 03 15 <disp32> */
    const int32_t d_in = (int32_t)(want_in_use - (win_va + 8u + 7u));
    code[8] = 0x48; code[9] = 0x03; code[10] = 0x15;
    memcpy(&code[11], &d_in, 4);
    /* at off 18: 80 3d <disp32> 00 */
    const int32_t d_on = (int32_t)(want_on - (win_va + 18u + 7u));
    code[18] = 0x80; code[19] = 0x3d;
    memcpy(&code[20], &d_on, 4);
    code[24] = 0x00;
    /* at off 48: c6 05 <disp32> 01 */
    const int32_t d_ref = (int32_t)(want_refused - (win_va + 48u + 7u));
    code[48] = 0xc6; code[49] = 0x05;
    memcpy(&code[50], &d_ref, 4);
    code[54] = 0x01;

    struct revo_budget_addrs a;
    CHECK(revo_budget_decode_site(site_va, base, code, sizeof(code), 32u, &a) == 1, "budget decoder succeeds");
    CHECK(a.in_use_va == want_in_use && a.on_va == want_on && a.refused_va == want_refused && a.budget_va == site_va,
          "budget decoded exact RVAs");
    /* Fail-open on blank/mismatched bytes */
    memset(code, 0x90, sizeof(code));
    CHECK(revo_budget_decode_site(site_va, base, code, sizeof(code), 32u, &a) == 0 && a.valid == 0,
          "budget decoder fails open on mismatch");
    /* State update & warning rules */
    struct revo_budget_state st = {};
    const uint64_t cap = UINT64_C(5724) << 20;
    CHECK(revo_budget_update(&st, UINT64_C(4800) << 20, cap, 1, 0) == 0 && st.warn == 0 && st.pct == 83u,
          "budget 83pct no warn");
    CHECK(revo_budget_update(&st, UINT64_C(5500) << 20, cap, 1, 0) == 1 && st.warn == 1 && st.pct == 96u,
          "budget 96pct triggers warn");
    CHECK(revo_budget_update(&st, UINT64_C(5000) << 20, cap, 1, 1) == 0 && st.refused_total == 1 && st.warn == 1,
          "budget refused keeps warn");
    char fbuf[192];
    CHECK(revo_budget_format(&st, fbuf, sizeof(fbuf)) > 0 &&
              strstr(fbuf, "peak=5500MiB") && strstr(fbuf, "budget=5724MiB") && strstr(fbuf, "refused=1"),
          "budget format ok");
}

static void test_revo_stab(void)
{
    /* Bilingual locale completeness */
    CHECK(revo_locale_resolve_lang(REVO_LANG_FOLLOW, 0) == REVO_LOC_ZH &&
              revo_locale_resolve_lang(REVO_LANG_FOLLOW, 1) == REVO_LOC_EN &&
              revo_locale_resolve_lang(REVO_LANG_ZH_HANS, 1) == REVO_LOC_ZH &&
              revo_locale_resolve_lang(REVO_LANG_EN, 0) == REVO_LOC_EN,
          "locale resolution matches V3.1 spec");
    for (int i = 0; i < REVO_CFG_NITEMS; i++)
    {
        CHECK(k_revo_loc_items[i].label[0] && k_revo_loc_items[i].label[1] &&
                  k_revo_loc_items[i].help[0] && k_revo_loc_items[i].help[1] &&
                  k_revo_loc_items[i].nvals >= 2,
              "locale item %d has CN+EN labels/help", i);
    }
    for (int s = 0; s < REVO_ST_COUNT; s++)
        CHECK(k_revo_loc_status[s][0] && k_revo_loc_status[s][1], "status phrase %d bilingual", s);

    /* Hitch percentile calculation */
    struct revo_hitch hh;
    revo_hitch_init(&hh);
    hh.gameplay_frames = 1000u;
    hh.sum_us = 33500000ull;
    hh.hist[0] = 940u; hh.hist[1] = 30u; hh.hist[2] = 25u; hh.hist[3] = 4u; hh.hist[4] = 1u;
    hh.worst_us = 72000u;
    struct revo_hitch_stats hs;
    revo_hitch_compute_percentiles(&hh, &hs);
    CHECK(hs.avg_us == 33500u && hs.p95_us == 37500u && hs.p99_us == 50000u && hs.ge50_per_mille == 5u,
          "hitch percentiles avg/p95/p99/ge50");

    /* Compact HUD memory savings check (6144 KiB = 6 MiB vs 24 MiB legacy menu = 18 MiB saved) */
    const size_t hud_cv = (size_t)MB_W * MB_H * 8u;
    const size_t hud_total = hud_cv + 2u * ((size_t)MB_TW * MD_TILE_TEXELS * 5u) +
                             2u * ((size_t)MS_TW * MS_TH * MD_TILE_TEXELS * 5u) + 64u;
    CHECK(hud_total <= 6144u * 1024u + 64u && (24u * 1024u * 1024u - hud_total) >= 18u * 1024u * 1024u - 64u,
          "compact HUD buffer (%zu KiB) saves ~18 MiB", hud_total >> 10);

    /* Rebuilt 17-item V3.1 native tab (4K120 -> HFR hidden) */
    static revo_stab_state st = {};
    const void *vt[16] = {};
    struct revo_config cfg;
    revo_cfg_defaults(&cfg);
    struct revo_display_caps caps = {};
    caps.has_4k60 = 1; caps.has_4k120 = 1; caps.has_1440p60 = 1; caps.has_1440p120 = 1;
    struct revo_display_plan plan;
    revo_display_resolve(&caps, &cfg, &plan);

    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_ZH, REVO_ST_APPLIED);
    CHECK(REVO_STAB_NROWS == 17 && revo_stab_listed_count(st) == 16, "4K120 hides prefer_hfr (16 listed)");
    CHECK(st.L.n < REVO_STAB_LAB_MAX, "label pool fits");
    CHECK(revo_stab_page_fits(80u, 0u, REVO_STAB_NROWS, REVO_SEC_COUNT, 2u), "17 rows fit 80-slot pool");
    CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "FSR4 SOLIZ") != NULL &&
              strstr(st.desc_buf[RCFG_UPSCALING], "2048×1152 → 3840×2160") != NULL &&
              strlen(st.desc_buf[RCFG_UPSCALING]) < REVO_STAB_DESC_CAP - 1u,
          "upscaling dynamic ZH desc shows SOLIZ 1152p -> 4K without truncation");
    {
        revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_EN, REVO_ST_DEFAULTS_RESTORED);
        CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "FSR4 SOLIZ") != NULL &&
                  strstr(st.desc_buf[RCFG_UPSCALING], "2048x1152 -> 3840x2160") != NULL &&
                  strlen(st.desc_buf[RCFG_UPSCALING]) < REVO_STAB_DESC_CAP - 1u,
              "upscaling dynamic EN desc shows SOLIZ 1152p -> 4K without truncation");
        struct revo_config cfg_full = cfg;
        struct revo_display_plan plan_full;
        cfg_full.upscaling = REVO_UPS_FSR4_FULL;
        revo_display_resolve(&caps, &cfg_full, &plan_full);
        revo_stab_build(st, vt, &cfg_full, &plan_full, REVO_LOC_ZH, REVO_ST_APPLIED);
        CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "FSR4 FULL") != NULL &&
                  strstr(st.desc_buf[RCFG_UPSCALING], "1920×1080 → 3840×2160") != NULL &&
                  strlen(st.desc_buf[RCFG_UPSCALING]) < REVO_STAB_DESC_CAP - 1u,
              "upscaling dynamic ZH desc shows FULL 1080p -> 4K without truncation");
        revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_ZH, REVO_ST_APPLIED);
    }

    /* Exact GTA VI stab.h ABI getter check */
    const revo_stab_ids ids = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    const uint32_t *pg = revo_stab_attr_get(&st.row[0].attr, 1u, ids);
    const uint32_t *sec = revo_stab_attr_get(&st.row[0].attr, 4u, ids);
    const uint32_t *ctl = revo_stab_attr_get(&st.row[0].attr, 5u, ids);
    const uint32_t *stp = revo_stab_attr_get(&st.row[0].attr, 9u, ids);
    CHECK(pg && pg[0] == REVO_STAB_PAGE && sec && sec[1] == 100u &&
              ctl && ctl[0] == 2u && ctl[1] == REVO_STAB_SET && stp && *stp == 1u,
          "revo_stab_attr ABI matches GTA VI stab.h byte-for-byte");

    /* Strictly contiguous non-overlapping value hashes per row */
    for (int i = 0; i < REVO_STAB_NROWS; i++)
    {
        if (!st.row[i].locked)
            CHECK(st.row[i].attr.max - st.row[i].attr.min == (uint32_t)(st.row[i].count - 1),
                  "row %d has contiguous value hashes", i);
    }

    /* Conflict display + FORCE_60HZ shows & locks prefer_hfr */
    caps.has_4k120 = 0;
    cfg.refresh_mode = REVO_REF_FORCE_60HZ;
    revo_display_resolve(&caps, &cfg, &plan);
    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_EN, REVO_ST_APPLIED);
    CHECK(revo_stab_listed_count(st) == 17 && st.row[RCFG_PREFER_HFR].locked,
          "conflict + FORCE_60HZ shows & locks prefer_hfr");

    /* Bidirectional sync & explicit 2-step Restore Defaults confirmation */
    st.row[RCFG_SHARPNESS].value = st.row[RCFG_SHARPNESS].first + 3u;
    int restored = 0;
    uint32_t ch = revo_stab_sync_cfg(st, &cfg, &restored);
    CHECK(ch == (1u << RCFG_SHARPNESS) && cfg.sharpness == REVO_SHARP_HIGH && restored == 0,
          "native change updates cfg");
    cfg.vignette = 1;
    ch = revo_stab_sync_cfg(st, &cfg, &restored);
    CHECK(ch == 0u && st.row[RCFG_VIGNETTE].value == st.row[RCFG_VIGNETTE].first + 1u,
          "cfg change pushed back to native UI");
    st.row[RCFG_RESTORE_DEFAULTS].value = st.row[RCFG_RESTORE_DEFAULTS].first + 1u;
    ch = revo_stab_sync_cfg(st, &cfg, &restored);
    CHECK(restored == 1 && cfg.sharpness == REVO_SHARP_OFF && cfg.vignette == 0 &&
              st.row[RCFG_RESTORE_DEFAULTS].value == st.row[RCFG_RESTORE_DEFAULTS].first,
          "2-step Restore Defaults resets cfg and bounces row back to 0");

    /* FOV index -> percent mapping (0..7 -> 70..140, default 3 -> 100) */
    for (int fi = 0; fi < 8; fi++)
        CHECK(revo_cfg_fov_pct(fi) == 70 + fi * 10, "revo_cfg_fov_pct(%d) == %d", fi, 70 + fi * 10);
    CHECK(revo_cfg_fov_pct(3) == 100 && revo_cfg_fov_pct(-1) == 70 && revo_cfg_fov_pct(99) == 140,
          "revo_cfg_fov_pct clamps invalid indices to [70, 140]");

    /* Exact bilingual status phrases for SAVE_FAILED and DEFAULTS_RESTORED */
    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_ZH, REVO_ST_SAVE_FAILED);
    CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "保存失败") != NULL, "ZH SAVE_FAILED text rendered");
    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_EN, REVO_ST_SAVE_FAILED);
    CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "Save Failed") != NULL, "EN SAVE_FAILED text rendered");
    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_ZH, REVO_ST_DEFAULTS_RESTORED);
    CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "已恢复默认设置") != NULL, "ZH DEFAULTS_RESTORED text rendered");
    revo_stab_build(st, vt, &cfg, &plan, REVO_LOC_EN, REVO_ST_DEFAULTS_RESTORED);
    CHECK(strstr(st.desc_buf[RCFG_UPSCALING], "Defaults Restored") != NULL, "EN DEFAULTS_RESTORED text rendered");
}

static void test_revo_cache(void)
{
    const char *good_bin = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bin";
    const char *good_tmp = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bin.123.tmp";
    CHECK(revo_cache_is_bin_name(good_bin) == 1, "valid 64-hex .bin accepted");
    CHECK(revo_cache_is_bin_name(good_tmp) == 0, ".tmp rejected as .bin");
    CHECK(revo_cache_is_bin_name("../0123456789abcdef.bin") == 0, "traversal rejected");
    CHECK(revo_cache_is_bin_name("foo/bar.bin") == 0, "slash rejected");
    CHECK(revo_cache_is_bin_name("notes.txt") == 0, "non-hex text rejected");
    CHECK(revo_cache_is_bin_name("0123456789abcdef.bin") == 0, "short hex rejected");
    CHECK(revo_cache_is_bin_name("zzzz456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bin") == 0,
          "non-hex digit rejected");
    CHECK(revo_cache_is_clearable_name(good_bin) == 1 && revo_cache_is_clearable_name(good_tmp) == 1,
          "clearable accepts .bin and .bin.<pid>.tmp");
    CHECK(revo_cache_is_clearable_name("../x.bin.1.tmp") == 0 && revo_cache_is_clearable_name("keep.txt") == 0,
          "clearable rejects traversal and unrelated files");

    CHECK(revo_cache_arena_bytes(14u, 1) == (size_t)REVO_CACHE_WARM_ARENA_BYTES, "warm cache uses 2 MiB arena");
    CHECK(revo_cache_arena_bytes(13u, 1) == (size_t)REVO_CACHE_COLD_ARENA_BYTES, "cold cache uses 48 MiB arena");
    CHECK(revo_cache_arena_bytes(20u, 0) == (size_t)REVO_CACHE_COLD_ARENA_BYTES, "disabled cache uses 48 MiB arena");

    CHECK(revo_vk_is_suppressed_dbg_path("/data/ps5-lsfg-dbg.txt", 0) == 1 &&
              revo_vk_is_suppressed_dbg_path("/data/ps5-isa.txt", 0) == 1 &&
              revo_vk_is_suppressed_dbg_path("/data/ps5-isa-all.txt", 0) == 1,
          "debug dumps suppressed by default");
    CHECK(revo_vk_is_suppressed_dbg_path("/data/ps5-lsfg-dbg.txt", 1) == 0 &&
              revo_vk_is_suppressed_dbg_path("/data/ps5-isa.txt", 1) == 0 &&
              revo_vk_is_suppressed_dbg_path("/data/ps5-isa-all.txt", 1) == 0,
          "debug dumps allowed with vkdbg");
    CHECK(revo_vk_is_suppressed_dbg_path("/data/viceFx/ps5-shader-cache/abc.bin", 0) == 0 &&
              revo_vk_is_suppressed_dbg_path("/data/ps5-hang", 0) == 0,
          "cache and hang dump never suppressed");

    CHECK(revo_cache_burst_continue(1u, 4u, 3u) == 1 && revo_cache_burst_continue(15u, 11u, 19u) == 1,
          "burst continues within budget");
    CHECK(revo_cache_burst_continue(16u, 16u, 1u) == 0 && revo_cache_burst_continue(1u, 12u, 5u) == 0 &&
              revo_cache_burst_continue(1u, 5u, 20u) == 0,
          "burst stops on miss, time budget, or step cap");

    char tmpl[] = "/tmp/revofx-cache-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL, "mkdtemp for cache test");
    if (!dir)
        return;
    for (int i = 0; i < 15; i++)
    {
        char fp[320];
        snprintf(fp, sizeof(fp), "%s/%064x.bin", dir, i + 1);
        FILE *f = fopen(fp, "wb");
        if (f) { fputs("0123456789abcdef", f); fclose(f); }
    }
    char tp[320], kp[320];
    snprintf(tp, sizeof(tp), "%s/%s", dir, good_tmp);
    snprintf(kp, sizeof(kp), "%s/keep.txt", dir);
    FILE *tf = fopen(tp, "wb");
    if (tf) { fputs("tmp", tf); fclose(tf); }
    FILE *kf = fopen(kp, "wb");
    if (kf) { fputs("keep", kf); fclose(kf); }

    struct revo_cache_stats cs = {};
    CHECK(revo_cache_scan_dir(dir, &cs) == 0 && cs.files == 15u && cs.bytes == 240u && cs.warm == 1,
          "scan counts 15 valid .bin files and marks warm");
    char sum[192];
    CHECK(revo_cache_format_summary(sum, sizeof(sum), 1, cs.warm, cs.files, cs.bytes, 2u, 15u, 0u, 120u) > 0 &&
              strstr(sum, "revo_cache: WARM files=15") && strstr(sum, "arena=2MiB"),
          "cache summary formats WARM status");
    uint32_t removed = 0u;
    CHECK(revo_cache_clear_dir(dir, &removed) == 0 && removed == 16u, "clear removes 15 .bin + 1 .tmp");
    struct stat st;
    CHECK(stat(kp, &st) == 0, "clear preserves keep.txt");
    CHECK(revo_cache_scan_dir(dir, &cs) == 0 && cs.files == 0u && cs.warm == 0, "rescan after clear is cold/empty");
}

static void test_revo_vrr(void)
{
    CHECK(revo_vrr_boot_120hz_want(0, 0) == 1 &&
              revo_vrr_boot_120hz_want(1, 0) == 0 &&
              revo_vrr_boot_120hz_want(0, 1) == 0 &&
              revo_vrr_boot_120hz_want(1, 1) == 0,
          "revo_vrr_boot_120hz_want truth table");
    CHECK(revo_vrr_bypass_native_pace(0, 0) == 0 &&
              revo_vrr_bypass_native_pace(0, 1) == 0 &&
              revo_vrr_bypass_native_pace(1, 0) == 1 &&
              revo_vrr_bypass_native_pace(1, 1) == 0,
          "revo_vrr_bypass_native_pace truth table");
    CHECK(revo_vrr_flag_allowed("lfc-even") == 1 &&
              revo_vrr_flag_allowed("lfc-off") == 1 &&
              revo_vrr_flag_allowed("lfc-active") == 0 &&
              revo_vrr_flag_allowed("../x") == 0 &&
              revo_vrr_flag_allowed("other") == 0,
          "revo_vrr_flag_allowed allowlist");

    char tmpl[] = "/tmp/revofx-vrr-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL, "mkdtemp for VRR test");
    if (!dir)
        return;
    char vdir[256], hroot[256], p[320];
    snprintf(vdir, sizeof(vdir), "%s/vrr", dir);
    snprintf(hroot, sizeof(hroot), "%s/hold", dir);

    struct revo_vrr_status st = {};
    CHECK(revo_vrr_probe(vdir, &st) == 0 && !st.dir_present && !st.lfc_active && !st.lfc_even && !st.lfc_off,
          "VRR probe absent dir");
    char sum[192];
    CHECK(revo_vrr_format_summary(&st, 0u, 0.0, sum, sizeof(sum)) > 0 &&
              strstr(sum, "LFC=ABSENT") && strstr(sum, "boot120=PENDING"),
          "VRR summary absent/pending");

    (void)mkdir(vdir, 0777);
    CHECK(revo_vrr_probe(vdir, &st) == 0 && st.dir_present && !st.lfc_active, "VRR probe standby");
    snprintf(p, sizeof(p), "%s/lfc-active", vdir);
    (void)mkdir(p, 0777);
    CHECK(revo_vrr_set_flag(vdir, "lfc-even", 1) == 0, "set lfc-even on");
    CHECK(revo_vrr_set_flag(vdir, "lfc-active", 0) == -1, "refuse lfc-active mutation");
    CHECK(revo_vrr_set_flag(vdir, "../escape", 1) == -1, "refuse path traversal");
    CHECK(revo_vrr_probe(vdir, &st) == 0 && st.lfc_active && st.lfc_even && !st.lfc_off,
          "VRR probe active+even");
    CHECK(revo_vrr_format_summary(&st, 2u, 119.9, sum, sizeof(sum)) > 0 &&
              strstr(sum, "LFC=ON(EVEN)") && strstr(sum, "boot120=APPLIED") && strstr(sum, "disp=119.9Hz"),
          "VRR summary active+even+applied");
    CHECK(revo_vrr_set_flag(vdir, "lfc-off", 1) == 0, "set lfc-off on");
    CHECK(revo_vrr_probe(vdir, &st) == 0 && st.lfc_off, "VRR probe off");
    CHECK(revo_vrr_set_flag(vdir, "lfc-off", 0) == 0 && revo_vrr_set_flag(vdir, "lfc-even", 0) == 0,
          "clear lfc flags");

    /* fghold.h measuring handshake: creates measuring, never creates generating */
    struct stat sb;
    CHECK(revo_vrr_measure_enter(hroot) == 1, "measure_enter creates measuring");
    snprintf(p, sizeof(p), "%s/state/measuring", hroot);
    CHECK(stat(p, &sb) == 0, "measuring dir exists");
    snprintf(p, sizeof(p), "%s/state/generating", hroot);
    CHECK(stat(p, &sb) != 0, "generating dir is never created");
    revo_vrr_measure_leave(hroot);
    snprintf(p, sizeof(p), "%s/state/measuring", hroot);
    CHECK(stat(p, &sb) != 0, "measure_leave removes measuring");
}

static void test_revo_config(void)
{
    struct revo_config c;
    revo_cfg_defaults(&c);
    CHECK(c.schema_version == REVO_CFG_SCHEMA_VERSION && c.revision == 1u, "cfg defaults header");
    CHECK(c.upscaling == REVO_UPS_AUTO && c.texture_detail == 1 && c.sharpness == REVO_SHARP_OFF &&
              c.prefer_hfr == 0 && c.refresh_mode == REVO_REF_AUTO && c.antilag == 0 && c.fov_idx == 3 &&
              c.vignette == 0 && c.chromatic_aberration == 0 && c.film_grain == 0 && c.motion_blur == 1 &&
              c.dynamic_weather == 1 && c.skip_intro == 0 && c.perf_overlay == REVO_POVL_OFF &&
              c.loading_indicator == 1 && c.language == REVO_LANG_FOLLOW,
          "cfg defaults match V3.1 spec");
    CHECK(REVO_POVL_OFF == 0 && REVO_POVL_TOP == 1 && REVO_POVL_BOTTOM == 2 && REVO_POVL_GAME_FPS == 3,
          "perf_overlay single enum distinct values");

    /* Atomic save & load round-trip */
    char tmpl[] = "/tmp/revofx-cfg-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL, "mkdtemp for cfg test");
    if (!dir)
        return;
    char path[320], tmp_path[340];
    snprintf(path, sizeof(path), "%s/revofx.cfg", dir);
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);

    struct revo_config missing;
    CHECK(revo_cfg_load(path, &missing) == 0 && missing.upscaling == REVO_UPS_AUTO, "missing cfg defaults");
    CHECK(revo_cfg_set_by_key(&c, "upscaling", REVO_UPS_FSR4_SOLIZ) == 1 && c.revision == 2u, "set upscaling bumps rev");
    CHECK(revo_cfg_set_by_key(&c, "upscaling", REVO_UPS_FSR4_SOLIZ) == 0 && c.revision == 2u, "noop set keeps rev");
    CHECK(revo_cfg_set_by_key(&c, "perf_overlay", REVO_POVL_BOTTOM) == 1 && c.revision == 3u, "set bottom overlay");
    CHECK(revo_cfg_set_by_key(&c, "bad_key", 1) == -1 && revo_cfg_set_by_key(&c, "sharpness", 99) == -1,
          "reject unknown key and out-of-range value");
    CHECK(revo_cfg_save_atomic(path, &c) == 0, "atomic save succeeds");
    struct stat st;
    CHECK(stat(tmp_path, &st) != 0, "atomic save leaves no .tmp file");

    struct revo_config loaded;
    CHECK(revo_cfg_load(path, &loaded) == 1 && loaded.revision == 3u &&
              loaded.upscaling == REVO_UPS_FSR4_SOLIZ && loaded.perf_overlay == REVO_POVL_BOTTOM,
          "loaded cfg matches saved state");

    /* Stale config never overwrites newer revision */
    struct revo_config newer = loaded;
    CHECK(revo_cfg_set_item(&newer, RCFG_SHARPNESS, REVO_SHARP_LOW) == 1 && newer.revision == 4u, "bump newer rev");
    CHECK(revo_cfg_merge_newer(&newer, &loaded) == 0 && newer.sharpness == REVO_SHARP_LOW && newer.revision == 4u,
          "merge ignores older revision");
    CHECK(revo_cfg_merge_newer(&loaded, &newer) == 1 && loaded.sharpness == REVO_SHARP_LOW && loaded.revision == 4u,
          "merge adopts newer revision");

    /* Corrupt / wrong schema fallback + clamp */
    struct revo_config bad;
    CHECK(revo_cfg_parse("schema_version=99\nupscaling=2\n", &bad) == -1 && bad.upscaling == REVO_UPS_AUTO,
          "unsupported future schema falls back to defaults");
    CHECK(revo_cfg_parse("schema_version=3\nrevision=7\nfov=99\nsharpness=-5\nunknown=1\r\n", &bad) == 0 &&
              bad.revision == 7u && bad.fov_idx == 7 && bad.sharpness == 0,
          "valid schema clamps out-of-range values and handles CRLF");

    /* Restore defaults preserves & increments revision */
    revo_cfg_reset_defaults(&newer);
    CHECK(newer.revision == 5u && newer.upscaling == REVO_UPS_AUTO && newer.sharpness == REVO_SHARP_OFF &&
              newer.motion_blur == 1 && newer.dynamic_weather == 1,
          "reset_defaults restores defaults and bumps revision");

    /* 500 ms Upscaling debounce */
    struct revo_cfg_upscale_debounce deb;
    revo_cfg_deb_init(&deb, REVO_UPS_AUTO);
    int out = -1;
    revo_cfg_deb_request(&deb, REVO_UPS_FSR4_SOLIZ, 1000u);
    CHECK(revo_cfg_deb_poll(&deb, 1300u, &out) == 0, "debounce holds at 300ms");
    revo_cfg_deb_request(&deb, REVO_UPS_GAME_TAA, 1400u);
    CHECK(revo_cfg_deb_poll(&deb, 1700u, &out) == 0, "debounce restarts on rapid change");
    CHECK(revo_cfg_deb_poll(&deb, 1900u, &out) == 1 && out == REVO_UPS_GAME_TAA,
          "debounce commits final pick after 500ms");
}

static void test_revo_display_policy(void)
{
    struct revo_config cfg;
    struct revo_display_caps caps;
    struct revo_display_plan plan;

    /* 1. 4K120 + AUTO -> 2048x1152 -> 3840x2160, 120Hz, FSR4 SOLIZ, HFR toggle hidden */
    revo_cfg_defaults(&cfg);
    memset(&caps, 0, sizeof(caps));
    caps.has_4k60 = 1; caps.has_4k120 = 1; caps.has_1440p60 = 1; caps.has_1440p120 = 1;
    caps.vrr_active = 1; caps.lfc_active = 1;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.render_w == 2048u && plan.render_h == 1152u && plan.output_w == 3840u && plan.output_h == 2160u &&
              plan.target_hz == 120u && plan.use_4k_profile == 1 && plan.want_boot_120hz == 1 &&
              plan.prefer_hfr_visible == 0 && plan.effective_upscaling == REVO_UPS_FSR4_SOLIZ &&
              plan.is_native_aa == 0 && plan.sharpness_available == 1 && plan.lfc_cooperate == 1,
          "4K120 auto plan selects 1152p->4K FSR4 SOLIZ");

    /* 1b. 4K120 + FSR4 FULL -> 1920x1080 -> 3840x2160 */
    cfg.upscaling = REVO_UPS_FSR4_FULL;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.render_w == 1920u && plan.render_h == 1080u && plan.output_w == 3840u && plan.output_h == 2160u &&
              plan.use_4k_profile == 1 && plan.effective_upscaling == REVO_UPS_FSR4_FULL &&
              plan.is_native_aa == 0 && plan.sharpness_available == 1,
          "4K120 FULL plan selects 1080p->4K FSR4 FULL");

    /* 2. 4K60 + 1440p120 conflict: default OFF -> 4K60, HFR toggle visible */
    revo_cfg_defaults(&cfg);
    memset(&caps, 0, sizeof(caps));
    caps.has_4k60 = 1; caps.has_1440p60 = 1; caps.has_1440p120 = 1;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.prefer_hfr_visible == 1 && plan.prefer_hfr_enabled == 1 &&
              plan.output_w == 3840u && plan.target_hz == 60u && plan.use_4k_profile == 1 &&
              plan.want_boot_120hz == 0 && plan.effective_upscaling == REVO_UPS_FSR4_SOLIZ,
          "conflict default prefers 4K60 SOLIZ");

    /* 3. Conflict + prefer_hfr=ON + AUTO -> 1440p120 Native AA (SOLIZ), 2K compact VRAM */
    cfg.prefer_hfr = 1;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.render_w == 2560u && plan.render_h == 1440u && plan.output_w == 2560u && plan.output_h == 1440u &&
              plan.target_hz == 120u && plan.use_4k_profile == 0 && plan.want_boot_120hz == 1 &&
              plan.effective_upscaling == REVO_UPS_FSR4_SOLIZ && plan.is_native_aa == 1,
          "conflict prefer_hfr selects 1440p120 Native AA SOLIZ");

    /* 4. Conflict + FORCE_60HZ disables prefer_hfr and keeps 4K60 */
    cfg.refresh_mode = REVO_REF_FORCE_60HZ;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.prefer_hfr_enabled == 0 && plan.output_w == 3840u && plan.target_hz == 60u && plan.want_boot_120hz == 0,
          "FORCE_60HZ disables prefer_hfr");

    /* 5. Pure 2K 120Hz display + AUTO -> Native AA 1440p120 SOLIZ, HFR toggle hidden */
    revo_cfg_defaults(&cfg);
    memset(&caps, 0, sizeof(caps));
    caps.has_1440p60 = 1; caps.has_1440p120 = 1; caps.vrr_active = 1; caps.lfc_active = 1; caps.lfc_user_off = 1;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.prefer_hfr_visible == 0 && plan.render_w == 2560u && plan.output_w == 2560u &&
              plan.target_hz == 120u && plan.effective_upscaling == REVO_UPS_FSR4_SOLIZ &&
              plan.is_native_aa == 1 && plan.use_4k_profile == 0 && plan.lfc_cooperate == 0,
          "pure 2K120 AUTO selects Native AA SOLIZ and respects lfc_user_off");

    /* 5b. Pure 2K 120Hz display + FSR4 FULL -> 2240x1260 -> 2560x1440 */
    cfg.upscaling = REVO_UPS_FSR4_FULL;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.render_w == 2240u && plan.render_h == 1260u && plan.output_w == 2560u && plan.output_h == 1440u &&
              plan.use_4k_profile == 0 && plan.effective_upscaling == REVO_UPS_FSR4_FULL &&
              plan.is_native_aa == 0 && plan.sharpness_available == 1,
          "pure 2K120 FULL selects 1260p->1440p FSR4 FULL");

    /* 6. GAME_TAA and OFF disable sharpness availability */
    cfg.upscaling = REVO_UPS_GAME_TAA;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.sharpness_available == 0 && plan.texture_detail_available == 1, "GAME_TAA disables sharpness");
    cfg.upscaling = REVO_UPS_OFF;
    revo_display_resolve(&caps, &cfg, &plan);
    CHECK(plan.sharpness_available == 0 && plan.texture_detail_available == 0, "OFF disables sharpness and LOD");
}

static uint64_t g_ws_wr_vas[8];
static uint32_t g_ws_wr_cnt = 0u;
static uint8_t g_ws_mock[64];
static uint64_t g_ws_base = 0x1068001000ull;

static int mock_ws_rd(uint64_t va, void *dst, size_t n, void *)
{
    if (va < g_ws_base || va + n > g_ws_base + sizeof(g_ws_mock))
        return -1;
    memcpy(dst, g_ws_mock + (va - g_ws_base), n);
    return 0;
}

static int mock_ws_wr(uint64_t va, const void *src, size_t n, void *)
{
    if (va < g_ws_base || va + n > g_ws_base + sizeof(g_ws_mock))
        return -1;
    if (g_ws_wr_cnt < 8u)
        g_ws_wr_vas[g_ws_wr_cnt++] = va;
    memcpy(g_ws_mock + (va - g_ws_base), src, n);
    return 0;
}

static void test_v32_round2(void)
{
    /* 1. Display caps persistence & VideoOut probe matrix */
    char dt[] = "/tmp/revofx-v32-XXXXXX";
    char *dir = mkdtemp(dt);
    CHECK(dir != NULL, "mkdtemp for v3.2 test");
    if (!dir)
        return;
    char dcp[320], cfp[320];
    snprintf(dcp, sizeof(dcp), "%s/revo-display-caps.cfg", dir);
    snprintf(cfp, sizeof(cfp), "%s/revofx.cfg", dir);

    struct revo_display_caps dc = {};
    revo_dcaps_defaults(&dc);
    CHECK(dc.has_4k120 == 1 && dc.current_w == 3840u, "dcaps defaults to 4K120");
    CHECK(revo_dcaps_from_videoout(&dc, 100u, 100u, 60u, 0, 0) == 0, "invalid resolution rejected");
    CHECK(revo_dcaps_from_videoout(&dc, 3840u, 2160u, 60u, 0, 0) == 1 &&
              dc.has_4k60 == 1 && dc.has_4k120 == 0 && dc.current_hz == 60u,
          "4K60 probe clears has_4k120");
    dc.has_1440p120 = 1;
    CHECK(revo_dcaps_from_videoout(&dc, 2560u, 1440u, 120u, 1, 1) == 1 &&
              dc.has_4k60 == 1 && dc.has_4k120 == 0 && dc.has_1440p120 == 1,
          "prefer_hfr preserves 4K60+1440p120 conflict metadata");
    CHECK(revo_dcaps_save_atomic(dcp, &dc) == 0, "dcaps atomic save");
    struct revo_display_caps dc2 = {};
    CHECK(revo_dcaps_load(dcp, &dc2) == 1 && dc2.has_4k60 == 1 && dc2.has_4k120 == 0 &&
              dc2.has_1440p120 == 1 && dc2.current_w == 2560u,
          "dcaps load round-trip");
    struct revo_config cfg = {};
    struct revo_display_plan dp = {};
    revo_cfg_defaults(&cfg);
    cfg.prefer_hfr = 1;
    CHECK(revo_cfg_save_atomic(cfp, &cfg) == 0, "cfg save for boot plan");
    revo_display_boot_plan(cfp, dcp, NULL, NULL, &dp);
    CHECK(dp.use_4k_profile == 0 && dp.target_hz == 120u && dp.render_w == 2560u &&
              dp.effective_upscaling == REVO_UPS_FSR4_SOLIZ && dp.is_native_aa == 1,
          "boot plan resolves 1440p120 Native AA SOLIZ when conflict+prefer_hfr");

    /* Pure 2K60 display without prefer_hfr clears 4K flags */
    CHECK(revo_dcaps_from_videoout(&dc, 2560u, 1440u, 60u, 0, 0) == 1 &&
              dc.has_4k60 == 0 && dc.has_4k120 == 0 && dc.has_1440p60 == 1,
          "pure 2K60 display clears 4K flags");

    /* Corrupt dcaps falls back to defaults */
    FILE *bad = fopen(dcp, "wb");
    if (bad) { fputs("schema=99\ncurrent_w=10\n", bad); fclose(bad); }
    CHECK(revo_dcaps_load(dcp, &dc2) == -1 && dc2.current_w == 3840u && dc2.has_4k120 == 1,
          "corrupt dcaps restores defaults");
    (void)unlink(dcp);
    (void)unlink(cfp);

    /* 2. Exact nominal refresh snapping */
    const double n59 = 60000.0 / 1001.0;
    const double n119 = 120000.0 / 1001.0;
    CHECK(fabs(revo_pace_snap_hz(59.93) - n59) < 1e-6, "59.93 snaps to 59.94006");
    CHECK(fabs(revo_pace_snap_hz(60.04) - 60.0) < 1e-6, "60.04 snaps to 60.000");
    CHECK(fabs(revo_pace_snap_hz(119.86) - n119) < 1e-6, "119.86 snaps to 119.88012");
    CHECK(fabs(revo_pace_snap_hz(120.06) - 120.0) < 1e-6, "120.06 snaps to 120.000");
    CHECK(fabs(revo_pace_snap_hz(75.0) - 75.0) < 1e-6, "out-of-band 75.0 untouched");
    CHECK(revo_pace_vblank_ticks(1200000000ull, 120.05) == 10000000ull, "exact 120Hz vblank ticks");
    CHECK(revo_pace_vblank_ticks(1200000000ull, 0.0) == 0ull, "0 Hz vblank ticks returns 0");

    /* 3. Hardware VRR flip-interval quantization detector */
    struct revo_vrr_meas vm = {};
    const uint64_t hz_t = 1000000ull; /* 1 tick = 1 us */
    uint64_t t = 1000000ull;
    for (int i = 0; i < 32; i++)
    {
        t += (uint64_t)(33333 + (i % 3) * 10); /* quantized to 4 * 8.333 ms */
        (void)revo_vrr_meas_sample(&vm, t, hz_t, 120.0);
    }
    CHECK(vm.state == REVO_VRR_HW_FIXED && vm.quant_pct >= 85u, "quantized 120Hz flips classified FIXED");
    revo_vrr_meas_reset(&vm);
    t = 1000000ull;
    static const uint32_t vrr_dt[12] = {28100, 30400, 31900, 34900, 36200, 38100, 29700, 35500, 37400, 39600, 27600, 31200};
    for (int i = 0; i < 36; i++)
    {
        t += vrr_dt[i % 12];
        (void)revo_vrr_meas_sample(&vm, t, hz_t, 120.0);
    }
    CHECK(vm.state == REVO_VRR_HW_VARIABLE && vm.quant_pct <= 45u, "spread flips classified VARIABLE");
    const uint32_t prev_tot = vm.total;
    t += 200000ull; /* 200 ms stall ignored */
    (void)revo_vrr_meas_sample(&vm, t, hz_t, 120.0);
    CHECK(vm.total == prev_tot, "200 ms stall ignored by VRR detector");

    /* 4. Safe Start crash-loop auto-recovery */
    char mp[320], sp[320];
    snprintf(mp, sizeof(mp), "%s/boot-active", dir);
    snprintf(sp, sizeof(sp), "%s/safe-mode", dir);
    revo_safe_boot_clear(mp, sp);
    CHECK(revo_safe_boot_begin(mp, sp) == 0 && revo_guard_exists(mp) == 1 && revo_guard_exists(sp) == 0,
          "normal boot sets marker only");
    /* Simulate crash (marker left behind) -> next boot enters Safe Mode */
    CHECK(revo_safe_boot_begin(mp, sp) == 1 && revo_guard_exists(mp) == 0 && revo_guard_exists(sp) == 1,
          "leftover marker triggers Safe Mode");
    CHECK(revo_safe_boot_healthy(299L, 89u) == 0 && revo_safe_boot_healthy(300L, 10u) == 1 &&
              revo_safe_boot_healthy(5L, 90u) == 1,
          "safe boot healthy threshold (300 frames OR 90 s)");
    revo_safe_boot_clear(mp, sp);
    CHECK(revo_guard_exists(mp) == 0 && revo_guard_exists(sp) == 0, "safe boot clear removes both markers");

    /* 5. Patch-site conflict guard */
    const uint8_t po[4] = {0x90, 0x90, 0x90, 0x90};
    const uint8_t pp[4] = {0x31, 0xc0, 0xc3, 0x90};
    const uint8_t px[4] = {0xeb, 0xfe, 0x90, 0x90};
    CHECK(revo_patch_classify_site(po, po, pp, 4u, 0) == REVO_PATCH_MATCH_ORIG, "orig site classified");
    CHECK(revo_patch_classify_site(pp, po, pp, 4u, 0) == REVO_PATCH_ALREADY, "already site classified");
    CHECK(revo_patch_classify_site(px, po, pp, 4u, 0) == REVO_PATCH_CONFLICT, "conflict site classified");
    CHECK(revo_patch_plan_verdict(3u, 2u, 1u, 0u) == REVO_PATCH_PLAN_APPLY, "plan APPLY");
    CHECK(revo_patch_plan_verdict(3u, 0u, 3u, 0u) == REVO_PATCH_PLAN_ALREADY, "plan ALREADY");
    CHECK(revo_patch_plan_verdict(3u, 2u, 0u, 1u) == REVO_PATCH_PLAN_CONFLICT_SKIP, "plan CONFLICT_SKIP");

    /* 6. Water Sun Fix: all 4 signatures + half-written rejection + strict write order */
    for (uint32_t k = 0u; k < REVO_WATERSUN_NSITES; k++)
    {
        memset(g_ws_mock, 0, sizeof(g_ws_mock));
        memcpy(g_ws_mock + 0u, REVO_WS_DEFS[k].prefix, 16u);
        memcpy(g_ws_mock + 16u, REVO_WS_DEFS[k].orig, 8u);
        memcpy(g_ws_mock + 24u, REVO_WS_DEFS[k].suffix, 8u);
        struct revo_ws_hit hits[4] = {};
        uint32_t nh = 0u;
        CHECK(revo_ws_scan_chunk(g_ws_mock, 32u, sizeof(g_ws_mock), g_ws_base, hits, &nh, 4u) == 1u &&
                  nh == 1u && hits[0].kind == (int)k && hits[0].va == g_ws_base + 16u,
              "watersun sig match for shader %u", (unsigned)k);
        /* Half-written site rejected */
        uint8_t half[8];
        memcpy(half, REVO_WS_DEFS[k].orig, 4u);
        memcpy(half + 4u, REVO_WS_DEFS[k].patch + 4u, 4u);
        CHECK(revo_ws_classify_bytes((int)k, half) == -1, "watersun rejects half-written state");
        /* Enable order: HIGH dword (+4) BEFORE LOW dword (+0) */
        g_ws_wr_cnt = 0u;
        CHECK(revo_ws_apply_site((int)k, g_ws_base + 16u, 1, mock_ws_rd, mock_ws_wr, NULL) == 0 &&
                  g_ws_wr_cnt == 2u && g_ws_wr_vas[0] == g_ws_base + 20u && g_ws_wr_vas[1] == g_ws_base + 16u &&
                  revo_ws_classify_bytes((int)k, g_ws_mock + 16u) == 1,
              "watersun enable writes HIGH dword before LOW dword");
        /* Disable order: LOW dword (+0) BEFORE HIGH dword (+4) */
        g_ws_wr_cnt = 0u;
        CHECK(revo_ws_apply_site((int)k, g_ws_base + 16u, 0, mock_ws_rd, mock_ws_wr, NULL) == 0 &&
                  g_ws_wr_cnt == 2u && g_ws_wr_vas[0] == g_ws_base + 16u && g_ws_wr_vas[1] == g_ws_base + 20u &&
                  revo_ws_classify_bytes((int)k, g_ws_mock + 16u) == 0,
              "watersun disable writes LOW dword before HIGH dword");
    }
    char wsb[128];
    CHECK(revo_ws_format_status(REVO_WS_ACTIVE, 4u, 4u, wsb, sizeof(wsb)) > 0 &&
              revo_ws_parse_status_state(wsb) == REVO_WS_ACTIVE,
          "watersun status format/parse round-trip");

    /* 7. Cache manifest validation (mismatch purges stale .bin, match preserves) */
    char cdir[320];
    snprintf(cdir, sizeof(cdir), "%s/cache", dir);
    (void)mkdir(cdir, 0777);
    const char *sbin = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bin";
    char sfp[512];
    snprintf(sfp, sizeof(sfp), "%s/%s", cdir, sbin);
    FILE *sf = fopen(sfp, "wb");
    if (sf) { fputs("stale", sf); fclose(sf); }
    uint32_t purged = 0u;
    CHECK(revo_cache_validate_manifest(cdir, REVO_CACHE_BUILD_TAG, &purged) == 0 && purged == 1u,
          "stale manifest purges old shader binary");
    sf = fopen(sfp, "wb");
    if (sf) { fputs("fresh", sf); fclose(sf); }
    purged = 0u;
    CHECK(revo_cache_validate_manifest(cdir, REVO_CACHE_BUILD_TAG, &purged) == 1 && purged == 0u,
          "matching manifest preserves warm shader binary");
    uint32_t rem = 0u;
    (void)revo_cache_clear_dir(cdir, &rem);
    char mf[512];
    snprintf(mf, sizeof(mf), "%s/%s", cdir, REVO_CACHE_MANIFEST_NAME);
    (void)unlink(mf);
    (void)rmdir(cdir);

    /* 8. Extended status JSON & WebUI HTML buffer ceiling */
    struct revo_cfg_status_snapshot sn = {};
    sn.render_w = 2048u; sn.render_h = 1152u; sn.output_w = 3840u; sn.output_h = 2160u;
    sn.display_hz = 120u; sn.fsr4_gpu_us = 8650u; sn.gpu_busy_pct = 82;
    sn.vrr_hw_state = REVO_VRR_HW_VARIABLE; sn.watersun_state = REVO_WS_ACTIVE;
    sn.safe_mode = 0; sn.cache_state = 2;
    char js[1024];
    CHECK(revo_status_format_json(&sn, js, sizeof(js)) > 0 &&
              strstr(js, "\"gpu_busy_pct\":82") && strstr(js, "\"vrr_hw\":2") &&
              strstr(js, "\"watersun\":2") && strstr(js, "\"safe_mode\":0") &&
              strstr(js, "\"cache_state\":2"),
          "extended status JSON emits real V3.2 telemetry fields");
    CHECK(sizeof(k_revo_web_html) < 14000u, "WebUI HTML (%zu B) fits client body buffer", sizeof(k_revo_web_html));

    /* 9. Audit regression: split Safe Start helpers never false-trigger on retry/idle reboot */
    char mp2[320], sp2[320], stp[320];
    snprintf(mp2, sizeof(mp2), "%s/audit-boot-active", dir);
    snprintf(sp2, sizeof(sp2), "%s/audit-safe-mode", dir);
    snprintf(stp, sizeof(stp), "%s/audit-status.json", dir);
    revo_safe_boot_clear(mp2, sp2);
    CHECK(revo_safe_boot_check_prev(mp2, sp2) == 0 && revo_guard_exists(mp2) == 0 && revo_guard_exists(sp2) == 0,
          "check_prev creates NO marker while waiting for payload/game");
    CHECK(revo_safe_boot_check_prev(mp2, sp2) == 0 && revo_guard_exists(mp2) == 0,
          "repeated retry check_prev stays normal mode");
    CHECK(revo_safe_boot_mark_started(mp2, 0) == 0 && revo_guard_exists(mp2) == 1,
          "mark_started creates marker only once game starts");
    CHECK(revo_safe_boot_check_prev(mp2, sp2) == 1 && revo_guard_exists(mp2) == 0 && revo_guard_exists(sp2) == 1,
          "crash after mark_started triggers Safe Mode next launch");
    CHECK(revo_safe_boot_mark_started(mp2, 1) == 0 && revo_guard_exists(mp2) == 0,
          "mark_started in Safe Mode does NOT re-arm boot marker");
    revo_safe_boot_clear(mp2, sp2);

    /* 10. Non-fsync atomic status JSON round-trip */
    CHECK(revo_status_save_atomic(stp, &sn) == 0, "status save nosync succeeds");
    {
        FILE *f = fopen(stp, "rb");
        char rb[1024] = {};
        const size_t nr = f ? fread(rb, 1u, sizeof(rb) - 1u, f) : 0u;
        if (f) fclose(f);
        CHECK(nr > 0u && strstr(rb, "\"vrr_hw\":2") && strstr(rb, "\"watersun\":2"),
              "status save nosync round-trip intact");
    }
    (void)unlink(stp);

    /* 11. VRR detector reset clears state after Rest Mode wake */
    revo_vrr_meas_reset(&vm);
    CHECK(vm.total == 0u && vm.prev_tsc == 0u && vm.state == REVO_VRR_HW_UNKNOWN,
          "vrr_meas_reset clears anchor and history after Rest Mode resume");
    (void)rmdir(dir);
}

int main(void)
{
    test_revo_tables();
    test_revo_menu();
    test_revo_lodbias();
    test_revo_pace();
    test_revo_antilag();
    test_revo_hitch();
    test_revo_guard();
    test_revo_cache();
    test_revo_vrr();
    test_revo_config();
    test_revo_display_policy();
    test_revo_web();
    test_revo_load_ui();
    test_revo_v2_helpers();
    test_revo_rest();
    test_revo_budget();
    test_revo_stab();
    test_v32_round2();
    printf("revofx_test: %s (%d checks, %d failed)\n", g_fails ? "FAIL" : "PASS", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
