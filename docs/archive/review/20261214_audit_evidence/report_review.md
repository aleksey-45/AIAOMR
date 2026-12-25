# 三件套独立审稿与事实核查（task-11 / review-audit）

> 审稿对象（只读）：[架构审计](../20261214_architecture_audit.md)（211 行）、[算法与泛化审计](../20261214_algorithm_audit.md)（274 行）、[整理与去过拟合计划](../../plan/20261214_architecture_algorithm_plan.md)（210 行）。
> 对照：本目录 `evidence_ledger.md`、`verification.md`、`metrics.md`、`check_results.md`、`layer_*.md`、`cross_cutting.md`、`README.md`；源码回读；只读复算（Python/列扫描/JSON 核对）；`build/tmp/audit/probes/` 与 `build/tmp/audit/scripts/`。
> 边界：只写本文件；未改三份主文档、业务代码、outline/survey/spec、其它 docs；未跑全量构建/ctest/真实网络/assessment 全链路；未 commit/push。
> 快照：`HEAD = e8d9a1b` + 11 个 WIP 未提交文件；行号为写作时工作区。审阅期间 `plan`（21:08）、`metrics.md`/`evidence_ledger.md`（21:13）有更新，本文按当前内容核对；若再改，请以最终冻结版复核。

## 0. 结论摘要

1. **核心结论总体可信，不是“重写级”推倒。** 跨小节 tie 6→0、staff_gallery bar 26 尾格过滤归因、单 TAB 线 UB、多行/audit 双偏移的“当前 P 未触发”限定、HOLDOUT 的 audit/stitch 最小 truth、退出码 1/2/3/106/109、`--no-review --dump` 仍发 `review.render`、`crop.time_*` 契约违反、S 页 `source_frames` 映射、TAB-only 的“整页泛化报错、混合页才静默”等，均经源码/探针复核成立；详见 §1。
2. **用户三问均已实质回答**：架构/算法改进、优化与降耦合/可读性、去特判/魔数与过拟合泛化；泛化专章（算法报告 §5）明确区分“强相关 vs 等价”，给出“无 GP5 音符级 holdout、仅有 audit/stitch 最小样本外、故为‘风险实质存在、泛化未被证明’”的严谨结论，并附反证、限定与可执行协议，未见把 dev 的 pass 夸成泛化好。
3. **计划覆盖度高、无工期估算、依赖基本自洽**：P0-0..P0-16 覆盖了算法 #1–#16 中 15 项（#10/#11 在 B4），架构主要高影响项均有落点；D1–D7 决策点、G0–G3 阶段门、目录归属清楚。
4. **但当前版本有 5 个阻断级问题（必须改）**：① bar 26 下游拍号事实/编号错误；② 计划/报告多处路径与改动面错误，P0-5/B1/B4/B6 漏掉 notehead evidence 的真实生产者 `symbols/heads.cpp`；③ P0-1 安全加固范围不完整（`--review-root`/Python `_clean` 仍可清理任意目录）；④ 架构 §6 的 P0/P1/P2 与计划阶段标签多处冲突；⑤ 已确认的附点填充率恒真假门（算法 #9）在计划中无任务/验收。另有若干应修正事实/可复现性问题（§3）。
5. **交付判定：存在阻断级问题，不建议当前版本直接冻结交付；按 §2 修正、§3 完成必要同步后可交付。** 阻断项均不推翻主结论，也不否定“先钉行为、再重构、先 holdout 再改判定”的路线。

## 1. 已独立核验通过（抽检，非全部）

