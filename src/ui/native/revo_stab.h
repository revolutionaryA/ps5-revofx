/* revo_stab.h - RevoFX V3.1 unified 17-item native "REVO-FX" tab for GTA VI Pause -> Settings.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Canonical location: src/ui/native/revo_stab.h.
 *
 * Pure C++20 header (zero PS5 deps; ASan/UBSan host-tested in revofx_test.cpp).
 * Binary ABI matches GTA VI's proven stab.h protocol byte-for-byte:
 *   - 1 tab ("REVO-FX"), 3 sections (Display & Quality / Camera & Visuals / Interface & System)
 *   - 17 rows (RS_UPSCALING .. RS_RESTORE), strictly contiguous value hashes per row
 *   - Attribute struct matches stab_attr: page[2], title[2], about[2], section[2], control[2], min, max, step
 *   - Conditional visibility for Prefer High Refresh Rate (only on 4K60 vs 1440p120 conflict)
 *   - Dynamic help text with live algorithm, render -> output resolution, and unified status
 *   - Explicit 2-step confirmation for Restore Defaults (never touches cache, reports, or VRR flags)
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if __has_include("revo_config.h")
#include "revo_config.h"
#include "revo_display_policy.h"
#include "revo_locale.h"
#else
#include "../../config/revo_config.h"
#include "../../display/revo_display_policy.h"
#include "../locale/revo_locale.h"
#endif

#define REVO_STAB_PAGE        0x57460010u
#define REVO_STAB_TAB         0x57460020u
#define REVO_STAB_SET         0x57460003u
#define REVO_STAB_LABELS      0x57460100u
#define REVO_STAB_PANE        0xE4DF46D5u
#define REVO_STAB_LAB_MAX     512u
#define REVO_STAB_DESC_CAP    256u
#define REVO_STAB_POOL_MARGIN 16u
#define REVO_STAB_TAB_ROWS    28

#define REVO_STAB_NROWS       REVO_CFG_NITEMS

/* Exact GTA VI stab.h binary layout for a row's attribute object */
struct revo_stab_attr
{
    const void *const *vt;
    uint32_t page[2];
    uint32_t title[2];
    uint32_t about[2];
    uint32_t section[2];
    uint32_t control[2];
    uint32_t min, max, step;
};

struct revo_stab_ids
{
    uint32_t page, title, about, section, control, no_default, min, max, step;
};

struct revo_stab_row
{
    revo_stab_attr attr;
    uint64_t *member;
    uint32_t value;
    uint32_t first;
    int count;
    int last_pick;
    bool listed;
    bool locked;
    uint32_t lock_hash;
};

struct revo_stab_labels
{
    uint32_t n;
    const char *s[REVO_STAB_LAB_MAX];
};

struct revo_stab_state
{
    revo_stab_labels L;
    int lang;
    uint32_t tab_title_hash;
    uint32_t sec_hash[REVO_SEC_COUNT];
    char desc_buf[REVO_STAB_NROWS][REVO_STAB_DESC_CAP];
    revo_stab_row row[REVO_STAB_NROWS];
};

/* Append-only non-deduplicating label allocation so each row's value hashes stay strictly contiguous */
static inline uint32_t revo_stab_push_label(revo_stab_labels &L, const char *s)
{
    if (!s)
        s = "";
    if (L.n >= REVO_STAB_LAB_MAX)
        return REVO_STAB_LABELS;
    const uint32_t idx = L.n++;
    L.s[idx] = s;
    return REVO_STAB_LABELS + idx;
}

static inline const uint32_t *revo_stab_attr_get(const revo_stab_attr *a, uint32_t id, const revo_stab_ids &k)
{
    if (!a || id == 0u)
        return nullptr;
    if (id == k.page)
        return a->page;
    if (id == k.title)
        return a->title;
    if (id == k.about)
        return a->about;
    if (id == k.section)
        return a->section;
    if (id == k.control)
        return a->control;
    if (id == k.no_default)
        return a->page;
    const bool range = (a->control[0] == 2u) || (a->max > a->min);
    if (range && id == k.min)
        return &a->min;
    if (range && id == k.max)
        return &a->max;
    if (range && id == k.step)
        return &a->step;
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
    const uint32_t need = (uint32_t)rows * (per_row ? per_row : 2u) +
                          (uint32_t)(secs > 0 ? secs : 3) + REVO_STAB_POOL_MARGIN;
    return taken + need <= cap;
}

