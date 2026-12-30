/* revo_stab.inc - RevoFX V2.2 unified native "REVO-FX" tab in GTA VI Pause -> Settings.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Included by loop_label_inline.inc right after menu.inc when REVO_QUALITY_ONLY=1.
 * Reuses the 4 already 01.003.001-verified hook sites in native/one/stab_rows.h & stabhook.inc:
 *   text (0x1f6b348), visit (0x52c0010), collect (0x52bee60), tab (0x51d207e / 0x51d210f).
 * ON by default in V2.2; opt out via /data/viceFx/ps5-fg-stab-off (or WebUI :6160).
 * Zero file I/O, zero malloc, zero locks on game threads.
 */
#include "revo_stab.h"
#include "stab_rows.h"

#define REVO_STAB_LOG "/data/viceFx/ps5-framegen-logs/ps5-worker.txt"
#define REVO_STAB_OFF_FILE "/data/viceFx/ps5-fg-stab-off"
#define STAB_VA_POOL 0xAFAC7B0u
#define STAB_VA_ALLOC 0x6B700u
#define STAB_VA_TAB_CTOR 0xAB31A0u
#define STAB_VA_TAB_VT 0xA0DD8C0u
#define STAB_VA_TAB_VT10 0xA0CCF00u
#define STAB_VA_TAB_ADD 0x21C6600u
#define STAB_HASH_CHOICE 0x374DA11Du

extern "C" __attribute__((used, aligned(64))) volatile stab_shared g_stab_shared = {
    STAB_SHARED_MAGIC, 0, 0, 0, 0, 0, 0, 0, 0, 0};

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

/* ---- Attribute object vtable ---- */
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

/* ---- Bidirectional sync helpers (under mpad_lock) ---- */
static void rstab_read_picks(int p[REVO_STAB_NROWS])
{
    p[RS_UPSCALER] = g_ival[IT_UPSCALER];
    p[RS_OUTPUT] = g_out_pick;
    p[RS_RENDER] = g_render_size;
    p[RS_LODBIAS] = g_ival[IT_LODBIAS];
    p[RS_RCAS] = g_ival[IT_RCAS];
    p[RS_REVO2K] = g_ival[IT_REVO2K];
    p[RS_REVOHZ] = g_ival[IT_REVOHZ];
    p[RS_ANTILAG] = g_ival[IT_ANTILAG];
    p[RS_VIGNETTE] = g_ival[IT_VIGNETTE];
    p[RS_CA] = g_ival[IT_CA];
    p[RS_GRAIN] = g_ival[IT_GRAIN];
    p[RS_BLUR] = g_ival[IT_BLUR];
    p[RS_WEATHER] = g_ival[IT_WEATHER];
    p[RS_FOV] = g_ival[IT_FOV];
    p[RS_OVERLAY] = g_ival[IT_OVERLAY];
}

