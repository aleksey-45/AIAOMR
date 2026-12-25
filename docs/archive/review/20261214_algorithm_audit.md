# 算法与泛化审计：五层识别流水线（2026-12-14）

> 对象：`E:\Workspace\AIAOMR` 当前工作区。快照 `HEAD = e8d9a1b` + 11 个未提交修改文件（`src/measure/staff/beam/{beam_scan.hpp,scan.cpp}`、`rest/rest_candidates.cpp`、`symbols/stems_marks.cpp`、`skeleton/{crop,measure_split}.cpp`、`skeleton/system/lines.cpp`、`writers/score_doc/assemble.cpp` 及 3 个测试）；行号均为当前工作区。
> 输入：[evidence_ledger.md](20261214_audit_evidence/evidence_ledger.md)（lead 已确认事实，优先采信）、六份层/横切审计与 `verification.md`、`metrics.md`（均在 [20261214_audit_evidence/](20261214_audit_evidence/README.md)）、源码回读与只读探针。本报告只写本文件；未改业务代码/outline/survey，未跑全量构建/ctest/真实网络。
> 分级：**已确认**＝源码或实跑/探针可复现；**条件触发**＝路径成立、触发条件/频度待语料实测；**待验证**＝有迹象但证据不足；**已过时**＝旧审计/文档不再成立（不重复报）。架构边界、配置/事件/退出码的完整清单见同批 [架构审计](20261214_architecture_audit.md) 与台账 §1.1/§1.5/§1.6，本文只在影响算法判断处引用；后续计划见 `docs/archive/plan/20261214_architecture_algorithm_plan.md`（若已落盘）。

## 0. 结论摘要

