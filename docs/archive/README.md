# docs/archive：过时文档归档索引

本目录只存放**过期历史资料**（旧计划、旧 review / 审计、旧调研与旧设计稿），**不作当前指令**。
归档正文保留当时表述：接口、路径、阈值、指标、任务状态与结论都可能已经过时，不要按归档文档实现或验收。
本索引只说明归档范围与入口，不重述各文档结论。

## 当前权威（以这些为准，不在本目录）

- 操作纪律：[AGENTS.md](../../AGENTS.md)
- 架构与评估：[outline.md](../architecture/outline.md)、[module_contracts.md](../architecture/module_contracts.md)、[threshold_policy.md](../architecture/threshold_policy.md)、[assessment.md](../architecture/assessment.md)
- 规格：`docs/spec/*_spec.md`（如 [manual_review_spec.md](../spec/manual_review_spec.md)）；离线训练统一规范（设计稿，未实现）见 [training_spec.md](../spec/training_spec.md)
- 计划与进度：**活跃计划只剩** [20261217_remaining_items.md](../plan/20261217_remaining_items.md)（当前待办；含 2026-12-29 迁出的「归档计划残余」与训练首任务待办）。原活跃的 12 份计划已归档至 `plan/`（`20261221_slide_slur_tie_plan.md`、`20261221_video_ingest_and_sample_expansion.md`、`20261222_blsme_template_b1_plan.md`、`20261222_multistaff_clef_acc_plan.md`、`20261223_purify_algorithm_plan.md`、`20261224_guitarpro_gp7_migration.md`、`20261225_module_audit_fix_plan.md`、`20261227_page_window_streaming_plan.md`、`20261227_perf_time_round3_plan.md`、`20261228_perf_system_direct_round5_plan.md`、`20261228_perf_time_round4_plan.md`、`20261228_system_direct_handoff_plan.md`）。[20261214_architecture_algorithm_plan.md](plan/20261214_architecture_algorithm_plan.md) 已归档，仅作历史主计划、不再维护。
- 当前证据：`docs/reports/20261228*`、`20261229_code_simplify.md`（5 份，保留在 `docs/reports/`：`20261228_dead_code_cleanup.md`、`20261228_perf_system_direct_round5.md`、`20261228_perf_time_round4.md`、`20261228_system_direct_handoff.md`、`20261229_code_simplify.md`）。`docs/reports/` 中 2026-12-27 及更早的 18 份时点报告 + 2 个证据目录 12 份已归档到本目录 `reports/`；历史数字以当时报告为准。[20261214_architecture_audit.md](review/20261214_architecture_audit.md)、[20261214_algorithm_audit.md](review/20261214_algorithm_audit.md)、[20261214_audit_evidence/](review/20261214_audit_evidence) 已归档为本目录 `review/`，仅作历史审计证据。
- 研究材料：研究计划/论文 outline/训练规范/文献笔记已迁至同级研究仓 `AIAOMR-research`（`docs/research/`、`docs/spec/training_spec.md`、`docs/contracts/product-research.md`）。本仓 `docs/research/` 保留被 README/规格/归档报告引用的证据（`omr_benchmark/`、`omr_case_studies/`、`figures/blsme/`），以及阶段性分析 `style_inventory.md`、`hollow_analysis.md`、`font_hollow_study.md`、`font_matrix_study.md`（含旧语料/旧 B0/B1 口径，不是当前规范，不按它们执行或验收）。`llm_omr/` 与 staff/printed digits 计划已迁研究仓；产品仓 `docs/spec/training_spec.md` 为迁移指针。
- 构建与入口：[build.md](../build.md)、[README.md](../../README.md)

## 归档范围与规则

