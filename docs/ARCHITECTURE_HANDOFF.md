# RevoFX Architecture & Developer / AI Handoff Guide (`v0.1-dev`)

This document gives any contributor or AI assistant (e.g., ChatGPT) a complete, accurate, code-grounded mental model of **`revolutionaryA/ps5-revofx`** (`v0.1-dev`, internal milestone **V2.4**) so you can safely optimize, debug, and extend the project without breaking hard PS5/ABI/CI invariants.

---

## 1. Project Identity, Target & Non-Negotiable Constraints

| Item | Value |
|---|---|
| **Repository** | `https://github.com/revolutionaryA/ps5-revofx` (`main`) |
| **Upstream Base** | `windystrife/ps5-vicefx` `v1.1.2` (`2e7394dc`), built on `Swordpdf/ps5-mvfg` (GPL-3.0-or-later) |
| **Target Hardware / FW** | **PS5 / PS5 Slim**, explicitly supporting **FW 12.20** (plus generic fallback) |
| **Target Game Builds** | **GTA VI `01.003.001`** (`PPSA38500` / `PPSA01547`), compatible with `01.002.001` |
| **License** | `GPL-3.0-or-later` (must preserve credits to ViceFX, ps5-mvfg, ps5-fgng, Prism5, ps5-freesync-vrr-unlock, PS5SX2) |
| **Build Flag** | `REVO_QUALITY_ONLY=1` (always enabled in `toolchain/build-revofx.sh` & CI) |

### Hard Product Constraints (Owner-Locked Decisions)
1. **NO Frame Generation** — `MOTION`, `FSR3`, `LSFG`, `dxbc2spv`, and `Lossless.dll` are completely stripped (`G6_MVFG=0 G6_FSR3=0 G6_FSR4_FG=0 G6_FSR4_LSFG=0 G6_FSR4_F4=1`).
2. **NO DRS (Dynamic Resolution Scaling)** — never add or enable dynamic resolution.
3. **NO Standalone Graphics Presets** — keep 100% stock PS5 engine graphics (do not re-add `2K30 ULTRA` / `4K30 MAX` / `EXTREME` / `lightgfx` presets into the menu).
4. **Default Visual State**:
   - **Upscaler**: FSR 4.1.2 / FSR4-SOLIZ with **native TAA skipped** (`SKIP TAA` ON unless emergency flag `ps5-fg-fsr4-run-taa`).
   - **Vignette / Chromatic Aberration / Film Grain**: 3 independent live toggles, **all OFF by default** (`revo-vig-on`, `revo-ca-on`, `revo-grain-on`).
   - **Motion Blur & Dynamic Weather**: **ON by default** (smooth 30 fps; Story Mode Weather Fix removed).
   - **Native Dynamic Scaling in Combat/High-Speed Driving**: kept ON (do not disable).
5. **Default Refresh Strategy**: **`AUTO 120HZ` at boot** inside `reghook.c` (probes `IsOutputSupported(h, 15)` before first `RegisterBuffers2`; enables 120Hz with zero mid-game blackout, stays 60Hz on 60Hz displays; user opt-outs `60HZ (FORCE)` / `30 ALL`).
6. **Never Commit Private Generated Headers**: `game_build_0103.h`, `game_patches_0103.h`, `game_vipatch_0103.h`, `fsr4_f4_data.h` are extracted at CI/build time by `native/tools/extract_vicefx_assets.py` from the official SHA-256-verified `ps5-vicefx-1.1.2.elf`.

---

## 2. End-to-End Runtime Architecture

