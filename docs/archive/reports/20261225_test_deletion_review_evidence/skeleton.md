# skeleton 测试删除审阅（只读）

> 审阅人：del-skeleton；日期：2026-12-25；工作树：`E:\Workspace\AIAOMR`。
> 只写本报告文件；未修改/删除任何测试或源码，未构建、未运行测试，未执行 git 操作。

## 1. 口径、范围与快照

### 1.1 口径

- 采用 `AGENTS.md` §2.1/§2.7：测试只守护真实行为，不写平凡工具、常量/枚举名字映射、默认值表、纯内部 helper 中间步骤、fixture 数据自检；保留真实 bug 回归、用户可见 API/CLI/输出/序列化契约、失败/降级 warning、关键几何/阈值/签名边界与正负例。
- 采用本目录 `principles.md` 的 delta coverage 口径：一个测试/断言的价值＝其它测试没有的独特失败面。零增量覆盖可删，除非有沟通/文档价值；测试数/行数不是目标。
- 外部原则参考：Google Testing Blog, *Test Behavior, Not Implementation*（https://testing.googleblog.com/2013/08/testing-on-toilet-test-behavior-not.html ）；Kent C. Dodds, *Testing Implementation Details*（https://kentcdodds.com/blog/testing-implementation-details ）；Martin Fowler, *Is TDD Dead? Episode 4* 的 delta coverage 讨论（https://martinfowler.com/articles/is-tdd-dead/ ）；测试气味（Assertion Roulette / Eager Test / Lazy Test / Duplicate Assert，https://dl.acm.org/doi/fullHtml/10.1145/3463274.3463335 ）。
- 低层几何/模板/检测单测本身是产品行为，不因“不是 public CLI”自动删除；只删“不测行为、只测实现/常量/重复”的部分。
- 对新增/刚改测试保守：`treble_key_cluster_header_test`、`header_cut_first_note_test`、`measure_split_staff_bands_test`、`measure_m21_repeat_boundary_test`、`crop_detached_bracket_test`，以及同为本轮 12/25 修改的 `barline_evidence_test`，不作为整文件/整 CASE 删除对象。

### 1.2 范围与静态快照

- 范围：`src/skeleton/tests/` 中全部含 `TEST_CASE` 的 C++ 文件，共 **21 个文件 / 63 个 TEST_CASE**。`src/skeleton/tests/unit/` 之外仅 `support.hpp`（70 行，灰度页/画线/repo_root 助手）、`test_main.cpp`（5 行，Catch 入口）；`src/skeleton/tests/api/` 为空。`support.hpp` 与 `test_main.cpp` 无行为断言可删。
- 21 个 TEST_CASE 文件合计 **4,789 行**（不含 support/test_main），静态 `CHECK/CHECK_FALSE/REQUIRE/REQUIRE_FALSE` 宏共 **854 处**（含 helper 内与循环内断言，**不等于** Catch 运行时 assertion 总数；本次未运行测试，故不引用运行时计数）。
- 文件规模（行数/静态断言宏数）：`barline_evidence 169/26`、`crop_detached_bracket 103/9`、`effective_meta 461/171`、`header_cut_first_note 288/22`、`header_cut_remap 124/47`、`key_signature 472/69`、`key_signature_timeline 48/8`、`measure_m21_repeat_boundary 293/32`、`measure_split_staff_bands 149/16`、`measure_split_system_edge 315/50`、`measure_split_thin_right_edge 225/52`、`multi_staff_target 277/68`、`multi_staff_track_matrix 273/44`、`multirest 178/11`、`printed_light_height 141/8`、`printed_number 120/3`、`systems_from_purify 246/75`、`tab_only_warning 55/7`、`tail_box_evidence 97/17`、`treble_clef 322/51`、`treble_key_cluster_header 433/68`。
- 快照时点：2026-12-25 16:13（+08:00），按工作树当前内容与 `LastWriteTime`。未用 git（遵守只读约束），因此“是否已提交”只能按 mtime 与 lead 的提示分层：
  - 12/25 修改：`barline_evidence`（1 case）、`crop_detached_bracket`（4）、`header_cut_first_note`（2）、`measure_m21_repeat_boundary`（2）、`measure_split_staff_bands`（1）、`treble_key_cluster_header`（3）＝ **6 文件 / 13 cases**，按新增/回归保守。
  - 12/24 修改：`key_signature`（8）、`key_signature_timeline`（1）、`measure_split_system_edge`（5）、`multi_staff_target`（4）＝ **4 文件 / 18 cases**。
  - 12/17–12/23 修改：其余 **11 文件 / 32 cases**（含 `effective_meta`、`treble_clef`、`systems_from_purify`、`multi_staff_track_matrix`、`measure_split_thin_right_edge` 等）。
