# 2026-12-25 长文件拆解审阅（当前工作树）

- 日期：2026-12-25（Asia/Shanghai）。
- 基线：`930ddc6c`（v0.5.0）+ 当前未提交工作树（约 34 个已跟踪修改、9 个未跟踪；6 个 pipeline 长文件有 diff）。
- 性质：只读架构审阅。未改源码/测试/档位登记，未构建、未运行 C++/pytest；仅写报告与证据副本。
- 范围：`src/**`、`python/**`、`tools/**` 中按官方口径 `len(Path.read_text().splitlines())` **超过 500 行的全部代码文件，共 41 个**：C++ 23 个（2 个 X + 21 个 L），Python/tools 18 个（dev 工具，不受 `file_size_tiers` 门禁）。另列 3 份 >500 行文档作参考。
- 口径：行数全为物理/官方口径（非去空行）。工作树仍在变动，结论仅针对本次读取快照；动手前应先让当前 WIP 落地并重算行数。
- 方法：5 个独立只读子审阅（pipeline C++ / writers+测试 / Python 主包 / calibration+layers 工具 / font+评估协议工具）+ lead 复核。详细逐文件证据见：
  - [pipeline.md](20261225_long_file_review_evidence/pipeline.md)（16 个 C++ 生产文件）
  - [writers.md](20261225_long_file_review_evidence/writers.md)（writers + 4 个测试 + `paths_test`）
  - [python_app.md](20261225_long_file_review_evidence/python_app.md)（`aiaomr_assess`）
  - [tools_calib.md](20261225_long_file_review_evidence/tools_calib.md)（calibration/checkers/研究脚本）
  - [tools_font.md](20261225_long_file_review_evidence/tools_font.md)（字体工具与评估协议）
- 只读基线（审阅时点，未写文件）：`check_calibration_registry.py --strict-evidence` PASS（violations=0）；`check_layers.py` 默认与 `--strict-submodules` 均 exit 0；`calibration_registry.build_registry`→JSON 与 `render_markdown`→md 在内存中逐字节等于当前工作树生成物（True/True）。当前工作树 registry 为 **493 条**（136+136+221；calibrated 2 / comment_only 35 / uncalibrated 456），与 AGENTS §1 记录的 v0.5.0 时点 494/222 不同，本报告只记录快照，不推断差异原因。
- 判断依据：[20261221_file_merge_plan.md](../archive/plan/20261221_file_merge_plan.md) §2.1——先一句话说清职责；需要“还有/顺便”串起互不相干的事才是混装；一句话自然、改动集中、只是行数到档线就诚实改档；边界独立性（稳定共享协议/多调用方/可独立测试）才配独立文件；不要行数驱动拆。

## 0. 结论摘要

**没有任何 C++ 生产文件因为“超过 500 行”就必须立刻拆。** 本次找出的真正结构问题，多数不是“再拆小”，而是**归位/回并/删死代码/先退役**。

应优先处理（P1，5 项）：

| # | 文件 | 判断 | 动作与收益 |
|---:|---|---|---|
| 1 | `src/skeleton/meta/signature_helpers.cpp`（577，L） | **不应再拆小，应回并** | 两组函数互不调用、各只有一个消费者；另有 42 行零调用死函数 `accidental_has_following_notehead`。删除死函数后 A 组回 `measure_signatures.cpp`（约 690 L）、B 组回 `meta.cpp`（约 640 L），删文件、共享头减约 50 行声明；文件数 −1。 |
| 2 | `src/cli/tests/unit/paths_test.cpp`（543，L） | **应拆（明确混装）** | 文件里实际有四件互不相关的事：路径顺序（3 case）、review 清理安全（3 case）、provider/stub 解析（1 case/6 SECTION）、T11 rows/`--write-tracks`/`--instruments`（5 case）；文件名只覆盖第一项（约 20%）。拆为 4 个测试文件 + 测试私有 `temp_root.hpp`；12 case / 10 SECTION 全保留。 |
| 3 | `python/aiaomr_assess/staff/staff.py`（1120） | **应拆（收益最大）** | L356–908 共 553 行（49.4%）是 tie/slur/slide/truth-marks 关系评分，与符头/计数结构门分属两组测试（20 例逻辑 + 5 例路由）。抽 `staff/marks.py`（约 575 行）；主文件约 575 行。 |
| 4 | `python/aiaomr_assess/core/signature_meta.py`（1094） | **应拆（先做，低风险）** | 运行时 compare（`skeleton_metrics`）与 expected 预校验（`core/expected`）两个阶段、两套测试（16/6）；校验专有代码 L774–1085 集中。抽 `core/signature_validation.py`（约 330 行）；主文件约 780 行；同步 `core/expected.py` 导入与 `__all__`。 |
| 5 | `tools/calibration_registry.py`（3415） | **可拆有利：先拆纯数据**（工具，非必须） | `MEASURE_DERIVED_SEEDS` 1,101 行 + 豁免/分类/单位表 230 行 = 1,331 行（39.0%）纯字面量；搬入 `tools/calibration_registry_data.py`（约 1,330–1,370 行），主文件降至约 2,090 行。只按 key 查找，搬移不改输出；`cr.*` 重导出保 checker 兼容；实测生成物哈希可对拍。 |

