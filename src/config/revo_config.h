/* revo_config.h - RevoFX V3.1 unified versioned configuration & status snapshot service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Pure C11 / C++20 header (zero PS5-specific deps; ASan/UBSan host-tested in revofx_test.cpp).
 * Canonical location: src/config/revo_config.h.
 * Replaces fragmented flag directories and legacy settings.txt with a single schema-versioned
 * key=value file (/data/viceFx/revofx.cfg) persisted atomically via tmp + fsync + rename with
 * monotonic revision merging so native Settings UI and Phone WebUI never clobber newer edits.
 */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define REVO_CFG_SCHEMA_VERSION 3u
#define REVO_CFG_PATH           "/data/viceFx/revofx.cfg"
#define REVO_CFG_STATUS_PATH    "/data/viceFx/ps5-framegen-logs/revofx-status.json"
#define REVO_CFG_NITEMS         17
#define REVO_UPS_DEBOUNCE_MS    500u

/* 01. Upscaling */
enum
{
    REVO_UPS_AUTO = 0,
    REVO_UPS_FSR4_FULL = 1,
    REVO_UPS_FSR4_SOLIZ = 2,
    REVO_UPS_GAME_TAA = 3,
    REVO_UPS_OFF = 4,
    REVO_UPS_COUNT = 5
};

/* 03. Sharpness */
enum
{
    REVO_SHARP_OFF = 0,
    REVO_SHARP_LOW = 1,
    REVO_SHARP_MED = 2,
    REVO_SHARP_HIGH = 3,
    REVO_SHARP_COUNT = 4
};

/* 05. Refresh Rate Mode */
enum
{
    REVO_REF_AUTO = 0,
    REVO_REF_FORCE_60HZ = 1,
    REVO_REF_FIXED_30 = 2,
    REVO_REF_COUNT = 3
};

/* 14. Performance Overlay (single enum: eliminates bottom-vs-GAME_FPS collision) */
enum
{
    REVO_POVL_OFF = 0,
    REVO_POVL_TOP = 1,
    REVO_POVL_BOTTOM = 2,
    REVO_POVL_GAME_FPS = 3,
    REVO_POVL_COUNT = 4
};

/* 16. Language */
enum
{
    REVO_LANG_FOLLOW = 0,
    REVO_LANG_ZH_HANS = 1,
    REVO_LANG_EN = 2,
    REVO_LANG_COUNT = 3
};

/* Canonical 0..16 item indices matching the 17-item native REVO-FX Settings tab */
enum
{
    RCFG_UPSCALING = 0,
    RCFG_TEXTURE_DETAIL,
    RCFG_SHARPNESS,
    RCFG_PREFER_HFR,
    RCFG_REFRESH_MODE,
    RCFG_ANTILAG,
    RCFG_FOV,
    RCFG_VIGNETTE,
    RCFG_CA,
    RCFG_FILM_GRAIN,
    RCFG_MOTION_BLUR,
    RCFG_DYNAMIC_WEATHER,
    RCFG_SKIP_INTRO,
    RCFG_PERF_OVERLAY,
    RCFG_LOADING_INDICATOR,
    RCFG_LANGUAGE,
    RCFG_RESTORE_DEFAULTS
};

struct revo_config
{
    uint32_t schema_version;
    uint64_t revision;
    /* Section 1: Quality & Display */
    int upscaling;            /* REVO_UPS_* */
    int texture_detail;       /* 0=OFF, 1=AUTO */
    int sharpness;            /* REVO_SHARP_* */
    int prefer_hfr;           /* 0=OFF (4K60), 1=ON (1440p120 on conflict) */
    int refresh_mode;         /* REVO_REF_* */
    int antilag;              /* 0=OFF, 1=ON */
    /* Section 2: Camera & Visuals */
    int fov_idx;              /* 0..7 (70%..140%, default 3 = 100%) */
    int vignette;             /* 0=OFF, 1=GAME */
    int chromatic_aberration; /* 0=OFF, 1=GAME */
    int film_grain;           /* 0=OFF, 1=GAME */
    int motion_blur;          /* 0=OFF, 1=ON */
    int dynamic_weather;      /* 0=OFF, 1=ON */
    /* Section 3: Interface & System */
    int skip_intro;           /* 0=OFF, 1=ON */
    int perf_overlay;         /* REVO_POVL_* */
    int loading_indicator;    /* 0=OFF, 1=ON */
    int language;             /* REVO_LANG_* */
};