- 归档对象：被后续实现/决策取代的旧 plan、旧 review / audit、旧时点报告、旧 survey、旧 manual_review 设计稿与旧格式说明；共 **184 份**（`plan/` 59、`reports/` 66（54 份报告 + 2 个证据目录 12 份）、`review/` 50（40 份 md + 10 份 json）、`survey/` 7、`architecture/` 1、`spec/` 1）。`docs/archive/` 含 `reports/`（时点快照）、`plan/`、`review/`、`survey/`、`architecture/`、`spec/` 六类。
- 上次归档（2026-12-25）：`docs/plan` 12 份已完成旧计划（20261214–20261221）→ `archive/plan/`；`docs/reports` 36 份日期 ≤ 2026-12-23 的时点报告（20261221: 1、20261222: 9、20261223: 26）→ `archive/reports/`；`docs/review` 全部 28 份（20261214 两份审计 + `20261214_audit_evidence/`）→ `archive/review/`，原 `docs/review/` 已清空删除。
- 本次归档（2026-12-29）：`docs/plan` 12 份已完成/被取代/暂缓计划 → `archive/plan/`（slide/slur/tie、视频采集/GUI 暂缓、BLSME B1、多谱表/谱号/调号/临时记号、purify 算法优化、GP7 迁移、模块审计修复、页窗口流式化、perf round3/4/5、系统直供）；其中仍有未完成/未验证项的已汇总到 [20261217_remaining_items.md](../plan/20261217_remaining_items.md)「归档计划残余（2026-12-29 从 docs/plan 迁出）」。`docs/reports` 18 份日期 ≤ 2026-12-27 的时点报告（20261224: 5、20261225: 6、20261226: 3、20261227: 4）及 2 个证据目录 `20261225_long_file_review_evidence/`（5 份）、`20261225_test_deletion_review_evidence/`（7 份）→ `archive/reports/`。
- **不归档**：`docs/plan/20261217_remaining_items.md`（唯一活跃计划/当前未完成项）；`docs/reports/` 的 5 份当前证据（20261228/29，见上）；`docs/research/`（研究材料，见上）、`docs/spec/`（除已归档的 gp5 说明）、`docs/architecture/`、`docs/build.md`。
- `reports/` 是**时点快照**：按文件名日期归档（2026-12-25 批次 ≤ 2026-12-23；2026-12-29 批次 ≤ 2026-12-27），保留当时结论/日期/计数，不回写现行口径；2026-12-28/29 报告仍为当前证据，留在 `docs/reports/`。
- `docs/architecture/manual_review.md`（旧版人工审核计划）已移入本目录 `architecture/`；人工审核图的现行规范是 [docs/spec/manual_review_spec.md](../spec/manual_review_spec.md)。
- 旧 GP5 二进制格式说明 `docs/spec/gp5_format_notes.md`（2026-12-24 GP5 → GP7 迁移后不再适用）已移入本目录 `spec/`；现行格式说明是 [docs/spec/gp7_format_notes.md](../spec/gp7_format_notes.md)。
- 旧 `holdout_plan.md`（C1 真 GP5 holdout 采集规格，2026-12-17）已归档至 `review/holdout_plan.md`，不再生效；**C1 现口径为“扩充测试集”**。此处只记录背景，不展开旧 holdout 口径；以 AGENTS.md、threshold_policy.md、remaining_items 为准。
- 归档文档内的 Markdown 相对链接已按新位置 rebase（归档层在 `docs/archive/` 下，指向活跃文档或仓库根文件需相应多退一级；指向同层归档文档的链接保持相对）；正文语义未改。2026-12-29 移动同样 rebase 了移动文件内的相对链接与既有归档文档指向被移动计划的链接，并更新了活跃文档中的引用；仅一处证据文档中的绝对路径链接（`E:/.../docs/reports/20261224_key_time_fix.md`）同步改到 `docs/archive/reports/`。
- 归档不等于丢弃未完成事项：2026-12-29 归档的 12 份计划中仍有未完成/未验证项的，已汇总到 [20261217_remaining_items.md](../plan/20261217_remaining_items.md)「归档计划残余」；归档计划正文保留当时状态（部分计划顶部仍写“待执行/待评审”），以 remaining_items 与当前权威文档为准。
- 后续新增归档按 `plan/`、`reports/`、`review/`、`survey/`、`architecture/`、`spec/` 分类放入，并在本索引登记；不要再把过期文档留在活跃目录。

