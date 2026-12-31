# RevoFX V3.1 完整架构重构与开发路线图 (`docs/ROADMAP.md`)

> 基线版本：`v0.1-dev`（提交 `c1b5c7d3` / 文档 `d4e62e58`，PS5 / PS5 Slim FW 12.20，GTA VI `01.003.001` 兼容 `01.002.001`）  
> 许可证：`GPL-3.0-or-later`（保留 ViceFX / ps5-mvfg / ps5-fgng / Prism5 / ps5-freesync-vrr-unlock / PS5SX2 署名）

---

## 一、产品定位与默认渲染策略

RevoFX 专注于 **PS5 / PS5 Slim 原生 30 FPS 画质增强**，提供自动显示适配、FSR4 超分、视觉效果净化、稳定帧调度和游戏原生设置体验。

| 参数 | 4K 显示器 | 2K 显示器 |
|---|---|---|
| **默认：自动 / FSR4 SOLIZ** | **2048 × 1152 → 3840 × 2160**（`S3_stu453`） | **2560 × 1440 → 2560 × 1440**（`S3_stun` Native AA） |
| **可切换：FSR4 FULL** | **1920 × 1080 → 3840 × 2160**（`P5h_4`） | **2240 × 1260 → 2560 × 1440**（`P5h_60`） |
| 启动渲染基准（热切不重启） | `2048 × 1152`（`32/60`） | `2560 × 1440`（原版未改） |
| 游戏帧率 | 30 FPS | 30 FPS |
| 菜单帧率 | 60–120 FPS | 60–120 FPS |
| 游戏原生 TAA | FSR4 生效时跳过 | FSR4 生效时跳过 |
| 纹理细节补偿 | 自动 | 自动 |
| 锐化强度 | 关闭 | 关闭 |
| 显存策略 | 4K 资源布局（`-512 MiB` / `5724 MiB`） | 精简 4K 资源（`-384 MiB` / `5852 MiB`） |
| 动态分辨率 (DRS) | **关闭（永不启用）** | **关闭（永不启用）** |
| 帧生成 (FG) | **关闭（彻底移除）** | **关闭（彻底移除）** |

- 保持原版 PS5 图形预设，不降低阴影、光照、植被、视距、反射等原版图形质量。
- 取消用户手动选择渲染分辨率和输出分辨率，由系统根据显示设备能力自动适配。
- 只发布常驻版（`ps5-revofx.elf`）；历史版本通过 Git 标签与提交记录保留。

---

## 二、游戏原生设置页（暂停菜单 → `REVO-FX`，3 分区 17 项）

- 删除原有可交互叠加菜单及手柄快捷键，保留独立性能统计条与右上角 FSR4 加载进度卡片。
- 全部设置采用游戏原生控件、字体、焦点动画与说明区，按以下 3 个分区共 **17 项** 组织：

| 编号 | 分区 | 中文名称 | 英文名称 | 可选值 / 默认值 | 生效方式 |
|---:|---|---|---|---|---|
| 01 | 画质与显示 | 超分辨率 | Upscaling | **自动** / FSR4 FULL / FSR4 SOLIZ / 游戏 TAA / 关闭 | 延迟 500 ms 应用 |
| 02 | 画质与显示 | 纹理细节 | Texture Detail | **自动** / 关闭 | 实时 |
| 03 | 画质与显示 | 锐化强度 | Sharpness | **关闭** / 低 / 中 / 高 | 实时 |
| 04 | 画质与显示 | 优先高刷新率 | Prefer High Refresh Rate | **关闭**（4K60）/ 开启（1440p120）* | 下次启动 |
| 05 | 画质与显示 | 刷新率模式 | Refresh Rate Mode | **自动** / 强制 60Hz / 全程 30 FPS | 下次启动 |
| 06 | 画质与显示 | 低延迟模式 | Anti-Lag | **关闭** / 开启 | 实时 |
| 07 | 镜头与视觉效果 | 第三人称视野 | Third-Person Field of View | 70%–140%（默认 **100%**） | 实时或下次启动 |
| 08 | 镜头与视觉效果 | 暗角 | Vignette | **关闭** / 原版 | 实时 |
| 09 | 镜头与视觉效果 | 色差 | Chromatic Aberration | **关闭** / 原版 | 实时 |
| 10 | 镜头与视觉效果 | 胶片颗粒 | Film Grain | **关闭** / 原版 | 实时 |
| 11 | 镜头与视觉效果 | 动态模糊 | Motion Blur | **开启** / 关闭 | 下次启动 |
| 12 | 镜头与视觉效果 | 动态天气 | Dynamic Weather | **开启** / 关闭 | 下次启动 |
| 13 | 界面与系统 | 跳过启动片头 | Skip Intro | **关闭** / 开启 | 下次启动 |
| 14 | 界面与系统 | 性能统计 | Performance Overlay | **关闭** / 顶部 / 底部 / 游戏 FPS（单一枚举） | 实时或下次启动 |
| 15 | 界面与系统 | FSR4 加载提示 | FSR4 Loading Indicator | **开启** / 关闭 | 实时 |
| 16 | 界面与系统 | 界面语言 | Language | **跟随游戏** / 简体中文 / English | 界面刷新 |
| 17 | 界面与系统 | 恢复默认设置 | Restore Defaults | 二次确认（保留缓存/诊断/VRR 用户设置） | 即时重置 + 提示 |

