/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stable IDs for the resident, native tab and phone. The action row is never persisted. */
#pragma once
#include <stdint.h>
#include <string.h>

enum revo_key {
    RS_UPSCALER, RS_LODBIAS, RS_RCAS, RS_PREFER_HZ, RS_REVOHZ, RS_ANTILAG,
    RS_FOV, RS_VIGNETTE, RS_CA, RS_GRAIN, RS_BLUR, RS_WEATHER,
    RS_SKIPINTRO, RS_OVERLAY, RS_LOADING, RS_LANGUAGE, RS_RESET, REVO_STAB_NROWS
};
enum { RV_LIVE, RV_DELAY, RV_BOOT, RV_CONDITIONAL, RV_ACTION };
enum { RV_AUTO, RV_FULL, RV_SOLIZ, RV_TAA, RV_OFF };
enum { RV_FOLLOW, RV_ZH, RV_EN };
struct rv_definition {
    const char *key;
    uint8_t count, initial, apply;
    const char *label[2], *help[2], *values[2][8];
};
#define RV_TOGGLE {{"关闭","开启"},{"Off","On"}}
#define RV_EFFECT {{"关闭","原版"},{"Off","Original"}}
#define RV_FOV {"70%","80%","90%","100%","110%","120%","130%","140%"}
static const struct rv_definition rv_defs[REVO_STAB_NROWS] = {
    {"upscaler",5,0,RV_DELAY,{"超分辨率","Upscaling"},
     {"自动使用 FULL。SOLIZ 可降低 GPU 负担。停留半秒后切换。","Auto uses FULL. SOLIZ reduces GPU work. Switches after 0.5 s."},
     {{"自动","FSR4 FULL","FSR4 SOLIZ","游戏 TAA","关闭"},{"Auto","FSR4 FULL","FSR4 SOLIZ","Game TAA","Off"}}},
    {"texture",2,1,RV_LIVE,{"纹理细节","Texture Detail"},
     {"根据渲染比例自动补偿纹理细节。","Adjust texture detail to the render scale."},
     {{"关闭","自动"},{"Off","Auto"}}},
    {"sharpness",4,0,RV_LIVE,{"锐化强度","Sharpness"},
     {"增强细节。强度过高可能加重闪烁。","Enhance detail. Strong sharpening may increase shimmer."},
     {{"关闭","低","中","高"},{"Off","Low","Medium","High"}}},
    {"preferHz",2,0,RV_BOOT,{"优先高刷新率","Prefer High Refresh Rate"},
     {"仅在 4K60 和 1440p120 冲突时优先后者。下次启动生效。","Prefer 1440p120 when 4K is limited to 60 Hz. Next launch."},RV_TOGGLE},
    {"refresh",3,0,RV_BOOT,{"刷新率模式","Refresh Rate Mode"},
     {"自动模式保持游戏 30 帧并允许高帧率菜单。下次启动生效。","Auto targets 30 FPS in gameplay with fast menus. Next launch."},
     {{"自动","强制 60 Hz","全程 30 FPS"},{"Auto","Force 60 Hz","30 FPS everywhere"}}},
    {"antilag",2,0,RV_LIVE,{"低延迟模式","Anti-Lag"},
     {"根据帧处理进度调整输入时序。","Adjust input timing to reduce latency."},RV_TOGGLE},
    {"fov",8,3,RV_CONDITIONAL,{"第三人称视野","Third-Person Field of View"},
     {"100% 为原版视野。部分环境需重新启动。","100% is the original view. May require a restart."},{RV_FOV,RV_FOV}},
    {"vignette",2,0,RV_LIVE,{"暗角","Vignette"},
     {"控制画面四周的暗化效果。","Control darkening at the edges of the screen."},RV_EFFECT},
    {"ca",2,0,RV_LIVE,{"色差","Chromatic Aberration"},
     {"控制镜头边缘的色彩分离。","Control color fringing at lens edges."},RV_EFFECT},
    {"grain",2,0,RV_LIVE,{"胶片颗粒","Film Grain"},
     {"控制画面的胶片颗粒。","Control the original film grain."},RV_EFFECT},
    {"blur",2,1,RV_BOOT,{"动态模糊","Motion Blur"},
     {"保留移动时的原版模糊效果。下次启动生效。","Retain original motion blur. Next launch."},RV_TOGGLE},
    {"weather",2,1,RV_BOOT,{"动态天气","Dynamic Weather"},
     {"调整动态天气功能。下次启动生效。","Control dynamic weather. Next launch."},RV_TOGGLE},
    {"skipIntro",2,0,RV_BOOT,{"跳过启动片头","Skip Intro"},
     {"跳过支持的启动片头。下次启动生效。","Skip supported intro sequences. Next launch."},RV_TOGGLE},
    {"overlay",4,0,RV_CONDITIONAL,{"性能统计","Performance Overlay"},
     {"统计条实时切换。切换游戏 FPS 计数器需重启。","Move the bar live. Changing Game FPS requires a restart."},
     {{"关闭","顶部","底部","游戏 FPS"},{"Off","Top","Bottom","Game FPS"}}},
    {"loading",2,1,RV_LIVE,{"FSR4 加载提示","FSR4 Loading Indicator"},
     {"显示初始化和着色器编译进度。","Show initialization and shader compilation progress."},RV_TOGGLE},
    {"language",3,0,RV_LIVE,{"界面语言","Language"},
     {"仅影响 RevoFX。无法识别时使用简体中文。","RevoFX only. Unknown languages fall back to Simplified Chinese."},
     {{"跟随游戏","简体中文","English"},{"Follow game","简体中文","English"}}},
    {"reset",3,0,RV_ACTION,{"恢复默认设置","Restore Defaults"},
     {"先选择准备，再选择确认。保留缓存和插件设置。","Select Arm, then Confirm. Cache and plugin settings are preserved."},
     {{"取消","准备","确认"},{"Cancel","Arm","Confirm"}}}
};
#undef RV_TOGGLE
#undef RV_EFFECT
#undef RV_FOV
static const char *const rv_sections[3][2] = {
    {"画质与显示","Graphics & Display"},{"镜头与视觉效果","Camera & Visuals"},{"界面与系统","Interface & System"}
};
static inline int rv_section(int i) { return i < RS_FOV ? 0 : i < RS_SKIPINTRO ? 1 : 2; }
/* Querying a locale never changes the game's language or numeric formatting. */
static inline int rv_locale(const char *s) {
    if (!s || !s[0] || !s[1] || (s[2] && !strchr("_-.@", s[2]))) return RV_FOLLOW;
    if ((s[0] == 'e' || s[0] == 'E') && (s[1] == 'n' || s[1] == 'N')) return RV_EN;
    if ((s[0] == 'z' || s[0] == 'Z') && (s[1] == 'h' || s[1] == 'H')) return RV_ZH;
    return RV_FOLLOW;
}
static inline int rv_english(int mode, int game) { return mode == RV_EN || (mode == RV_FOLLOW && game == RV_EN); }
static inline int rv_key(const char *name) {
    for (int i = 0; i < REVO_STAB_NROWS; ++i)
        if (strcmp(name, rv_defs[i].key) == 0) return i;
    return -1;
}
#define RV_FIELDS ((1u << RS_RESET) - 1u)
struct rv_values { uint8_t v[RS_RESET]; };
static inline struct rv_values rv_defaults(void) {
    struct rv_values s;
    for (int i = 0; i < RS_RESET; ++i) s.v[i] = rv_defs[i].initial;
    return s;
}
static inline int rv_valid(const struct rv_values *s) {
    for (int i = 0; i < RS_RESET; ++i)
        if (s->v[i] >= rv_defs[i].count) return 0;
    return 1;
}
static inline uint32_t rv_merge(struct rv_values *dst, const struct rv_values *src, uint32_t mask) {
    uint32_t changed = 0;
    for (int i = 0; i < RS_RESET; ++i)
        if ((mask & (1u << i)) && dst->v[i] != src->v[i]) {
            dst->v[i] = src->v[i];
            changed |= 1u << i;
        }
    return changed;
}
static inline int rv_boot_only(int i, int at_launch, int requested) {
    return rv_defs[i].apply == RV_BOOT ||
           (i == RS_OVERLAY && (at_launch == 3 || requested == 3));
}
struct rv_apply_state {
    struct rv_values boot, live;
    uint64_t due_ms;
    int target;
};
static inline void rv_begin(struct rv_apply_state *a, struct rv_values s) {
    a->boot = a->live = s;
    a->target = s.v[RS_UPSCALER];
    a->due_ms = 0;
}
static inline uint32_t rv_step(struct rv_apply_state *a, struct rv_values next, uint64_t now_ms) {
    if (next.v[RS_UPSCALER] != a->target) {
        a->target = next.v[RS_UPSCALER];
        a->due_ms = now_ms + 500;
    }
    if (now_ms < a->due_ms) next.v[RS_UPSCALER] = a->live.v[RS_UPSCALER];
    for (int i = 0; i < RS_RESET; ++i)
        if (rv_boot_only(i, a->boot.v[i], next.v[i])) next.v[i] = a->boot.v[i];
    return rv_merge(&a->live, &next, RV_FIELDS);
}