- 历史背景：2026-12-19 三轮 TEST-DELETE 已删过大量 skeleton 配置/结构/旧兼容测试（见 `docs/plan/20261217_remaining_items.md:29-32`、`docs/architecture/assessment.md:74`）。现存 21 文件是历次清扫后留下的内容，其中多数为真实几何/签名/header 回归，不把“历史很长/行数多”当删除理由。

---

## 2. 高置信可删表

统计口径：行号为当前文件闭区间；断言数为该区段内静态宏数；tests/cases 列为“减少 TEST_CASE 数 / 减少行数 / 减少静态断言数（纯删）”。高置信合计见本节末。

| ID | 文件:行号 | 测试 / 断言摘要 | 类别 | 理由（独特覆盖 / 谁已覆盖 / 删后漏检） | 风险与处理 | 预计减少 cases / 行 / 断言 |
|---|---|---|---|---|---|---|
| H1 | `src/skeleton/tests/unit/treble_clef_test.cpp:273-291` | 整 TEST_CASE `T20: skeleton.json 输出 treble 名称（meta/行/clef_changes）`：手工拼 `SkeletonResult`，只查 `meta.clef=="treble"`、`meta.clef_changes[0].clef=="treble"`、`systems[0].rows[0].clef=="treble"`、`clef_explicit==true` | 枚举→字符串映射 / JSON 字段映射（半契约） | 不经过任何检测/传播算法，主体是 `clef_name` 的字符串映射。`clef_name` 是唯一映射（`src/skeleton/api/json.cpp:30-40`），treble 分支已由 `effective_meta_test.cpp:229,235,345,454,460` 的 tracks/measure/system JSON 断言覆盖；row `clef=="treble"` 同由 `effective_meta_test.cpp:460` 覆盖。**纯删会漏**：顶层 legacy `meta.clef_changes` 非空 treble 输出、`systems[].rows[].clef_explicit` JSON 这两项目前只有本 CASE 断言（全仓 grep skeleton tests 仅见本处 `clef_explicit` JSON）。故不是纯删，而是**把这两条契约断言迁入 `effective_meta_test` 的 legacy JSON 段（393-460，402 已设 clef_changes）后再删 CASE**；迁移后无漏检 | 迁移是前置条件；不迁移则中低风险（legacy 顶层数组/字段可能静默漏写）。迁移后低风险；同 helper 的 treble 字符串已有强覆盖 | **1 case / 19 行（净 17）/ 4 断言（净 2）** |
| H2 | `src/skeleton/tests/unit/measure_split_thin_right_edge_test.cpp:140-154` | SECTION `对照：同页 staff 右末线为 3px 宽（未被 thin 删）：既有补线路径给出同样 4 框`；`staff_runs==5`、含右末线、`thin.empty()`、4 框到 1421 | 重复对照 SECTION（normal 3px 路径） | 3px staff 右末线 + TAB 缺右端 → 5 框已由 `measure_split_system_edge_test.cpp:177-224` 覆盖（同一 3px 右末线补线路径，最终 boxes）；3px 的 thin 边界（thin 门为绝对 3px，`measure_split.cpp:243`）由本文件 `1px` SECTION（174-192）的 `staff_runs.size()==4` 与 `thin.empty()` 覆盖（若 3px 被误判 thin，3px 内部线会全部落 thin，断言必红）。删后不丢正常 3px 补线或缺线负例的独立失败面；只丢 deg20 的重复对照 | 低：若未来出现只在 deg20/2D 上下文的 3px 特殊回归，直接对照不再有；但正常 3px@deg17 与 6px@deg30（staff_bands 新测试）仍在 | **0 / 15 / 7** |
| H3 | `src/skeleton/tests/unit/multi_staff_target_test.cpp:270-276` | 块：`TAB 上方是 vocal`（实际画 `kViolin`）+ TAB，`expect_error(..., "target_not_bass")` | 重复分支 / 等价类负例（Duplicate Assert） | 与同文件 150-155（`kVocal`+TAB → `target_not_bass`）命中同一守卫 `src/skeleton/api/targets.cpp:108-113`；断言只查 error code 子串，不查 instrument 文案；vocal 与 violin 同属“非 guitar/bass/omitted”等价类。保留更现实的 vocal 负例即可 | 低：若未来 `tab_target` 只对 violin 开洞而仍拒 vocal，本输入才抓得到；白名单特判 bug 概率低。注释/代码已不一致（写 vocal 画 violin），本身说明清理价值 | **0 / 7 / 2** |
| H4 | `src/skeleton/tests/unit/systems_from_purify_test.cpp:134-136` | `CHECK_FALSE(layout.deg_estimated)`、`CHECK(layout.merged_from.empty())`、`CHECK(layout.merge_confidence == 1.0)` | 默认值表 / 恒真零增量断言 | 三值在输入侧 `purify::ScoreSystem`（`include/aiaomr/purify/api.hpp:73-85`）与输出侧 `skeleton::SystemLayout`（`include/aiaomr/skeleton/api.hpp:176-179`）默认完全相同（false / 空 / 1.0）；当前 fixture 从不赋非默认值。即使 `src/skeleton/api/page.cpp:74-76` 与 `src/skeleton/api/system_plan.cpp:204-206` 的复制整段删掉，这三条仍通过——**不测透传，也不测任何分支**；不能归入“输出字段契约验证”。同文件 case4 的 JSON 字段存在性断言（194-198）另守 schema，不在此删 | 低：若团队把“单帧 evidence 默认值”视为独立契约，需保留一条；但当前三条对 copy 失效无检测力，建议改非默认 fixture 再断言；否则应删。删除不会降低现有检测力 | **0 / 3 / 3** |
| H5 | `src/skeleton/tests/unit/measure_split_system_edge_test.cpp:206-212` | SECTION `内容框收紧到 2494（与旧 σ8 同宽）：新基准给出同一组 5 框，不依赖页宽`：warnings 空、5 框、末框 `2015/450/220` | 重复 SECTION / 无独立分支 | 与紧邻 section（182-204，内容右端 2550）走同一分支：`content.x1()` 只在 `find_measure_boxes` 起点夹 x0/x1（`measure_split.cpp:565-566`），锚点 2466 来自 staff run；旧“整页基准”失败在 2550 处可复现（near_right=2490 > 2464），在 2494 处旧 near_right=2435 反而 **不会** 拒 2464，故本 section 不是旧 bug 的红例，只是同分支不变性。section1＋anchor 无候选 section（214-223）已覆盖右缘锚来源；删后无独立生产失败面丢失 | 低：若未来出现依赖 content 宽度的条件式回归（只在 2494 触发），本 section 才可抓；当前无此证据，且同文件 section1/3 覆盖 anchor 逻辑 | **0 / 7 / 3** |

