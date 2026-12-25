# Python 主包长文件只读审阅（`aiaomr_assess`）

审阅口径：当前工作树实读；行数一律用 `len(Path(f).read_text(encoding="utf-8").splitlines())`（官方口径，含空行）。任务消息开头的数字是去空行口径；官方口径下五个目标文件分别为 1796 / 1120 / 1094 / 659 / 609，`truth/gp7_truth.py` 为 503。本文所有「行数、占比」均是官方口径。未改源码、未跑 git、未跑网络、未运行 pytest；调用关系和覆盖结论来自源码与测试的静态阅读，测试命令供实施后验证。判据采用 `docs/archive/plan/20261221_file_merge_plan.md` §2.1：一句话职责、按变化原因、边界可独立测试、行数只触发复核；这些 Python 文件属于评估/开发工具，不是产品运行链。

## 结论速览

- **应拆且先做**：`core/signature_meta.py`——expected 预校验与运行时比较是两个阶段、两套调用方/测试；拆出约 330 行的校验模块，主文件降到约 780 行，风险低。
- **应拆、收益最高**：`staff/staff.py`——1120 行中 553 行是 tie/slur/slide/truth-marks 关系评分；与符头/计数结构门相比变化原因不同，测试也天然分成两组。拆出约 575 行 `staff/marks.py`，主文件约 575 行。
- **可拆、中收益**：`cli/cli.py`——`run_staff_unit` 是 181 行的独立阶段处理器，却放在入口/门面文件里；移到 `cli/cli_staff.py`（约 220 行）后主文件约 475 行，但须同步测试打桩目标。
- **不建议拆**：`report/report_c6.py` 不是多个独立分析报告合写，而是一份 C6 契约的派生、聚合、渲染合体；按章节/指标拆会割裂同一机制。`test_signature_metrics.py` 是 T03 端到端测试矩阵；`truth/gp7_truth.py` 是共享一次 GPIF 解析的单一格式 reader；三者均保留。
- 附带优先项不是拆分：`measure/measure_trace.py`（441 行）在 `tests/` 中**零直接/间接引用**；`report_c6` 的 staff-truth 结构回填和 trace 兜底也无专门用例。先补这些行为回归，比按行数切文件更有价值。

---

## 1. `python/aiaomr_assess/report/report_c6.py`（1796 行）

### 1.1 一句话职责与调用

**职责**：从已有 assessment report 字段及报告里记录的 artifact 路径只读回填，派生一份 C6 `metric_contract`（逐单元指标、结构证据、分组、summary、verdict），并渲染报告中唯一的「C6 指标总览」Markdown 节；不改任何层判定或阈值，也不从 warning 文本猜指标。

**调用链（全部）**：

- `report/report_io.py:8,16` `write_report()` → `enrich_report()`，写 `report.json` 前回填 `metric_contract` 并迁移 `schema_version`。
- `report/report_markdown.py:6,59` `render_markdown()` → `render_c6_section()`，拼进 `report.md`。
- 测试：`tests/test_report_c6.py`（7 个测试）直接调 `derive_c6`、`report_io.write_report`、`report_mod.render_markdown`；`tests/test_signature_metrics.py` 的 2 个报告/C6 测试直接调 `derive_c6` 并断言渲染行。生产侧无其它入口，也没有按指标/章节单独调用的公开入口（`__all__` 仅 `derive_c6/enrich_report/render_c6_section/unit_key` 与常量）。

### 1.2 结构地图

顶层：50 个函数、0 个类、8 个赋值；顶层函数定义行合计 1555 行（86.6%）。整文件按官方口径为 1796 行，连续分块如下（合计 1796）：

| 区块 | 行区间 | 行数 | 占比 | 顶层内容 |
|---|---|---:|---:|---|
| 模块说明/常量/定义 | L1–111 | 111 | 6.2% | 常量 `REPORT_SCHEMA_VERSION`、`C6_CONTRACT_VERSION`、`DEFAULT_ROOT`、正则/分箱/代码表；**`DEFINITIONS` L26–111（86 行纯契约文案）** |
| 基础工具 | L112–228 | 117 | 6.5% | `_as_int`、`_as_float`、`_na`、`_load_json`、`_resolve_path`、`unit_key`、`_event_data`、`_pages`、`_source_kind`、`_domain` |
| 单指标派生 | L229–468 | 240 | 13.4% | `_note_f1`、`_abstain`、`_lossy`、`_strict`、`_tie_dropped`、`_tie`、`_rests`、`_durations` |
| 结构指标（artifact/metrics 回填） | L469–859 | 391 | 21.8% | `_load_artifacts`、`_sorted_measures`、`_time_pair`、`_time_runs`、`_time_signature_from`、`_printed_from`、`_multirest_from`、`_measure_count_from`、`_structure_from_expected`、`_structure_from_staff_truth`、`_structure_from_metrics`、`_structure` |
| checks / 校准 / warnings | L860–1053 | 194 | 10.8% | `_check`、`_calibration_from_samples`、`_calibration`、`_warnings_per_page` |
| 单元/分组/契约 | L1054–1478 | 425 | 23.7% | `_unit_entry`、`_mean`、`_rate`、`_status_counts`、`_merge_calibration`、`_group_entry`、`_group_structure`、`_verdict`、`_build_groups`、`derive_c6`、`enrich_report` |
| 格式工具 / Markdown 渲染 / 导出 | L1479–1796 | 318 | 17.7% | `_num`、`_pct`、`_pct_or_na`、`_contract_for`、`render_c6_section`（L1512–1790，279 行）、`__all__` |

### 1.3 证据化判断：不是多个独立报告合写；不建议按章节或指标拆

