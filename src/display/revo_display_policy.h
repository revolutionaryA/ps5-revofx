/* revo_display_policy.h - RevoFX V3.2 automatic display & FSR4 adaptation policy.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Canonical location: src/display/revo_display_policy.h.
 */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if __has_include("revo_config.h")
#include "revo_config.h"
#else
#include "../config/revo_config.h"
#endif

#define REVO_DCAPS_PATH   "/data/viceFx/revo-display-caps.cfg"
#define REVO_DCAPS_SCHEMA 1u

struct revo_display_caps
{
    int has_4k60;
    int has_4k120;
    int has_1440p60;
    int has_1440p120;
    uint32_t current_w;
    uint32_t current_h;
    uint32_t current_hz;
    int hdr_on;
    int vrr_supported;
    int vrr_active;
    int lfc_active;
    int lfc_user_off;
};

struct revo_display_plan
{
    uint32_t render_w;
    uint32_t render_h;
    uint32_t output_w;
    uint32_t output_h;
    uint32_t target_hz;
    int use_4k_profile;           /* 1 = 4K (-512 MiB), 0 = 2K compact (-384 MiB) */
    int want_boot_120hz;          /* 1 = request 120Hz before first RegisterBuffers2 */
    int prefer_hfr_visible;       /* 1 iff has_4k60 && has_1440p120 && !has_4k120 */
    int prefer_hfr_enabled;       /* 1 iff prefer_hfr_visible && refresh_mode == AUTO */
    int effective_upscaling;      /* REVO_UPS_FSR4_FULL/SOLIZ/GAME_TAA/OFF */
    int is_native_aa;             /* 1 iff 1440p -> 1440p with FSR4 SOLIZ */
    int sharpness_available;      /* 1 iff FSR4 FULL or FSR4 SOLIZ */
    int texture_detail_available; /* 1 iff upscaling != OFF */
    int lfc_cooperate;            /* 1 iff target 120Hz + VRR + LFC active + not user off */
};

static inline void revo_dcaps_defaults(struct revo_display_caps *c)
{
    if (!c)
        return;
    memset(c, 0, sizeof(*c));
    c->has_4k60 = 1;
    c->has_4k120 = 1;
    c->has_1440p60 = 1;
    c->has_1440p120 = 1;
    c->current_w = 3840u;
    c->current_h = 2160u;
    c->current_hz = 120u;
}

static inline int revo_dcaps_from_videoout(struct revo_display_caps *c,
                                           uint32_t full_w,
                                           uint32_t full_h,
                                           uint32_t measured_hz,
                                           int hz120_offered,
                                           int prefer_hfr_active)
{
    if (!c)
        return 0;
    if (full_w < 1280u || full_w > 7680u || full_h < 720u || full_h > 4320u)
        return 0;
    const int is_4k = (full_w >= 3840u || full_h >= 2160u) ? 1 : 0;
    const uint32_t cur_hz = (measured_hz >= 100u) ? 120u : 60u;
    const int has_120 = (hz120_offered > 0 || cur_hz >= 120u) ? 1 : 0;

    c->current_w = full_w;
    c->current_h = full_h;
    c->current_hz = cur_hz;
    if (is_4k)
    {
        c->has_4k60 = 1;
        c->has_4k120 = has_120;
        c->has_1440p60 = 1;
        if (!c->has_1440p120)
            c->has_1440p120 = has_120;
    }
    else
    {
        c->has_1440p60 = 1;
        c->has_1440p120 = has_120;
        /* Preserve 4K60+1440p120 conflict metadata while user explicitly selected 2K120 via prefer_hfr. */
        if (!(prefer_hfr_active && c->has_4k60 && !c->has_4k120))
        {
            c->has_4k60 = 0;
            c->has_4k120 = 0;
        }
    }
    return 1;
}