1. **算法主干的形态是"手写几何 + 多级门控/救援"，不是学习模型**：模板 NCC/结构法 → WZNCC/内部墨/几何复核 → 决策；没有训练参数，但调参常量与救援分支密集，实际是在少量样本上人工拟合。
2. **"不清晰"在本仓不是纯风格问题**：它具体表现为样本级补丁（注释直接引用 `yuai M44`、`gallery bar76/bar82`、`da_shi cell40`）、页面比例冒充几何（`0.20*image.height`）、多层隐式救援顺序——这三类都直接提高过拟合风险。
3. **对"不清晰是不是一般过拟合、泛化差"的直接回答**：强相关但不等价。不清晰会放大过拟合风险，但清晰规则也可能过拟合，多证据复杂门控也可能泛化更好；本仓有明确的手工过拟合风险证据，**缺少 GP5 音符级/端到端的样本外 truth**（holdout 仅有小规模 audit/stitch truth），所以严谨结论是"**泛化未被证明、过拟合风险实质存在**"，而不是"已证明泛化差"。
4. **本仓评估无法证明音符级泛化**：GP5 truth 仅 5 个（P 四 + V 一）且全部 `split=dev`；`HOLDOUT_UNITS` 三单元 manifest 为 `truth:null`（无 GP5 准确率门），但**有** `truth/audit_truth.json`（da_shi 26 cells、stay/yuai 各 16）与 da_shi `stitch_truth.json`，harness 正用其评分；`yuai`/`stay_with_me` 虽同时在 `DEV_UNITS`，`split_of` 优先 holdout、`--split dev` 排除、默认去重，当前无污染。S 无语料；V 仅 hanabi 有 GP5 truth；`staff_gallery` 是 GP8 合成页。缺的是音符级/端到端 holdout，不是"没有任何样本外 truth"。
5. **dev 上已出现结构回归（归因已确认）**：当前树 `staff_gallery` 为 23 systems / 87 cells，truth 88；复核以系统 9 的竖线 run `59-63/1555-1558/3075-3079/3797-3801` 得滤波前盒宽≈1495/1521/**722**，`src/skeleton/measure_split.cpp:370-383` 以"尾格宽×2<中位数"丢掉 722 的 bar 26（6/8 换拍后的窄小节；722×2=1444<1495）。后果：**truth bar 26（6/8）丢失；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格）**；`printed_chain_broken` 8 条（首条 27≠26）在 pre-WIP 88-cell 快照中完全相同，属印刷号弱锚定/printed=0 的 pre-existing 问题，与丢格无关；2026-12-05 的 `assessment/review/report.json` 尚为 88 bars/`staff_bars_present=true`，说明回归发生在当前 WIP 且未被重跑门捕获。
6. **"门绿"比字面弱**：`--formal` 把内部 gate 失败降级为 pass（`python/aiaomr_assess/cli/cli_prepare.py:199-227`）；12-05 报告中 staff_gallery `write.lossy=true`（12 小节时值合计不符、tie_dropped、2 空小节等）却 `status=pass`；`evaluate_measure` 只统计 expected 范围内 cell（`python/aiaomr_assess/measure/measure_eval.py:80-88`）；night_dancer（truth 单元）6 条跨小节 tie 全丢（输出 0 条、6×tie_dropped），而 TAB 计数硬门不检查 tie 结构；recognition 的 AI/stub/auto 路径在评估中零覆盖，`class_match` 与强制 `--class` 构成恒真断言（`python/aiaomr_assess/cli/cli_run.py:59-61`、`cli_pages.py:223`）。
7. **已确认/条件性正确性缺陷仍多**（§3）：跨小节 tie 断链（实跑 6→0）、tie 链在休止后仍可连（机制+write 探针）、单 TAB 线空 vector 下标 UB（静态）、多行 `row.image` 门控（条件）、audit 二次偏移（条件）、audit 把 571 个拒绝框当已解释墨迹（实跑计数）、mute X 无门控、邻域滑线贴边闸恒真、附点填充率恒真、附点双规则、writers 读 `crop.time_*`（CLI 当前两源相等）、repeat x2 猜测非 lossy、TAB-only 失败无根因等。
8. **重复实现让"同一规则"在不同路径口径不同**：WZNCC 两份、barline 三份、16×24 字形归一三处、灰度/二值多套、尺度估计两套、坐标重建两处——等价于隐藏特判（§4、§6）。
9. **热路径仍是 rest 模板与 staff 重复扫描**：kletka 全链路 2.12s 中 staff 0.735s、measure wall 0.305s、`measure_rests_sum=1.895s`（逐格和）；已落地 rest 响应图/粗筛/PCH/测试缓存，剩余优先"预处理与线 mask 复用 + rest 响应/粗筛 + 线程嵌套治理"，收益需 A/B 实测（§7）。
10. **路线**：先补失败测试并钉行为（P0 正确性）→ 决策表/profile 单源化、模板核心与几何 helper 合并（P1）→ GP5 truth holdout/扰动/消融/rescue budget（P1）→ 性能与门禁（P2）。不做大爆炸重写，不用调阈值掩盖（§6、§8）。

## 1. 范围、快照、方法与指标

- **范围**：purify/skeleton/measure/writers 的算法（输入→特征→判定→输出/证据）、算法常量与救援路径、评估/泛化方法；recognition 只纳入"评估零覆盖/Unknown 缓存/suffix 不进缓存键"等与泛化判断相关的事实。coordinate/config/事件 schema 的架构问题不在此重复。
- **方法**：回读当前源码关键路径；采信 lead 与 verification 的实跑/探针；用只读脚本复算指标；读取 `skel_gallery/dump/skeleton/skeleton.json`、`tie_after_rest.json`、`assessment/review/report.json`（12-05）与 `cli_recognition_python.md`；未跑全量构建/ctest/真实网络/assessment 端到端。
- **指标（按当前树复算，`build/tmp/audit/scripts/scan_metrics.py` 同口径；定义与分层表见 [metrics.md](20261214_audit_evidence/metrics.md)）**：

| 指标 | 数值 | 说明 |
|---|---:|---|
| 生产算法文件 / 行数 | 315 / 43,159 | 排除 tests 与生成模板；measure 11,969、purify 11,884、skeleton 9,601、writers 2,792、cli 3,781、recognition 1,957、common 1,175 |
| `constexpr` k* 声明（含格式/几何不变量与调参常量） | 265 | 全部以 `k*` 命名；按层 1/2/94/118/4/43/3 |
| 含浮点字面量代码行 | 1,390 | 任意非注释代码行；其中 `if/while` 条件内含浮点 189 行 |
| 样本/小节/任务引用注释 | 120 行 | 纯样本名 33 行、`实测` 65 行、`M-` 20 行（类别有重叠）；`getenv` 调试 16 行/10 个生产文件 |
| GP5 truth / holdout GP5 truth | 5 / 0 | 5 个 GP5 truth 全 dev；3 个 holdout 无 GP5 truth（`truth:null`），但有 `audit_truth.json`（26/16/16 cells）与 da_shi `stitch_truth.json` |
| 实跑 kletka | 2.12 s | staff 0.735s；measure wall 0.305s；`measure_rests_sum=1.895s`；audit 未跑（lead 单次，含 decode/gp5，8 线程） |

- **指标定义（可复现口径）**：`constexpr`=非注释代码行中 `constexpr (double|float|int|std::size_t|int64_t|auto) k*` 声明数（265）；含浮点字面量代码行=非注释代码行中匹配浮点字面量的行数（1,390）；`if/while` 浮点条件=其中 `if (`/`while (` 条件行（189）；样本引用=生产源码中匹配 `gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cell\d+|bar\d+|task-\d+|M-\d+` 的行数（120；其中纯样本名 33、`实测` 65、`M-` 20，类别有重叠）。需求初稿的旧口径数字已按当前源码复算更正；**定性结论不受影响**（大量样本标定、大量隐式数值条件）。
- **已跑/已读证据**：[metrics.md](20261214_audit_evidence/metrics.md)、[check_results.md](20261214_audit_evidence/check_results.md)；探针 `build/tmp/audit/probes/lead/{skel_gallery/dump/skeleton/skeleton.json, tie_after_rest.json, run_kletka/kletka.gp5}`、`build/tmp/audit/probes/verify/`；`assessment/review/report.json`（2026-12-05）；`harness_common.py:14-18`、`harness_common.py:33-40`、`eval_harness.py:15`；`src/**` 关键实现（§3 逐条给出）。
- **已对照独立复核**：[verification.md](20261214_audit_evidence/verification.md)（task-7）落盘后已修订：跨小节 tie 实跑（night_dancer 6→0）、staff_gallery 归因（尾格过滤，非 clip_header）、holdout 有 audit/stitch 最小 truth、空拍不清仅对 validate 成立、audit 双偏移/多行 keep=false 为条件触发、TAB-only 措辞限定。
- **局限**：未重跑当前 WIP 的 assessment/truth 门；`bar 26` 归因用复核的竖线 run 坐标而非裁片目视；性能为单次；触发频度（窄首格 erase、row partial、单 TAB 线、S）未统计；模板数据/参数标定来源未逐行审；未做扰动/LOO/消融（§5 给出方法而非结果）。

## 2. 算法地图（输入 → 特征 → 判定 → 输出/证据）

### 2.1 purify：拼接、系统行、尺度

- **P**：`orient` → `measure_page_geometry`（5 个阈值 × 全图/半图重试，找连续等距 5 线组，取中位线距）→ 线距夹到 `[min,max]` 并受物理边长约束后缩放（`src/purify/p_flow.cpp:172-238`）→ 可选去噪 → 可选 deskew（搜索固定 `kSkewSearchDeg=15`，不读 `max_deskew_deg`，`p_flow.cpp:238-262`）→ `finalize_page`（内容框、裁白边、系统 restack）。
- **V**：`prepare_frames`/UI mask → `stitch_plan` → `system_stitch`（系统带检测 + 有序合并/dedupe）或 row 模式（逐帧行检测、partial 合并、Hungarian 配对、coverage）；整帧回退/S 走 `stitch_sequence`，`match_vertical(refine=true)` 在全分辨率全宽上对约 49 个候选行做 NCC（`src/purify/stitch/match.cpp:109-139`）。
- **S**：UI mask → scroll content rect → 均分重叠窗口切段 → `order_and_dedupe(reorder=false)` → `stitch_sequence`；`source_frames` 映射错（§3）。S 无评估语料/单测。
- **尺度**：`estimate_staff_spacing_px`（Otsu + 最长 run + gap 直方图）与 P 的 `measure_page_geometry`（5 阈值 + 5 线组）是两套独立估计器（`src/purify/api.cpp:280-408` vs `p_flow.cpp:34-141`）；V/S 下采样分支默认参数下不可达（`best_gap>30` 直接返 0，`api.cpp:404`）。
- **输出**：`PurifiedPage.image/mask/systems/system_origins`；系统 `deg` 为五线间距 px（TAB-only 由弦距/1.5 换算并置 `deg_estimated`）。复杂度：P 每页多次全页扫描（约 2×5 阈值 + 若干降采样）；V/S 的 NCC 为 O(候选数×W×H)。

### 2.2 skeleton：切分、header、marks、printed、meta

- 每页 `to_gray → flatten_illumination → adaptive_cut`（`src/skeleton/system/preprocess.cpp`）；systems 优先消费 purify `ScoreSystem`，为空才回退旧 `find_systems`（`src/skeleton/api/page.cpp:114-158`、`build.cpp:38-50`）。
- 每系统：`find_measure_boxes`（列投影找竖线 run → 聚类 dividers；staff 带 coverage 0.90 / TAB 带 0.75；反复圆点归并；最小宽度过滤；末格宽度启发式；`src/skeleton/measure_split.cpp:191-385`）→ `detect_system_header`（角色法 + fallback，谱号/调号/拍号混在约 315 行内；`src/skeleton/meta/meta.cpp:39-353`）→ `detect_structure_marks`（barline/repeat/ending/navigation）→ `detect_printed_chain`（16×24 数字模板 + 链校验 + 多小节休止计数）→ `detect_time_signature_events` → `cut_system_header`（安全空白列裁切、窄首格 erase）→ `detect_measure_signature_glyphs` → `build_measure_cell`。
- **判定特征**：列覆盖/竖线连通性/反复圆点行位；header 以字形高度、角色区与右缘切线；printed 用归一化字形 cosine + 链差；meta 输出 `ScoreMeta`（调号/拍号/反复/结尾/印刷号/多小节休止）与 `MeasureCrop`。
- **复杂度**：O(系统×带内扫描 + header 连通域)；header 每 staff 行先跑 fallback 连通域、结束符/文字带连通域有重复（skeleton.md §5）。
- **已知漂移**：`Clef::kTreble` 无生产者；`key_major` 恒 true（`meta.cpp:318`）；注释称 V 放宽 12% 但无 0.88 分支（`meta.cpp:76-77`）；`crop_scaled` 未缩放（`measure_cell.cpp:295-298`）。

### 2.3 measure：head / rest / TAB / dots / slides / beams / flags / connectors / audit

- **staff**：`prepare_staff_ink`（Otsu + hysteresis + 擦线 + 环豁免 + 临时记号预检）→ 符头模板扫描（半分辨率粗筛 + raw NCC；`src/measure/staff/head/scan.cpp:90-120`）→ 验证/救援（raw NCC 硬门、WZNCC、内部墨、离谱线、空心几何、外圈白环、相对门；`head/internal.hpp:20-70`、`head/candidate.cpp:15-81`、`head/verify.cpp:83-142`）→ refine（线/间吸附、去重、顶缘梁残片过滤）→ stems → beams（自适应/带合并/悬空补干）→ flags（湾几何）→ accidentals（复用休止模板）→ dots → slides → connectors（tie/slur 弧）；多行 `merge_staff_rows`。
- **rest**：`find_components`（带内 Otsu、线行清零、碎片合并；`rest_candidates.cpp`）→ 结构法（全/二分；`rests.cpp`）→ 模板法（四/八/十六/三十二，响应图 + `rest_weighted_zncc`；`rest_template_match.cpp:88-151`）→ `merge_template_rests` → `full_bar` 居中 → `detect_rest_dots`。
- **TAB**：`check_line_geometry`（空/有限/单调/越界/弦数；`src/measure/tab/geometry.cpp:30-57`）→ `tab_spacing` → `build_tab_band`（`(min+max)/2` 二值化 + 连通域；`tab/digits/band.cpp:31-69`）→ 候选/并块（去括号、竖排拒、X 单块；`blocks.cpp`）→ 16×24 归一 + cosine 分类（0–9 + X 与 5/6 负向签名；`tab_glyphs.hpp`）→ 列分组（`tab_columns.cpp`）→ Hough 滑线 + 邻域扩展绑定（`api/tab_slide_binding.cpp`）→ evidence。
- **audit**：`resolve_crop_frame` → 4 通道 mask（hard/soft/symbol/header）→ residual/coverage/summary；仅在 dump/review 时运行（`src/measure/audit/`）。
- **复杂度**：staff 单格多次全图线扫描（head/flag/connector/slide/accidental/dot 各调 `pure_staff_line_mask`/`glyph_ink_without_staff_lines`）；rest 模板响应图 O(模板×W×H)（已粗筛）；connector 对每个头对在 ROI 重跑连通域，最坏 O(H²) 次；TAB/audit/rest 各自做灰度/二值（见 §4）。

### 2.4 writers：事件、DP 对齐、时值、tie、lossy、encode

- `assemble_layout`（`src/writers/score_doc/assemble.cpp:86-400`）：header 校验（弦数/调弦/tempo）→ 显示格 index 严格递增校验与去重 → `build_rhythm` → 小节线/反复/结尾/导航映射 → 多小节展开、拍号/调号/反复/结尾与 beats 复制 → 未匹配/缺拍号 lossy。
- `collect_events`（`rhythm_events.cpp:148-262`）：符干→符头→时值（空心/实心、符干、梁层、符尾钩）；附点用 `confirmed_dot_count` 重算；`tie_in` 由 connector 的 `to_head` 命中整拍；无符干符头单列（空心=全、实心=未知）；rest 事件（整小节休止用 `crop.time_*`）；按 x 排序。
- `align_columns`（`rhythm_align.cpp:12-76`）：非休止事件 × TAB 列保序 1-1 单调 DP，`score=命中数*1000 - round(1000*dx/tolerance)`，容差 `0.75*deg`；回溯得到每列归属；未匹配列即孤儿列。
- `build_cell_rhythm`（`rhythm.cpp:140-421`）：顺序累加 tick；rest 分支不更新 `previous_notes`，但空拍在 `:355 previous_notes=beat.notes` 被清空；孤儿列按 x 插入、无条件按四分（落在休止容差内则丢弃）；tie 按同弦同品延续；staff 音高兜底（谱号+调号+临时记号→MIDI→弦/品）；时值未知按四分并记 `duration_defaulted`。
- `validate`（`writers/api.cpp:71-277`）：tie 依赖跨小节保留的 `last_fret`；时值合计/空拍/空小节；`strict` 的装配 lossy 由 CLI 合并拦截（`write_stage.cpp:34-58`）。`encode.cpp` 单点编码 GP5。

## 3. 已确认的算法正确性缺陷

### 3.1 确认项（源码/探针可复现）

| # | 状态 | 证据 | 影响 | 修复方向 |
|---|---|---|---|---|
| 1 | **已确认（机制+write 探针）/ 运行时条件** | 休止分支 `continue` 前不更新/清空 `previous_notes`（`rhythm.cpp:289-294`）；dead 入链（`:28-36,244,355`）；`validate` 的 `last_fret` 在 rest 不清、对 dead 更新（`api.cpp:168-195,230-232`）。write 探针 `tie_after_rest`（normal-rest-tie）与 `dead_tie`（normal-dead-tie）均写出且 `lossy=false`；`empty_tie` 仅 `incomplete_beat`。**空拍**在 assembler `rhythm.cpp:355` 会清空 `previous_notes`，"空拍不清"只对 `validate` 成立（`api.cpp:184-195`，empty_tie 放行）。现有 truth 无休止后 tie/dead 样本 | 休止后 `(n)` 可接休止前同弦音、写成 `kTie`；dead 可成为 tie 前音；当前曲目未出现该模式 | tie 状态按弦保存 `{fret, beat_kind}`；rest 清空、dead 不作前驱；`validate` 对 rest/kEmpty 清空且 dead 不写 `last_fret`；补休止后/dead 前 tie 测试 |
| 2 | **已确认（实跑）** | `previous_notes` 每格开头清空（`rhythm.cpp:205`）；首拍 `tie_in` 为空 → TAB 支路 `previous=-1` → `tie_dropped`（`:296-303,318-334`），无 TAB 列时甚至写成普通音且不记 `tie_dropped`（`:303-308`）；`complete_cross_measure_connectors` 把弧挂右格 `tie_in`（`cross_measure.cpp:241-243,254-268`）。**night_dancer 实跑**：truth 6 条跨小节 tie（bar 13/53/92/94/98/100 beat0）→ 输出 0 条；`write.done` 恰在 crop 9/35/72/74/78/80 报 6×`tie_dropped`，crop↔展开小节映射完全一致；`validate` 允许跨小节 tie（`api.cpp:115-116,223-229`） | 跨小节 tie 永远进不了 GP5；night_dancer truth 单元已实测 100% 丢失；TAB 计数硬门（346/346）不会拦住 | tie 链提升为跨格状态（按弦上次音 + 来源格）；`build_cell_rhythm` 接收/回写；或显式判定不支持并记 lossy；补 night_dancer 跨小节 tie 回归与 oracle 对比 |
| 3 | **已确认（静态 UB；当前语料未触发）** | `check_line_geometry` 只拒 `tab_lines.empty()`（`tab/geometry.cpp:33-35`）；`tab_spacing` 对 size=1 构造空 `spacings` 后执行 `spacings[0]`（`tab/digits/band.cpp:20-27`）；`size<2` 闸在其后（`tab_digits.cpp:24-27`） | 1 条 TAB 线的 crop 触发空 vector 下标 UB；触发需 `crop.tab_lines.size()==1`，当前 4/5 弦语料未见 | `tab_spacing`/geometry 对 `size<2` 返回 Error/Abstain；补 1 线 API 测试 |
| 4 | **条件触发** | 多行合并要求 `!row.image.empty()`（`symbols/staff_symbols.cpp:57-61`、`symbols/merge.cpp:14-17`、`rest/rests.cpp:125-132`）；CLI 默认 `keep_crop_sub_images=false`（`cli/pipeline/pipeline_stages.cpp:316-317`）；`fill_multi_row_crops` 仅在 keep=true 时填 `row.image`（`skeleton/api/measure_cell_rows.cpp:319-323`）；注释所称 `local_box` 现裁 fallback 不可达。触发需"非 legacy 多行系统（rows 非恰好 staff+tab）且 keep=false"；当前 P dump 全为 legacy staff+tab、`measure.rows` 为空，未触发；V 多行未验证 | 多行系统普通 `run` 与 `--dump/--review` 结果不同：staff 只取首行、rests 退化为"整格图+首行线位"（不是严格"只读首行"）；writers 却按已合并算页面 x | 门槛改为 `row.image` 非空 **或** `!row.local_box.empty()` 并按需现裁；或固定 keep=true 并清理分支；补"多行+keep=false"用例 |
| 5 | **条件触发（代码真实；当前 P 语料未触发）** | audit 把 `staff_local_box.x/y` 当统一符号偏移（`audit/audit_frame.cpp:42-55`），并在 `build_symbol_shape` 加给 symbols/rests/rests.evidence/symbols.evidence（`audit/audit_masks.cpp:167-259`）；但 rests 与多行合并符号已在 `crop.image` 帧（`rests.cpp:110,231-232`、`merge.cpp:40-98`）。复核实测 **137/137** 个已观测 cell 的 staff/crop 同宽 ⇒ `staff_local_box.x=0`（legacy 路径 y 恒 0）；仅多行或"整格切线失败→逐行切线"时触发；CLI review 已显式规避（`cli/review/review_page_build.cpp:31-36`） | 当前 P 输出未偏移；一旦多行/逐行切线，rest/evidence 平移两次、audit 指标与 review 不一致 | audit 统一在 `crop.image` 帧重算；结果显式携带坐标帧；补非零 offset + 多行 fixture |
| 6 | **已确认（实跑计数）** | `build_symbol_shape` 把所有 `symbols.evidence`/`rests.evidence`（含 `notehead_top_edge_fragment`、`rest_near_note`、`rest_tab_overlap`、`multi_rest_bar` 等拒绝记录）填进 symbol mask（`audit_masks.cpp:254-259`，证据来源 `symbols/heads.cpp`（`notehead_top_edge_fragment`/`notehead_off_staff`/`notehead_flat_shape`=拒绝；`notehead_score`=已接受救援证据）、`rests.cpp:240-268,289-310`）；未 mask `StaffSymbols.slides`（`measure/api.hpp:300`，无对应循环）与加线；`detected_symbol_count` 不计 accidentals/dots/slides（`audit_metrics.cpp:57-68`）。night_dancer 实测 `rests.evidence`=412+26+133=**571** 个拒绝框全进 symbol mask（symbol 均占 0.3822、explained_coverage 0.9845） | 被拒候选当"已解释墨迹"**压低** residual（漏报）；滑线/加线**抬高** residual（误报）；两向偏差使指标跨版本难比 | evidence 增 accepted/rejected 语义（或仅接受项入 mask）；补 slides/ledger mask；计数与 mask 同源；先跑现有 audit fixture 比对 `uncovered_ink_ratio` 再改 |
| 7 | **已确认** | `blocks.cpp:91-94` 对所有候选传 `allow_mute=true`；`tab_glyphs.hpp:42-45` 明确"只有 X 候选带才允许判 mute"；`x_like` 只用于并块/丢噪（`candidates.cpp:60-62,152`、`blocks.cpp:74-76`），分类时未用；无 mute/X 单测 | X 模板可能在 0–9 上抢分（数字被判 `mute`）或反向；静默错音 | 传 `candidate->x_like`/块级 `has_x_like`；补"X 块为 mute / 数字不被 X 抢"API 测试 |
| 8 | **已确认** | `tab_slide_binding.cpp:44-49`：`inside_cell` 失败后贴边判据为 `box.x <= 2` 或 `box.x+width >= image.width-2`；邻域条斜线映射回本格后 `box.x` 为负 → 左条件恒真（右邻域对称）；`filter_segment` 允许水平间隙 ≤1.2×spacing（`tab_slides.cpp:110-147`） | 邻格内部滑线可被本格首/尾数字认领（正是注释要防的 bar20 类误绑） | 贴边判据改为"映射框与边界带相交"（左：`x<=2 && x+w>=-2`，右对称）；补"完全在 margin 且离边界>2px 不绑定"单测 |
| 9 | **已确认** | `dot_scan.cpp:70-73` 用 `candidate.box.area()/max(1,width*height)`，而 `Rect::area()` 即 `width*height` → 恒 1；`DotCandidate` 无真实墨面积（`dot_scan.hpp:15-20`） | "填充率"闸等于没写，任何尺寸内的空心小环/标点都能进候选，后续关联门承受全部压力 | 从 `connectedComponentsWithStats` 回传面积/mask 计算真实填充率；补"空心环不是附点"单测 |
| 10 | **已确认** | measure 已产 `NoteHead.dotted/dot_count`、`DotMark`（`dot_scan.cpp:94-143`）；writers 又用 `confirmed_dot_count`（0.25、0.7deg、0.8deg）重算（`rhythm_events.cpp:109-132,185-189,223-228`）；无符干双附点看 `head.dot_count`、单附点看重算 | 两套几何/阈值分叉时附点静默丢失/误判，只表现为时值错、不产生 `duration_defaulted` | 删 writers 重算，measure 关联结果作单源；双附点走显式 lossy/原因；补 gallery staff 对拍 |
| 11 | **已确认（契约违反；当前 CLI 两源相等）** | writers 读 `crop.time_beats/time_beat_type`（`rhythm_events.cpp:140-142,243`），而 skeleton 把 `time_*` 标为 dump/review 视图（`skeleton/api.hpp:183-188,215-218`）；assemble 实际优先 `MeasureData.time_*`、再 `meta.time_signatures`（`assemble.cpp:293-308`）；未知时回退硬编码 3840（`rhythm.cpp:143-148`）。CLI 把 `crop.time_*` 原样传入 `MeasureContext`（`measure_cells.cpp:34-35`），故生产链两源相等；分歧只在非 CLI/注入调用或未来拆分字段 | 当前 CLI 不会按错拍长算；但契约允许的输入（crop≠data 或 crop=0 而 meta 有拍号）会使整小节休止/多小节休止/对齐诊断走错，事后才报 gap/overflow；view-only 清单还混入了 writers 合法需要的 `box`/`multi_rest_count` | 在 assemble 解析"有效拍号"后显式传入 rhythm；从 view-only 清单中拆出 `box`/`multi_rest_count`/`time_*` 的真实契约；补 crop=0、crop≠data、5/4/7/8 全休止测试 |
| 12 | **已确认（实跑）** | 反复结束次数不可读时写 `repeat_close=2` 仅 warning（`assemble.cpp:339-346`）；kletka 实跑 warning "反复结束次数不可读，按 x2 写出（2 处）"，`write.done lossy=false`、`run.finished.lossy_reasons=0` | 猜测的反复次数不会被 `--strict` 拦截，与"不猜"契约冲突 | 计 lossy（新 code）或明确 policy 并在 spec/outline 落盘；补测试与 strict 行为断言 |
| 13 | **已确认（机制；当前语料未触发）** | `find_measure_boxes` 对 `system.staff_lines.empty()` 直接返回空（`measure_split.cpp:196-197`）；`system_plan.cpp:75` 先入 meta、`:96-98` 直接 return 无 warning；TAB-only 页 purify 契约允许（`docs/spec/purify_system_contract_spec.md`）。探针：purify 输出 7 个 `rows=[tab:5]` 系统；`--until skeleton` exit 1，仅报泛化 `E_SKELETON_FAILED: no measure crop produced` | 整页 TAB-only 是**泛化报错且无根因 warning**（不是静默成功）；混合页中的 TAB-only 系统才是真正静默跳过；当前语料无 TAB-only 系统 | 允许以 TAB 带切分（后半段已有 tab run 逻辑），或入口显式 `Abstain/warning`；补 TAB-only API 测试 |
| 14 | **条件触发（机制确认；当前语料未见触发）** | 顺序：marks/printed/拍号事件在 `cut_system_header` 之前算（`system_plan.cpp:100-126`），`clip_header` 在 `first.width*5 < boxes[1].width` 时 `boxes.erase(begin)`（`crop.cpp:305-323`）；之后 `fill_measure_meta` 用新 index 取旧 `printed`（`measure_cell.cpp:316-330`）、`map_system_marks` 按旧 hits（`system_plan.cpp:173`、`marks.cpp:17-22`）、拍号事件用旧 box 序号（`timesig_events.cpp:254,262`） | 触发时印刷号整体错位、尾部 barline/repeat 静默丢弃或错位、拍号事件落错格；staff_gallery/kletka 未见触发（首格 printed 均>0、`staff_local_box.x=0`）；**不是 87 vs 88 的原因** | 先切 header 再做 marks/printed/事件，或 `clip_header` 不 erase 而保留稳定 ID；补窄首格触发用例 |
| 15 | **已确认（归因：尾格过滤；非 clip_header）** | truth 88 小节；当前 `skel_gallery/dump/skeleton/skeleton.json` 为 23 systems/87 cells；系统 9 实际有 bar 24/25/26，竖线 run `59-63/1555-1558/3075-3079/3797-3801`，滤波前盒宽≈1495/1521/**722**；`measure_split.cpp:370-383` 以"尾格宽×2<中位数"丢掉 722 的 bar 26（722×2=1444<1495），之后 `clip_header` 把首格左缘 61→174，得 bar24 `[174..1536]` 与 JSON 一致。`printed_chain_broken` 8 条为 pre-existing（pre-WIP 88-cell 同 8 条，首条 27≠26）；truth bar 26（6/8）丢失；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格）。12-05 report 尚为 88 bars/`staff_bars_present=true` | 缺一个小节 + 拍号整体前移一格 → 后续印刷号/展开/时值错位、输出小节数与 truth 不符；现有 TAB/符号门未捕获；**已知 dev truth 上的假阳性** | 删/替换"尾格宽<中位数/2"（改页面边框空白列/内容边界证据）；补"窄尾小节（6/8/结束小节）"金丝雀；补结构门（measure 数/printed 链/末格覆盖）并重跑 assessment |
| 16 | **已确认（静态；S 无语料）** | `scroll_flow.cpp:79-126` 把 `segment_ids`（0..k-1 段号）当 `source_map` 传给 `append_stitched_pages`，`page_finalize.cpp:437-464` 映射后 `source_frames/source_id` 是段号而非输入帧号；`dropped_frames += ordered.dropped_frames` 把段去重当丢帧 | S 页 provenance 失真；单图多页时 `source_id` 回退 `segment_001…`；评估/审计无法按页追源 | `segment_ids` 改为输入帧号映射并区分段去重与丢帧；补 S 最小 fixture/单测 |

### 3.2 其它条件/待验证算法项（不单独占表）

- **split 与 marks 两套 barline/反复圆点**：切分用 `staff_bar_coverage=0.90`/`tab_bar_coverage=0.75`（`measure_split.cpp:234-238,284-285`），marks 只用 staff 带 0.85（`system/marks/barlines.cpp:223-226`）；反复圆点两套实现（`measure_split.cpp:15,83-149` vs `barlines.cpp:19,95-149`）。TAB 带可见而 staff 带不可见的边界会"切出格却没有 BarlineMark"（或反之）。**条件触发**：需窄 TAB/坏线样本；修复应共享一份 barline 证据。
- **purify 页高**：cut-plan 用所有 gap 中位数（`pages.cpp:117-130`），渲染用逐带 gap（`band.cpp:112-128,232-244`）且 cut-plan 路径 `allow_page_break=false`（`pages.cpp:83`）；某些带 gap 大于中位数时可能超过 `max_stitch_height`，缺混合线距/带高回归。**条件触发**。
- **row 模式 partial 合并**：帧顶 partial 允许 0–3 根五线（`system_rows.cpp:80-83`），但合并要求 `upper >= 4` 且 `target=min(size,5-lower)`（`row_geometry.cpp:218-224,235`）；lower 有 2–3 根线时 target≤3 恒拒，常见残行无法合并。**条件触发**（V row 无语料）。
- **header/marks 语义缺口**：`key_major` 恒 true（`meta.cpp:318`）、`Clef::kTreble` 无生产者、V 放宽 12% 只在注释（`meta.cpp:76-77`）；若后续 V/高音谱依赖这些，属行为缺口。**待验证/待实现**。
- **repeat 归并启发式**：第二簇（index==1、≥3 簇、簇内≥2 run 且有右侧反复点）直接跳过（`measure_split.cpp:345-349`）；系统首真小节若以 `|:` 结尾可能被并入前一格。**条件触发**（无针对性测试）。
- **beam 合并只试首个目标**：`merge_bands` 对每个带只尝试第一个可合并目标即 `break`（`beam/band.cpp:280-301`）；若首个候选 `build_band` 失败不再尝试后续，`adaptive` 拒因计数也会被重试污染。**条件触发**：需 3+ 段梁/失败回退样本；修复为按 x 排序只与相邻带尝试、失败继续。

### 3.3 已过时/不要重复报（算法相关）

- 旧"按文件名/帧数猜 stitch_domain"已由显式 `--stitch-domain` 取代；`decode/purify/skeleton` 当前按页串行，属剩余优化空间（§7）而非正确性缺陷。P 的尺度已不依赖 recognition 估计（`p_flow.cpp:176`）。
- 四/八分休止的形态学钩族已删除，四/八/十六/三十二改由模板产出（`rests.cpp`、`rest_template.cpp`）；64 分仍未做（`kSixtyFourth` 只有枚举/配置键，无生产者），AGENTS"64 分待做"准确。
- `ReadOptions.enable_ai_review` 已从代码删除；outline §1.5 仍写它，属文档过时，不构成算法缺陷。
- `audit` 的 `candidates`/`by_label`/`suppressed_by` 恒空与 `min_candidate_area_deg2`/`max_candidates` 是 task-80 主动移除后的兼容壳（`measure/api.hpp:362-373`、`audit_dump.cpp:56-75,167-194`）；属 deprecated 清理项，不是"漏实现"。
- `staff_dump` schema 注释写 4、实现为 5（`measure/api.hpp:723` vs `staff_dump.cpp:212`）是文档漂移；`measure_spec.md` 关于 mute/跨小节 tie/附点休止"未接入"的表述已过时（以代码为准）。
- 旧审计提到的 `src/writers/evidence/dump.cpp` 路径已不存在（现为 `src/writers/dump.cpp`）；`docs/archive/review/20261205speed_audit.md` 的性能结论基于旧快照，需重测后再引用。

## 4. 魔数、特判与"盘根错节"地图

先给判据，再按模块列代表项。**可合理化为通用规则的判据**（建议写入评审清单）：

1. **格式/几何不变量**：单位/画布/结构由格式或图像物理决定（5 线、TAB 弦数、16×24 字形画布、σ≈0.8、960 ticks/四分、repeat 圆点行位 {1.5,2.5}）。保留、命名、集中声明；可用 `constexpr`。
2. **可由版面几何推导的量**：应写 `deg`/线距/内容框/裁片边界/空白列，而不是页面宽高比例。例：整小节休止居中已由 M-74 改为内容框（`rests.cpp:338-357`）；`symbols/heads.cpp:73,129` 仍用 `0.20 * crop.image.height`；`rests.cpp:252` 多小节条仍用 `0.5*image.width/deg`，内容框缺失时仍回退 `image.width/2 ± 0.1*image.width`（`rests.cpp:344-350`）。→ 属应消除的"比例几何"。
3. **域校准（profile）**：应由分布/分离区间标定、记录正负样本与选法（p25/median/分离间隙），并进集中 profile + 校准 registry；如 head 的 NCC/WZ 门（`head/internal.hpp:20-70`）、rest 模板门（rest 三文件合计约 84 个浮点，其中 `rest_template_match.cpp` 51）、coverage 0.90/0.85/0.75、对齐容差 `0.75*deg`。这些不是"坏常量"，但目前散在代码、注释即 provenance。
4. **样本级补丁**：只对某个样本/小节成立、且无独立证据/消融者，应泛化为几何规则或删除。例：`head/internal.hpp:58` 的"横向两侧白纸"门直接以 `yuai M44` 的厚梁端头为反例标定；`symbols/heads.cpp:123` 顶缘残片门用 `0.20*image.height` + 高度/宽高比组合，注释称对 `yuai/stay ≥0.786deg` 真头成立（yuai/stay/da_shi 均无 GP5 truth，仅 audit/stitch 最小 truth）；`tab_glyph_templates.cpp:2-5` 的 0/4/9 类来自 gallery/SVG（P 三曲没有这些品位）；`tab_shapes.cpp:29` 的括号包络按 `da_shi` 视频字体标定。
5. **救援必须声明证据与预算**：每条 rescue（head 至少有 raw 硬门→WZNCC→内部墨/离谱线→空心几何/外圈白环/相对门，见 `head/candidate.cpp:15-81`）都要能回答"提供什么独立证据、命中哪些样本、每页最多救几个"。无证据重叠门（多个门同时救同一候选）应合并；只对 1 个样本生效的 rescue 应视为样本补丁。

| 模块 | 代表常量/特判 | 归类与判断 |
|---|---|---|
| purify 尺度/拼接 | 5 线组 run≥0.25W、gap∈[8,30]、线距 clamp 20/30、`kSkewSearchDeg=15`、barline 3 份、seam 阈值 0.90/0.93/0.82/0.95/0.88、row 160 列 NCC、灰色阈值 170/200/210 多处 | 尺度/拼接几何→(1)/(2)；NCC/覆盖率/去重阈值→(3)，需集中；两套 `deg` 估计器与 3 份 barline、6+ 份间距中位数→去重；`170` 等硬编码灰度→集中为常量/helper |
| skeleton 切分/header | staff 0.90 / TAB 0.75 / marks 0.85、repeat 行位 {1.5,2.5}、header 窗 10.5deg、`max_back=max(40,3deg)`、70%/85% 注释漂移、16×24/σ0.8、尾格宽 < 中位数/2、`kMaxCropPx=6144` | 字形画布/行位/5 线→(1)；coverage/窗口/40px→(3)；尾格比例丢弃→(4)（§3 #15 已确认丢掉 bar 26，风险最高）；40px 与 0.25/0.6/2deg 两套空白窗→统一 |
| measure head | `head/internal.hpp:20-70` 约 30 常量；`kSolidNccMin=0.72`、`kHollowNccMin=0.55`、`kSolidHeadWzMin=0.68`、`kWholeNoteWzMin=0.52`、`kSolidRescueNccMin=0.58`、`kSolidInteriorInkMin=0.85`、`kOffStaffInteriorInkMin=0.86`、`kSolidRescueRingWhiteMin=0.30`、`kSolidRescueRingHorizontalWhiteMin=0.70`、`kHollowGeometryRescueNccMin=0.40` 等；`0.20*image.height` 顶缘门；注释 `yuai M44`（`head/internal.hpp:58`、`beam/scan.cpp:131`）、`gallery bar82`（`crop.cpp:93`）、`da_shi cell40`（`beam/band.cpp:167`） | 阈值→(3)，但**救援链本身**需消融/预算；`0.20*image.height`→(4)；`yuai M44` 定制的白环横向门→(4) 候选；空心几何门若能用独立物理证据（覆盖率/圆度/洞比）解释→(3) |
| measure rest | rest 三文件合计约 84 浮点（`rest_template_match.cpp` 51）、raw+WZNCC+低位钩；结构法全/二；`0.5*image.width/deg` 多小节条；full_bar 0.1/0.2 页宽 fallback；多行 rest 传 `symbols=nullptr`（`rests.cpp:154`）→ 模板/结构负证据丢失 | 模板门→(3)；页面比例→(4)；多行 null symbols 是架构/语义缺口（条件触发），应改为逐行可见符号或禁用模板路径 |
| measure TAB/滑线/beam | `(R+G+B)/3` 两处、`(min+max)/2`、16×24/σ0.8、5/6 签名、`<=2px` 贴边门、beam ~25 浮点、`line_index>=2` tie/slur 限制（`connector_scan.cpp:185-190`） | 灰度/二值→(1)（统一 common）；字形→(1) 画布 + (3) 阈值；2px 贴边→(2) 应改为几何相交；`>=2` 限制需核对是否本意（合法 line 0..4）→(4)/bug 候选；beam 参数→(3) |
| writers | `kTicksPerQuarter=960` 三处（`rhythm.cpp:23`、`rhythm_events.cpp:18`、`api.cpp:22`）、3840 硬编码、`0.75*deg`、`confirmed_dot` 0.25/0.7/0.8、repeat x2、`deg<=0→17.0` 两处 | tick/默认拍号→(1) 集中；对齐容差→(3)（几何容差，可保留但要集中）；附点重算→(4) 应删；repeat x2→(4) 应计 lossy；17.0 静默→应 warning/lossy |

**按 (a)/(b)/(c) 归类的具体清单（供拆解为任务）**：

- **(a) 保留并命名/集中**：5 线/TAB 弦数、16×24 字形画布与 σ≈0.8、960 ticks、repeat 圆点行位 {1.5,2.5}、`kStaffLineCount=5`、`kMaxCropPx=6144`（命名归位）；`0.75*deg` 作为对齐几何容差可保留，但须集中声明。
- **(b) 域校准 → profile**：head 的 NCC/WZ/内部墨/几何阈值（`head/internal.hpp:20-70`）；rest 模板门（`rest_template_match.cpp`）；split/marks 的 coverage 0.90/0.85/0.75；row/stitch 的 0.90/0.93/0.82/0.95/0.88；TAB 的 accept/margin/5-6 签名；beam/flag 阈值。统一进带 provenance 的 profile/registry，不改变行为。
- **(c) 样本级补丁 → 泛化或删除**：① `symbols/heads.cpp:73,129` 的 `0.20*image.height` 顶缘门；② `rests.cpp:252` 的 `0.5*image.width/deg` 多小节条、`rests.cpp:344-350` 的页宽 fallback；③ `measure_split.cpp:370-383` 的尾格宽比例丢弃（已确认丢掉 staff_gallery bar 26 及 6/8）；④ `head/internal.hpp:58` 针对 `yuai M44` 的横向白纸门；⑤ `tab_shapes.cpp:29` 的 `da_shi` 字体包络与 `tab_glyph_templates.cpp:2-5` 的 gallery/SVG 补类；⑥ `rhythm_events.cpp:109-132` 的 writers 二次附点几何；⑦ `assemble.cpp:339-346` 的 repeat x2；⑧ `measure_split.cpp:345-349` 的首格反复归并。③ 已由复核定因；④–⑤ 需先做消融/裁片确认，再决定泛化还是删除。

**对"能否合理化为通用规则"的操作建议**：对每个常量回答三问——(i) 是否由格式/图像物理决定？(ii) 能否从 `deg`/内容框/裁片边界算出？(iii) 是否有分布标定（正负样本、选法、样本外验证）？三问皆否而只对某个样本成立 → 标为样本补丁，要么泛化，要么删除；删除前用现有样本做消融确认无回归。

## 5. 过拟合与泛化专章

### 5.1 定义与直接回答

- **本仓的"过拟合"**：不是统计学习里"参数拟合训练集"，而是**人工在环的样本拟合**：调参者反复看同一批 dev truth 与无 GP5 truth 的样本（P/kletka、night_dancer、old_man_and_sea、staff_gallery、hanabi，以及 yuai/da_shi/stay 等），为让眼前样本通过而添加阈值、救援与比例规则；规则没有被隔离、命名的单一样本证据，也没有 GP5 音符级的样本外验证（holdout 仅有小规模 audit/stitch truth）。其风险甚至高于统计过拟合：决策顺序隐式时，人会把"这页修好了"误当成"规则对了"。
- **"不清晰"是否=过拟合/泛化差？** **强相关、不等价**：
  - 相关：不清晰（隐式优先级、重叠救援、样本引用、页面比例、重复实现）让规则空间不可枚举/不可消融，调参反馈只来自可见样本，正是过拟合的温床；本仓已有具体证据（§5.2）。
  - 不等价：清晰规则也可以过拟合（例如"尾格宽 < 中位数/2"是一条清晰但随意的比例规则）；复杂多证据门控也可能泛化更好（NCC + WZNCC + 内部墨 + 几何，每层提供独立证据时，是在降低误检而非拟合噪声）。
  - 本仓的严谨结论：**过拟合风险实质存在；音符级/端到端泛化能力未被证明（既未被证明好，也未被证明差）**。现有证据不足以说"泛化差"，因为没有 GP5 音符级/端到端的样本外 truth（holdout 的 audit/stitch truth 规模小且不覆盖音符/节奏）；但也不能用 dev 的"pass"宣称泛化好。
- **"清晰"是否是解药？** 是**必要非充分条件**：清晰化让规则可审计、可消融、可做敏感性与决策 trace，从而使泛化可测；但清晰本身不产生泛化，必须由独立 holdout 与扰动验证。先清晰化再加评估闭环，顺序不能反。

### 5.2 支持"风险高"的本仓证据

1. **评估结构**：5 个 GP5 truth 全 dev；3 个 holdout 单元 manifest 为 `truth:null`（无 GP5 准确率门），但都有 `truth/audit_truth.json`（da_shi 26、stay/yuai 各 16 cells），da_shi 另有 `stitch_truth.json`，harness 用其评分（`harness_report.py:129-157`、`assessment.md:634-636`）→ **存在最小 audit/stitch 样本外指标，但无 GP5 音符级/端到端样本外指标**。`yuai`/`stay_with_me` 同时在 `DEV_UNITS`（`harness_common.py:14-18`），但 `split_of()` 优先 holdout（`:39-40`）、`--split dev` 排除、默认单元去重（`harness_cli.py:26`），当前不污染；属清单自相矛盾/误用风险。S 无单元；V 仅 hanabi 有 GP5 truth；`staff_gallery` 是 GP8 合成页（`source.kind=synthetic`）；`eval_harness.py:15` 的"holdout 只 test、不调参"只在 audit/stitch 维度可执行。
2. **代码中的样本拟合痕迹**：样本/小节/任务引用注释 120 行（纯样本名 33）；`constexpr` 265；`if/while` 条件含浮点 189 行。代表性注释：`head/internal.hpp:58`（`yuai M44` 厚梁端头）、`symbols/heads.cpp:123`（`yuai/stay ≥0.786deg`）、`measure/staff/beam/adaptive.cpp:16`（`yuai cell32`）、`beam/band.cpp:167`（`yuai cell40`）、`beam/scan.cpp:131`（`yuai M44`）、`measure/staff/marks/accidental_scan.cpp:80`（`gallery bar76`）、`rest_template_match.cpp:310`（`V/da_shi 20 处`）、`crop.cpp:93`（`gallery bar82`）、`tab_glyph_templates.cpp:2-5`（P 三曲不足 + gallery/SVG 补齐 0/4/9）、`tab_shapes.cpp:29`（`da_shi` 字体包络）。其中多个样本（yuai/da_shi/stay）没有 GP5 truth（仅有 audit/stitch 最小 truth），却被写进生产判定。
3. **页面比例伪几何 + 宽度比例丢真小节**：`symbols/heads.cpp:73,129` 用 `0.20 * crop.image.height` 判贴顶梁残片；`rests.cpp:252` 用 `0.5*image.width/deg`；full_bar 在内容框缺失时仍用 `0.1*image.width`（`rests.cpp:344-350`）；`measure_split.cpp:370-383` 用"尾格宽 < 中位数/2"丢尾格，已在 dev truth 上丢掉 bar 26（§3 #15）。这些量随裁切/分辨率/页边距/小节宽度变化，换扫描就漂移；它们不是"泛化的几何规则"，而是当前裁片形态的记忆。反例方向已存在：M-74 将 full_bar 改为内容框（`rests.cpp:338-357`）说明可以去掉比例。
4. **多层救援链与隐式优先级**：head 的 raw→WZNCC→内部墨/离谱线→空心几何/外圈白环/相对门（`candidate.cpp:15-81`）；rest 的 raw→WZNCC→低位钩（`rest_template_match.cpp`）；没有 rescue 命中统计、预算、消融记录。单个样本的失败可被多条门"合力"救回，导致没人知道哪条门真正贡献。
5. **重复实现=隐藏特判**：WZNCC 两份（`head/verify.cpp:83-142`、`rest_template_match.cpp:88-151`）；barline 三份；16×24 归一三处；灰度/二值多套（TAB `(R+G+B)/3` 违背 `common::gray_pixels`，rest/staff/audit 各自 Otsu/hysteresis）；尺度估计两套；坐标重建两处。同一语义在不同路径口径不同，等于把"特判"藏进了实现差异。
6. **症状**：dev truth 上 `staff_gallery` 87 vs 88 且 truth bar 26 的 6/8 丢失、其后拍号整体前移一格（§3 #15）；night_dancer 6 条跨小节 tie 输出 0 条，而 truth 门只查 TAB 音符计数（346/346）；repeat x2 猜测非 lossy；TAB-only 无根因；tie/audit 等正确性缺陷。即使只看 dev，也并非"稳定通过"；而 12-05 的 `pass` 伴随 `write.lossy=true`，且当前正式模式会把内部 gate 失败降级为 pass，因此 `pass` 不能读作各门全过（TAB 计数硬门也不检查 tie/跨小节/拍号继承）。
7. **recognition profile 维度的评估盲区**：assessment 恒传 `--class unit.cls`（`cli_run.py:59-61`），`class_match` 只比对 profile 的 class 与 manifest（`cli_pages.py:223`），因此 AI/stub/auto/缓存路径零覆盖（台账 §1.6）；stub 离线回放无配置入口（`transport_stub.cpp:52-54`），`--provider bogus --class P` 仍 exit 0；Unknown 结果会写缓存（`recognition/api.cpp:263-281`）；缓存键不含 `suffix.md` 内容 hash（`prompt/store.cpp:116-130`）。→ 即使将来 P/V 算法指标好转，"类别/版面 profile 的泛化"仍未被测量；同时 `rows`（staff/staff 等多行）依赖 recognition 或 `--rows`，评估里也主要是显式 `--rows`/`--class`，不是真实自动识别。
8. **"总表 pass"的正确读法**：README 的 `pass=9/fail=0` 以"产出最终 .gp5 且 CLI exit 0"为正式判定（`--formal`），内部 staff/measure gate 失败只降级 warning（`cli_prepare.py:199-227`）；12-05 报告中 staff_gallery 即 `write.lossy=true` 且 status=pass，且该报告早于当前 WIP。因此"总表全绿"既不是"各层门全过"，也不是"当前树仍绿"；汇总表必须同时展示 `gate_status`、lossy/strict、结构指标（measure 数/printed 链/拍号继承/tie 保留率）与 truth 拆分，否则会给出过度乐观的信号。night_dancer 的 6 条跨小节 tie 全丢而 TAB 硬门仍 346/346，说明"只查音符计数"的硬门会漏掉整类结构损失。

### 5.3 反证与限定（避免过度断言）

- **有理由的设计**：多证据门控本身是合理的（用 WZNCC 排除谱线干扰、用内部墨区分梁端与符头）；不能因为分支多就判"过拟合"。需要按"每条门是否有独立证据、是否样本外成立"逐个评估。
- **可合理化的常量很多**：16×24 画布、σ≈0.8、5 线、TAB 弦数、960 ticks、`0.75*deg` 对齐容差、repeat 圆点行位，均有格式/几何依据；它们的问题是"散落 + 无 registry"，不是"原罪"。
- **仓库已有抗过拟合资产**：确定性（无 rand/unordered 迭代）、`Abstain`/`lossy`/`strict`、证据/原因码、原子写、`diff` 化输出、多级单测。这些是后续消融与 holdout 验证的基础。
- **"不清晰"也包括纯命名/组织问题**（大函数、重复 helper、注释漂移），它们增加维护成本但不直接导致泛化差；应和"样本补丁/比例几何"分开治理。
- **证据边界**：没有 GP5 音符级 holdout、没有 LOO/扰动/消融数据（holdout 只有小规模 audit/stitch truth），因此本报告只能给出"风险证据 + 验证方案"，不能给出"泛化差"的定量结论。若必须选择，严谨表述是"**音符级泛化未验证，过拟合风险显著高于当前证据所能支持的水平**"。

### 5.4 如何判定（可直接执行的评估协议）

1. **真实 GP5 holdout**：新增独立来源的 GP5 truth 单元并冻结：P 至少 2 首（不同扫描仪/出版社/DPI/纸张）、V 1 首、S 1 首；truth 双人核对；与 dev 的曲目/来源/字体/分辨率均不重叠；参数在 holdout 上冻结。`HOLDOUT_UNITS` 与 `DEV_UNITS` 必须互斥并各自带 GP5 truth；现有 3 个 holdout 的 audit/stitch truth 可作为第一层样本外指标，但不能替代 GP5 音符级/节奏/结构指标。
2. **LOO（逐曲移出）**：固定当前参数集，逐首移出 truth 计算剩余曲目指标与 rescue 命中；再对关键阈值做"逐曲最优 vs 全局最优"对比，量化每首曲子的参数依赖。
3. **扰动/OOD**：尺度 0.7–1.4×、DPI、±2° 旋转、亮度/对比度/噪声、裁切边界 ±2px、页内平移、JPEG/截图压缩、不同纸张/墨色；指标应平滑变化；任何"单页崩溃"记录为脆弱点；新增 OOD 集（未见字体/排版/换拍/多小节休止）。
4. **消融**：逐条 rescue/规则关闭，统计 accept→reject 变化、每页 TP/FP/FN；记录每条 rescue 命中的样本数与每页预算；无独立贡献的门合并/删除。
5. **敏感性**：对每个关键阈值做 ±5%/±10% 扫描，画指标曲面；尖峰/窄平台=过拟合；选阈值用 LOO 交叉验证而非总体最优。
6. **决策 trace**：每个候选输出 `observation/features → 触发规则 → 判定 → 证据与原因码`（含被拒候选原因），dump 可按规则聚合；改参数能定位影响。这同时是"去不清晰"的工程手段。
7. **校准 registry**：每个阈值/门记录：来源数据集 id、正/负样本分布（p25/median）、选择方法、生效日期、owner、复现脚本；代码注释不再以样本名当 provenance。
8. **指标与门**：除 F1 外记录 Abstain 率、lossy 率、strict 通过率、rescue 命中率、每页 warning 数、分数校准（分箱精度）、拒识/误检代价；按域/来源分报；不得只用总体均值。

### 5.5 如何改进（与 §6 衔接）

- 先冻结当前参数为基线，做 GP5 truth 扩容与 holdout 拆分；未过 holdout 前，不把样本补丁当永久规则。
- 把判定抽成决策表/profile（§6.1），阈值进集中 profile；样本引用迁到 registry，代码只保留规则 id。
- 给每个 sample patch 建清单：目标样本、独立证据、holdout 结果；无证据者删除或泛化（优先几何/内容框）。
- 用 rescue budget + 消融报表作为算法 PR 的验收项；把决策 trace 纳入 dump，使"为什么接受/拒绝"可批量统计。
- 把"页面比例"替换为 `deg`/内容框/裁片边界；将 M-74 的经验推广到 `heads`/`rests` 的剩余比例规则。
- 对 recognition 的评估盲区补齐：至少 1 个 `--class auto` + stub 回放单元，检查 AI/stub/缓存/Unknown 路径（当前 zero coverage，`cli_run.py:59-61`、`cli_pages.py:223`）。

## 6. 算法合理化蓝图

### 6.1 统一检测管线：Observation → Candidate → Verification → Decision → Evidence

建议先在各层内部实现（不跨层暴露），用一个轻量决策框架替换"if/else 套娃"，**第一阶段只映射现有分支、不改判定结果**：

- **Observation**：原始证据（二值/灰度块的连通域、模板响应峰、列投影/线位/圆点、Hough 线段等）。
- **Candidate**：`{type, box, features, observation_ids}`，只描述候选，不带 accept/reject。
- **Verification**：一组具名检查 `{rule_id, score, threshold, passed, evidence}`；**所有检查都执行并保留**（不短路），避免"隐式优先级"。
- **Decision**：规则表（按优先级/组合）产出 `{outcome: accept|reject|rescue|abstain, reason_code, rule_id}`；rescue 规则必须声明所需证据、目标类别与预算；被拒不静默。
- **Evidence**：候选的特征、逐条检查结果、最终决定与原因码；accepted/rejected 分离，dump 与 audit 消费同一份；可输出决策 trace 供评估聚合。

收益：不清晰→可数、可消融、可 trace；风险：行为等价需严格验证（先冻结现有 JSON/计数，逐分支映射）。验证：同一批 fixture 前后逐字节/计数比对；新增规则时同时加正/负用例。

### 6.2 单一模板/形状匹配核心与预处理单源

- **一个模板匹配核心**：NCC/加权 ZNCC、局部对齐（`weighted_zncc_best` 的 ±shift 逻辑）、模板归一化，合并 head/rest/TAB/printed 的实现差异（先统一 WZNCC 两份；字形归一化三处先冻结再逐步替换，不直接强行合并；题头/印刷号/休止模板/临时记号按域保留独立模板库与 profile）。收益：去重、参数可集中标定；风险：浮点/重采样细节不同会改边界分数。验证：对现有 fixtures 做分数/读数 diff，逐样本确认。
- **一个预处理/灰度/二值入口**：`common::gray_pixels`（或等价整数 `luma_rgb` helper 保像素一致）+ 每格 `CellInk{gray, binary, staff_mask, tab_mask, ...}` 计算一次，供 head/rest/TAB/audit 复用；统一线 mask 缓存（`pure_staff_line_mask` 结果按格缓存）；保留各检测器二值方法的差异时显式文档化并做 A/B。收益：删多次全图 Otsu/拷贝、减少口径漂移；风险：统一二值化会改低对比输入，需先逐字节对比再切。验证：`staff.json/rests.json/measure.json/audit.json` 对比 + timings。
- **几何/坐标 helper**：`spacing_median`/`line_runs`/`blank_column`/`union_rect`/`clamp_rect` 各一份；barline 证据一个 producer（split 与 marks 共用）；坐标帧显式化（至少 `PagePx/CropPx/RowPx/Deg` 命名/注释或轻量新类型）；页面→裁片→行坐标转换一处。收益：去 6+ 份中位数、3 份 barline、2 份坐标重建；风险：改坐标语义会动大量契约，需类型迁移 + 契约测试。验证：多行/非零 offset/dump 与 review 一致。
- **一个连通域/候选提取 helper**：`band 内二值 → connectedComponentsWithStats → 候选(box/面积/质心)` 各检测器（TAB/rest/accidental/dot/barline/connector）目前各写一份；抽出后统一面积/质心/填充率语义（也能顺带修 §3 #9 的"无真实墨面积"）。收益：减少重复 CC 代码与口径漂移；风险：不同 ROI/二值输入会改变候选边界，需逐 fixture 对比。验证：TAB/rest/dot 现有测试 + 逐字节对比。

### 6.3 各层具体改法（保持行为可对比）

| 范围 | 改法 | 预期/收益 | 风险与控制 | 验证 |
|---|---|---|---|---|
| **tie（writers）** | 跨格按弦状态机 `last_note[string]`（fret + beat kind + 来源格）；rest 清空；空拍在 assembler 已清（`rhythm.cpp:355`）、`validate` 补 kEmpty；dead 不作前驱；逐 head 判 `tie_in`；无符干也扫 connector；`validate` 同步（rest 重置、dead 排除）；跨小节 tie 用上一格末音 | 修 §3 #1/#2、和弦局部 tie/无符干 tie；删重复逻辑 | 输出多变；旧带 tie 曲目需 oracle 回归 | 单测：跨小节/休止后/dead 前/和弦局部/无符干；night_dancer 回归；PyGuitarPro 与字节对比 |
| **附点（measure/writers）** | 删 `confirmed_dot_count`，直接用 measure 的 `head.dotted/dot_count`；双附点显式 lossy/原因；保留 DotMark 证据 | 修 §3 #10；去 0.25/0.7/0.8 魔数 | 失去 writers 二次兜底；measure 接受/拒绝样点须有回归 | staff_gallery/kletka 对拍；旧判据拒/收样本各一 |
| **time（writers）** | assemble 解析有效拍号（data→meta）后显式传入 rhythm；删 `crop.time_*` 读取；`whole_bar_rest` 支持网格/多小节缺时值显式 lossy；3840 只作已声明默认 | 修 §3 #11、P2 奇数拍休止分叉 | crop 与 data 冲突口径需定义；改输出 | crop=0、crop≠data、5/4/7/8、多小节；strict 行为 |
| **head** | 决策表化：raw 硬门 / 逐条 rescue（WZ、内部墨、离谱线、空心几何、外圈白环、相对门）+ rescue budget；阈值进 profile；顶缘门改为"距裁片顶/谱表顶的 deg 距离 + 裁片边界证据"，去 `0.20*image.height`；删/泛化 `yuai M44` 特定门 | 可消融、可 trace；去比例几何；降低单样本拟合 | 行为敏感（head 是主链）；先冻结 staff.json | 每个 rescue 一个正例/反例；LOO/扰动；`test_head_scan_rescue` 扩 |
| **rest** | 结构法/模板法统一为"候选→检查→决策"；full_bar 全用内容框，缺失时记 evidence/Abstain 而非页宽回退；多小节条用 `width_deg ≥ k×内容/小节宽`；多行逐行传可见符号（不再 `symbols=nullptr`）；复用 WZNCC | 修比例/多行语义；减少误判 | 模板/结构阈值敏感；多行映射复杂 | `test_rest_response` + 多行/首格/窄小节；audit 指标对比 |
| **beam/flags/connectors** | `merge_bands` 改为按 x 排序只与相邻带尝试、失败继续（`beam/band.cpp:280-301`），并保留合并结果/拒因可观测；connector 的 `line_index>=2` 限制核对是否本意（`connector_scan.cpp:185-190`）并补上半谱表 tie/slur；`connector_scan`/`slide_scan` 的 clamp/blank/expanded/beam_box 合并；线 mask/连通域复用（§6.2）；flag 湾几何保留、阈值进 profile | 修首候选失败不回退与上半谱表误分类；去重复；参数可标定 | 梁/弧对样本敏感；合并顺序会改读数 | 3 带梁合并、上半谱表 tie/slur、`test_beam_merge`/`test_connector_scan` 扩、staff.json 对比 |
| **TAB** | 灰度用统一 helper；`tab_spacing` size<2 保护；mute 按 `x_like`；贴边改为边界带相交；`(min+max)/2` 收敛为可配置/统一二值；字典/模板 core 合并；保留包围/括号几何 | 修 §3 #3/#7/#8；去混合灰度 | 行为变化影响 TAB F1；需 fixture | 1 线用例；X/数字互抢用例；margin 斜线用例；TAB F1 回归 |
| **skeleton 切分/header** | 先切 header 再做 marks/printed/拍号（或稳定 ID 不 erase）；split+marks 共享 barline 证据；删"尾格宽<中位数/2"改页面边框/空白列证据（#15 已定因）；repeat 启发式改为有证据的规则；header 拆 clef/key/time 阶段并统一 `header_right`；修复 key_major/treble | 修 §3 #14/#15；去重复 barline/比例；可测 | 触碰 P 门/结构 F1；先在 sample 上记录差异 | 窄首格、窄尾格 6/8、换拍/结束线；skeleton.json 对比；结构门 |
| **audit** | 统一 `crop.image` 帧；evidence accepted/rejected；slides/ledger mask；计数与 mask 同源；保留旧字段兼容 | 修 §3 #5/#6；指标可跨版比较 | 改 JSON 字段/数值；旧 golden 需重冻 | audit fixture 非零 offset/多行；前后 uncovered/coverage 对比 |
| **writers 结构化** | 拆 `build_cell_rhythm`（对齐/发射/孤儿/诊断）；孤儿列用解析拍号网格而非无条件四分；重复 index 单源；`RestData` 独立于 `staff_symbols`；repeat x2 计 lossy | 去隐式状态/魔数；修 §3 #12/P2 项 | 改 lossy/warning 顺序；需 snapshot | 对齐/warning/lossy golden 顺序冻结后等价重构；严格模式测试 |

### 6.4 去重清单（做/不做）

- **应做**：WZNCC 2→1（head/rest）；barline/反复圆点 split+marks 同源（注意先冻结 P 门）；16×24 字形归一化三处先做等价 diff 再合并（印刷号/拍号/休止/TAB 模板数据仍按域保留）；灰度亮度 11 处副本→统一 helper；tick 数学两套→一处；间距中位数 6+→一处；connector/slide 的 clamp/blank/expanded/beam_box 重复→一处；尺度估计两套→合并并修 `best_gap>30`；坐标重建两处→共享 helper；`header_right` 两公式→单一 proposal；附点/tie 两套→单源。
- **不应做**：领域枚举副本（`measure::SlideKind` vs `writers::SlideKind` 等）保留映射；skeleton printed 二值模板 vs measure TAB 软模板有意分离，不要合并（cross_cutting §5）；模板数据/阈值在未做等价 diff 前不要"顺手统一"；不把 `kStaffLineCount=5`/`rows` 行序等格式不变量改掉。

## 7. 性能优化机会

**已落地（来自近期提交与台账，仍需复测）**：rest 响应图/1–2 粗筛、PCH、测试缓存；kletka 当前 total 2.12s（staff 0.735s、measure wall 0.305s、`measure_rests_sum=1.895s`）。以下收益均为**预期/待测**，不是实测；验证统一用 `--json` timings（`staff.done.timings_ms`、`measure_rests_sum`、audit）做 A/B，并保持稳定字段逐字节/计数一致。

| 优先级 | 机会 | 依据 | 预期/风险 | 验证 |
|---|---|---|---|---|
| P1 | **per-cell 预处理复用** | 同一 `crop.image` 在 rests 内 gray+二值 3 次（`rest_candidates.cpp:265`、`rest_template.cpp:144`、`rests.cpp:368`），audit 再 2 次（`audit.cpp:60-62`），staff/TAB 各 2 次 | 去掉多次全图扫描/分配；先缓存 gray/binary 不改算法；统一口径会改低对比输入 | 逐字节对比 staff/rests/audit json；A/B timings |
| P1 | **staff 线 mask 缓存** | `pure_staff_line_mask`/擦线在 head/flag/connector/slide/accidental/dot 反复全图触发（`scan.cpp:349`、`flag_scan.cpp:197`、`connector_scan.cpp:205`、`slide_scan.cpp:182`、`accidental_scan.cpp:152`、`dot_scan.cpp:54`） | staff 单格去掉 6+ 次全图线扫描；各路径输入墨图不同，只能共享线 mask/参数 | staff.json 对比 + staff timings |
| P1 | **rest 仍是主要 worker·s** | kletka `measure_rests_sum=1.895s`；模板响应/两遍统计/`find_multi_rests` 复算 | 继续 coarse/early-reject 与响应复用；改变匹配窗口会改读数 | `test_rest_response` + rests.json 对比 + A/B |
| P1 | **线程嵌套** | `parallel_for_cells` 用 `std::thread` 起 8 worker，全仓无 `cv::setNumThreads(1)`；历史 8 线程仅 3.2× 加速 | 嵌套 OpenCV 线程收益/抖动；设为 1 可能提高有效并行 | 8 线程/分支限界复测，记录 CPU/wall；不改语义 |
| P2 | **connector ROI 连通域** | 对每个头对在 ROI 重跑 `connectedComponentsWithStats`（`connector_scan.cpp:232-255`），最坏 O(H²) | 密集和弦格收益；整图连通域会改变候选（行为风险） | 先统计每格 pair 数/耗时；fixture 计数对比 |
| P2 | **audit 只留必要 mask** | mask 多次 clone/bitwise/count + 全图连通域（`audit_masks.cpp:280-367`）；仅 dump/review 运行 | 审核/导出耗时；等价重构为主 | audit.json 对比；audit 耗时 A/B |
| P2 | **V/S/P 的重复扫描** | `match_vertical` 全分辨率 refine（`match.cpp:109-139`）；`stitch_sequence` 每帧重算整页灰度；P `estimate_line_metrics`/`find_content_box` 各自转灰缩图；row assembly JSON 无条件构建 | V/S/P 回退路径的明显热点；S 无回归基线 | 先建 S/整帧 fixture；对比 rows/score/seams 与确定性 |

**不做**：不为提速改检测阈值/跳过复核（会把性能优化变成精度回归）；不把估算收益写成实测；不在没有字节/指标对比前合并模板/二值路径。

## 8. 测试与评估缺口、重构红线

### 8.1 缺口

- **评估结构**：GP5 truth 5 且全 dev；holdout 无 GP5 truth，但有 `audit_truth.json`（26/16/16 cells）+ da_shi `stitch_truth.json` 且 harness 评分 → 最小 audit/stitch 样本外指标；`yuai`/`stay_with_me` 在 DEV_UNITS 但 `split_of` 优先 holdout、当前不污染。S 无单元；V 仅 1 个 GP5 truth；staff_gallery 合成；无 OOD/扰动集；无 LOO/消融/敏感性/rescue budget/决策 trace 指标；无跨小节 tie/拍号继承/measure 数的样本外结构门；truth 来源单一（4 个 P 样本里 3 个真实扫描、1 个合成）。
- **门与报告**：`--formal` 将 gate fail 降级为 pass（`cli_prepare.py:199-227`）；`evaluate_measure` 只评 expected 范围内 cell（`measure_eval.py:80-88`）；`staff.evaluate` 的 `cell_to_bar` 在数量不等时按印刷号/顺序推；night_dancer 6 条跨小节 tie 全丢而 TAB 硬门 346/346；`rests` 不参与 deterministic；阈值文件缺失静默回退默认；`assessment/review/report.json` 是 12-05 旧结果，当前 WIP 未重跑；recognition AI/stub/auto 零覆盖、`class_match` 恒真；`--no-review --dump` 仍发 `review.render`（night_dancer 实测 `review_render_ms=17.748`）。
- **缺失败用例**：tie 休止后/dead/无符干；跨小节 tie（night_dancer 已可做回归）；1 条 TAB 线；多行+`keep=false`；audit 非零 offset/多行/被拒 evidence/slides；mute/X 互抢；margin 滑线；空心环 vs 附点；repeat x2；窄首格 erase；窄尾小节约 6/8（bar26 金丝雀）；TAB-only；S scroll；partial row 合并；`align_columns` 直接单测；3 带梁合并；上半谱表 tie/slur。
- **fixture 缺口**：`test_staff_fixture` 未设 `rows/local_box`；audit fixture 不设 offset；真实页 fixture 全 env-gated；无 C++ 全链路 golden；无 S/混合线距/带高压力用例；无多行/逐行切线样本（audit 双偏移与多行 keep=false 当前 P 语料均未触发）。

### 8.2 重构红线（先钉行为，再改结构）

1. **先补失败测试/先钉行为对比**：任何去特判/合并/移动逻辑前，先把当前 `--dump` 的 JSON/计数/裁片作为 before，逐字节或逐字段 diff；不允许用"调阈值"掩盖重构造成的回归。
2. **不改契约语义**：`MeasureCrop` 的 `image` 原点=crop 框、`*_local_box`/`rows[].lines` 坐标系、`rows` 行序、`kStaffLineCount=5`、GP5 字节布局/sha、`ScoreDocument` JSON schema/枚举、`*-schema_version` 与键序，除非同步 spec 并保留旧样本。
3. **不猜**：新增兜底必须带 lossy/warning 与原因码；不得把 repeat x2 这类猜测降为无 lossy；跨小节 tie 不得"整拍复制上一音"；orphan 网格/默认时值必须可解释。
4. **先去重/集中，后改行为**：先抽共享 helper、等价替换，再在独立 PR 讨论是否改判定；模板/字形合并必须做分数 diff。
5. **保留评估资产**：`--dump` 中间图/JSON、errors/warnings、Abstain、evidence/reason code、原子写、确定性、离线/stub；不引入网络/GPU/新依赖；不修改 `archive/`。
6. **每项改造带验收**：正确性缺陷→失败测试+修复；去特判→LOO/消融/扰动或至少样本级 diff；性能→A/B timings + 字节一致；不改各单元 `assessment/<P|V>/<instrument>/<unit>/expected` 的冻结口径除非说明并留旧样本。

## 9. 未验证与限制

- **未重跑当前 WIP 的 assessment/truth 门**：`assessment/review/report.json` 是 2026-12-05 产物；当前树 staff_gallery 87 vs 88 的回归未经过完整 truth 门复跑，因此"当前 dev 指标"未知。
- **bar 26 归因已由复核确认**：[verification.md](20261214_audit_evidence/verification.md) 用系统 9 竖线 run 坐标（59-63/1555-1558/3075-3079/3797-3801）与盒宽 1495/1521/722 复算，确认是 `measure_split.cpp:370-383` 尾格过滤丢掉 bar 26，非 clip_header；truth bar 26（6/8）丢失；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格） 亦由该复核给出。当前 WIP 未做完整 truth 门复跑，故 87 vs 88 对整体 dev 指标的影响未量化；`clip_header` 仍是独立条件缺陷。
- **触发频度未测**：clip_header 窄首格、row partial 合并、单 TAB 线、S scroll、多行 keep=false 当前语料触发率未知；§3 中标"条件触发"的项以静态路径为准。复核已实测：audit 双偏移在 137/137 个已观测 cell 未触发（staff/crop 同宽、`staff_local_box.x=0`）；多行 keep=false 在当前 P 语料全为 legacy staff+tab、`measure.rows` 为空而未触发；V 多行/双谱表未验证。
- **性能**：kletka 数字为 lead 单次、含 decode/gp5、8 线程；audit 未跑；§7 收益为复杂度/静态估算，未做 A/B。
- **评估方法未执行**：§5.4 的 GP5 holdout/LOO/扰动/消融/敏感性/决策 trace/registry 是建议协议，本次未实际运行；holdout 的 audit/stitch 指标已存在但规模小，GP5 音符级 holdout 不存在。
- **未覆盖**：模板数据/阈值标定来源逐行审计；recognition 模型质量与提示词效果；`rests`/`audit` 常量对真实页的敏感度；`tools/*` 检查器与评估脚本的实现细节（见 cli 审计）。本文已对照 [verification.md](20261214_audit_evidence/verification.md)（12 条复核）修订：跨小节 tie 实跑、staff_gallery 归因、holdout truth 口径、空拍表述、audit/多行条件触发、TAB-only 措辞；其余未复核项按"待验证"对待。