1. **只有一个输出契约、一个输出节**：`derive_c6` L1440–1463 返回一个 `{"version","report_schema_version","definitions","units","groups","summary","verdict","notes"}`；`enrich_report` L1466–1476 是唯一写盘入口；`render_c6_section` L1512–1790 只有一个 Markdown `## C6 指标总览`，其下「检查规则命中 / 结构门 / T03 子项 / 休止时值 / 分组 / C6 口径」都是同一契约的渲染视图，不是各自可独立生成、独立调用的报告。`rests` 与 `durations` 也被并入同一 `_unit_entry` 的 `structure`；所有维度共同组织进同一份 `summary`，`verdict` 也由同一 report 口径统一产出。
2. **变化原因横切，而不是分节独立**：当前 T03 子项同时分布在 `DEFINITIONS`、`_structure_from_metrics`、`_group_structure`、`render_c6_section`，并由 `test_signature_metrics.py` 做 C6/报告端到端断言。再加一个指标通常也要同步改定义、单指标/聚合、unit entry、render 多处；若按 `_note_f1` / `_tie` / `_check` / 各节拆，会把同一改动的落点拉到 4–5 个文件，正踩 §2.1 第 2 条。
3. **重复不构成独立模块**：`_printed_from`（L579–601）与 `_multirest_from`（L604–628）的逐格匹配/差分框架相同；`_group_structure` 的 `ratio_metric`（L1330–1341）与 `signature_metric`（L1343–1360）近似重复；`_group_entry` 局部 formal 计数（L1149–1155）重复 `_status_counts`（L1092–1100）。它们都是同一文件内的同口径小范围重复，先合并为私有 helper 即可，不值得各自成文件。
4. **纯数据/文案可抽离点只降低篇幅**：`DEFINITIONS` 86 行已是单独 dict，抽成数据模块约 95 行；`render_c6_section` 约 279 行文本格式是唯一输出格式，抽成 `report_c6_markdown.py` 约 320 行。两者都只是搬家：核心契约仍约 1480 行，且新增指标一般仍需同时动核心与渲染；除非将来报告展示需要独立于 JSON 契约迭代，否则收益低。**判断：保留当前单文件；不列入本轮拆分。**
5. **静态覆盖**：未发现死代码或未使用 import；但 `tests/` 无 `_structure_from_staff_truth`、trace 兜底 `_check(root=...)` 的直接用例，且「检查规则命中」「休止/时值」「C6 口径」等渲染节的标题/内容没有逐节断言（已有 7 + 2 个测试覆盖 tie 回归、formal/gate/lossy/strict 同框、分组、checks/warnings/calibration、skeleton+expected 结构、N/A、写盘与部分渲染）。这是覆盖缺口，不是拆分理由。

### 1.4 若不拆：理由与可选边界

- 理由：单一 C6 契约 + 单一 Markdown 输出节；所有维度共享 `_unit_entry → summary/groups/verdict` 与同一版本号/定义；跨节改动是常态。拆成多个「分析报告」没有独立调用/测试边界，属于因大而切。
- 可选的**低收益**阶段边界（不作为本轮建议）：`report_c6_markdown.py`（约 320 行，拿走 `_num/_pct/_pct_or_na/_contract_for/render_c6_section`），核心保留约 1480 行；`report_c6_definitions.py`（约 95 行，仅数据）。如实施，需同步 `report_markdown.py` 导入、`__all__`、`test_report_c6` 对 `report_c6.DEFAULT_ROOT` 的 monkeypatch（`_contract_for` 调用的仍是 `report_c6.derive_c6`，打桩位置不能丢）。

### 1.5 附带发现（只指出，不改）

- 纯数据：`DEFINITIONS` L26–111（86 行）；C6 三条 notes L1458–1462；其余大量中文读法是内联在 render 条件里，不是常量表。
- 重复：见 1.3 第 3 条；另 `_printed_from` / `_multirest_from` 可抽同构的逐格匹配 helper。
- 死代码：静态 AST 未见未调用函数或未使用 import。

---

## 2. `python/aiaomr_assess/staff/staff.py`（1120 行）

### 2.1 一句话职责与调用

**职责**：staff truth 门：由 truth 推导符号/符头/符干/横梁/符尾/临时记号与各类 mark 关系的期望，和 staff dump 对比后输出 checks、metrics、failures、pending。当前实际混装两类业务域加结果编排：结构符号门、tie/slur/slide/truth-marks 关系评分、`evaluate` 汇总。

**调用**：
- 生产：仅 `cli/cli.py:35,246,251`（`staff_mod.load_truth` 在 `run_staff_unit` L246；`staff_mod.evaluate` L251）。
- 测试：`tests/test_staff_truth.py`（11 个测试，含 `derive_counts` 直接调用与 `evaluate` 结构门/覆盖/计数/tie/slur），`tests/test_staff_slide_pairs.py`（9 个测试，含 `normalized_slide_pairs`、`expected_slide_pairs` 直接调用与 slide 硬门/single/truth marks），`tests/test_staff_measure_route.py`（5 个 CLI 路由测试，打桩 `staff_mod.evaluate/load_truth`）。生产无其它模块直接导入该文件。

### 2.2 结构地图

顶层：41 个函数、0 个类、11 个赋值；函数定义行合计 992 行（88.6%）。连续分块（合计 1120）：

| 区块 | 行区间 | 行数 | 占比 | 顶层内容 |
|---|---|---:|---:|---|
| 模块说明/常量 | L1–47 | 47 | 4.2% | `TICKS`、`SHORT`、`BASE`、`LETTER_STEP`、`COUNT_KEYS`、`SLIDE_PAIR_KINDS`、`SLIDE_KIND_ALIASES`、`HEAD_TOLERANCE_PX`、`HEAD_HALF_DEG`、`CLEF_BOTTOM_PITCH` |
| 记谱/计数推导 | L48–237 | 190 | 17.0% | `key_letters`、`spell`、`diatonic_step`、`expected_signs`、`cell_to_bar`、`_layer`、`_beam_unit`、`_add_group`、`derive_counts`、`expected_counts` |
| 符头/裁片/计数比对 | L238–354 | 117 | 10.4% | `_match_heads`、`_clef_offset`、`_note_y`、`_staff_rows`、`_staff_index`、`_expected_positions`、`_crop_head_coverage`、`_count_actual` |
| tie/slur 弧（record） | L355–547 | 193 | 17.2% | `expected_tie_arcs`、`truth_has_tie_marks`、`actual_tie_arcs`、`_tie_arcs_metric`、`expected_slur_arcs`、`actual_slur_arcs`、`_slur_arcs_metric` |
| slide pairs / 单侧 slide | L548–827 | 280 | 25.0% | `_optional_int`、`_normalize_slide_kind`、`_slide_pair_from_raw`、`_slide_pair_key`、`_same_slide_pair`、`normalized_slide_pairs`、`expected_slide_pairs`、`actual_slide_pairs`、`_slide_pairs_metric`、`_is_single_raw_slide`、`expected_single_slides`、`actual_single_slides`、`_single_slides_metric` |
| truth truth-marks 记录 | L828–909 | 82 | 7.3% | `_truth_marks_metric`（合并 expected/measure 的 slide+tie 计数） |
| 编排/加载 | L910–1120 | 211 | 18.8% | `evaluate`（L911–1112，202 行）、`load_truth` |

