/* revo_display_policy.h - RevoFX V3.1 automatic display & FSR4 adaptation policy.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure C11 / C++20 header (zero PS5-specific deps; ASan/UBSan host-tested in revofx_test.cpp).
 * Encodes the exact V3.1 auto-adaptation matrix:
 *   - 4K display (4K120, 4K60-only, or 4K60+1440p120 conflict with prefer_hfr=OFF):
 *       render 2240x1260 -> output 3840x2160, FSR4 FULL, 4K VRAM profile (-512 MiB / 5724 MiB).
 *   - 2K display (or 4K60+1440p120 conflict with prefer_hfr=ON & refresh_mode=AUTO):
 *       render 2560x1440 -> output 2560x1440, FSR4 FULL Native AA, 2K compact profile (-384 MiB / 5852 MiB).
 *   - Zero DRS, zero frame generation, zero manual render/output overrides.
 */
#pragma once

#include <stdint.h>
#include <string.h>
#include "revo_config.h"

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
    int is_native_aa;             /* 1 iff 1440p -> 1440p with FSR4 FULL */
    int sharpness_available;      /* 1 iff FSR4 FULL or FSR4 SOLIZ */
    int texture_detail_available; /* 1 iff upscaling != OFF */
    int lfc_cooperate;            /* 1 iff target 120Hz + VRR + LFC active + not user off */
};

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

    if (choose_4k)
    {
        out->render_w = 2240u;
        out->render_h = 1260u;
        out->output_w = 3840u;
        out->output_h = 2160u;
        out->use_4k_profile = 1;
    }
    else
    {
        out->render_w = 2560u;
        out->render_h = 1440u;
        out->output_w = 2560u;
        out->output_h = 1440u;
        out->use_4k_profile = 0;
    }

    out->target_hz = hz;
    out->want_boot_120hz = (cfg->refresh_mode == REVO_REF_AUTO && hz >= 120u) ? 1 : 0;
    out->effective_upscaling = (cfg->upscaling == REVO_UPS_AUTO) ? REVO_UPS_FSR4_FULL : cfg->upscaling;
    out->is_native_aa = (!choose_4k && out->effective_upscaling == REVO_UPS_FSR4_FULL) ? 1 : 0;
    out->sharpness_available =
        (out->effective_upscaling == REVO_UPS_FSR4_FULL || out->effective_upscaling == REVO_UPS_FSR4_SOLIZ) ? 1 : 0;
    out->texture_detail_available = (out->effective_upscaling != REVO_UPS_OFF) ? 1 : 0;
    out->lfc_cooperate =
        (hz >= 120u && caps->vrr_active && caps->lfc_active && !caps->lfc_user_off) ? 1 : 0;
}
