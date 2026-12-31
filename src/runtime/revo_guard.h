/* revo_guard.h - exit write fence, multi-thread stop hold, and 300-frame health fuse.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from Swordpdf/ps5-fgng (loader/fence.h, loader/hold.h, loader/life.c; GPL-3.0-or-later).
 * Pure C/C++ with zero syscalls: tested directly on the host in native/one/tests/revofx_test.cpp.
 */
#ifndef REVO_GUARD_H
#define REVO_GUARD_H

#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 1. Exit write fence (prevents kernel panic when writing to a closing game) ---- */

struct revo_fence {
    pid_t pid;
    uint64_t at;
    uint64_t want;
    int lost;
    unsigned checked;
    unsigned refused;
    unsigned unread;
};

typedef int (*revo_fence_alive_fn)(pid_t pid, void *ctx);
typedef int (*revo_fence_rd_fn)(pid_t pid, uint64_t at, void *dst, size_t n, void *ctx);

static inline void revo_fence_arm(struct revo_fence *f, pid_t pid, uint64_t at, uint64_t want) {
    f->pid = pid;
    f->at = at;
    f->want = want;
    f->lost = 0;
    f->checked = 0;
    f->refused = 0;
    f->unread = 0;
}

/* Returns 1 if safe to write to `f->pid`, 0 if refused.
 * - Unarmed fence (at == 0) allows.
 * - Once `lost` is set (dead pid or wrong 8-byte magic), permanently refuses.
 * - A failed read refuses THIS write (`unread++`, `refused++`) without marking `lost`.
 */
static inline int revo_fence_allow(struct revo_fence *f,
                                   revo_fence_alive_fn alive_fn,
                                   revo_fence_rd_fn rd_fn,
                                   void *ctx) {
    if (!f || f->at == 0)
        return 1;
    f->checked++;
    if (f->lost) {
        f->refused++;
        return 0;
    }
    if (!alive_fn || !alive_fn(f->pid, ctx)) {
        f->lost = 1;
        f->refused++;
        return 0;
    }
    uint64_t got = 0;
    if (!rd_fn || rd_fn(f->pid, f->at, &got, sizeof(got), ctx) != 0) {
        f->unread++;
        f->refused++;
        return 0;
    }
    if (got != f->want) {
        f->lost = 1;
        f->refused++;
        return 0;
    }
    return 1;
}

/* ---- 2. Multi-thread stop hold verification ---- */

#define REVO_STOP_UNREAD 10

struct revo_stop_passes {
    int tries;  /* passes where the main/first thread reported SSTOP */
    int unread; /* of those, passes where per-thread status could not be read */
    int last;   /* 1=all SSTOP, 2=all SSTOP/SSLEEP, 0=any running, -1=unreadable */
    int first;  /* 1 if last pass saw the first thread stopped */
};

static inline void revo_stop_pass(struct revo_stop_passes *p, int first_stopped, int threads_state) {
    p->first = first_stopped ? 1 : 0;
    p->last = first_stopped ? threads_state : 0;
    if (first_stopped) {
        p->tries++;
        if (threads_state == -1)
            p->unread++;
    }
}

static inline int revo_stop_unreadable(const struct revo_stop_passes *p) {
    return p->last == -1 && p->unread == p->tries && p->tries >= REVO_STOP_UNREAD;
}

/* Immediate hold while polling: stop waiting as soon as every thread is confirmed SSTOP. */
static inline int revo_stop_held_now(const struct revo_stop_passes *p) {
    return p->first && p->last == 1;
}

/* Final hold verdict when the poll loop ends (either all SSTOP, all SSTOP/SSLEEP, or
 * the kernel persistently refuses per-thread inspection after REVO_STOP_UNREAD passes). */
static inline int revo_stop_held_final(const struct revo_stop_passes *p) {
    return p->first && (p->last == 1 || p->last == 2 || revo_stop_unreadable(p));
}

/* ---- 3. 300-frame startup health & early crash fuse ---- */

#define REVO_HEALTHY_FRAMES 300L

static inline int revo_launch_healthy(long real_flips) {
    return real_flips >= REVO_HEALTHY_FRAMES;
}

static inline int revo_launch_unhealthy(int launch_wrote, int module_loaded, int healthy) {
    return (launch_wrote && !module_loaded) || (module_loaded && !healthy);
}

/* ---- 4. Safe Start crash-loop auto-recovery (RevoFX V3.2) ----
 * Writes an fsync'd boot marker before arming. If the marker is still present on the next
 * launch, the previous session crashed before surviving 300 frames / 90 s: enter Safe Mode
 * (keeps the native REVO-FX Settings tab accessible so the user can adjust or reset without
 * manual FTP rescue, while skipping risky visual/upscaler overrides). Clean close clears both. */