```mermaid
flowchart TD
    A["PS5 ELF Loader (:9021)"] --> B["ps5-revofx.elf (native/auto/ps5fg_auto.c)"]
    B --> B1["Zero-thread LAN WebUI (:6160, revo_web.h)<br/>PIN auth · /api/state · /api/set · /api/vrr · /api/cache-clear · /api/log"]
    B --> C["ps5-fg.elf Loader (native/one/ps5fg.c + m2inj.c)"]
    C --> D["Launch Hook Install (native/m2r/reghook.c @ VA_CAVE 0x8F6A000)<br/>Intercepts GTA VI's FIRST sceVideoOutRegisterBuffers2"]
    D --> D1["Boot-time Auto-120Hz:<br/>IsOutputSupported(h,15) > 0 -> ConfigureOutput(h,15)"]
    D --> D2["Appends 2 RevoFX scan-out buffers (NBUF=2)<br/>Records reg_shared @ 0xE7C6000 (REG_MAGIC)"]
    C --> E["wait_for_world() (3 s = 6 x 500 ms samples)<br/>Applies fps-full (GT_STEP_PATCHED) + visual/memory patches"]
    E --> F["Injects In-Game Module vk.bin (native/m3b3/)<br/>region_check: 39,920 / 47,100 KiB"]
    F --> F1["BLAKE3 Shader Cache (revo_cache.h)<br/>/data/viceFx/ps5-shader-cache · Warm arena 48MiB -> 2MiB"]
    F --> F2["VRR/LFC Handshake (revo_vrr.h)<br/>measure_refresh() yields to lfcd via fghold.h measuring"]
    F --> F3["FSR4 Upscaler Pipeline (fsr4_f4.inc)<br/>Replaces GTA VI TAA · LOD Bias mode 2 · Warm burst loop"]
    F --> F4["Flip Hook Pacing (loop_label_inline.inc)<br/>3D play: exact 30.00 fps · Menus/Map: 60–120 fps"]
    F --> F5["UI & Safety<br/>Native REVO-FX Settings Tab · 2-page L1+R1+Touchpad OSD<br/>Rest-Mode Drain · Hitch Blackbox · Exit Write Fence"]
```

### 5-Stage Lifecycle Summary
1. **Resident Auto-Launcher (`native/auto/ps5fg_auto.c`)**: Sent once per jailbreak. Polls for GTA VI launch, runs `revo_web.h` inside its `nap()` waits (zero extra threads, zero heap allocations), and spawns the embedded `ps5-fg.elf` payload. (For `ps5-revofx-oneshot.elf`, `ps5-fg.elf` runs directly without the daemon or WebUI.)
2. **Launch-Time Injection (`native/one/ps5fg.c` + `native/m2r/m2inj.c`)**: Resolves `libkernel.sprx` + `libSceVideoOut.sprx` symbols via `kernel_dynlib_dlsym`, checks `revo-60hz` / `revo-fixed30` flags, writes `struct reg_shared` to `VA_REG_DATA`, installs the freestanding `reghook.bin` blob at `VA_CAVE`, and redirects GTA VI's `sceVideoOutRegisterBuffers2` GOT slot (`0xA3EAA28`).
3. **First `RegisterBuffers2` Hook (`native/m2r/reghook.c`)**: Runs on GTA VI's main/display thread **before frame 1**. Executes boot-time auto-120Hz if enabled, captures buffer/attribute records, appends `NBUF=2` extra scan-out buffers (down from 4 in ViceFX, saving 64 MiB), and arms `hook2` for post-big-block memory placement.
4. **World Wait & Patching (`ps5fg.c:wait_for_world`)**: Waits `WORLD_SAMPLES = 6` (`3 s` in `REVO_QUALITY_ONLY`) confirming GTA VI is rendering its 3D world, arms `revo_fence`, applies `fps-full` delta-time patch (`GT_STEP_PATCHED`, unless `revo-fixed30`), and checks VRAM budget addresses (`revo_budget.h`).
5. **In-Game Runtime (`vk.bin` — `native/m3b3/`)**: Sets `PS5VK_SHADER_CACHE_DIR`, skips late 120Hz switch when `reghook.c` already handled it, negotiates `vrr-on.elf` `measuring` yield, builds FSR4 pipelines (warm-cache burst `< 0.5 s`), hooks `SetFlip` + `scePadReadState` + GTA VI Settings UI (`revo_stab.inc`), and drives the neon loading progress card before hiding cleanly back to zero-copy direct flips.

---

## 3. Complete RevoFX File Map

### RevoFX-Specific Files Added on Top of ViceFX 1.1.2

