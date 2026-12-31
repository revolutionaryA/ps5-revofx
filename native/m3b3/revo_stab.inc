/* revo_stab.inc - RevoFX V3.1 unified 17-item native "REVO-FX" tab in GTA VI Pause -> Settings.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Uses src/ui/native/revo_stab.h + src/config/revo_config.h + src/display/revo_display_policy.h.
 *   - ZERO file I/O on game UI or flip threads: atomic revofx.cfg saves & status JSON snapshots
 *     run exclusively on the worker/hk thread inside revo_stab_poll().
 *   - 500 ms debounce for high-cost Upscaling mode switches (revo_cfg_upscale_debounce).
 *   - Bidirectional sync with Phone WebUI (:6160) via monotonic revision merging.
 */
#include "revo_stab.h"
#include "stab_rows.h"
#include "revo_watersun.h"

#define REVO_STAB_LOG      "/data/viceFx/ps5-framegen-logs/ps5-worker.txt"
#define REVO_STAB_OFF_FILE "/data/viceFx/ps5-fg-stab-off"
#define STAB_VA_POOL       0xAFAC7B0u
#define STAB_VA_ALLOC      0x6B700u
#define STAB_VA_TAB_CTOR   0xAB31A0u
#define STAB_VA_TAB_VT     0xA0DD8C0u
#define STAB_VA_TAB_VT10   0xA0CCF00u
#define STAB_VA_TAB_ADD    0x21C6600u
#define STAB_HASH_CHOICE   0x374DA11Du

extern "C" __attribute__((used, aligned(64))) volatile stab_shared g_stab_shared = {
    STAB_SHARED_MAGIC, 0, 0, 0, 0, 0, 0, 0, 0, 0};

static struct revo_config g_revo_cfg = {};
static struct revo_display_caps g_revo_dcaps = {};
static struct revo_display_plan g_revo_dplan = {};
static struct revo_vrr_status g_revo_vrr_cached = {}; /* worker-owned cache; zero UI-thread I/O */
static struct revo_cfg_upscale_debounce g_revo_ups_deb = {};
static volatile uint32_t g_revo_cfg_dirty = 0u;
static volatile uint32_t g_revo_rebuild_req = 0u;
static volatile uint32_t g_revo_cfg_loaded = 0u;
static int g_revo_ups_status = REVO_ST_APPLIED;
static uint64_t g_revo_status_last_tsc = 0u;
static uint64_t g_revo_cfg_poll_tsc = 0u;
static uint64_t g_revo_vrr_poll_tsc = 0u;
static uint64_t g_revo_diag_poll_tsc = 0u;
static int g_revo_diag_watersun = REVO_WS_SCANNING;
static struct revo_display_caps g_revo_dcaps_saved = {};
static int g_revo_dcaps_saved_ok = 0;
static volatile int g_rstab_init_once = 0;

static revo_stab_state g_rstab = {};
static uint64_t g_rstab_members[REVO_STAB_NROWS][32] __attribute__((aligned(16)));
static uint64_t g_rstab_tpl[32] __attribute__((aligned(16)));
static volatile uint32_t g_rstab_tpl_ok = 0u;
static volatile uint32_t g_rstab_wanted = 0u;
static uint32_t g_rstab_per_row = 2u;
extern "C" __attribute__((used, aligned(16))) uint64_t g_rstab_text[REVO_STAB_LAB_MAX][2] = {};
extern "C" __attribute__((used)) volatile uint32_t g_rstab_nlab = 0u;
extern "C" __attribute__((used)) volatile uint32_t g_rstab_text_hits = 0u;
extern "C" __attribute__((used)) volatile uint32_t g_rstab_vt_hits[16] = {};
static const void *g_rstab_vt[16] = {};
static volatile uint32_t g_rstab_tabs_added = 0u;
static volatile uint32_t g_rstab_collects = 0u;
static volatile uint32_t g_rstab_guard_refused = 0u;
static int g_rstab_lang_built = -1;
static bool g_rstab_started = false;
static bool g_rstab_enabled = true;

static inline uint32_t rstab_mode(void)
{
    return __atomic_load_n(&g_stab_shared.mode, __ATOMIC_ACQUIRE);
}
static inline bool rstab_ready(void)
{
    return __atomic_load_n(&g_stab_shared.ready, __ATOMIC_ACQUIRE) != 0;
}
static inline uint32_t rstab_game_u32(uint32_t va)
{
    return *(volatile const uint32_t *)(uintptr_t)(GAME_BASE + GB(va));
}
static bool rstab_pool(uint32_t *cap, uint32_t *taken)
{
    const uint64_t pool = *(volatile const uint64_t *)(uintptr_t)(GAME_BASE + GB(STAB_VA_POOL));
    *cap = *taken = 0;
    if (pool < 0x10000ull)
        return false;
    *cap = *(volatile const uint32_t *)(uintptr_t)(pool + 0xC);
    *taken = *(volatile const uint32_t *)(uintptr_t)(pool + 0x10);
    return revo_stab_pool_sane(pool, *cap, *taken);
}
static inline uint64_t rstab_now_ms(void)
{
    return g_tsc_hz ? (tsc() / (g_tsc_hz / 1000ull)) : 0ull;
}