可拆/可迁但非必须（P2）：
- `src/assemble/evidence/dump.cpp`（1102，X）：写侧约 470–490 行、读+迁移侧约 650–690 行；可 X→写 L + 读 L，公共 `assemble/api.hpp` 与往返测试不变；仅需约 30 行只声明内部头。
- `src/assemble/layout/rhythm_events.cpp`（756，L）：528–754 的 tie/音高/弦品辅助主要服务 `rhythm_align.cpp`；按合并原则**迁回唯一消费者** `rhythm_align`（约 750 L），不要新建单调用 TU；`rhythm_events` 约 529 L。
- `python/aiaomr_assess/cli/cli.py`（659）：`run_staff_unit` 是 181 行的独立阶段处理器，却留在入口/门面；可抽 `cli/cli_staff.py`（约 220 行），主文件约 455–480 行；主要成本是同步 `test_staff_measure_route` 的 monkeypatch 目标。
- `tools/font_templates.py`（1388）：验证/参考评分半部约 630 行（45%）；**若 T01/T24 证据仍要复算**才拆出 `tools/font_clef_acc_validation.py`（约 660 行）；若证据冻结，退役验证半部比拆分更省。
- `tools/real_signature_measure.py`（681）：一次性 CP5-C 研究、T29 已落地、0 消费者/测试/health；建议归档/退役并保留报告与产物；若 T30/T31 还要复算则单文件冻结。**不拆。**
- `tools/assessment/protocols/report.py`（956）：历史摘要渲染器，当前内存输出已与 committed `pilot_summary.md` 漂移（归档 `ablation_b6.json` 仍 `rescue` schema，per-page 列会渲染 `None/None`）；先裁决是否还重生成/退役，**不拆**；保留则同文件表格 helper 去重。
- `tools/assessment/protocols/perturb.py`（537）：`run_perturbation` 与 `finalize_partial` 有约 50–70 行重复汇总；同文件抽 helper，删死函数 `_derive_baseline_fingerprint_doc` 与嵌套 `import json`。**不拆。**
- `tools/assessment/protocols/multiscale_grid.py`（740）：`run_grid` 用 `crash_list`（含缺 measure dump 判据），`build_summary` 自行重算且不查该项 → 两个 summary 的 crashes 可能不一致；先统一故障汇总口径。**不拆。**

**保留、不拆（25 个）**：包括 1796 行的 `report_c6.py`（不是多个独立报告，而是一份 C6 契约的派生+聚合+唯一渲染节；按章节/指标拆会把同一改动横切到 4–5 个文件；抽 `DEFINITIONS`/renderer 仅低收益）、`row_ownership.cpp`（1317，X 诚实：唯一入口 `compute_row_cut` 内所有阶段共享同一组局部状态；本轮 +99/−19 仍是一个机制）、`gpif.cpp`、`musicxml.cpp`、`validate.cpp`、`meta_shared.cpp`、`measure_split.cpp` 等；见 §2 全量矩阵与各证据报告。

其他清理/覆盖问题（**只指出，未改；应另起提交，不夹带拆分**）见 §3。

