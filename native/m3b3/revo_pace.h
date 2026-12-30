/* SPDX-License-Identifier: GPL-3.0-or-later */
/* revo_pace.h - RevoFX Smart 30fps Gameplay + 60/120fps Menu/Map/Settings state machine (host-tested).
 *
 * When fps-full is active (GT_STEP_PATCHED: GTA VI measures real frame delta time so any frame rate runs at 1.0x
 * speed), the 3D world upscaler (mv_apply_hook -> g_mv_calls) runs on every 3D gameplay/cutscene frame, and stops
 * completely while GTA VI is in the Pause Menu, World Map, Settings Menu, Title Screen, or Loading Screen.
 *
 *   - 3D gameplay/cutscenes (g_mv_calls advancing): locked strictly to 30.00 fps (4 vblanks at 120 Hz, 2 at 60 Hz).
 *   - Menus / Map / Settings / Loading (REVO_MENU_STALE_FLIPS consecutive flips without a new g_mv_calls):
 *     unlocked to full refresh (60 fps on 60 Hz displays, up to 120 fps on 120 Hz displays) with zero HDMI blackout.
 *   - Returning to 3D gameplay: re-locks to 30.00 fps immediately on the very first 3D frame.
 *   - Safety guard: if smart_ok is false (stock fixed 1/30 s step, hook not installed, or user picked 30 ALL),
 *     always returns false (strict 30 fps everywhere, zero risk of game speed-up). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define REVO_MENU_STALE_FLIPS 2u

enum
{
    REVO_HZ_60 = 0,      /* 60HZ (NO BLACK, default): keep 60 Hz HDMI (zero blackout, full RGB 4:4:4 HDR); 30fps gameplay, 60fps menus/map */
    REVO_HZ_120 = 1,     /* 120HZ (HDMI, opt-in): switch TV to 120 Hz (~4 s blank); 30fps gameplay, 60-120fps menus/map */
    REVO_HZ_FIXED30 = 2, /* 30 ALL: skip fps-full, pure stock 30fps everywhere (compatibility fallback) */
};

struct revo_menu_fps
{
    uint64_t mv_seen;
    uint32_t stale_run;
    bool in_menu;
};

static inline bool revo_menu_fps_step(struct revo_menu_fps *st, bool smart_ok, uint64_t mv_calls)
{
    if (!smart_ok)
    {
        st->mv_seen = mv_calls;
        st->stale_run = 0u;
        st->in_menu = false;
        return false;
    }
    if (mv_calls != st->mv_seen)
    {
        st->mv_seen = mv_calls;
        st->stale_run = 0u;
        st->in_menu = false;
        return false;
    }
    if (st->stale_run < 100u)
        st->stale_run++;
    st->in_menu = st->stale_run >= REVO_MENU_STALE_FLIPS;
    return st->in_menu;
}