static inline size_t revo_dcaps_format(const struct revo_display_caps *c, char *buf, size_t cap)
{
    if (!c || !buf || cap == 0u)
        return 0u;
    const int n = snprintf(buf, cap,
                           "schema=%u\n"
                           "has_4k60=%d\n"
                           "has_4k120=%d\n"
                           "has_1440p60=%d\n"
                           "has_1440p120=%d\n"
                           "current_w=%u\n"
                           "current_h=%u\n"
                           "current_hz=%u\n"
                           "hdr_on=%d\n"
                           "vrr_supported=%d\n",
                           (unsigned)REVO_DCAPS_SCHEMA,
                           c->has_4k60 ? 1 : 0,
                           c->has_4k120 ? 1 : 0,
                           c->has_1440p60 ? 1 : 0,
                           c->has_1440p120 ? 1 : 0,
                           (unsigned)c->current_w,
                           (unsigned)c->current_h,
                           (unsigned)c->current_hz,
                           c->hdr_on ? 1 : 0,
                           c->vrr_supported ? 1 : 0);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}

static inline int revo_dcaps_parse(const char *text, struct revo_display_caps *out)
{
    if (!out)
        return -1;
    revo_dcaps_defaults(out);
    if (!text || text[0] == '\0')
        return -1;
    int saw_schema = 0;
    uint32_t schema = 0u;
    struct revo_display_caps tmp;
    memset(&tmp, 0, sizeof(tmp));
    const char *p = text;
    while (*p)
    {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r')
            eol++;
        const size_t len = (size_t)(eol - p);
        if (len > 0u && len < 96u && p[0] != '#')
        {
            char line[96];
            memcpy(line, p, len);
            line[len] = '\0';
            char *eq = strchr(line, '=');
            if (eq)
            {
                *eq = '\0';
                const char *k = line;
                const char *vs = eq + 1;
                char *endp = NULL;
                const unsigned long uv = strtoul(vs, &endp, 10);
                if (endp != vs)
                {
                    if (strcmp(k, "schema") == 0)              { schema = (uint32_t)uv; saw_schema = 1; }
                    else if (strcmp(k, "has_4k60") == 0)       { tmp.has_4k60 = uv ? 1 : 0; }
                    else if (strcmp(k, "has_4k120") == 0)      { tmp.has_4k120 = uv ? 1 : 0; }
                    else if (strcmp(k, "has_1440p60") == 0)    { tmp.has_1440p60 = uv ? 1 : 0; }
                    else if (strcmp(k, "has_1440p120") == 0)   { tmp.has_1440p120 = uv ? 1 : 0; }
                    else if (strcmp(k, "current_w") == 0)      { tmp.current_w = (uint32_t)uv; }
                    else if (strcmp(k, "current_h") == 0)      { tmp.current_h = (uint32_t)uv; }
                    else if (strcmp(k, "current_hz") == 0)     { tmp.current_hz = (uint32_t)uv; }
                    else if (strcmp(k, "hdr_on") == 0)         { tmp.hdr_on = uv ? 1 : 0; }
                    else if (strcmp(k, "vrr_supported") == 0)  { tmp.vrr_supported = uv ? 1 : 0; }
                }
            }
        }
        p = eol;
        while (*p == '\n' || *p == '\r')
            p++;
    }
    if (!saw_schema || schema != REVO_DCAPS_SCHEMA || tmp.current_w < 1280u || tmp.current_w > 7680u ||
        tmp.current_h < 720u || tmp.current_h > 4320u)
    {
        revo_dcaps_defaults(out);
        return -1;
    }
    if (!tmp.has_4k60 && !tmp.has_4k120 && !tmp.has_1440p60 && !tmp.has_1440p120)
        tmp.has_1440p60 = 1;
    *out = tmp;
    return 0;
}

static inline int revo_dcaps_load(const char *path, struct revo_display_caps *out)
{
    if (!out)
        return -1;
    revo_dcaps_defaults(out);
    if (!path || path[0] == '\0')
        return -1;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    char buf[512];
    const size_t n = fread(buf, 1u, sizeof(buf) - 1u, f);
    fclose(f);
    buf[n] = '\0';
    return revo_dcaps_parse(buf, out) == 0 ? 1 : -1;
}