## 1. 为什么这些结论不是“按行数切”

- `signature_helpers.cpp` / `rhythm_events.cpp` / `dump.cpp` 都是**归位与变化原因**问题；`row_ownership.cpp` / `gpif.cpp` / `musicxml.cpp` 是**同一机制**，拆了反而制造单调用片段和内部头。
- `report_c6.py`、`font_template_export.py`、`protocols/report.py` 是单一输出契约/单一固定渲染器；长来自文本/字段，不是多个变化轴。
- 测试文件（`musicxml_test`、`track_rows_test`、`system_layout_test`、`test_signature_metrics`）长来自场景覆盖与共享夹具；按任务编号/章节切会碎化夹具或切断“比较→gate→展示”的因果链。
- 仅 `paths_test.cpp` 是证据明确的“文件名只覆盖 20%、其余 80% 是另外三域”的测试混装。

## 2. 全量矩阵（41 个代码文件）

行数=官方 `splitlines()` 口径；优先级 P1=下一次触碰该子域优先；P2=可选/值得但非必须；P3=暂不动。

| 文件 | 行数 | 判断 | 动作 / 备注 | 优先级 |
|---|---:|---|---|---|
| `src/skeleton/meta/signature_helpers.cpp` | 577 | 回并（不拆） | 删 42 行死函数；A→`measure_signatures.cpp`，B→`meta.cpp`；删文件/登记/声明 | **P1** |
| `src/cli/tests/unit/paths_test.cpp` | 543 | **应拆** | 拆 4 测试文件 + `temp_root.hpp`；12 case/10 SECTION 保留；原 L→S | **P1** |
| `python/aiaomr_assess/staff/staff.py` | 1120 | **应拆** | 抽 `staff/marks.py`（~575）→ 主文件 ~575；保留公开 helper 导入面 | **P1** |
| `python/aiaomr_assess/core/signature_meta.py` | 1094 | **应拆** | 抽 `core/signature_validation.py`（~330）→ 主文件 ~780；同步 `expected.py`/`__all__` | **P1** |
| `tools/calibration_registry.py` | 3415 | 可拆有利（先拆数据） | `calibration_registry_data.py`（~1,330–1,370）→ 主文件 ~2,090；哈希对拍 + strict | **P1（工具）** |
| `src/assemble/evidence/dump.cpp` | 1102 | 可拆非必须（X→L+L） | 写侧 L + 读/迁移侧 L，加只声明内部头；公共 API/测试不变 | P2 |
| `src/assemble/layout/rhythm_events.cpp` | 756 | 迁回，不拆 | 528–754 迁 `rhythm_align.cpp`（~750 L）；events ~529 L；`whole_bar_rest` 仍共享声明 | P2 |
| `python/aiaomr_assess/cli/cli.py` | 659 | 可拆（中收益） | 抽 `cli/cli_staff.py`（~220）；同步 `test_staff_measure_route` 打桩目标 | P2 |
| `tools/font_templates.py` | 1388 | 条件拆/退役验证 | 继续复算才拆 `font_clef_acc_validation.py`（~660）/主 ~730–750；否则退役验证半部 | P2 |
| `tools/real_signature_measure.py` | 681 | 退役/冻结，不拆 | 0 消费者；保留报告+`build/tmp/real_sig_study`；修正报告 preview 归属 | P2 |
| `tools/assessment/protocols/report.py` | 956 | 先裁决去留，不拆 | 已与归档 schema 漂移；不再重生成则退役；保留则同文件表格去重 | P2 |
| `tools/assessment/protocols/perturb.py` | 537 | 先同文件去重 | 抽 `_gate_failures/_by_unit/_used_conditions/_conditions_payload`；删死 helper/嵌套 import | P2 |
| `tools/assessment/protocols/multiscale_grid.py` | 740 | 先统一故障口径 | `run_grid` 与 `build_summary` 共用 crash/gate 计算；不拆 | P2 |
| `src/assemble/layout/tracks/validate.cpp` | 927 | 保持 L；以后可选 | 过 1000 再按 415 缝拆 structure/rhythm，需共享内部头 | P3 |
| `src/writers/tests/unit/musicxml_test.cpp` | 868 | 保持 L（余 132） | 接近上限；下次触及先抽与 gp7_test 重复的 `has_warning/count_of`；>1000 再复核 | P3 |
| `src/assemble/tests/unit/track_rows_test.cpp` | 850 | 保持 L（余 150） | 先整理重复的 skeleton/crop/MeasureResult setup，不按 case 拆 | P3 |
| `src/assemble/tests/unit/track_model_test.cpp` | 756 | 保持 L；pitch 归位可选 | 主体 8 case 共享 `canonical_document`；仅 291–345 `pitch` 用例属 common，低收益后做 | P3 |
| `src/writers/gp7/gpif.cpp` | 674 | 保持 L | validate+project 是同一格式契约；459 行 `project_gp7` 仅 TU 内分段候选 | P3 |
| `src/skeleton/meta/meta_shared.cpp` | 674 | 保持 L | header 几何共享协议、多调用方；拆分需跨 `HeaderItem/ClefCandidate` 协议 | P3 |
| `src/skeleton/measure_split.cpp` | 636 | 保持 L | 竖线证据→小节框单一机制；>1000 再考虑 TU 内提函数 | P3 |
| `src/writers/musicxml.cpp` | 602 | 保持 L | 结构/诊断已在 `musicxml_plan.*`；余下是同一序列化机制 | P3 |
| `src/measure/staff/head/scan.cpp` | 601 | 保持 L | 粗筛→复核→去重；新增和弦重核同一状态机，仅 TU 内分段候选 | P3 |
| `src/purify/stitch/system/seam_dedupe.cpp` | 597 | 保持 L | 多调用方共享协议；内容/号行/结构判据耦合 | P3 |
| `src/purify/tests/unit/system_layout_test.cpp` | 588 | 保持 L | 检测→行配对同一几何机制；15 个自然边界场景 | P3 |
| `src/purify/page_finalize.cpp` | 568 | 保持 L | M6 刚并回的单层收口；切页/缩放/裁边同一阶段 | P3 |
| `src/measure/tab/tab_slides.cpp` | 551 | 保持 L | M3 刚并回；滑音斜线几何检测一机制 | P3 |
| `src/assemble/layout/rhythm_align.cpp` | 523 | 保持 L | 落拍一个阶段；若迁入 events 的 tie/音高辅助约 750 仍单一职责 | P3 |
| `src/assemble/layout/assemble.cpp` | 523 | 保持 L | `assemble_layout` 装配编排；barline/ending 计划只服务 `append_measures` | P3 |
| `src/skeleton/api/measure_cell_rows.cpp` | 516 | 保持 L | legacy 两行/多行同入口的两种输入形态；不按兼容路径拆 | P3 |
| `src/skeleton/meta/key_match.cpp` | 511 | 保持 L | 调号/临时号/正文判定的共享证据门；多调用方 | P3 |
| `src/purify/system/layout.cpp` | 507 | 保持 L | RowPlan→行匹配/几何/warning 单一解释阶段；不按 7 行差压回 M | P3 |
| `src/purify/crop/row_ownership.cpp` | 1317 | **保持 X** | 唯一入口 `compute_row_cut`；所有阶段共享同一组局部状态，拆块破坏机制；只清理死字段/冗余拷贝 | P3 |
| `python/aiaomr_assess/report/report_c6.py` | 1796 | 保持（单一契约） | 非多个独立报告；不按章节/指标拆；DEFINITIONS/render 抽离低收益 | P3 |
| `tools/font_template_export.py` | 1473 | 保持（小去重） | 同一确定性导出+`--check` 闭环；拆 suite 后 head/rest 仍 ~1000 行，收益低 | P3 |
| `tools/check_calibration_registry.py` | 1283 | 保持入口；先同文件抽 pass | `run_checks` 671 行串行 9 pass；先抽 helper；无测试，需 stdout 金样+故障注入 | P3 |
| `tools/assessment/protocols/common.py` | 719 | 保持 | 8 个协议共享适配层；`score_run` 再增长再评估 `scoring.py` | P3 |
| `tools/check_layers.py` | 891 | 可拆有利、非紧急 | 6 检查族；下次加检查/改规则时按 `check_layers_lib/{paths,boundaries,contract,layout}` 拆；不先拆策略表 | P3 |
| `tools/assessment/protocols/ablation.py` | 823 | 保持 | trace 解析+聚合+预算一协议；仅删 `B6_TRACE_NAMES`、缓存 page_map | P3 |
| `tools/assessment/protocols/loo.py` | 566 | 保持 | LOO/门槛乘数分析；删未用 `sys` | P3 |
| `python/aiaomr_assess/tests/test_signature_metrics.py` | 609 | 保持（测试矩阵） | 16 例 T03 compare→gate→report 因果链；不拆展示用例（仅 93 行） | P3 |
| `python/aiaomr_assess/truth/gp7_truth.py` | 503 | 保持（reader） | 刚过 500；structure/measure 共享一次 GPIF 解析与缓存，不拆 | P3 |
> 计数核对：本表 41 行 = 23 个 C++ + 18 个 Python/tools，与 `src/**`、`python/**`、`tools/**` 中官方口径 >500 行的文件集合逐一对应（无遗漏/无重复）。