## 已知无法解析的历史链接

以下链接按新位置保留，但本机/仓库中已无对应目标，仅作历史线索（与旧正文引用的本地产物一致）：

- `plan/20261205runtime_test_optimization.md` 中指向已删除源文件（`src/skeleton/system/lines.cpp`、`src/measure/staff/rest/rest_template_match.cpp`、`src/measure/tests/unit/test_rest_response.cpp`）的链接：历史引用，文件已删/改名。
- `plan/20261221_writers_refactor_test_cleanup.md` 中指向已删除旧 `src/writers/score_doc/{assemble,rhythm}.cpp` 的链接：writers 重构后文件已删。
- `plan/20261122beams_plan.md` 中指向 `docs/spec/beam_truth_spec.md` 的链接：该 spec 已并入其他规格/已删。
- `reports/20261222_rest_truth_conflicts.md` 中指向 `build/tmp/b1_truth_audit/...`、`build/tmp/rest_truth_fix/...` 的链接：本地产物，不入库且可能已清理。
- `review/m1_review.md` 中指向 `assessment/review/202611131323/...` 的审核图与目录：当时的审核产物，`assessment/review/` 已被 `.gitignore` 排除且该目录已不在本机。
- `plan/20261120time_signature_plan.md`、`survey/survey.md` 中指向仓库根 `archive/aiaomr-python-v0/...` 的链接：旧 Python v0 本地 oracle，`.gitignore` 不入库；有本地归档才可打开。
- `reports/20261225_long_file_review_evidence/pipeline.md` 中指向 `src/skeleton/meta/signature_helpers.cpp`、`src/skeleton/tests/unit/measure_split_thin_right_edge_test.cpp` 的链接，以及 `reports/20261225_test_deletion_review.md` 中指向 `measure_split_thin_right_edge_test.cpp` 的链接：移动前即已失效（源文件已删/改名），保留为历史线索、未修复。
- 归档 `reports/` 中指向 `build/tmp/...` 的链接均为本地一次性产物（不入库、可能已清理）；归档报告之间/与归档计划之间的相对链接在 2026-12-29 移动后已有效 rebase。

## 索引

### plan/（59 份）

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

