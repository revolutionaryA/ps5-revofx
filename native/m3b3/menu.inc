/* RevoFX HUD and live visual controls. Based on LPZ Framegen (Lilpez, GPL-3.0).
 * Input passes through unchanged. Settings live in revo/ and the native REVO-FX tab.
 * Only the statistics bar, notices and the loading card need compositing. */
#include "menu_draw.h"
#if WF_HAVE_LENSPIC
#include "wlp_menu.h" /* #37: the lens picture card (PRIVATE pack; setup.sh stages it, never in a public cut) */
#endif
#define G6_HAS_MENU 1 /* lsfg_test.cpp: give the menu its memory at bring-up */
#if CG_HAVE
static_assert(WFC_VF_KILL == CG_VF_KILL && WFC_VF_PARAMS == CG_VF_PARAMS && WFC_VF_NOSTATE == CG_VF_NOSTATE &&
                  WFC_VF_INI1 == CG_VF_INI1,
              "wf_menu.h's car gloss flags are cargloss.inc's");
#endif
#if CG_HAVE
/* cargloss.inc's half of the car gloss rows (declared there, before this file): atomic loads, no lock, no file. base:
 * Car preset's (1 the ini's numbers); boot: the saved mode's ask word at launch (0 none) */
static void wf_cg_take(int rows[5], uint32_t *ask, int *base, uint32_t *boot)
{
    *boot = __atomic_load_n(&g_wf_live_cgboot, __ATOMIC_ACQUIRE);
    *base = __atomic_load_n(&g_wf_live_cgbase, __ATOMIC_ACQUIRE);
    *ask = __atomic_load_n(&g_wf_live_cgask, __ATOMIC_ACQUIRE);
    for (int k = 0; k < 5; k++)
        rows[k] = __atomic_load_n(&g_wf_live_cg[k], __ATOMIC_ACQUIRE);
}
#endif
/* the car gloss rows file as last written (wf_poll): the five, the mode, Car preset's base; -2 never (one write) */
static int g_cg_written[7] = {-2, -2, -2, -2, -2, -2, -2};

#define MENU_PAD_GOT (GAME_BASE + GB(0xa3ea780ull)) /* scePadReadState */
#define MB_OPTIONS 0x8u
#define MB_UP 0x10u
#define MB_RIGHT 0x20u
#define MB_DOWN 0x40u
#define MB_LEFT 0x80u
#define MB_L1 0x400u
#define MB_R1 0x800u
#define MB_TRIANGLE 0x1000u
#define MB_CIRCLE 0x2000u
#define MB_CROSS 0x4000u
#define MB_SQUARE 0x8000u /* WindyFilm: opens the WINDYFILM page from any page of the open menu (wf_menu.h) */
#define MB_TOUCHPAD 0x100000u
#define MB_L3 0x2u /* the stick clicks (ScePadButtonDataOffset: L3 0x2, R3 0x4) */
#define MB_R3 0x4u
/* the shortcut's buttons: menu_key.h's, by the Menu button row */
static_assert(MK_L1 == MB_L1 && MK_R1 == MB_R1 && MK_TOUCHPAD == MB_TOUCHPAD && MK_L3 == MB_L3 && MK_R3 == MB_R3,
              "menu_key.h's buttons are the pad's");
#define MENU_FRAME_BYTES (3840ull * 2176ull * 4ull) /* the layout menu_draw.h places its region in */

static volatile int g_ival[IT_COUNT] = {}; /* every row's value (menu_draw.h IT_*) */
static volatile bool g_menu_open = false;
static volatile int g_menu_page = 0;
static volatile int g_menu_sel = 0;
static volatile uint32_t g_menu_change = 1; /* bumped on every visible change (the menu is drawn again) */
#if G6_FSR4_F4
static volatile uint32_t g_f4k_req = 0, g_f4k_req_fg = 0, g_f4k_last_seq = 0;
static volatile uint32_t g_f4r_kit_req = 0; /* F4r: the render-switch test's presses */
static char g_f4k_last[3][160] = {"", "", ""}; /* the rows' last results: comparison, frame gen set, render-switch test */
/* F6g: the Frame gen row's layout before a press turned it OFF (1 ON, 2 ON X3, 3 ON X4): ON comes back at it */
static int g_f4fg_last_on = 1;
static uint32_t f5_gens_cap(void); /* fsr4/fsr4_f4s.inc (F5): the generated frames a real one may carry */
#endif
static uint64_t g_menu_orig_pad = 0;
static int g_menu_hook_rc = -1; /* 0 = hooked */
static volatile uint64_t g_menu_pad_calls = 0;
static volatile uint64_t g_menu_last_show = 0; /* tsc of the last frame show() put on screen that could carry it */
static uint64_t g_menu_install_t = 0;


/* Native settings and worker share short in-memory critical sections. */
static volatile int g_mpad_lock = 0;
static void mpad_lock(void)
{
    while (__atomic_exchange_n(&g_mpad_lock, 1, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause");
}
static void mpad_unlock(void)
{
    __atomic_store_n(&g_mpad_lock, 0, __ATOMIC_RELEASE);
}

/* WindyFilm (wf_menu.h): the WINDYFILM page's state, under g_mpad_lock; the worker reads films.json and writes the
 * picks (wf_load, wf_poll), the pad thread changes them in memory (wf_press) */
static wf_page g_wf = {0, {}, -1, false, WF_STR_DEF, WF_CON_DEF, WF_HDR_DEF, 0, 0, 0, "", ""};
static volatile uint32_t g_wf_changes = 0, g_wf_written = 0, g_wf_reload = 0;
static bool g_wf_ver_due = false; /* wf_load found files older than WF_FILES_VER: wf_poll writes the version after them */
static bool flag_on(const char *name)
{
    char p[96];
    snprintf(p, sizeof(p), "/data/viceFx/ps5-fg-%s", name);
    return sw_on(p); /* loop_label_inline.inc's switch cache: the worker never waits on /data */
}
static void flag_set(const char *name, bool on)
{
    char p[96];
    snprintf(p, sizeof(p), "/data/viceFx/ps5-fg-%s", name);
    sw_set(p, on); /* at once in the cache; the housekeeping thread writes it */
}
static bool menu_stats_on(void)
{
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
    const int overlay = rv_live(RS_OVERLAY);
    return overlay == REVO_OVL_TOP || overlay == REVO_OVL_BOTTOM;
#else
    return (g_ival[IT_OVERLAY] & OVL_STATS) != 0;
#endif
}
/* THE STATUS BANNER (2026-12-03): one or two short lines in the top-right corner (top left until 2026-12-04), in a picture the stats overlay's size,
 * shown whether the overlay is on or not. It says what frame generation is doing when the player has to wait:
 * starting (it takes a while after the game's world is reached), on, and a render / output change that waits for
 * the game's reset (a short hitch). Before the module is in the game nothing of ours can draw: that part is the
 * payload's notification (native/one/ps5fg.c). The menu thread sets it and draws it; the present thread only reads
 * "until". Capitals only (the overlay's font). */
static char g_note[2][40];
static volatile uint64_t g_note_t0 = 0, g_note_ns = 0; /* shown from t0 (tsc) for ns; 0: none */
static volatile uint32_t g_note_seq = 0;
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
static volatile bool g_revo_load_show = false;
static bool menu_note_explicit_on(void)
{
    const uint64_t t0 = __atomic_load_n(&g_note_t0, __ATOMIC_ACQUIRE);
    return t0 != 0 && TSC_NS(t0, tsc()) < __atomic_load_n(&g_note_ns, __ATOMIC_ACQUIRE);
}
static bool menu_note_on(void)
{
    return __atomic_load_n(&g_revo_load_show, __ATOMIC_ACQUIRE) || menu_note_explicit_on();
}
#else
static bool menu_note_on(void)
{
    const uint64_t t0 = __atomic_load_n(&g_note_t0, __ATOMIC_ACQUIRE);
    return t0 != 0 && TSC_NS(t0, tsc()) < __atomic_load_n(&g_note_ns, __ATOMIC_ACQUIRE);
}
#endif
static void menu_note(const char *l1, const char *l2, unsigned ms)
{
    snprintf(g_note[0], sizeof(g_note[0]), "%s", l1 ? l1 : "");
    snprintf(g_note[1], sizeof(g_note[1]), "%s", l2 ? l2 : "");
    __atomic_store_n(&g_note_ns, (uint64_t)ms * 1000000ull, __ATOMIC_RELEASE);
    __atomic_store_n(&g_note_t0, tsc(), __ATOMIC_RELEASE);
    g_note_seq++;
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "banner: %s%s%s (%u ms)\n", g_note[0], g_note[1][0] ? " / " : "", g_note[1], ms);
}
static bool menu_hdr_now(void)
{
#if G6_MVFG || (defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY)
    return g_fg_hdr;
#else
    return false;
#endif
}

/* ---- the console and the screen, for the presets: the console by its direct memory (as the payload tells them
 * apart, native/one/patches.inc), the screen by sceVideoOutIsOutputSupported(15) at bring-up or the measured
 * refresh ---- */
extern "C" int64_t sceKernelGetDirectMemorySize(void);
static int g_menu_model = 0; /* 0 not known, 1 base PS5, 2 PS5 Pro */
static int64_t g_menu_dms_mib = 0;
static volatile int g_hz_offered = -1; /* 120 Hz output offered: 1 yes, 0 no, -1 not asked yet */
static bool menu_screen_120(void)
{
    if (g_hz_offered > 0)
        return true;
    return g_vblank_ticks && (double)g_tsc_hz / (double)g_vblank_ticks >= 100.0;
}

/* a small file, whole (the worker); its length, -1 when it cannot be opened */
static ssize_t menu_read_file(const char *path, char *buf, size_t cap)
{
    ssize_t n = 0;
    const int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        buf[0] = 0;
        return -1;
    }
    ssize_t r;
    while (n < (ssize_t)cap - 1 && (r = read(fd, buf + n, cap - 1 - (size_t)n)) > 0)
        n += r;
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return n;
}
/* V1 (THIET-KE-VICETUNER-PORT.md 3.1) and lensview (#17, THIET-KE-LENSVIEW-1218.md 8.4): the view code's live word,
 * one writer. The word last said (written, or waiting for the next launch); at the start the Field of view pick the
 * game launched with (menu_read_values). fov_live (the worker, every poll) works out the word wanted - the lens's own
 * view's percent where it applies (wl_view.h wlv_word: its row, the lens in use's own view as f4_lens_poll published
 * it), else the Field of view row's - and writes a change while the view code went in at launch (md_fov_code_in), else
 * says it waits for the next launch. Nothing new: no write, no log */