**高置信合计（纯删，H1 不迁移）**：**1 case / 51 行 / 19 断言**。若按建议把 H1 的 2 条 legacy JSON 契约断言迁入 `effective_meta_test`：**1 case / 49 行 / 17 断言**（净）。

### 2.1 高置信关键证据补注

- **H1 的“合并”不是文字游戏**：`treble_clef_test.cpp:273-291` 唯一增量是 `meta.clef`/`meta.clef_changes`（顶层 legacy 输出）与 `systems[].rows[].clef_explicit` 的 JSON 序列化；行 `clef` 的 treble 字符串已由 `effective_meta_test.cpp:460` 覆盖。spec §5.1（`docs/spec/skeleton_spec.md:475-481`）明确 legacy 全局字段“保留”；spec §5 明确 `clef_explicit` 是 `systems[].rows[]` 字段（432,457-460）。所以可删 CASE，但必须把这两类断言放进已测 legacy JSON 的 case，不能静默丢失契约。
- **H4 的反例证明**：删除 `page.cpp:74-76` 或 `system_plan.cpp:204-206` 的三行复制后，`deg_estimated` 仍为 false、`merged_from` 仍空、`merge_confidence` 仍 1.0（输出默认同值），断言全过。若想测透传，需要 `deg_estimated=true`、`merged_from` 非空、`merge_confidence<1` 的输入；这属于补强而非删除，但本 fixture 当前三条断言确实零增量。真实 `deg_estimated`/merge 输入在 skeleton 端可达性低、补强不是本轮必需。
- **H2/H5 的“删后什么错误会漏”**：H2 不丢 3px 补线失败面（`system_edge` 的 5 框）与 thin 3px 边界失败面（同一文件 1px section）；只丢 deg20 重复对照。H5 不丢旧页宽扩张失败面（section1 仍会在 2550 处红）；只丢 2494 同分支的显式打印，且 2494 本身不是旧 bug 的红例。