- [20261214_architecture_algorithm_plan.md](plan/20261214_architecture_algorithm_plan.md) — 架构/算法整理与去过拟合执行计划（2026-12-14）
- [20261219_symbol_parameter_cleanup.md](plan/20261219_symbol_parameter_cleanup.md) — 符干/横梁/符尾参数职责整理计划（2026-12-19）
- [20261220_otsu_consolidation.md](plan/20261220_otsu_consolidation.md) — measure Otsu 收口与缓存取舍（2026-12-20）
- [20261220_rest_type_slot_cleanup.md](plan/20261220_rest_type_slot_cleanup.md) — 休止参数模型清理：删除 RestTypeSpec 槽位（2026-12-20）
- [20261220_stem_rescue_cleanup.md](plan/20261220_stem_rescue_cleanup.md) — 悬空符干救援评估与删除（2026-12-20）
- [20261221_assemble_layer_extraction.md](plan/20261221_assemble_layer_extraction.md) — 提取 assemble（拼装）层计划（2026-12-21）
- [20261221_beam_redesign.md](plan/20261221_beam_redesign.md) — 横梁模型重写（2026-12-21）
- [20261221_file_merge_plan.md](plan/20261221_file_merge_plan.md) — 2026-12-21 文件合并 plan：撤销行数驱动拆分，文件大小改 S/M/L/X 四档
- [20261221_purify_perf_test_cleanup.md](plan/20261221_purify_perf_test_cleanup.md) — purify 性能优化 + 无用测试清理计划（2026-12-21）
- [20261221_staff_perf_plan.md](plan/20261221_staff_perf_plan.md) — staff 性能优化计划（2026-12-21）
- [20261221_staff_simplify.md](plan/20261221_staff_simplify.md) — staff 几何识别整理（P0/P1/P2，2026-12-21）
- [20261221_writers_refactor_test_cleanup.md](plan/20261221_writers_refactor_test_cleanup.md) — writers 结构整理 + 低价值测试删除计划（2026-12-21）
- [20261221_slide_slur_tie_plan.md](plan/20261221_slide_slur_tie_plan.md) — slur/tie/slide 检测、输出与评分计划（2026-12-21；已执行，残余转 remaining_items）
- [20261221_video_ingest_and_sample_expansion.md](plan/20261221_video_ingest_and_sample_expansion.md) — 视频采集与 assessment 样本扩充 / GUI 计划（2026-12-21；暂缓，启动条件与残余见 remaining_items）
- [20261222_blsme_template_b1_plan.md](plan/20261222_blsme_template_b1_plan.md) — BLSME 统计模板 B1 接入计划（2026-12-22；首轮/收尾完成，未验证项与后续见 remaining_items）
- [20261222_multistaff_clef_acc_plan.md](plan/20261222_multistaff_clef_acc_plan.md) — 多谱表与谱号/调号/临时记号模板计划（2026-12-22；T01–T31/CP4 已实施，未验证项与残余见 remaining_items）
- [20261223_purify_algorithm_plan.md](plan/20261223_purify_algorithm_plan.md) — 净化算法层优化计划（2026-12-23；未执行，原基线已过时；残余见 remaining_items）
- [20261224_guitarpro_gp7_migration.md](plan/20261224_guitarpro_gp7_migration.md) — Guitar Pro GP5 → GP7 `.gp` 迁移计划（2026-12-24；已实施完成，未验证项见 remaining_items）
- [20261225_module_audit_fix_plan.md](plan/20261225_module_audit_fix_plan.md) — 模块审计修复计划（2026-12-25；主体完成，T18/覆盖缺口残余见 remaining_items）
- [20261227_page_window_streaming_plan.md](plan/20261227_page_window_streaming_plan.md) — 页窗口流式化计划（2026-12-27；已被系统直供取代）
- [20261227_perf_time_round3_plan.md](plan/20261227_perf_time_round3_plan.md) — 时间性能 Round 3 计划（2026-12-27；已实现，残余见 remaining_items P2-1/P2-3）
- [20261228_perf_system_direct_round5_plan.md](plan/20261228_perf_system_direct_round5_plan.md) — 系统直供路径性能/空间复审 Round 5 计划（2026-12-28；已完成）
- [20261228_perf_time_round4_plan.md](plan/20261228_perf_time_round4_plan.md) — 时间性能 Round 4 计划（2026-12-28；已完成）
- [20261228_system_direct_handoff_plan.md](plan/20261228_system_direct_handoff_plan.md) — 系统直供 skeleton：删除 page 中间层计划（2026-12-28；已实施 T0–T4）

### review/（50 份）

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