| 结论 | 核验依据（本次复核） |
|---|---|
| 跨小节 tie 6→0 与 crop↔bar 映射 | 解析 truth：6 条 tie 在 truth bars 13/53/92/94/98/100；解析输出 GP5：0 条。`night_dancer.out` 在 crops 9/35/72/74/78/80 报 6×`tie_dropped`；按 skeleton `multi_rest_count` 累加复算：crop 9/35/72/74/78/80 → 展开 bar 13/53/92/94/98/100，完全一致。`rhythm.cpp:205,289-303,318-334`、`cross_measure.cpp:241-243,254-268`、`writers/api.cpp:115-116,223-232` 回读成立。 |
| staff_gallery bar 26 归因 | truth 88 小节；当前 `probes/lead/skel_gallery/.../skeleton.json` 为 23 systems / 87 cells。复跑列扫描（staff y862..985、tab y1098..1236）：竖线 run `59-63/1555-1558/3075-3079/3797-3801`，盒宽 1495/1521/722，`722×2=1444<1495`。`git diff -- src/skeleton/measure_split.cpp` 显示“尾格宽×2<中位”块是当前 WIP 新增；12-05 `assessment/review/report.json` 仍为 88 bars/`staff_bars_present=true`。**归因是尾格过滤，不是 `clip_header`**；`clip_header` 仍是独立条件缺陷。 |
| 单 TAB 线空 vector UB | `src/measure/tab/digits/band.cpp:18-28`：`size()==1` 时 `spacings` 为空仍执行 `spacings[0]`；`tab/geometry.cpp:33-35` 只拒 `empty()`；`read_measure.cpp:58-60` 只校验 `strings>0`；`tab_digits.cpp:24` 的 `<2` 闸在其后。静态成立，当前语料未触发。 |
| 多行 `keep=false`、audit 双偏移为条件项 | 源码条件成立（`measure_cell_rows.cpp:319-323`、`staff_symbols.cpp:57-61`、`rests.cpp:125-132`、`audit_frame.cpp:42-55`、`audit_masks.cpp:167-259`）；复算 `build/tmp/audit/probes/verify/{nd_dump,sg_p1_dump,sg_p2_dump}`：81+22+34=**137/137** 对 staff/crop 同宽（`local_box.x=0`），当前 P 未触发。 |
| HOLDOUT/DEV 与 truth | `check_units`/manifest：5 个 GP5 truth（P/kletka、P/night_dancer、P/old_man_and_sea、P/staff_gallery、V/hanabi）全 dev；3 个 holdout manifest `truth:null`，但 `truth/audit_truth.json` sampled cells 实测为 da_shi 26、stay 16、yuai 16，da_shi 另有 `stitch_truth.json`；`harness_report.py:129-157` 确实消费。`harness_common.py:14-18` 清单重叠，`split_of` 优先 holdout（`:39-40`），`harness_cli.py:26` 默认去重。**“无 GP5 音符级 holdout、有最小 audit/stitch 样本外”口径准确**。 |
| audit 拒绝 evidence 计数 | 复算 `nd_dump/measure/rests.json`：`rest_near_note` 412 + `rest_tab_overlap` 26 + `rest_shape_unknown` 133 = **571**；`audit.json` summary：symbol mask 0.3822、explained_coverage 0.9845、unexplained 0.0155。`audit_masks.cpp:254-259` 无差别收 `rests.evidence`/`symbols.evidence`；`audit_metrics.cpp:57-68` 不计 accidentals/dots/slides；`StaffSymbols.slides` 无 mask 分支。 |
| 安全/事件/CLI/坐标/轨迹 | `options.cpp:135` 仅写 help 无校验；`pipeline.cpp:73-77` 直接 `remove_all(review_root/review_group/song)`；Python `_clean` 为 `shutil.rmtree`（`cli_run.py:108-110`）。`transport_stub.cpp:52-54` 空 stub 失败、`recognition/api.cpp:162-183` 在 `class_hint` 早退后校验 provider；退出码 1/2/3/106/109 来源与实测一致；`night_dancer.out` 在 `review=false` 时仍发 `review.render` 且 `review_render_ms=17.748`；writers 读 `crop.time_*`/`box`/`multi_rest_count` 与 skeleton view-only 注释冲突；`scroll_flow.cpp:79-126` 把 `segment_ids` 当 `source_map`；TAB-only 探针 kletka exit 1 且仅泛化错误。 |
| 指标与工具/测试 | 315 文件/43,159 行、1,390 含浮点行、265 个 `constexpr`（均 `k*`，含格式/几何常量，非全是调参）、120 样本引用行（33/65/20）与 `scan_metrics.py` 口径一致；C++ 81 测试文件/324 `TEST_CASE`（purify 86/measure 65/skeleton 56）；公共头 276/76/228/438/743/214 行；8 个临近 500 行 TU 行数一致；Python 测试不含 `conftest.py` 为 24 文件/3,993 行（含则为 25/4,286，建议注明）；`check_layers` 只扫 `src`、白名单正则与 `health` 声明等回读成立；12-05 `report.json` 中 staff_gallery 88 cells、status pass、write.lossy=true。 |
| 计划可执行性基本面 | 未发现工期/人日估算；P0/P1 依赖无循环；D1–D7 给选项/代价/阻塞；P0-2/P0-3/P0-4/P0-6/P0-7/P0-8/P0-9/P0-10/P0-11/P0-12/P0-13/P0-14/P0-15/P0-16 的验收含红测/JSON/字节/命令，多数可执行；`probes/{lead,verify,cli}`、`scripts/{scan_metrics,include_graph}.py`、证据目录真实存在；`build/tmp/audit/` 根仅 `probes/`、`scripts/`。 |

