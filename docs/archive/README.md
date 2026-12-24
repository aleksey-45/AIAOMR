# docs/archive：过时文档归档索引

本目录只存放**过期历史资料**（旧计划、旧 review / 审计、旧调研与旧设计稿），**不作当前指令**。
归档正文保留当时表述：接口、路径、阈值、指标、任务状态与结论都可能已经过时，不要按归档文档实现或验收。
本索引只说明归档范围与入口，不重述各文档结论。

## 当前权威（以这些为准，不在本目录）

- 操作纪律：[AGENTS.md](../../AGENTS.md)
- 架构与评估：[outline.md](../architecture/outline.md)、[module_contracts.md](../architecture/module_contracts.md)、[threshold_policy.md](../architecture/threshold_policy.md)、[assessment.md](../architecture/assessment.md)
- 规格：`docs/spec/*_spec.md`（如 [manual_review_spec.md](../spec/manual_review_spec.md)）
- 计划与进度：[20261217_remaining_items.md](../plan/20261217_remaining_items.md)；[20261214_architecture_algorithm_plan.md](../plan/20261214_architecture_algorithm_plan.md) 留在 `docs/plan/`，仅作历史主计划、不再维护
- 当前审计与证据：[20261214_architecture_audit.md](../review/20261214_architecture_audit.md)、[20261214_algorithm_audit.md](../review/20261214_algorithm_audit.md)、[20261214_audit_evidence/](../review/20261214_audit_evidence/) 保留在 `docs/review/`，不归档
- 构建与入口：[build.md](../build.md)、[README.md](../../README.md)

## 归档范围与规则

- 归档对象：被后续实现/决策取代的旧 plan、旧 review / audit、旧 survey、旧 manual_review 设计稿与旧格式说明；共 66 份（`plan/` 35、`review/` 22、`survey/` 7、`architecture/` 1、`spec/` 1）。
- **不归档**：`docs/plan/20261214_architecture_algorithm_plan.md`（历史主计划）、`docs/plan/20261217_remaining_items.md`（当前未完成项），以及 `docs/review/20261214_*`（20261214 audit 与 `20261214_audit_evidence/`，仍为当前审计证据）。
- `docs/architecture/manual_review.md`（旧版人工审核计划）已移入本目录 `architecture/`；人工审核图的现行规范是 [docs/spec/manual_review_spec.md](../spec/manual_review_spec.md)。
- 旧 GP5 二进制格式说明 `docs/spec/gp5_format_notes.md`（2026-12-24 GP5 → GP7 迁移后不再适用）已移入本目录 `spec/`；现行格式说明是 [docs/spec/gp7_format_notes.md](../spec/gp7_format_notes.md)。
- 旧 `holdout_plan.md`（原 `docs/review/20261214_audit_evidence/calibration/holdout_plan.md`）已归档至 `review/holdout_plan.md`，不再生效；**C1 现口径为“扩充测试集”**。此处只记录这次归档与改名背景，不展开旧 holdout 口径；以 AGENTS.md、threshold_policy.md、remaining_items 为准。
- 归档文档内的 Markdown 相对链接已按新位置 rebase（归档层在 `docs/archive/` 下，指向活跃文档需多退一级，指向仓库根文件需退三级）；正文语义未改。
- 后续新增归档按 `plan/`、`review/`、`survey/`、`architecture/` 分类放入，并在本索引登记；不要再把过期文档留在活跃目录。

## 已知无法解析的历史链接

以下链接按新位置保留，但本机/仓库中已无对应目标，仅作历史线索（与旧正文引用的本地产物一致）：

- `plan/20261205runtime_test_optimization.md` 中指向 `src/skeleton/system/lines.cpp` 的链接：该源文件已删除（历史引用）。
- `review/m1_review.md` 中指向 `assessment/review/202611131323/...` 的审核图与目录：当时的审核产物，`assessment/review/` 已被 `.gitignore` 排除且该目录已不在本机。
- `plan/20261120time_signature_plan.md`、`survey/survey.md` 中指向仓库根 `archive/aiaomr-python-v0/...` 的链接：旧 Python v0 本地 oracle，`.gitignore` 不入库；有本地归档才可打开。

## 索引

### plan/（35 份）