static inline int revo_cfg_clamp_i(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int revo_cfg_fov_pct(int idx)
{
    return 70 + revo_cfg_clamp_i(idx, 0, 7) * 10;
}

static inline void revo_cfg_defaults(struct revo_config *c)
{
    if (!c)
        return;
    memset(c, 0, sizeof(*c));
    c->schema_version = REVO_CFG_SCHEMA_VERSION;
    c->revision = 1u;
    c->upscaling = REVO_UPS_AUTO;
    c->texture_detail = 1;       /* AUTO */
    c->sharpness = REVO_SHARP_OFF;
    c->prefer_hfr = 0;           /* OFF (prefer 4K60 on conflict) */
    c->refresh_mode = REVO_REF_AUTO;
    c->antilag = 0;              /* OFF */
    c->fov_idx = 3;              /* 100% */
    c->vignette = 0;             /* OFF */
    c->chromatic_aberration = 0; /* OFF */
    c->film_grain = 0;           /* OFF */
    c->motion_blur = 1;          /* ON */
    c->dynamic_weather = 1;      /* ON */
    c->skip_intro = 0;           /* OFF */
    c->perf_overlay = REVO_POVL_OFF;
    c->loading_indicator = 1;    /* ON */
    c->language = REVO_LANG_FOLLOW;
}

static inline void revo_cfg_validate(struct revo_config *c)
{
    if (!c)
        return;
    c->schema_version = REVO_CFG_SCHEMA_VERSION;
    c->upscaling = revo_cfg_clamp_i(c->upscaling, 0, REVO_UPS_COUNT - 1);
    c->texture_detail = c->texture_detail ? 1 : 0;
    c->sharpness = revo_cfg_clamp_i(c->sharpness, 0, REVO_SHARP_COUNT - 1);
    c->prefer_hfr = c->prefer_hfr ? 1 : 0;
    c->refresh_mode = revo_cfg_clamp_i(c->refresh_mode, 0, REVO_REF_COUNT - 1);
    c->antilag = c->antilag ? 1 : 0;
    c->fov_idx = revo_cfg_clamp_i(c->fov_idx, 0, 7);
    c->vignette = c->vignette ? 1 : 0;
    c->chromatic_aberration = c->chromatic_aberration ? 1 : 0;
    c->film_grain = c->film_grain ? 1 : 0;
    c->motion_blur = c->motion_blur ? 1 : 0;
    c->dynamic_weather = c->dynamic_weather ? 1 : 0;
    c->skip_intro = c->skip_intro ? 1 : 0;
    c->perf_overlay = revo_cfg_clamp_i(c->perf_overlay, 0, REVO_POVL_COUNT - 1);
    c->loading_indicator = c->loading_indicator ? 1 : 0;
    c->language = revo_cfg_clamp_i(c->language, 0, REVO_LANG_COUNT - 1);
}

static inline void revo_cfg_reset_defaults(struct revo_config *c)
{
    if (!c)
        return;
    const uint64_t next_rev = c->revision + 1u;
    revo_cfg_defaults(c);
    c->revision = next_rev;
}

static inline int revo_cfg_get_item(const struct revo_config *c, int id)
{
    if (!c)
        return 0;
    switch (id)
    {
    case RCFG_UPSCALING:         return c->upscaling;
    case RCFG_TEXTURE_DETAIL:    return c->texture_detail;
    case RCFG_SHARPNESS:         return c->sharpness;
    case RCFG_PREFER_HFR:        return c->prefer_hfr;
    case RCFG_REFRESH_MODE:      return c->refresh_mode;
    case RCFG_ANTILAG:           return c->antilag;
    case RCFG_FOV:               return c->fov_idx;
    case RCFG_VIGNETTE:          return c->vignette;
    case RCFG_CA:                return c->chromatic_aberration;
    case RCFG_FILM_GRAIN:        return c->film_grain;
    case RCFG_MOTION_BLUR:       return c->motion_blur;
    case RCFG_DYNAMIC_WEATHER:   return c->dynamic_weather;
    case RCFG_SKIP_INTRO:        return c->skip_intro;
    case RCFG_PERF_OVERLAY:      return c->perf_overlay;
    case RCFG_LOADING_INDICATOR: return c->loading_indicator;
    case RCFG_LANGUAGE:          return c->language;
    default:                     return 0;
    }
}

static inline int revo_cfg_set_item(struct revo_config *c, int id, int val)
{
    if (!c)
        return -1;
    int *dst = NULL;
    int lo = 0, hi = 1;
    switch (id)
    {
    case RCFG_UPSCALING:         dst = &c->upscaling; hi = REVO_UPS_COUNT - 1; break;
    case RCFG_TEXTURE_DETAIL:    dst = &c->texture_detail; break;
    case RCFG_SHARPNESS:         dst = &c->sharpness; hi = REVO_SHARP_COUNT - 1; break;
    case RCFG_PREFER_HFR:        dst = &c->prefer_hfr; break;
    case RCFG_REFRESH_MODE:      dst = &c->refresh_mode; hi = REVO_REF_COUNT - 1; break;
    case RCFG_ANTILAG:           dst = &c->antilag; break;
    case RCFG_FOV:               dst = &c->fov_idx; hi = 7; break;
    case RCFG_VIGNETTE:          dst = &c->vignette; break;
    case RCFG_CA:                dst = &c->chromatic_aberration; break;
    case RCFG_FILM_GRAIN:        dst = &c->film_grain; break;
    case RCFG_MOTION_BLUR:       dst = &c->motion_blur; break;
    case RCFG_DYNAMIC_WEATHER:   dst = &c->dynamic_weather; break;
    case RCFG_SKIP_INTRO:        dst = &c->skip_intro; break;
    case RCFG_PERF_OVERLAY:      dst = &c->perf_overlay; hi = REVO_POVL_COUNT - 1; break;
    case RCFG_LOADING_INDICATOR: dst = &c->loading_indicator; break;
    case RCFG_LANGUAGE:          dst = &c->language; hi = REVO_LANG_COUNT - 1; break;
    default:                     return -1;
    }
    if (val < lo || val > hi)
        return -1;
    if (*dst == val)
        return 0;
    *dst = val;
    c->revision++;
    return 1;
}

static inline int revo_cfg_key_to_id(const char *key)
{
    if (!key)
        return -1;
    if (strcmp(key, "upscaling") == 0)            return RCFG_UPSCALING;
    if (strcmp(key, "texture_detail") == 0)       return RCFG_TEXTURE_DETAIL;
    if (strcmp(key, "sharpness") == 0)            return RCFG_SHARPNESS;
    if (strcmp(key, "prefer_hfr") == 0)           return RCFG_PREFER_HFR;
    if (strcmp(key, "refresh_mode") == 0)         return RCFG_REFRESH_MODE;
    if (strcmp(key, "antilag") == 0)              return RCFG_ANTILAG;
    if (strcmp(key, "fov") == 0)                  return RCFG_FOV;
    if (strcmp(key, "vignette") == 0)             return RCFG_VIGNETTE;
    if (strcmp(key, "chromatic_aberration") == 0) return RCFG_CA;
    if (strcmp(key, "film_grain") == 0)           return RCFG_FILM_GRAIN;
    if (strcmp(key, "motion_blur") == 0)          return RCFG_MOTION_BLUR;
    if (strcmp(key, "dynamic_weather") == 0)      return RCFG_DYNAMIC_WEATHER;
    if (strcmp(key, "skip_intro") == 0)           return RCFG_SKIP_INTRO;
    if (strcmp(key, "perf_overlay") == 0)         return RCFG_PERF_OVERLAY;
    if (strcmp(key, "loading_indicator") == 0)    return RCFG_LOADING_INDICATOR;
    if (strcmp(key, "language") == 0)             return RCFG_LANGUAGE;
    return -1;
}

static inline const char *revo_cfg_id_to_key(int id)
{
    switch (id)
    {
    case RCFG_UPSCALING:         return "upscaling";
    case RCFG_TEXTURE_DETAIL:    return "texture_detail";
    case RCFG_SHARPNESS:         return "sharpness";
    case RCFG_PREFER_HFR:        return "prefer_hfr";
    case RCFG_REFRESH_MODE:      return "refresh_mode";
    case RCFG_ANTILAG:           return "antilag";
    case RCFG_FOV:               return "fov";
    case RCFG_VIGNETTE:          return "vignette";
    case RCFG_CA:                return "chromatic_aberration";
    case RCFG_FILM_GRAIN:        return "film_grain";
    case RCFG_MOTION_BLUR:       return "motion_blur";
    case RCFG_DYNAMIC_WEATHER:   return "dynamic_weather";
    case RCFG_SKIP_INTRO:        return "skip_intro";
    case RCFG_PERF_OVERLAY:      return "perf_overlay";
    case RCFG_LOADING_INDICATOR: return "loading_indicator";
    case RCFG_LANGUAGE:          return "language";
    default:                     return NULL;
    }
}

static inline int revo_cfg_set_by_key(struct revo_config *c, const char *key, int val)
{
    const int id = revo_cfg_key_to_id(key);
    return id >= 0 ? revo_cfg_set_item(c, id, val) : -1;
}

static inline int revo_cfg_merge_newer(struct revo_config *dst, const struct revo_config *disk)
{
    if (!dst || !disk)
        return 0;
    if (disk->revision > dst->revision)
    {
        *dst = *disk;
        revo_cfg_validate(dst);
        return 1;
    }
    return 0;
}

static inline size_t revo_cfg_format(const struct revo_config *c, char *buf, size_t cap)
{
    if (!c || !buf || cap == 0u)
        return 0u;
    const int n = snprintf(buf, cap,
                           "schema_version=%u\n"
                           "revision=%llu\n"
                           "upscaling=%d\n"
                           "texture_detail=%d\n"
                           "sharpness=%d\n"
                           "prefer_hfr=%d\n"
                           "refresh_mode=%d\n"
                           "antilag=%d\n"
                           "fov=%d\n"
                           "vignette=%d\n"
                           "chromatic_aberration=%d\n"
                           "film_grain=%d\n"
                           "motion_blur=%d\n"
                           "dynamic_weather=%d\n"
                           "skip_intro=%d\n"
                           "perf_overlay=%d\n"
                           "loading_indicator=%d\n"
                           "language=%d\n",
                           (unsigned)REVO_CFG_SCHEMA_VERSION,
                           (unsigned long long)c->revision,
                           c->upscaling,
                           c->texture_detail,
                           c->sharpness,
                           c->prefer_hfr,
                           c->refresh_mode,
                           c->antilag,
                           c->fov_idx,
                           c->vignette,
                           c->chromatic_aberration,
                           c->film_grain,
                           c->motion_blur,
                           c->dynamic_weather,
                           c->skip_intro,
                           c->perf_overlay,
                           c->loading_indicator,
                           c->language);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}

static inline int revo_cfg_parse(const char *text, struct revo_config *out)
{
    if (!out)
        return -1;
    revo_cfg_defaults(out);
    if (!text || text[0] == '\0')
        return -1;
    int saw_schema = 0;
    uint32_t schema = 0u;
    const char *p = text;
    while (*p)
    {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r')
            eol++;
        const size_t len = (size_t)(eol - p);
        if (len > 0u && len < 128u && p[0] != '#')
        {
            char line[128];
            memcpy(line, p, len);
            line[len] = '\0';
            char *eq = strchr(line, '=');
            if (eq)
            {
                *eq = '\0';
                const char *k = line;
                const char *vs = eq + 1;
                char *endp = NULL;
                if (strcmp(k, "schema_version") == 0)
                {
                    const unsigned long sv = strtoul(vs, &endp, 10);
                    if (endp != vs)
                    {
                        schema = (uint32_t)sv;
                        saw_schema = 1;
                    }
                }
                else if (strcmp(k, "revision") == 0)
                {
                    const unsigned long long rv = strtoull(vs, &endp, 10);
                    if (endp != vs && rv > 0ull)
                        out->revision = (uint64_t)rv;
                }
                else
                {
                    const int id = revo_cfg_key_to_id(k);
                    if (id >= 0)
                    {
                        const long v = strtol(vs, &endp, 10);
                        if (endp != vs)
                        {
                            switch (id)
                            {
                            case RCFG_UPSCALING:         out->upscaling = (int)v; break;
                            case RCFG_TEXTURE_DETAIL:    out->texture_detail = (int)v; break;
                            case RCFG_SHARPNESS:         out->sharpness = (int)v; break;
                            case RCFG_PREFER_HFR:        out->prefer_hfr = (int)v; break;
                            case RCFG_REFRESH_MODE:      out->refresh_mode = (int)v; break;
                            case RCFG_ANTILAG:           out->antilag = (int)v; break;
                            case RCFG_FOV:               out->fov_idx = (int)v; break;
                            case RCFG_VIGNETTE:          out->vignette = (int)v; break;
                            case RCFG_CA:                out->chromatic_aberration = (int)v; break;
                            case RCFG_FILM_GRAIN:        out->film_grain = (int)v; break;
                            case RCFG_MOTION_BLUR:       out->motion_blur = (int)v; break;
                            case RCFG_DYNAMIC_WEATHER:   out->dynamic_weather = (int)v; break;
                            case RCFG_SKIP_INTRO:        out->skip_intro = (int)v; break;
                            case RCFG_PERF_OVERLAY:      out->perf_overlay = (int)v; break;
                            case RCFG_LOADING_INDICATOR: out->loading_indicator = (int)v; break;
                            case RCFG_LANGUAGE:          out->language = (int)v; break;
                            default: break;
                            }
                        }
                    }
                }
            }
        }
        p = eol;
        while (*p == '\n' || *p == '\r')
            p++;
    }
    if (!saw_schema || schema != REVO_CFG_SCHEMA_VERSION)
    {
        revo_cfg_defaults(out);
        return -1;
    }
    revo_cfg_validate(out);
    return 0;
}

static inline int revo_cfg_load(const char *path, struct revo_config *out)
{
    if (!out)
        return -1;
    revo_cfg_defaults(out);
    if (!path || path[0] == '\0')
        return -1;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    char buf[2048];
    const size_t n = fread(buf, 1u, sizeof(buf) - 1u, f);
    fclose(f);
    buf[n] = '\0';
    return revo_cfg_parse(buf, out) == 0 ? 1 : -1;
}

static inline int revo_write_atomic_text_nosync(const char *path, const char *buf, size_t len)
{
    if (!path || path[0] == '\0' || !buf || len == 0u)
        return -1;
    char tmp[320];
    const int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp))
        return -1;
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    const size_t wn = fwrite(buf, 1u, len, f);
    const int flush_rc = fflush(f);
    const int close_rc = fclose(f);
    if (wn != len || flush_rc != 0 || close_rc != 0)
    {
        (void)unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0)
    {
        (void)unlink(tmp);
        return -1;
    }
    return 0;
}

