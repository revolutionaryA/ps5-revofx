/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "settings.h"
struct rv_display {
    unsigned panel, signal; /* lines. Zero means unknown. Never use the game buffer height. */
    int limited_1440, supports_4k60, supports_4k120, supports_1440_120;
};
struct rv_plan {
    unsigned render, output;
    int high_refresh, conflict, trim_pool;
};
/* Reject padded frame buffers and unrecognised modes. */
static inline unsigned rv_signal(unsigned width, unsigned height) {
    if (width == 3840 && height == 2160) return 2160;
    if (width == 2560 && height == 1440) return 1440;
    return 0;
}
static inline struct rv_plan rv_resolve(struct rv_display d, struct rv_values v) {
    struct rv_plan p;
    memset(&p, 0, sizeof(p));
    const int automatic = v.v[RS_REVOHZ] == 0;
    const int qhd = d.panel == 1440 || d.limited_1440 || d.signal == 1440;
    const int uhd = !qhd && (d.signal == 2160 ||
        (d.panel == 2160 && (d.supports_4k60 || d.supports_4k120)));
    p.conflict = uhd && d.supports_4k60 && !d.supports_4k120 && d.supports_1440_120;
    if (uhd && !(p.conflict && automatic && v.v[RS_PREFER_HZ])) {
        p.render = 1260;
        p.output = 2160;
        p.high_refresh = automatic && d.supports_4k120;
    } else if (qhd || d.signal == 1440 || p.conflict) {
        p.render = p.output = 1440;
        p.trim_pool = 1;
        p.high_refresh = automatic && d.supports_1440_120;
    }
    return p;
}
static inline unsigned rv_intervals_30(double hz) {
    if (hz >= 59.0 && hz <= 60.91) return 2;
    if (hz >= 118.0 && hz <= 121.81) return 4;
    return 0;
}

/* A generic 120 Hz offer cannot establish 4K120. Keep UHD until there is
 * a measured UHD120 signal or the user has chosen the high refresh option. */
static inline struct rv_plan rv_video_plan(unsigned before, unsigned after, int offered,
                                          int configured, double measured, struct rv_values v) {
    struct rv_display d;
    memset(&d, 0, sizeof(d));
    /* A failed post-switch query cannot confirm a new resolution. */
    if (!after) return rv_resolve(d, v);
    d.signal = before;
    d.supports_4k60 = before == 2160;
    d.supports_4k120 = before == 2160 && after == 2160 && rv_intervals_30(measured) == 4;
    d.supports_1440_120 = offered;
    struct rv_plan plan = rv_resolve(d, v);
    const int choice = plan.conflict;
    /* The actual output wins if a mode request failed or retained UHD. */
    if (after && (plan.output != after || !configured)) {
        d.signal = after;
        d.supports_1440_120 = after == 1440 && offered;
        plan = rv_resolve(d, v);
        plan.conflict = choice;
    }
    plan.high_refresh = rv_intervals_30(measured) == 4;
    return plan;
}