---

## 3. 中置信 / 可精简表

| ID | 文件:行号 | 对象 / 摘要 | 类别 | 理由 | 风险 / 保留判断 | 预计减少 |
|---|---|---|---|---|---|---|
| M1 | `src/skeleton/tests/unit/multi_staff_target_test.cpp:89-112`（断言集中 106-111） | 旧单 staff+unknown clef 目标用例的 `with_tab=true` 子迭代：row1/tab 的 target/track/staff/instrument 等 4 断言 | 跨文件重复（unit vs 集成） | `systems_from_purify_test.cpp:201-246` 走公开 `build_skeleton` 的同一条 legacy staff+TAB/clef-unknown 分支（`targets.cpp:114-119`），已断言 target 字段、`target_clef_unknown_legacy` warning、legacy 字段与 JSON；本用例的 `with_tab=false` 分支（`targets.cpp:173-183`）仍是唯一覆盖，必须保留 | 中低：若未来公开 build 绕过 `assign_system_tracks` 或单测想独立于集成守 with-TAB 分支，才有增量；公开路径目前完整覆盖。可只保留 no-TAB 分支并改标题 | **0 / ~7 / 4** |
| M2 | `src/skeleton/tests/unit/measure_split_system_edge_test.cpp:184-192` | `page_anchored` 旧基准反事实：直接调 `split_extend_runs_to_right_edge(..., kWidePageW, ...)`，断言 `tab.trusted` 与 `page_anchored.size()==5` | 内部 helper 反事实中间步骤 | 生产调用在 `measure_split.cpp:597-602` 已改用系统 run 的 `right_edge`；传整页宽是旧实现反例，不是当前行为。紧接的 boxes 断言（194-203）完整覆盖新基准 5 框；该直接调用不参与生产断言。删后最终结果仍守 | 低：丢失“helper 在 page-width 误用输入下仍拒绝 staff 2464”的直接保证；若未来有人把整页宽重新接回 helper，可能漏；当前无此调用。保守可留，但属于实现镜像 | **0 / 10 / 2** |
| M3 | `src/skeleton/tests/unit/header_cut_first_note_test.cpp:155-158` | `draw_four_four` helper 自检 `height_deg >= 3.2` / `<= 4.2` | fixture 数据自检（新测试） | 验证测试自己画的 4/4 高度落在拍号带内，不是产品输出；随后 `time_explicit`/`beats==4`/`beat_type==4` 才测产品行为。fixture 画错时行为断言通常已会红；自检主要改善诊断 | 低；新测试保守：仅建议删这 2 条自检，不删任何行为断言。若保留作为 fixture 健康检查也可接受 | **0 / 4 / 2** |
| M4 | `src/skeleton/tests/unit/barline_evidence_test.cpp:139-140` | warning `message == "repeat start barline at system end; owning measure is on the next system"` 整句精确相等 | 文案字面断言（新测试） | 失败/降级 warning 的价值在 `code`、where 几何与存在性（137-138,141-145 已断言）；整句英文文案是纯字符串，合法改文案会误报，改坏条件仍由 code/where 抓到 | 中低：若该 message 被 CLI/JSON 消费者当稳定输出文本，删后丢文案漂移检测；新测试保守，建议只把精确相等换成 code/where，或直接不删 | **0 / 2 / 1** |
| M5 | `src/skeleton/tests/unit/effective_meta_test.cpp:244-247` | `json["meta"].contains("clef"/"key"/"clef_changes"/"key_changes")` 4 条键存在性断言 | 纯 schema 键存在性（Lazy/重复） | `clef`/`key`/`key_changes` 在 legacy JSON 断言（456-458）已被访问，存在性随之覆盖；序列化固定构造 `meta["clef_changes"]`（`json.cpp:138-143`）。剩余唯一增量：tracks 模式空 `clef_changes` 键存在性 | 低：若未来删除空数组键，本断言才抓；契约上空数组应输出（spec 418-421），但影响很小。可留可删 | **0 / 4 / 4** |
| M6（可选，建议保留） | `src/skeleton/tests/unit/treble_clef_test.cpp:167-181` | SECTION `bass + 圆点对`：`clef==kBass`、explicit、无 `clef_dots_missing`、`clef_box.x1()>120` | 跨文件重复正例（低层检测） | 同一 F 圆点确认路径 / bass 检测在 `key_signature_test.cpp:413-433`（画含圆点 bass 原型并断言 bass）、`treble_key_cluster_header_test.cpp:235-351`（bass 对照断言 `kBass`）、`header_cut_first_note_test.cpp:198-230`（画 bass+圆点并断言 `clef_explicit`/拍号）均被依赖；若 bass+F 圆点检测坏，这些会红 | 若删，丢掉“显式 F 圆点正例 + `clef_box` 包含圆点（x1>120）+ 无 warning”的文档价值；它们是低层检测真实行为，**建议保留**，仅作为可选精简项列出 | **0 / 15 / 5** |