### 2.3 证据化判断：应拆；关系标记评分是独立子域

1. **两个变化原因**：结构门（L48–354：由 truth 推导符头/空心/符干/横梁/符尾/临时记号和裁片覆盖，门值 `checks/head/hollow/counts/accidentals`）与关系评分（L356–908，553 行，占 49.4%：tie/slur 弧、slide 硬门、单侧 slide、truth-marks）独立演化——slide 硬门是后来增加的独立功能，tie/slur/single 又分 record-only 与 gate；修改 slide kind 归一化/Gate 不会触及计数推导，反之亦然。二者共用一个 `evaluate` 只是结果汇总。
2. **测试已经按子域拆开**：`test_staff_truth.py` 与 `test_staff_slide_pairs.py` 完全分开；前者里的 tie/slur 用例也只是经 `evaluate` 读 metrics。关系评分可独立测试，结构计数也可独立测试，符合 §2.1 第 3 条。`evaluate` 只是把它们拼进同一个 `metrics`/`failures`。
3. **规模超 1000 且拆分不破坏机制**：`evaluate` 需要结构 block 与 relation metric，但 relation 函数本身自成一套“truth 按 bar → dump 按 cell 对齐 → 逐 bar diff/P-R-F1 → metric dict”的流水；搬到独立模块后只是 `evaluate` 从新模块导入五个 metric 函数。与 report_c6 不同，新增一个 relation 通常只动 marks 模块（外加 `evaluate` 的汇总列表一行），改动集中。
4. **低耦合证据**：搬移候选 L356–908 不依赖 L1–354 的任何符号/计数 helper；它只依赖 `Any` 与自己的 `_is_single_raw_slide`/`_normalize_slide_kind`。`staff.py` 无需反向依赖标记模块的实现细节，只需导入五个 metric 函数与（如需保留测试的导入面）两个公开归一化函数。

### 2.4 拆分边界、预计行数、风险与测试

**主方案（推荐，两块）**：

- 新 `python/aiaomr_assess/staff/marks.py`（约 575 行；553 行迁出 + 模块说明/导入）：迁入 L356–908，含 tie/slur 弧期望/实际/指标、`normalized_slide_pairs`/`expected_slide_pairs`/`actual_slide_pairs`/`_slide_pairs_metric`、single-slide 三件套、`_truth_marks_metric`、相关常量 `SLIDE_PAIR_KINDS`/`SLIDE_KIND_ALIASES`。它不依赖 `staff.py`。
- `staff/staff.py`（约 570–580 行）：保留 L1–354 的符号/计数/符头/裁片 helper、`evaluate`（改为从 `.marks` 导入 `_tie_arcs_metric`、`_slur_arcs_metric`、`_slide_pairs_metric`、`_single_slides_metric`、`_truth_marks_metric`）与 `load_truth`；若不动测试，保留 `normalized_slide_pairs`、`expected_slide_pairs` 等名称的模块级导入（re-export），以免 `staff.<name>` 调用面破裂。
- 可选细化（若要求每个模块 ≤500 行）：再拆 `staff/slides.py`（约 300 行，L548–826 的 pair/single slide 归一化、硬门与记录）与 `staff/arcs_truth_marks.py`（约 300 行，L356–547 + L828–908 的 tie/slur/truth-marks）；后者 import `_is_single_raw_slide` 这一点小跨模块依赖。**默认不做**，两块的改因已足够清晰，避免为行数再碎切。

**行为不变风险**：低到中。纯搬移，无全局状态；注意三点：保留 `evaluate` 里 `failures`/`pending` 追加顺序（先结构门后 legato、shift，再 pending；测试/报告有字符串顺序依赖），保留 metric dict 的全部键与 `round(...,4)`、`diff_bars` 截断 50/12 的口径；若保留 `staff.normalized_slide_pairs` re-export，要确认 `staff.py` 导入的是同一函数对象。不要在搬运同一笔改动里合并 P/R/F1 helper。