- [20261113decouple_plan.md](plan/20261113decouple_plan.md) — 20261113 decouple plan：M1 解耦与文件拆分计划
- [20261113skeleton_plan.md](plan/20261113skeleton_plan.md) — 20261113 skeleton plan：骨架层迁移/实现计划与旧项目价值评估
- [20261116skeleton_plan.md](plan/20261116skeleton_plan.md) — 20261116 skeleton 计划（M2）v1.1
- [20261117measure_plan.md](plan/20261117measure_plan.md) — 20261117 measure 计划（M3）v1.0
- [20261117skeleton_s2_targets.md](plan/20261117skeleton_s2_targets.md) — skeleton M2：S2 目标与 truth 口径（Lead 实测，2026-11-17）
- [20261118rest_plan.md](plan/20261118rest_plan.md) — 20261118 休止符识别计划（R 阶段）v0.6
- [20261119notehead_stem_plan.md](plan/20261119notehead_stem_plan.md) — 20261119 符头/符干检测计划（休止符之前）
- [20261120time_signature_plan.md](plan/20261120time_signature_plan.md) — 20261120 拍号中途变换识别计划 v0.1
- [20261121perf_space_plan.md](plan/20261121perf_space_plan.md) — 20261121 峰值内存优化计划（审核稿）
- [20261121single_source_plan.md](plan/20261121single_source_plan.md) — 20261121 单一真相来源与代码瘦身计划 v0.1
- [20261121staff_time_plan.md](plan/20261121staff_time_plan.md) — 20261121 staff 时间优化计划（审核稿）
- [20261122beams_plan.md](plan/20261122beams_plan.md) — 横梁检测计划（当前实现）
- [20261122flags_plan.md](plan/20261122flags_plan.md) — 符尾检测计划（历史设计，已废弃）
- [20261124accidental_dot_plan.md](plan/20261124accidental_dot_plan.md) — 小节内临时记号与附点（staff 子阶段）
- [20261124flag_bay_plan.md](plan/20261124flag_bay_plan.md) — 符尾白色区域计数计划（v0.3）
- [20261124rest_template_plan.md](plan/20261124rest_template_plan.md) — 休止符模板匹配计划（v0.6）
- [20261127connection_marks_plan.md](plan/20261127connection_marks_plan.md) — 连线/奏法记号盘点与 slide 实现方案（2026-11-27）
- [20261127purify_system_plan.md](plan/20261127purify_system_plan.md) — 20261127 把“系统行（乐谱行）识别”上移到 purify 的计划 v0.1
- [20261128unordered_video_plan.md](plan/20261128unordered_video_plan.md) — 无序视频截图：按行切分 + 骨架按小节号排序（2026-11-28）
- [20261129audit_v3_plan.md](plan/20261129audit_v3_plan.md) — audit v3：归一化解释覆盖与反过拟合规格（Phase 0 盘点）
- [20261129mask_refine_plan.md](plan/20261129mask_refine_plan.md) — measure 残差审计 mask 精修计划（2026-11-29）
- [20261129performance_plan.md](plan/20261129performance_plan.md) — 性能优化计划（2026-11-29）
- [20261129review_ownership_plan.md](plan/20261129review_ownership_plan.md) — 20261129 review 归属与 common 准入计划
- [20261129simplify_plan.md](plan/20261129simplify_plan.md) — 20261129 简洁化与死债清理计划
- [20261129stitch_v2_plan.md](plan/20261129stitch_v2_plan.md) — Stitch v2：行身份模型规格与逐输入特判盘点（2026-11-29，Phase 0）
- [20261129system_stitch_plan.md](plan/20261129system_stitch_plan.md) — V 截图跨帧系统行拼接计划（2026-11-29）
- [20261129unified_geometry_plan.md](plan/20261129unified_geometry_plan.md) — V/P 统一几何方案（Phase 0：过拟合盘点 + 规格 + parity 计划）
- [20261201p1_fix_plan.md](plan/20261201p1_fix_plan.md) — P1 修复计划：先修“会静默产错数据”的几处（2026-12-01）
- [20261202assessment_gate_plan.md](plan/20261202assessment_gate_plan.md) — assessment 门禁与覆盖细化计划
- [20261202structure_consolidation_plan.md](plan/20261202structure_consolidation_plan.md) — 目录收敛计划（子目录结构）
- [20261205runtime_test_optimization.md](plan/20261205runtime_test_optimization.md) — 运行 / 测试速度优化分析（2026-12-05）
- [assessment_migration.md](plan/assessment_migration.md) — assessment 迁移计划
- [m1_coordination.md](plan/m1_coordination.md) — M1 协同计划：recognition × purify 并行
- [purify_plan.md](plan/purify_plan.md) — purify 实现计划
- [recognition_plan.md](plan/recognition_plan.md) — recognition 实现计划

### review/（22 份）