- [20261214_algorithm_audit.md](review/20261214_algorithm_audit.md) — 算法与泛化审计：五层识别流水线（2026-12-14）
- [20261214_architecture_audit.md](review/20261214_architecture_audit.md) — AIAOMR 架构审计报告（2026-12-14）
- [20261214_audit_evidence/README.md](review/20261214_audit_evidence/README.md) — 2026-12-14 架构/算法审计证据与工作底稿
- [20261214_audit_evidence/calibration/README.md](review/20261214_audit_evidence/calibration/README.md) — C3 LOO / 扰动 OOD / 消融 / 敏感性 pilot 证据（2026-12-16）
- [20261214_audit_evidence/calibration/admission_baseline.md](review/20261214_audit_evidence/calibration/admission_baseline.md) — C4 证据准入基线（CAL-1，2026-12-17）
- [20261214_audit_evidence/calibration/multiscale_grid.md](review/20261214_audit_evidence/calibration/multiscale_grid.md) — 多尺度网格（最终 exe 全量 full 156，2026-12-17/18）
- [20261214_audit_evidence/calibration/pilot_summary.md](review/20261214_audit_evidence/calibration/pilot_summary.md) — C3 pilot 输出摘要（自动生成）
- [20261214_audit_evidence/check_results.md](review/20261214_audit_evidence/check_results.md) — 工具与探针实跑结果（2026-12-14）
- [20261214_audit_evidence/cross_cutting.md](review/20261214_audit_evidence/cross_cutting.md) — AIAOMR 全仓横切审计（架构 / 耦合 / 可读性 / 工程健康）
- [20261214_audit_evidence/evidence_ledger.md](review/20261214_audit_evidence/evidence_ledger.md) — 2026-12-14 审计证据台账（lead 维护）
- [20261214_audit_evidence/layer_cli_recognition_python.md](review/20261214_audit_evidence/layer_cli_recognition_python.md) — CLI / recognition / common / Python 工具链 只读审计
- [20261214_audit_evidence/layer_measure.md](review/20261214_audit_evidence/layer_measure.md) — measure 层只读审计（task-3）
- [20261214_audit_evidence/layer_purify.md](review/20261214_audit_evidence/layer_purify.md) — purify 层只读审计（2026-12-14）
- [20261214_audit_evidence/layer_skeleton.md](review/20261214_audit_evidence/layer_skeleton.md) — skeleton 层只读审计（src/skeleton ≈10.8k 行 + include/aiaomr/skeleton/api.hpp）
- [20261214_audit_evidence/layer_writers.md](review/20261214_audit_evidence/layer_writers.md) — writers 层只读审计（task-4）
- [20261214_audit_evidence/metrics.md](review/20261214_audit_evidence/metrics.md) — 算法代码指标（2026-12-14）
- [20261214_audit_evidence/report_review.md](review/20261214_audit_evidence/report_review.md) — 三件套独立审稿与事实核查（task-11 / review-audit）
- [20261214_audit_evidence/verification.md](review/20261214_audit_evidence/verification.md) — Top 风险与算法结论独立复核（task-7 / verify-audit）

### reports/（66 份：54 份报告 + 2 个证据目录 12 份）