**建议验证命令（本次未运行，先记录 baseline 再执行）**：

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests\test_staff_truth.py python\aiaomr_assess\tests\test_staff_slide_pairs.py python\aiaomr_assess\tests\test_staff_measure_route.py -q
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q
```

### 2.5 附带发现（只指出，不改）

- **重复计算**：`evaluate` 第一遍用 `_match_heads`（L960）算 `matched/extra`，L989–1016 又完整重做一遍同样的贪心配对，只为统计 `hollow_matched`。可让配对 helper 一次返回 hollow 命中数，属于独立清理，不建议和拆分同笔做。
- **重复 helper**：`_slide_pairs_metric`（L678–736）与 `_single_slides_metric`（L773–826）的 bar diff、matched、precision/recall/F1、detail 拼装、结果 dict 几乎同构；`_tie_arcs_metric`/`_slur_arcs_metric` 的 `diff_bars` 逻辑同样重复；`actual_tie_arcs`/`actual_slur_arcs` 的“查 connectors 存在性 + 两端 head>=0”结构重复。可在真实重复压力出现后再抽 `_bar_diff` / `_prf_metric`，不要预先抽象。
- **纯数据**：`TICKS/BASE/LETTER_STEP/HEAD_TOLERANCE_PX/CLEF_BOTTOM_PITCH` 是记谱规则表，和 `spell/derive_counts/_note_y` 强耦合，不建议单独抽数据文件。
- **死代码**：静态 AST 未见未调用函数或未使用 import。覆盖由两组逻辑测试共 20 例（`test_staff_truth.py` 11 + `test_staff_slide_pairs.py` 9）加 5 个 CLI 路由挂接测试组成；未发现需补充的拆分验收项。

---

## 3. `python/aiaomr_assess/core/signature_meta.py`（1094 行）

### 3.1 一句话职责与调用

**职责**：T03 谱号/调号/拍号 meta 的归一化与两套语义——expected vs actual dump 的运行时比较（供 skeleton 门），以及 expected meta 对 truth 的预校验（供 expected 加载）。两套语义共用 normalization/change/time 比较原语。

**两个阶段、两类调用方**：

- 运行时比较：`skeleton/skeleton_metrics.py:197` `_signature_metrics()` → `compare_signature_meta(expected.meta, dump.meta)`，产出 `clef_ok/key_ok/time_ok/clef_changes/key_changes/clef_key_time_ok`；由 skeleton 评测/CLI 路由使用。
- 数据校验：`core/expected.py:20,189` 导入并调用 `validate_expected_signature_meta(...)`，把错误并入 expected errors；由 skeleton/measure 的 `_prepare_*` 预检使用。
- 测试：`tests/test_signature_metrics.py:12` 直接 `from aiaomr_assess.core.signature_meta import compare_signature_meta`；其 16 个测试由 13 个比较/gate 集成用例（经 `skeleton_metrics`）、1 个纯接口直调用例（L506）和 2 个报告/C6 用例组成。`tests/test_expected_tracks.py:18` 直接 `normalize_change_events`（L90 调用），6 个用例全部经 expected 校验路径覆盖 `validate_expected_signature_meta`。无其它生产调用方。

### 3.2 结构地图

顶层：35 个函数、0 个类、10 个赋值；函数定义行合计 962 行（87.9%）。连续分块（合计 1094）：

| 区块 | 行区间 | 行数 | 占比 | 顶层内容 |
|---|---|---:|---:|---|
| 模块说明/常量 | L1–49 | 49 | 4.5% | 状态常量 `KEY_KNOWN/UNKNOWN/ABSENT`、`STATUS_PASS/FAIL/PENDING`、`_CHANGE_FIELD` |
| key/clef 基础语义 | L50–116 | 67 | 6.1% | `_as_int`、`normalize_clef`、`read_key_state`、`is_courtesy_change`、`_change_value`、`_change_base` |
| 序列归一化 | L117–216 | 100 | 9.1% | `normalize_change_events`、`normalize_time_entries` |
| 序列比较/change 列表 | L217–336 | 120 | 11.0% | `_identity_change`、`_identity_time`、`_compare_sequences`、`_change_json`、`_value_text`、`_change_problems`、`compare_change_lists` |
| scope 归一化/对齐 | L337–495 | 159 | 14.5% | `normalize_scopes`、`_scope_from_item`、`_scope_label`、`_scope_key`、`_key_summary`、`_clef_summary`、`_key_compare`、`_pair_scopes` |
| 聚合 changes/effective | L496–624 | 129 | 11.8% | `_aggregate_changes`、`_aggregate_effective` |
| 比较入口 | L625–772 | 148 | 13.5% | `_compare_time`、`compare_signature_meta` |
| expected 校验 helper | L773–910 | 138 | 12.6% | `_ALLOWED_CLEFS`、`_ALLOWED_CLEF_CHANGE_VALUES`、`_format_change_items`、`_format_change_json`、`_expected_change_errors`、`_validate_tracks_shape`、`_validate_staves_shape`、`_truth_key_state`、`_truth_change_major` |
| expected 校验入口/导出 | L911–1094 | 184 | 16.8% | `validate_expected_signature_meta`（L912–1085，174 行）、`__all__` |

### 3.3 证据化判断：应拆；校验阶段与运行时比较是两个阶段

1. **调用方/测试天然两分**：`compare_signature_meta` 只有 skeleton 运行时一个生产调用（`expected.py` 不调它；`expected.py` 调的是 `validate_expected_signature_meta`），比较路径及其报告展示由 `test_signature_metrics.py` 的 16 个用例覆盖（1 个纯接口直测，其余经 skeleton/报告集成）；`validate_expected_signature_meta` 只有 expected 预检一个生产调用，对应 `test_expected_tracks.py` 的 6 个用例。两者的失败语义也不同：比较路径要产出可观测 metrics（`matched/total`、`mismatches`、`missing/extra`）；校验路径返回 error string 列表，且额外承担“expected 必须是纯 change、初始声明/ courtesy 必须在 expected 里清掉、allowed clef 只有 bass/treble、truth 单轨缺口、major 只冻结 truth”等**只属于数据预检**的规则。
2. **校验专有代码集中且没有运行时依赖**：L774–1085（312 行）的 `_ALLOWED_*`、`_expected_change_errors`、两个 shape validator、`_truth_key_state`、`_truth_change_major` 与 `validate_expected_signature_meta` 只被校验入口使用；`compare_signature_meta` 不引用它们。归一化/比较原语（L50–624 等）由两边共用，留在 `signature_meta.py` 即可。拆出校验模块不破坏“change 规则”这个共享机制核心。
3. **不是按行数切**：即使不考虑 1094 行，expected 校验与运行时评分/展示也有不同的演进轴：前者涉及 truth 对账、expected 形状、allowed clef 与 major 冻结，后者涉及新增子指标、unknown≠0、P/V gate。当前 `_validate_tracks_shape`/`_validate_staves_shape` 只被预检调用。
4. **风险低**：纯函数搬移，无状态、无 IO、无缓存；唯一行为面是 error string 文案/顺序和 `__all__`/导入路径，保持文本与遍历顺序即可。

### 3.4 拆分边界、预计行数、风险与测试

- 新 `python/aiaomr_assess/core/signature_validation.py`（约 330 行；312 行迁出 + 说明/导入）：迁入 L774–1085 的 expected 侧全部校验 helper 与 `validate_expected_signature_meta`；可命名为 expected-side validation，不参与 compare。它从 `signature_meta` 导入共享的 `_as_int`、`_value_text`、`_CHANGE_FIELD`、`_scope_label`、`normalize_clef`、`normalize_scopes`、`normalize_change_events`、`normalize_time_entries`、`_compare_sequences`、`_identity_time`、`compare_change_lists` 及 `KEY_*` 常量。注意方向：新模块单向依赖 `signature_meta`，`signature_meta` **不要**反向 import 新模块，避免环。
- 保留 `signature_meta.py`（约 780–790 行）：L1–772 的归一化/比较原语与两入口中的 compare，加新的 `__all__`（去掉 `validate_expected_signature_meta`）。同步把 `core/expected.py` 的导入改到新模块；本库内未发现其它直接导入该函数的调用方（测试也无直接 import）。若不保留旧导入面，需接受 `signature_meta.validate_expected_signature_meta` 这一路径消失；用薄 wrapper 做兼容会引入延迟导入/耦合，不建议。这是唯一的 API 面变更。
- 可选进一步三分（不做）：再抽 `core/signature_normalize.py`（L49–335 约为 290 行）供两者共用，`signature_compare.py`（L337–771 约 435 行）与 `signature_validation.py`（约 330 行）；但这会把一个共享 change 规则拆到 3 个文件，且当前主文件降到约 780 已可接受，三分收益低。**主方案：只拆校验（两块）。**

**行为不变风险**：低。保持 6 个 error 文案（如 `key_changes 必须为纯 change`、`meta.tracks ...`）、`problems` 去重顺序、`detail` 截断 1000、`order_ok` 计算不变；不顺手改 `normalize_change_events`/`_compare_sequences` 的共享逻辑。测试直接依赖明确：`test_expected_tracks` 断言 error 文案；`test_signature_metrics` 断言 metrics 字段。

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests\test_signature_metrics.py python\aiaomr_assess\tests\test_expected_tracks.py python\aiaomr_assess\tests\test_report_c6.py -q
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q
```

