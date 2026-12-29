# review / assessment 审计与图片规范（2026-12-29）

状态：只读审计 + 本轮小范围修复。范围：`docs/architecture/assessment.md`、`docs/spec/manual_review_spec.md`、`python/aiaomr_assess/**`、`src/cli/review/**`、`src/common/review/**`；用 `P/bass/old_man_and_sea`、`V/bass/hanabi` 现场生成 review 并对照代码。未改 truth、expected、评分阈值。

图片标注规范见 [review_image_spec.md](../spec/review_image_spec.md)。

## 0.1 同日修复结果（2026-12-29 后续，含 v0.5.2 前收尾）

- **assessment**：0/0 指标改 `N/A`；`pending` 拆 gate `pending` 与 `informational_pending`，退出码只由前者决定；`--formal` 要求 `final_gp` 且 CLI exit 0；`purify` notes 按 `--until`；`_check` 增加 trace 兜底。v0.5.2 再补：`summary`/`gate_summary` 保留 `pass` 总数，新增 `truth_units/truth_pass/dev_smoke_units/dev_smoke_pass`；report 顶部给“口径拆分”，C6 groups 增 `dev_only`；strict 反事实推断列改写 `pass*`/`fail*`，顶部 `inferred=N/M`，不冒充实际 `--strict`；`expected/measure.json` 记真实 `frozen_at`、递增 `expected_version`、`truth_sha256`、`change_reason`，`--freeze-measure` 必须带 `--reason`，新增 metadata-only `--backfill-trace --reason`（16/16 份已回填，11 份 notes 同步），`validate_measure_expected` 校验 hash。
- **review**：V 零系统页预检回退单窗口批处理；JSON `bbox` 裁剪到画布；abstain/failure 写结构化 `reason`；`flag` 空 ink 走 centerline polyline；几何脚本 half-up 舍入；标签占用矩形避让（12 候选）与超长 `...` 截断。v0.5.2 再补（规范 v1.2）：JSON 可选完整几何 `quad/polyline/points/ellipse_axes/angle_deg`，点/置信 4 位小数；`<0.60` 黄色 2 px 虚线框（`kReviewLowConfidenceThreshold`，C4 pipeline_support）；V `seam` 按 `seam_y` 归到覆盖/最近行并夹到行矩形（整批与增量 writer）；purify 画 `system` band/`crop` core/`staff_box` rows，skeleton 画 `system`/`crop`/`staff_box` rows（measure 框后画，crop 1 px 边界被覆盖）；新增 `src/cli/tests/api/review_overlay_test.cpp`。
- **性能**：skeleton 页级灰度改为共享页缓冲（A/B skeleton 耗时 kletka 368.0→332.8 ms、hanabi 216.7→197.5 ms、plan_b 2744.1→2476.9 ms；端到端 wall -2.5%～-3.5%）。v0.5.2 峰值内存优化（`head/scan.cpp` 去粗筛整帧积分图与未用 response/mask；窗口处理前释放页图、逐页 append 后释放系统条帧）：同窗 A/B `--until measure` **plan_b 490.7→371.8 MB（-24.2%）**、**kletka 251.0→203.6 MB（-18.9%）**、hanabi 持平；`--until skeleton` kletka 223.4→203.6 MB、plan_b 持平；wall plan_b 7281.5→7256.5 ms、kletka 984.4→941.9 ms。输出对拍 measure 212/228/733、write 216/232/737 文件全同（仅 timing）。详见 `build/tmp/perf_review/optimization_report.md` 与 `mem_optimization_report.md`（回退 patch `mem_opt.patch`）。
- **验证**：v0.5.2 干净重建后 C++ 8 套件 **491 cases / 115,381 assertions**（common 13/163、purify 65/1,389、recognition 29/360、skeleton 82/91,996、measure 130/15,255、assemble 73/1,251、writers 32/458、cli 67/4,509）；pytest **155 passed / 1 skipped**；health 7/7；`check_units --strict` ready=19/dev-only=15；`make_expected --check` skeleton=16/measure=16/failed=0；C4 registry **493 条**（constexpr 219、comment_evidence 38、derived 114、new_or_changed 4、pipeline_support 63）；`check_calibration_registry --strict-evidence`、`check_px_thresholds --strict`、`check_spec_counts`、`check_format`、`git diff --check` 通过。
- **仍存在边界**：标签无逐 item 层级排序（按 items 顺序占位）；staff 图只画符号（含低置信虚线），不含小节框/签名/TAB/休止/阶段 overlay；skeleton crop 1 px 边界被后画的 measure 框覆盖；purify review 仍不画 UI mask；V 源页行外/多 seam 夹到最近行、不另出诊断页；review/dump 的 peak WS 未测；C3/C4/holdout 未在本轮全量重跑；`expected/manifest.json` 仍是旧 sha（无消费方）。