## 2. 阻断级问题（必须改）

### B1. bar 26 下游拍号事实与编号错误（事实级）

- **位置**：算法审计 `:13`、`:94`，以及 `evidence_ledger.md:50`、`:79`、`verification.md:64` 含完整表述；架构审计 `:18`、`:166` 沿用了“bar 27–29 读成 4/4”，需一并明确编号。计划 `:32`、`:181` 的“bar 27–29 继承 6/8”本身是按 truth 编号的，但未写清编号约定，建议同步补。
- **问题**：“bar 27–29 被读成 4/4，直到 bar 48 才再出现 6/8”混合了不同编号，且“bar 48 再出现 6/8”与 truth 冲突：
  - truth（`assessment/P/bass/staff_gallery/truth/staff_gallery.gp5`）拍号变更：1 4/4、**26 6/8、30 3/4**、32 2/2、35 2/4、37 4/4、**48 3/4、49 6/8**、50 4/4、83 12/8、84 5/4、85 4/4。
  - 当前 `skeleton.json`（87 cells）：输出第 26/27/28 格 printed 27/28/29 且 4/4；输出第 29 格为 **3/4**；输出第 47 格 3/4、第 48 格 **6/8**；`meta.time_signatures` 为 (1 4/4),(29 3/4),(31 2/2),(34 2/4),(36 4/4),(47 3/4),(48 6/8),(49 4/4),(82 12/8),(83 5/4),(84 4/4)。
  - 因此：丢的是 truth bar 26 的 6/8；truth bars 27–29 的 6/8 继承丢失（印刷号 27–29/输出第 26–28 格为 4/4）；truth bar 30 的 3/4 落到输出第 29 格；后续拍号整体前移一格；**下一个 6/8 在 truth bar 49（输出第 48 格）**，truth bar 48 是 3/4。按“truth/印刷 bar”读，`bar 48 才出现 6/8` 为假；按“输出格号”读，`bar 27–29 都是 4/4` 为假（输出 29 是 3/4）。
- **依据**：上述 truth 解析与 skeleton JSON/`meta.time_signatures`（本次复核）；`measure_split.cpp:370-383` 与 WIP diff；`printed_chain_broken` 首处 27≠26。
- **改法**：在主报告、台账、复核中统一写“truth/印刷小节号 vs 输出格号/展开小节号”，改为类似：“truth bar 26 的 6/8 丢失；印刷 27–29（输出第 26–28 格）读成 4/4；原 bar 30 的 3/4 提前到输出第 29 格；后续拍号前移一格，下一个 6/8 在 truth bar 49（输出第 48 格）。”计划 P0-3 验收补“bar 26=6/8、bar 27–29 继承、bar 30=3/4、bar 49=6/8 在正确小节；输出无整体前移”；G0 同步。

### B2. 计划/报告的路径与改动面错误，P0-5/B1/B4/B6 会漏改 notehead evidence（可执行性）

- **位置**：计划 `P0-5:34`、`B1:71`、`B4:74`、`B6:76`、`P0-4:33`、`B3:73`、`B5:75`、`P2-6:103`；算法审计 `:85`、`:120`、`:122`、`:138`、`:156`、`:157`、`:265`；`evidence_ledger.md:66`。
- **问题**：
  1. **真实 notehead evidence 生产者是 `src/measure/staff/symbols/heads.cpp`**（`:75` `notehead_top_edge_fragment`、`:114` `notehead_off_staff`、`:155` `notehead_score`、`:180` `notehead_flat_shape`）；`src/measure/staff/head/` 下没有 `symbols/heads.cpp`，也不产生 `StaffSymbols.evidence`。P0-5 改动面却写 `src/measure/staff/{head,rest}/`，B1/B6 的 `head` 试点也只列 `head/` 下文件；B4 更是写 `src/measure/staff/head/{internal.hpp,symbols/heads.cpp}`。按现文执行，P0-5 的“evidence accepted/rejected 语义”不会覆盖 notehead 的拒绝证据；P0-5/B1/B6 的验收也无法证明 notehead 侧修好。
  2. **`notehead_score`（`symbols/heads.cpp:150-156`）是已接受救援符头的证据**，不是拒绝框。算法审计 `:85` 说“含拒绝记录”是准确的，但 P0-5 若做成“过滤所有非 accepted”或“丢弃全部 evidence”，需明确将它标为 accepted；真实修复应逐生产者定义 accepted/rejected，而非简单过滤 `symbols.evidence`。
  3. 其他路径歧义/错误：计划 P0-4 `src/measure/api/tab_digits.cpp`（实际 `src/measure/tab/tab_digits.cpp`）；B5 `src/measure/staff/connector_scan.cpp`（实际 `src/measure/staff/marks/connector_scan.cpp`）；P2-6 `tools/check_units.py`（实际 `tools/assessment/check_units.py`）；B3 `src/measure/staff/{head,flag,connector,slide,accidental,dot}`（实际目录仅 `beam/head/marks/rest/symbols`；对应文件是 `head/scan.cpp`、`symbols/flag_scan.cpp`、`marks/{connector,slide,accidental,dot}_scan.cpp`）；算法审计 `:265` `assessment/expected`（实际为各单元 `assessment/<P|V>/<instrument>/<unit>/expected`，已确认 `assessment/P/bass/kletka/expected` 等存在）；算法/台账中 `symbols/heads.cpp` 应写全 `symbols/heads.cpp`（与 `head/` 目录区分）。