**中置信合计（M1–M5 推荐可选）**：**0 cases / 27 行 / 13 断言**；含 M6 则 **42 行 / 18 断言**。M1、M2 若团队不想丢 unit 层保护，优先只做 H 表；M3/M4 属新测试，保守可不做。

---

## 4. 明确保留而易误删项及理由

1. **本轮新增/刚改 6 文件 13 cases 全部保留**：`treble_key_cluster_header`（3）、`header_cut_first_note`（2）、`measure_split_staff_bands`（1）、`measure_m21_repeat_boundary`（2）、`crop_detached_bracket`（4）、`barline_evidence`（1）。它们是当前工作树 12/25 回归网：treble 3♯ 簇/拆簇 header、首音不切、多 staff 分带合并、M21 假 repeat/按 ink 裁、detach 括线几何、barline 边界与 warning；不删 CASE/SECTION。仅 M3/M4 是可选文案/自检微调。
2. **`key_signature_timeline_test.cpp:31-48`（finalize_meta：bar63 中途调号是 change、后无印调号回 C）**：真实历史 bug 回归（旧逻辑把首个可读调号当全曲初始，1–62 小节 B 被降半音）；`key_signature_test` 测的是 glyph 检测/`apply_signature_meta_changes`，`effective_meta_test` 测 `propagate_effective_meta`，无一覆盖 header 级 key 时间线。虽直接调内部 `finalize_meta`，这是低层算法行为且唯一覆盖，**保留**。
3. **`key_signature_test.cpp:387-411`（`apply_signature_meta_changes` 保留已知 fifths=0 change、忽略 0.4 unknown）**：直接测内部 helper，但它是**全仓唯一**覆盖全局 `meta.key_changes` 的 mid-measure 合并/去重与 confidence 门槛的测试（`finalize_meta` 只覆盖 header 变化；`propagate_effective_meta` 走另一套 StaffState 逻辑）。删后 `meta.key_changes` 误收未知/漏收 fifths=0 不会被抓。**先不删**；若要提升风格，应补一条经 `build_skeleton`/真实 glyph 的公开级测试后再迁移。
4. **`tail_box_evidence_test.cpp:37-80,94-96`**：真实 fixture staff_gallery 页2，旧“尾格宽×2<中位数”会丢 bar26，现断言 35 格/3格行/6/8。`tail_box_has_content_ink` 与 `column_run_spans_content` 是其保留判据；两条直接 helper 断言虽与结果同 fixture，但 **`tail_box_has_content_ink` 若退化为恒 false，端到端 35 格仍会通过**（则空白伪尾格可能被保留），故这是真实的证据正例，不应作为高置信删除；可读性上可补 `measure_split_internal.hpp` include 替代前向声明，但不删断言。
5. **`effective_meta_test.cpp` 4 cases 的 JSON 段（221-257, 335-348, 377-390, 449-460）**：是 `skeleton.json` `meta.tracks` 形状、`measures[].rows[]`/`systems[].rows[]` 生效值、legacy 字段保留的唯一 skeleton 层输出契约测试（spec §5.1, 475-481；`docs/spec/skeleton_spec.md:488-490` 明确指向本文件 4 cases）。删 JSON 块会丢序列化契约，不能用“模型断言已测”为由整删。长/无 SECTION 是 Assertion Roulette/Eager 气味，可未来加 SECTION/INFO，但不作为删除理由。
6. **`systems_from_purify_test.cpp` 其余 4 cases**：case2（142-153）缺 systems 显式 warning 且不回退整页检测（失败路径）；case3（155-182）polish 拉回 ±1px + `polish=false` 反例；case4（184-199）`purify_systems_v1` contract 与四 evidence 字段的 JSON 输出契约（只此一处直接断言 contract/字段存在）；case5（201-246）legacy 单 staff+TAB 兼容字段/staff_frame 输出（输出字段契约，除 M1 的 with-TAB 分支重复外）。**保留**。
7. **`multirest_test.cpp:75-178` 6 cases**：厚度门按实测谱线光栅归一（2px/6px 对照）、实心粗条正例、符头符干墨负例、`validate_printed_chain` 号差不能补 count_digit（无条 warning vs 有条补 4）、宽格斜 beam 负例、首格去头 content_left 正负例；每 case 对应真实失败模式（da_shi/moujiki/首格），虽有内部 helper 直调但无公开等价测试，**保留**。
8. **`treble_clef_test.cpp` 其余 cases（138-163,182-215,217-241,243-271,293-322）**：高谱号带 soft NCC、缺圆点→unknown、非谱号→unknown、逐行 deg（treble19/bass13）、mid-measure clef change、T25 点状墨不抢判；是低层几何/检测真实行为，**保留**（JSON case 仅 H1 合并）。
9. **`key_signature_test.cpp` 其余 cases（209-385,413-472）**：♭/♯/♮ 正负、正文符干不冒充降号（模板门/宽度门两分支）、未确认不猜 + `key_uncertain`/`key_region_uncertain` warning、mid-measure glyph 检测、CP5-B 紧贴符头/宽空心头负例、粘连 2♯ 簇；**保留**。粘连 2♯ 不因新 treble 3♯ 簇而重复：见 §5。
10. **`measure_split_system_edge_test.cpp:257-276,279-315`**：last section 的 far_right（`right_edge+edge_take`）是唯一覆盖的远端伪线拒绝边界，helper 级但真实；279-315 短横笔（印刷号）不算符干附着、长梁仍拒，是唯一 arm 长度分支。**保留**；case1/2 的 shared_barlines 是当前生产路径（`measure_split.cpp:604-627`，purify `shared_barlines` 仍喂入），非死路径。
11. **`measure_split_thin_right_edge_test.cpp` 其余：156-171（中部孤立 2px 只候选不锚）、174-224（1px UI 不进候选/不当锚；2px 真末线 + 更右 1px 的优先级）**：负例/优先级边界，**保留**。
12. **`multi_staff_track_matrix_test.cpp:83-273` 3 cases**：keys/piano 同轨 staff0/1 与 track_layout_invalid 的三条不同分支（unknown instrument / sax 无隐式移调 / 隐式重复）、跨 system target_track_conflict 与 track_staff_layout_mismatch、整轨缺席允许、kNumber 占位 empty/不崩；直接调 `assign_system_tracks`/`fill_measure_rows` 但是 T15 目标/轨道纯决策分支，公开 build 无等价多 staff 覆盖，**保留**。
13. **其余单点回归**：`header_cut_remap_test.cpp:42-124`（P0-16 丢格后 marks/printed/拍号索引重排）；`tab_only_warning_test.cpp:19-55`（整页 TAB-only 失败消息根因+page/system）；`printed_light_height_test.cpp:122-140`（23px 印刷可读/24px 达计数带拒收，与 `count.digit_min_height_deg` 的边界关系，不能因“断言配置阈值”删）；`printed_number_test.cpp:95-120`（局部阈值假号模板门拒）；`measure_split_staff_bands_test.cpp:117-149`（新测试，shared 空时的默认多 staff 分带路径，与 shared_barlines 注入路径不同）；`measure_m21_repeat_boundary_test.cpp:205-292`（按真实 ink 裁 repeat 装饰、不切首音，M21 首和弦保留）；`crop_detached_bracket_test` 4 例。均**保留**。
14. **`support.hpp` / `test_main.cpp`**：共用夹具助手/入口，无独立行为断言，不删。与多个测试的 `draw_bass`/`draw_treble`/`InkBox` 重复属 setup 重复（可未来抽测试 helper），不是覆盖重复，不作为本轮删除项。