\* 第 04 项「优先高刷新率」仅在显示设备**同时支持 4K60 与 1440p120、且不支持 4K120** 时显示；在强制 60Hz / 全程 30 FPS 模式下暂不可用。

### 统一状态提示词表
`已生效 / Applied` · `已自动保存 / Saved` · `正在应用 / Applying` · `下次启动生效 / Restart Required` · `当前不可用 / Unavailable` · `当前设备不支持 / Unsupported` · `正在加载 / Loading` · `保存失败 / Save Failed` · `应用失败 / Apply Failed` · `已恢复默认设置 / Defaults Restored`

---

## 三、统一配置服务与手机 WebUI

- 废弃分散的独立开关文件、旧 `settings.txt`、预设系统与重复保存逻辑，统一使用带版本号的 `/data/viceFx/revofx.cfg`（`schema_version = 3`，单调递增 `revision`，写入 `.tmp` → `fsync()` → `rename()` 原子落盘）。
- 双端同步防覆盖：`revo_cfg_merge_newer()` 仅接受 `revision` 更大的配置。
- 原生设置页不依赖手机 WebUI 是否开启。
- 手机 WebUI（`:6160`，6 位 PIN）与原生页共享完全一致的 17 项设置定义、默认值与中英文说明，并额外提供实时状态、诊断报告导出、帧时间 P95/P99、卡顿归因、显存占用、着色器缓存状态与维护操作。

---

## 四、底层性能与显示协同目标

| 优化项目 | 目标 |
|---|---|
| 删除交互叠加菜单 | 理论释放约 18 MiB |
| HUD 缓冲瘦身 | 从约 24 MiB 降至约 6 MiB |
| 2K 显存规划 | 自动跳过未使用的 4K FSR4 资源 |
| FSR4 FULL | 精简冗余计算和无用 WindyFilm 分支 |
| 渲染线程配置 I/O | 0 |
| 独立开关文件扫描 | 0 |
| HUD 关闭后的额外绘制 | 0 |
| 运行中动态分辨率变化 | 0 |
| 意外 HDMI 重新配置 | 0 |

自动刷新率与 VRR 协同：
- 完整 4K120 设备启动期自动采用 4K120；
- 4K60 与 1440p120 冲突时默认 4K60（开启「优先高刷新率」切至 1440p120）；
- 支持 120Hz 且 `vrr-on.elf` 运行时自动协同 LFC，尊重第三方插件明确关闭（`lfc-off`）的选择；
- 测频遵循官方 `fghold.h` `measuring` 礼让协议，绝不创建 `generating`。

---

## 五、分阶段实施路线（P0–P10）