### 2.1 400–500 行边界（本次未纳入拆分，仅观察）

| 文件 | 行数 | 结论 |
|---|---:|---|
| `tools/check_px_thresholds.py` | 482 | health_px 入口；不拆 |
| `python/aiaomr_assess/measure/measure_eval.py` | 457 | 单一 `evaluate_measure` 编排；子域已外提；增长时先 TU 内 helper |
| `python/aiaomr_assess/measure/measure_trace.py` | 441 | 不拆；**`tests/` 零引用，先补 declared/partial/not_declared、page 回填、找不到返回 None 等回归** |
| `python/aiaomr_assess/report/report_sections.py` | 426 | 单一整套 Markdown 余下分节渲染；增长时同文件拆 per-mode helper |

### 2.2 >500 行文档（非代码拆解对象）

| 文档 | 行数 | 结论 |
|---|---:|---|
| `docs/spec/calibration_registry.md` | 1124 | 由 `tools/calibration_registry.py --render` 生成，**不手拆**；要拆改 renderer，不拆生成物 |
| `docs/spec/measure_spec.md` | 1100 | 单层实现规范；后面多个审计/阶段附录；若要改善导航，可把附录审计记录移出/归档，不是代码式拆文件 |
| `docs/spec/purify_spec.md` | 774 | 单层规范；§7.3–7.8 为阶段追加说明；建议保留一篇，必要时补目录/归档旧阶段注记 |