static inline int revo_write_atomic_text(const char *path, const char *buf, size_t len)
{
    if (!path || path[0] == '\0' || !buf || len == 0u)
        return -1;
    char tmp[320];
    const int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp))
        return -1;
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -1;
    const size_t wn = fwrite(buf, 1u, len, f);
    const int flush_rc = fflush(f);
    const int fd = fileno(f);
    const int sync_rc = fd >= 0 ? fsync(fd) : -1;
    const int close_rc = fclose(f);
    if (wn != len || flush_rc != 0 || sync_rc != 0 || close_rc != 0)
    {
        (void)unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0)
    {
        (void)unlink(tmp);
        return -1;
    }
    return 0;
}

static inline int revo_cfg_save_atomic(const char *path, const struct revo_config *c)
{
    if (!c)
        return -1;
    char buf[1024];
    const size_t len = revo_cfg_format(c, buf, sizeof(buf));
    return revo_write_atomic_text(path, buf, len);
}

/* ---- Structured live runtime status snapshot (read by WebUI & diagnostics) ---- */
struct revo_cfg_status_snapshot
{
    uint32_t render_w;
    uint32_t render_h;
    uint32_t output_w;
    uint32_t output_h;
    uint32_t display_hz;
    int effective_upscaling; /* REVO_UPS_* */
    int hdr_on;
    int vrr_active;
    int lfc_active;
    int prefer_hfr_visible;
    int prefer_hfr_enabled;
    int cache_warm;
    int cache_state; /* 0=OFF, 1=COLD, 2=WARM, 3=ERR */
    uint32_t cache_files;
    uint32_t fsr4_build_ms;
    uint32_t fsr4_gpu_us;
    int gpu_busy_pct;   /* -1 when unmeasured */
    int vrr_hw_state;   /* 0=UNKNOWN, 1=FIXED, 2=VRR */
    int watersun_state; /* 0=OFF, 1=SCANNING, 2=ACTIVE, 3=PARTIAL, 4=NOT_FOUND */
    int safe_mode;      /* 0=normal, 1=safe mode */
    uint32_t vram_used_mib;
    uint32_t vram_budget_mib;
    uint32_t avg_ft_us;
    uint32_t p95_ft_us;
    uint32_t p99_ft_us;
    uint32_t severe_hitches;
    uint32_t real_fps_x10;
    uint64_t frames;
    int status_code; /* revo_status_id */
};