### 3.5 附加发现（只指出，不改）

- 重复：L706–723 两个 change 的 pending 空 result dict 逐字同构；`normalize_change_events`（L136–168）与 `normalize_time_entries`（L195–212）都实现“measures 升序 + 重复 measure + 冗余”三套循环；`_validate_tracks_shape`（L817–855）与 `_validate_staves_shape`（L858–884）的 staff/scope 校验重复，只在 track 去重/前缀不同。可抽一个 `_pending_change_result(problem)` 与 `_sequence_facts`，但会碰 change 规则，建议单列并保测试。
- 纯数据：`_ALLOWED_CLEFS`、`_ALLOWED_CLEF_CHANGE_VALUES` 仅两小表，无需独立模块；`_CHANGE_FIELD` 也仅是映射。
- 死代码：静态未见未调用函数/未使用 import。覆盖缺口：兼容读取的扁平 `meta.staves`（`normalize_scopes` L367–384）与 `_validate_staves_shape` 在 `test_signature_metrics.py` / `test_expected_tracks.py` 中没有直接构造用例（两处测试的 `"staves"` 均在 `tracks` 嵌套形状下）；`compare_signature_meta` 的纯接口直测只有 1 例（主要靠 skeleton 集成覆盖）。补测属于行为覆盖，不是拆分必需。

---

## 4. `python/aiaomr_assess/cli/cli.py`（659 行）

### 4.1 一句话职责与调用

**职责**：assessment CLI 入口（参数解析后编排发现/准备/运行/报告/退出码）、staff 单元路由（`run_staff_unit`）、review 根安全校验与兼容导出面。真正的单次阶段处理已在 `cli_skeleton.py`/`cli_measure.py` 等文件，`run_staff_unit` 却留在入口文件。

**调用**：
- 生产：`aiaomr_assess/__init__.py:2`、`aiaomr_assess/__main__.py:3`、`cli/__init__.py:1`、`cli/__main__.py:3` 全部只导入 `main`；`run_staff_unit` 唯一生产调用为 `main` L532，`review_root_for` 唯一生产调用为 `main` L457，`_select_units` 由 `main` L462，`_exception_result` 由 `main` L561。
- 测试：6 个测试文件 `from aiaomr_assess.cli import cli`。AST 直接 `cli.<attr>` 访问 17 个属性：`EXIT_FAILED`, `EXIT_TOOL_ERROR`, `UnsafeCleanError`, `_clean`, `_clean_review_root`, `_page_checks_failed`, `_update_review_index_summary`, `check_purify`, `discover`, `frame_order_checks`, `main`, `page_semantics_checks`, `review_root_for`, `run_cli`, `run_staff_unit`, `staff_mod`, `subprocess`；另有通过 `monkeypatch.setattr(cli, "<name>", ...)` 的字符串属性（如 `copy_skeleton_review`、`copy_measure_review`）。其中 `test_staff_measure_route.py` 的 5 个用例直接调 `cli.run_staff_unit`，并 monkeypatch `cli.run_cli`、`cli.check_purify`、`cli.copy_skeleton_review`、`cli.copy_measure_review`、`cli.staff_mod`；`test_assess_trust_report.py`/`test_assess_recognition_stub.py` 走 `cli.main`，`test_cli.py` 调 `review_root_for`/清理/页语义 helper。

### 4.2 结构地图

顶层：5 个函数、0 个类、1 个赋值（`__all__`）；函数定义行合计 444 行（67.4%）。连续分块（合计 659）：

| 区块 | 行区间 | 行数 | 占比 | 内容 |
|---|---|---:|---:|---|
| docstring/`__future__` | L1–14 | 14 | 2.1% | 模块说明 |
| import 区 | L15–118 | 104 | 15.8% | 95 个导入名（标准库/本地模块/重导出） |
| `__all__` | L119–203 | 85 | 12.9% | 81 个导出名 |
| `run_staff_unit` | L204–384 | 181 | 27.5% | staff truth 门 + 同 dump 上 measure 门 + review 资产/checks/状态合并 |
| `_select_units` | L385–394 | 10 | 1.5% | case/set 过滤 |
| `review_root_for` | L395–420 | 26 | 3.9% | review 根受控范围/路径安全 |
| `_exception_result` | L421–442 | 22 | 3.3% | 未捕获异常 → error 单元条目 |
| `main` | L443–659 | 217 | 32.9% | 参数/发现/prepare/并发运行/report/index/清理；含 `if __name__` |

### 4.3 证据化判断：可拆（中收益）；抽 stage handler，不拆 `main`