- **依据**：目录列举与 `Select-String evidence` 实测（`head/` 无 evidence 写入；`symbols/heads.cpp` 4 处写入；`rests.cpp` 9 处；`staff_symbols_extra.cpp` 仅合并）；`Get-ChildItem src/measure/staff` 仅 5 个子目录；`assessment` 下 `expected` 仅存在于各单元。
- **改法**：P0-5/B1/B4/B6 改动面与验收统一补 `src/measure/staff/symbols/heads.cpp`；明确 `notehead_score`=accepted、`notehead_*`=rejected；补“拒绝 notehead 不入 mask / 已接受救援符头仍可见”测试。同步修正上述路径；建议在 `tools/` 加一个文档路径存在性小检查（至少对计划表格中的改动面），避免后续再漂移。

### B3. P0-1 安全加固范围不完整：`--review-root`/Python `_clean` 仍可清理任意目录（安全）

- **位置**：架构审计 `:14`、`:163`、`:181`；计划 `P0-1:30`；C++ `src/cli/core/options.cpp:131-135`、`src/cli/pipeline/pipeline.cpp:69-77`；Python `python/aiaomr_assess/cli/cli.py:312-315,345-349`、`python/aiaomr_assess/cli/cli_run.py:108-110`。
- **问题**：架构已指出 `--review-group` 无校验参与 `remove_all`，并指出 Python `_clean(review_root)` 无保护；但计划只写“组名白名单 + 目标必须是 `review_root` 的严格子路径 + Python `_clean` 同样加固”，没有约束 **`review_root` 本身**。C++ `--review-root` 可由用户指向任意目录（只需 group 白名单 + song 命中，仍会删 `review_root/P|<song>` 之外的仓库/系统目录）；Python `review_root_for` 接受任意绝对路径，`_clean(review_root)` 直接 `shutil.rmtree(review_root, ignore_errors=True)`——即使 group 加固，`--review-root assessment/P` 仍会清空语料。计划 P0-1 改动面未含 `cli_run.py`/`review_root_for`，验收未覆盖 `--review-root`，该 P0 安全项不能算闭环。
- **依据**：`review_root_for`（`cli.py:312-315`）与 `_clean`（`cli_run.py:108-110`）回读；`pipeline.cpp:69-77`；P0-1 验收只列 `..`/`../x`/绝对路径/空串等 group 用例。
- **改法**：P0-1 明确 `review_root` 允许范围（如默认 `assessment/review` 或 `build/tmp` 下的生成目录）；自定义根需显式 opt-in 且清理前校验为受控生成目录；或清理根级时改用“只删已知产物子项”而非 rmtree；改动面补 `cli_run.py`/`review_root_for`，验收加 C++/Python 的 `--review-root` 越界/误指用例。架构 §1-4 的表述同步收紧为“group 与 root 双层校验”。

### B4. 架构 §6 的 P0/P1/P2 与计划阶段标签多处冲突（一致性）

- **位置**：架构审计 §6 `:179-201`；计划 §1/§2/§3/§5（`P0-0..16`、`A1..A11`、`B1..B7`、`C1..C6`、`P2-1..8`）。
- **问题（不是同一任务同阶段，而是同项标签相反）**：
  - 架构 P0 #2（`:181`）“`check_layers` 修盲区并接 ctest health、清 format/tidy”→计划 `A7` 在 P1、`P2-4` 在 P2。
  - 架构 P0 #3（`:182`）“删 CLI 前向声明、修 writers CMake、`--stitch-domain` optional、统一 4096/5120、`review.render` 仅 review 路径发”→计划 `A8/A5/A3/A6` 均在 P1；仅 `P0-10` 在 P0。
  - 架构 P1 #6（`:191`）“事件/退出码/静默兜底”→计划 `P0-11`（退出码/事件 lossy）与 `P0-12`（stub/provider/缓存）都在 P0，`A10` 才 P1。
  - 架构 P1 #7（`:192`）“bar 26 金丝雀/规则”→计划 `P0-3` 在 P0。
  - 架构 P2 #1（`:195`）“review 协议类型化/移出 common、单一发布点、json 真只写 JSON”→计划 `A9` 在 P1。
