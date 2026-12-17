# 组级删除/消融清理计划（2026-12-17）

> 目的：把“继续删什么”拆成可逐个下令的组。**不是重写**；是按组临时禁用 → 测端到端 → 无贡献才删除，有命中就保留。
> 当前基线：`origin/master d5b011c`，clean；C4 444 条（calibrated 2 / comment 22 / uncalibrated 420）；px manifest 76 条（legacy 61）；多尺度 core 66/66 exit0、gate 6；C1 holdout P0/V0/S0。
> 本文件只定义分组与执行协议；G1 尚未执行，等命令。

## 0. 原则

- 一次只做**一个组**；用户明确命令后才执行，不顺手做下一组。
- **不改阈值/门/判定逻辑**来换删除；不新增 px/luma/chroma 阈值；不新增生产环境开关。
- 组级禁用用**临时本地 patch/worktree**（不提交、不留在生产）；禁用语义按组定义。
- 行为证据：baseline5（GP5+核心 dump）、C3 12、多尺度 core 66；组相关层/C++/pytest/health；对比核心输出（staff/rests/measure/audit/GP5）逐字节差异。
- **不需要真 GP5** 的删除：死代码/重复实现/零贡献规则/纯警告或账本/无行为变化。**需要 C1**：有命中规则/主阈值/为简化接受损失。
- 有命中就保留（或折叠），不为了行数牺牲识别；删除后必须同步 tests/C4/px manifest/docs/spec，C4 重建、health/检查全绿。
- 报告必须列：组名、禁用什么、before→after、删除文件/行数、C4/px 变化、覆盖归属、未做/风险；没有真 holdout 不宣称泛化。

## 1. 组总表