static inline bool revo_stab_row_fits(uint32_t cap, uint32_t taken, uint32_t per_row)
{
    return taken + (per_row ? per_row : 2u) <= cap;
}

static inline void revo_stab_format_row_desc(char *dst, size_t cap, int id, int lang,
                                             const struct revo_display_plan *plan, int status_id)
{
    if (!dst || cap == 0u || id < 0 || id >= REVO_STAB_NROWS)
        return;
    const int L = (lang == REVO_LOC_EN) ? REVO_LOC_EN : REVO_LOC_ZH;
    const char *base = k_revo_loc_items[id].help[L];
    const char *st = (status_id >= 0 && status_id < REVO_ST_COUNT) ? k_revo_loc_status[status_id][L] : "";
    if (id == RCFG_UPSCALING && plan)
    {
        const int eff = revo_cfg_clamp_i(plan->effective_upscaling, 0, REVO_UPS_COUNT - 1);
        const char *alg = k_revo_loc_ups_name[eff][L];
        if (L == REVO_LOC_EN)
            snprintf(dst, cap, "%s\nActive: %s, %ux%u -> %ux%u [%s]",
                     base, alg, (unsigned)plan->render_w, (unsigned)plan->render_h,
                     (unsigned)plan->output_w, (unsigned)plan->output_h, st);
        else
            snprintf(dst, cap, "%s\n当前使用 %s，%u×%u → %u×%u [%s]",
                     base, alg, (unsigned)plan->render_w, (unsigned)plan->render_h,
                     (unsigned)plan->output_w, (unsigned)plan->output_h, st);
        return;
    }
    if (id == RCFG_SHARPNESS && plan && !plan->sharpness_available)
    {
        const char *why = (plan->effective_upscaling == REVO_UPS_GAME_TAA)
                              ? k_revo_loc_reason_sharp_taa[L]
                              : k_revo_loc_reason_off[L];
        snprintf(dst, cap, "%s\n%s", base, why);
        return;
    }
    if (id == RCFG_TEXTURE_DETAIL && plan && !plan->texture_detail_available)
    {
        snprintf(dst, cap, "%s\n%s", base, k_revo_loc_reason_off[L]);
        return;
    }
    if (id == RCFG_PREFER_HFR && plan && plan->prefer_hfr_visible && !plan->prefer_hfr_enabled)
    {
        snprintf(dst, cap, "%s\n%s", base, k_revo_loc_reason_hfr_locked[L]);
        return;
    }
    if (st[0] != '\0')
        snprintf(dst, cap, "%s [%s]", base, st);
    else
        snprintf(dst, cap, "%s", base);
}

static inline void revo_stab_build(revo_stab_state &st, const void *const *vt,
                                   const struct revo_config *cfg,
                                   const struct revo_display_plan *plan,
                                   int lang, int ups_status_id)
{
    const int L = (lang == REVO_LOC_EN) ? REVO_LOC_EN : REVO_LOC_ZH;
    st.L.n = 0u;
    st.lang = L;
    st.tab_title_hash = revo_stab_push_label(st.L, "REVO-FX");
    for (int s = 0; s < REVO_SEC_COUNT; s++)
        st.sec_hash[s] = revo_stab_push_label(st.L, k_revo_loc_sections[s][L]);

    for (int i = 0; i < REVO_STAB_NROWS; i++)
    {
        const struct revo_locale_item &def = k_revo_loc_items[i];
        revo_stab_row &r = st.row[i];
        r.count = def.nvals;
        r.locked = false;
        r.lock_hash = 0u;
        r.listed = true;

        int row_st = REVO_ST_SAVED;
        if (i == RCFG_UPSCALING)
            row_st = ups_status_id;
        else if (i == RCFG_PREFER_HFR || i == RCFG_REFRESH_MODE || i == RCFG_MOTION_BLUR ||
                 i == RCFG_DYNAMIC_WEATHER || i == RCFG_SKIP_INTRO)
            row_st = REVO_ST_RESTART_REQ;
        else if (i == RCFG_RESTORE_DEFAULTS)
            row_st = REVO_ST_APPLIED;

        if (i == RCFG_PREFER_HFR && plan)
        {
            if (!plan->prefer_hfr_visible)
                r.listed = false;
            else if (!plan->prefer_hfr_enabled)
                r.locked = true;
        }
        else if (i == RCFG_SHARPNESS && plan && !plan->sharpness_available)
            r.locked = true;
        else if (i == RCFG_TEXTURE_DETAIL && plan && !plan->texture_detail_available)
            r.locked = true;

        revo_stab_format_row_desc(st.desc_buf[i], sizeof(st.desc_buf[i]), i, L, plan,
                                  r.locked ? REVO_ST_UNAVAILABLE : row_st);

        const uint32_t title_h = revo_stab_push_label(st.L, def.label[L]);
        const uint32_t desc_h = revo_stab_push_label(st.L, st.desc_buf[i]);

        /* Contiguous non-deduplicated value label hashes */
        const uint32_t first_h = revo_stab_push_label(st.L, def.vals[L][0]);
        uint32_t last_h = first_h;
        for (int v = 1; v < def.nvals; v++)
            last_h = revo_stab_push_label(st.L, def.vals[L][v]);

        r.first = first_h;
        r.attr.vt = vt;
        r.attr.page[0] = REVO_STAB_PAGE;
        r.attr.page[1] = 0u;
        r.attr.title[0] = title_h;
        r.attr.title[1] = 0u;
        r.attr.about[0] = desc_h;
        r.attr.about[1] = 0u;
        r.attr.section[0] = st.sec_hash[def.section];
        r.attr.section[1] = 100u - (uint32_t)def.section;
        r.attr.control[0] = 2u;
        r.attr.control[1] = REVO_STAB_SET;
        r.attr.step = 1u;

        if (r.locked)
        {
            r.lock_hash = revo_stab_push_label(st.L, k_revo_loc_status[REVO_ST_UNAVAILABLE][L]);
            r.attr.min = r.lock_hash;
            r.attr.max = r.lock_hash;
            r.last_pick = 0;
            r.value = r.lock_hash;
        }
        else
        {
            r.attr.min = first_h;
            r.attr.max = last_h;
            const int raw_p = (cfg && i < RCFG_RESTORE_DEFAULTS) ? revo_cfg_get_item(cfg, i) : 0;
            const int p = revo_cfg_clamp_i(raw_p, 0, def.nvals - 1);
            r.last_pick = p;
            r.value = first_h + (uint32_t)p;
        }
    }
}