| File | Scope / Dialect | Responsibility |
|---|---|---|
| `native/m3b3/revo_pace.h` | Module + Host (C/C++) | `REVO_HZ_AUTO120`/`REVO_HZ_60`/`REVO_HZ_FIXED30` enum & `revo_menu_fps_step()` state machine (smart 30fps gameplay / 60–120fps menus). |
| `native/m3b3/revo_vrr.h` | Module + WebUI + Host (C11/C++20) | `ps5-freesync-vrr-unlock` (`vrr-on.elf`) integration: `revo_vrr_probe()`, `fghold.h` `measuring` enter/leave, `revo_vrr_bypass_native_pace()`, `lfc-even`/`lfc-off` allowlist setter, status formatter. |
| `native/m3b3/revo_cache.h` | Module + WebUI + Host (C11/C++20) | `libps5vk.ps5.a` BLAKE3 shader cache scanner/cleaner, warm-boot `48 MiB -> 2 MiB` arena decision, `12 ms / 20 step` burst guard, synchronous driver debug log suppression filter. |
| `native/m3b3/revo_antilag.h` | Module + Host (C/C++) | Passive zero-polling GPU completion tracker (`revo_al_look_sample`), adapted from `ps5-fgng` — eliminates 10,000 wakeups/s polling. |
| `native/m3b3/revo_hitch.h` | Module + Host (C/C++) | 64-entry zero-syscall 30 fps frame-time hitch attribution ring buffer (flags: `SEVERE`, `QUEUE`, `RESET`, `FOCUS`, `MENU`), flushed atomically to `ps5-revo-hitch.txt`. |
| `native/m3b3/revo_hdr_detect.h` | Module + Host (C/C++) | Standalone 10-bit HDR10 vs 8-bit SDR display-buffer classifier with 3-poll hysteresis (allows stripping `G6_MVFG`/`mvfg.inc`). |
| `native/m3b3/revo_menu_v2.h` | Module + Host (C/C++) | Single-source-of-truth minimal 2-page menu layout builders (`<= 10` rows/page), unified overlay enum, visual cleanup helpers, A5 emergency lock helpers. |
| `native/m3b3/revo_rest.h` | Module + Host (C/C++) | Rest-Mode event flag monitor (`SceSystemStateMgrInfo`/`Status`) with fail-open behavior and dual false-alarm guards, triggering safe `vkDeviceWaitIdle()` GPU drain. |
| `native/m3b3/revo_stab.h` | Module + Host (C++) | Pure definitions for unified native GTA VI `Pause -> Settings -> REVO-FX` tab (2 sections, 15 rows, label interning, pool sanity checks). |
| `native/m3b3/revo_stab.inc` | Module (C++) | GTA VI Settings tab thunks, row pool injection, and bidirectional sync with `g_ival[]` (default ON; opt-out `ps5-fg-stab-off`). |
| `native/one/revo_guard.h` | Loader + Host (C/C++) | Exit write fence (`revo_fence`), multi-thread stop hold verification (`revo_stop_passes`), and 300-frame health fuse. |
| `native/one/revo_budget.h` | Loader + Host (C/C++) | Read-only self-decoding GTA VI GPU VRAM budget monitor around verified `gpumem` RIP-relative site; warning-only at `>=95%` or `refused > 0` (never auto-downgrades). |
| `native/auto/revo_web.h` | Auto-launcher + Host (C/C++) | Zero-thread, zero-malloc `poll()` HTTP server on port `6160` (PIN auth, 5-try 60s lockout, `/api/state`, `/api/set`, `/api/vrr`, `/api/cache-clear`, `/api/log`, `/report.zip`). |
| `native/one/tests/revofx_test.cpp` | Host test (C++20) | Comprehensive ASan + UBSan test suite (**`364 checks, 0 failed`** in V2.4). |
| `toolchain/build-revofx.sh` | Build script (bash) | Master 5-step RevoFX build orchestrator (shaders → asset extract → `reghook_blob.h` → `vk.bin` → `ps5-fg.elf` → `ps5-revofx.elf`). |