- [20261129constant_semantics_audit.md](review/20261129constant_semantics_audit.md) — 页面级常量语义审计（2026-11-29）
- [20261129geometry_parity.md](review/20261129geometry_parity.md) — P/V 归一化几何 parity（M1）摘要
- [20261129phase2_semantics_audit.md](review/20261129phase2_semantics_audit.md) — 第二阶段语义审计：量纲 / 页面比例 / cap / 假契约
- [20261129writer_semantics_audit.md](review/20261129writer_semantics_audit.md) — writer 层只读审计（2026-11-29）
- [20261201stupid_code_audit.md](review/20261201stupid_code_audit.md) — “过于愚蠢的代码”审计（2026-12-01）
- [20261205speed_audit.md](review/20261205speed_audit.md) — 速度审计：运行 / 测试 / 编译（2026-12-05）
- [ai_code_antipatterns_20261129.md](review/ai_code_antipatterns_20261129.md) — AI 编程常见错误：业界证据与本仓对照（2026-11-29）
- [coupling_review.md](review/coupling_review.md) — M1 耦合与拆分 review
- [dssxk_missed_audit.md](review/dssxk_missed_audit.md) — da_shi_sui_xiong_kou 疑似漏检审计与修复（task-24）
- [hanabi_stitch_review.md](review/hanabi_stitch_review.md) — hanabi 拼页 review（2026-11-13，系统带级拼接）
- [holdout_plan.md](review/holdout_plan.md) — C1 真 GP5 holdout 缺口与采集/标注规格（2026-12-17，CAL-1）；旧 holdout 计划，已废止
- [m1_review.md](review/m1_review.md) — M1 review：recognition + purify
- [m2_skeleton_review.md](review/m2_skeleton_review.md) — M2 skeleton review（P 类 + hanabi 结构门）
- [m3tab_review.md](review/m3tab_review.md) — M3-TAB review（TAB 读谱阶段）
- [module_deadcode_audit_20261129.md](review/module_deadcode_audit_20261129.md) — 模块内耦合与死代码 / 啰嗦写法审计（2026-11-29）
- [other_v_stitch_review.md](review/other_v_stitch_review.md) — 另外两个 V 单元拼页 review（2026-11-16，墨迹自适应白边）
- [perf_antipatterns_20261128.md](review/perf_antipatterns_20261128.md) — 性能反模式清单（2026-11-28）
- [perf_pipeline_baseline.md](review/perf_pipeline_baseline.md) — 流水线性能基线：输入到 TAB 识别
- [perf_pipeline_metrics_20261120.md](review/perf_pipeline_metrics_20261120.md) — 流水线性能量化报告（2026-11-20）
- [perf_time_memory_20261128.md](review/perf_time_memory_20261128.md) — 时间与内存性能分析（2026-11-28）
- [space_optimization_20261121.md](review/space_optimization_20261121.md) — 峰值内存优化实施记录（S0/S1/S3a/S4，2026-11-21）
- [staff_time_optimization_20261121.md](review/staff_time_optimization_20261121.md) — staff 时间优化实施记录（T1–T3.2，2026-11-21）

### survey/（7 份）

旧版 Python v0 框架审计与 C++ 重构调研（2026-11-12 前后），仅作历史；现行架构以 `docs/architecture/outline.md` 为准。

- [survey.md](survey/survey.md) — AIAOMR C++ 重构 · 旧版审计与新架构调研（survey）
- [README.md](survey/README.md) — 旧版框架审计索引（Python v0）
- [01-runtime-core-cli.md](survey/01-runtime-core-cli.md) — 审计 01：运行时底座（kernel / events / CLI 编排 / eval）
- [02-locate-cv.md](survey/02-locate-cv.md) — 02 · 定位与视觉几何证据层审计（旧 Python v0）
- [03-music-structure.md](survey/03-music-structure.md) — 审计 03：乐理语义、结构打分、验算与装配（旧 Python v0）
- [04-ai-measure-write.md](survey/04-ai-measure-write.md) — 审计 04：模型调用层、AI 决策边界与 GP5 输出层（旧 Python v0）
- [05-quality-corpus.md](survey/05-quality-corpus.md) — 05 · 验证资产与工程实践审计（旧 Python v0 → C++ 重写）

### architecture/（1 份）

- [manual_review.md](architecture/manual_review.md) — 人工审核输出（manual review）计划（旧版设计稿；现行规范见 [docs/spec/manual_review_spec.md](../spec/manual_review_spec.md)）

### spec/（1 份）

- [gp5_format_notes.md](spec/gp5_format_notes.md) — 旧 GP5 二进制子集写出格式笔记（历史；现行格式见 [docs/spec/gp7_format_notes.md](../spec/gp7_format_notes.md)）