static inline size_t revo_status_format_json(const struct revo_cfg_status_snapshot *s, char *buf, size_t cap)
{
    if (!s || !buf || cap == 0u)
        return 0u;
    const int n = snprintf(
        buf, cap,
        "{\"render_w\":%u,\"render_h\":%u,\"output_w\":%u,\"output_h\":%u,"
        "\"display_hz\":%u,\"effective_upscaling\":%d,\"hdr\":%d,\"vrr\":%d,\"lfc\":%d,"
        "\"prefer_hfr_visible\":%d,\"prefer_hfr_enabled\":%d,"
        "\"cache_warm\":%d,\"cache_state\":%d,\"cache_files\":%u,\"fsr4_build_ms\":%u,\"fsr4_gpu_us\":%u,"
        "\"gpu_busy_pct\":%d,\"vrr_hw\":%d,\"watersun\":%d,\"safe_mode\":%d,"
        "\"vram_used_mib\":%u,\"vram_budget_mib\":%u,"
        "\"avg_ft_us\":%u,\"p95_ft_us\":%u,\"p99_ft_us\":%u,\"severe_hitches\":%u,"
        "\"real_fps_x10\":%u,\"frames\":%llu,\"status_code\":%d}\n",
        (unsigned)s->render_w, (unsigned)s->render_h, (unsigned)s->output_w, (unsigned)s->output_h,
        (unsigned)s->display_hz, s->effective_upscaling, s->hdr_on ? 1 : 0, s->vrr_active ? 1 : 0,
        s->lfc_active ? 1 : 0, s->prefer_hfr_visible ? 1 : 0, s->prefer_hfr_enabled ? 1 : 0,
        s->cache_warm ? 1 : 0, s->cache_state, (unsigned)s->cache_files, (unsigned)s->fsr4_build_ms,
        (unsigned)s->fsr4_gpu_us, s->gpu_busy_pct, s->vrr_hw_state, s->watersun_state, s->safe_mode ? 1 : 0,
        (unsigned)s->vram_used_mib, (unsigned)s->vram_budget_mib,
        (unsigned)s->avg_ft_us, (unsigned)s->p95_ft_us, (unsigned)s->p99_ft_us, (unsigned)s->severe_hitches,
        (unsigned)s->real_fps_x10, (unsigned long long)s->frames, s->status_code);
    return n > 0 ? ((size_t)n < cap ? (size_t)n : cap - 1u) : 0u;
}