static int menu_ups_state(void)
{
#if G6_MVVIEW
    return ul_menu_state();
#else
    return 0;
#endif
}
static bool mgg_readable(uint64_t p, uint64_t n)
{
    if (!sceKernelQueryMemoryProtection || p < 0x10000ull || p >= 0x0000800000000000ull)
        return false;
    void *start = nullptr, *end = nullptr;
    uint32_t prot = 0;
    if (sceKernelQueryMemoryProtection((void *)(uintptr_t)p, &start, &end, &prot) != 0)
        return false;
    return (prot & 1u) != 0 && (uint64_t)(uintptr_t)start <= p && p + n <= (uint64_t)(uintptr_t)end;
}
static int g_lv_said = -1; /* -1: menu_read_values has not run */
static int g_lv_said_fp = 0; /* the first-person word (live + 8) last said: 0, the game's first person as shipped */
static bool tr_writable(uint64_t p, uint64_t n); /* trainer.inc */
static void fov_live(void)
{
    const int pick = g_ival[IT_FOV];
    if (g_lv_said < 0 || pick < 0 || pick >= MD_FOV_NVALS)
        return;
    mpad_lock();
    const int row = (g_wf_caps & WF_CAP_LENS) != 0u && g_wf.lview > 0 && g_wf.lview < WLV_N ? g_wf.lview : 0;
    const int lens = wfl_live(g_wf);
    mpad_unlock();
    const int lpct = wlv_unpack_pct(__atomic_load_n(&g_wl_live_view, __ATOMIC_ACQUIRE), lens); /* 0: not baked yet */
    const bool cine = row == 1 && __atomic_load_n(&g_wf_cine_now, __ATOMIC_ACQUIRE) != 0; /* fsr4/wd_cine.h's test */
    static bool said_nosrc = false; /* CINEMATICS with no source for the camera's planes: said once a session */
    if (row == 1 && !said_nosrc && __atomic_load_n(&g_wd_subj_ok, __ATOMIC_ACQUIRE) == 0)
    {
        said_nosrc = true;
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "lens view: CINEMATICS needs the camera's planes; not read this session (no source for this game build): "
             "the Field of view row's view throughout\n");
    }
    const uint32_t want = wlv_word(row, cine, MD_FOV_PCT[pick], lpct);
    const uint32_t wfp = wlv_word_fp(row, cine, lpct); /* lensview C6: first person too where the lens applies (the PC) */
    if ((int)want == g_lv_said && (int)wfp == g_lv_said_fp)
        return;
    /* live + 8 only once the lens's own view set it or puts it back: with the row OFF the word is never touched */
    const bool fp_write = wfp != 0u || g_lv_said_fp != 0;
    g_lv_said = (int)want, g_lv_said_fp = (int)wfp;
    const uint64_t at_launch = GAME_BASE + GB(MD_FOV_VA_LAUNCH), at_live = GAME_BASE + GB(MD_FOV_VA_LIVE);
    const uint32_t launch = mgg_readable(at_launch, 4) ? *(const volatile uint32_t *)(uintptr_t)at_launch : 0u;
    char what[112];
    if (wlv_applies(row, cine, lpct))
        snprintf(what, sizeof(what), "the lens's own view: lens %d, %.2f deg on foot, %s", lens,
                 2.0 * atan((double)WLV_PLAY_TAN * want / 100.0) * 180.0 / 3.14159265358979,
                 row == 2 ? "WHOLE GAME" : "CINEMATICS on");
    else
        snprintf(what, sizeof(what), "the Field of view row%s",
                 md_fov_on(pick)       ? ""
                 : wlv_need_code(row) ? ", 100 %: as shipped (the lens's own view keeps the code at launch)"
                                      : ", 100 %: as shipped; no view code at the next launch");
    if (!md_fov_code_in(launch))
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "fov: view code not in (launch word %u): %u %% (%s) at the next launch\n", launch, want, what);
    else if (!tr_writable(at_live, fp_write ? 12 : 4))
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "fov: view code in (launch %u %%), but the live word %#x (or its + 8) is not writable: %u %% (%s) at the next "
             "launch\n",
             launch, MD_FOV_VA_LIVE, want, what);
    else
    {
        /* two aligned 32-bit stores; the code reads them each frame: live (third person), live + 8 (first person: 0
         * falls back to the launch word's + 8, 0 in our entries - the game's own) */
        *(volatile uint32_t *)(uintptr_t)at_live = want;
        char fp[48] = "";
        if (fp_write)
        {
            *(volatile uint32_t *)(uintptr_t)(at_live + 8) = wfp;
            snprintf(fp, sizeof(fp), ", first person +8 <- %u%s", wfp, wfp ? "" : " (as shipped)");
        }
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "fov: view code in (launch %u %%), live word %#x <- %u (%s)%s\n",
             launch, MD_FOV_VA_LIVE, want, what, fp);
    }
}
/* LENSFX's natural vignetting (wx_fx.h wx_tany, THIET-KE-LENSFX-1217.md 3 v1): the Field of view row's percent while the
 * view code went in at launch (md_fov_live), else 100 - for the FSR4 block (g_wf_live_fovpct); the worker, each poll */
static void wfx_fov_publish(void)
{
    const uint64_t at_launch = GAME_BASE + GB(MD_FOV_VA_LAUNCH);
    const uint32_t launch = mgg_readable(at_launch, 4) ? *(const volatile uint32_t *)(uintptr_t)at_launch : 0u;
    uint32_t word = 100u;
    if (!md_fov_live(g_ival[IT_FOV], launch, &word))
        word = 100u;
    __atomic_store_n(&g_wf_live_fovpct, (int)word, __ATOMIC_RELEASE);
}
/* ---- 120 Hz output without the PS Patch System: the call its "120 Hz forced" makes (ps-patch-system,
 * host/shellcode/user_videoout_120hz.cpp: IsOutputSupported(handle, 15) > 0, then ConfigureOutput(handle, 15), after
 * the game's sceVideoOutOpen and before each RegisterBuffers). Ours comes later: at bring-up, right before the refresh
 * is measured, and from the menu at once - whether that late call takes is what the logs say. Its error text suggests
 * the PS Patch System may also patch ShellCore for it; IsOutputSupported's answer shows that. ---- */
extern "C" int32_t sceVideoOutIsOutputSupported(int32_t handle, uint32_t request, const void *, const void *,
                                                const void *);
extern "C" int32_t sceVideoOutConfigureOutput(int32_t handle, uint32_t request, const void *, const void *, const void *);
#define MENU_OUT_120HZ 15u
static int32_t g_hz_handle = -1;
static uint64_t g_hz_remeasure_t = 0;
static int g_hz_applied = 0; /* the menu value it was last applied for */
static void measure_refresh(int32_t handle); /* loop_label_inline.inc */
/* query, and configure when asked; true when the output was configured */
static bool menu_hz_apply(int32_t handle, bool configure, const char *when)
{
    const int32_t sup = sceVideoOutIsOutputSupported(handle, MENU_OUT_120HZ, nullptr, nullptr, nullptr);
    g_hz_offered = sup > 0 ? 1 : 0; /* the presets: is this a 120 Hz screen */
    if (!configure)
    {
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "120 Hz output (%s): IsOutputSupported(%d, 15) = %#x (AUTO: not configured)\n",
             when, (int)handle, (unsigned)sup);
        return false;
    }
    if (sup <= 0)
    {
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
             "120 Hz output (%s): IsOutputSupported(%d, 15) = %#x -> not offered (the screen, or ShellCore refuses)\n",
             when, (int)handle, (unsigned)sup);
        return false;
    }
    const int32_t cfg = sceVideoOutConfigureOutput(handle, MENU_OUT_120HZ, nullptr, nullptr, nullptr);
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "120 Hz output (%s): IsOutputSupported(%d, 15) = %#x -> ConfigureOutput = %#x%s\n",
         when, (int)handle, (unsigned)sup, (unsigned)cfg, cfg == 0 ? " (ok)" : "");
    return cfg == 0;
}
/* Read the existing output once before choosing the session mode.
 * Only the full-width and full-height prefix is consumed. */