## 3. 只指出、未实施的清理/覆盖清单

以下均**未修改**；建议单独清理提交，不与结构拆分混在一起（尤其不要夹进字节敏感的 registry/字体导出拆分）。

- **确定死代码**：`signature_helpers.cpp` 60–98 `accidental_has_following_notehead` 零调用（已被 `key_match.cpp:253-417` 的 `accidental_has_tight_head` 取代；`meta_internal.hpp:224` 声明一并删）；另有 `row_ownership.cpp` 只写不读字段 `Comp::cx`/`Comp::thick_n`/`Feat::deg`、604–608 冗余二次拷贝。
- **`tools/calibration_registry.py`**：`MEASURE_DERIVED_SEEDS` 4 条无对应 rule_id 的 stale seed（`kRestProposalMin*` 3 条 + `kTrebleKeyBandPadDeg`）；`CONSTEXPR_UNIT_OVERRIDES` 2 条 stale（`kLineClusterGap`、`kHollowLargeCheckCentroidOffsetMax`）；`PIPELINE_SUPPORT_CONSTEXPR_NAMES` 全 11 条不可达（全在豁免集合；pipeline_support 62 全来自模块前缀）；`REGISTERED_AT` 未用；`run_checks` 未用 `verbose`；分布校验两处重复。删前做内存复算+strict 对拍。
- **`tools/check_layers.py`**：`MEASURE_SHARED_SOURCES` 含已不存在文件 `src/measure/staff/rest/rest_template_match.cpp`；`--strict-submodules` 是应保留的兼容 no-op。
- **`tools/real_signature_measure.py`**：报告声称输出 preview PNG，但当前 main 只写 JSON/CSV；`HEADER_SCANS` 的 `go_go` 混用 `t21_probe` 与 `p_geometry_perf` 两批输入；`TRUE_SOURCES` 的 tenshi 同样跨批。退役/冻结时修正报告表述。
- **`tools/assessment/protocols/report.py`**：`import sys` 未用；§2 与 §7 的记录矩阵/staff 表/holdout 表/失败表四组同构可同文件抽 helper；当前 `render_report` 输出 30,987 字符 vs committed 31,070 字符，修复 schema 前不要拿 committed 摘要当去重基线。
- **`tools/assessment/protocols/perturb.py`**：`run_perturbation` 与 `finalize_partial` 重复的 gate/by_unit/conditions 汇总；`_derive_baseline_fingerprint_doc` 无调用；嵌套 `import json` 重复。
- **`tools/assessment/protocols/ablation.py`**：`B6_TRACE_NAMES` 未用；`_cell_page_map` 同 unit 读两次；文档写“全部声明→declared”，代码用 `any(...)`，需 owner 确认口径。
- **`tools/assessment/protocols/common.py`**：`HOLDOUT_UNITS` 仅再导出、无消费者；`_resolve` 在 report/ablation/loo/perturb 重复。
- **`tools/assessment/protocols/loo.py`**：未用 `sys`。
- **`tools/font_templates.py`/`font_template_export.py`**：两文件多处 alpha/NCC/常量重复；`font_templates` 两个 contact sheet 同构；`font_template_export` 渲染器重复块；无自动化测试，靠重新生成+哈希/`--check` 守护。
- **字体导出回归锚点**：`tools/font_template_export.py` 的 3 对产品 `.inc` 与 build 导出现已哈希一致（只读核对）；拆分/改动后必须重新生成并做字节对拍，不能只靠 `--check`。
- **C++ 小去重（下次触及再做）**：`rhythm_events.cpp` `totals_of` 捕获未用、`event_of_head` 两处重复；`seam_dedupe.cpp` `row_ncc_window_with_offset` 无非零 offset 外调、shift/NCC 循环重复；`page_finalize.cpp` `join_source_ids` 与 `source_names_for_page` 两套命名逻辑；`tab_slides.cpp` 未用 `<cstdio>/<cstdlib>`；`assemble.cpp` 未用 `<cstdio>`；`validate.cpp` 末尾两段 slide-pending 循环；`measure_cell_rows.cpp` 三处首格 TAB 谱号裁切；`musicxml_test`/`gp7_test` `has_warning`+`count_of` 重复；`system_layout_test`/`row_plan_layout_test` `blank`/`paint_line` 重复；`track_rows_test` 重复 skeleton/crop/MeasureResult setup。
- **Python 覆盖缺口（先补测，不是拆分理由）**：`measure_trace.py` 零测试；`report_c6` 的 `_structure_from_staff_truth`/trace 兜底及部分渲染节无专门断言；`signature_meta` 扁平 `meta.staves` 无直测；`gp7_truth` 错误分支/多 voice/repeats/endings 未覆盖；`report_c6` 现有 7 + 2 个测试已覆盖主要契约。
- **`python/aiaomr_assess/staff/staff.py` 重复**：`evaluate` 里同一贪心配对做两遍（只为 `hollow_matched`）；`_slide_pairs_metric`/`_single_slides_metric` 与各 tie/slur diff 几乎同构——另案处理，不与拆 marks 同笔。

