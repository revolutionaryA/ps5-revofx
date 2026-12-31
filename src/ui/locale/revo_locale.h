/* revo_locale.h - RevoFX V3.1 single-source bilingual (zh-Hans / English) text table.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Canonical location: src/ui/locale/revo_locale.h.
 *
 * Pure C11 / C++20 header shared by the 17-item native REVO-FX Settings tab, Phone WebUI,
 * HUD stats bar, and FSR4 loading progress card.
 */
#pragma once

#if __has_include("revo_config.h")
#include "revo_config.h"
#else
#include "../../config/revo_config.h"
#endif

enum
{
    REVO_LOC_ZH = 0,
    REVO_LOC_EN = 1,
    REVO_LOC_COUNT = 2
};

enum
{
    REVO_SEC_DISPLAY = 0,
    REVO_SEC_VISUALS = 1,
    REVO_SEC_SYSTEM = 2,
    REVO_SEC_COUNT = 3
};

enum
{
    REVO_ST_APPLIED = 0,
    REVO_ST_SAVED,
    REVO_ST_APPLYING,
    REVO_ST_RESTART_REQ,
    REVO_ST_UNAVAILABLE,
    REVO_ST_UNSUPPORTED,
    REVO_ST_LOADING,
    REVO_ST_SAVE_FAILED,
    REVO_ST_APPLY_FAILED,
    REVO_ST_DEFAULTS_RESTORED,
    REVO_ST_COUNT
};

struct revo_locale_item
{
    int section;
    const char *label[REVO_LOC_COUNT];
    const char *help[REVO_LOC_COUNT];
    int nvals;
    const char *vals[REVO_LOC_COUNT][8];
};

static inline int revo_locale_resolve_lang(int cfg_lang, int game_lang_is_en)
{
    if (cfg_lang == REVO_LANG_EN)
        return REVO_LOC_EN;
    if (cfg_lang == REVO_LANG_ZH_HANS)
        return REVO_LOC_ZH;
    /* Follow game: default to Simplified Chinese when game language is unrecognized */
    return game_lang_is_en ? REVO_LOC_EN : REVO_LOC_ZH;
}

static const char *const k_revo_loc_sections[REVO_SEC_COUNT][REVO_LOC_COUNT] = {
    {"画质与显示", "Display & Quality"},
    {"镜头与视觉效果", "Camera & Visuals"},
    {"界面与系统", "Interface & System"},
};

static const char *const k_revo_loc_status[REVO_ST_COUNT][REVO_LOC_COUNT] = {
    {"已生效", "Applied"},
    {"已自动保存", "Saved"},
    {"正在应用", "Applying"},
    {"下次启动生效", "Restart Required"},
    {"当前不可用", "Unavailable"},
    {"当前设备不支持", "Unsupported"},
    {"正在加载", "Loading"},
    {"保存失败", "Save Failed"},
    {"应用失败", "Apply Failed"},
    {"已恢复默认设置", "Defaults Restored"},
};

static const char *const k_revo_loc_reason_sharp_taa[REVO_LOC_COUNT] = {
    "当前使用游戏 TAA，FSR4 锐化功能暂不可用。",
    "Sharpness is unavailable while Game TAA is active."
};

static const char *const k_revo_loc_reason_off[REVO_LOC_COUNT] = {
    "当前已关闭超分辨率，此选项暂不可用。",
    "Unavailable while Upscaling is set to Off."
};

static const char *const k_revo_loc_reason_hfr_locked[REVO_LOC_COUNT] = {
    "强制 60Hz 或全程 30 FPS 模式下，高刷新率优先暂不可用。",
    "Unavailable in Force 60Hz or Fixed 30 FPS mode."
};

static const char *const k_revo_loc_reason_4k120[REVO_LOC_COUNT] = {
    "当前显示设备支持 4K 120Hz，已自动选择最高兼容模式。",
    "Display supports 4K 120Hz; highest compatible mode selected."
};