extern "C" int32_t sceVideoOutGetResolutionStatus(int32_t, void *);
static unsigned rv_before;
static unsigned rv_video_lines(int32_t handle)
{
    alignas(16) uint32_t status[64] = {};
    if (handle < 0 || sceVideoOutGetResolutionStatus(handle, status) != 0) return 0;
    return rv_signal(status[0], status[1]);
}
static void menu_hz_bringup(int32_t handle)
{
    g_hz_handle = handle;
    rv_before = rv_video_lines(handle);
    const bool want = rv_live(RS_REVOHZ) == 0 &&
        (rv_before == 1440 || (rv_before == 2160 && rv_live(RS_PREFER_HZ)));
    g_hz_applied = menu_hz_apply(handle, want, "bring-up") ? 1 : 0;
    if (g_hz_applied)
    {
        usleep(1500000); /* let the output settle before the refresh is measured */
        g_hz_remeasure_t = tsc() + NS_TO_TSC(5000000000ull); /* and once more later, in case it took longer */
    }
}

#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
/* RevoFX V2.1: trainer, lighting switch, WindyFilm, and car gloss UI stripped.
 * Preserve tr_writable (for live FOV) and minimal tr_busy_probe (for F8.5 settled-launch handshake). */
static volatile uint64_t g_tr_busy_t = 0;
struct tr_busy_probe
{
    uint64_t t0;
    const char *at;
    explicit tr_busy_probe(const char *where) : t0(tsc()), at(where) {}
    ~tr_busy_probe()
    {
        const uint64_t t1 = tsc();
        if (TSC_NS(t0, t1) >= (uint64_t)TR_BUSY_CALL_MS * 1000000ull)
            g_tr_busy_t = t1;
    }
};
static bool tr_writable(uint64_t p, uint64_t n)
{
    if (!sceKernelQueryMemoryProtection || p < 0x10000ull || p >= 0x0000800000000000ull)
        return false;
    void *start = nullptr, *end = nullptr;
    uint32_t prot = 0;
    if (sceKernelQueryMemoryProtection((void *)(uintptr_t)p, &start, &end, &prot) != 0)
        return false;
    return (prot & 3u) == 3u && (uint64_t)(uintptr_t)start <= p && p + n <= (uint64_t)(uintptr_t)end;
}
static inline void tr_spawn_caller(void) {}
static void wf_light_poll(void) {}
static void cg_row_poll(void) {}
static void tr_load(void) {}
static void tr_publish(void) {}
static void tr_poll(void) {}
static void tr_on_open(void) {}
static void tr_pad(int page, int s, uint32_t pressed) { (void)page; (void)s; (void)pressed; }
static int tr_view_val(int page, int row) { (void)page; (void)row; return 0; }
static void tc_load(void) {}
static void tc_poll(void) {}
static bool tc_row_shown(void) { return false; }
static int tc_row_rs(void) { return -1; }
static void tc_row_press(void) {}
static void tc_hold_set(bool h) { (void)h; }
#else
#include "tclight.inc" /* the lighting switch (lighting handoff 12-16, part B): its row is WORLD's Lighting (trainer.inc) */
#include "trainer.inc" /* the Trainer: the clock words, the script tick, the natives (THIET-KE-TRAINER.md) */
#include "menu_tr.inc" /* ... and its page's pad and values */
/* WINDYLIGHTING's Lighting row (wf_menu.h WF_R_LIGHT) follows tclight.inc's state - a table in this build, the store's
 * verdict - and the page is built again when it changes, as trainer.inc builds WORLD's (the worker, menu_poll) */
static void wf_light_poll(void)
{
    const int rs = tc_row_shown() ? tc_row_rs() : -1;
    const int ok = __atomic_load_n(&g_wl_live_ok, __ATOMIC_ACQUIRE); /* lens Step A's verdict greys the lens rows */
    static int ok_seen = -1;
    if (rs == g_wf_light_rs && ok == ok_seen)
        return;
    mpad_lock();
    g_wf_light_rs = rs, ok_seen = ok;
    if (g_wf_built)
        md_build_wf_page(g_wf);
    g_menu_change++;
    mpad_unlock();
}
/* ADVANCED · CARS's Glossy cars row follows the worker's mode (cargloss.inc cg_view: the chord, the mode file, the ini,
 * a failed arm) and its flags grey the rows - not while an ask of the row's is still waiting (the worker's ack is not
 * yet the row's word): the worker, each poll (FABLE-CGROWS-DESIGN.md 3) */
static void cg_row_poll(void)
{
    if ((g_wf_caps & WF_CAP_CARS) == 0u)
        return;
    uint32_t ack = 0;
    const uint32_t v = cg_view(&ack);
    const int mode = (int)(v & 3u), flags = (int)(v & (WFC_VF_KILL | WFC_VF_PARAMS | WFC_VF_NOSTATE | WFC_VF_INIS));
    mpad_lock();
    const bool waiting = ack != g_wf.cgask;
    if (!waiting && (mode != g_wf.cgmode || flags != g_wf.cgflags))
    {
        g_wf.cgmode = mode, g_wf.cgflags = flags;
        if (g_wf_built)
            md_build_wf_page(g_wf);
        g_menu_change++;
    }
    mpad_unlock();
}
#endif
#include "lookfx.inc"  /* the look tick (ViceTuner port V3): the thunk, lk_apply, the published table */
#include "menu_lk.inc" /* the LOOK & WORLD page (ViceTuner port): its pad, values and worker half */

/* ---- the game's scePadReadState, through us ---- */
typedef int32_t (*pad_read_fn)(int32_t, void *);
static int32_t menu_pad_hook(int32_t handle, void *data)
{
    antilag_on_pad_pre(handle, false);
    return ((pad_read_fn)(uintptr_t)g_menu_orig_pad)(handle, data);
}

/* ---- the pictures: rendered on the menu thread, blended by the present thread. Two of them, each double-buffered:
 * the menu (while open) and the stats overlay (while switched on). The present thread claims a picture (reading) for
 * the length of one frame copy; the menu thread converts into the other one and then swaps (front). ---- */
struct menu_pic
{
    uint16_t *cv;          /* the canvas (md_render / md_render_stats) */
    uint32_t *col[2];      /* two finished pictures in the display format (md_convert) */
    uint8_t *alpha[2];
    volatile bool hdr[2];  /* the format each was converted to */
    volatile int front;    /* the picture to show (-1: none yet) */
    volatile int reading;  /* the picture the present thread is blending from */
    volatile int kind[2];  /* F4z, the stats picture: what each was drawn as (menu_bar_kind: 0 corner, 1 / 2 the bar) */
};
static menu_pic g_spic = {nullptr, {}, {}, {}, -1, -1, {}}; /* the stats overlay: F4z's bar, or the corner one */
static menu_pic g_bpic = {nullptr, {}, {}, {}, -1, -1, {}}; /* the status banner (its own picture, the corner overlay's size) */
#if WF_HAVE_LENSPIC
static menu_pic g_cpic = {nullptr, {}, {}, {}, -1, -1, {}}; /* #37: the lens picture card (kind 0: beside the menu;
                                                              * 1: over the game's Settings tab, L3) */
static uint8_t *g_wlp_ix = nullptr; /* ... its pack's header and index (WLP_IX_BYTES of the block) */
#endif
static volatile int g_mstat_real = -1, g_mstat_gen = -1; /* fps for the status chips and the overlay; -1 measuring */
static volatile uint32_t g_mstat_seq = 0;
static uint64_t g_mstat_t = 0, g_mstat_real0 = 0, g_mstat_gen0 = 0;
static int g_mthread_rc = -99;
static bool g_malloc_failed = false;
static volatile bool g_mmem_ready = false;
static uint64_t g_mrenders = 0, g_mblends = 0, g_srenders = 0;