1. **阶段处理器错位**：`run_staff_unit` L204–383 实际承担“staff truth + 可选 measure + review 拷贝 + checks + 状态合并”（5 个测试单独覆盖）；相邻 `cli_skeleton.py`（179 行）、`cli_measure.py`（286 行）已是同构阶段模块，唯独 staff 路由留在 `cli.py`，是明显的边界不一致。把它抽到 `cli/cli_staff.py` 与现有结构一致，不引入新抽象。
2. **`main` 不宜再切**：`main` L443–655 是单一 CLI 编排过程（准备→运行→汇总→写 report→退出码），有并发、finally 清理、index 失败处理与 stdout 耦合；拆成多个阶段模块会破坏单次编排的局部不变量，且其调用关系只有入口层。保留 `main`、`_select_units`、`review_root_for`、`_exception_result` 在 `cli.py`。
3. **大量导出是门面成本，不是死代码**：`95` 个导入名中 `62` 个在函数体使用；其余 `33` 个里除 `annotations` 外的 `32` 个均未在函数体加载，全部列在 `__all__`（81 项），主要服务兼容属性/重导出。生产入口外部只使用 `main`；测试直接访问 17 个属性（另有字符串 patch），其中 `subprocess`、`frame_order_checks`、`page_semantics_checks`、`EXIT_FAILED` 仅通过 `cli` 重导出被测试用。精简导出面是另一个低收益、需同步测试访问/打桩面的事；不要与移动 `run_staff_unit` 混做。
4. **为什么不是「必须」**：不拆也能工作；移动收益是把入口文件从 659 降到约 475（原 181 行处理器 + 少量 import 调整），让 `cli.py` 回到 <500 的入口/门面职责。拆分成本主要在测试打桩目标，不在生产逻辑。

### 4.4 拆分边界、预计行数、风险与测试

