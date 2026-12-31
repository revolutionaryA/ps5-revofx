/* revo_rest.h - RevoFX V2.2 Rest-Mode warning monitor & safe GPU drain state machine.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Adapted from HSgod/Prism5 (src/core/rest_mode.c; GPL-3.0-or-later) and
 * Lilpez & melon0918 (LPZ-Framegen v1.3.5/1.3.6 power_state.h; GPL-3.0).
 *
 * Monitors PS5 system event flags SceSystemStateMgrInfo & SceSystemStateMgrStatus:
 *  - Detects early suspend bits (~130 ms before game freeze) so FSR4 injection pauses
 *    and vkDeviceWaitIdle() drains pending GPU work cleanly before Rest Mode.
 *  - Fail-open: if flags are missing/unreadable on a firmware, stays in UNSUPPORTED
 *    and keeps rendering normally.
 *  - Dual false-alarm guards:
 *      Lock 1: before seeing normal state (info == 1000 && !(status & mask)) at least once,
 *              8 consecutive non-normal reads disable monitoring.
 *      Lock 2: if suspend warning persists >= 3000 ms without freeze, records offending
 *              status bits in ignored_bits (or disables if info != 1000) and resumes.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum
{
    REVO_REST_UNSUPPORTED = 0,
    REVO_REST_RUNNING = 1,
    REVO_REST_SUSPENDING = 2,
    REVO_REST_SUSPENDED = 3,
    REVO_REST_RESUMING = 4
};

#define REVO_REST_EVENT_MASK      (0x200000ull | 0x80000ull | 0x40000ull | 0x400ull | 0x200ull | 0x100ull)
#define REVO_REST_BAD_INIT_LIMIT  8u
#define REVO_REST_FALSE_ALARM_MS  3000ull
#define REVO_REST_EBUSY           0x80020010u

struct revo_rest_ops
{
    void *ctx;
    int (*open_flag)(void *ctx, intptr_t *ef_out, const char *name);
    int (*poll_flag)(void *ctx, intptr_t ef, uint64_t bits, unsigned mode, uint64_t *res);
    int (*close_flag)(void *ctx, intptr_t ef);
};

struct revo_rest_mon
{
    intptr_t ef[2];
    uint8_t open_mask;
    uint32_t state;
    uint8_t seen_ok;
    uint8_t disabled_weird;
    uint32_t bad_init_count;
    uint32_t pause_count;
    uint64_t suspend_warn_ms;
    uint64_t ignored_bits;
    uint64_t last_info;
    uint64_t last_status;
    struct revo_rest_ops ops;
};

#ifndef REVO_HOST_TEST
extern "C" int sceKernelOpenEventFlag(intptr_t *ef, const char *name) __attribute__((weak));
extern "C" int sceKernelPollEventFlag(intptr_t ef, uint64_t bits, unsigned mode, uint64_t *res) __attribute__((weak));
extern "C" int sceKernelCloseEventFlag(intptr_t ef) __attribute__((weak));
#endif

static inline int revo_rest_default_open(void *ctx, intptr_t *ef_out, const char *name)
{
    (void)ctx;
#ifndef REVO_HOST_TEST
    if (sceKernelOpenEventFlag && ef_out && name)
        return sceKernelOpenEventFlag(ef_out, name);
#else
    (void)ef_out;
    (void)name;
#endif
    return -1;
}

static inline int revo_rest_default_poll(void *ctx, intptr_t ef, uint64_t bits, unsigned mode, uint64_t *res)
{
    (void)ctx;
#ifndef REVO_HOST_TEST
    if (sceKernelPollEventFlag && res)
        return sceKernelPollEventFlag(ef, bits, mode, res);
#else
    (void)ef;
    (void)bits;
    (void)mode;
    if (res)
        *res = 0u;
#endif
    return -1;
}

static inline int revo_rest_default_close(void *ctx, intptr_t ef)
{
    (void)ctx;
#ifndef REVO_HOST_TEST
    if (sceKernelCloseEventFlag && ef != 0)
        return sceKernelCloseEventFlag(ef);
#else
    (void)ef;
#endif
    return 0;
}

static inline void revo_rest_init(struct revo_rest_mon *mon, const struct revo_rest_ops *ops)
{
    static const char *const k_names[2] = {"SceSystemStateMgrInfo", "SceSystemStateMgrStatus"};
    if (!mon)
        return;
    memset(mon, 0, sizeof(*mon));
    if (ops)
        mon->ops = *ops;
    if (!mon->ops.open_flag)
        mon->ops.open_flag = revo_rest_default_open;
    if (!mon->ops.poll_flag)
        mon->ops.poll_flag = revo_rest_default_poll;
    if (!mon->ops.close_flag)
        mon->ops.close_flag = revo_rest_default_close;
    for (int i = 0; i < 2; i++)
    {
        intptr_t ef = 0;
        if (mon->ops.open_flag(mon->ops.ctx, &ef, k_names[i]) == 0)
        {
            mon->ef[i] = ef;
            mon->open_mask |= (uint8_t)(1u << i);
        }
    }
    mon->state = (mon->open_mask == 3u) ? REVO_REST_RUNNING : REVO_REST_UNSUPPORTED;
}

static inline void revo_rest_close(struct revo_rest_mon *mon)
{
    if (!mon)
        return;
    for (int i = 0; i < 2; i++)
    {
        if ((mon->open_mask & (1u << i)) != 0u && mon->ops.close_flag)
        {
            (void)mon->ops.close_flag(mon->ops.ctx, mon->ef[i]);
            mon->ef[i] = 0;
        }
    }
    mon->open_mask = 0u;
}

static inline uint32_t revo_rest_poll(struct revo_rest_mon *mon, uint64_t now_ms)
{
    if (!mon)
        return REVO_REST_UNSUPPORTED;
    if (mon->open_mask != 3u || mon->disabled_weird)
    {
        mon->state = (mon->state == REVO_REST_SUSPENDED) ? REVO_REST_RESUMING : REVO_REST_UNSUPPORTED;
        return mon->state;
    }
    uint64_t v[2] = {0u, 0u};
    for (int i = 0; i < 2; i++)
    {
        uint64_t tmp = 0u;
        const int rc = mon->ops.poll_flag(mon->ops.ctx, mon->ef[i], UINT64_MAX, 2u, &tmp);
        if (rc != 0 && !(i == 1 && (uint32_t)rc == REVO_REST_EBUSY))
            return mon->state; /* transient read error: fail open */
        v[i] = (rc == 0) ? tmp : 0u;
    }
    mon->last_info = v[0];
    mon->last_status = v[1];

    const uint64_t offending = v[1] & REVO_REST_EVENT_MASK & ~mon->ignored_bits;
    const bool info_ok = ((uint16_t)v[0] == 1000u);
    if (info_ok && offending == 0u)
    {
        mon->seen_ok = 1u;
        if (mon->state == REVO_REST_SUSPENDING || mon->state == REVO_REST_SUSPENDED)
            mon->state = REVO_REST_RESUMING;
        else
            mon->state = REVO_REST_RUNNING;
        return mon->state;
    }
    if (!mon->seen_ok)
    {
        /* Lock 1: unfamiliar baseline before ever seeing normal state. */
        if (++mon->bad_init_count >= REVO_REST_BAD_INIT_LIMIT)
        {
            mon->disabled_weird = 1u;
            mon->state = REVO_REST_UNSUPPORTED;
        }
        return mon->state;
    }
    if (mon->state == REVO_REST_RUNNING || mon->state == REVO_REST_RESUMING)
    {
        mon->state = REVO_REST_SUSPENDING;
        mon->suspend_warn_ms = now_ms;
        mon->pause_count++;
        return mon->state;
    }
    /* Lock 2: persistent warning with no freeze -> ignore spurious bits and resume. */
    if (mon->state == REVO_REST_SUSPENDING && now_ms >= mon->suspend_warn_ms &&
        (now_ms - mon->suspend_warn_ms) >= REVO_REST_FALSE_ALARM_MS)
    {
        if (!info_ok)
        {
            mon->disabled_weird = 1u;
            mon->state = REVO_REST_UNSUPPORTED;
        }
        else if (offending != 0u)
        {
            mon->ignored_bits |= offending;
            mon->state = REVO_REST_RUNNING;
        }
        else
        {
            mon->state = REVO_REST_RUNNING;
        }
    }
    return mon->state;
}

