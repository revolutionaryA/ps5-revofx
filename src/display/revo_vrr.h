/* revo_vrr.h - RevoFX V2.4 compatibility with ps5-freesync-vrr-unlock (vrr-on.elf) & boot 120Hz.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure C11 / C++20 header (zero PS5-specific deps; ASan/UBSan host-tested in revofx_test.cpp).
 * Integrates cleanly with hadobedo/ps5-freesync-vrr-unlock (GPL-3.0) with zero overhead when absent:
 *   - Uses the official fghold.h measuring handshake (/data/ps5-fg-ng/state/measuring) so lfcd
 *     temporarily restores baseline refresh during measure_refresh(). Never creates `generating`.
 *   - Bypasses native_pace (SetFlipRate) during 3D gameplay when LFC is active so 30.00 fps uses
 *     our exact TSC limiter (avoiding NPW_FAST watchdog trips), while menus/map stay unlocked.
 *   - Exposes allowlisted lfc-even / lfc-off flag toggles for the LAN WebUI (:6160).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REVO_VRR_DIR        "/data/ps5-vrr-unlock"
#define REVO_VRR_LFC_ACTIVE "/data/ps5-vrr-unlock/lfc-active"
#define REVO_VRR_LFC_EVEN   "/data/ps5-vrr-unlock/lfc-even"
#define REVO_VRR_LFC_OFF    "/data/ps5-vrr-unlock/lfc-off"
#define REVO_VRR_LOG        "/data/vrr-lfcd.txt"
#define REVO_VRR_REVO_LOG   "/data/viceFx/ps5-framegen-logs/ps5-revo-vrr.txt"
#define REVO_VRR_HOLD_ROOT  "/data/ps5-fg-ng"
#define REVO_VRR_YIELD_US   220000u /* > 2x lfcd's 100 ms poll interval */

struct revo_vrr_status
{
    int dir_present;
    int lfc_active;
    int lfc_even;
    int lfc_off;
};

static inline int revo_vrr_path_exists(const char *path)
{
    struct stat st;
    return (path && path[0] != '\0' && stat(path, &st) == 0) ? 1 : 0;
}

static inline int revo_vrr_probe(const char *vrr_dir, struct revo_vrr_status *out)
{
    if (!out)
        return -1;
    memset(out, 0, sizeof(*out));
    if (!vrr_dir || vrr_dir[0] == '\0')
        return -1;
    out->dir_present = revo_vrr_path_exists(vrr_dir);
    if (!out->dir_present)
        return 0;
    char p[256];
    int n;
    n = snprintf(p, sizeof(p), "%s/lfc-active", vrr_dir);
    if (n > 0 && (size_t)n < sizeof(p))
        out->lfc_active = revo_vrr_path_exists(p);
    n = snprintf(p, sizeof(p), "%s/lfc-even", vrr_dir);
    if (n > 0 && (size_t)n < sizeof(p))
        out->lfc_even = revo_vrr_path_exists(p);
    n = snprintf(p, sizeof(p), "%s/lfc-off", vrr_dir);
    if (n > 0 && (size_t)n < sizeof(p))
        out->lfc_off = revo_vrr_path_exists(p);
    return 0;
}

static inline int revo_vrr_measure_enter(const char *hold_root)
{
    if (!hold_root || hold_root[0] == '\0')
        return 0;
    char state_dir[256], meas_dir[288];
    int n = snprintf(state_dir, sizeof(state_dir), "%s/state", hold_root);
    if (n <= 0 || (size_t)n >= sizeof(state_dir))
        return 0;
    n = snprintf(meas_dir, sizeof(meas_dir), "%s/measuring", state_dir);
    if (n <= 0 || (size_t)n >= sizeof(meas_dir))
        return 0;
    (void)mkdir(hold_root, 0777);
    (void)mkdir(state_dir, 0777);
    (void)mkdir(meas_dir, 0777);
    return revo_vrr_path_exists(meas_dir);
}

static inline void revo_vrr_measure_leave(const char *hold_root)
{
    if (!hold_root || hold_root[0] == '\0')
        return;
    char meas_dir[288];
    const int n = snprintf(meas_dir, sizeof(meas_dir), "%s/state/measuring", hold_root);
    if (n <= 0 || (size_t)n >= sizeof(meas_dir))
        return;
    if (rmdir(meas_dir) != 0)
        (void)unlink(meas_dir);
}

static inline int revo_vrr_bypass_native_pace(int lfc_active, int in_menu)
{
    return (lfc_active && !in_menu) ? 1 : 0;
}

static inline int revo_vrr_boot_120hz_want(int force60, int fixed30)
{
    return (!force60 && !fixed30) ? 1 : 0;
}