### Key Upstream Files Modified by RevoFX
- `native/m2r/reg_shared.h`, `native/m2r/reghook.c`, `native/m2r/m2inj.c`, `native/m2r/build.sh` — boot-time auto-120Hz, `NBUF=2`, `BLOB_ONLY=1`, `-Os`.
- `native/one/ps5fg.c`, `native/one/build.sh`, `native/one/patches.inc`, `native/one/profiles.inc` — `REVO_QUALITY_ONLY=1`, `WORLD_SAMPLES=6`, `REG_H2_MAX` static assert, `fps-full` default unless `revo-fixed30`, stripped `dxbc2spv`.
- `native/m3b3/setup.sh`, `native/m3b3/lsfg_stub.cpp`, `native/m3b3/lsfg_test.cpp` — stages all `revo_*.h/.inc`, stubs 13 unused `lsfg-vk` units, activates `PS5VK_SHADER_CACHE_DIR`, suppresses synchronous debug logs in `ps5fg_log_open()`.
- `native/m3b3/loop_label_inline.inc` — `revo_menu_fps_step`, `revo_vrr` handshake + gameplay `native_pace` bypass, `revo_hitch`, `revo_rest`, skipped `present_thread` (`-512 KiB` `.bss`, `-10k` wakeups/s).
- `native/m3b3/menu_draw.h`, `native/m3b3/menu.inc`, `native/m3b3/lang/zh-Hans.json` / `.bin` — 2-page menu, neon loading card, `menu_hz_bringup()` boot-skip, Simplified Chinese pack (`991 texts, 57 patterns`).
- `native/m3b3/fsr4/fsr4_f4.inc` — warm-cache 2 MiB arena (keeps `g_ar[0].kind = 1`), `f4_switch_room()` fix for live `FSR4-SOLIZ <-> FSR4 FULL` switching, `12 ms / 20 step` burst init in `f4_tick()`, skipped unused WindyFilm/grain/halation/DOF init while keeping 4 minimal 16-byte dummy buffers for `f4_rcas.comp`.
- `native/m3b3/lod_bias_math.h` — precision FSR4 mip LOD bias `mode 2` (`clamp(log2(rw/ow) - 0.15, -1.50, 0.0)`).

---

## 4. Core Subsystem Logic Details

### 4.1 Boot-Time Auto-120Hz (`m2inj.c` → `reg_shared.h` → `reghook.c` → `menu.inc`)
- **Problem solved**: Previously, `menu_hz_bringup()` called `sceVideoOutConfigureOutput(handle, 15)` **after** `wait_for_world()` (3 s inside the 3D world), causing a jarring ~4 s mid-game black screen.
- **Solution**: `m2inj.c` resolves `sceVideoOutIsOutputSupported` and `sceVideoOutConfigureOutput` from `libSceVideoOut.sprx` (non-fatal if absent) and sets `s.want_120hz = (!force60 && !fixed30)`. On the very first `reg_entry()` call (before GTA VI calls `orig_register`), `reghook.c`:
  - `sup = IsOutputSupported(handle, 15, 0, 0, 0)` → stores `s->hz120_sup`
  - If `sup > 0`: calls `ConfigureOutput(handle, 15, 0, 0, 0)` → `hz120_state = (cfg == 0) ? 2u : 3u`
  - If `sup <= 0`: leaves output untouched → `hz120_state = 1u` (60Hz-only display)
- `menu_hz_bringup()` reads `reg->hz120_state`: if `2` (already 120Hz) or `1` (confirmed 60Hz), it returns immediately without calling `ConfigureOutput` or sleeping `1.5 s`.
- **HDMI note**: XMB runs at 60Hz, so 120Hz displays still perform one normal 1–2 s HDMI handshake during GTA VI's initial boot splash (identical to official Sony 120Hz games). HDMI 2.0 4K users wanting RGB 4:4:4 HDR can select `60HZ (FORCE)` (`ps5-fg-revo-60hz`).

### 4.2 Smart 30 fps Gameplay / 60–120 fps Menus (`revo_pace.h`)
- When `g_game_step == GT_STEP_PATCHED` (`fps-full` active, game uses real frame delta time), `g_mv_orig != 0`, and `!g_revo_fixed30`:
  - GTA VI only invokes its 3D upscaler (`g_mv_calls`) on 3D world/cutscene frames; Pause, Map, Settings, and Loading screens stop calling it.
  - After `REVO_MENU_STALE_FLIPS = 2` flips without `g_mv_calls` advancing → `in_menu = true` (skips 30 fps TSC limiter, unlocks to 60 / 120 fps).
  - The instant `g_mv_calls` advances again → `in_menu = false`, resets `np_gate` / `np_watch`, immediately re-locks to exact 30.00 fps.
- Safety fuse: if `smart_ok` is false (stock fixed step or `30 ALL`), always stays locked to 30 fps everywhere.

