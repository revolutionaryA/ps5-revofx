# RevoFX V3.1 · PS5 / PS5 Slim

[![Build RevoFX PS5 ELF](https://github.com/revolutionaryA/ps5-revofx/actions/workflows/build-revofx.yml/badge.svg)](https://github.com/revolutionaryA/ps5-revofx/actions/workflows/build-revofx.yml)
[![Host Checks](https://github.com/revolutionaryA/ps5-revofx/actions/workflows/host-checks.yml/badge.svg)](https://github.com/revolutionaryA/ps5-revofx/actions/workflows/host-checks.yml)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-965aff?style=flat-square)](LICENSE)

开发分支面向 GTA VI，保留原版图形预设，以 30 FPS 游戏画面、原生设置页和固定渲染分辨率为目标。发行配置关闭插帧。完整发行构建与真机帧时间仍待验证。

[完整设置表与验收标准](docs/ROADMAP.md) · [架构与验证记录](docs/ARCHITECTURE_HANDOFF.md)

## 使用设置

在 **暂停 → 设置 → REVO-FX** 修改。已移除手柄快捷键菜单，统计条和 FSR4 加载提示分别控制。手机端与原生页共用一张设置表，另有状态、日志、报告和缓存维护。游戏运行中禁止清理缓存。

- 普通设置自动保存。连续选择超分算法时，最后一项停留 500 毫秒后才请求切换。资源不足时保留当前模型。
- 高刷偏好、刷新率、动态模糊、动态天气和跳过片头在下次启动生效。切换到或离开游戏 FPS 计数器也需要重启。视野能否实时调整取决于启动状态。
- 原生页恢复默认时选择“准备”，五秒内再选“确认”。手机端使用确认框。恢复默认保留缓存、报告及 VRR 插件偏好。
- 首次启动读取游戏进程的消息语言。无法识别时使用简体中文，可手动选择 English。旧版设置文件不导入。

## 自动显示

| 启动时可确认的信号 | 默认目标 | 刷新率策略 |
|---|---|---|
| 3840×2160 | 2240×1260 → 3840×2160，FSR4 FULL | 保持现有 4K 输出。若只知道支持 120 Hz，默认保留 4K，允许优先高刷 |
| 2560×1440 | 2560×1440，FSR4 FULL Native AA | 自动模式下尝试可用的 120 Hz，省去 4K 超分资源 |
| 未识别或查询失败 | 保持游戏原有尺寸 | 不根据缓冲区尺寸推断显示器 |

不提供分辨率选择，不依据帧率动态降档。实际输出受系统、显示设备、可用资源和游戏重置结果影响。当前接口不能可靠识别接受 4K 输入的原生 1440p 面板，也无法仅凭通用 120 Hz 能力证明支持 4K120。强制 60 Hz 会阻止 RevoFX 主动请求 120 Hz，尚未验证系统已处于 120 Hz 时能否回退。

VRR 插件的关闭偏好优先。只有测得约 120 Hz 且插件活动标记足够新时，才启用配合 LFC 的帧调度。此状态不能证明每帧已重复显示。

## 测试与发行

Linux 主机测试使用 `bash native/one/tests/run_revofx_test.sh` 和 `bash native/one/tests/run_cleanup_test.sh`。完整构建由 [Build RevoFX](.github/workflows/build-revofx.yml) 描述。只发行 `dist/ps5-revofx.elf` 和 `dist/SHA256SUMS.txt`，中间组件仅用于构建常驻版。

## 致谢与许可证

本项目遵循 **GPL-3.0-or-later**（详见 [LICENSE](LICENSE)），感谢以下开源项目：
- [windystrife/ps5-vicefx](https://github.com/windystrife/ps5-vicefx) — FSR4 移植、FSR4-SOLIZ 权重与 ViceFX 1.1.2 基础
- [Swordpdf/ps5-mvfg](https://github.com/Swordpdf/ps5-mvfg) — PS5 底层注入框架、菜单系统与渲染管线
- [Swordpdf/ps5-fgng](https://github.com/Swordpdf/ps5-fgng) — 退出写栅栏、卡顿黑匣子、被动 Anti-Lag、显存预算监控与 WebUI 设计参考
- [hadobedo/ps5-freesync-vrr-unlock](https://github.com/hadobedo/ps5-freesync-vrr-unlock) — FreeSync VRR 解锁与 `fghold.h` 测频礼让协议
- [HSgod/Prism5](https://github.com/HSgod/Prism5) — 待机安全 GPU 排空与 OOM 降级思路参考
- [PS5SX2](https://github.com/Swordpdf/PS5SX2) — 工具链与 Vulkan 头文件支持

## License

**GPL-3.0-or-later** (see [LICENSE](LICENSE)). The payload links the GPL-3.0 PS5 Vulkan driver in `driver/`
(Copyright (C) 2026 Mihawk-99), so the whole work is GPL-3.0. Menu text: DejaVu Sans
([license](third_party/dejavu-fonts/LICENSE)); its Chinese characters: Droid Sans Fallback, Apache License 2.0
([license](third_party/droid-sans-fallback/LICENSE)). The Trainer: GTA VI NativeDB from ScriptHook VI
(github.com/modpapi/scripthook-vi), CC BY 4.0. Changed: reduced to the natives this mod calls. Native call forms and
game-mode check after ScriptHook VI (modpapi, GPL-3.0-or-later). Script tick point on PS5 after Chiev VI / ScriptHook VI
PS5 (GPL-3.0-or-later).
