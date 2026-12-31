/* SPDX-License-Identifier: GPL-3.0-or-later. Native view of the shared settings catalog. */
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

#include "revo/settings.h"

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
    uint32_t sec_vis_hash, sec_system_hash;
    revo_stab_row row[REVO_STAB_NROWS];
};

static inline uint32_t revo_stab_add_label(revo_stab_labels &L, const char *s)
{
    if (!s)
        s = "";
    /* Each choice list needs consecutive IDs, including repeated words. */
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
    const uint64_t need = (uint64_t)rows * (per_row ? per_row : 2u) + (uint32_t)(secs > 0 ? secs : 2) + REVO_STAB_POOL_MARGIN;
    return taken <= cap && need <= cap - taken;
}

static inline bool revo_stab_row_fits(uint32_t cap, uint32_t taken, uint32_t per_row)
{
    return taken <= cap && (per_row ? per_row : 2u) <= cap - taken;
}

static inline int revo_stab_clamp(int v, int n)
{
    return v < 0 ? 0 : (v >= n ? n - 1 : v);
}

static inline void revo_stab_build(revo_stab_state &st, const void *const *vt,
                                   const int picks[REVO_STAB_NROWS], bool english)
{
    st.L.n = 0;
    st.tab_title_hash = revo_stab_add_label(st.L, "REVO-FX");
    const unsigned lang = english ? 1u : 0u;
    st.sec_core_hash = revo_stab_add_label(st.L, rv_sections[0][lang]);
    st.sec_vis_hash = revo_stab_add_label(st.L, rv_sections[1][lang]);
    st.sec_system_hash = revo_stab_add_label(st.L, rv_sections[2][lang]);
    const uint32_t section[] = {st.sec_core_hash, st.sec_vis_hash, st.sec_system_hash};
    for (int i = 0; i < REVO_STAB_NROWS; i++)
    {
        const rv_definition &d = rv_defs[i];
        revo_stab_row &r = st.row[i];
        r.attr.vt = vt;
        r.attr.page = REVO_STAB_PAGE;
        r.attr.section = section[rv_section(i)];
        r.attr.label = revo_stab_add_label(st.L, d.label[lang]);
        r.attr.desc = revo_stab_add_label(st.L, d.help[lang]);
        r.attr.control[0] = 2u; /* list/choice selector (matches stab.h HdrIntensity template) */
        r.attr.control[1] = 0u;
        r.attr.set = REVO_STAB_SET;
        const uint32_t first_val = revo_stab_add_label(st.L, d.values[lang][0]);
        uint32_t last_val = first_val;
        for (int v = 1; v < d.count; v++)
            last_val = revo_stab_add_label(st.L, d.values[lang][v]);
        r.min_hash = first_val;
        r.attr.min = first_val;
        r.attr.max = last_val;
        r.nvals = d.count;
        const int p = picks ? revo_stab_clamp(picks[i], d.count) : 0;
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
 *  - Otherwise writes picks[i] into row.value so native UI stays in sync with WebUI changes. */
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
        else if (cur_pick != r.last_pick || r.value != r.min_hash + (uint32_t)cur_pick)
        {
            r.last_pick = cur_pick;
            r.value = r.min_hash + (uint32_t)cur_pick;
        }
    }
    return changed;
}