---

## 5. 跨文件重复覆盖

| 重复对 | 共同覆盖的行为 / 分支 | 差异与建议 |
|---|---|---|
| `treble_clef_test.cpp:273-291` ↔ `effective_meta_test.cpp` JSON（229,235,345,454,460） | `clef_name` 的 `treble` 字符串（tracks/measure/system rows）与 JSON 形状 | 同一映射函数 `json.cpp:30-40`；H1：删独立 CASE，**迁移** legacy `meta.clef_changes` 与 `clef_explicit` 两条输出断言；不迁移则不删 |
| `multi_staff_target_test.cpp:89-113` ↔ `systems_from_purify_test.cpp:201-246` | legacy 单 staff+unknown clef+staff/TAB 的目标、轨道/staff/移调、`target_clef_unknown_legacy` warning（`targets.cpp:114-119`） | 公开 build 集成覆盖 with-TAB 分支且更强；no-TAB 分支（`targets.cpp:173-183`）仅单测有。M1：只精简 with-TAB 子迭代，保留 no-TAB |
| `measure_split_thin_right_edge_test.cpp:140-154` ↔ `measure_split_system_edge_test.cpp:177-224` + 本文件 `174-192` | 3px 右末线补线 5→4 框；thin 门 3px 边界 | H2 删 3px 对照 SECTION；正常路径与 3px 边界仍有覆盖 |
| `measure_split_system_edge_test.cpp:182-204` ↔ 同文件 `206-212` | 同一右侧 anchor/补线结果，仅 content.x1 2550 vs 2494 | H5 删 2494 SECTION；不改变生产分支，2494 不能复现旧基准 bug |
| `treble_clef_test.cpp:167-181` ↔ `key_signature_test.cpp:413-433`、`treble_key_cluster_header_test.cpp:235-351`、`header_cut_first_note_test.cpp:198-230` | bass clef + F 圆点对确认 / `clef==kBass`、`clef_explicit` | 三处间接依赖 bass+F 圆点检测；`treble_clef` 是唯一显式正例＋`clef_box` 包圆点断言。**保留**（M6 仅可选） |
| `key_signature_test.cpp:454-472` ↔ `treble_key_cluster_header_test.cpp:235-398` | 粘连 ♯ 簇按双竖笔对＋标准槽位分解（`decompose_sharp_cluster`，`key_match.cpp:419-509`） | 旧测试是 bass 2♯（pairs=2，从 ordinal 0）；新测试是 treble/bass 3♯（pairs=3，含续接块 first_ordinal 路径与 treble 槽表）。分支/序位表不同，**两者都保留** |
| `barline_evidence_test.cpp:110-129` ↔ `measure_m21_repeat_boundary_test.cpp:184-202` | 系统首双线反复起点 + 圆点 → RepeatStart（`detect_barlines`） | 两者均为 12/25 新回归（同一守卫/几何近似）；`barline_evidence` 另有边界反复起点、系统末 warning、双线与终止、反复起止两侧，`measure_m21` 另有 cell 按 ink 裁剪与 M21 首和弦。**都保留**，不因重叠删新测试 |
| `key_signature_test.cpp:342-385` ↔ `effective_meta_test.cpp:143-150` | mid-measure `SignatureGlyph` 的 `kKey/kClef`、`fifths=0`、低置信 0.4 | 前者测 `detect_measure_signature_glyphs` 检测（含 confidence）；后者测 `propagate_effective_meta` 对 tracks/rows 的传播/去重。检测 vs 传播，**都保留** |
| `multi_staff_track_matrix_test.cpp:187-273` ↔ `src/measure/tests/unit/test_measure_cells.cpp:322-398` | kNumber 行空 image/lines/local_box、不参与几何 | skeleton 测 `fill_measure_rows` 生成 row；measure 测消费脚本手造的 `MeasureCrop`；不同层失败面，**都保留** |
| `tail_box_evidence_test.cpp:37-80` ↔ 同文件 `94-96` | 同一 fixture/box 的保留结果与 helper 两证据 | 结果 35 格与 helper 证据在**同一输入**重叠，但 `tail_ink` 恒 false 退化只被直接正例抓到；**保留 helper 断言**（仅可改 include，不删） |
| 多个文件 `draw_bass/draw_treble/InkBox/draw_staff`（treble_clef 53-68、key_signature 45-80、header_cut_first_note 50-92、treble_key_cluster 52-134） | 合成 fixture 的模板绘制方式 | setup/代码重复，不是断言或分支重复；可未来抽 `tests/support.hpp` 助手，非本轮删除项；新测试保留独立绘图更利于回归定位 |