static inline int revo_vrr_flag_allowed(const char *name)
{
    if (!name)
        return 0;
    return (strcmp(name, "lfc-even") == 0 || strcmp(name, "lfc-off") == 0) ? 1 : 0;
}

static inline int revo_vrr_set_flag(const char *vrr_dir, const char *name, int on)
{
    if (!vrr_dir || vrr_dir[0] == '\0' || strstr(vrr_dir, "..") != NULL)
        return -1;
    if (!revo_vrr_flag_allowed(name))
        return -1;
    char p[256];
    const int n = snprintf(p, sizeof(p), "%s/%s", vrr_dir, name);
    if (n <= 0 || (size_t)n >= sizeof(p))
        return -1;
    if (on)
    {
        (void)mkdir(vrr_dir, 0777);
        (void)mkdir(p, 0777);
    }
    else
    {
        if (rmdir(p) != 0)
            (void)unlink(p);
    }
    return 0;
}

static inline size_t revo_vrr_format_summary(const struct revo_vrr_status *st, uint64_t hz120_state,
                                             double measured_hz, char *buf, size_t cap)
{
    if (!buf || cap == 0u)
        return 0u;
    const char *lfc_s = "ABSENT";
    if (st)
    {
        if (st->lfc_off)
            lfc_s = "OFF";
        else if (st->lfc_active && st->lfc_even)
            lfc_s = "ON(EVEN)";
        else if (st->lfc_active)
            lfc_s = "ON(WIN)";
        else if (st->dir_present)
            lfc_s = "STANDBY";
    }
    const char *b120_s = "PENDING";
    if (hz120_state == 1u)
        b120_s = "60HZ_ONLY";
    else if (hz120_state == 2u)
        b120_s = "APPLIED";
    else if (hz120_state == 3u)
        b120_s = "CFG_ERR";
    int n;
    if (measured_hz > 1.0)
        n = snprintf(buf, cap, "vrr: LFC=%s | boot120=%s | disp=%.1fHz\n", lfc_s, b120_s, measured_hz);
    else
        n = snprintf(buf, cap, "vrr: LFC=%s | boot120=%s\n", lfc_s, b120_s);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}

/* ---- Hardware VRR flip-interval quantization detector (RevoFX V3.2) ----
 * Observes consecutive flip timestamps directly with zero game RVAs or syscalls.
 * On a fixed-refresh display, completed frame intervals quantize tightly to integer multiples
 * of the panel refresh period (e.g. 8.33 ms at 120 Hz or 16.67 ms at 60 Hz).
 * On an active VRR display, intervals spread smoothly across sub-vblank timings. */
enum
{
    REVO_VRR_HW_UNKNOWN = 0,
    REVO_VRR_HW_FIXED = 1,
    REVO_VRR_HW_VARIABLE = 2
};

struct revo_vrr_meas
{
    uint64_t prev_tsc;
    uint32_t total;
    uint32_t quantized;
    uint32_t state;
    uint32_t quant_pct;
};

static inline void revo_vrr_meas_reset(struct revo_vrr_meas *m)
{
    if (!m)
        return;
    memset(m, 0, sizeof(*m));
}

static inline uint32_t revo_vrr_meas_sample(struct revo_vrr_meas *m,
                                            uint64_t now_tsc,
                                            uint64_t tsc_hz,
                                            double nominal_hz)
{
    if (!m || tsc_hz == 0u || !(nominal_hz >= 20.0 && nominal_hz <= 300.0))
        return m ? m->state : (uint32_t)REVO_VRR_HW_UNKNOWN;
    if (m->prev_tsc == 0u || now_tsc <= m->prev_tsc)
    {
        m->prev_tsc = now_tsc;
        return m->state;
    }
    const double dt_ms = (double)(now_tsc - m->prev_tsc) * 1000.0 / (double)tsc_hz;
    m->prev_tsc = now_tsc;
    if (dt_ms < 5.0 || dt_ms > 80.0)
        return m->state; /* ignore pauses, loading stalls, Rest Mode gaps */

    const double period_ms = 1000.0 / nominal_hz;
    const double mult = (double)(uint64_t)(dt_ms / period_ms + 0.5);
    double err_ms = dt_ms - mult * period_ms;
    if (err_ms < 0.0)
        err_ms = -err_ms;

    if (m->total >= 128u)
    {
        m->total >>= 1;
        m->quantized >>= 1;
    }
    m->total++;
    if (err_ms <= 0.45)
        m->quantized++;

    if (m->total >= 24u)
    {
        m->quant_pct = (m->quantized * 100u) / m->total;
        if (m->quant_pct >= 85u)
            m->state = REVO_VRR_HW_FIXED;
        else if (m->quant_pct <= 45u)
            m->state = REVO_VRR_HW_VARIABLE;
    }
    return m->state;
}
