/* revo_cache.h - RevoFX V2.3 native ps5vk BLAKE3 disk shader cache, warm arena & dbg-dump filter.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure C11 / C++20 header (zero PS5-specific deps; ASan/UBSan host-tested in revofx_test.cpp).
 * Activates libps5vk.ps5.a's built-in persistent BLAKE3 compiler cache by pointing
 * PS5VK_SHADER_CACHE_DIR to writable /data/viceFx/ps5-shader-cache (instead of read-only
 * /app0/ps5vk-shader-cache), skips 48 MiB compile-arena pre-allocation on warm boot (keeping a
 * 2 MiB base block so TLSF rescue + 16 MiB on-demand extensions remain armed), and suppresses
 * synchronous driver debug/ISA dumps unless /data/viceFx/ps5-fg-vkdbg is enabled.
 */
#pragma once

#include <dirent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define REVO_SHADER_CACHE_DIR      "/data/viceFx/ps5-shader-cache"
#define REVO_SHADER_CACHE_LOG      "/data/viceFx/ps5-framegen-logs/ps5-revo-cache.txt"
#define REVO_SHADER_CACHE_OFF      "/data/viceFx/ps5-fg-nocache"
#define REVO_VKDBG_FLAG            "/data/viceFx/ps5-fg-vkdbg"
#define REVO_CACHE_MANIFEST_NAME   "revo-cache-manifest.txt"
#define REVO_CACHE_BUILD_TAG       "revofx-v3.2-rcas-clean-1"
#define REVO_CACHE_WARM_FILES      14u
#define REVO_CACHE_COLD_ARENA_BYTES (48u * 1024u * 1024u)
#define REVO_CACHE_WARM_ARENA_BYTES (2u * 1024u * 1024u)
#define REVO_CACHE_HIT_MS          15u
#define REVO_TICK_BURST_BUDGET_MS  12u
#define REVO_TICK_BURST_MAX_STEPS  20u

struct revo_cache_stats
{
    uint32_t files;
    uint64_t bytes;
    int warm;
};

static inline int revo_cache_is_hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Matches libps5vk's 64-hex-char BLAKE3 digest + ".bin" (exactly 68 bytes). */
static inline int revo_cache_is_bin_name(const char *name)
{
    if (!name || name[0] == '\0')
        return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    const size_t n = strlen(name);
    if (n != 68u)
        return 0;
    for (size_t i = 0; i < 64u; i++)
    {
        if (!revo_cache_is_hex(name[i]))
            return 0;
    }
    return strcmp(name + 64u, ".bin") == 0;
}

/* Matches either "<64-hex>.bin" or ps5vk_shader_cache.c's temp file "<64-hex>.bin.<pid>.tmp". */
static inline int revo_cache_is_clearable_name(const char *name)
{
    if (revo_cache_is_bin_name(name))
        return 1;
    if (!name || strchr(name, '/') != NULL || strstr(name, "..") != NULL)
        return 0;
    const size_t n = strlen(name);
    if (n < 74u) /* 64 hex + ".bin." (5) + >=1 char + ".tmp" (4) */
        return 0;
    for (size_t i = 0; i < 64u; i++)
    {
        if (!revo_cache_is_hex(name[i]))
            return 0;
    }
    if (strncmp(name + 64u, ".bin.", 5u) != 0)
        return 0;
    return strcmp(name + n - 4u, ".tmp") == 0;
}

static inline int revo_cache_scan_dir(const char *dir, struct revo_cache_stats *out)
{
    if (!out)
        return -1;
    out->files = 0u;
    out->bytes = 0u;
    out->warm = 0;
    if (!dir || dir[0] == '\0')
        return -1;
    DIR *dp = opendir(dir);
    if (!dp)
        return 0;
    struct dirent *ent;
    char path[512];
    while ((ent = readdir(dp)) != NULL)
    {
        if (!revo_cache_is_bin_name(ent->d_name))
            continue;
        const int n = snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(path))
            continue;
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0)
        {
            out->files++;
            out->bytes += (uint64_t)st.st_size;
        }
    }
    closedir(dp);
    out->warm = (out->files >= REVO_CACHE_WARM_FILES) ? 1 : 0;
    return 0;
}