#ifndef REVO_HOST_TEST
static struct revo_rest_mon g_revo_rest = {};
static bool g_revo_rest_inited = false;
static volatile bool g_revo_rest_paused = false;

static inline void revo_rest_init_runtime(void)
{
    if (g_revo_rest_inited)
        return;
    g_revo_rest_inited = true;
    revo_rest_init(&g_revo_rest, nullptr);
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
         "rest: monitor %s (open_mask=%u)\n",
         g_revo_rest.state == REVO_REST_RUNNING ? "active" : "unsupported (fail-open)",
         (unsigned)g_revo_rest.open_mask);
}

static inline int revo_rest_worker_poll(uint64_t now_ms, VkDevice dev)
{
    if (!g_revo_rest_inited)
        revo_rest_init_runtime();
    const uint32_t prev = g_revo_rest.state;
    const uint32_t cur = revo_rest_poll(&g_revo_rest, now_ms);
    if (cur == REVO_REST_SUSPENDING && !__atomic_load_n(&g_revo_rest_paused, __ATOMIC_RELAXED))
    {
        __atomic_store_n(&g_revo_rest_paused, true, __ATOMIC_RELEASE);
        if (dev != VK_NULL_HANDLE)
            (void)vkDeviceWaitIdle(dev);
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "rest: suspend warning detected (info=%llu status=%#llx) - GPU drained, FSR4 paused\n",
             (unsigned long long)g_revo_rest.last_info, (unsigned long long)g_revo_rest.last_status);
        return 0;
    }
    else if ((cur == REVO_REST_RUNNING || cur == REVO_REST_RESUMING || cur == REVO_REST_UNSUPPORTED) &&
             __atomic_load_n(&g_revo_rest_paused, __ATOMIC_RELAXED))
    {
        __atomic_store_n(&g_revo_rest_paused, false, __ATOMIC_RELEASE);
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "rest: resumed (%u -> %u) - FSR4 active\n", (unsigned)prev, (unsigned)cur);
        return 1;
    }
    return 0;
}
#endif
