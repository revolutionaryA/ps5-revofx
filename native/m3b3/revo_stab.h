/* revo_stab.h - RevoFX V2.2 unified native "REVO-FX" Settings tab for GTA VI Pause -> Settings.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure C++ (zero PS5 or WindyFilm dependencies; ASan/UBSan host-tested in revofx_test.cpp).
 * Reuses the exact GTA VI Settings tab protocol proven on 01.002.001 & 01.003.001 (stab_rows.h):
 *   - 1 unified tab ("REVO-FX")
 *   - 2 sections (Core Upscaling & Pacing + Visuals & System)
 *   - 15 rows total (well inside the 28-row tab cap and 80-slot row pool)
 *   - Bidirectional sync: changing a row in GTA VI Settings updates RevoFX immediately,
 *     and changing via L3+R3 or WebUI updates the native tab on next open/collect.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define REVO_STAB_PAGE       0x57460010u
#define REVO_STAB_TAB        0x57460020u
#define REVO_STAB_SET        0x57460003u
#define REVO_STAB_LABELS     0x57460100u
#define REVO_STAB_PANE       0xE4DF46D5u
#define REVO_STAB_LAB_MAX    256u
#define REVO_STAB_POOL_MARGIN 16u
#define REVO_STAB_TAB_ROWS   28

#define REVO_STAB_SEC_CORE   100u
#define REVO_STAB_SEC_VIS    99u

enum
{
    RS_UPSCALER = 0,
    RS_OUTPUT,
    RS_RENDER,
    RS_LODBIAS,
    RS_RCAS,
    RS_REVO2K,
    RS_REVOHZ,
    RS_ANTILAG,
    RS_VIGNETTE,
    RS_CA,
    RS_GRAIN,
    RS_BLUR,
    RS_WEATHER,
    RS_FOV,
    RS_OVERLAY,
    REVO_STAB_NROWS
};

struct revo_stab_def
{
    uint32_t section;
    const char *label;
    const char *about;
    int nvals;
    const char *vals[8];
};

static const revo_stab_def k_revo_stab_defs[REVO_STAB_NROWS] = {
    /* Section 1: Core Upscaling & Pacing (8 rows) */
    {REVO_STAB_SEC_CORE, "Upscaler", "FSR 4.1.2 Full replaces native TAA with superior upscaling.", 4,
     {"OFF", "GAME TAA", "FSR4-SOLIZ", "FSR4 FULL"}},
    {REVO_STAB_SEC_CORE, "Output", "Target output resolution (1440P 2K or 2160P 4K).", 2, {"1440P", "4K"}},
    {REVO_STAB_SEC_CORE, "Render resolution", "Internal render resolution fed into FSR4.", 3, {"1440P", "1080P", "720P"}},
    {REVO_STAB_SEC_CORE, "Texture detail", "FSR4 precision mip LOD bias compensation.", 2, {"OFF", "AUTO"}},
    {REVO_STAB_SEC_CORE, "Sharpness", "FSR4 RCAS sharpening pass (live).", 4, {"OFF", "LOW", "MED", "HIGH"}},
    {REVO_STAB_SEC_CORE, "2K-only VRAM boost", "Drops 4K FSR4 pool to free extra VRAM (next launch).", 2,
     {"OFF", "ON (+640M)"}},
    {REVO_STAB_SEC_CORE, "Menu FPS / Hz", "Auto 120Hz at boot if supported; 30fps gameplay, 60-120fps menus.", 3,
     {"AUTO 120HZ", "60HZ (FORCE)", "30 ALL"}},
    {REVO_STAB_SEC_CORE, "Anti-Lag", "Zero-polling passive low-latency pacing (live).", 2, {"OFF", "ON"}},
    /* Section 2: Visuals & System (7 rows) */
    {REVO_STAB_SEC_VIS, "Vignette", "Screen corner darkening. OFF by default (live).", 2, {"OFF", "GAME"}},
    {REVO_STAB_SEC_VIS, "Chromatic aberr.", "Edge color fringing. OFF by default (live).", 2, {"OFF", "GAME"}},
    {REVO_STAB_SEC_VIS, "Film grain", "Native film grain overlay. OFF by default (live).", 2, {"OFF", "GAME"}},
    {REVO_STAB_SEC_VIS, "Motion blur", "Native 30fps motion blur. ON by default (next launch).", 2, {"ON", "OFF"}},
    {REVO_STAB_SEC_VIS, "Dynamic weather", "Dynamic weather cycles. ON by default (next launch).", 2, {"OFF", "ON"}},
    {REVO_STAB_SEC_VIS, "Field of view", "Third-person camera field of view.", 8,
     {"70 %", "80 %", "90 %", "100 %", "110 %", "120 %", "130 %", "140 %"}},
    {REVO_STAB_SEC_VIS, "Overlay", "Live FPS/frametime bar or native game FPS counter.", 4,
     {"OFF", "TOP", "BOTTOM", "GAME FPS"}},
};