- **依据**：逐项对照上列行号；架构自身在 `:177` 写“任务级拆分/依赖/验收以计划文档为准”，但 `:179-201` 仍用同一套 P0/P1/P2 标签，读者/执行者无法判断哪份是阶段真相。
- **改法**：二选一并全仓统一：① 架构 §6 每项前加计划 ID（`P0-3`/`A7`/…）并改成与计划一致的阶段；② 明确写“架构 §6 的 P0/P1/P2 是依赖分组，不是执行阶段；执行阶段以计划 §1–§5 为准”，并去掉误导性的同名标签。建议①，成本低。另：架构红线“公共头只减不增”（`:100`）与计划 `A8:60`“只增最小统计类型”、`B1:71`“只增 trace/evidence 字段”、`A4:56` 新增 `MeasureInput`、`P0-5:34` 新增 evidence 字段相冲突；请改为“不拆头；新增公共面须评审/有预算，优先收窄或下沉”，或在计划逐项列出例外与决策，避免红线与 B1/A4/A8 直接对撞。

### B5. 已确认的附点填充率恒真假门（算法 #9）在计划中无任务/验收（覆盖缺口）

- **位置**：算法审计 `:88`（#9）；计划 §1 `P0-0..P0-16` 无对应项；B4 `:74` 仅在改动面列出 `src/measure/staff/marks/dot_scan.cpp`，目标①–⑦与验收未提及；计划 §9 `:174-204` 的成功指标也未把“附点真实面积/填充率门”列为验收。
- **问题**：`dot_scan.cpp:70-73` 用 `candidate.box.area() / max(1, width*height)`，而 `Rect::area()` 就是 `width*height`，比值恒 1，填充率门等于不存在；任何尺寸合格的空心环/标点都能进候选。这是算法报告“已确认”的正确性缺陷（§3 #9），但计划按现有改动面执行时只会“顺带碰”`dot_scan.cpp`（B4 ⑤ 是 writers 二次附点重算），没有红测、没有真实墨面积回传、没有验收；计划声称 P0“已确认正确性止血”和“#1–#16 覆盖”不成立。
- **依据**：`src/measure/staff/marks/dot_scan.cpp:58-73`（CC stats 可用面积/实心像素，但当前未用）与算法报告 #9；计划 B4 目标/验收逐项全文。
- **改法**：在 P0 增一项（或明确并入 B1/B4 的独立提交项）：`DotCandidate` 携带真实面积或由 CC 统计/掩膜计算填充率；红测“空心环/标点不成为附点、实心点仍通过”；验收 `aiaomr_measure_tests` + 现有 staff_gallery/kletka 对拍；并同步计划 §9 成功指标。

## 3. 应修正（建议改）

### S1. 三处可复算指标与源码不符

- **getenv 文件数**：算法审计 `:31`、`metrics.md:24`、`evidence_ledger.md:62` 写“9 个生产文件”；`probes/lead/metrics.txt` 的 env-gated 列表与我复算均为 **10 个文件、16 行**（`src/cli/pipeline/parallel_cells.hpp`、`src/measure/staff/beam/{adaptive,band,pair,scan}.cpp`、`src/measure/staff/head/candidate.cpp`、`src/measure/staff/symbols/stems_marks.cpp`、`src/measure/tab/digits/{blocks,candidates}.cpp`、`src/recognition/classify/provider_config.cpp`）。改 10。
- **灰度副本数**：架构 `:123`、`:171`、`:173`、`:197` 写“9 处”，台账 `:75` 写“至少 9 处”，计划 `:189` 写“9/11”；算法 `:230` 写 11。按列出的行号实测为 **5 文件 11 处**（frame_cleanup 3 + music_roi 1 + purify/api 3 + p_flow 2 + ui_barline 2）；改 11（或“5 文件/11 处”），计划删“9/11”。
- **rest 浮点数**：算法 `:121`、`:130` 与台账 `:64` 写“`rest_template_match.cpp` 约 84 个浮点”；按 `scan_metrics.py` 口径该文件为 **51** 个浮点字面量（`metrics.txt` 同）；51+`rest_template.cpp`(15)+`rest_candidates.cpp`(18)=84，疑似把三文件合计记到单文件。改为“rest 三文件合计约 84，其中 rest_template_match.cpp 51”，或只写 51。