/* the present thread: claim the picture on show, then make sure it still is (the menu thread may have swapped) */
static int pic_claim(menu_pic &p)
{
    int f = __atomic_load_n(&p.front, __ATOMIC_SEQ_CST);
    for (;;)
    {
        __atomic_store_n(&p.reading, f, __ATOMIC_SEQ_CST);
        const int f2 = __atomic_load_n(&p.front, __ATOMIC_SEQ_CST);
        if (f2 == f)
            return f;
        f = f2;
    }
}
static void pic_release(menu_pic &p)
{
    __atomic_store_n(&p.reading, -1, __ATOMIC_SEQ_CST);
}
/* the menu thread: the picture that is not on screen, once the present thread is not blending from it */
static int pic_back(menu_pic &p)
{
    const int back = __atomic_load_n(&p.front, __ATOMIC_SEQ_CST) == 0 ? 1 : 0;
    while (__atomic_load_n(&p.reading, __ATOMIC_SEQ_CST) == back)
        usleep(200);
    return back;
}
static void pic_publish(menu_pic &p, int i, bool hdr, int kind = 0)
{
    p.hdr[i] = hdr;
    p.kind[i] = kind;
    __atomic_store_n(&p.front, i, __ATOMIC_SEQ_CST);
}
static void pic_hide(menu_pic &p)
{
    if (__atomic_load_n(&p.front, __ATOMIC_SEQ_CST) >= 0)
        __atomic_store_n(&p.front, -1, __ATOMIC_SEQ_CST); /* the next showing starts from a fresh picture */
}

/* Shared scratch for the statistics bar and loading card, each double buffered. */
#define MENU_CV_BYTES ((size_t)MB_W * MB_H * 8u)
#define STATS_COL_BYTES ((size_t)MB_TW * MD_TILE_TEXELS * 4u)
#define STATS_ALPHA_BYTES ((size_t)MB_TW * MD_TILE_TEXELS)
#define BANNER_COL_BYTES ((size_t)MS_TW * MS_TH * MD_TILE_TEXELS * 4u)
#define BANNER_ALPHA_BYTES ((size_t)MS_TW * MS_TH * MD_TILE_TEXELS)
static_assert(MENU_CV_BYTES >= (size_t)MB_W * MB_H * 8u && MENU_CV_BYTES >= (size_t)MS_W * MS_H * 8u,
              "the shared canvas holds the bar and the corner overlay");
static_assert(MB_TW >= MS_TW * MS_TH && MB_H == 128, "the corner overlay's tiles fit the bar's pictures");
#if WF_HAVE_LENSPIC
#define MENU_CARD_BYTES ((size_t)WLP_MEM_BYTES) /* #37 L2: the lens picture card, 1 984 KiB (THIET-KE-PCTAB-1217 4.4) */
#else
#define MENU_CARD_BYTES ((size_t)0)
#endif
#define MENU_MEM_BYTES (MENU_CV_BYTES + 2u * (STATS_COL_BYTES + STATS_ALPHA_BYTES + BANNER_COL_BYTES + BANNER_ALPHA_BYTES) + 64u + MENU_CARD_BYTES)
static_assert(MENU_MEM_BYTES == 6291520u + MENU_CARD_BYTES, "HUD buffers and alignment");
/* the canvas and all six pictures out of one block (every part a multiple of 64 bytes) */
static void menu_carve(void *mem)
{
    uint8_t *p = (uint8_t *)(((uintptr_t)mem + 63u) & ~(uintptr_t)63u);
    g_spic.cv = g_bpic.cv = (uint16_t *)p;
    p += MENU_CV_BYTES;
    g_spic.col[0] = (uint32_t *)p, p += STATS_COL_BYTES;
    g_spic.col[1] = (uint32_t *)p, p += STATS_COL_BYTES;
    g_spic.alpha[0] = p, p += STATS_ALPHA_BYTES;
    g_spic.alpha[1] = p, p += STATS_ALPHA_BYTES;
    g_bpic.col[0] = (uint32_t *)p, p += BANNER_COL_BYTES;
    g_bpic.col[1] = (uint32_t *)p, p += BANNER_COL_BYTES;
    g_bpic.alpha[0] = p, p += BANNER_ALPHA_BYTES;
    g_bpic.alpha[1] = p;
#if WF_HAVE_LENSPIC
    p += BANNER_ALPHA_BYTES; /* #37: the lens picture card's two pictures (the one canvas too) and its pack's index */
    g_cpic.cv = g_spic.cv;
    g_cpic.col[0] = (uint32_t *)p, p += WLP_COL_BYTES;
    g_cpic.col[1] = (uint32_t *)p, p += WLP_COL_BYTES;
    g_cpic.alpha[0] = p, p += WLP_ALPHA_BYTES;
    g_cpic.alpha[1] = p, p += WLP_ALPHA_BYTES;
    g_wlp_ix = p;
#endif
    __atomic_store_n(&g_mmem_ready, true, __ATOMIC_RELEASE); /* last: the menu thread starts from it */
}
/* bring-up (lsfg_test.cpp, its own thread, right after mvfg_init - the allocator is externally synchronized): the
 * memory from the driver's pool, CPU-mapped like LSFG's frame images (which show() reads at full speed) */
static void menu_alloc_vma(VmaAllocator allocator)
{
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = MENU_MEM_BYTES;
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo aci = {};
    aci.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
    aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE;
    VmaAllocationInfo info = {};
    const VkResult r = allocator ? vmaCreateBuffer(allocator, &bci, &aci, &buffer, &alloc, &info) : VK_ERROR_UNKNOWN;
    if (r == VK_SUCCESS && info.pMappedData)
        menu_carve(info.pMappedData);
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "menu: %llu KiB from the driver's pool -> %d (mapped %p)\n",
         (unsigned long long)(MENU_MEM_BYTES >> 10), (int)r, info.pMappedData);
}
/* the menu thread, only if bring-up had no memory for it: direct memory */
static bool menu_alloc(void)
{
    void *mem = aligned_alloc(64, MENU_MEM_BYTES);
    if (!mem)
        return false;
    menu_carve(mem);
    return true;
}

/* ---- the stats overlay's sensors: the functions the loader resolved in the game's libkernel (alloc_shared), used
 * the way PrefBar (X1NONs/PrefBar, GPL-3.0) uses them. CPU use = 100 % minus the share of each core's idle thread
 * (SceIdleCpu0..7) in the time between two samples. ---- */
static const alloc_shared *g_menu_ash = nullptr; /* lsfg_test.cpp: the loader's struct */
struct ms_ts
{
    int64_t sec, nsec;
};
struct ms_proc_stats
{
    int32_t lo_data;
    uint32_t td_tid;
    ms_ts user, sys;
};
static_assert(sizeof(ms_proc_stats) == 0x28, "sceKernelGetCpuUsage's entry is 0x28 bytes");
#define MS_MAX_THREADS 3072
static ms_proc_stats g_ms_threads[MS_MAX_THREADS];
static uint32_t g_ms_idle_tid[8];
static unsigned g_ms_idle_mask = 0;
static double g_ms_prev_idle[8];
static uint64_t g_ms_prev_t = 0;
static int g_ms_cpu_pct = -1;
static uint64_t g_ms_samples = 0;

static void stats_cpu_use(const alloc_shared *a, int32_t *rc_out, int32_t *n_out)
{
    int32_t n = MS_MAX_THREADS;
    const int32_t rc = ((int32_t(*)(ms_proc_stats *, int32_t *))a->fn_cpu_usage)(g_ms_threads, &n);
    *rc_out = rc, *n_out = n;
    if (rc != 0 || n <= 0)
        return;
    if (n > MS_MAX_THREADS)
        n = MS_MAX_THREADS;
    if (g_ms_idle_mask != 0xffu && a->fn_thread_name) /* find each core's idle thread (until all 8 are known) */
        for (int i = 0; i < n; i++)
        {
            char name[0x40] = {};
            if (((int32_t(*)(uint32_t, char *))a->fn_thread_name)(g_ms_threads[i].td_tid, name) != 0 ||
                strncmp(name, "SceIdleCpu", 10) != 0 || name[10] < '0' || name[10] > '7' || name[11])
                continue;
            const int core = name[10] - '0';
            if (!(g_ms_idle_mask & (1u << core)))
                g_ms_idle_tid[core] = g_ms_threads[i].td_tid, g_ms_idle_mask |= 1u << core;
        }
    if (!g_ms_idle_mask)
        return;
    const uint64_t now = tsc();
    double idle[8] = {};
    unsigned seen = 0;
    for (int core = 0; core < 8; core++)
        if (g_ms_idle_mask & (1u << core))
            for (int i = 0; i < n; i++)
                if (g_ms_threads[i].td_tid == g_ms_idle_tid[core])
                {
                    const ms_proc_stats &t = g_ms_threads[i];
                    idle[core] = (double)(t.user.sec + t.sys.sec) + (double)(t.user.nsec + t.sys.nsec) / 1e9;
                    seen |= 1u << core;
                    break;
                }
    g_ms_idle_mask = seen; /* a core whose idle thread vanished is looked for again */
    if (g_ms_prev_t)
    {
        const double dt = (double)TSC_NS(g_ms_prev_t, now) / 1e9;
        double busy = 0;
        int cores = 0;
        for (int core = 0; core < 8 && dt > 0.1; core++)
            if (seen & (1u << core))
            {
                double f = (idle[core] - g_ms_prev_idle[core]) / dt;
                f = f < 0 ? 0 : f > 1 ? 1 : f;
                busy += 1.0 - f, cores++;
            }
        if (cores)
            g_ms_cpu_pct = (int)(busy * 100.0 / cores + 0.5);
    }
    for (int core = 0; core < 8; core++)
        g_ms_prev_idle[core] = idle[core];
    g_ms_prev_t = now;
}