/* Layout identical to stab.h's stab_attr (read by GTA VI's native Settings UI). */
struct revo_stab_attr
{
    const void *const *vt;
    uint32_t page, section, label, desc, control[2], set, min, max, pad;
};

struct revo_stab_ids
{
    uint32_t page, section, label, desc, control, set, min, max, def;
};

struct revo_stab_row
{
    revo_stab_attr attr;
    uint64_t *member;
    uint32_t value;
    int last_pick;
    uint32_t min_hash;
    int nvals;
};

struct revo_stab_labels
{
    uint32_t n;
    const char *s[REVO_STAB_LAB_MAX];
};

struct revo_stab_state
{
    revo_stab_labels L;
    uint32_t tab_title_hash;
    uint32_t sec_core_hash;
    uint32_t sec_vis_hash;
    revo_stab_row row[REVO_STAB_NROWS];
};

static inline uint32_t revo_stab_add_label(revo_stab_labels &L, const char *s)
{
    if (!s)
        s = "";
    for (uint32_t i = 0; i < L.n; i++)
        if (strcmp(L.s[i], s) == 0)
            return REVO_STAB_LABELS + i;
    if (L.n >= REVO_STAB_LAB_MAX)
        return REVO_STAB_LABELS;
    const uint32_t idx = L.n++;
    L.s[idx] = s;
    return REVO_STAB_LABELS + idx;
}

static inline const uint32_t *revo_stab_attr_get(const revo_stab_attr *a, uint32_t id, const revo_stab_ids &k)
{
    if (!a)
        return nullptr;
    if (id == k.page)
        return &a->page;
    if (id == k.section)
        return &a->section;
    if (id == k.label)
        return &a->label;
    if (id == k.desc)
        return &a->desc;
    if (id == k.control)
        return a->control;
    if (id == k.set)
        return &a->set;
    if (id == k.min)
        return &a->min;
    if (id == k.max)
        return &a->max;
    return nullptr;
}

static inline bool revo_stab_pool_sane(uint64_t pool, uint32_t cap, uint32_t taken)
{
    return pool >= 0x10000ull && cap >= 16u && cap <= 512u && taken <= cap;
}

static inline bool revo_stab_page_fits(uint32_t cap, uint32_t taken, int rows, int secs, uint32_t per_row)
{
    if (rows <= 0 || rows > REVO_STAB_TAB_ROWS)
        return false;
    const uint32_t need = (uint32_t)rows * (per_row ? per_row : 2u) + (uint32_t)(secs > 0 ? secs : 2) + REVO_STAB_POOL_MARGIN;
    return taken + need <= cap;
}

static inline bool revo_stab_row_fits(uint32_t cap, uint32_t taken, uint32_t per_row)
{
    return taken + (per_row ? per_row : 2u) <= cap;
}

static inline int revo_stab_clamp(int v, int n)
{
    return v < 0 ? 0 : (v >= n ? n - 1 : v);
}