## 0. 结论摘要

> 以下为审计时（修复前）的发现；已在同日及 v0.5.2 前修复的项见 §0.1，仍存在的边界见 §0.1“仍存在边界”。

- 当前 `assessment` 的 `pass` 只表示“当前 `--until` 模式下已实现的门通过”，不是六层全过；dev-only smoke 也计 pass。
- `pending` 会使退出码为 1，但它既可能是硬门证据缺失，也可能只是 informational 备注；报告可能同时出现“全部硬门通过”和“pending 不算通过”。
- `--formal` 的 pass 是降级后的交付状态，内部 gate fail/pending 仍在 `gate_summary`/`degraded`；无 `.gp` 的 purify-only 单元当前仍可能 pass。
- `strict` 默认是反事实推断，不是实际运行；0/0 指标（无 expected 休止、无多小节误报等）当前给 1.0/pass，应读作“无样本”。
- review 标注确有系统性问题：标签暴露内部枚举/行号、`M#` 与印刷号混淆、无背景且会重叠、同一标签重复绘制、JSON 与 PNG 不一致。本轮修了标签格式/可读性/重复绘制/小节映射等；标签避让、V 零系统页预检、JSON 裁剪/几何字段等仍待处理。

## 1. `assessment` 的“pass”到底是什么

| 字段 | 实际含义 | 读法 |
|---|---|---|
| `status` / `summary.pass` | 当前 `--until` 模式下已实现的门通过；dev-only smoke、缺 expected 退回 purify smoke 的单元也可为 pass | **不是**六层全过；`measure` 模式不跑 skeleton 语义、recognition 行序列、purify 像素、writers roundtrip/audit |
| `pending` | 硬门未接线/证据缺失，或被 `--no-deterministic` 跳过；退出码也为 1 | 不等于 fail，但同样不算通过；informational pending 不应与门 pending 混读 |
| `--formal` 的 `status=pass` | 有 `.gp` 且 CLI exit 0 时，内部 gate fail/pending 被降级；`gate_status`/`degraded[]` 保留原值 | 必须同时看 `gate_summary`/`degraded`；只读顶部 pass/退出码 0 会误判 |
| `strict` | 默认是反事实推断：`lossy=false` 且 `final_gp` 且 `exit=0`；不是实际 `--strict` 运行 | 无 write 的单元不进分母；不是“已验证 strict 通过” |