### S2. `constexpr` 标签与计划 C4 的“口径不同”残留矛盾

- 算法 `:29` 仍写“`constexpr` **调参常量** 265，全部 k* 命名”；`metrics.md:21` 已改为“265 个，均 k* 命名（含 kPi、kTicksPerQuarter 等结构/格式常量，不全是可调阈值）”，算法报告 §4 自己也对常量分类。建议算法表头改为“`constexpr` k* 声明 265（含格式/几何不变量与调参常量）”，避免把 265 全当调参阈值。
- 计划 `C4:88` 目标仍写“先统一统计口径（算法审计与台账的样本引用/constexpr 定义不同）”，而计划 `§9:176` 已写“口径已统一：以 metrics.md 与 scan_metrics.py 为准”，台账 `:62` 也已按 120/265 写。两处相互矛盾；请将 C4 改为“以 `scan_metrics.py` 冻结 120/265（33/65/20 等为细分口径），不再重建口径”，并删除“定义不同”的表述。

### S3. 证据可复现性：探针脚本/输出仍是迁移前路径，且 kletka 耗时无归档日志

- **位置**：`README.md:29`“可随时重跑/清理”，计划 `:118`“每个探针目录保留命令/稳定输出/sha，供复现”，`verification.md:30` 写新路径命令；实际：
  - `probes/verify/{probe_*.bat,nd_ties.py,colscan.py,summarize_nd2.py,widthcheck.py,sg_offset.py,tiecompare.py,write_probe_check.py,...}` 共 **48 处**引用 `build/tmp/audit/verify/...` 或 `build/tmp/audit/skel_gallery/...`（旧根），如 `probe_nd.bat:3`、`colscan.py:3,8`、`nd_ties.py:2`；当前实际在 `build/tmp/audit/probes/{verify,lead}/...`。`night_dancer.out` 的 `out` 路径也仍是 `build\tmp\audit\verify\...`。按现脚本直接跑会在旧根下重建目录，而不是复现归档位置。
  - `probes/lead/run_kletka/` 只有 `kletka.gp5`，没有 `--json` 输出/`timings` 日志；`2.12 s / staff 0.735 s / measure wall 0.305 s / rests_sum 1.895 s` 只有文档/指标/台账中的引用与 GP5 产物，没有原始事件输出，无法从归档产物独立复算。
- **改法**：更新脚本为相对/参数化路径（或加一份“迁移路径映射 + 可用命令”说明）；`verification.md`/README 与 `.bat` 命令一致化；归档 kletka 事件输出或明确标注“仅会话记录、未归档”；把“可随时重跑”改为“需按当前 probes 路径重跑”。

### S4. TAB-only 探针的样例不一致：文档写 old_man，归档探针是 kletka

- **位置**：架构 `:50`、`:127` 写“old_man/kletka”；`check_results.md:99` 写“old_man page1”；而 `probes/verify/tabonly.out`/`tabonly2.out` 与实际 `probe_tabonly*.bat` 都是 `assessment/P/bass/kletka/images/page_001.png`，probes 下没有 old_man 探针产物；`verification.md:68-69` 也写 kletka。**结论（整页泛化报错、混合页才静默）不受影响**，但“old_man 实测”没有归档依据。改法：主报告/`check_results` 统一写 kletka，或补一份 old_man 探针并保留输出。

### S5. 计划漏掉“失败可观测性”验收（架构 H / cross_cutting P2-8）

- 架构 `:161` 确认：measure 整格失败不写 cell/warning、review 写/复制失败只 stderr 且退出码仍 0；`cross_cutting.md:187` 与 cli 审计 `:55` 有同样证据。计划 P0-11 只覆盖退出码/lossy 字段，A2 只把 cell 编排下沉、A9 只收 review 发布点，均未写“失败 cell/review 错误可见（事件字段、warning、非零退出或明确 `degraded`）”的验收。建议并入 A2（cell API 返回/事件含失败项）与 A9（review 错误进事件/报告），加“整格失败 + review 写失败”用例。

### S6. `AGENTS.md:38`“节奏暂停”的定性可再限定（可选/低）