static inline int revo_dcaps_save_atomic(const char *path, const struct revo_display_caps *c)
{
    if (!c)
        return -1;
    char buf[512];
    const size_t len = revo_dcaps_format(c, buf, sizeof(buf));
    return revo_write_atomic_text(path, buf, len);
}

static inline void revo_display_resolve(const struct revo_display_caps *caps,
                                        const struct revo_config *cfg,
                                        struct revo_display_plan *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!caps || !cfg)
        return;

    const int has_4k = (caps->has_4k120 || caps->has_4k60) ? 1 : 0;
    const int conflict = (caps->has_4k60 && caps->has_1440p120 && !caps->has_4k120) ? 1 : 0;
    out->prefer_hfr_visible = conflict;
    out->prefer_hfr_enabled = (conflict && cfg->refresh_mode == REVO_REF_AUTO) ? 1 : 0;

    int choose_4k = has_4k;
    uint32_t hz = 60u;

    if (cfg->refresh_mode == REVO_REF_FORCE_60HZ || cfg->refresh_mode == REVO_REF_FIXED_30)
    {
        hz = 60u;
        choose_4k = has_4k;
    }
    else if (caps->has_4k120)
    {
        choose_4k = 1;
        hz = 120u;
    }
    else if (conflict && cfg->prefer_hfr)
    {
        choose_4k = 0;
        hz = 120u;
    }
    else if (has_4k)
    {
        choose_4k = 1;
        hz = 60u;
    }
    else
    {
        choose_4k = 0;
        hz = caps->has_1440p120 ? 120u : 60u;
    }

    out->effective_upscaling = (cfg->upscaling == REVO_UPS_AUTO) ? REVO_UPS_FSR4_SOLIZ : cfg->upscaling;
    const int is_full = (out->effective_upscaling == REVO_UPS_FSR4_FULL) ? 1 : 0;

    if (choose_4k)
    {
        out->render_w = is_full ? 1920u : 2048u;
        out->render_h = is_full ? 1080u : 1152u;
        out->output_w = 3840u;
        out->output_h = 2160u;
        out->use_4k_profile = 1;
    }
    else
    {
        out->render_w = is_full ? 2240u : 2560u;
        out->render_h = is_full ? 1260u : 1440u;
        out->output_w = 2560u;
        out->output_h = 1440u;
        out->use_4k_profile = 0;
    }

    out->target_hz = hz;
    out->want_boot_120hz = (cfg->refresh_mode == REVO_REF_AUTO && hz >= 120u) ? 1 : 0;
    out->is_native_aa = (!choose_4k && out->effective_upscaling == REVO_UPS_FSR4_SOLIZ) ? 1 : 0;
    out->sharpness_available =
        (out->effective_upscaling == REVO_UPS_FSR4_FULL || out->effective_upscaling == REVO_UPS_FSR4_SOLIZ) ? 1 : 0;
    out->texture_detail_available = (out->effective_upscaling != REVO_UPS_OFF) ? 1 : 0;
    out->lfc_cooperate =
        (hz >= 120u && caps->vrr_active && caps->lfc_active && !caps->lfc_user_off) ? 1 : 0;
}

static inline void revo_display_boot_plan(const char *cfg_path,
                                          const char *dcaps_path,
                                          struct revo_config *cfg_out,
                                          struct revo_display_caps *caps_out,
                                          struct revo_display_plan *plan_out)
{
    struct revo_config cfg;
    struct revo_display_caps caps;
    revo_cfg_defaults(&cfg);
    if (cfg_path && cfg_path[0] != '\0')
        (void)revo_cfg_load(cfg_path, &cfg);
    revo_dcaps_defaults(&caps);
    if (dcaps_path && dcaps_path[0] != '\0')
        (void)revo_dcaps_load(dcaps_path, &caps);
    if (plan_out)
        revo_display_resolve(&caps, &cfg, plan_out);
    if (cfg_out)
        *cfg_out = cfg;
    if (caps_out)
        *caps_out = caps;
}