/* the readings the auto-launcher writes once a second (native/auto/ps5fg_auto.c): the sensor calls are refused inside
 * the game process (2026-11-30, 13.00: temperatures, clock and power 0x80020002, CPU use 0x8002004e, the fan duty not
 * exported there), and work from a payload process - where PrefBar calls them too */
#define SENSORS_PATH "/data/viceFx/ps5-framegen-logs/ps5-fg-sensors.txt"
static bool g_ms_inproc_dead = false; /* the in-game calls were all refused: only the launcher's file */
static bool stats_from_file(md_stats_view &v)
{
    const int fd = open(SENSORS_PATH, O_RDONLY);
    if (fd < 0)
        return false;
    char b[256];
    const ssize_t n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0)
        return false;
    b[n] = 0;
    long t = 0;
    int cc = -1, gc = -1, cp = -1, gm = -1, fp = -1, pw = -1;
    if (sscanf(b, "t=%ld cpu_c=%d gpu_c=%d cpu_pct=%d gpu_mhz=%d fan_pct=%d power_w=%d", &t, &cc, &gc, &cp, &gm, &fp,
               &pw) != 7)
        return false;
    const long now = (long)time(nullptr);
    if (now - t > 3 || t - now > 3)
        return false; /* stale: no launcher sampling (sent without it, or stopped) */
    v.cpu_c = cc, v.gpu_c = gc, v.cpu_pct = cp, v.gpu_mhz = gm, v.fan_pct = fp, v.power_w = pw;
    return true;
}

/* the same calls inside the game (other firmwares may allow them) */
static void stats_inproc(md_stats_view &v, char *why, size_t why_n)
{
    const alloc_shared *a = g_menu_ash;
    int32_t rc_ct = -1, rc_st = -1, rc_fan = -1, rc_use = -1, n_use = 0, rc_clk = -1, rc_pw = -1;
    if (a && a->fn_cpu_temp)
    {
        int t = 0;
        rc_ct = ((int32_t(*)(int *))a->fn_cpu_temp)(&t);
        if (rc_ct == 0 && t > 0 && t < 150)
            v.cpu_c = t;
    }
    if (a && a->fn_soc_temp)
    {
        int t = 0;
        rc_st = ((int32_t(*)(int, int *))a->fn_soc_temp)(0, &t);
        if (rc_st == 0 && t > 0 && t < 150)
            v.gpu_c = t;
    }
    if (a && a->fn_fan_duty)
    {
        uint16_t duty = 0;
        uint64_t chassis = 0;
        rc_fan = ((int32_t(*)(uint16_t *, uint64_t *))a->fn_fan_duty)(&duty, &chassis);
        if (rc_fan == 0 && duty <= 1024u)
            v.fan_pct = (int)(((uint32_t)duty * 100u + 512u) / 1024u); /* Q10 duty, not RPM */
    }
    if (a && a->fn_soc_clock)
    {
        uint32_t dom[32] = {};
        rc_clk = ((int32_t(*)(uint32_t *))a->fn_soc_clock)(dom);
        if (rc_clk == 0 && dom[20] >= 100u && dom[20] <= 5000u)
            v.gpu_mhz = (int)dom[20];
    }
    if (a && a->fn_soc_power)
    {
        uint32_t raw[28] = {};
        rc_pw = ((int32_t(*)(uint32_t *))a->fn_soc_power)(raw);
        uint64_t mw = 0;
        for (int lane = 0; lane < 8; lane++)
            mw += raw[lane * 3];
        if (rc_pw == 0 && mw > 0 && mw < 1000000u)
            v.power_w = (int)(mw / 1000u);
    }
    if (a && a->fn_cpu_usage)
        stats_cpu_use(a, &rc_use, &n_use);
    v.cpu_pct = g_ms_cpu_pct;
    if (rc_ct != 0 && rc_st != 0 && rc_fan != 0 && rc_use != 0 && rc_clk != 0 && rc_pw != 0)
        g_ms_inproc_dead = true;
    snprintf(why, why_n,
             "in the game: cpu temp rc %#x | soc temp rc %#x | fan rc %#x | cpu usage rc %#x n %d idle cores %#x | soc "
             "clock rc %#x | power rc %#x",
             (unsigned)rc_ct, (unsigned)rc_st, (unsigned)rc_fan, (unsigned)rc_use, n_use, g_ms_idle_mask,
             (unsigned)rc_clk, (unsigned)rc_pw);
}

static void stats_sample(md_stats_view &v)
{
    v.real_fps = g_mstat_real;
    v.total_fps = g_mstat_real >= 0 && g_mstat_gen >= 0 ? g_mstat_real + g_mstat_gen : -1;
    v.cpu_c = v.gpu_c = v.cpu_pct = v.gpu_mhz = v.fan_pct = v.power_w = -1;
    char why[256] = "from the auto-launcher's readings";
    if (!stats_from_file(v))
    {
        if (!g_ms_inproc_dead)
            stats_inproc(v, why, sizeof(why));
        else
            snprintf(why, sizeof(why), "no readings: the game process may not read the sensors, and no auto-launcher "
                                       "is writing %s", SENSORS_PATH);
    }
    if (++g_ms_samples == 3 || g_ms_samples % 600 == 0) /* at the start, then every ~10 min */
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "stats: cpu %d C %d %% | gpu %d C %d MHz | fan %d %% | power %d W (%s)\n", v.cpu_c,
             v.cpu_pct, v.gpu_c, v.gpu_mhz, v.fan_pct, v.power_w, why);
}

/* ---- F4z: the numbers of /data/viceFx/ps5-fg-status.txt for the stats bar. F4's status thread (fsr4_f4.inc) puts the values
 * it has just written there, once a second; the menu thread takes them while fresh (3 s, as OnionHEN Mod calls the
 * file stale). Two slots: the writer fills the one the reader is not on. ---- */
struct menu_bar_f4
{
    uint64_t t;                       /* tsc() when put */
    unsigned real_x100, total_x100;   /* real= / total= (base= / out= while frame generation does not present) */
    bool fg;                          /* fg=1 */
    int ups;                          /* ups=: 0 off, 1 taa, 2 fsr4, 3 fsr4full */
    int ul;                           /* ul=: 1 applying, 2 not applied */
    unsigned rin_w, rin_h, rout_w, rout_h;
    int draws, dapx;                  /* draws= / dapx= (-1: -) */
    long long prims;                  /* prims= (-1: -) */
    int papx;                         /* papx= (-1: -) */
    int gpu_pct;                      /* F5f: GPU busy % (fsr4_rstat.inc; -1: not known) - not in the status line */
    bool f5h;                         /* F5h: x4's fallback runs (the status line's dyn=x2-30) */
    int eng;                          /* eng=: 0 -, 1 mvfg (MOTION), 2 fsr3, 3 lsfg - the bar's FG */
    unsigned gens;                    /* gens= */
};
static menu_bar_f4 g_bar_f4[2];
static volatile uint32_t g_bar_f4_seq = 0; /* the slot last written: seq & 1 (0: none yet) */
static void menu_bar_f4_put(const menu_bar_f4 &v)
{
    const uint32_t s = __atomic_load_n(&g_bar_f4_seq, __ATOMIC_RELAXED) + 1u;
    g_bar_f4[s & 1u] = v;
    g_bar_f4[s & 1u].t = tsc();
    __atomic_store_n(&g_bar_f4_seq, s, __ATOMIC_RELEASE);
}
static bool menu_bar_f4_get(menu_bar_f4 &v)
{
    const uint32_t s = __atomic_load_n(&g_bar_f4_seq, __ATOMIC_ACQUIRE);
    if (!s)
        return false;
    v = g_bar_f4[s & 1u];
    if (__atomic_load_n(&g_bar_f4_seq, __ATOMIC_ACQUIRE) - s > 1u) /* written over while copied (once a second: no) */
        return false;
    return TSC_NS(v.t, tsc()) < 3000000000ull;
}
static void menu_bar_fill(md_stats_view &v)
{
    menu_bar_f4 b;
    if (menu_bar_f4_get(b))
    {
        v.f4 = true;
        v.real_x100 = b.real_x100, v.frame_x100 = b.total_x100, v.fg_on = b.fg;
        v.ups = b.ups, v.ul = b.ul;
        v.rin_w = b.rin_w, v.rin_h = b.rin_h, v.rout_w = b.rout_w, v.rout_h = b.rout_h;
        v.draws = b.draws, v.dapx = b.dapx;
        v.prims = b.prims, v.papx = b.papx;
        v.gpu_pct = b.gpu_pct;
        v.f5h = b.f5h;
        v.fg_eng = b.eng, v.fg_gens = b.gens;
    }
    v.hdr = menu_hdr_now() ? 1 : 0;
}
static bool menu_ci_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return false;
    return *a == *b;
}
static char *menu_trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = 0;
    return s;
}
/* OnionHEN Mod's game monitor bar is on at the top: /data/OnionHEN/config.ini [overlay] enabled / edge, with its
 * defaults (settings.hpp: enabled true, top) for keys it does not hold. The file says the setting, not that the bar
 * shows now. */