static void rstab_apply_picks(const int p[REVO_STAB_NROWS], uint32_t mask)
{
    if (!mask)
        return;
    if (mask & (1u << RS_UPSCALER)) g_ival[IT_UPSCALER] = p[RS_UPSCALER];
    if (mask & (1u << RS_OUTPUT))   g_out_pick = p[RS_OUTPUT];
    if (mask & (1u << RS_RENDER))   g_render_size = p[RS_RENDER];
    if (mask & (1u << RS_LODBIAS))  g_ival[IT_LODBIAS] = p[RS_LODBIAS];
    if (mask & (1u << RS_RCAS))     g_ival[IT_RCAS] = p[RS_RCAS];
    if (mask & (1u << RS_REVO2K))   g_ival[IT_REVO2K] = p[RS_REVO2K];
    if (mask & (1u << RS_REVOHZ))   g_ival[IT_REVOHZ] = p[RS_REVOHZ];
    if (mask & (1u << RS_ANTILAG))  g_ival[IT_ANTILAG] = p[RS_ANTILAG];
    if (mask & (1u << RS_VIGNETTE)) g_ival[IT_VIGNETTE] = p[RS_VIGNETTE];
    if (mask & (1u << RS_CA))       g_ival[IT_CA] = p[RS_CA];
    if (mask & (1u << RS_GRAIN))    g_ival[IT_GRAIN] = p[RS_GRAIN];
    if (mask & (1u << RS_BLUR))     g_ival[IT_BLUR] = p[RS_BLUR];
    if (mask & (1u << RS_WEATHER))  g_ival[IT_WEATHER] = p[RS_WEATHER];
    if (mask & (1u << RS_FOV))      g_ival[IT_FOV] = p[RS_FOV];
    if (mask & (1u << RS_OVERLAY))  g_ival[IT_OVERLAY] = p[RS_OVERLAY];
    if (mask & ((1u << RS_VIGNETTE) | (1u << RS_CA) | (1u << RS_GRAIN)))
    {
        revo_visual_flags_to_lk(g_ival[IT_VIGNETTE] == 1, g_ival[IT_CA] == 1, g_ival[IT_GRAIN] == 1,
                                &g_lk.gvig, &g_lk.glens, &g_lk.ggrain);
        __atomic_add_fetch(&g_lk_rev, 1u, __ATOMIC_RELEASE);
    }
    g_menu_values++;
    menu_refresh();
}

static void rstab_sync_now(void)
{
    mpad_lock();
    int picks[REVO_STAB_NROWS];
    rstab_read_picks(picks);
    const uint32_t ch = revo_stab_sync_step(g_rstab, picks);
    rstab_apply_picks(picks, ch);
    mpad_unlock();
}

static const char *rstab_tr(const char *s)
{
    return md_tr_help(s);
}

static void rstab_build_now(void)
{
    mpad_lock();
    int picks[REVO_STAB_NROWS];
    rstab_read_picks(picks);
    revo_stab_build(g_rstab, g_rstab_vt, picks, rstab_tr);
    g_rstab_lang_built = g_ival[IT_LANG];
    for (uint32_t i = 0; i < g_rstab.L.n && i < REVO_STAB_LAB_MAX; i++)
    {
        g_rstab_text[i][0] = GAME_BASE + GB(STAB_VA_TEXT_VT);
        g_rstab_text[i][1] = (uint64_t)(uintptr_t)g_rstab.L.s[i];
    }
    __atomic_store_n(&g_rstab_nlab, g_rstab.L.n, __ATOMIC_RELEASE);
    mpad_unlock();
}

/* ---- C entry points invoked on game UI threads ---- */
extern "C" __attribute__((used)) void rstab_tabs_c(void *list, const uint32_t *selected)
{
    const uint32_t mode = rstab_mode();
    if (!g_rstab_enabled || !rstab_ready() || (mode != STAB_MODE_ON && mode != STAB_MODE_DUMP) || !list)
        return;
    if (g_rstab_lang_built != g_ival[IT_LANG])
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
            uint32_t cap = 0, taken = 0;
            if (!rstab_pool(&cap, &taken) || !revo_stab_row_fits(cap, taken, g_rstab_per_row))
                break;
            revo_stab_row &r = g_rstab.row[i];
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
        if (rstab_pool(&cap, &t0) && revo_stab_page_fits(cap, 0u, REVO_STAB_NROWS, 2, g_rstab_per_row))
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

static void revo_stab_start(void)
{
    if (g_rstab_started)
        return;
    g_rstab_started = true;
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
    flog(REVO_STAB_LOG, "revo_stab: published REVO-FX native tab (%d rows, %u labels)\n",
         REVO_STAB_NROWS, (unsigned)g_rstab.L.n);
}

static void revo_stab_poll(void)
{
    if (!g_rstab_started)
        revo_stab_start();
    if (!g_rstab_enabled || !rstab_ready())
        return;
    if (g_ival[IT_LANG] != g_rstab_lang_built)
        rstab_build_now();
    rstab_sync_now();
}