## 4. 若执行 P1：边界与验证锚点

1. **`signature_helpers.cpp` 回并（最先、最确定）**
   - 删 `accidental_has_following_notehead`（60–98）及 `meta_internal.hpp:224` 声明；A 组（`item_page_box`、`scan_clef_dots`、`time_signature_from_components`、`key_cluster_glyph`、`stroke_key_cluster`）迁入 `measure_signatures.cpp` 匿名 namespace；B 组（`scan_band_key_chain`、`resolve_band_time_right`、`resolve_band_key` 与 `BandKeyChain`）迁入 `meta.cpp`；删文件+`file_size_tiers.py` 登记+剩余声明；重配 CMake。
   - 验证：reconfigure+build；`aiaomr_skeleton_tests.exe`（重点 `[key]`/treble 组）；`check_layers --strict-submodules`；文件行数实测后登记（预计两者均 L）。
   - 当前工作树正改 `signature_helpers.cpp`（+75/−97）；**等这批 WIP 落地后再做**，避免覆盖。
2. **`paths_test.cpp` 拆 4 个测试 + 共享头**
   - 建议：`paths_test.cpp`（~80–95/S，3 case）、`review_path_safety_test.cpp`（~150–165/S，3 case）、`provider_options_test.cpp`（~100–110/S，1 case/6 SECTION）、`cli_rows_test.cpp`（~230–245/S，5 case）+ `temp_root.hpp`（~40–50/S；只含 `inline make_temp_root`，不放业务）。
   - `tools/file_size_tiers.py` 同提交登记：原 `paths_test` L→S；新 3 cpp+1 独立 hpp 入 S。重配 CMake 后跑 `aiaomr_cli_tests.exe`、`check_layers`；断言/标签/12 case/10 SECTION 不变，不改生产 API。