#define REVO_SAFE_MARKER_PATH "/data/viceFx/revo-boot-active"
#define REVO_SAFE_MODE_PATH   "/data/viceFx/revo-safe-mode"
#define REVO_SAFE_SURVIVE_S   90u

static inline int revo_guard_touch_sync(const char *path) {
    if (!path || path[0] == '\0')
        return -1;
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return -1;
    const char mark = '1';
    const ssize_t wn = write(fd, &mark, 1u);
    const int sc = fsync(fd);
    const int cc = close(fd);
    return (wn == 1 && sc == 0 && cc == 0) ? 0 : -1;
}

static inline int revo_guard_exists(const char *path) {
    struct stat st;
    return (path && path[0] != '\0' && stat(path, &st) == 0) ? 1 : 0;
}

/* Returns 1 if entering Safe Mode (previous launch crashed early), 0 for normal boot. */
static inline int revo_safe_boot_begin(const char *marker_path, const char *safe_mode_path) {
    if (revo_guard_exists(marker_path)) {
        (void)unlink(marker_path);
        (void)revo_guard_touch_sync(safe_mode_path);
        return 1;
    }
    (void)unlink(safe_mode_path);
    (void)revo_guard_touch_sync(marker_path);
    return 0;
}

/* Split Safe Start helpers (V3.2 audit fix):
 *  - revo_safe_boot_check_prev(): inspect previous session's marker ONLY; never writes a new
 *    marker while waiting for the ELF loader or game launch (prevents false Safe Mode on retries
 *    or PS5 reboots without launching GTA VI).
 *  - revo_safe_boot_mark_started(): write marker ONLY after find_game() > 0 actually starts
 *    and NOT while already running in Safe Mode. */
static inline int revo_safe_boot_check_prev(const char *marker_path, const char *safe_mode_path) {
    if (revo_guard_exists(marker_path)) {
        (void)unlink(marker_path);
        (void)revo_guard_touch_sync(safe_mode_path);
        return 1;
    }
    (void)unlink(safe_mode_path);
    return 0;
}

static inline int revo_safe_boot_mark_started(const char *marker_path, int safe_mode) {
    if (safe_mode)
        return 0;
    return revo_guard_touch_sync(marker_path);
}

static inline int revo_safe_boot_healthy(long real_flips, uint64_t elapsed_s) {
    return (real_flips >= REVO_HEALTHY_FRAMES || elapsed_s >= (uint64_t)REVO_SAFE_SURVIVE_S) ? 1 : 0;
}

static inline void revo_safe_boot_clear(const char *marker_path, const char *safe_mode_path) {
    if (marker_path && marker_path[0] != '\0')
        (void)unlink(marker_path);
    if (safe_mode_path && safe_mode_path[0] != '\0')
        (void)unlink(safe_mode_path);
}

/* ---- 5. Patch-site conflict guard (RevoFX V3.2) ---- */
enum {
    REVO_PATCH_MATCH_ORIG = 0,
    REVO_PATCH_ALREADY = 1,
    REVO_PATCH_CONFLICT = 2
};

enum {
    REVO_PATCH_PLAN_APPLY = 0,
    REVO_PATCH_PLAN_ALREADY = 1,
    REVO_PATCH_PLAN_CONFLICT_SKIP = -1
};

static inline int revo_patch_classify_site(const uint8_t *cur,
                                           const uint8_t *orig,
                                           const uint8_t *want,
                                           size_t len,
                                           int alt_match) {
    if (!cur || !orig || !want || len == 0u)
        return REVO_PATCH_CONFLICT;
    if (alt_match || memcmp(cur, want, len) == 0)
        return REVO_PATCH_ALREADY;
    if (memcmp(cur, orig, len) == 0)
        return REVO_PATCH_MATCH_ORIG;
    return REVO_PATCH_CONFLICT;
}

static inline int revo_patch_plan_verdict(uint32_t nlines,
                                          uint32_t n_orig,
                                          uint32_t n_already,
                                          uint32_t n_conflict) {
    if (nlines == 0u || n_conflict > 0u || (n_orig + n_already) != nlines)
        return REVO_PATCH_PLAN_CONFLICT_SKIP;
    if (n_already == nlines)
        return REVO_PATCH_PLAN_ALREADY;
    return REVO_PATCH_PLAN_APPLY;
}

#ifdef __cplusplus
}
#endif

#endif /* REVO_GUARD_H */