| 阶段 | 内容 | 状态 |
|---|---|---|
| **P0** | 将完整方案写入 `docs/ROADMAP.md`，保存重构基线 | **已完成 (3.1)** |
| **P1** | 修复 `host-checks.yml`（`menu_draw.h` 预处理器分支）恢复双 CI 全绿 | **已完成 (3.1)** |
| **P2** | 实现统一配置服务（`src/config/revo_config.h`）与显示自动适配策略（`src/display/revo_display_policy.h`） | **已完成 (3.1)** |
| **P3** | 扩充原生 `REVO-FX` 设置页至 3 分区 17 项及完整中英文说明（对齐 GTA VI `stab.h` ABI） | **已完成 (3.1)** |
| **P4** | 重构手机 WebUI（`src/ui/web/revo_web.h`），实现 17 项双端同源同步、帮助/锁定与诊断面板 | **已完成 (3.1)** |
| **P5** | 接入 4K（`1260p → 4K FULL`）/ 2K（`1440p Native AA`）自动适配与启动期策略 | **已完成 (3.2)** |
| **P6** | 刷新率精确吸附（`59.94/60/119.88/120`）、硬件 VRR 量化检测与 Safe Start | **已完成 (3.2)** |
| **P7** | 移除旧交互式叠加菜单及快捷键，重构轻量 HUD（`6144 KiB = 6.00 MiB`，节省 `18 MiB`） | **已完成 (3.1)** |
| **P8** | 深度精简 `f4_rcas.comp`（4 绑定无死分支）、剥离 40+ 死轮询、清单校验缓存与 Water Sun Fix | **已完成 (3.2)** |
| **P9** | 清理历史代码、废弃预设、单次版及过期构建路径（常驻版 `ps5-revofx.elf` 唯一发行） | **进行中 (3.1–3.2 已完成主干精简)** |
| **P10** | 二次审查、全量回归、PS5 Payload Manager `payloads.json` 与 FW 12.20 真机验收 | 待执行 (3.3) |

### 5.2 第二轮（3.2）画质适配与底层性能优化

- **自动 4K / 2K 显示适配**：新增 `/data/viceFx/revo-display-caps.cfg` 原子持久化与 `sceVideoOutGetResolutionStatus` 实测探测，`m2inj.c`、`patches.inc`、`upscale_live.inc` 与 `fsr4_f4.inc` 统一读取 `revo_display_boot_plan()`；4K 自动启用 `2240×1260 → 3840×2160 FSR4 FULL`（`-512 MiB`），2K 自动启用 `2560×1440 Native AA` 精简显存（`-384 MiB`），保留 `4K60/1440p120` 冲突识别与 `prefer_hfr` 切换。
- **修复启动期配置漏接**：修复 `patches.inc` 中 `noblur`、`skipintro`、`fpscounter` 被误嵌套进 `gp_is_builtin()` 导致 `revofx.cfg` 启动期未生效的问题。
- **FSR4 与着色器深度精简**：`f4_rcas.comp` 在 `-DREVO_QUALITY_ONLY=1` 下彻底剥离 WindyFilm / Grain / Halation / Lens / LENSFX / Grade / HDR-trim / EV 分支，降至 4 个绑定并移除 4 个哑缓冲；`f4_build_slot()` 与 `f4_apply_after()` 跳过全部无关渲染计算；`f4_poll()` 移除 40+ 个旧开关轮询与 6 个死轮询函数。
- **TAA 跳过加固与防拖影**：跟踪 `s_f4_prev_bypassed` / `s_f4_prev_var`，任意回退或超分切换后下一帧强制重置历史，且仅在 FSR4 指令块确认写入后才 NOP 原生 TAA。
- **缓存清单校验**：`revo_cache_validate_manifest()` 绑定构建标签 `revofx-v3.2-rcas-clean-1`，升级后自动清除旧版着色器缓存避免脏 ISA 复用。
- **底层稳定性加固**：精确标称刷新率吸附（`59.94006 / 60 / 119.88012 / 120 Hz`）、无 RVA 硬件 VRR 翻转间隔量化检测、300 帧 / 90 秒 Safe Start 崩溃循环自动进入安全模式（保留原生 `REVO-FX` 页免 FTP 救砖）、补丁位点冲突校验与逆序回滚。
- **零开销画面修复**：集成 `Water Sun Fix`（移植自 `Diner0l/GTA6-Water-Sun-Fix`，GPL-3.0，高 4 字节先写防撕裂，默认开启且不增加设置行），WebUI 与状态 JSON 新增 `gpu_busy_pct`、`fsr4_gpu_us`、`vram`、`vrr_hw`、`watersun`、`safe_mode` 与 `cache_state` 真实诊断字段。
- **待真机验证提示**：主机端单元/ASan/UBSan 测试通过**不代表**真机性能达标；`1260p → 4K FSR4 FULL` 在 PS5 Slim FW 12.20 极端场景（高速驾驶/雨夜/密集植被）下的 30 FPS 稳定性仍需真机实测日志确认。