static inline int revo_status_save_atomic(const char *path, const struct revo_cfg_status_snapshot *s)
{
    if (!s)
        return -1;
    char buf[1024];
    const size_t len = revo_status_format_json(s, buf, sizeof(buf));
    return revo_write_atomic_text_nosync(path, buf, len);
}

/* ---- 500 ms debounce helper for high-cost Upscaling mode switches ---- */
struct revo_cfg_upscale_debounce
{
    int pending;
    int target_val;
    int applied_val;
    uint64_t change_ms;
};

static inline void revo_cfg_deb_init(struct revo_cfg_upscale_debounce *d, int initial_val)
{
    if (!d)
        return;
    d->pending = 0;
    d->target_val = initial_val;
    d->applied_val = initial_val;
    d->change_ms = 0u;
}

static inline void revo_cfg_deb_request(struct revo_cfg_upscale_debounce *d, int val, uint64_t now_ms)
{
    if (!d)
        return;
    if (val == d->applied_val)
    {
        d->pending = 0;
        d->target_val = val;
        return;
    }
    d->pending = 1;
    d->target_val = val;
    d->change_ms = now_ms;
}

static inline int revo_cfg_deb_poll(struct revo_cfg_upscale_debounce *d, uint64_t now_ms, int *out_val)
{
    if (!d || !d->pending)
        return 0;
    if (now_ms >= d->change_ms && (now_ms - d->change_ms) >= (uint64_t)REVO_UPS_DEBOUNCE_MS)
    {
        d->pending = 0;
        d->applied_val = d->target_val;
        if (out_val)
            *out_val = d->applied_val;
        return 1;
    }
    return 0;
}