static bool menu_onion_bar_top(void)
{
    static char b[16384]; /* the menu thread's alone */
    const int fd = open("/data/OnionHEN/config.ini", O_RDONLY);
    if (fd < 0)
        return false;
    const ssize_t n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0)
        return false;
    b[n] = 0;
    bool in = false, enabled = true, top = true;
    for (char *l = b; l && *l;)
    {
        char *e = strchr(l, '\n');
        if (e)
            *e = 0;
        char *t = menu_trim(l);
        if (*t == '[')
            in = menu_ci_eq(t, "[overlay]");
        else if (in && *t != '#' && *t != ';')
        {
            char *eq = strchr(t, '=');
            if (eq)
            {
                *eq = 0;
                const char *k = menu_trim(t), *v = menu_trim(eq + 1);
                if (menu_ci_eq(k, "enabled"))
                    enabled = menu_ci_eq(v, "true") || menu_ci_eq(v, "yes") || menu_ci_eq(v, "on") || !strcmp(v, "1")
                                  ? true
                              : menu_ci_eq(v, "false") || menu_ci_eq(v, "no") || menu_ci_eq(v, "off") || !strcmp(v, "0")
                                  ? false
                                  : enabled;
                else if (menu_ci_eq(k, "edge"))
                    top = menu_ci_eq(v, "top") ? true : menu_ci_eq(v, "bottom") ? false : top;
            }
        }
        l = e ? e + 1 : nullptr;
    }
    return enabled && top;
}
/* where the stats picture goes: 0 the corner overlay (F4y's), 1 the bar at the top centre, 2 at the bottom centre;
 * looked at every 5 s at most, said in the log when it changes. Owner 12-16: the top unless a switch says otherwise
 * (the Overlay position row) - OnionHEN Mod's config.ini is read only for AUTO, since it says the setting, not that its
 * bar shows (12-16 the bar went to the bottom with OnionHEN Mod not running) */
static int menu_bar_kind(void)
{
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
    return rv_live(RS_OVERLAY) == REVO_OVL_BOTTOM ? 2 : 1;
#else
    static int kind = -1, said = -1;
    static uint64_t t = 0;
    const uint64_t now = tsc();
    if (kind >= 0 && TSC_NS(t, now) < 5000000000ull)
        return kind;
    t = now;
    int k, why;
    if (flag_on("statbar-old"))
        k = 0, why = 0;
    else if (flag_on("statbar-bottom"))
        k = 2, why = 2;
    else if (flag_on("statbar-auto") && menu_onion_bar_top())
        k = 2, why = 3;
    else if (flag_on("statbar-auto"))
        k = 1, why = 5;
    else
        k = 1, why = flag_on("statbar-top") ? 1 : 4;
    if (why != said)
    {
        static const char *const say[6] = {
            "OFF - the corner overlay (/data/viceFx/ps5-fg-statbar-old)",
            "OnionHEN look, 2304x128, top centre (/data/viceFx/ps5-fg-statbar-top)",
            "OnionHEN look, 2304x128, bottom centre (/data/viceFx/ps5-fg-statbar-bottom)",
            "OnionHEN look, 2304x128, bottom centre (AUTO: OnionHEN Mod's config.ini sets its bar on at the top)",
            "OnionHEN look, 2304x128, top centre (the default)",
            "OnionHEN look, 2304x128, top centre (AUTO: OnionHEN Mod's bar is not set to the top)"};
        flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "stats bar: %s\n", say[why]);
        said = why;
    }
    kind = k;
    return k;
#endif
}

#if WF_HAVE_LENSPIC
/* #37 L2 (THIET-KE-PCTAB-1217 4.5): the lens picture card left of the panel while the cursor is on one of the
 * WindyFilm pages' pictured rows (wlp_menu.h wlp_row_kind) and /data/viceFx/ps5-fg-lens/pictures.wlp is there; no pack, no
 * card. Read on this thread, never a game thread, once the pick has rested 150 ms (the card on show stays until then):
 * not on the worker, whose poll runs every 500 ms after a frame's work (too late for the rest; a read there would sit
 * on the frame path), while here a read holds up no frame (as mgg_write_pending's write). The pictures pass through
 * the one canvas (wlp_menu.h WLP_CV_*), read, drawn and converted in one go, as the stats pictures are. */
/* L3 (4.6): the same card over the game's Settings tab while the ViceFX menu is closed, for the row under the game's
 * cursor (stab.inc stab_card_kind_now: the about text the game asked last, the pool's hide rule), at tiles (22, 11) -
 * an assumption until probe K5 (wlp_menu.h WLP_TAB_*) */
#if !defined(REVO_QUALITY_ONLY) || !REVO_QUALITY_ONLY
static int stab_card_kind_now(void); /* stab.inc, included right after this file */
#else
static inline int stab_card_kind_now(void) { return -1; }
#endif
static void card_step(bool open, bool hdr)
{
    static wlp_file f;
    static wlp_rest rest = {};
    static wlp_card shown = {};
    static int shown_hdr = -1, shown_place = 0;
    static uint64_t t0 = 0;
    if (!t0)
        t0 = tsc();
    const uint64_t ns = TSC_NS(t0, tsc());
    const bool mem = __atomic_load_n(&g_mmem_ready, __ATOMIC_ACQUIRE) && g_cpic.cv && g_wlp_ix;
    const int page = g_menu_page, id = wf_row_id(page, g_menu_sel);
    /* where (its menu_pic kind): 0 beside the open menu, for its WindyFilm rows; 1 over the game's tab, menu closed */
    const int place = open ? 0 : 1;
    int kind = -1;
    if (mem && (g_wf_caps & WF_CAP_LENSPIC) != 0u)
        kind = open ? (wf_page_is_wf(page) ? wlp_row_kind(id) : -1) : stab_card_kind_now();
    if (place != shown_place) /* the menu opened or closed: the card on show goes at once, the other place waits its rest */
    {
        pic_hide(g_cpic), shown = wlp_card{}, shown_hdr = -1, rest = wlp_rest{};
        shown_place = place;
    }
    wlp_card want = {};
    if (kind >= 0)
    {
        if (wlp_file_poll(f, WLP_FILE, g_wlp_ix, ns)) /* came or went: one line (no lens name or number in it) */
        {
            if (f.p.ix)
                flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
                     "lens picture card: " WLP_FILE " read (%u lenses, %u named photographs, %llu bytes)\n", f.p.n_lens,
                     f.p.n_named, (unsigned long long)f.p.size);
            else
                flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "lens picture card: " WLP_FILE ": %s\n",
                     f.why ? f.why : "not read");
        }
        mpad_lock(); /* g_wf: the worker rewrites the lens lists under it */
        want = wlp_want(g_wf_caps, kind, g_wf, f.p);
        mpad_unlock();
    }
    wlp_card c = shown;
    switch (wlp_rest_step(rest, want, ns))
    {
    case WLP_HIDE:
        pic_hide(g_cpic), shown = wlp_card{}, shown_hdr = -1;
        return;
    case WLP_HOLD: /* the card on show stays: drawn again only for a new format */
        if (!shown.big || shown_hdr == (int)hdr)
            return;
        break;
    default: /* WLP_SHOW */
        if (wlp_same(shown, rest.want) && shown_hdr == (int)hdr)
            return;
        c = rest.want;
        break;
    }
    shown = c, shown_hdr = (int)hdr; /* a card that cannot be read is not tried again until another one is wanted */
    uint8_t *const b = (uint8_t *)g_cpic.cv;
    if (!wlp_file_card(WLP_FILE, c, b + WLP_CV_BIG, b + WLP_CV_CORNER))
    {
        pic_hide(g_cpic);
        return;
    }
    char caption[96];
    mpad_lock();
    wlp_caption_of(caption, sizeof(caption), g_wf, c.lens);
    mpad_unlock();
    wlp_draw_card(g_cpic.cv, c.corner != 0u, caption);
    const int back = pic_back(g_cpic);
    md_convert(g_cpic.cv, g_cpic.col[back], g_cpic.alpha[back], hdr, WLP_W, WLP_H);
    pic_publish(g_cpic, back, hdr, place);
}
#endif

/* the Language row's pick (menu_lang.h). The menu's thread: it is the one that draws the texts, and it may wait on /data
 * (the pack is read once a session, at the first CHINESE; a failed read is tried again at the next pick) */