3. **`signature_meta.py` 拆 expected 校验**
   - 新 `core/signature_validation.py` 约 330 行：L774–1085 校验 helper 与 `validate_expected_signature_meta`；单向依赖 `signature_meta`（共享 `normalize_*`/`compare_change_lists`/`KEY_*`），不可反向 import。`core/expected.py` 改导入新模块；`signature_meta.__all__` 去掉 validate；保留 error 文案/顺序/`detail` 截断 1000。
   - 验证：`$env:PYTHONPATH="python"; .venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests\test_signature_metrics.py python\aiaomr_assess\tests\test_expected_tracks.py python\aiaomr_assess\tests\test_report_c6.py -q`，再全量 pytest。
4. **`staff.py` 抽 `staff/marks.py`**
   - 迁 L356–908（tie/slur/slide/truth-marks）约 575 行；`staff.py` 保留 L1–354 + `evaluate` + `load_truth`，从 `.marks` 导入 5 个 metric helper；保留 `normalized_slide_pairs`/`expected_slide_pairs` 的模块级 re-export 以保测试调用面；不要同笔合并重复 helper。可再拆 slides/arcs 两块但默认不做。
   - 验证：`test_staff_truth.py`、`test_staff_slide_pairs.py`、`test_staff_measure_route.py`，再全量 pytest；保持 failures/pending 追加顺序与 metric dict 键/round(...,4)。
5. **`calibration_registry.py` 先拆纯数据**
   - 新 `tools/calibration_registry_data.py` 约 1,330–1,370 行：搬 4 个豁免 frozenset、`EXEMPT_DETAILS`、`PIPELINE_SUPPORT_*`、`CONSTEXPR_UNIT_OVERRIDES`、`CLASSIFICATION_*` + `MEASURE_DERIVED_SEEDS`；主文件 `from calibration_registry_data import (...)` 重导出保 `cr.*` 22 项兼容；不要同笔清 stale/改 renderer/跑 `--freeze`。
   - 验证：`--build` 到 `build/tmp` 副本，当前 JSON/md 与新生成物 SHA256 逐字节相等；`check_calibration_registry.py --strict-evidence` 仍 PASS；`check_px_thresholds.py --strict` 仍 PASS。先让当前 dirty registry/md 落地。

其余 P2（`dump.cpp` 读写拆、`rhythm_events` 迁回、`cli.py` 抽 staff 阶段、字体验证条件拆）的边界、预计行数、风险与命令见对应证据报告；均**非必须、等对应子域下次改动/当前 WIP 落地后做**。

## 5. 未做/限制

- 未运行任何构建、C++ 测试或 pytest；只读检查器结果仅代表审阅时点当前脏树。实施前先跑全量基线（C++ 8 套件、pytest、health 7/7、`git diff --check`）并保存输出/字节金样。
- 未修改任何源码、测试、档位、生成物（本报告与证据副本除外）；未执行 git 操作。
- 结论对当前工作树快照；若 WIP 继续修改 `signature_helpers.cpp`/`measure_split.cpp`/`meta_shared.cpp`/`key_match.cpp`/`row_ownership.cpp`/`head/scan.cpp`，优先级与边界需复核。