static inline int revo_cache_clear_dir(const char *dir, uint32_t *removed_out)
{
    if (removed_out)
        *removed_out = 0u;
    if (!dir || dir[0] == '\0')
        return -1;
    DIR *dp = opendir(dir);
    if (!dp)
        return 0;
    uint32_t removed = 0u;
    struct dirent *ent;
    char path[512];
    while ((ent = readdir(dp)) != NULL)
    {
        if (!revo_cache_is_clearable_name(ent->d_name))
            continue;
        const int n = snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(path))
            continue;
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && unlink(path) == 0)
            removed++;
    }
    closedir(dp);
    if (removed_out)
        *removed_out = removed;
    return 0;
}

static inline size_t revo_cache_arena_bytes(uint32_t cached_files, int cache_enabled)
{
    return (cache_enabled && cached_files >= REVO_CACHE_WARM_FILES)
               ? (size_t)REVO_CACHE_WARM_ARENA_BYTES
               : (size_t)REVO_CACHE_COLD_ARENA_BYTES;
}

static inline int revo_vk_is_suppressed_dbg_path(const char *path, int vkdbg_on)
{
    if (vkdbg_on || !path)
        return 0;
    return (strcmp(path, "/data/ps5-lsfg-dbg.txt") == 0 ||
            strcmp(path, "/data/ps5-isa.txt") == 0 ||
            strcmp(path, "/data/ps5-isa-all.txt") == 0) ? 1 : 0;
}

static inline int revo_cache_burst_continue(uint64_t step_ms, uint64_t total_ms, uint32_t steps_done)
{
    return (step_ms <= (uint64_t)REVO_CACHE_HIT_MS &&
            total_ms < (uint64_t)REVO_TICK_BURST_BUDGET_MS &&
            steps_done < REVO_TICK_BURST_MAX_STEPS) ? 1 : 0;
}

static inline int revo_cache_validate_manifest(const char *dir, const char *expected_tag, uint32_t *purged_out)
{
    if (purged_out)
        *purged_out = 0u;
    if (!dir || dir[0] == '\0' || !expected_tag || expected_tag[0] == '\0')
        return -1;
    char mpath[512];
    const int mn = snprintf(mpath, sizeof(mpath), "%s/%s", dir, REVO_CACHE_MANIFEST_NAME);
    if (mn <= 0 || (size_t)mn >= sizeof(mpath))
        return -1;
    FILE *f = fopen(mpath, "rb");
    if (f)
    {
        char got[128];
        size_t rn = fread(got, 1u, sizeof(got) - 1u, f);
        fclose(f);
        got[rn] = '\0';
        while (rn > 0u && (got[rn - 1u] == '\n' || got[rn - 1u] == '\r'))
            got[--rn] = '\0';
        if (strcmp(got, expected_tag) == 0)
            return 1; /* manifest matches: warm cache is valid */
    }
    /* Missing or stale manifest: purge old shader cache binaries so shader upgrades never load stale ISA. */
    (void)revo_cache_clear_dir(dir, purged_out);
    char tpath[520];
    const int tn = snprintf(tpath, sizeof(tpath), "%s.tmp", mpath);
    if (tn <= 0 || (size_t)tn >= sizeof(tpath))
        return 0;
    FILE *wf = fopen(tpath, "wb");
    if (wf)
    {
        const size_t tlen = strlen(expected_tag);
        (void)fwrite(expected_tag, 1u, tlen, wf);
        (void)fwrite("\n", 1u, 1u, wf);
        (void)fflush(wf);
        const int fd = fileno(wf);
        if (fd >= 0)
            (void)fsync(fd);
        (void)fclose(wf);
        if (rename(tpath, mpath) != 0)
            (void)unlink(tpath);
    }
    return 0;
}

static inline size_t revo_cache_format_summary(char *buf, size_t cap, int enabled, int warm,
                                               uint32_t files, uint64_t bytes, uint32_t arena_mib,
                                               uint32_t hits, uint32_t misses, uint64_t build_ms)
{
    if (!buf || cap == 0u)
        return 0u;
    const char *state = !enabled ? "OFF" : (warm ? "WARM" : "COLD");
    const int n = snprintf(buf, cap,
                           "revo_cache: %s files=%u size=%lluKiB arena=%uMiB hits=%u misses=%u build=%llums\n",
                           state,
                           (unsigned)files,
                           (unsigned long long)(bytes >> 10),
                           (unsigned)arena_mib,
                           (unsigned)hits,
                           (unsigned)misses,
                           (unsigned long long)build_ms);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}