---

## 6. 汇总与 Top 建议

### 6.1 数量汇总（静态口径，非运行时）

| 层 | 项数 | 减少 TEST_CASE | 减少行数 | 减少静态断言宏 |
|---|---|---|---|---|
| 高置信（H1–H5，纯删 H1） | 5 | 1 | 51 | 19 |
| 高置信（H1 迁移 2 条契约后） | 5 | 1 | 49 | 17 |
| 推荐中置信（M1–M5，可选） | 5 | 0 | 27 | 13 |
| 可选 M6（建议保留） | 1 | 0 | 15 | 5 |
| 高置信（迁移口径）+ M1–M5 | 10 | 1 | 76 | 30 |
| 高置信（迁移口径）+ M1–M6 | 11 | 1 | 91 | 35 |

- 若采纳高置信（迁移 H1）：**63→62 cases、4,789→4,740 行、854→837 静态断言宏**。
- 若同时采纳推荐中置信 M1–M5：**63→62 cases、4,789→4,713 行、854→824 静态断言宏**；含 M6 则 4,698 行 / 819 宏。
- 不整文件删除；不删任何 12/25 新回归 CASE；`effective_meta`、`key_signature`、`tail_box`、`multirest` 等高风险文件的主要行为断言保留。

### 6.2 Top 建议（按性价比）