static void rstab_update_caps_from_runtime(void)
{
    const double raw_hz = g_vblank_ticks ? (double)g_tsc_hz / (double)g_vblank_ticks : 60.0;
    const double snap_hz = revo_pace_snap_hz(raw_hz);
    const uint32_t cur_hz = (snap_hz >= 100.0) ? 120u : 60u;
    const uint32_t dw = __atomic_load_n(&g_revo_disp_w, __ATOMIC_ACQUIRE);
    const uint32_t dh = __atomic_load_n(&g_revo_disp_h, __ATOMIC_ACQUIRE);
    if (dw >= 1280u && dh >= 720u)
    {
        (void)revo_dcaps_from_videoout(&g_revo_dcaps, dw, dh, cur_hz, g_hz_offered, g_revo_cfg.prefer_hfr);
    }
    else
    {
        g_revo_dcaps.current_hz = cur_hz;
        if (g_hz_offered > 0)
            g_revo_dcaps.has_1440p120 = 1;
    }
    g_revo_dcaps.hdr_on = menu_hdr_now() ? 1 : 0;
    const int hw_vrr = __atomic_load_n(&g_revo_live_vrr_hw, __ATOMIC_ACQUIRE);
    /* Pure memory read from worker-cached VRR status + real flip-interval HW VRR detector */
    g_revo_dcaps.vrr_supported = (g_revo_vrr_cached.dir_present || hw_vrr == REVO_VRR_HW_VARIABLE) ? 1 : 0;
    g_revo_dcaps.vrr_active = (g_revo_vrr_cached.lfc_active || hw_vrr == REVO_VRR_HW_VARIABLE) ? 1 : 0;
    g_revo_dcaps.lfc_active = g_revo_vrr_cached.lfc_active;
    g_revo_dcaps.lfc_user_off = g_revo_vrr_cached.lfc_off;
    revo_display_resolve(&g_revo_dcaps, &g_revo_cfg, &g_revo_dplan);
    const int safe_now = __atomic_load_n(&g_revo_safe_mode, __ATOMIC_ACQUIRE);
    __atomic_store_n(&g_revo_live_use_4k, safe_now ? 0 : g_revo_dplan.use_4k_profile, __ATOMIC_RELEASE);
}

/* ---- Attribute object vtable matching GTA VI stab.h ABI ---- */
extern "C" __attribute__((used)) const uint32_t *rstab_attr_get_c(const revo_stab_attr *a, uint32_t id)
{
    const revo_stab_ids k = {rstab_game_u32(0xE799360u), rstab_game_u32(0xE799380u), rstab_game_u32(0xE799384u),
                             rstab_game_u32(0xE79935Cu), rstab_game_u32(0xE799350u), rstab_game_u32(0xE79938Cu),
                             rstab_game_u32(0xE5606E8u), rstab_game_u32(0xE5606F8u), rstab_game_u32(0xE560708u)};
    return revo_stab_attr_get(a, id, k);
}
extern "C" __attribute__((used)) uint32_t rstab_attr_count_c(const revo_stab_attr *a)
{
    (void)a;
    __atomic_add_fetch(&g_rstab_vt_hits[2], 1u, __ATOMIC_RELAXED);
    return 0xBu;
}
#define RSTAB_NOTHING_DECL(i) extern "C" __attribute__((visibility("hidden"))) void rstab_nothing_##i(void);
#define RSTAB_NOTHING_ASM(i)                                                                                           \
    ".p2align 4\n"                                                                                                     \
    ".globl rstab_nothing_" #i "\n"                                                                                    \
    ".hidden rstab_nothing_" #i "\n"                                                                                   \
    "rstab_nothing_" #i ":\n"                                                                                          \
    "  lock incl g_rstab_vt_hits+4*" #i "(%rip)\n"                                                                     \
    "  xor %eax, %eax\n"                                                                                               \
    "  vxorps %xmm0, %xmm0, %xmm0\n"                                                                                   \
    "  ret\n"
RSTAB_NOTHING_DECL(0) RSTAB_NOTHING_DECL(3) RSTAB_NOTHING_DECL(4) RSTAB_NOTHING_DECL(5)
RSTAB_NOTHING_DECL(6) RSTAB_NOTHING_DECL(7) RSTAB_NOTHING_DECL(8) RSTAB_NOTHING_DECL(9)
RSTAB_NOTHING_DECL(10) RSTAB_NOTHING_DECL(11) RSTAB_NOTHING_DECL(12) RSTAB_NOTHING_DECL(13)
RSTAB_NOTHING_DECL(14) RSTAB_NOTHING_DECL(15)
__asm__(".text\n" RSTAB_NOTHING_ASM(0) RSTAB_NOTHING_ASM(3) RSTAB_NOTHING_ASM(4) RSTAB_NOTHING_ASM(5)
            RSTAB_NOTHING_ASM(6) RSTAB_NOTHING_ASM(7) RSTAB_NOTHING_ASM(8) RSTAB_NOTHING_ASM(9)
                RSTAB_NOTHING_ASM(10) RSTAB_NOTHING_ASM(11) RSTAB_NOTHING_ASM(12) RSTAB_NOTHING_ASM(13)
                    RSTAB_NOTHING_ASM(14) RSTAB_NOTHING_ASM(15));