- [20261221_omr_classifier_survey.md](reports/20261221_omr_classifier_survey.md) — OMR 分类算法技术调研报告：优劣、适用边界与 AIAOMR 选型
- [20261222_blsme_b1_result.md](reports/20261222_blsme_b1_result.md) — BLSME 统计模板 B1 实现结果（2026-12-22）
- [20261222_blsme_template_generation.md](reports/20261222_blsme_template_generation.md) — BLSME 统计模板生成报告（2026-12-22）
- [20261222_blsme_template_refactor_scope.md](reports/20261222_blsme_template_refactor_scope.md) — BLSME 模板接入：重构范围分析报告（2026-12-22）
- [20261222_perf_baseline_02e4661.md](reports/20261222_perf_baseline_02e4661.md) — 性能基线冻结：HEAD 02e4661（2026-12-22）
- [20261222_purify_v_clean_perf.md](reports/20261222_purify_v_clean_perf.md) — V 清理热路径：tint 首遍与 ink_bounds 扫描优化（2026-12-22）
- [20261222_purify_v_row_ncc.md](reports/20261222_purify_v_row_ncc.md) — V 行匹配 NCC：逐行统计预计算（2026-12-22）
- [20261222_purify_v_stitch_pages.md](reports/20261222_purify_v_stitch_pages.md) — V 系统带拼接：页图原地追加与无用页 mask 跳过（2026-12-22）
- [20261222_rest_read_perf.md](reports/20261222_rest_read_perf.md) — read_rests 性能优化：coverage 上界裁剪与精确复核（2026-12-22）
- [20261222_rest_truth_conflicts.md](reports/20261222_rest_truth_conflicts.md) — Rest 16/32 truth 冲突审计（2026-12-22）
- [20261223_audit_p_consume_mask.md](reports/20261223_audit_p_consume_mask.md) — 自由审计收尾：P 消费路径 + dump mask 原地追加（2026-12-23）
- [20261223_cp1_baseline.md](reports/20261223_cp1_baseline.md) — CP1 / T00 基线冻结与样本盘点（2026-12-23）
- [20261223_cp1_checkpoint.md](reports/20261223_cp1_checkpoint.md) — CP1 检查点：基线与契约、spike 结果（2026-12-23）
- [20261223_cp2_checkpoint.md](reports/20261223_cp2_checkpoint.md) — CP2 检查点：M1 目标轨主链（2026-12-23）
- [20261223_cp3_cp4_final.md](reports/20261223_cp3_cp4_final.md) — CP3 / CP4 收尾报告：多轨写轨、逐行有效 meta、C4 与全量门禁（T31，2026-12-23）
- [20261223_gp5_only_spike.md](reports/20261223_gp5_only_spike.md) — T05 GP5-only 格式 spike（2026-12-23）
- [20261223_memory_check.md](reports/20261223_memory_check.md) — 当前内存检查（4.14 + T5 + T6，2026-12-23）
- [20261223_memory_lifecycle.md](reports/20261223_memory_lifecycle.md) — V 路径内存生命周期优化（2026-12-23）
- [20261223_opencv414_upgrade.md](reports/20261223_opencv414_upgrade.md) — OpenCV 4.10.0 → 4.14.0 升级（2026-12-23）
- [20261223_ownership_v_result.md](reports/20261223_ownership_v_result.md) — 所有权/生命周期二期：V owned API + lazy raw fallback（2026-12-23）
- [20261223_p0_parallel_result.md](reports/20261223_p0_parallel_result.md) — 双向 P0 实施结果：purify UI 掩码数据流 + skeleton 页预处理融合（2026-12-23）
- [20261223_skeleton_perf_analysis.md](reports/20261223_skeleton_perf_analysis.md) — 骨架层性能分析（2026-12-23）
- [20261223_t01_blsme_assets.md](reports/20261223_t01_blsme_assets.md) — T01 BLSME 9 原型资产与合成验证集（2026-12-23）
- [20261223_t14_ownership_impl.md](reports/20261223_t14_ownership_impl.md) — T14 行归属/切割产品实现（ownership + shared barline，2026-12-23）
- [20261223_t14e_ownership_result.md](reports/20261223_t14e_ownership_result.md) — T14E 行归属实验（CP1）：O 组件所有权 vs B x-dependent 边界（2026-12-23）
- [20261223_t19d_gp5_multitrack.md](reports/20261223_t19d_gp5_multitrack.md) — T19D GP5 多轨 + 非吉他投影（2026-12-23）
- [20261223_t1_t2_result.md](reports/20261223_t1_t2_result.md) — T1 + T2 结果：purify tint SWAR/Otsu + skeleton barline/repeat-dot（2026-12-23）
- [20261223_t20_treble.md](reports/20261223_t20_treble.md) — T20 高音谱号（G 谱号）检测、逐行读取与 treble 音高/序列化（2026-12-23）
- [20261223_t21_key.md](reports/20261223_t21_key.md) — T21 调号检测与 key_changes（♯/♭/♮ 模板门 + 换调语义）
- [20261223_t22_accidental_blsme.md](reports/20261223_t22_accidental_blsme.md) — T22 临时记号 BLSME 模板与旧真实裁片删除（2026-12-23）
- [20261223_t23_effective_meta.md](reports/20261223_t23_effective_meta.md) — T23 逐轨/逐 staff 有效 clef/key 元数据与 dump（2026-12-23）
- [20261223_t24_c4.md](reports/20261223_t24_c4.md) — T24 C4 校准 registry 重建与 health 7/7（2026-12-23）
- [20261223_t25_writer_twostaff.md](reports/20261223_t25_writer_twostaff.md) — T25 跟进：writer 双谱表轨 + Hello 仅键盘/贝斯 + treble 误判修复（2026-12-23）
- [20261223_t30_expected_truth.md](reports/20261223_t30_expected_truth.md) — T30 expected/truth 与 key/clef changes 全量校验（2026-12-23）
- [20261223_t3_t4a_result.md](reports/20261223_t3_t4a_result.md) — T3 + T4a 结果：V stitch 采样平滑/缓存 + P 几何精确加速（2026-12-23）
- [20261223_t5_t6_result.md](reports/20261223_t5_t6_result.md) — T5 + T6 结果：decode 单缓冲/预取 + staff/rest 优化（2026-12-23）
- [20261224_accidental_scope.md](reports/20261224_accidental_scope.md) — CP5-A 临时记号小节内作用域（task-27，2026-12-24）
- [20261224_gp7_migration_audit.md](reports/20261224_gp7_migration_audit.md) — GP7 迁移后的代码审计与精简（2026-12-24）
- [20261224_instrument_defaults.md](reports/20261224_instrument_defaults.md) — 乐器表/缺省语义与纯 staff 目标扩展（CP6，2026-12-24）
- [20261224_key_time_fix.md](reports/20261224_key_time_fix.md) — CP5-B 调号/拍号检测与状态传播修复（T21 follow-up，2026-12-24）
- [20261224_real_signature_data.md](reports/20261224_real_signature_data.md) — 真实页 key 字形 vs 临时号/休止/符头/拍号测量证据（CP5-C / task-28，2026-12-24）
- [20261225_line_ink_erasure.md](reports/20261225_line_ink_erasure.md) — 谱线擦除：实际墨迹上下沿 + 逐像素纯线擦除（CP8 收尾，2026-12-25）
- [20261225_long_file_review.md](reports/20261225_long_file_review.md) — 2026-12-25 长文件拆解审阅（当前工作树）
- [20261225_long_file_review_evidence/](reports/20261225_long_file_review_evidence/) — 长文件审阅逐文件证据（5 份：pipeline / python_app / tools_calib / tools_font / writers）
- [20261225_module_audit.md](reports/20261225_module_audit.md) — 2026-12-25 模块审计报告（52 条发现）
- [20261225_perf_memory_analysis.md](reports/20261225_perf_memory_analysis.md) — v0.5.1 速度与内存分析（2026-12-25）
- [20261225_test_deletion_review.md](reports/20261225_test_deletion_review.md) — 2026-12-25 低价值测试删除审阅与执行
- [20261225_test_deletion_review_evidence/](reports/20261225_test_deletion_review_evidence/) — 测试删除审阅逐域证据（7 份：cli / measure / principles / purify_recognition / python / skeleton / writers_assemble）
- [20261225_uniform_template_scaling.md](reports/20261225_uniform_template_scaling.md) — 禁止 glyph 模板自由拉伸：按 deg 锁定尺寸 + 缓存（2026-12-25）
- [20261226_blsme_timesig_digits.md](reports/20261226_blsme_timesig_digits.md) — BLSME 拍号数字原型（0–9，每数字两个候选）与材料整理（2026-12-26）
- [20261226_perf_optimization.md](reports/20261226_perf_optimization.md) — v0.5.1 性能优化（一）：measure 简单优化与 skeleton 二次分析/优化（2026-12-26）
- [20261226_timesig_blsme_refactor.md](reports/20261226_timesig_blsme_refactor.md) — 拍号数字 BLSME 重构：TimesigDigitBank + proposal/verifier（2026-12-26）
- [20261227_page_window_streaming_all.md](reports/20261227_page_window_streaming_all.md) — 页窗口流式化（二）：V/S/auto、full dump、until purify、P restack 全路径窗口化（2026-12-27）
- [20261227_page_window_streaming.md](reports/20261227_page_window_streaming.md) — 页窗口流式化：skeleton → measure（K=2 默认，K∈1..4，2026-12-27）
- [20261227_perf_optimization_round2.md](reports/20261227_perf_optimization_round2.md) — v0.5.1 性能优化（二）：staff 内存快照、cross-measure 灰度拼接、staff 临时工作区（2026-12-27）
- [20261227_perf_time_round3.md](reports/20261227_perf_time_round3.md) — 时间性能优化（Round 3）：OpenCV 线程预算、dump/review 并行与热点路径（2026-12-27）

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
