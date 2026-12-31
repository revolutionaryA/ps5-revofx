/* SPDX-License-Identifier: GPL-3.0-or-later
 * Settings shared with the resident through a single outstanding delta.
 * Never hold the native-page lock across filesystem or renderer work. */
static void rv_native_io(void)
{
    static unsigned stalls;
    static rv_record last = rv_initial();
    rv_record disk = rv_initial();
    const int loaded = rv_read(RV_ROOT, RV_CONFIG, &disk);
    /* Preserve live settings through transient read failures. A corrupt first
     * launch can still be recovered by resetting from the native page. */
    if (loaded == 1) last = disk;
    else disk = last;
    rv_record request = disk;
    mpad_lock();
    if (rv_waiting && disk.ack != rv_waiting) {
        mpad_unlock();
        if (++stalls >= 12) __atomic_store_n(&rv_save_error, 1, __ATOMIC_RELEASE);
        return;
    }
    stalls = 0;
    rv_waiting = 0;
    rv_merge(&rv_requested, &disk.values, RV_FIELDS & ~rv_dirty);
    request.values = rv_requested;
    request.fields = rv_dirty;
    rv_dirty = 0;
    mpad_unlock();
    if (!request.fields) {
        __atomic_store_n(&rv_save_error, loaded < 0, __ATOMIC_RELEASE);
        return;
    }
    if (++request.ack == 0) ++request.ack;
    const bool sent = rv_publish(RV_ROOT, RV_REQUEST, request);
    mpad_lock();
    if (sent) rv_waiting = request.ack;
    else rv_dirty |= request.fields;
    mpad_unlock();
    __atomic_store_n(&rv_save_error, sent ? 0 : 1, __ATOMIC_RELEASE);
}

static uint32_t rv_update_controls()
{
    static bool initialized;
    static int error;
    const int failed = __atomic_load_n(&rv_save_error, __ATOMIC_ACQUIRE);
    if (failed && !error) menu_note("SETTINGS NOT SAVED", "CHECK RESIDENT", 4000);
    error = failed;
    mpad_lock();
    const rv_values requested = rv_requested;
    const uint32_t changes = rv_step(&rv_app, requested, tsc() / (g_tsc_hz / 1000ull));
    if (!initialized || changes) {
        initialized = true;
        const uint8_t *v = rv_app.live.v;
        const int up[] = {UPS_FSR4FULL, UPS_FSR4FULL, UPS_FSR4, UPS_TAA, UPS_OFF};
        g_ival[IT_UPSCALER] = up[v[RS_UPSCALER]];
        g_ival[IT_RCAS] = v[RS_RCAS];
        g_ival[IT_LODBIAS] = v[RS_LODBIAS];
        g_ival[IT_ANTILAG] = v[RS_ANTILAG];
        g_ival[IT_REVOHZ] = v[RS_REVOHZ];
        g_ival[IT_FOV] = v[RS_FOV];
        g_ival[IT_OVERLAY] = v[RS_OVERLAY];
        g_ival[IT_VIGNETTE] = v[RS_VIGNETTE];
        g_ival[IT_CA] = v[RS_CA];
        g_ival[IT_GRAIN] = v[RS_GRAIN];
        g_ival[IT_BLUR] = v[RS_BLUR] ? BLUR_ON : BLUR_OFF;
        g_ival[IT_WEATHER] = v[RS_WEATHER];
        g_ival[IT_SKIPINTRO] = v[RS_SKIPINTRO];
        g_ival[IT_LANG] = !rv_english(v[RS_LANGUAGE], rv_game_language);
        if (changes & ((1u<<RS_VIGNETTE) | (1u<<RS_CA) | (1u<<RS_GRAIN))) {
            revo_visual_flags_to_lk(v[RS_VIGNETTE], v[RS_CA], v[RS_GRAIN], &g_lk.gvig, &g_lk.glens, &g_lk.ggrain);
            __atomic_add_fetch(&g_lk_rev, 1u, __ATOMIC_RELEASE);
        }
        rv_publish_live();
    }
    mpad_unlock();
    return changes;
}