1. **先删 H4**：`systems_from_purify_test.cpp:134-136` 三条默认值断言。零增量证据最硬（输入/输出默认同值，删复制行也通过），且不会因删除丢掉任何现有检测面。
2. **删 H2**：`measure_split_thin_right_edge_test.cpp:140-154` 的 3px 对照 SECTION。normal 3px 与 thin 3px 边界已有更强/不同尺度覆盖；15 行/7 断言，风险低。
3. **删 H3**：`multi_staff_target_test.cpp:270-276` 的 violin+`target_not_bass` 重复块。同一守卫、同一 error code，保留 150-155 的 vocal 现实负例；同时清掉“注释 vocal/代码 violin”的不一致。
4. **删 H5**：`measure_split_system_edge_test.cpp:206-212` 的 2494 section。同分支不变性、非旧 bug 红例；section1 仍守 2550 旧失败面。
5. **合并 H1**：`treble_clef_test.cpp:273-291` 整 CASE 删除前，把 `meta.clef_changes[0].clef=="treble"` 与 `systems[].rows[].clef_explicit==true` 两条 JSON 契约断言迁入 `effective_meta_test` legacy JSON 段（402 已设 clef_changes）。若拒绝迁移，则保留 H1 不动。
6. **只要还想再精简**：可选 M1（with-TAB 重复迭代）与 M2（旧 page-width helper 反事实）；M3/M4/M5 属新测试自检或文案/键存在性，收益小，保守可不做。
7. **红线**：不删 `measure_m21_repeat_boundary_test`、`treble_key_cluster_header_test`、`header_cut_first_note_test`、`measure_split_staff_bands_test`、`crop_detached_bracket_test` 的任何行为断言；不删 `effective_meta`/`key_signature`/`tail_box`/`multirest` 的主要分支；`key_signature_test:387-411` 与 `key_signature_timeline_test:31-48` 的唯一覆盖不能在没有公开级替代前删除。

### 6.3 未验证项 / 局限

- 本次未构建/未运行任何测试，收益按源码区间与静态宏估算；实际运行时 assertion 数与删除后是否编译通过需实施者重配/构建验证。
- 未用 git 判断未提交文件；12/25 文件按 mtime 与 lead 提示视为新增/回归，保守处理。`barline_evidence_test` 虽未被 lead 点名，但同为 12/25 修改，按同口径保守。
- “迁移 H1 两条断言到 effective_meta”是实施建议，未改任何文件；若实施时选择纯删，应确认 legacy 顶层 `meta.clef_changes`/`clef_explicit` 的输出契约不再被要求（否则不要纯删）。