- 架构 `:166`、计划 `:104` 把 `AGENTS.md:38`“节奏（时值/Beat）暂停，待重新设计”定性为“过时”。AGENTS 同一句也说明 writers 装配已改为任一侧证据写音符；更准确的写法是“‘节奏’作为待重设计的产品域仍暂停，但 writers 已具备基础时值/对齐/tie 实现；文档需明确哪一层暂停”，避免把有实现的部分误读为文档完全过时。

### S7. 目录/文件地图未收录本审稿文件（交付时同步）

- 本次新增 `report_review.md` 后，`README.md:11-22` 文件地图、`README.md:27` 的“工作底稿/证据”说明、计划 `§6.1:116` 的“已归位”列表均未包含它；`README.md:29` 的“可随时重跑”也与 S3 冲突。建议在交付前由 lead 补一行“`report_review.md`：独立审稿与事实核查（阻断/应修正/可选）”；本任务按边界未改 `README`/计划/主文档。

## 4. 可选建议（结构/可读性/重复）

- **长度与长行**：三份主体量（211/274/210 行）可接受，但 `architecture` 约 50 KB、`algorithm` 约 68 KB、`plan` 约 75 KB，单行极长（如 `architecture:127,161,166,207`、`algorithm:155-162`、计划多数表格行），在源码 diff/GitHub 渲染中难读。建议把每条“证据→影响→建议”改为短子项/小表，或把超长验收拆成“验收要点 + 命令/细节”两行。
- **重复**：bar 26（架构 §1/§5-A/§5-I，算法 §0/§3/§5.2，计划 P0-3/§9）、HOLDOUT（两报告各 3–5 次、计划 C1/C2/§9）、`--no-review`（架构 3 次、算法/计划各 1–2 次）、571/137 等重复较高。保留摘要，正文改成“见 §X/算法报告 #N”即可，减少单处改动要同步多处（B1/S1 就是重复放大的例子）。
- **表格可读性**：P0/P1 表格的“目标/验收”单元格过长；可给每条任务加一句“一句话目标”并在下方列验收要点（或把命令/文件清单放脚注）。保留 ID/依赖/验收的可查性。
- **口径/命名**：建议全文统一“truth/印刷小节号”“输出格号”“展开小节号”；统一灰度（`luma_rgb`/`gray_pixels`）、样本引用、`constexpr` 等口径名称；把 `heads.cpp` 一律写 `symbols/heads.cpp`。
- **补充证据脚本**：`if/while` 条件 189（178–190 区间）、纯样本名 33/实测 65/M- 20、灰度 11、getenv 10 等目前没有随附脚本；`scan_metrics.py` 只覆盖一部分。可把 `scan_metrics.py` 扩成“全部指标一次生成”，避免再出现 S1 的复算差异。
- **Python 测试统计**：`architecture:166/209` “Python 24 文件约 3,993 行”不含 `conftest.py`（293 行；含则 25 文件/4,286 行、84 文件/14,304 行总包）。建议加“（不含 conftest）”避免读者误以为 84 文件只 3,993 行。

## 5. 残余风险与未验证

- **未重跑**：全量构建、`ctest`、`run_assessment` 全链路、真实 VLM/网络、pixel-level 视觉确认、性能 A/B。`check_format`/`check_tidy` 沿用 lead 记录；本次只做只读源码/证据/JSON/列扫描复核。
- **kletka 性能数字**：`2.12 s` 等为单次、未归档原始事件日志；不能作为 A/B 基线，只作方向参考。算法报告 §7 与计划已明确“待 A/B”，这是正确边界。
- **WIP 易变**：11 个未提交文件会改变行号/输出（bar 26 回归即 WIP 引入）；审阅期间 `plan`/`metrics`/`ledger` 已有更新。合并/冻结后需复核本报告的路径、行号和结论。
- **条件项频度未测**：窄首格 `clip_header`、多行 `keep=false`、audit 非零 offset、单 TAB 线、S、row partial、TAB-only 混合页等仍以静态/条件为主；当前 P 语料未触发，不得读作“已发生线上故障”。
- **泛化边界**：无 GP5 音符级/端到端 holdout；holdout 只有 audit/stitch 小 truth；`staff_gallery` 是合成页；`S` 无语料；V 仅 1 个 GP5 truth；§5.4 协议未实际执行。本次审稿确认其**表述**严谨，不代表已完成验证。
- **审稿覆盖**：未逐行审阅六份层审计的每条结论；对 recognition 真实 deepseek 路径、Python/tools 全量、模板标定来源未独立检查；只对影响最高优先级与事实一致性的点做了源码/数据复核。相对“独立复核 12 条”，本审稿新增复核了 bar 26 拍号明细、571 个拒绝框、137/137 宽度、audit 指标、HOLDOUT 计数、C++/Python 测试统计、灰度/getenv/rest 指标、路径存在性、Python `_clean`/review-root 等。