typedef const char *(*revo_stab_tr_fn)(const char *);

static inline void revo_stab_build(revo_stab_state &st, const void *const *vt,
                                   const int picks[REVO_STAB_NROWS], revo_stab_tr_fn tr)
{
    st.L.n = 0;
    st.tab_title_hash = revo_stab_add_label(st.L, "REVO-FX");
    st.sec_core_hash = revo_stab_add_label(st.L, tr ? tr("CORE UPSCALING & PACING") : "CORE UPSCALING & PACING");
    st.sec_vis_hash = revo_stab_add_label(st.L, tr ? tr("VISUALS & SYSTEM") : "VISUALS & SYSTEM");
    for (int i = 0; i < REVO_STAB_NROWS; i++)
    {
        const revo_stab_def &d = k_revo_stab_defs[i];
        revo_stab_row &r = st.row[i];
        r.attr.vt = vt;
        r.attr.page = REVO_STAB_PAGE;
        r.attr.section = d.section;
        r.attr.label = revo_stab_add_label(st.L, tr ? tr(d.label) : d.label);
        r.attr.desc = revo_stab_add_label(st.L, tr ? tr(d.about) : d.about);
        r.attr.control[0] = 2u; /* list/choice selector (matches stab.h HdrIntensity template) */
        r.attr.control[1] = 0u;
        r.attr.set = REVO_STAB_SET;
        const uint32_t first_val = revo_stab_add_label(st.L, tr ? tr(d.vals[0]) : d.vals[0]);
        uint32_t last_val = first_val;
        for (int v = 1; v < d.nvals; v++)
            last_val = revo_stab_add_label(st.L, tr ? tr(d.vals[v]) : d.vals[v]);
        r.min_hash = first_val;
        r.attr.min = first_val;
        r.attr.max = last_val;
        r.nvals = d.nvals;
        const int p = picks ? revo_stab_clamp(picks[i], d.nvals) : 0;
        r.last_pick = p;
        r.value = first_val + (uint32_t)p;
    }
}

/* Fill the 4-word tab descriptor expected by GTA VI's tab list builder. */
static inline void revo_stab_desc(const revo_stab_state &st, uint32_t out[4])
{
    out[0] = REVO_STAB_PAGE;
    out[1] = REVO_STAB_TAB;
    out[2] = st.tab_title_hash;
    out[3] = REVO_STAB_PANE;
}

static inline void revo_stab_tab_fill(uint8_t *o, uint64_t vt0, uint64_t vt10, const uint32_t desc[4], bool selected)
{
    memcpy(o + 0x00, &vt0, 8);
    memcpy(o + 0x10, &vt10, 8);
    memcpy(o + 0x18, desc, 16);
    o[0x28] = selected ? 1u : 0u;
}

/* Pure bidirectional sync step:
 *  - If GTA VI UI changed any row.value since last sync, updates picks[i] and sets bit i in returned mask.
 *  - Otherwise writes picks[i] into row.value so native UI stays in sync with L3+R3 / WebUI changes. */
static inline uint32_t revo_stab_sync_step(revo_stab_state &st, int picks[REVO_STAB_NROWS])
{
    uint32_t changed = 0u;
    for (int i = 0; i < REVO_STAB_NROWS; i++)
    {
        revo_stab_row &r = st.row[i];
        const int cur_game = (r.value >= r.min_hash && r.value < r.min_hash + (uint32_t)r.nvals)
                                 ? (int)(r.value - r.min_hash)
                                 : r.last_pick;
        const int cur_pick = revo_stab_clamp(picks[i], r.nvals);
        if (cur_game != r.last_pick)
        {
            picks[i] = cur_game;
            r.last_pick = cur_game;
            changed |= (1u << i);
        }
        else if (cur_pick != r.last_pick)
        {
            r.last_pick = cur_pick;
            r.value = r.min_hash + (uint32_t)cur_pick;
        }
    }
    return changed;
}