#define LANG_FILE "/data/viceFx/ps5-fg-lang/zh-Hans.bin"
static void lang_step(void)
{
    static int applied = 0;
    const int want = g_ival[IT_LANG] == 1 ? 1 : 0;
    if (want == applied)
        return;
    applied = want;
    const char *bad = nullptr;
    if (want && !g_lang.h)
    {
        const int fd = open(LANG_FILE, O_RDONLY);
        bad = fd < 0 ? "not there" : lang_read(fd, g_lang);
        if (fd >= 0)
            close(fd);
    }
    __atomic_store_n(&g_lang_on, want && !bad ? 1 : 0, __ATOMIC_RELEASE);
    g_lang_bad = bad ? 1 : 0;
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "menu: language %s%s%s\n", want ? "Chinese (" LANG_FILE ")" : "English",
         bad ? " NOT used, the menu stays English: " : "", bad ? bad : "");

}

static void *menu_thread(void *arg)
{
    (void)arg;
    uint32_t s_drawn_stat = 0;
    int s_drawn_hdr = -1;
    uint64_t s_drawn_t = 0;
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
    uint64_t load_start = 0, done_at = 0, revo_load_last_draw = 0;
    uint32_t revo_load_tick = 0;
    int prior_phase = -1;
#endif
    for (;;)
    {
        lang_step();
        const uint64_t at = tsc();
        const int phase = __atomic_load_n(&g_revo_load_phase, __ATOMIC_ACQUIRE);
        if (phase != prior_phase) {
            if (phase <= 1) load_start = at, done_at = 0;
            else done_at = at;
            prior_phase = phase;
        }
        const bool showing = rv_live(RS_LOADING) && rv_live(RS_UPSCALER) <= RV_SOLIZ &&
            (done_at ? TSC_NS(done_at, at) < 2500000000ull : TSC_NS(load_start, at) < 45000000000ull);
        __atomic_store_n(&g_revo_load_show, showing, __ATOMIC_RELEASE);
        const bool note = menu_note_on();
        const bool stats = menu_stats_on();
        static uint32_t b_drawn_seq = 0;
        static int b_drawn_hdr = -1;
        if (!stats)
            pic_hide(g_spic), s_drawn_hdr = -1;
        if (!note)
            pic_hide(g_bpic), b_drawn_hdr = -1;
#if WF_HAVE_LENSPIC
        card_step(false, menu_hdr_now()); /* #37: the lens picture card - beside the menu, or (L3) over the game's
                                            Settings tab while the menu is closed; here, before the idle wait */
#endif
        if (!stats && !note)
        {
            usleep(20000);
            continue;
        }
        if (!__atomic_load_n(&g_mmem_ready, __ATOMIC_ACQUIRE))
        {
            const bool first = !g_malloc_failed;
            const bool ok = first && menu_alloc();
            if (first) /* one line, not one per opening */
                flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt", "menu: picture buffers %s\n",
                     ok ? "from direct memory" : "NOT allocated (no pool memory at bring-up, no direct memory): menu off");
            if (!ok)
            {
                g_malloc_failed = true;
                usleep(20000);
                continue;
            }
        }
        const bool hdr = menu_hdr_now();
        /* the stats overlay: once a second (new fps, new readings), or when the format changes */
        const uint32_t st = g_mstat_seq;
        const uint64_t now = tsc();
        /* the status banner: explicit note takes priority; otherwise RevoFX animated loading card while active */
#if defined(REVO_QUALITY_ONLY) && REVO_QUALITY_ONLY
        const bool exp_note = menu_note_explicit_on();
        const bool load_card = !exp_note && __atomic_load_n(&g_revo_load_show, __ATOMIC_ACQUIRE);
        if (load_card && (__atomic_load_n(&g_bpic.front, __ATOMIC_SEQ_CST) < 0 ||
                          (int)hdr != b_drawn_hdr || TSC_NS(revo_load_last_draw, now) >= 80000000ull))
        {
            md_revo_load ld = {};
            ld.phase = __atomic_load_n(&g_revo_load_phase, __ATOMIC_ACQUIRE);
            ld.step = __atomic_load_n(&g_revo_load_step, __ATOMIC_RELAXED);
            ld.total = __atomic_load_n(&g_revo_load_total, __ATOMIC_RELAXED);
            ld.family = __atomic_load_n(&g_revo_load_fam, __ATOMIC_RELAXED);
            ld.tick = revo_load_tick++;
            md_render_revo_load(g_bpic.cv, ld);
            const int back = pic_back(g_bpic);
            md_convert(g_bpic.cv, g_bpic.col[back], g_bpic.alpha[back], hdr, MS_W, MS_H);
            pic_publish(g_bpic, back, hdr);
            b_drawn_seq = g_note_seq - 1u; /* force redraw if an explicit note replaces it later */
            b_drawn_hdr = hdr;
            revo_load_last_draw = now;
        }
        else if (exp_note && (__atomic_load_n(&g_bpic.front, __ATOMIC_SEQ_CST) < 0 || g_note_seq != b_drawn_seq ||
                              (int)hdr != b_drawn_hdr))
        {
            md_stats_view bv = {};
            bv.rows = false, bv.right = true, bv.note1 = g_note[0], bv.note2 = g_note[1];
            md_render_stats(g_bpic.cv, bv);
            const int back = pic_back(g_bpic);
            md_convert(g_bpic.cv, g_bpic.col[back], g_bpic.alpha[back], hdr, MS_W, MS_H);
            pic_publish(g_bpic, back, hdr);
            b_drawn_seq = g_note_seq, b_drawn_hdr = hdr;
        }
#else
        if (note && (__atomic_load_n(&g_bpic.front, __ATOMIC_SEQ_CST) < 0 || g_note_seq != b_drawn_seq ||
                     (int)hdr != b_drawn_hdr))
        {
            md_stats_view bv = {};
            bv.rows = false, bv.right = true, bv.note1 = g_note[0], bv.note2 = g_note[1];
            md_render_stats(g_bpic.cv, bv);
            const int back = pic_back(g_bpic);
            md_convert(g_bpic.cv, g_bpic.col[back], g_bpic.alpha[back], hdr, MS_W, MS_H);
            pic_publish(g_bpic, back, hdr);
            b_drawn_seq = g_note_seq, b_drawn_hdr = hdr;
        }
#endif
        static int s_drawn_kind = -1;
        const int kind = stats ? menu_bar_kind() : s_drawn_kind; /* F4z: the bar (1 top, 2 bottom) or the corner (0) */
        if (stats && (__atomic_load_n(&g_spic.front, __ATOMIC_SEQ_CST) < 0 || st != s_drawn_stat ||
                      (int)hdr != s_drawn_hdr || TSC_NS(s_drawn_t, now) >= 1000000000ull || kind != s_drawn_kind))
        {
            md_stats_view sv = {};
            stats_sample(sv);
            uint32_t w = MS_W, h = MS_H;
            if (kind)
            {
                menu_bar_fill(sv);
                sv.bottom = kind == 2;
                (void)md_render_bar(g_spic.cv, sv);
                w = MB_W, h = MB_H;
            }
            else
                md_render_stats(g_spic.cv, sv);
            const int back = pic_back(g_spic);
            md_convert(g_spic.cv, g_spic.col[back], g_spic.alpha[back], hdr, w, h);
            pic_publish(g_spic, back, hdr, kind);
            s_drawn_stat = st, s_drawn_hdr = hdr, s_drawn_t = now, s_drawn_kind = kind;
            g_srenders++;
        }
        usleep(20000);
    }
    return nullptr;
}

/* the layers blended into the frame menu_frame_copy last copied: bit 0 the menu, bit 1 the stats overlay, bit 2 the
 * banner (F4v's manifest: what its screenshot really holds - none on a frame whose picture was not ready yet); bit 3
 * the lens picture card (#37; F4v reads bits 0-2 only) */
static uint32_t g_menu_last_layers = 0;
/* the present thread (show()): the frame into our display buffer - with the menu and / or the stats overlay
 * blended in */