### 5.3 第二轮（3.2）逐调用深度审计与加固修复

- **Safe Start 防误报**：拆分 `revo_safe_boot_check_prev()` 与 `revo_safe_boot_mark_started()`，`ps5fg_auto.c` 仅在 GTA VI 真正启动（`find_game() > 0`）且非安全模式时落盘 `revo-boot-active`，彻底消除 `:9021` 重试或未进游戏重启导致的误入安全模式。
- **Water Sun Fix & 显存预算全链路可达**：抽离 `ps5fg_bg_tick()`，同步接入初始观察循环、`m3b3c_sbx_held()` 常驻循环与兜底常驻循环；支持最多 10 轮每 30 秒重试（适配慢进游戏）及激活后每 30 秒 4×8B 轻量复检（适配设备重置搬移着色器），空闲即释放 1 MiB 缓冲；同时接入 `revo_ws_apply_site()` 严格高 4 字节先写。
- **修复 #08/#09/#10 实时视觉回退**：`menu_lk.inc` 彻底移除旧开关 `flag_on()` 轮询与 `lk_save()` 写入，仅响应 `revo_stab.inc` 的 `g_lk_rev` 更新。
- **消除启动竞态与旧文件干扰**：`lsfg_test.cpp` 在 `measure_refresh()` 后同步调用 `revo_stab_start()`；`menu_read_values()` 改为真实读取 `revofx.cfg`；`patches.inc` 在新 PID 重置配置缓存、跳过旧 `settings.txt`/`gp_list_presets`/`gp_res_upscale_want()`/`weather-story` 干扰，并强制屏蔽 `lightgfx`/`qualitylock`/`lodlock`/`nodof`/`nolensflare`/`gfxtab`/`ps5-preset-taa`；`lookhook.inc` 仅按 Safe Mode 门控。
- **零 I/O 渲染与工作线程**：拆分 `revo_stab_worker_fast()`（纯内存）与 `revo_stab_io_poll()`（迁移至 `hk_thread`），移除 `frame_worker` 内 15+ 旧开关 `sw_on()` 与 `vfx_late_sweep()`；高频遥测文件改用 `revo_write_atomic_text_nosync()` 消除每秒 `fsync()`；`f4_status_thread()` 实时输出 `g_revo_live_fps_x10`。
- **加载卡片、HDMI 与休眠恢复**：`menu_thread()` 加载卡片支持 `FULL <-> SOLIZ` 切换与错误重新弹出，并在 `GAME TAA`/`OFF`/Safe Mode 下立即隐藏（避免 45 s CPU 拷贝开销）；`menu_note_on()` 尊重 `g_revo_loading_ind`；移除运行中 `menu_hz_apply()` 防 HDMI 黑屏；休眠唤醒重置 `g_revo_vrr_meas`、`g_last_flip_tsc`、`g_revo_hitch.last_tsc` 及 `s_f4_prev_bypassed`。
- **默认 FSR4 SOLIZ 四档免重启热切与 `ul_poll()` 修复**：
  - 将 `自动` 默认超分切换为 **FSR4 SOLIZ**（`4K: 2048×1152 → 3840×2160` 复用 `S3_stu4` 比特一致内核合成 `S3_stu453`，零额外 SPIR-V/权重开销；`2K: 2560×1440 Native AA`，`S3_stun`）；可免重启实时切换至 **FSR4 FULL**（`4K: 1920×1080 → 3840×2160`，`P5h_4`；`2K: 2240×1260 → 2560×1440`，`P5h_60`）。
  - 4K 启动基准设为 `2048×1152`（`32/60`, `0x3f088ab8`），2K 保持原版 `2560×1440`；`upscale_live.inc` 新增 `UL_1260`，并修复 `poll_live_switches()` 早退误跳过 `ul_poll()` / `lod_bias_poll()` 的严重缺陷。
  - `f4_tick()` 在 `ul_pending` 期间立即排空旧链并校验 `want_lh`，避免在设备重置过渡帧上误编译错误分辨率链；`volres.h` 新增 `r=3 (1260p)` 支持。
  - `1152p` 仍需在 PS5 Slim FW 12.20 真机上重点观察 `mv_corrupt` 是否为 0 及 `SOLIZ ↔ FULL` 实时切换稳定性。