static const char *const k_revo_loc_ups_name[REVO_UPS_COUNT][REVO_LOC_COUNT] = {
    {"自动", "Auto"},
    {"FSR4 FULL", "FSR4 FULL"},
    {"FSR4 SOLIZ", "FSR4 SOLIZ"},
    {"游戏 TAA", "Game TAA"},
    {"关闭", "Off"},
};

static const struct revo_locale_item k_revo_loc_items[REVO_CFG_NITEMS] = {
    /* 00. Upscaling */
    {REVO_SEC_DISPLAY,
     {"超分辨率", "Upscaling"},
     {"选择画面重建与抗锯齿方式。自动模式根据显示设备选择渲染方案。FSR4 FULL 提供更高的重建质量，FSR4 SOLIZ 可降低性能开销。",
      "Select image reconstruction mode. Auto selects the optimal profile for your display. FSR4 FULL offers highest quality; FSR4 SOLIZ reduces GPU load."},
     5,
     {{"自动", "FSR4 FULL", "FSR4 SOLIZ", "游戏 TAA", "关闭", NULL, NULL, NULL},
      {"Auto", "FSR4 FULL", "FSR4 SOLIZ", "Game TAA", "Off", NULL, NULL, NULL}}},
    /* 01. Texture Detail */
    {REVO_SEC_DISPLAY,
     {"纹理细节", "Texture Detail"},
     {"自动调整纹理细节级别，改善超分辨率下道路、建筑和远处物体的纹理清晰度。关闭后使用游戏原始设置。",
      "Automatically compensates texture LOD bias for sharper roads, buildings, and distant detail under upscaling."},
     2,
     {{"关闭", "自动", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "Auto", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 02. Sharpness */
    {REVO_SEC_DISPLAY,
     {"锐化强度", "Sharpness"},
     {"使用自适应锐化增强画面细节。较高的锐化强度可能使远处细节闪烁和物体边缘更加明显。",
      "Applies adaptive RCAS sharpening. Higher levels may emphasize aliasing or shimmer on fine distant detail."},
     4,
     {{"关闭", "低", "中", "高", NULL, NULL, NULL, NULL},
      {"Off", "Low", "Medium", "High", NULL, NULL, NULL, NULL}}},
    /* 03. Prefer High Refresh Rate */
    {REVO_SEC_DISPLAY,
     {"优先高刷新率", "Prefer High Refresh Rate"},
     {"当显示设备无法同时使用 4K 和 120Hz 时，开启此选项将优先选择 1440p 120Hz。下次启动生效。",
      "When 4K and 120Hz cannot be used together, prefer 1440p 120Hz for smoother menus and wider VRR range. Restart required."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 04. Refresh Rate Mode */
    {REVO_SEC_DISPLAY,
     {"刷新率模式", "Refresh Rate Mode"},
     {"自动模式在游戏过程中以 30 FPS 为目标，地图和菜单允许更高帧率。强制 60Hz 可改善兼容性。下次启动生效。",
      "Auto targets 30 FPS gameplay with higher refresh in menus and map. Force 60Hz improves HDMI compatibility. Restart required."},
     3,
     {{"自动", "强制 60Hz", "全程 30 FPS", NULL, NULL, NULL, NULL, NULL},
      {"Auto", "Force 60Hz", "Fixed 30 FPS", NULL, NULL, NULL, NULL, NULL}}},
    /* 05. Anti-Lag */
    {REVO_SEC_DISPLAY,
     {"低延迟模式", "Anti-Lag"},
     {"尝试减少手柄操作与画面响应之间的延迟。实际效果取决于当前 GPU 负载和显示设备。",
      "Passively aligns input timing with GPU completion to reduce latency without background polling."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 06. Third-Person FOV */
    {REVO_SEC_VISUALS,
     {"第三人称视野", "Third-Person Field of View"},
     {"调整第三人称镜头的视野范围。保留游戏原生高速驾驶和战斗动态镜头变化。",
      "Adjusts third-person field of view while preserving native dynamic driving and combat camera changes."},
     8,
     {{"70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%"},
      {"70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%"}}},
    /* 07. Vignette */
    {REVO_SEC_VISUALS,
     {"暗角", "Vignette"},
     {"控制画面四周的暗化效果。关闭后可以获得更加均匀的画面亮度。",
      "Controls screen corner darkening. Off delivers more uniform edge brightness."},
     2,
     {{"关闭", "原版", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "Original", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 08. Chromatic Aberration */
    {REVO_SEC_VISUALS,
     {"色差", "Chromatic Aberration"},
     {"控制模拟镜头色散产生的彩色边缘。关闭后可改善画面边缘和细小物体的清晰度。",
      "Controls simulated lens color fringing. Off sharpens fine edges across the frame."},
     2,
     {{"关闭", "原版", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "Original", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 09. Film Grain */
    {REVO_SEC_VISUALS,
     {"胶片颗粒", "Film Grain"},
     {"控制画面中的胶片颗粒效果。关闭后可减少可见噪点，使暗部和纯色区域更加干净。",
      "Controls native film grain overlay. Off keeps shadows and flat surfaces cleaner."},
     2,
     {{"关闭", "原版", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "Original", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 10. Motion Blur */
    {REVO_SEC_VISUALS,
     {"动态模糊", "Motion Blur"},
     {"在镜头和物体快速运动时加入动态模糊，改善 30 FPS 下的运动连续性。下次启动生效。",
      "Preserves native motion blur for smoother 30 FPS motion continuity. Restart required."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 11. Dynamic Weather */
    {REVO_SEC_VISUALS,
     {"动态天气", "Dynamic Weather"},
     {"控制动态天气功能，影响游戏世界中天气变化的表现。下次启动生效。",
      "Controls dynamic weather cycles across the game world. Restart required."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 12. Skip Intro */
    {REVO_SEC_SYSTEM,
     {"跳过启动片头", "Skip Intro"},
     {"跳过游戏启动时的部分片头画面，缩短进入游戏的等待过程。下次启动生效。",
      "Skips startup intro logos to enter the game faster. Restart required."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 13. Performance Overlay */
    {REVO_SEC_SYSTEM,
     {"性能统计", "Performance Overlay"},
     {"在画面中显示实时性能统计条（帧率、帧时间、分辨率、HDR/VRR）或使用游戏自带 FPS 计数器。",
      "Shows the compact RevoFX stats bar (FPS, frametime, resolution, HDR/VRR) or the native game FPS counter."},
     4,
     {{"关闭", "顶部", "底部", "游戏 FPS", NULL, NULL, NULL, NULL},
      {"Off", "Top", "Bottom", "Game FPS", NULL, NULL, NULL, NULL}}},
    /* 14. FSR4 Loading Indicator */
    {REVO_SEC_SYSTEM,
     {"FSR4 加载提示", "FSR4 Loading Indicator"},
     {"在 FSR4 初始化、着色器编译和算法切换期间在右上角显示进度，完成后自动隐藏。",
      "Displays top-right progress card during FSR4 initialization, shader compilation, and switching."},
     2,
     {{"关闭", "开启", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Off", "On", NULL, NULL, NULL, NULL, NULL, NULL}}},
    /* 15. Language */
    {REVO_SEC_SYSTEM,
     {"界面语言", "Language"},
     {"设置 RevoFX 界面语言。跟随游戏时无法识别将默认使用简体中文，不改变游戏自身语言。",
      "Sets RevoFX UI language across native Settings, HUD, and WebUI without changing the game language."},
     3,
     {{"跟随游戏", "简体中文", "English", NULL, NULL, NULL, NULL, NULL},
      {"Follow Game", "简体中文", "English", NULL, NULL, NULL, NULL, NULL}}},
    /* 16. Restore Defaults */
    {REVO_SEC_SYSTEM,
     {"恢复默认设置", "Restore Defaults"},
     {"将所有 RevoFX 设置恢复为默认值（需二次确认）。不清空着色器缓存、报告或第三方 VRR 设置。",
      "Resets all RevoFX settings to defaults after confirmation. Preserves shader cache, reports, and VRR settings."},
     2,
     {{"选择", "确认恢复", NULL, NULL, NULL, NULL, NULL, NULL},
      {"Select", "Confirm Reset", NULL, NULL, NULL, NULL, NULL, NULL}}},
};