- 新 `python/aiaomr_assess/cli/cli_staff.py`（约 220 行）：迁入 `run_staff_unit` L204–383，带入它需要的 `run_cli`、`parse_events`、`_clean`、`copy_*`、`check_purify`、`_page_checks_failed`、`_attach_final_gp`、`_measure_result_dict`、`_measure_truth_info`、`display_path`、`staff_mod`、`measure_mod` 等导入。`cli.py` 中 `main` 改为从 `.cli_staff` 导入 `run_staff_unit`；可在 `cli.py` 继续保留同名导入/`__all__`，使 `cli.run_staff_unit(...)` 调用仍可用。
- `cli.py` 保留 `main`、`_select_units`、`review_root_for`、`_exception_result`、门面导出；预计约 455–480 行（若连导出面一起精简则更少，但本步不建议）。
- **测试打桩风险（必须同步）**：`test_staff_measure_route.py` 现 monkeypatch `cli.run_cli`、`cli.check_purify`、`cli.copy_*`、`cli.staff_mod`。函数迁到 `cli_staff` 后，若测试仍打桩 `cli.*`，将打到门面上的旧绑定，`run_staff_unit` 实际使用的是 `cli_staff` 模块全局变量，假流水线不会生效。需把该文件的 patch 目标改为 `cli_staff.run_cli`/`cli_staff.check_purify`/`cli_staff.copy_*`/`cli_staff.staff_mod`（保留 `cli.review_root_for` 或其他 helper 的引用按实际位置调整）。这是本拆分的唯一实质成本。
- 行为不变风险：中（只因测试打桩）；生产逻辑原样搬移，函数内顺序、返回键、error 路径保持不变。不要在本步同时删 `__all__` 或调整 helper 命名。

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests\test_staff_measure_route.py python\aiaomr_assess\tests\test_cli.py python\aiaomr_assess\tests\test_assess_trust_report.py python\aiaomr_assess\tests\test_assess_recognition_stub.py -q
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q
```

### 4.5 附带发现

- 纯导出/数据：`__all__` 81 项、32 个仅重导出的导入名（外加 `annotations`）是主要门面开销；`import` 区本身已按阶段分层，无错误 import。
- 死代码：未见真正未调用 helper；测试使用的重导出不算死代码，但不能在不改测试的情况下直接删。
- 覆盖：`main` 由 `test_assess_trust_report.py`（formal、降级、异常、index）与 `test_assess_recognition_stub.py` 覆盖；`run_staff_unit` 由 5 个路由测试覆盖；`review_root_for` 由 `test_cli.py`/路由测试覆盖。`_select_units` 的 `--case/--set` 分支未见单独断言（经 main 路径可能被覆盖），但移动 `main` 后需保留对应回归入口。

---

## 5. `python/aiaomr_assess/tests/test_signature_metrics.py`（609 行）

### 5.1 一句话职责与调用

**职责**：T03 谱号/调号/拍号子项的端到端验收矩阵：从 `signature_meta` 归一化/比较，经 `skeleton_metrics._signature_metrics` 的 gate/P/V 语义，到 report Markdown/C6 展示。纯测试文件，只被 pytest 收集；不参与产品/评估运行链。无源码调用。

### 5.2 结构地图

顶层：21 个函数（16 个 `test_*` + 5 个 helper）、0 个类、1 个常量 `TIME_44`，测试函数定义合计 523 行（85.9%）；整文件 609 行。

| 区块 | 行区间 | 行数 | 占比 | 内容 |
|---|---|---:|---:|---|
| 说明/导入/helper | L1–58 | 58 | 9.5% | `_dump`、`_expected`、`_legacy_meta`、`_metrics`、`_track` |
| 比较/gate/结构用例 | L59–516 | 458 | 75.2% | 14 个 `test_*`：旧全局拆分与合并 gate、P/V 门、pending、major/unknown、全量 key change、courtesy、clef、shared time、逐 track/staff、piano 双谱表、单 scope 兼容、纯接口 |
| report/C6 展示用例 | L517–609 | 93 | 15.3% | 2 个 `test_*`：report Markdown/C6 子项与旧 report N/A |

### 5.3 证据化判断：不应拆；单文件承载一个特性的跨层回归

1. 16 个用例是同一 T03 契约的连续验收，而非混装多个不相关领域：前 13 个经 `skeleton_metrics` 集成打 `signature_meta` 比较，1 个纯接口直测，后 2 个在同一预期/实际 fixture 上验证 report/C6 呈现与旧 report 兼容。拆开会把一条「比较→gate→展示」的因果链切断。
2. 后 2 个报告测试仅 93 行（15.3%）；即便移入 `test_report_c6.py`（413 → 约 506 行）也只省 93 行，却把 T03 的展示断言与其契约来源分开，收益低。`test_report_c6.py` 与它分别承担 C6 字段/分组/结构契约与 T03 子项语义，分工清楚。
3. 超 500 的驱动是 16 个场景的覆盖量，不是同一职责的机械堆砌；函数内 fixture 重复（`_track` 等）是测试数据构造，不足以拆文件。validation 侧另有 `test_expected_tracks.py`（6 个用例），无需把它们并来凑数。

**不拆理由**：按输入/输出层切会丢失最关键的跨层回归；拆出 93 行展示测试的收益不及导入/阅读成本。**不建议拆；若未来 T03 报告断言继续增长，优先并入 `test_report_c6.py` 而不是新开第三个文件。**

### 5.4 附带发现（只指出，不改）

- 覆盖：13 个比较/gate 用例经 `_signature_metrics` 间接覆盖 `compare_signature_meta`，另有 1 个很短的纯接口直测；扁平 `meta.staves` 非嵌套形状、部分 `normalize_*` helper 的边界（非法条目、重复 scope 的某些分支）无直接断言；`test_expected_tracks.py` 侧也只测 `tracks` 嵌套，未直接测 `_validate_staves_shape`。
- 无死代码/重复 helper 问题；`_legacy_meta` 与 `_track` 是场景构造器，`_metrics` 是单一调用包装，正常。测试文案断言很多是契约可见输出，不宜因“像文案”删除。

---

## 6. 一并审阅：`python/aiaomr_assess/truth/gp7_truth.py`（503 行，官方口径 >500）

### 6.1 一句话职责与调用

**职责**：纯 Python 读取 `.gp`（ZIP + `Content/score.gpif`）truth，产出结构事实和逐小节 measure truth；不含图片识别、不猜图，只读 truth 的 TAB 事实。

**调用**：
- 结构：`truth/truth.py:20,66` 经 `read_structure` → `GP7File.truth_source`（`TruthSource` 字段）。
- measure：`measure/measure_truth_load.py:8–9,211` 经 `read_measure` → `GP7File.measure_truth`，`GP7TruthError` 转 `MeasureTruthError`。
- 测试：`tests/test_gp7_truth.py` 6 个用例（kletka 结构+measure、old_man 空小节 implicit rest/slides、staff_gallery 拍号/调号/三连音、JSON truth 路由经 `_prepare_skeleton`、go_go_maniac 多轨结构、`_load_file` 缓存共享/失效）。

### 6.2 结构地图

顶层：7 个函数、2 个类（`GP7TruthError`、`GP7File`）、3 个赋值；函数+类定义行合计 452 行（89.9%）；`GP7File` 有 17 个方法。连续分块（合计 503）：

| 区块 | 行区间 | 行数 | 占比 | 内容 |
|---|---|---:|---:|---|
| 说明/导入/常量 | L1–30 | 30 | 6.0% | `TICKS_PER_BEAT=480`、`NOTE_VALUES`（纯映射） |
| 错误/XML helper | L31–80 | 50 | 10.0% | `GP7TruthError`、`_text`、`_as_int`、`_empty_runs`、`_read_gpif` |
| GPIF 解析索引 | L81–231 | 151 | 30.0% | `GP7File.__init__`、`_parse_tracks/_track_order/_parse_masterbars/_parse_bars/_parse_voices/_parse_beats/_parse_rhythms/_parse_notes` |
| 结构事实 | L232–330 | 99 | 19.7% | `bar_refs`、`_bar_for`、`_tuning_for`、`_measure_empty`、`_initial_tempo`、`truth_source` |
| measure truth | L331–472 | 142 | 28.2% | `_duration_ticks`（时值/附点/连音）、`measure_truth` |
| 缓存与公开读取入口 | L473–503 | 31 | 6.2% | `_FILES`、`_load_file`、`read_structure`、`read_measure` |

### 6.3 证据化判断：不应拆

1. **单一职责与共享解析机制**：一句话是「读 `.gp` truth」，两种输出（structure / measure）都消费 `GP7File` 一次解析出的同一份 `tracks/masterbars/bars/voices/beats/rhythms/notes` 索引；`bar_refs` 缓存也在类内。拆成「GPIF 解析」+「结构/measure 派生」会迫使后者访问前者的内部半成品字典或重复解析，破坏同一共享机制，风险明显高于收益。
2. **规模刚过边界**：503 行仅比 500 多 3 行；按目录与调用都是一个格式 reader（无多个分析报告、无多阶段入口）。行数本身不构成拆分理由；若改解析，通常随 GPIF 布局变化沿 `_parse_*`/消费段改，模块内改因集中。
3. **测试通过同一入口验证共享缓存**：`test_gp7_file_cache_is_shared_across_loaders_and_invalidates_on_change` 直接验证结构/measure 共用一次读、size/mtime 失效，并 monkeypatch `_read_gpif`/`_FILES`；拆分后该回归需跨模块重写。`GP7TruthError` 的 2 个调用方兼容也保持现状最简单。

### 6.4 若不拆：理由与纯数据/覆盖

- 理由：单一 `.gp` truth reader，共享 GPIF 索引与缓存；行数仅略超 500；结构/measure 共用同一解析机制；没有可独立变化且低耦合的第二个模块边界。
- **不拆；不建议仅因 503 行抽模块。** 若未来新增第三种 truth 视图（如独立小节数据）再考虑按视图抽方法，而非搬 `_parse_*`。
- 纯数据：`NOTE_VALUES` L20–30（11 行）与 `TICKS_PER_BEAT` 是格式常量，抽离无收益。
- 覆盖与风险（只指出）：现有 6 例只断言正常真实 `.gp` 的结构/measure 主字段、implicit rest 和缓存；未直接覆盖坏 ZIP/坏 XML/缺 `score.gpif`、缺 rhythm、缺 note、缺 String/Fret 等错误分支，也未见 `repeats`/`endings`、多 voice measure 的直接断言。若改解析字段，建议只补这些真实错误/事实断言，不扩无意义测试。
- 死代码：静态未见未调用函数/未使用 import；`GP7TruthError`、`_empty_runs`、`_measure_empty`、`_initial_tempo` 均被内部使用。

---

## 7. 400–500 边界参考（只读附带）

| 文件 | 官方行数 | 结构与调用 | 判断 | 依据 / 覆盖 |
|---|---:|---|---|---|
| `report/report_sections.py` | 426 | 1 个函数 `_render_sections` 占 L14–426（413 行，96.9%）；唯一调用 `report_markdown.py:174`。按报告模式渲染 staff/skeleton/measure 的余下 Markdown 分节 | **不拆（观察）** | 单一报告输出格式；分节只是输出章节，不是独立变化域。已接近 500，若继续增长优先在同文件拆 per-mode helper，不建议按节建文件。测试只经 `report_mod.render_markdown` 间接覆盖，无直接 import/逐节断言（grep `report_sections` 在 tests 中 0 命中） |
| `measure/measure_eval.py` | 457 | 1 个函数 `evaluate_measure` 占 L35–457（423 行，92.6%）；由 `measure/measure.py:78,95` 导出，`cli_measure.py:95`、`cli.py:287`、测试调用 | **暂不拆（观察）** | 单一 M3/R5 评测入口；子域已外提（measure_metrics/measure_audit/rests/measure_trace），本文件是编排+记录项拼装。风险是 423 行单函数复杂度；若继续增长优先在同文件抽内部 helper（TAB record-only 段/verdict 段），不建议按指标再建文件。`test_measure_metrics.py`、`test_rest_wiring.py` 及若干 measure 集成用例有覆盖 |
| `measure/measure_trace.py` | 441 | 12 个函数；L86–158 `load_trace_files`、L180–407 `summarize_trace_files`、L416–441 `check_stats_for_unit`；L410–413 `load_trace_stats`；函数定义合计 389 行（88.2%） | **不拆；先补回归** | B6 trace 只读聚合（head/rest → by_rule/by_page/预算状态），两个调用方：`measure_eval.py:364`（`load_trace_stats`）与 `report_c6.py:879`（`check_stats_for_unit`）。单一输出统计，拆分无独立边界。**静态检索 `tests/` 无 `measure_trace`/`head_decision_trace`/`rest_decision_trace`/`check_stats_for_unit`/`summarize_trace_files` 引用（全部 0）；预算 declared/partial/not_declared、page 回填、找不到文件返回 None 均无 Python 测试覆盖**——这是比行数更应先处理的缺口 |

---

## 8. 汇总表

| 文件 | 官方行数 | 一句话职责 | 判断 | 动作 / 优先级 |
|---|---:|---|---|---|
| `report/report_c6.py` | 1796 | 单一 C6 契约派生+汇总+唯一 Markdown 视图 | **不应拆（当前）**；不是多个独立报告合写 | 保留；不按章节/指标拆；可选抽 renderer/DEFINITIONS 仅低收益，暂不做 |
| `staff/staff.py` | 1120 | staff truth 符号结构门 + 关系标记评分 + evaluate 编排 | **应拆（高收益）** | 抽 `staff/marks.py`（约 575 行，关系评分）；主文件约 575 行；可选再分 slides/arcs 两小块 |
| `core/signature_meta.py` | 1094 | 谱号/调号/拍号 meta 归一化、运行时比较、expected 校验 | **应拆（先做，低风险）** | 抽 `core/signature_validation.py`（约 330 行，expected 校验）；主文件约 780 行；更新 `core/expected.py` 导入与 `__all__` |
| `cli/cli.py` | 659 | CLI 入口编排 + staff 路由 + 兼容导出面 | **可拆（中收益）** | 抽 `cli/cli_staff.py`（约 220 行，`run_staff_unit`）；`cli.py` 约 455–480 行；同步 `test_staff_measure_route` 打桩目标 |
| `tests/test_signature_metrics.py` | 609 | T03 端到端验收矩阵（compare→gate→report/C6） | **不应拆** | 保留；不把 93 行展示测试另立文件 |
| `truth/gp7_truth.py` | 503 | `.gp` GPIF truth 的单一共享 reader（structure + measure） | **不应拆** | 保留；共享解析/缓存机制，503 仅刚过边界 |
| `report/report_sections.py` | 426 | 单一整套 Markdown 余下分节渲染 | **不拆（观察）** | 接近 500；增长时同文件拆 per-mode helper |
| `measure/measure_eval.py` | 457 | 单一 `evaluate_measure` 评测编排 | **暂不拆（观察）** | 子域已外提；增长时先拆内部 helper |
| `measure/measure_trace.py` | 441 | B6 trace 读取+预算/规则/页聚合 | **不拆；先补回归** | 零 Python 测试覆盖；先补 declared/partial/not_declared、page 回填、找不到返回 None |

## 9. Top 3（按建议实施顺序）

1. **`core/signature_meta.py` → 抽 expected 校验**：边界最清晰（两个调用方、两套测试、校验专有代码集中），改导出面可控，风险低；预计主文件 1094→约 780，新文件约 330。先跑 `test_signature_metrics` + `test_expected_tracks` + `test_report_c6`。
2. **`staff/staff.py` → 抽关系标记评分**：收益最大（1120→约 575+575），直击结构门与关系评分混装；注意保留公开 helper 导入面与 `evaluate` 结果顺序，不把重复 helper 合并混入同一提交。先跑 `test_staff_truth` + `test_staff_slide_pairs` + `test_staff_measure_route`。
3. **`cli/cli.py` → 抽 `run_staff_unit` 到 `cli/cli_staff.py`**：与现有 `cli_skeleton/cli_measure` 结构对齐，659→约 475；成本主要是更新 `test_staff_measure_route` 的 patch 目标，勿同笔清 81 项 `__all__`。先跑 CLI 四个测试文件。

**为什么 Top 3 没有 `report_c6.py`**：它不是多个独立分析报告“合写”，而是一份 C6 契约从派生到渲染的同一机制。若按 50 个函数或 6 个章节拆，新增指标要同步改多个文件，违反“改动集中”；唯一低收益动作是把 86 行 `DEFINITIONS` / 约 300 行渲染搬出去，不能实质降低核心契约复杂度。建议保留，最多作为后续独立展示迭代时的可选拆分。**也不建议**仅凭 503/609 行去拆 `gp7_truth.py`/`test_signature_metrics.py`。

**本次未做**：未运行 pytest、ruff/black，未做 git 操作，未修改任何源码或其它生成物（只写本报告 `build/tmp/long_file_review/python_app.md`）；覆盖结论为静态检索，实施前应先跑全量基线 `$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q` 并核对真实红/绿。
