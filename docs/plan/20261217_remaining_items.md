# 20261214 计划未完成项（抽取）

从 `20261214_architecture_algorithm_plan.md` 抽取的**未完成/未开始/残余**项；编号保持原样，不重新编号。主计划保留原处，不再作为进度依据。状态截至 2026-12-17（HEAD `3ed55ad`）。

## 已完成（本轮）

- 过时文档归档（已经完成）：旧计划、旧审计/评审、旧 Python v0 调研、旧 manual_review 计划、旧 C1 holdout 计划移入 `docs/archive/`；当前权威架构/规范/评估证据保留；`20261214` 主计划按约定原处保留。归档说明见 `docs/archive/README.md`。

> **C1 口径（2026-12-17 用户确认）**：C1 就是**扩充测试集**（增加真实单元/GP5 truth/测试覆盖），不再要求“未参与调参的 holdout”，也**不作为任何事项的前置或准入门**；C3/C4/P0 等都不等待 C1。是否具备泛化证据只按实际测试覆盖表述。

## A

### A6 — config 单源（已经完成）
- 完成：`recognition_spec.md` 补 `recognition.toml` 默认值表，`string_count` 的 optional-hint 语义有 spec 覆盖；`spec_covered 53/53`（唯一 skip 仍是该 optional hint 的 struct 标量比较，行为由 recognition `config_test` 的 0/4..12/1..3 用例覆盖）。
- 无其它 A6 行为项。

### A12 — 二级模块契约（残余）
- 现状：measure 契约/依赖已收口（`MeasureInput`、strict-submodules 0 legacy）。
- 未完成：其它层二级契约仍以文档为主，未接统一检查器（原 `A12 其它层契约未接检查器`）。

> 其余 A1–A5、A7–A11 已完成。

## B

无未完成项：B1–B7 已完成/落地（B7 是持续验收纪律；B6 保留的 5 个 0 触发 guard 是保留项，不是未完成）。

## C

### C1 — 扩充测试集（未开始，缺数据；S 暂缺）
- 口径：C1 是增加真实测试单元与 GP5 truth/覆盖，不是 holdout 准入门；不阻塞其它任何事项（包括 C3、C4、规则删除、P0-8/P0-16）。
- 现状：5 个有 GP5 truth 的单元（P4 + V1）已在测试集内；`HOLDOUT_UNITS`（da_shi/stay_with_me/yuai）只有 audit/stitch 观测，无完整 GP5/staff/expected truth；S 仍暂缺（无评估单元）；V 语料/truth 只在本地、不入库。
- 未完成：补充新的真实 P/V/S 单元与完整 truth（优先补 S 与未见来源）；truth 来自权威 GP5/谱面或人工核对，不由流水线输出反推；来源/许可/核对记录如实登记。原 P≥2、V≥1、S≥1 只作覆盖率目标参考，不是门禁。
- 覆盖观测：`tools/assessment/protocols/holdout_audit.py` 的 P=0/2、V=0/1、S=0/1 只作现有 split 的缺口记录；`--strict` 不接入 health，不作为任何事项的前置。

### C3 — LOO/扰动/OOD/消融/敏感性（部分完成）
- 已完成：扰动协议、旧树 109 条件全量、rescue/check 消融、多尺度 core 66（V-M2 后 gate 8→6）。
- 未完成：最终 exe 上 C3 109 全量未重跑；现有/新增测试单元上的 OOD/LOO 未做（不依赖 C1）；多尺度 full 156 未跑；敏感性/消融未在扩充后的测试集上复核。

### C4 — 决策 trace + 阈值校准 registry（部分完成）
- 已完成：444 条 registry、trace schema v2、`--strict-evidence` 入 health、px manifest（76 条，legacy 61）、evidence/manifest 基线。
- 未完成：444 条中 **calibrated 2 / comment_only 22 / uncalibrated 420**；**442 条缺 measured**；`owner_unassigned 440`、`selection_method_unrecorded 440`；61 条 px legacy 存量；`derivation` 只查存在/单位/owner/selection，`measured` 只查形状/正负/锚定，不验证独立性；`RestThresholds.types` 84 值仍 `out_of_scope`。
- 需要：逐项 measured/derivation/owner/selection；可用现有测试/网格/新增单元的数据并记录来源与口径，不编造分布；不依赖 C1。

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
- 映射修复/测试已有；但无真实 S 语料验证（S 仍暂缺；属测试数据缺口，不依赖 C1）。

### P0 验证收尾（无独立编号）
- audit golden 需重冻；未跑全量 `run_assessment`/真实 VLM。

## 未编号的当前残余（后续波次产生，非原计划编号）

- **多尺度 core（基线 fea5e92f）**：66/66 exit0，6 gate-failing cells：hanabi `m2×0.70` rest 2 门、kletka `±2°×0.70` 2 格、hanabi `noise σ15` 3 格（修复在途/已实现待回归）。
- **多尺度 full 156（基线 fea5e92f，已跑）**：156/156 exit0、crashes 0、无 timeout、**13 个 gate-failing cells / 71 条 gate**（core 6 + 新增 7）。新增 7：`V_contrast/hanabi/contrast-0.90×0.70`（F1 .6311）、`V_dpi/hanabi/dpi-150×0.70`（actual 0，F1 null）、`dpi-200×0.70`（F1 .1838）、`dpi-200×1.00`（F1 .9277）、`dpi-200×1.40`（F1 .6311）、`P_jpeg/kletka/jpeg-q80×1.40`（多 1 个 intoFromBelow slide）、`P_contrast/kletka/contrast-1.10×0.70`（多 1 个 intoFromAbove slide）；后两格仅 `tab_slide_notes` 门失败，F1 1.0。V_jpeg 12/12、V_screenshot 6/6 通过。仅作 C3 回归网格（非 C1/泛化）；证据 `build/tmp/grid_full_baseline/`。V 新增失败诊断在途。
- **`stay_with_me`**：当前 exe 仍 `E_WRITE: measure 93 beat 5: 同拍同弦重复`（exit 2）；无 truth，未定位是数据约定还是产品问题。
- **V-M2 残余**：`rotate_m2deg` 仍有 1 个 TAB 品数 FN（F1 .9980）；rest 侧门（`rest_tab_clear`/`rest_glyph_f1`/`rest_fabrication`）在部分 scale 残余。
- **阈值/px 存量**：tint 绝对 `kMinChroma 8`/`kMinBright 120`/`kStrongChroma 60`/p25≥4/5×5、`kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096`、40+ 条绝对光度/px 门仍 legacy/uncalibrated；`check_px_thresholds.py`/tests 的 8 项 ruff 小风格**已经完成**；内联几何谓词无 AST 硬门。
- **测试**：两轮压缩后仍有 `test_staff_fixture` 497、`test_protocols.py` 910、`test_report_c6` 661、`test_check_layers` 543、`test_cli` 423 等未压；再压需牺牲唯一覆盖。
- **组级删除/参数迁移**：尚未执行（参数事实见 `docs/spec/{purify,skeleton,measure}_parameters.md`；原清理分组计划已撤回）。
