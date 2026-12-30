/* revo_guard.h - exit write fence, multi-thread stop hold, and 300-frame health fuse.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from Swordpdf/ps5-fgng (loader/fence.h, loader/hold.h, loader/life.c; GPL-3.0-or-later).
 * Pure C/C++ with zero syscalls: tested directly on the host in native/one/tests/revofx_test.cpp.
 */
#ifndef REVO_GUARD_H
#define REVO_GUARD_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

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

#ifdef __cplusplus
}
#endif

#endif /* REVO_GUARD_H */