static inline int revo_stab_listed_count(const revo_stab_state &st)
{
    int n = 0;
    for (int i = 0; i < REVO_STAB_NROWS; i++)
        if (st.row[i].listed)
            n++;
    return n;
}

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

/* Bidirectional sync between GTA VI native Settings UI and revo_config.
 * Returns bitmask of changed persisted items (0..15). If user confirmed Restore Defaults (row 16 == 1),
 * calls revo_cfg_reset_defaults(cfg), sets *out_restored = 1, bounces row 16 back to 0, and syncs all rows. */
static inline uint32_t revo_stab_sync_cfg(revo_stab_state &st, struct revo_config *cfg, int *out_restored)
{
    if (out_restored)
        *out_restored = 0;
    if (!cfg)
        return 0u;

    /* Check explicit 2-step Restore Defaults confirmation first */
    revo_stab_row &rst = st.row[RCFG_RESTORE_DEFAULTS];
    if (rst.listed && !rst.locked && rst.value == rst.first + 1u)
    {
        revo_cfg_reset_defaults(cfg);
        rst.last_pick = 0;
        rst.value = rst.first;
        for (int i = 0; i < RCFG_RESTORE_DEFAULTS; i++)
        {
            revo_stab_row &r = st.row[i];
            if (!r.locked)
            {
                const int def_v = revo_cfg_clamp_i(revo_cfg_get_item(cfg, i), 0, r.count - 1);
                r.last_pick = def_v;
                r.value = r.first + (uint32_t)def_v;
            }
        }
        if (out_restored)
            *out_restored = 1;
        return 0xFFFFu;
    }

    uint32_t changed = 0u;
    for (int i = 0; i < RCFG_RESTORE_DEFAULTS; i++)
    {
        revo_stab_row &r = st.row[i];
        if (!r.listed || r.locked)
            continue;
        const int cur_game = (r.value >= r.first && r.value < r.first + (uint32_t)r.count)
                                 ? (int)(r.value - r.first)
                                 : r.last_pick;
        const int cur_cfg = revo_cfg_clamp_i(revo_cfg_get_item(cfg, i), 0, r.count - 1);
        if (cur_game != r.last_pick)
        {
            if (revo_cfg_set_item(cfg, i, cur_game) >= 0)
            {
                r.last_pick = cur_game;
                changed |= (1u << i);
            }
        }
        else if (cur_cfg != r.last_pick)
        {
            r.last_pick = cur_cfg;
            r.value = r.first + (uint32_t)cur_cfg;
        }
    }
    return changed;
}