### 4.3 `ps5-freesync-vrr-unlock` (`vrr-on.elf`) Compatibility (`revo_vrr.h`)
`vrr-on.elf` is a system-wide memory patch + AMD DCN 2.0 hardware LFC daemon (`lfcd`). RevoFX cooperates with zero changes required to `vrr-on.elf`:
1. **`measuring` yield handshake**: In `measure_refresh()`, if `/data/ps5-vrr-unlock/lfc-active` exists, creates `/data/ps5-fg-ng/state/measuring`, waits `REVO_VRR_YIELD_US = 220 ms` (> 2× `lfcd`'s 100 ms poll), runs `fit_vblank_checked()`, then removes `measuring`. **Never** creates `generating` (would add a 3 s LFC engage delay).
2. **VRR 30 fps pacing**: In `flip_hook()`, when `g_revo_vrr_lfc && !revo_in_menu`, forces `why = NPW_SWITCH` to bypass `native_pace` (`SetFlipRate`) and use our exact `33.33 ms` TSC limiter (avoids `NPW_FAST` watchdog trips on VRR displays). Menus/map remain unlocked.
3. **WebUI (`:6160`)**: Displays VRR/LFC summary, adds `vrr` log tab (`/data/vrr-lfcd.txt`, fallback `ps5-revo-vrr.txt`), and exposes `POST /api/vrr?k=PIN&sw=<lfc-even|lfc-off>&v=<0|1>` (strictly allowlisted).

### 4.4 Native BLAKE3 Shader Cache & Warm Arena (`revo_cache.h`)
- Sets `PS5VK_SHADER_CACHE_DIR=/data/viceFx/ps5-shader-cache` (upstream defaulted to read-only `/app0/ps5vk-shader-cache`).
- Scans only validated 64-hex-char `.bin` files (`68 B` filename). When `files >= 14` (`REVO_CACHE_WARM_FILES`):
  - Shrinks pre-allocated compile arena from `48 MiB` → `2 MiB` (`+46 MiB` saved on PS5 Slim).
  - **CRITICAL INVARIANT**: Keep `g_ar[0].kind = 1` armed so TLSF `arena_rescue()` and `16 MiB` on-demand extensions still work on any cache miss!
- `f4_tick()` runs a bounded burst loop (`<= 12 ms` total, `<= 20` steps, stops if any step `> 15 ms` indicating a cold compile) for `< 0.5 s` warm FSR4 startup.
- `ps5fg_log_open()` in `lsfg_test.cpp` suppresses synchronous `/data/ps5-lsfg-dbg.txt`, `/data/ps5-isa.txt`, `/data/ps5-isa-all.txt` unless `/data/viceFx/ps5-fg-vkdbg` exists.

### 4.5 Native `REVO-FX` Settings Tab (`revo_stab.h` / `revo_stab.inc`) & Menu (`revo_menu_v2.h`)
- Reuses GTA VI's proven Settings tab protocol (`0x57460010` / `0x57460020` / `0x57460100` labels) with 1 unified tab (`REVO-FX`), 2 sections, and 15 rows (well within the 28-row tab cap and 80-slot row pool).
- Bidirectional sync between GTA VI native Settings, `L1+R1+Touchpad` 2-page overlay (`<= 10` rows/page), and WebUI `/data/viceFx/ps5-fg-*` flag dirs.

---

## 5. Hard Memory Layout, ABI & CI Invariants (Do Not Break!)

### GTA VI Eboot Address Map (`01.002.001` base; `GB()` maps `01.003.001`)

| Region | Eboot Offset | Constraint / Notes |
|---|---|---|
| `VA_CAVE` | `0x08F6A000` | `reghook.bin` entry (`reg_entry`) starts at `+0x0` |
| `REG_HOOK2_OFF` | `0x08F6AC80` (`+0xC80`) | `hook2` pinned by `reghook.ld` & checked by `m2r/build.sh` |
| `reghook.bin` end | `<= 0x08F6AF80` (`+0xF80`) | **Currently `3875 / 3968 B` (93 B headroom)** — compile with `-Os`, NO relocations, NO `(%rip)`, NO strings/globals |
| `VA_STUB` / `VA_STUB_PSSR` | `0x08F6AF80` / `0x08F6AFA0` | World-wait counting stubs (`21 B` each) |
| `VA_STUB_END` | `0x08F6B000` | `m3b3c` threadblob starts here |
| `VA_REG_DATA` | `0x0E7C6000` | `struct reg_shared` (`sizeof = 0x1398`; `h2` offset `0x398`) |
| `REG_H2_END` | `+0x0B00` (`0x0E7C6B00`) | **Gyro aim state lives at `0xE7C6B00..0xE7C6C10`!** `REG_H2_MAX = 29u` (`0x398 + 29*0x40 = 0xAD8 <= 0xB00`) |
| `STAGE_VA_SHARED` | `0x0E7C6C40` (`+0x0C40`) | `struct stage_shared` (`256 B`, must stay above `h2[REG_H2_MAX]`) |
| `VA_ALLOC_DATA` | `0x0E7C7000` | `struct alloc_shared` |
| `VA_COUNT` | `0x0E7C7FF8` | `VA_EBOOT_END - 8` (`0x0E7C8000 - 8`) |

### Module & Toolchain Invariants
- **`vk.bin` region limit (`native/tools/region_check.py`)**: `47,100 KiB` hard ceiling. V2.4 uses **`39,920 KiB`** (`28,208 KiB` file + `11,457 KiB` zero-fill), leaving **`7,180 KiB` headroom**.
- **`REGHOOK_SRC_HASH` guard**: `native/one/build.sh` refuses to build if `reghook_blob.h` hash != `reghook.c + reg_shared.h`. `toolchain/build-revofx.sh` step `2b/5` runs `BLOB_ONLY=1 bash native/m2r/build.sh` automatically.
- **`setup.sh` staging**: Every new header/include under `native/m3b3/` MUST be copied to `/tmp/` in `native/m3b3/setup.sh` so `lsfg_test.cpp` sees it flat.
- **Language pack sync**: Any new menu text added to `menu_draw.h` / `revo_stab.h` should be added to `native/m3b3/lang/zh-Hans.json` and rebuilt with `python3 native/m3b3/lang/gen_lang_pack.py --words zh-Hans` (checked by `--check zh-Hans`).
- **Compiler strictness**: `-Wall -Wextra -Werror` across PS5 module (`clang-18` C++), loaders (`prospero-clang`), and host tests (`clang++-18 -std=c++20 -fsanitize=address,undefined`). Watch out for `-Wmissing-field-initializers` and `-Wunused-function`.
- **Host test `CHECK()` format strings**: Escape `%` as `%%` in format strings (`ec5258c8`).

---

## 6. Today's Complete Change History (V1.0 → V2.4)

| Commit | Milestone | Summary |
|---|---|---|
| `07cc2a59`..`b0387fb5` | **V1.0** | Pure 30 fps native FSR4 fork of ViceFX 1.1.2 for PS5 / PS5 Slim FW 12.20 & GTA VI `01.003.001`. Stripped FG (`MOTION`/`FSR3`/`LSFG`/`dxbc2spv`), `NBUF=2`, recovered `+512 MiB` VRAM (`5724 MiB`), precision LOD bias `mode 2`, smart 30fps/60fps menu pacing, CI workflow (`build-revofx.yml`), `revofx_test.cpp`. |
| `054867c7`..`7fde8725` | **V1.1** | Integrated `ps5-fgng` runtime hardening: passive zero-polling Anti-Lag (`revo_antilag.h`), 30 fps hitch blackbox (`revo_hitch.h`), exit write fence & 300-frame fuse (`revo_guard.h`), zero-thread phone LAN WebUI (`revo_web.h`, `:6160`). |
| `c8ee6e9d` | **V1.1.1** | Zero-blackout 60Hz temporary default + neon top-right animated FSR4 loading progress card. |
| `b858df08`..`6fca81d7` | **V2.1** | Stripped dead FG/UI code & standalone graphics presets, removed DRS, unified stock PS5 graphics, minimal 2-page menu (`revo_menu_v2.h`), standalone HDR10/SDR detector (`revo_hdr_detect.h`), 3 independent live visual toggles (Vignette/CA/Grain OFF). |
| `aed8735f`..`5a3cfd86` | **V2.2** | Unified native GTA VI `Pause -> Settings -> REVO-FX` tab (`revo_stab.h`/`.inc`, 15 rows, ON by default), real GTA VI GPU VRAM budget telemetry (`revo_budget.h`, warning-only), Rest-Mode safe GPU drain (`revo_rest.h`). Fixed all 18 PS5 compile errors, 4 link stubs, and 3 `-Werror` unused warnings. |
| `56a9c30b`..`8eab515d` | **V2.3** | Activated `libps5vk.ps5.a` BLAKE3 persistent disk shader cache (`revo_cache.h`, `/data/viceFx/ps5-shader-cache`), warm-boot `48 -> 2 MiB` arena (`+46 MiB` saved, TLSF rescue intact), fixed `f4_switch_room()`, `12 ms / 20 step` warm burst startup, suppressed synchronous driver ISA/dbg dumps, WebUI cache clear & `vkdbg`/`nocache`. |
| `c1b5c7d3` | **V2.4** | Boot-time auto-120Hz inside `reghook.c` (eliminates mid-game blackout; `AUTO 120HZ` default with `60HZ (FORCE)` & `30 ALL` fallbacks; `REG_H2_MAX=29u`; `reghook.bin=3875 B`), full `ps5-freesync-vrr-unlock` compatibility (`revo_vrr.h`, `fghold.h` `measuring` handshake, VRR gameplay TSC pacing), WebUI V2.4 VRR card/`/api/vrr`/`vrr` log tab, `zh-Hans.bin` rebuilt (`991` texts), **`revofx_test: PASS (364 checks, 0 failed)`**. |

---

## 7. Build, Verification & Artifact Specs (`v0.1-dev`)

```bash
# 1. Graphics table integrity
python3 native/tools/gen_seriess.py --check

# 2. Chinese language pack integrity
python3 native/m3b3/lang/gen_lang_pack.py --check zh-Hans

# 3. Full RevoFX host test suite (ASan + UBSan)
CXX=clang++-18 bash native/one/tests/run_revofx_test.sh
# Expected: revofx_test: PASS (364 checks, 0 failed)

# 4. Full PS5 build (requires PS5SX2 + LLVM 18 + glslangValidator)
export PS5SX2="$PWD/toolchain/PS5SX2"
bash toolchain/build-revofx.sh
```

Latest verified CI build (`Build RevoFX PS5 ELF` Run `52801862602`, commit `c1b5c7d3`, **1m 8s**):
- `reghook.bin`: **`3875 bytes`** (limit `3968 B` / `0xF80`, `hook2 == 0xC80`, `0` relocations, `0` `(%rip)`)
- `vk.bin`: **`28,208 KiB` file**, **`39,920 KiB` region span** (`7,180 KiB` headroom below `47,100 KiB`)
- `ps5-revofx.elf`: `30,810,120 B` — SHA-256 `141159474ea20c0633245978631ef71893caeac7b648414f47c72d436be68c26`
- `ps5-revofx-oneshot.elf`: `30,634,560 B` — SHA-256 `6c53a923c17f51256ecbcc376635cd299d9df6e93da319c62d3acdbdc858ea28`

---

## 8. Prioritized Next-Step Optimization Ideas (For ChatGPT / Contributors)

1. **Strip dead WindyFilm branches from `native/m3b3/fsr4/f4_rcas.comp`** (479 lines): currently still carries unused LUT / Lab grain / Halation / Lens branches inflating VGPR usage and cold-compile time. Keep AMD `FsrRcasF` + 2c HDR highlight guard + 2e low-light guard under `#ifdef` / dedicated shader variant for leaner GPU execution.
2. **Real-console FW 12.20 telemetry tuning**: gather `report.zip` (`ps5-revo-hitch.txt`, `ps5-revo-cache.txt`, `ps5-revo-budget.txt`, `ps5-revo-vrr.txt`, `ps5-fg-loader.txt`) from PS5 Slim FW 12.20 + `vrr-on.elf` sessions to verify:
   - boot-time `hz120_state == 2` and zero mid-game HDMI resync,
   - warm shader cache hit count & cold-vs-warm startup latency,
   - peak GTA VI GPU VRAM budget vs `-512 MiB` / `2K-only (-384 MiB)` headroom,
   - VRR/LFC cadence (`Window` vs `lfc-even` on OLED/VA).
3. **Give `reghook.c` more code-cave headroom**: currently at `3875 / 3968 B` (93 B left). Moving rare cold paths or tightening struct packing/helper calls prevents future LLVM upgrades from crossing `0xF80`.
4. **Payload Manager `repo.json` & semantic release automation**: add a `repo.json` feed compatible with PS5 Payload Manager so users can install/update `ps5-revofx.elf` directly on-console.
5. **Fix/check upstream `host-checks.yml` speed**: confirm all legacy upstream host checks remain clean or trim irrelevant FG-only host jobs from CI.