### 5.1 第一轮（3.1）重构基线对比

| 维度 | 重构前 (`v0.1-dev`) | 第一轮完成 (`3.1`) |
|---|---|---|
| 核心模块结构 | 逻辑分散于 `native/m3b3/`、`native/one/`、`native/auto/` | 规范化 `src/` 目录树（14 个独立模块头文件 + 薄转发） |
| 配置持久化 | 多个独立 `/data/viceFx/ps5-fg-*` 开关文件 + 旧菜单写入 | 单一版本化 `/data/viceFx/revofx.cfg`（`schema_version=3`、原子写入、单调 `revision` 合并） |
| 运行期开关扫描/写入 | `menu_write_switches()`、`antilag_poll()`、`lb_poll()`、`f4_poll()` 读写旧开关 | `REVO_QUALITY_ONLY=1` 下全部读取内存原子镜像 `g_revo_live_*`，零旧开关创建 |
| 原生设置页 | 精简旧表（存在旧 ABI 字段不匹配与重叠哈希隐患） | 完整 3 分区 17 项 `REVO-FX` 标签页，字节级对齐 GTA VI `stab.h` ABI，UI 线程零文件 I/O |
| 手机 WebUI (`:6160`) | 旧开关端点 | 与原生页同源 17 项设置、中英文帮助与锁定状态、确认恢复默认、运行中 `409` 保护清缓存 |
| 叠加菜单与 HUD 缓冲 | 可交互叠加菜单（`24 MiB` 缓冲 + 手柄屏蔽） | 彻底禁用旧叠加菜单；轻量 HUD 缓冲 `6144 KiB (6.00 MiB)`，理论释放 `18 MiB` |
| 加载提示卡片 | 旧提示 `"L1 R1 PAD - MENU"` | 支持 6 阶段进度状态，`READY` 提示 `"PAUSE -> REVO-FX"` |
| 发行包 | 常驻版 + 单次版双 ELF | 仅保留常驻版 `ps5-revofx.elf` + `SHA256SUMS.txt` |

---

## 六、验收标准

### 6.1 设置系统验收
- 17 个设置完整可用，中英文文本一一对应，帮助说明完整。
- 跨启动持久化恢复，双端修改实时同步，互斥选项不会同时生效。
- 超分辨率快速连续切换仅在 500 ms 防抖后应用最终选择。
- 恢复默认设置需二次确认，不清空着色器缓存、诊断报告或第三方 VRR 设置。
- 单一 `perf_overlay` 枚举彻底消除底部统计条与游戏 FPS 冲突。

### 6.2 真机性能验收（PS5 / PS5 Slim FW 12.20）

| 指标 | 验收目标 |
|---|---|
| 游戏平均帧率 | ≥ 29.9 FPS |
| 正常帧时间 | ~33.33 ms |
| P95 帧时间 | ≤ 35 ms |
| P99 帧时间 | ≤ 37.5 ms |
| ≥ 50 ms 帧占比 | ≤ 0.1% |
| 自动画质降级 | 0 |
| 运行中动态分辨率变化 | 0 |
| 设置保存丢失 | 0 |
| 意外 HDMI 重新配置 | 0 |

> **压力说明**：默认 `自动` 已切换为 `FSR4 SOLIZ`（`4K: 1152p → 4K` / `2K: 1440p Native AA`）以降低 GPU 负载并留出更高 30 FPS 余量；可切换 `FSR4 FULL`（`4K: 1080p → 4K` / `2K: 1260p → 2K`）。仍需在高速驾驶、密集植被、雨夜、战斗、人群、HDR、VRR 与待机恢复等场景重点实测与验证 `mv_corrupt` 与热切稳定性。