static void menu_frame_copy(void *dst, const void *src, size_t bytes, bool gpu_src)
{
    if (bytes != MENU_FRAME_BYTES)
    {
        g_menu_last_layers = 0;
        frame_copy(dst, src, bytes, gpu_src);
        return;
    }
    g_menu_last_show = tsc();
    const bool hdr = menu_hdr_now();
    md_layer ly[4];
    int n = 0;
    uint32_t layers = 0;
    bool stats_claimed = false, banner_claimed = false;
    const bool stats_on = menu_stats_on();
    if (stats_on)
    {
        const int f = pic_claim(g_spic);
        stats_claimed = true;
        if (f >= 0 && g_spic.hdr[f] == hdr)
        {
            const int k = g_spic.kind[f]; /* F4z: the bar's one tile row (top or bottom centre), or the corner */
            ly[n++] = k ? md_layer{MB_TX0, k == 2 ? MB_TY_BOTTOM : MB_TY_TOP, MB_TW, 1u, g_spic.col[f], g_spic.alpha[f], hdr}
                        : md_layer{MS_TX0, MS_TY0, MS_TW, MS_TH, g_spic.col[f], g_spic.alpha[f], hdr};
            layers |= 2u;
        }
    }
    if (menu_note_on()) /* the banner: top right (the stats overlay keeps the top left) */
    {
        const int f = pic_claim(g_bpic);
        banner_claimed = true;
        if (f >= 0 && g_bpic.hdr[f] == hdr)
        {
            ly[n++] = md_layer{MS_BTX0, MS_TY0, MS_TW, MS_TH, g_bpic.col[f], g_bpic.alpha[f], hdr};
            layers |= 4u;
        }
    }
#if WF_HAVE_LENSPIC
    bool card_claimed = false;
    if (__atomic_load_n(&g_cpic.front, __ATOMIC_SEQ_CST) >= 0) /* #37: the lens picture card */
    {
        const int f = pic_claim(g_cpic);
        card_claimed = true;
        /* kind 0 left of the panel; 1 (L3) over the game's Settings tab, on the menu's tiles: never with the menu */
        const bool tab = f >= 0 && g_cpic.kind[f] == 1;
        if (f >= 0 && g_cpic.hdr[f] == hdr && (!tab || ((layers & 1u) == 0u && !g_menu_open)))
        {
            ly[n++] = tab ? md_layer{WLP_TAB_TX0, WLP_TAB_TY0, WLP_TW, WLP_TH, g_cpic.col[f], g_cpic.alpha[f], hdr}
                          : md_layer{WLP_TX0, WLP_TY0, WLP_TW, WLP_TH, g_cpic.col[f], g_cpic.alpha[f], hdr};
            layers |= 8u;
        }
    }
#endif
    g_menu_last_layers = layers;
    if (!n)
        frame_copy(dst, src, bytes, gpu_src); /* nothing to blend (yet): the next frame has it */
    else
    {
        const uint64_t t0 = tsc();
        if (gpu_src) /* as frame_copy: drop the source's CPU-cached lines first */
        {
            ps5vk_flush_cpu_cache_nofence(src, bytes);
            _mm_mfence();
        }
        const uint64_t t1 = tsc();
        md_copy_frame(dst, src, bytes, ly, n);
        const uint64_t t2 = tsc();
        g_flush_ns += TSC_NS(t0, t1);
        g_ntcopy_ns += TSC_NS(t1, t2);
        g_copies++;
        g_mblends++;
    }
    if (stats_claimed)
        pic_release(g_spic);
    if (banner_claimed)
        pic_release(g_bpic);
#if WF_HAVE_LENSPIC
    if (card_claimed)
        pic_release(g_cpic);
#endif
}

/* the present thread, every shown frame: real and generated fps, once a second (while the menu, the overlay or the
 * banner shows them) */
static void menu_status(uint64_t real_flips, uint64_t gen_shown)
{
    if (!menu_stats_on() && !menu_note_on()) /* the banner needs them too: "FRAME GEN ON" waits for them */
    {
        g_mstat_t = 0;
        g_mstat_real = g_mstat_gen = -1;
        return;
    }
    const uint64_t now = tsc();
    if (!g_mstat_t)
    {
        g_mstat_t = now, g_mstat_real0 = real_flips, g_mstat_gen0 = gen_shown;
        return;
    }
    const uint64_t ns = TSC_NS(g_mstat_t, now);
    if (ns > 3000000000ull) /* not called for a while (Mode OFF's direct flips, #186; a pause): start a new second */
    {
        g_mstat_t = now, g_mstat_real0 = real_flips, g_mstat_gen0 = gen_shown;
        return;
    }
    if (ns < 1000000000ull)
        return;
    const double s = (double)ns / 1e9;
    g_mstat_real = (int)((double)(real_flips - g_mstat_real0) / s + 0.5);
    g_mstat_gen = (int)((double)(gen_shown - g_mstat_gen0) / s + 0.5);
    g_mstat_seq++;
    g_mstat_t = now, g_mstat_real0 = real_flips, g_mstat_gen0 = gen_shown;
}

/* the worker thread, once: hook the pad (the .got is RELRO: lifted for the store, as for SetFlip), start the menu
 * thread */
alignas(0x4000) static uint8_t g_menu_stack[256u * 1024u];
#include "revo/native.inc"
static void menu_install(void)
{
    lk_load();
    g_ival[IT_MODE] = MODE_30_60;
    g_ival[IT_ULKEEP] = 1;
    g_ival[IT_F4TAA] = 1;
    rv_update_controls();
    g_lv_said = MD_FOV_PCT[g_ival[IT_FOV]];
    md_init_tiling();
    g_menu_install_t = tsc();
    const uint64_t cur = *(volatile uint64_t *)(uintptr_t)MENU_PAD_GOT;
    if (!cur || (cur >= GAME_BASE && cur < GAME_BASE + GB(0xe7c8000ull)))
    {
        g_menu_hook_rc = 1; /* not a library address: leave it */
    }
    else
    {
        g_menu_orig_pad = cur;
        const uint64_t page = MENU_PAD_GOT & ~0x3fffull;
        if (mprotect((void *)(uintptr_t)page, 0x4000, 0x3) != 0)
            g_menu_hook_rc = 2;
        else
        {
            *(volatile uint64_t *)(uintptr_t)MENU_PAD_GOT = (uint64_t)(uintptr_t)&menu_pad_hook;
            mprotect((void *)(uintptr_t)page, 0x4000, 0x1);
            g_menu_hook_rc = 0;
        }
    }
    {
        pthread_attr_t attr;
        pthread_t th = {};
        if (pthread_attr_init(&attr) == 0)
        {
            if (pthread_attr_setstack(&attr, g_menu_stack, sizeof(g_menu_stack)) == 0)
                g_mthread_rc = pthread_create(&th, &attr, menu_thread, nullptr);
            pthread_attr_destroy(&attr);
        }
    }
    flog("/data/viceFx/ps5-framegen-logs/ps5-worker.txt",
         "RevoFX: HUD thread %d, input timing %d\n", g_mthread_rc, g_menu_hook_rc);
}

static void menu_poll(void)
{
#if !defined(REVO_QUALITY_ONLY) || !REVO_QUALITY_ONLY
    tr_poll(); /* the Trainer (trainer.inc): the clock words, the tick's commands and log, its page */
#endif
    lk_poll(); /* RevoFX V2.1: live Vignette / CA / Film Grain + F8.5 settled-launch handshake */
#if !defined(REVO_QUALITY_ONLY) || !REVO_QUALITY_ONLY
    tc_poll(); /* the lighting switch (tclight.inc): a press at once, else a look every 5 s (writes when the row asks) */
    wf_poll(); /* WINDYFILM (wf_menu.h): the picks to their files; films.json again when the page opened without it */
#endif
    fov_live(); /* V1 + lensview #17: the view code's live word, at once while the code is in */
    wfx_fov_publish(); /* LENSFX: the Field of view row's percent, for natural vignetting */
#if !defined(REVO_QUALITY_ONLY) || !REVO_QUALITY_ONLY
    wf_light_poll(); /* WINDYLIGHTING's Lighting row: tclight.inc's state after tc_poll's look */
    cg_row_poll();   /* ADVANCED · CARS's Glossy cars row: the worker's mode (cargloss.inc) */
#else
    /* RevoFX V2.2: lightweight VRAM budget warning banner (read-only: NEVER auto-downgrades). */
    {
        static uint64_t s_bw_poll_t = 0, s_bw_last_warn_t = 0;
        const uint64_t bnow = tsc();
        if (s_bw_poll_t == 0 || TSC_NS(s_bw_poll_t, bnow) >= 2000000000ull)
        {
            s_bw_poll_t = bnow;
            char bbuf[192];
            const ssize_t bn = menu_read_file("/data/viceFx/ps5-framegen-logs/ps5-revo-budget.txt", bbuf, sizeof(bbuf) - 1);
            if (bn > 0)
            {
                bbuf[bn] = '\0';
                unsigned pct = 0, refused = 0, warn = 0;
                const char *pp = strstr(bbuf, "pct=");
                const char *pr = strstr(bbuf, "refused=");
                const char *pw = strstr(bbuf, "warn=");
                if (pp)
                    pct = (unsigned)strtoul(pp + 4, nullptr, 10);
                if (pr)
                    refused = (unsigned)strtoul(pr + 8, nullptr, 10);
                if (pw)
                    warn = (unsigned)strtoul(pw + 5, nullptr, 10);
                if (warn && (s_bw_last_warn_t == 0 || TSC_NS(s_bw_last_warn_t, bnow) >= 60000000000ull))
                {
                    s_bw_last_warn_t = bnow;
                    char l2[40];
                    if (refused > 0)
                        snprintf(l2, sizeof(l2), "REFUSED:%u", refused);
                    else
                        snprintf(l2, sizeof(l2), "%u%% USED", pct);
                    menu_note("VRAM WARNING", l2, 5000);
                }
            }
        }
    }
#endif
}