| 组 | 名称 | 状态 | 范围（概要） | 主要证据/预期 |
|---|---|---|---|---|
| **G1** | purify/video tint overlay 清理 | **READY（第一组）** | `wipe_tint_overlays` + 调用/警告/4 C4 constexpr/6 px legacy/`video_trim_test` | 绝对光度阈值最集中；先验证，可能 load-bearing |
| G2 | 默认关闭的 music ROI / UI profile trim | AUDIT | `ui_trim.cpp` 的 `music_roi_trim` 分支、`detect_ui_profile`、`music_roi.cpp`、`video_flow` wrapper、`PurifyOptions::music_roi_trim`(default false) | 默认关；可能只有测试在用 → 候选整组删；先查引用/配置 |
| G3 | rest 谱线残条合并 | CANDIDATE | `rest_candidates.cpp` 的 `kLineResidueMaxHeightDeg`(0.05deg)、残条合并与 `count_hook_bands` 守卫 | 小范围；ablate 看 rest 合并/F1 |
| G4 | purify UI mask 绝对光度阈值 | CANDIDATE | `mask/ui.cpp` 的 14 条 C4 constexpr（kDarkGray/kUniformDarkMean/kColoredSpread/kColoredMean/kEdgeDarkMean/kScrollbarColorDelta 等）+ px manifest | V 截图 UI 处理；可能 load-bearing，先 ablate |
| G5 | system band spacing / 块分类启发式 | CANDIDATE | `band_spacing.cpp` 的 spacing 聚类、TAB 比例/块分类/`1.6×` 离群线剔除 + `SystemDetectParams` spacing 键 | 系统检测主干，可能 load-bearing；先 ablate |
| P1 | V raw-deskew-before-clean / border | **PROTECTED** | `strip_border_dark_artifacts`（含孔洞填充）、`rotate_to_level_in_place`、`ink_bounds` 裁白边、`stitch_plan.cpp` raw fallback、`video_flow` | V-M2：m2 .5155→.9980/69/0 gate；删会退 m2/p2 |
| P2 | V clean 基础 | **PROTECTED** | `edge_ui_bounds`、`whiten_masked`、`ink_bounds`、`find_content_box`、`content_box` | V-M2 依赖；P/L 基础；不整组删 |
| P3 | seam 行噪声 5×5 平滑 | **PROTECTED** | `seam_dedupe.cpp` `kRowNoiseSmoothHalfSpanPx=2`、5×5 盒式均值、row_ncc | C3-noise：hanabi σ8/15 F1 .8916→1.0、fab 46→0；删会退噪声 |
| P4 | head 粗峰 top-64 overflow 补漏 | **PROTECTED** | `scan.cpp` `kMaxCoarsePeaks=64`、overflow 复核 | C3-staff：staff_gallery contrast/jpeg head 641→648/648；待自适应候选预算替代 |
| P5 | head solid interior 检查 | **PROTECTED** | `head.check.solid_interior`、`kSolidInteriorInkMin` 等 | da_shi −36 heads；有命中 |
| P6 | head hollow geometry 检查 | **PROTECTED** | `head.check.hollow_coverage_narrow`、`head.check.whole_note_geometry`（hollow_gate 已折入） | narrow −7、whole −2；有命中 |
| P7 | head offstaff placement | **PROTECTED** | `head.placement.offstaff_tolerance`、scan/offstaff 观测量、`off_staff_*` | canonical 3564、C3 old_man −1；有命中 |
| P8 | rest extra-hook 模板门 | **PROTECTED** | `rest.template.extra_hook_gate`、`accepts_hook`、16/32 分钩模板 | canonical 929、−269 rests；有命中 |
| P9 | rest TAB-clear / tab_unavailable | AUDIT | `rest.check.tab_unavailable` trace + `evaluate_rest_glyph` tab_clear（行为已折叠） | canonical 0、archived 10；可单组 ablate，暂留 |
| P10 | rest 0 触发 guard | AUDIT | `rest_decision.hpp` 的 full_bar（活跃）+ 其余 5 个当前 0 触发 guard | full_bar 触 21 flags；其余需可达性证明，0 触发≠可删 |
| A1 | C4/px 账本清理 | ACCOUNTING | 非判定机械常量转豁免、源码已删条目移除、px manifest legacy 降预算 | 无行为；不是删阈值；C4 strict 必须有证据 |
| L1 | 存量绝对 px/光度阈值族 | BACKLOG | tint/UI/stitch/measure/skeleton 内联 luma 170/200、px 线距等（C4 420 uncal、px 61 legacy） | 按 PX-1 纪律逐项相对化/补 measured；不是组级删除对象 |

> 组号后续可调整；用户命令“执行 Gx”只做该组。G1 之外的候选组先做审计/ablation 报告，不直接删。

## 2. G1 具体内容（第一组，READY）

**范围**

- `src/purify/video/frame_cleanup.cpp:42` `wipe_tint_overlays(common::Image&)`（约 112 行）。
- `src/purify/video/ui_trim.cpp:31` 唯一调用；`ui_trim.cpp:83` `tint_overlay_removed` 警告。
- `src/purify/video/internal.hpp:26` 声明。
- `src/purify/tests/unit/video_trim_test.cpp`（3 处直接调用；162 行里其余是 music ROI 测试，不属 G1）。
- C4：`cal.ce.purify.video.frame_cleanup.{kMinChroma,kMinBright,kStrongChroma,kMinNoiseSamplePixels}` 共 4 条。
- px manifest（G1 专属 6 条）：3 个光度常量 + `kMinNoiseSamplePixels` + `noise_floor_chroma >= 4` + 5×5 blur。
- docs：`docs/spec/purify_spec.md` 及现有 tint 说明。

**不属于 G1（不能动）**：`strip_border_dark_artifacts`/孔洞填充、`rotate_to_level_in_place`、`ink_bounds`、`edge_ui_bounds`、`whiten_masked`、`find_content_box`、`music_roi`/`ui_profile`、raw-deskew fallback、其它层。

