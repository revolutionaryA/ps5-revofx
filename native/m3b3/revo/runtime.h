/* SPDX-License-Identifier: GPL-3.0-or-later
 * Render readers get one coherent 64-bit snapshot. No disk or lock in this adapter. */
#pragma once
#include "store.h"
#include "display.h"
#include <locale.h>

static struct rv_apply_state rv_app;
static struct rv_record rv_last_disk; /* housekeeping thread after startup */
static struct rv_values rv_requested; /* protected by mpad_lock after startup */
static uint32_t rv_dirty, rv_waiting;
static int rv_save_error;
static uint64_t rv_published;
static struct rv_plan rv_active_plan;
static int rv_game_language;

static inline void rv_publish_live(void) {
    uint64_t bits = 0;
    for (unsigned i = 0; i < RS_RESET; ++i)
        bits |= (uint64_t)rv_app.live.v[i] << (i * 4);
    __atomic_store_n(&rv_published, bits, __ATOMIC_RELEASE);
}
static inline int rv_live(unsigned i) {
    return (int)((__atomic_load_n(&rv_published, __ATOMIC_ACQUIRE) >> (i * 4)) & 15u);
}
static void rv_start(void) {
    struct rv_record config = rv_initial();
    rv_save_error = rv_read(RV_ROOT, RV_CONFIG, &config) < 0;
    rv_game_language = rv_locale(setlocale(LC_MESSAGES, NULL));
    rv_last_disk = config;
    rv_requested = config.values;
    rv_begin(&rv_app, rv_requested);
    rv_publish_live();
}
static inline int rv_switch(const char *path) {
    static const char prefix[] = RV_ROOT "/ps5-fg-";
    if (strncmp(path, prefix, sizeof(prefix)-1) != 0) return -1;
    const char *key = path + sizeof(prefix)-1;
    const int up = rv_live(RS_UPSCALER);
    if (!strcmp(key,"stats")) return rv_live(RS_OVERLAY) == 1 || rv_live(RS_OVERLAY) == 2;
    const int fsr = up <= RV_SOLIZ;
    if (!strcmp(key,"upscaler-taa")) return up != RV_OFF;
    if (!strcmp(key,"upscaler-fsr4full")) return up == RV_AUTO || up == RV_FULL;
    if (!strcmp(key,"upscaler-fsr4")) return up == RV_SOLIZ;
    if (!strcmp(key,"fsr4-skip-taa")) return fsr;
    if (!strcmp(key,"lodbias-auto")) return fsr && rv_live(RS_LODBIAS);
    if (!strcmp(key,"rcas-low")) return fsr && rv_live(RS_RCAS) == 1;
    if (!strcmp(key,"rcas-med")) return fsr && rv_live(RS_RCAS) == 2;
    if (!strcmp(key,"rcas-high")) return fsr && rv_live(RS_RCAS) == 3;
    if (!strcmp(key,"antilag")) return rv_live(RS_ANTILAG);
    if (!strcmp(key,"revo-fixed30")) return rv_live(RS_REVOHZ) == 2;
    if (!strcmp(key,"revo-60hz")) return rv_live(RS_REVOHZ) == 1;
    if (!strcmp(key,"revo-vig-on")) return rv_live(RS_VIGNETTE);
    if (!strcmp(key,"revo-ca-on")) return rv_live(RS_CA);
    if (!strcmp(key,"revo-grain-on")) return rv_live(RS_GRAIN);
    if (!strcmp(key,"output-4k")) return rv_active_plan.output == 2160;
    if (!strcmp(key,"revo-2k-only")) return rv_active_plan.trim_pool;
    if (!strcmp(key,"upscale-keep") || !strcmp(key,"gens0")) return 1;
    if (!strcmp(key,"fsr4-run-taa") || !strcmp(key,"lodbias-game") ||
        !strcmp(key,"upscale-reset") || !strcmp(key,"statbar-old")) return 0;
    if (!strcmp(key,"render-720") || !strcmp(key,"render-1080") || !strcmp(key,"gens1") ||
        !strcmp(key,"preset-auto") || !strcmp(key,"f4-fg")) return 0;
    return -1;
}