证据：`UNTIL_CHOICES=("purify","skeleton","measure")` 且默认 `purify`（[cli_units.py:29](../../python/aiaomr_assess/cli/cli_units.py#L29)、[cli_prepare.py:52](../../python/aiaomr_assess/cli/cli_prepare.py#L52)）；pending 也使 `_exit_code` 返回 1（[cli_prepare.py:314-321](../../python/aiaomr_assess/cli/cli_prepare.py#L314-L321)）；formal 降级见 [cli_prepare.py:262-287](../../python/aiaomr_assess/cli/cli_prepare.py#L262-L287)。

### 1.1 现场复现（`P/bass/old_man_and_sea --until measure --no-deterministic`）

报告 `build/tmp/review_audit/assess_review/report.md` 同时出现：

- 顶部“结论：pass=0 pending=1 fail=0 error=0；退出码=1”；pending 原因是 `measure: deterministic: --no-deterministic…`，不是检测失败。
- C6 行：`gate=pending`、`formal=—`、`lossy=yes`、`strict=fail`、`note F1=1.000`、`warn/page=68.00`。其中 `strict=fail` 只是反事实推断（lossy=true），本次没有实际跑 `--strict`。
- 休止表：`expected cells/glyphs 0/0`、`actual glyphs 0`、`rest_glyph_f1=1.0 pass`，旁边警告“没有输出休止可检查”。这是空集给 1.0/pass 的典型：`_prf_multiset` 在 tp+fp 和 tp+fn 都为 0 时 precision/recall 取 1.0（[rests_metrics.py:107-115](../../python/aiaomr_assess/staff/rests_metrics.py#L107-L115)），`exact_value`/`coverage` 也在空集取 1.0（[rests_eval.py:127](../../python/aiaomr_assess/staff/rests_eval.py#L127)、[rests_eval.py:141](../../python/aiaomr_assess/staff/rests_eval.py#L141)）。
- staff 表：`tie_arcs act/exp=1/0 pending`，而 C6 的 `tie retained=N/A`；两个 tie 口径不同，读者容易把 `N/A` 当成“没有 tie 问题”。

报告全文约 23 KB（单单元），定义/口径重复出现在每个报告里，实际差异和 pending 原因靠后；建议把口径移到固定文档，报告只留“结论 + 差异 + 原因”。

### 1.2 报告可读性与文档漂移

| 问题 | 证据 | 建议 |
|---|---|---|
| `--until` 文档写默认 `write`、可选 `recognition/purify/skeleton/measure/write`，实际默认 `purify`、只支持 `purify/skeleton/measure` | 旧文档 `assessment.md:102`；实际 [cli_units.py:29](../../python/aiaomr_assess/cli/cli_units.py#L29)、[cli_prepare.py:52](../../python/aiaomr_assess/cli/cli_prepare.py#L52) | 已在本轮修正文档 |
| 默认 `purify` 报告也贴 measure 备注 | `notes = NOTES_SKELETON if until=="skeleton" else NOTES_MEASURE`（[cli.py:453](../../python/aiaomr_assess/cli/cli.py#L453)） | 按 `until` 选 notes；已记录为 P0 |
| 文档 `note F1 ≥0.90`、`measure-exact ≥0.80`，实际阈值 0.95、没有 measure-exact 门 | `assessment/thresholds.toml`；旧文档 §3.3 | 已修正文档；measure-exact 标“未实现” |
| 退出码文档只写“1 有 fail”，实际 pending 也返回 1 | 旧文档 §3.4；[cli_prepare.py:319](../../python/aiaomr_assess/cli/cli_prepare.py#L319) | 已修正文档 |
| 报告“失败项”无 fail 时写“全部硬门通过”，同时 pending 节写“pending 不算通过” | [report_sections.py:295-315](../../python/aiaomr_assess/report/report_sections.py#L295-L315) | 按 status 条件输出；把 pending 原因提到顶部 |
| `summary.pass` 混入 dev-only smoke / 缺 expected 的 purify smoke，`summary` 没有单列 | [cli_prepare.py:290-321](../../python/aiaomr_assess/cli/cli_prepare.py#L290-L321)；`dev_only` 仅一个计数 | 增加 `layers_evaluated`、`gates_evaluated`、`dev_smoke_pass`；C6 加 dev 分组 |
| `eval_scope`/`notes.md` 从未被 runner 读取；`check_units` 只校验部分声明 | 文档 §1.2；`eval_scope` 全包 0 引用 | 要么执行，要么删除声明；避免“声明了但没评” |

### 1.3 `truth` 与 `expected` 不是一回事

- `truth` 可能是 `.gp` 或 `.json`：12 个 P 单元 `truth.type=json`，7 个 `.gp`；`truth.py` 只读 `.gp`，measure 侧按 manifest 读 `.json`/`.gp`（[measure_truth_load.py:177-217](../../python/aiaomr_assess/measure/measure_truth_load.py#L177-L217)）。文档 §0 仍写“truth 是 .gp”，与数据不符。
- 多个 P 单元同时有 measure truth JSON 与 skeleton 用的空小节 `.gp` stub；两份文件分别加载，没有交叉校验。`expected/measure.json` 从 truth 自动转写，`--freeze-measure` 不要求人工确认；`expected_version`/`frozen_at` 是构造器硬编码值（[measure_truth_build.py:132-133](../../python/aiaomr_assess/measure/measure_truth_build.py#L132-L133)），不是真实重冻记录。
- `truth_conflicts`、staff truth 的 `counts` override、`accidental_bars=[]` 都会改变期望；其中 `counts` 可把 beams 期望对齐到检测值，文件没有 reason/evidence/author；`accidental_bars=[]` 会把临时记号硬门降为 record（[cli_staff.py:69-71](../../python/aiaomr_assess/cli/cli_staff.py#L69-L71)）。
- 12/16 份 skeleton expected 仍 `layout_pending=true`；`system_count/system_cells` 是 gate=false 的 pending，不阻塞 pass。
- 人工 review 是“检测器输出”的展示，不是 truth overlay；没有 reviewer 签核字段，review 目录每次运行覆盖。

## 2. `review` 图片与标注方式的问题

### 2.1 分阶段图实际画什么

| stage | 实际叠加 | 问题 |
|---|---|---|
| `purify` | 只有 `seam` | P 无接缝时 0 个 item（本次 `old_man_and_sea` 实测 0 个）；没有 UI mask/band/core/rows 行线；只能看净化后的页面 |
| `skeleton` | 小节框、签名字形、courtesy 拍号、`seam` | 没有 staff/TAB band、crop、decor、system 行线；小节框原为全蓝（本轮已改红/蓝交替） |
| `staff` | 符头/符干/beam/flag/临时记号/附点/tie/slur/staff 滑音 | 没有小节框/签名字形/TAB/休止；作为“干净看符号”的视图其实最好 |
| `measure` | staff 符号 + 签名字形 + 小节框 + TAB + 休止 + 弃权/失败 + seam | 最全，也最挤；默认 `--until write` 只出这一层 |

旧 `manual_review_spec` 的 purify/skeleton 表（UI mask、band/core、rows、crop、decor、stitched）大多不在 review 图里，而在 dump 证据里。新规范已按实际分阶段写清楚。

### 2.2 标签：不是“多写点信息”的问题，而是语法不统一

| 对象 | 修改前 | 修改后（本轮） | 说明 |
|---|---|---|---|
| 休止 | `r8 @L2`、`r1 @L1 full` | `r8`、`r1`；附点 `r4.` | 不再写 `@L`/`full`；线位/整小节由底图/框表示 |
| 小节 | `M4`（实际是显示格 4，印刷号 25） | `M4 p25`；多小节 `M2 p9 x8` | `M` 是显示格；`p` 是印刷号；`x` 是多小节休止计数 |
| TAB 滑音 | `slide intoFromBelow G:3` | `slide up G:3` / `slide down G:3` | 不再把内部枚举名画到图上 |
| 弃权 | 目标休止只写 `A`；行级 `A row1:...` | `abstain <reason>`、`abstain row1:<reason>` | 原因必须可读；`failure` 也不再只写 `F` |
| 符头/符干/beam/flag/tie/slur/staff 滑音/rest hook/临时记号 | 空 label | 仍为空 | 这些以图形为主；JSON 允许空 label，新规范明确 |

旧规范内部还有矛盾：文字说“tie/slur 用深青 `#00ACC1`”，表格和代码都用黄色 `#FFD400`；`#00ACC1` 代码不存在。新规范以代码/实际为准。

### 2.3 可读性：已修什么、还剩什么

**本轮已修**：

- 标签字号：原 `clamp(short_side*0.00025, 0.35, 0.70)*0.9`，V 短页 2438×620 实测约 9 px；现下限 0.55，约 14 px（[canvas.cpp:50-53](../../src/common/review/canvas.cpp#L50-L53)）。
- 标签底：原为 item 原色文字、无背景；现白字 + 65% 黑底 + 底边 2 px 对象色（[canvas.cpp:127-154](../../src/common/review/canvas.cpp#L127-L154)）。
- 重复绘制：`abstain`/`rest`/`tab_digit` 在分支内画一次、末尾又统一画一次；现几何与标签分两遍，标签只在全部几何之后画一次（[items.cpp:195-203](../../src/common/review/items.cpp#L195-L203)、[review_draw.cpp:23-31](../../src/common/review_draw.cpp#L23-L31)）。
- 标签顺序：所有标签移到全部几何之后，后绘染色/框不再盖住先绘标签。

**仍存在**：

- 没有标签互叠避让/截断。P 的 `A:12` 与 `slide up A:12`、V 的 `G:3` 与 `slide up G:3` 仍可能重叠；`slide up` 与 TAB 标签是最典型的冲突。
- 标签仍可能盖住乐谱（虽然黑底保证可读）；长标签没有截断。
- 低置信没有视觉表达：head/tab 的 confidence 未传入 review，只有部分 rest 带 confidence；没有虚线/角标。
- 颜色复用多：黄色同时用于 tie/slur/滑音/seam，红色同时用于小节框/弃权；必须结合线型/X/标签判断。

### 2.4 图例/页脚：规范写了，产物没有

`draw_legend`/`draw_footer` 有实现，但所有 review 入口都固定 `draw_legend=false` 且 `footer.clear()`（[review_page_build.cpp:264-265](../../src/cli/review/review_page_build.cpp#L264-L265)、[review_page.cpp:256-257](../../src/cli/review/review_page.cpp#L256-L257)）。实际图片没有 legend，也没有 `page=001 layer=...` 页脚；旧规范 §2/§6 却要求固定 legend/footer。

本轮选择：**不在图内画 legend/footer**，改为文件名 + JSON + 规范颜色表；避免图例压乐谱或改变坐标。新规范已明确。

### 2.5 JSON 与 PNG 不一致

- 旧规范 §5 写顶层 `image/page/system/measure/scale`、item `id`、`label` 必填、`variant`/`hook_bboxes`；实际 header 只有 `{schema_version, layer, stage_dir, items}`，item 无 `id`/逐 item `layer`/`variant`/`hook_bboxes`；`label` 大量为空（P 870/1318≈66%，V 872/1228≈71%）。
- 实际 writer 只序列化 `image/kind/bbox/scale/color/label` 和可选 `confidence`/`reason`；`quad/polyline/points/ellipse_axes/angle_deg` 不写，JSON 不能重绘；`reason` 全链路未赋值。
- `bbox` 在 JSON 中未裁剪，PNG 绘制会裁剪；越界 item 的 JSON/PNG 坐标范围不一致（[review_annotations.cpp:115-116](../../src/common/review_annotations.cpp#L115-L116)）。
- 旧规范示例的 `r8 @L2+0.5`、`m0001.png`、`s=2 f=5` 都已废弃；新规范已给实际 v1 schema。

### 2.6 V 与测试的遗留问题

- **V 零系统页预检**：`page_projectable` 对零系统页只要求 `!page.image.empty()`（[pipeline_measure_stages.cpp:48-63](../../src/cli/pipeline/pipeline_measure_stages.cpp#L48-L63)），但增量 `RowRelayoutReviewWriter` 要求每页至少一个 system；有页级 item 却没有行时 `finish` 报错。已有测试专门构造“零系统页 + seam”并注明 CLI 预检要避开，但预检没有避开。建议预检每页至少一个 system，不满足回退单窗口批处理或明确报错。
- **seam 归行**：V 源页多条 seam 都归到该源页第一行并只夹 y（[review_items.cpp:288-299](../../src/cli/review/review_items.cpp#L288-L299)），x/width 不按行矩形裁剪；多条 seam 可能叠在第一行底边，无法判断“接缝是否切音符”。
- **几何回归脚本**：Python `round` 与 C++ `std::lround` 的半值舍入不同；脚本不校验 PNG，只读 dump 图片尺寸；`staff_local_offset` 失败会静默跳过 beam/notehead 校验。建议改 half-up、加 PNG 解码/像素断言、把跳过改为显式失败。

## 3. 本轮实际改动

- 新增 [review_image_spec.md](../spec/review_image_spec.md)：分阶段图内容、坐标、视觉语法、颜色、标签（`r1`/`M4 p25`/`slide up`）、字体/标签底、JSON v1、已知差距。
- `src/cli/review/review_items.cpp`：休止标签 `r<denom>`（附点 `.`）；TAB 滑音短标签 `slide up/down`。
- `src/cli/review/review_page_build.cpp`：小节标签 `M<cell> [p<printed>] [x<N>]`；小节框红/蓝交替；rest/整格/行级 abstain 带原因；failure 标签带 kind。
- `src/common/review/items.cpp`、`src/common/review_draw.cpp`：标签单独 pass、全部几何之后绘制；删除重复标签绘制。
- `src/common/review/canvas.cpp`：标签最小字号下限 0.55；白字 + 65% 黑底 + 2 px 对象色下划线。
- `python/aiaomr_assess/review_inspect.py`、`src/cli/tests/review_relayout_geometry.py`：解析带 `p`/`x` 后缀的 `M` 标签。
- 测试：`review_all_rows_test` 断言 `r8`，并在既有测试中加入 `M2 p9 x8` 标签断言。
- 文档：`manual_review_spec.md` 加拆分 banner、修正休止示例/字体/图例/JSON/分阶段说明；`assessment.md` 修正 `--until`、阈值、退出码，并新增 §3.4.1 报告读法。

## 4. 建议优先级

**P0（先修信任语义/会失败或缺页）**

1. 统一 `pass` 口径：报告显式给 `layers_evaluated`/`gates_evaluated`/`evidence_missing`；dev-only smoke 与 truth 评估分开计数；C6 增加 dev 分组。
2. `pending` 分流：门 pending 与 informational pending 分字段；退出码/报告标题按真实状态输出，不再同时说“全部硬门通过”和“pending 不算通过”。
3. `--formal`：要么强制最终 `.gp`（无 `.gp` 的 pass 不计 formal），要么改文档；`_formalize_result` 对 `gate_status=="pass"` 也校验 `final_gp`。
4. 0/0 指标改 `N/A`/`no_data`，不要 1.0/pass：rest F1/exact/coverage、structure_f1、crop_head_coverage 等。
5. V 零系统页预检；修 `finish`/回退路径。
6. JSON bbox 统一裁剪；abstain/failure 写结构化 `reason`；补 `id` 与几何字段前先明确 v2 契约。

**P1（可读性/可追溯性）**

7. 标签避让/截断；长标签优先缩短（slide 与 tab 标签冲突最明显）；低置信虚线或角标。
8. truth/expected 可追溯：`freeze_measure` 写真实 `frozen_at`/递增 `expected_version`/change reason/truth hash；skeleton stub 与 measure truth 交叉校验；`counts`/`truth_conflicts`/`accidental_bars` 加 reason/evidence/author 并在报告展示。
9. 人工 review 加“已审核/签核”字段（至少 reviewer + 时间 + 结论），review 作为证据归档，不覆盖或保留历史；补 truth/expected overlay 或差异图。
10. purify/skeleton review 补 UI mask/band/crop 等 overlay，或明确接受“只看净化页/小节框”的边界。

**P2（维护）**

11. 报告去重口径、压缩 N/A 段；修 `_check` 的 trace fallback；修 `purify` notes。
12. 几何回归脚本 half-up 舍入、PNG 像素断言、显式失败；`review_inspect` 支持 `.gp` truth 的 bar 映射。
13. 清理 `expected/manifest.json` 遗留、`display_model.evidence` 缺失引用、未使用的 `eval_scope`。

## 5. 验证

- 构建：`aiaomr`、`aiaomr_cli_tests`、`aiaomr_common_tests` 成功。
- 测试：common **7 cases / 73 assertions**；cli **62 cases / 4434 assertions**，全部通过。
- 现场复跑 `P/bass/old_man_and_sea`、`V/bass/hanabi`（`--until measure --review`）：标签示例 `M1 x8`、`M2 p9 x8`、`M4 p25`、`r8`、`slide up A:12`、`slide up G:3`；V 短页字号约 14 px；小节框红/蓝交替。
- 未验证：完整 assessment 全量重跑、`--formal`/`--strict` 实际运行、S 类语料、V 零系统页真实语料、review PNG 像素级回归；这些仍按旧口径或未覆盖。