**逻辑**：半透明彩色高亮 → 三通道取最大去色（保留浅灰谱线）；深色高饱和不透明 UI → 涂白；噪声页（chroma p25≥4）开关 5×5 均值色 + 按噪声底抬高 chroma 门。绝对阈值：`kMinChroma=8`、`kMinBright=120`、`kStrongChroma=60`、`kMinNoiseSamplePixels=4096`、`noise_floor_chroma>=4`、`5×5`、`(9*floor+1)/2`、`2*min_chroma`。

**临时禁用语义**：patch 掉 `wipe_tint_overlays` 调用（或让函数立即返回 0），保留 warning 代码便于对比；其它 V 清理流程不变。禁止生产 env 开关、禁止改任何阈值。

**验证**：baseline5（尤其 V hanabi/da_shi）、C3 12、多尺度 core 66；记录核心输出/GP5 diff、F1/measures/结构门、`tint_overlay_removed` 次数；C++ purify/measure、pytest、health 7、C4 strict、px strict。

**判定**

- 核心输出全同/无门或 F1 变化 → 整组删除：函数+调用+声明+warning+4 C4+6 px+相关测试/文档；预期生产约 −120 行；C4 444→440（comment 22→21、uncalibrated 420→417；calibrated 2 不变）；px manifest 76→70、legacy 61→55；重建 registry/evidence、更新预算。
- 只在无 truth V 或 warning 变化 → 不删，报告证据后再定。
- F1/结构门下降 → 保留；相对化另开组，不混删除。
- 现有注释称 `vuai 7-8/26-27、stay 5-6/24` 实测依赖 tint；C3 hanabi rotate 曾出现 `tint_overlay_removed`，所以 **G1 很可能 load-bearing**，先验证不预判必删。

## 3. 组级执行协议（每个 Gx 相同）

1. 开工：确认 clean HEAD；不改其它组；读取本组文件/测试/C4/px；先报告组内基线（当前行为/命中）。
2. 临时禁用：在本地 patch 或临时 worktree 按该组定义的语义禁用；**不提交禁用代码、不加生产 env 开关**。
3. 运行：baseline5、C3 12、多尺度 core 66；组相关 C++/pytest；如涉及 C4/px，重建/检查。
4. 对拍：GP5、staff/rests/measure/audit/skeleton/writers；记录 diff 文件、F1、结构门、warning 计数、trace（如预期变）。
5. 决策：
   - **DELETE**：核心输出无变化、无独立贡献/纯死项 → 删除源码/tests/C4/px/docs；root 重建、全测、health、检查；commit + plan 附录。
   - **KEEP**：有命中/有门或 F1 损失 → 记录 ablation，保留；可另开“相对化/替换”组，但不能把替换伪装成删除。
   - **AUDIT**：只在无 truth 场景变/证据不足 → 留原样，记录待 C1。
6. 报告：组名、before→after、删除行数/条目、C4/px 变化、覆盖归属、验证真实输出、未做/风险。≤30 行。

## 4. 当前快照（执行前）

- 测试：C++ 577 cases / 20,279 assertions（common 20、CLI 73、measure 136、skeleton 89、writers 83、purify 126、recognition 50）；pytest 482 passed/5 skipped；health 7/7。
- C4：444（calibrated 2 / comment 22 / uncalibrated 420）；px manifest 76（legacy 61；mechanical 2、operational 13）。
- 多尺度 core：66/66 exit0，gate 6（hanabi m2@0.70 rest 2、kletka ±2°@0.70 2格、hanabi σ15 3格）；full 156 未跑。
- C3：V m2 F1 .9980/69/0 gate；C3 109 未全量重跑；C1 P0/V0/S0。
- 任务板 pending 0；之前完成的组：PX-1、RESCUE-1/DE-RESCUE、CAL-1、V-M2、GRID-2、两轮 TEST-COMPRESS、deadcode sweep。

## 5. 命令约定

- 用户说“**执行 G1**” → 只做 G1 的临时禁用+矩阵+删除/保留判定。
- 用户说“**先审计 G2**” → 只做引用/配置/测试盘点，不删。
- 未明确组号时，不把多个组混在一个 commit。