**最终判定**：核心审计结论与泛化判断可交付；**但上述 B1–B5 未修前不建议将三份文档冻结/对外交付**。修完阻断项并同步 S1–S4、S7 后，可进入冻结与执行；B-项与 S-项均不改变“先基线/红测、再 P0 正确性、后边界/契约、再算法/泛化、最后性能/门禁”的主线。

## 6. Lead 修订记录（2026-12-14，审稿后）

按本审稿 §2/§3 完成修订；审稿原文保留为过程记录，交付以三份主文档 + `README.md` 的当前版本为准：

- **B1**：三份主文档、台账、`check_results.md`、复核记录统一改为“truth/印刷小节号 vs 输出格号”；写清 truth bar 26=6/8 丢失、印刷 27–29/输出 26–28 格=4/4、truth bar 30 的 3/4 提前到输出第 29 格、后续拍号整体前移一格（6/8 在 truth 49/输出 48；12/8 在 truth 83/输出 82）；计划 P0-3/G0/§9 验收同步。
- **B2**：计划 P0-5/B1/B4/B6 与算法报告/台账统一补 `src/measure/staff/symbols/heads.cpp`，明确 `notehead_score`=accepted、`notehead_*`=rejected；修正 `src/measure/tab/tab_digits.cpp`、`src/measure/staff/marks/connector_scan.cpp`、`tools/assessment/check_units.py`、各单元 `assessment/<P|V>/<instrument>/<unit>/expected` 等路径；旧 plan 误改已还原。
- **B3**：架构报告与计划 P0-1 改为 group+root 双层校验；补 `--review-root` 误指语料/仓库根/系统目录、Python `review_root_for`/`_clean`（`cli.py:312-315,345-349`、`cli_run.py:108-110`）用例与验收；计划改动面覆盖 `options.cpp:131-135`、`pipeline.cpp:69-77`。
- **B4**：架构 §6 重写为计划阶段/ID 映射（P0-0..P0-17；A1–A11/B1–B7/C1–C6；P2-1..P2-8），不再并列一套冲突标签；公共头红线改为“不拆；默认收窄；A4/A8/B1/P0-5 等经评审例外”。
- **B5**：计划新增 **P0-17 附点真实面积门**（`dot_scan.cpp` 用 CC 真实面积；红测空心环/标点不成为附点、实心点通过），同步 G0 范围、§9 成功指标与 P0 顺序。
- **S1/S2**：`getenv` 改 10 文件/16 行；灰度 11 处（5 文件）；rest 浮点改“三文件合计约 84，其中 `rest_template_match.cpp` 51”；算法表头改 `constexpr` k* 声明（含格式/几何不变量与调参常量）；计划 C4/§9 口径统一说明。
- **S3/S4**：`probes/README.md` 给出迁移映射并说明旧脚本路径；`kletka_run/` 归档 `events.jsonl`/`stderr.txt`/`wall_ms.txt`（复测 wall 2.08 s）；“可随时重跑”改为“保留/可清理；复跑按当前 probes 路径调整”；TAB-only 探针样例统一为 kletka（old_man 为 lead 早期未归档探针，注明）。
- **S5/S6/S7**：计划 A2/A9 增加“整格失败/review 写失败可见（结果/事件/非零或 degraded）”验收；`AGENTS.md:38` 改为“节奏域待重设计、writers 已有基础时值/对齐/tie 实现”；`report_review.md` 已加入 README 与计划 §6 列表。


- **Lead 复核更正（printed_chain_broken）**：审稿 B1 把“首处 27≠26”当作丢 bar26 的后果，这一条不成立——pre-WIP 88-cell 快照（`build/tmp/assess_final2/P/staff_gallery/dump/skeleton/skeleton.json`）已有完全相同的 8 条 `printed_chain_broken`、首条同为 27≠26。它们由拍号右侧印刷号弱锚定（`anchor_tol_deg` 过严）/printed=0 引起，与尾格丢失无关。P0-3 验收已改为“88 cells + 6/8 与后续拍号正确”；printed 弱锚定另立 B5 子项。

**残余（不阻断交付）**：部分旧探针脚本仍含迁移前路径（见 `probes/README.md`）；kletka 为单次基线、非 A/B；条件项触发频度未测；`report_review.md` 中 §2/§3 的“目前不建议冻结”是对审稿时版本的判断，已由本节更新。冻结前建议按最终文本再跑一次链接/路径与数字一致性检查。
