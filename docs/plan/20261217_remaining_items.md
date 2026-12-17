# 20261214 计划未完成项（抽取）

从 `20261214_architecture_algorithm_plan.md` 抽取的**未完成/未开始/残余**项；编号保持原样，不重新编号。主计划保留原处，不再作为进度依据。状态截至 2026-12-17（HEAD `3ed55ad`）。

## A

### A6 — config 单源（小残余）
- 现状：`spec_covered 52/53`；唯一剩余是 recognition `string_count` optional-hint skip（其余为显式豁免，`StaffSymbolOptions` 等有意保持 API 默认、不接 TOML）。
- 未完成：该 optional hint 的覆盖/关闭；无其它 A6 行为项。

### A12 — 二级模块契约（残余）
- 现状：measure 契约/依赖已收口（`MeasureInput`、strict-submodules 0 legacy）。
- 未完成：其它层二级契约仍以文档为主，未接统一检查器（原 `A12 其它层契约未接检查器`）。

> 其余 A1–A5、A7–A11 已完成。

## B

无未完成项：B1–B7 已完成/落地（B7 是持续验收纪律；B6 保留的 5 个 0 触发 guard 是保留项，不是未完成）。

## C

### C1 — 真实 GP5 holdout（未开始，缺数据）
- 审计：**P=0/2、V=0/1、S=0/1，satisfied=False**。
- 现有 5 个有 GP5 truth 的单元全在 dev；`HOLDOUT_UNITS`（da_shi/stay_with_me/yuai）只有 audit/stitch 观测，无完整 GP5/staff/expected truth；S 无评估单元；V 语料/truth 只在本地、不入库。
- 需要：新的 P≥2、V≥1、S≥1 独立来源 + 完整 truth + 冻结 sha/许可；采集/标注规格见 `docs/review/20261214_audit_evidence/calibration/holdout_plan.md`。

### C3 — LOO/扰动/OOD/消融/敏感性（部分完成）
- 已完成：扰动协议、旧树 109 条件全量、rescue/check 消融、多尺度 core 66（V-M2 后 gate 8→6）。
- 未完成：最终 exe 上 C3 109 全量未重跑；基于 C1 holdout 的 OOD/LOO 未做（C1 缺）；多尺度 full 156 未跑；holdout 上敏感性/消融未复核。

### C4 — 决策 trace + 阈值校准 registry（部分完成）
- 已完成：444 条 registry、trace schema v2、`--strict-evidence` 入 health、px manifest（76 条，legacy 61）、evidence/manifest 基线。
- 未完成：444 条中 **calibrated 2 / comment_only 22 / uncalibrated 420**；**442 条缺 measured**；`owner_unassigned 440`、`selection_method_unrecorded 440`；61 条 px legacy 存量；`derivation` 只查存在/单位/owner/selection，`measured` 只查形状/正负/锚定，不验证独立性；`RestThresholds.types` 84 值仍 `out_of_scope`。
- 需要：C1 独立数据 + 逐项 measured/derivation/owner/selection；不编造分布。

> C2/C5/C6 已完成。

## P2（性能/门禁/工具/文档/拆分）

### P2-1 — 线程嵌套（未做）
- `cv::setNumThreads` 线程策略/worker 嵌套评估；kletka timings A/B，稳定字段/GP5 一致。

### P2-2 — per-cell 预处理/线 mask 复用（未做）
- `CellInk`/缓存一次计算供 head/rest/TAB/audit 复用；输出逐字节不变 + timings A/B；不改阈值。

### P2-3 — rest 热点与 S/V 回退性能（未做）
- rest 粗筛/早拒/响应复用、`find_multi_rests` 复算；V `match_vertical`/`stitch_sequence`/row assembly 按需化；S/整帧/多行基线。

### P2-5 — 测试拓扑（未做）
- 跨层 golden / env-gated fixture / CLI 参数/退出码表驱动 / 多行、窄尾 6/8、窄首格、TAB-only、单 TAB 线、休止后/dead tie、跨小节 tie 金丝雀；非 env-gated 小静态 fixture。

### P2-7 — 文档漂移（部分）
- 批改部分完成；未逐项关闭的漂移清单（outline/旧事件表/spec 计数、旧审计结论标注等）仍在原计划 §P2-7。

### P2-8 — 死代码/大函数/TU 拆分（基本完成，残余）
- 主要拆分已完成（page_finalize、gp5 encode、assemble/rhythm、header、validate 等），dead code sweep 两轮已做。
- 残余：大文件/长函数/测试体量仍可逐项审计；测试树仍约 3.45 万行（两轮压缩后）。

## P0 残余

### P0-5 — 加线 ledger mask
- 仍 TODO（accepted/rejected evidence + slides mask/计数中的 ledger mask 部分）。

### P0-16 — 窄首格
- 目前只有结构测试，缺真实样本级覆盖。

### P0-8 — S 页映射（验证残余）
- 映射修复/测试已有；但无真实 S 语料验证（与 C1 的 S=0/1 同源）。

### P0 验证收尾（无独立编号）
- audit golden 需重冻；未跑全量 `run_assessment`/真实 VLM。

## 未编号的当前残余（后续波次产生，非原计划编号）

- **多尺度 core**：66/66 exit0，仍有 6 gate failures：hanabi `m2×0.70` rest 2 门、kletka `±2°×0.70` 2 格、hanabi `noise σ15` 3 格；full 156 未跑。
- **`stay_with_me`**：当前 exe 仍 `E_WRITE: measure 93 beat 5: 同拍同弦重复`（exit 2）；无 truth，未定位是数据约定还是产品问题。
- **V-M2 残余**：`rotate_m2deg` 仍有 1 个 TAB 品数 FN（F1 .9980）；rest 侧门（`rest_tab_clear`/`rest_glyph_f1`/`rest_fabrication`）在部分 scale 残余。
- **阈值/px 存量**：tint 绝对 `kMinChroma 8`/`kMinBright 120`/`kStrongChroma 60`/p25≥4/5×5、`kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096`、40+ 条绝对光度/px 门仍 legacy/uncalibrated；`check_px_thresholds.py`/tests 有 8 项 ruff 小风格未清；内联几何谓词无 AST 硬门。
- **测试**：两轮压缩后仍有 `test_staff_fixture` 497、`test_protocols.py` 910、`test_report_c6` 661、`test_check_layers` 543、`test_cli` 423 等未压；再压需牺牲唯一覆盖。
- **组级删除/参数迁移**：尚未执行（参数事实见 `docs/spec/{purify,skeleton,measure}_parameters.md`；原清理分组计划已撤回）。