/* ---- 4 ASM thunks matching stab_rows.h marks/tags byte-for-byte ---- */
extern "C" uint64_t rstab_collect_c(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" uint64_t rstab_visit_c(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
extern "C" void rstab_tabs_c(void *list, const uint32_t *selected);
extern "C" __attribute__((visibility("hidden"))) uint64_t stab_collect_orig(uint64_t, uint64_t, uint64_t, uint64_t,
                                                                            uint64_t, uint64_t);
extern "C" __attribute__((visibility("hidden"))) uint64_t stab_visit_orig(uint64_t, uint64_t, uint64_t, uint64_t,
                                                                          uint64_t, uint64_t);
extern "C" __attribute__((visibility("hidden"))) void stab_text_entry(void);
extern "C" __attribute__((visibility("hidden"))) void stab_visit_entry(void);
extern "C" __attribute__((visibility("hidden"))) void stab_collect_entry(void);
extern "C" __attribute__((visibility("hidden"))) void stab_tab_entry(void);
extern "C" __attribute__((used)) uint64_t stab_text_resume = GAME_BASE + GB(STAB_VA_TEXT) + STAB_TEXT_LEN;
extern "C" __attribute__((used)) uint64_t stab_collect_resume = GAME_BASE + GB(STAB_VA_COLLECT) + STAB_ENTRY_LEN;
extern "C" __attribute__((used)) uint64_t stab_visit_resume = GAME_BASE + GB(STAB_VA_VISIT) + STAB_ENTRY_LEN;

static_assert(STAB_MAGIC_TXT == 0x3154585442415453ull && STAB_MAGIC_VIS == 0x3153495642415453ull &&
                  STAB_MAGIC_COL == 0x314C4F4342415453ull && STAB_MAGIC_TAB == 0x3142415442415453ull,
              "stab marks must match stab_rows.h");
static_assert(REVO_STAB_LABELS == 0x57460100u, "text entry label base");
static_assert(offsetof(stab_shared, tab_resume) == 8, "tab entry resume offset");

__asm__(".text\n"
        ".p2align 4\n"
        ".quad 0x3154585442415453\n"
        ".globl stab_text_entry\n"
        ".hidden stab_text_entry\n"
        ".type stab_text_entry, @function\n"
        "stab_text_entry:\n"
        "  mov $0x31545854, %r11d\n"
        "  lea -0x57460100(%rsi), %eax\n"
        "  cmp g_rstab_nlab(%rip), %eax\n"
        "  jae 1f\n"
        "  shl $4, %rax\n"
        "  lea g_rstab_text(%rip), %r11\n"
        "  add %r11, %rax\n"
        "  lock incl g_rstab_text_hits(%rip)\n"
        "  pop %r14\n"
        "  pop %r15\n"
        "  pop %rbp\n"
        "  ret\n"
        "1:\n"
        "  push %r13\n"
        "  push %r12\n"
        "  push %rbx\n"
        "  sub $0x48, %rsp\n"
        "  mov %rcx, %r15\n"
        "  mov %rdi, %r14\n"
        "  jmp *stab_text_resume(%rip)\n"
        ".p2align 4\n"
        ".quad 0x3153495642415453\n"
        ".globl stab_visit_entry\n"
        ".hidden stab_visit_entry\n"
        ".type stab_visit_entry, @function\n"
        "stab_visit_entry:\n"
        "  mov $0x31534956, %r11d\n"
        "  jmp rstab_visit_c\n"
        ".globl stab_visit_orig\n"
        ".hidden stab_visit_orig\n"
        "stab_visit_orig:\n"
        "  push %rbp\n"
        "  mov %rsp, %rbp\n"
        "  push %r15\n"
        "  push %r14\n"
        "  push %r13\n"
        "  push %r12\n"
        "  push %rbx\n"
        "  jmp *stab_visit_resume(%rip)\n"
        ".p2align 4\n"
        ".quad 0x314C4F4342415453\n"
        ".globl stab_collect_entry\n"
        ".hidden stab_collect_entry\n"
        ".type stab_collect_entry, @function\n"
        "stab_collect_entry:\n"
        "  mov $0x314C4F43, %r11d\n"
        "  jmp rstab_collect_c\n"
        ".globl stab_collect_orig\n"
        ".hidden stab_collect_orig\n"
        "stab_collect_orig:\n"
        "  push %rbp\n"
        "  mov %rsp, %rbp\n"
        "  push %r15\n"
        "  push %r14\n"
        "  push %r13\n"
        "  push %r12\n"
        "  push %rbx\n"
        "  jmp *stab_collect_resume(%rip)\n"
        ".p2align 4\n"
        ".quad 0x3142415442415453\n"
        ".globl stab_tab_entry\n"
        ".hidden stab_tab_entry\n"
        ".type stab_tab_entry, @function\n"
        "stab_tab_entry:\n"
        "  mov $0x31424154, %r11d\n"
        "  mov %r13, %rdi\n"
        "  mov -0x58(%rbp), %rsi\n"
        "  call rstab_tabs_c\n"
        "  mov 0(%r13), %rax\n"
        "  mov %r13, %rdi\n"
        "  call *0x80(%rax)\n"
        "  jmp *g_stab_shared+8(%rip)\n");

static void rstab_apply_cfg_to_runtime(const struct revo_config *cfg, uint32_t mask, bool apply_upscaling_now)
{
    if (apply_upscaling_now || (mask & (1u << RCFG_UPSCALING)))
    {
        const int eff = (cfg->upscaling == REVO_UPS_AUTO) ? REVO_UPS_FSR4_SOLIZ : cfg->upscaling;
        __atomic_store_n(&g_revo_live_upscaling, eff, __ATOMIC_RELEASE);
        if (eff == REVO_UPS_GAME_TAA || eff == REVO_UPS_OFF)
            __atomic_store_n(&g_revo_live_switch_err, 0, __ATOMIC_RELEASE);
        if (eff == REVO_UPS_FSR4_FULL)
            g_ival[IT_UPSCALER] = UPS_FSR4FULL;
        else if (eff == REVO_UPS_FSR4_SOLIZ)
            g_ival[IT_UPSCALER] = UPS_FSR4;
        else if (eff == REVO_UPS_GAME_TAA)
            g_ival[IT_UPSCALER] = UPS_TAA;
        else
            g_ival[IT_UPSCALER] = UPS_OFF;
    }
    __atomic_store_n(&g_revo_live_tex_detail, cfg->texture_detail ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_sharpness, cfg->sharpness, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_antilag, cfg->antilag ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_fixed30, (cfg->refresh_mode == REVO_REF_FIXED_30) ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_loaded, 1, __ATOMIC_RELEASE);
    g_ival[IT_LODBIAS] = cfg->texture_detail ? 1 : 0;
    g_ival[IT_RCAS] = cfg->sharpness;
    g_ival[IT_REVOHZ] = cfg->refresh_mode;
    g_ival[IT_ANTILAG] = cfg->antilag ? 1 : 0;
    g_ival[IT_FOV] = cfg->fov_idx;
    g_ival[IT_VIGNETTE] = cfg->vignette ? 1 : 0;
    g_ival[IT_CA] = cfg->chromatic_aberration ? 1 : 0;
    g_ival[IT_GRAIN] = cfg->film_grain ? 1 : 0;
    g_ival[IT_BLUR] = cfg->motion_blur ? BLUR_ON : BLUR_OFF;
    g_ival[IT_WEATHER] = cfg->dynamic_weather ? 1 : 0;
    g_ival[IT_SKIPINTRO] = cfg->skip_intro ? 1 : 0;
    g_ival[IT_OVERLAY] = cfg->perf_overlay;
    g_ival[IT_LANG] = revo_locale_resolve_lang(cfg->language, 0);
    __atomic_store_n(&g_revo_loading_ind, cfg->loading_indicator ? 1 : 0, __ATOMIC_RELEASE);
    if (mask & ((1u << RCFG_VIGNETTE) | (1u << RCFG_CA) | (1u << RCFG_FILM_GRAIN)))
    {
        revo_visual_flags_to_lk(cfg->vignette != 0, cfg->chromatic_aberration != 0, cfg->film_grain != 0,
                                &g_lk.gvig, &g_lk.glens, &g_lk.ggrain);
        __atomic_add_fetch(&g_lk_rev, 1u, __ATOMIC_RELEASE);
    }
    g_menu_values++;
}

static void rstab_build_now(void)
{
    mpad_lock();
    rstab_update_caps_from_runtime();
    const int lang = revo_locale_resolve_lang(g_revo_cfg.language, 0);
    revo_stab_build(g_rstab, g_rstab_vt, &g_revo_cfg, &g_revo_dplan, lang, g_revo_ups_status);
    g_rstab_lang_built = lang;
    for (uint32_t i = 0; i < g_rstab.L.n && i < REVO_STAB_LAB_MAX; i++)
    {
        g_rstab_text[i][0] = GAME_BASE + GB(STAB_VA_TEXT_VT);
        g_rstab_text[i][1] = (uint64_t)(uintptr_t)g_rstab.L.s[i];
    }
    __atomic_store_n(&g_rstab_nlab, g_rstab.L.n, __ATOMIC_RELEASE);
    mpad_unlock();
}

static void rstab_sync_now(void)
{
    mpad_lock();
    int restored = 0;
    const uint32_t ch = revo_stab_sync_cfg(g_rstab, &g_revo_cfg, &restored);
    if (ch)
    {
        /* Defer high-cost upscaling change by 500 ms debounce */
        if ((ch & (1u << RCFG_UPSCALING)) && !restored)
        {
            revo_cfg_deb_request(&g_revo_ups_deb, g_revo_cfg.upscaling, rstab_now_ms());
            g_revo_ups_status = REVO_ST_APPLYING;
            rstab_apply_cfg_to_runtime(&g_revo_cfg, ch & ~(1u << RCFG_UPSCALING), false);
        }
        else
        {
            if (restored)
                g_revo_ups_status = REVO_ST_DEFAULTS_RESTORED;
            rstab_apply_cfg_to_runtime(&g_revo_cfg, ch, restored != 0);
        }
        __atomic_store_n(&g_revo_cfg_dirty, 1u, __ATOMIC_RELEASE);
        if (restored || (ch & ((1u << RCFG_LANGUAGE) | (1u << RCFG_REFRESH_MODE) | (1u << RCFG_UPSCALING))))
            __atomic_store_n(&g_revo_rebuild_req, 1u, __ATOMIC_RELEASE);
    }
    mpad_unlock();
}

/* ---- C entry points invoked on game UI threads (zero file I/O) ---- */
extern "C" __attribute__((used)) void rstab_tabs_c(void *list, const uint32_t *selected)
{
    const uint32_t mode = rstab_mode();
    if (!g_rstab_enabled || !rstab_ready() || (mode != STAB_MODE_ON && mode != STAB_MODE_DUMP) || !list)
        return;
    const int lang = revo_locale_resolve_lang(g_revo_cfg.language, 0);
    if (g_rstab_lang_built != lang ||
        __atomic_exchange_n(&g_revo_rebuild_req, 0u, __ATOMIC_ACQ_REL) != 0u)
        rstab_build_now();
    else
        rstab_sync_now();
    typedef uint32_t (*count_fn)(void *);
    typedef void *(*alloc_fn)(uint64_t);
    typedef void (*ctor_fn)(void *);
    typedef void (*add_fn)(void *, void *);
    const count_fn cnt = (count_fn)(*(void *const *const *)list)[0x80 / 8];
    const uint32_t count = cnt(list);
    const alloc_fn alloc = (alloc_fn)(uintptr_t)(GAME_BASE + GB(STAB_VA_ALLOC));
    const ctor_fn ctor = (ctor_fn)(uintptr_t)(GAME_BASE + GB(STAB_VA_TAB_CTOR));
    const add_fn add = (add_fn)(uintptr_t)(GAME_BASE + GB(STAB_VA_TAB_ADD));
    uint8_t *o = (uint8_t *)alloc(0x40);
    if (!o)
        return;
    memset(o, 0, 0x18);
    ctor(o);
    uint32_t desc[4];
    revo_stab_desc(g_rstab, desc);
    const uint32_t sel = selected ? *selected : 0xFFFFFFFFu;
    revo_stab_tab_fill(o, GAME_BASE + GB(STAB_VA_TAB_VT), GAME_BASE + GB(STAB_VA_TAB_VT10), desc, sel == count);
    add(list, o);
    __atomic_add_fetch(&g_rstab_tabs_added, 1u, __ATOMIC_RELAXED);
}

extern "C" __attribute__((used)) uint64_t rstab_visit_c(uint64_t visitor, uint64_t member, uint64_t a2, uint64_t a3,
                                                        uint64_t a4, uint64_t a5)
{
    const uint32_t mode = rstab_mode();
    if (!g_rstab_enabled || mode == STAB_MODE_OFF)
        return stab_visit_orig(visitor, member, a2, a3, a4, a5);
    const uint64_t *m = (const uint64_t *)(uintptr_t)member;
    const uint64_t *a = m ? (const uint64_t *)(uintptr_t)m[0] : nullptr;
    const uint8_t *data = a ? (const uint8_t *)(uintptr_t)a[1] : nullptr;
    if (!g_rstab_tpl_ok && data && (uintptr_t)data >= 0x10000u)
    {
        uint32_t hash = 0;
        memcpy(&hash, data + 0x18, 4);
        if (hash == STAB_HASH_CHOICE && data[0x1C] == 6)
        {
            memcpy(&g_rstab_tpl[0], a, 0x40);
            memcpy(&g_rstab_tpl[16], data, 0x40);
            __atomic_store_n(&g_rstab_tpl_ok, 1u, __ATOMIC_RELEASE);
        }
    }
    uint32_t w = __atomic_load_n(&g_rstab_wanted, __ATOMIC_ACQUIRE);
    if (g_rstab_tpl_ok && w != 0u && *(const uint32_t *)(uintptr_t)(visitor + 0x10) == REVO_STAB_PAGE &&
        __atomic_compare_exchange_n(&g_rstab_wanted, &w, 0u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        for (int i = 0; i < REVO_STAB_NROWS; i++)
        {
            revo_stab_row &r = g_rstab.row[i];
            if (!r.listed)
                continue;
            uint32_t cap = 0, taken = 0;
            if (!rstab_pool(&cap, &taken) || !revo_stab_row_fits(cap, taken, g_rstab_per_row))
                break;
            if (!r.member)
            {
                uint64_t *c = g_rstab_members[i];
                memcpy(c, g_rstab_tpl, sizeof(g_rstab_members[i]));
                c[16] = (uint64_t)(uintptr_t)&r.attr;
                c[1] = (uint64_t)(uintptr_t)&c[16];
                r.member = c;
            }
            uint64_t ours[3] = {(uint64_t)(uintptr_t)r.member, 0, (uint64_t)(uintptr_t)&r.value};
            (void)stab_visit_orig(visitor, (uint64_t)(uintptr_t)ours, a2, a3, a4, a5);
        }
    }
    return stab_visit_orig(visitor, member, a2, a3, a4, a5);
}

extern "C" __attribute__((used)) uint64_t rstab_collect_c(uint64_t menu, uint64_t page, uint64_t a2, uint64_t a3,
                                                          uint64_t a4, uint64_t a5)
{
    const uint32_t mode = rstab_mode();
    if (!g_rstab_enabled || mode == STAB_MODE_OFF)
        return stab_collect_orig(menu, page, a2, a3, a4, a5);
    const bool ours = ((uint32_t)page == REVO_STAB_PAGE) && rstab_ready();
    uint32_t cap = 0, t0 = 0;
    if (ours)
    {
        rstab_sync_now();
        const int nrows = revo_stab_listed_count(g_rstab);
        if (rstab_pool(&cap, &t0) && revo_stab_page_fits(cap, 0u, nrows, REVO_SEC_COUNT, g_rstab_per_row))
            __atomic_store_n(&g_rstab_wanted, 1u, __ATOMIC_RELEASE);
        else
        {
            __atomic_store_n(&g_rstab_wanted, 0u, __ATOMIC_RELEASE);
            __atomic_add_fetch(&g_rstab_guard_refused, 1u, __ATOMIC_RELAXED);
        }
    }
    else
        __atomic_store_n(&g_rstab_wanted, 0u, __ATOMIC_RELEASE);
    const uint64_t r = stab_collect_orig(menu, page, a2, a3, a4, a5);
    __atomic_add_fetch(&g_rstab_collects, 1u, __ATOMIC_RELAXED);
    return r;
}

static void revo_stab_poll_diag_files(void)
{
    FILE *bf = fopen("/data/viceFx/ps5-framegen-logs/ps5-revo-budget.txt", "rb");
    if (bf)
    {
        char line[256] = {};
        const size_t n = fread(line, 1u, sizeof(line) - 1u, bf);
        fclose(bf);
        line[n] = '\0';
        const char *u = strstr(line, "use=");
        const char *b = strstr(line, "budget=");
        const char *rf = strstr(line, "refused=");
        const char *wn = strstr(line, "warn=");
        if (u)
            __atomic_store_n(&g_revo_diag_vram_used, (uint32_t)strtoul(u + 4, NULL, 10), __ATOMIC_RELEASE);
        if (b)
            __atomic_store_n(&g_revo_diag_vram_budget, (uint32_t)strtoul(b + 7, NULL, 10), __ATOMIC_RELEASE);
        if (rf)
            __atomic_store_n(&g_revo_diag_vram_refused, (uint32_t)strtoul(rf + 8, NULL, 10), __ATOMIC_RELEASE);
        if (wn)
            __atomic_store_n(&g_revo_diag_vram_warn, (int)strtol(wn + 5, NULL, 10), __ATOMIC_RELEASE);
    }
    FILE *wf = fopen(REVO_WATERSUN_STATUS_FILE, "rb");
    if (wf)
    {
        char line[128] = {};
        const size_t n = fread(line, 1u, sizeof(line) - 1u, wf);
        fclose(wf);
        line[n] = '\0';
        g_revo_diag_watersun = revo_ws_parse_status_state(line);
    }
    struct revo_cache_stats cs = {};
    if (g_revo_cache_on)
        (void)revo_cache_scan_dir(REVO_SHADER_CACHE_DIR, &cs);
    __atomic_store_n(&g_revo_live_cache_files, cs.files, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_cache_state, !g_revo_cache_on ? 0 : (cs.warm || g_revo_cache_warm ? 2 : 1),
                     __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_live_cache_build_ms,
                     (uint32_t)__atomic_load_n(&g_revo_cache_build_ms, __ATOMIC_RELAXED), __ATOMIC_RELEASE);
}

static void revo_stab_write_status(void)
{
    struct revo_hitch_stats hs;
    revo_hitch_compute_percentiles(&g_revo_hitch, &hs);
    mpad_lock();
    const struct revo_display_plan dp = g_revo_dplan;
    const struct revo_display_caps dc = g_revo_dcaps;
    const int ups_st = g_revo_ups_status;
    mpad_unlock();
    struct revo_cfg_status_snapshot s;
    memset(&s, 0, sizeof(s));
    s.render_w = dp.render_w;
    s.render_h = dp.render_h;
    s.output_w = dp.output_w;
    s.output_h = dp.output_h;
    s.display_hz = dc.current_hz;
    s.effective_upscaling = __atomic_load_n(&g_revo_safe_mode, __ATOMIC_ACQUIRE) ? REVO_UPS_GAME_TAA
                                                                                : dp.effective_upscaling;
    s.hdr_on = dc.hdr_on;
    s.vrr_active = dc.vrr_active;
    s.lfc_active = dc.lfc_active;
    s.prefer_hfr_visible = dp.prefer_hfr_visible;
    s.prefer_hfr_enabled = dp.prefer_hfr_enabled;
    s.cache_state = __atomic_load_n(&g_revo_live_cache_state, __ATOMIC_ACQUIRE);
    s.cache_warm = (s.cache_state == 2) ? 1 : 0;
    s.cache_files = __atomic_load_n(&g_revo_live_cache_files, __ATOMIC_ACQUIRE);
    s.fsr4_build_ms = __atomic_load_n(&g_revo_live_cache_build_ms, __ATOMIC_ACQUIRE);
    s.fsr4_gpu_us = __atomic_load_n(&g_revo_live_gpu_us, __ATOMIC_ACQUIRE);
    s.gpu_busy_pct = __atomic_load_n(&g_revo_live_gpu_busy, __ATOMIC_ACQUIRE);
    s.vrr_hw_state = __atomic_load_n(&g_revo_live_vrr_hw, __ATOMIC_ACQUIRE);
    s.watersun_state = g_revo_diag_watersun;
    s.safe_mode = __atomic_load_n(&g_revo_safe_mode, __ATOMIC_ACQUIRE);
    s.vram_used_mib = __atomic_load_n(&g_revo_diag_vram_used, __ATOMIC_ACQUIRE);
    s.vram_budget_mib = __atomic_load_n(&g_revo_diag_vram_budget, __ATOMIC_ACQUIRE);
    s.avg_ft_us = hs.avg_us;
    s.p95_ft_us = hs.p95_us;
    s.p99_ft_us = hs.p99_us;
    s.severe_hitches = (uint32_t)g_revo_hitch.severe_hitches;
    const uint32_t lf = __atomic_load_n(&g_revo_live_fps_x10, __ATOMIC_ACQUIRE);
    s.real_fps_x10 = lf ? lf : ((g_mstat_real >= 0) ? (uint32_t)(g_mstat_real * 10) : 0u);
    s.frames = g_revo_hitch.gameplay_frames;
    s.status_code = __atomic_load_n(&g_revo_live_switch_err, __ATOMIC_ACQUIRE) ? REVO_ST_APPLY_FAILED : ups_st;
    (void)revo_status_save_atomic(REVO_CFG_STATUS_PATH, &s);
}

static void revo_stab_start(void)
{
    if (__atomic_exchange_n(&g_rstab_init_once, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    g_rstab_started = true;
    revo_cfg_defaults(&g_revo_cfg);
    (void)revo_cfg_load(REVO_CFG_PATH, &g_revo_cfg);
    revo_dcaps_defaults(&g_revo_dcaps);
    g_revo_dcaps_saved_ok = (revo_dcaps_load(REVO_DCAPS_PATH, &g_revo_dcaps) == 1);
    g_revo_dcaps_saved = g_revo_dcaps;
    {
        struct stat sm_st;
        const int safe_on = (stat("/data/viceFx/revo-safe-mode", &sm_st) == 0) ? 1 : 0;
        __atomic_store_n(&g_revo_safe_mode, safe_on, __ATOMIC_RELEASE);
        if (safe_on)
            flog(REVO_STAB_LOG, "revo_stab: SAFE MODE active - native REVO-FX Settings stays open, forcing GAME TAA in memory\n");
    }
    (void)revo_vrr_probe(REVO_VRR_DIR, &g_revo_vrr_cached);
    __atomic_store_n(&g_revo_live_vrr_lfc, g_revo_vrr_cached.lfc_active ? 1 : 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_revo_cfg_loaded, 1u, __ATOMIC_RELEASE);
    revo_cfg_deb_init(&g_revo_ups_deb, g_revo_cfg.upscaling);
    rstab_apply_cfg_to_runtime(&g_revo_cfg, 0xFFFFu, true);
    if (__atomic_load_n(&g_revo_safe_mode, __ATOMIC_ACQUIRE))
    {
        __atomic_store_n(&g_revo_live_upscaling, REVO_UPS_GAME_TAA, __ATOMIC_RELEASE);
        g_ival[IT_UPSCALER] = UPS_TAA;
    }
    revo_stab_poll_diag_files();

    struct stat st;
    g_rstab_enabled = (stat(REVO_STAB_OFF_FILE, &st) != 0);
    g_rstab_vt[0] = (const void *)&rstab_nothing_0;
    g_rstab_vt[1] = (const void *)&rstab_attr_get_c;
    const void *const rest[14] = {(const void *)&rstab_attr_count_c, (const void *)&rstab_nothing_3,
                                  (const void *)&rstab_nothing_4,  (const void *)&rstab_nothing_5,
                                  (const void *)&rstab_nothing_6,  (const void *)&rstab_nothing_7,
                                  (const void *)&rstab_nothing_8,  (const void *)&rstab_nothing_9,
                                  (const void *)&rstab_nothing_10, (const void *)&rstab_nothing_11,
                                  (const void *)&rstab_nothing_12, (const void *)&rstab_nothing_13,
                                  (const void *)&rstab_nothing_14, (const void *)&rstab_nothing_15};
    for (int i = 0; i < 14; i++)
        g_rstab_vt[2 + i] = rest[i];
    if (!g_rstab_enabled)
    {
        flog(REVO_STAB_LOG, "revo_stab: disabled (%s)\n", REVO_STAB_OFF_FILE);
        return;
    }
    rstab_build_now();
    stab_text_resume = GAME_BASE + GB(STAB_VA_TEXT) + STAB_TEXT_LEN;
    stab_collect_resume = GAME_BASE + GB(STAB_VA_COLLECT) + STAB_ENTRY_LEN;
    stab_visit_resume = GAME_BASE + GB(STAB_VA_VISIT) + STAB_ENTRY_LEN;
    struct stab_addrs a = {};
    a.shared = (uint64_t)(uintptr_t)&g_stab_shared;
    a.entry[STAB_H_TEXT] = (uint64_t)(uintptr_t)&stab_text_entry;
    a.entry[STAB_H_VISIT] = (uint64_t)(uintptr_t)&stab_visit_entry;
    a.entry[STAB_H_COLLECT] = (uint64_t)(uintptr_t)&stab_collect_entry;
    a.entry[STAB_H_TAB] = (uint64_t)(uintptr_t)&stab_tab_entry;
    char buf[256];
    const int n = stab_thunk_format(buf, sizeof(buf), &a);
    if (n > 0)
    {
        const int fd = open(STAB_THUNK_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0777);
        if (fd >= 0)
        {
            (void)!write(fd, buf, (size_t)n);
            close(fd);
        }
    }
    revo_stab_write_status();
    flog(REVO_STAB_LOG, "revo_stab: published V3.1 REVO-FX native tab (%d/%d listed, %u labels)\n",
         revo_stab_listed_count(g_rstab), REVO_STAB_NROWS, (unsigned)g_rstab.L.n);
}

/* Called on frame_worker: 100% pure-RAM (ZERO /data syscalls or disk I/O).
 * Handles 500 ms Upscaling debounce and dynamic native tab label rebuilds. */
static void revo_stab_worker_fast(void)
{
    if (!g_rstab_started)
        return;
    int deb_val = -1;
    if (revo_cfg_deb_poll(&g_revo_ups_deb, rstab_now_ms(), &deb_val))
    {
        mpad_lock();
        g_revo_ups_status = REVO_ST_APPLIED;
        rstab_apply_cfg_to_runtime(&g_revo_cfg, 1u << RCFG_UPSCALING, true);
        __atomic_store_n(&g_revo_rebuild_req, 1u, __ATOMIC_RELEASE);
        mpad_unlock();
    }
    if (g_rstab_enabled && rstab_ready() &&
        (__atomic_exchange_n(&g_revo_rebuild_req, 0u, __ATOMIC_ACQ_REL) != 0u ||
         revo_locale_resolve_lang(g_revo_cfg.language, 0) != g_rstab_lang_built))
        rstab_build_now();
}

/* Called on hk_thread every 500 ms (off frame_worker, flip thread, and UI thread):
 * handles atomic revofx.cfg save, 1 s VRR probe, 1 s WebUI merge, 2 s diag reads,
 * display-caps persistence, and 1 s revofx-status.json snapshot. */
static void revo_stab_io_poll(void)
{
    if (!g_rstab_started)
        return;

    const uint64_t now = tsc();
    /* 1. Flush dirty config atomically from native UI */
    if (__atomic_exchange_n(&g_revo_cfg_dirty, 0u, __ATOMIC_ACQ_REL) != 0u)
    {
        mpad_lock();
        const struct revo_config snap = g_revo_cfg;
        mpad_unlock();
        if (revo_cfg_save_atomic(REVO_CFG_PATH, &snap) != 0)
        {
            g_revo_ups_status = REVO_ST_SAVE_FAILED;
            __atomic_store_n(&g_revo_rebuild_req, 1u, __ATOMIC_RELEASE);
            flog(REVO_STAB_LOG, "revo_cfg: atomic save failed (%s)\n", REVO_CFG_PATH);
        }
        else if (g_revo_ups_status != REVO_ST_APPLYING && g_revo_ups_status != REVO_ST_DEFAULTS_RESTORED)
        {
            g_revo_ups_status = REVO_ST_SAVED;
            __atomic_store_n(&g_revo_rebuild_req, 1u, __ATOMIC_RELEASE);
        }
    }

    /* 1b. Refresh VRR plugin status cache once per second on hk_thread only */
    if (g_revo_vrr_poll_tsc == 0u || TSC_NS(g_revo_vrr_poll_tsc, now) >= 1000000000ull)
    {
        g_revo_vrr_poll_tsc = now;
        struct revo_vrr_status vst;
        memset(&vst, 0, sizeof(vst));
        (void)revo_vrr_probe(REVO_VRR_DIR, &vst);
        const int prev_lfc = __atomic_load_n(&g_revo_live_vrr_lfc, __ATOMIC_RELAXED);
        const int next_lfc = vst.lfc_active ? 1 : 0;
        mpad_lock();
        g_revo_vrr_cached = vst;
        mpad_unlock();
        __atomic_store_n(&g_revo_live_vrr_lfc, next_lfc, __ATOMIC_RELEASE);
        if (next_lfc != prev_lfc)
        {
            const double cur_hz = g_vblank_ticks ? (double)g_tsc_hz / (double)g_vblank_ticks : 0.0;
            revo_vrr_write_log(revo_pace_snap_hz(cur_hz));
        }
    }

    /* 2. Poll revofx.cfg once per second for edits from Phone WebUI (:6160) */
    if (g_revo_cfg_poll_tsc == 0u || TSC_NS(g_revo_cfg_poll_tsc, now) >= 1000000000ull)
    {
        g_revo_cfg_poll_tsc = now;
        struct revo_config disk;
        if (revo_cfg_load(REVO_CFG_PATH, &disk) == 1)
        {
            mpad_lock();
            const int prev_ups = g_revo_cfg.upscaling;
            const int merged = revo_cfg_merge_newer(&g_revo_cfg, &disk);
            if (merged)
            {
                const bool ups_changed = (g_revo_cfg.upscaling != prev_ups);
                if (ups_changed)
                {
                    revo_cfg_deb_request(&g_revo_ups_deb, g_revo_cfg.upscaling, rstab_now_ms());
                    g_revo_ups_status = REVO_ST_APPLYING;
                }
                rstab_apply_cfg_to_runtime(&g_revo_cfg, 0xFFFFu & ~(1u << RCFG_UPSCALING), false);
                __atomic_store_n(&g_revo_rebuild_req, 1u, __ATOMIC_RELEASE);
            }
            mpad_unlock();
        }
    }

    /* 3. Write structured status JSON snapshot every 1 s & persist display caps on change */
    if (g_revo_status_last_tsc == 0u || TSC_NS(g_revo_status_last_tsc, now) >= 1000000000ull)
    {
        g_revo_status_last_tsc = now;
        if (__atomic_load_n(&g_revo_disp_w, __ATOMIC_ACQUIRE) == 0u && g_handle >= 0)
            revo_probe_disp_res((int32_t)g_handle);
        mpad_lock();
        rstab_update_caps_from_runtime();
        const struct revo_display_caps cur_caps = g_revo_dcaps;
        mpad_unlock();
        if (g_revo_diag_poll_tsc == 0u || TSC_NS(g_revo_diag_poll_tsc, now) >= 2000000000ull)
        {
            g_revo_diag_poll_tsc = now;
            revo_stab_poll_diag_files();
        }
        const uint32_t dw = __atomic_load_n(&g_revo_disp_w, __ATOMIC_ACQUIRE);
        if (dw >= 1280u &&
            (!g_revo_dcaps_saved_ok ||
             cur_caps.current_w != g_revo_dcaps_saved.current_w ||
             cur_caps.current_h != g_revo_dcaps_saved.current_h ||
             cur_caps.current_hz != g_revo_dcaps_saved.current_hz ||
             cur_caps.has_4k60 != g_revo_dcaps_saved.has_4k60 ||
             cur_caps.has_4k120 != g_revo_dcaps_saved.has_4k120 ||
             cur_caps.has_1440p120 != g_revo_dcaps_saved.has_1440p120))
        {
            if (revo_dcaps_save_atomic(REVO_DCAPS_PATH, &cur_caps) == 0)
            {
                g_revo_dcaps_saved = cur_caps;
                g_revo_dcaps_saved_ok = 1;
            }
        }
        revo_stab_write_status();
    }
}
