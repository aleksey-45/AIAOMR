# writers / assemble / common(review_write) 测试删除审阅

## 1. 口径 / 范围 / 快照

- **角色**：只读测试审阅员。未修改/删除测试或源码，未构建、未运行测试，未做 git 写操作；只写本报告。
- **范围**：`src/writers/tests` 的 4 个含 case 的 `.cpp`（25 cases）、`src/assemble/tests` 的 12 个含 case 的 `.cpp`（71 cases）、`src/common/tests/unit/review_write_test.cpp`（4 cases），共 **17 文件 / 100 cases / 6,298 行**。两个 `test_main.cpp` 仅 Catch main，不计。
- **快照**：2026-12-25 16:37 +08:00；`HEAD=7ade3e72a528a56d6a019c7786ab3a76f6a81f03`。审阅前 `git status --short -- src/writers/tests src/assemble/tests src/common/tests` 无输出，17 个目标文件在此快照均无未提交改动；下列行号以此为准。
  - SHA256 前 8 位：writers：`gp7_test.cpp BC3FDB7D`、`musicxml_test.cpp 59C27AB4`、`validate_tie_test.cpp C535E47D`、`write_score_test.cpp C25F8D8A`；assemble：`assemble_rhythm_order_test.cpp AEF7D562`、`assemble_test.cpp F1A8B277`、`effective_meta_dump_test.cpp D7D2232E`、`rhythm_slide_pair_test.cpp C299A0F0`、`rhythm_test.cpp 452FC3EA`、`rhythm_tie_test.cpp 723FDD22`、`staff_pitch_test.cpp 44E934E9`、`track_assembly_test.cpp C73195D9`、`track_model_test.cpp 535C0304`、`track_rows_test.cpp 6621A10F`、`treble_clef_test.cpp 1E82E6C2`、`validate_score_test.cpp F07413F3`；common：`review_write_test.cpp E16C2394`。
  - 工作树其它未提交改动集中在 cli/measure/purify/skeleton；`cli/tests/api/review_publish_test.cpp` 为已修改、`review_all_rows_test.cpp` 为新增。它们只在交叉覆盖对照中引用，**不建议改/删这些当前工作树测试**；本报告保守依赖其现存覆盖。
- **统计口径**：「行」为物理行（含注释/空行）；「断言行」为源码中含 `CHECK`/`CHECK_FALSE`/`REQUIRE`/`REQUIRE_FALSE` 的行。循环、`SECTION` 多路径和带断言的 helper 会使 Catch2 运行时断言数大于源码行数。AGENTS.md 记录的历史基线（本次未重跑）为 writers 401 / assemble 1265 / common 25，共 1,691 次运行断言；下表只按**源码断言行**估减，避免把循环放大计入。

| 套件 | 文件 | cases | 物理行 | 断言源码行 | AGENTS 记录运行断言（未重跑） |
|---|---:|---:|---:|---:|---:|
| writers | 4 | 25 | 1,592 | 397 | 401 |
| assemble | 12 | 71 | 4,610 | 972 | 1,265 |
| common `review_write` | 1 | 4 | 96 | 25 | 25 |
| 合计 | 17 | 100 | 6,298 | 1,394 | 1,691 |

- **标准**：AGENTS.md §2.1（只守真实行为；不测常量/名称映射/默认值表/平凡 helper/内部中间步骤/旧兼容重复；保留真实回归、输出/序列化、strict/lossy、安全、边界）与 §2.7（删前先问“没有它，哪个已观察到的失败会回来”）；沿用同目录 `principles.md` 的 delta coverage、测行为不测实现、Lazy/Duplicate 只作合并信号、不按测试数量/长 setup 删真实算法。`f32acc1d` 已删的 recognition dump 确定性、profile schema 默认值、config 全键表不在本次范围，未重复计入。
- **每项建议同时回答**：删的是什么断言、当前谁已等价覆盖、删后哪类生产错误会漏检。判不准的归入中置信或保留，不假装零风险。

---

## 2. 高置信可删 / 可精简

> 结论先行：高置信项含 **1 个整 TEST_CASE** 与若干断言块，共约 **−1 case / −62 行 / −39 断言行**。删除后约 99 cases / 6,236 行 / 1,355 断言行。没有靠删真实算法、strict/lossy、序列化或错误路径来凑数。

| # | 位置（当前行号） | 测试 / 断言摘要与动作 | 类别 | 已有等价覆盖（删后谁抓） | 删除风险与保留条件 | 预计减少 |
|---|---|---|---|---|---|---|
| H1 | `src/common/tests/unit/review_write_test.cpp:52-60` | **整删 TEST_CASE**「A9: annotations=false 只写 PNG，不写 annotations.json」：`ReviewWriteOptions{true,false}`、`pages==1`、PNG 存在、无 `annotations.json`。 | 跨套件重复（整 case） | `src/cli/tests/api/review_publish_test.cpp:72-86` 经 `write_single_measure_review`（`review_page.cpp:94` 调同一个 `common::write_review(..., {true,false})`）断言同样三件事；common 例中的 1 个 `measure` item 在该分支不写 annotations（只可能影响未断言的 PNG 像素），不增加可观察契约覆盖。 | **低**。若 `write_review` 的 images-only 分支坏掉（漏 PNG 或误写 annotations），CLI 例同样会红；只有“CLI wrapper 以后绕开 write_review”才会失去直接保护。前提：保留当前已修改的 `review_publish_test.cpp`，不删 CLI 例。 | **1 case / −9 行 / −4 断言行** |
| H2 | `src/common/tests/unit/review_write_test.cpp:41` | 删 `CHECK(written.value().total_ms == 0.0)`（images=false）。 | 默认值 / 派生统计断言 | `pages==0` 与 `CHECK_FALSE(exists(png))` 已证明没有渲染；`total_ms=0.0` 只是 `ReviewRenderStats` 初值，失败不会有独立生产表现。 | 很低。若以后把渲染耗时统计提前初始化，此条会误报而非抓 bug。保留 `pages==0`、无 PNG、annotations JSON 内容断言。 | 0 case / −1 行 / −1 断言行 |
| H3 | `src/assemble/tests/unit/track_model_test.cpp:292-297` | 删 6 条平凡 helper / 常量映射断言：`pitch_midi(E,0,2)==40`、默认 `Pitch{}` 合法、两个非法 MIDI、`parse_pitch_step("C")`、`parse_pitch_step("H")`。 | 平凡工具 / 名称映射 / 常量 | 实现在 `include/aiaomr/common/pitch.hpp:42-70,92-104` 是内联 switch/线性查表；`pitch_valid` 还被 tracks validate / json parse 多处用于真实拒绝（`tracks/validate.cpp:487,560,643`，`dump.cpp:605`）。删后不影响任何产品不变量。**保留 299-344 的 `pitch_from_midi` 调号感知拼写与 MIDI 边界**。 | 很低。仅失去“这个查表枚举本身”的直接断言；真实模型拼写仍由 299-344 与 `track_assembly_test:224-232` 等锁。 | 0 case / −6 行 / −6 断言行 |
| H4 | `src/assemble/tests/unit/track_assembly_test.cpp:386-406` | 删 TEST_CASE 内第 2 个 `SECTION`「旧单轨装配后 canonical target-only 校验与 legacy 校验一致」：剥掉 tracks/target 后比较 errors/warnings/incomplete/lossy code+message。**保留**同 case 的 366-385「目标轨在系统缺席硬错误」。 | 旧路径等价重复（弱断言块） | `track_model_test.cpp:654-702` 用更强的 legacy 样例（时值缺口、空小节、kEmpty）比 same fields，且逐项锁 code/message；本段实测文档是 4 个正常四分音，errors/warnings/incomplete/lossy 预期全空，loop 基本 0 轮，只检查“两边都为空”。 | 低。删的是“全空 == 全空”的弱 parity；`track_model` 那条仍能抓旧/新 validator 的 warnings/lossy 不一致。若未来替换 `track_model` 的 legacy 样例需保留等价对照。 | 0 case / −21 行 / −7 断言行（循环运行数另计） |
| H5 | `src/assemble/tests/unit/effective_meta_dump_test.cpp:173-183, 205-211` | 删两段“全量相等后再逐字段回查”：① 173-183 roundtrip 的 11 条 key/key_changes/clef/measure/roundtrip rewrite 断言；② 205-208 从 dump 文件 JSON 再查 4 字段 + 209-211 再 `from_json`/校验。**保留** 171 校验、184 `to_json(roundtrip)==json`、200-203 文件存在/解析/`parsed_file==to_json(document)`。 | Duplicate/Lazy 断言（同一对象逐字段） | 173-183 的每个字段都在 v2 `tracks/measures` JSON 中，`to_json(roundtrip)==json` 已覆盖全部丢失/错值；205-208 被 203 的整 JSON 相等覆盖；209-211 的 roundtrip 与 case 125 相同数据重复。若对应字段丢失，184/203 必红。 | **低**。只损失失败定位粒度（整 JSON diff 代替字段名）；若偏好清晰报错，可每组保留 2-3 条代表，表内按全删计。dump 路径/文件契约（187 case）与 JSON 结构断言（125 case）均保留。 | 0 case / −18 行 / −17 断言行 |
| H6 | `src/assemble/tests/unit/treble_clef_test.cpp:199-202` | 删“未知谱号字面量 `soprano` 被 `from_json` 拒绝”4 行 / 1 断言。 | 重复错误路径 | `track_model_test.cpp:741-747`「未知 key/clef 枚举」已用 `alto` 覆盖 `from_json` 对 measure staff 与 track staff 两处 clef 枚举的拒绝；同走 `clef_from_name`（`dump.cpp:560-568`）。 | 很低。若未来只允许 `soprano` 却拒绝 `alto` 属人为特判，风险可忽略；treble 合法值往返由 185-197 保留。 | 0 case / −4 行 / −1 断言行 |
| H7 | `src/assemble/tests/unit/rhythm_slide_pair_test.cpp:361` | 删重复的 `CHECK(has_slide(*origin_low, kLegatoSlideTo))`；358 已对同一 `origin_low`、同一对象、无中间修改断言过一次。 | 逐字 Duplicate Assert | 358 已覆盖；359-360 只查 slurs.empty 与 `origin_high->slides.empty()`，不改 `origin_low`。 | 几乎为零。保留 358、360、362。 | 0 case / −1 行 / −1 断言行 |
| H8 | `src/writers/tests/unit/write_score_test.cpp:71` | 删 `CHECK(has_lossy_code(merged.write.lossy_reasons, "column_no_head"))`。 | Duplicate Assert（传递重复） | 68 已断言 layout 有 `column_no_head`，70 已断言 write 与 layout reasons 完全相同；71 必真。保留 69 `write.lossy`、72 无 `empty_measure`。 | 几乎为零。 | 0 case / −1 行 / −1 断言行 |
| H9 | `src/writers/tests/unit/musicxml_test.cpp:843` | 删 `CHECK(m2.find("<staves>") == std::string::npos)`；保留 844-849 的 m2 key/clef 变化断言。 | 跨段重复断言 | 同文件 451 已断言两小节双谱表 XML 中 `<staves>2</staves>` 只出现 1 次；`write_attributes` 的 first_measure 判定同一路径（`musicxml.cpp:185-186`）。 | 很低。若只对“第二小节改调号/谱号”错误重发 `<staves>`，451 的简单换调样例仍会红。 | 0 case / −1 行 / −1 断言行 |

**高置信合计**：**−1 case / −62 行 / −39 断言行**（H1 9/4、H2 1/1、H3 6/6、H4 21/7、H5 18/17、H6 4/1、H7 1/1、H8 1/1、H9 1/1）。删除 H3 时顺手清理不需要的 helper 断言，不动 `pitch_from_midi` 段；删除 H1 后不要顺手删 CLI 的 `review_publish`。H5 若执行，先确认 184/203 的整 JSON 相等仍在；H4 若执行，先确认 `track_model_test:654-702` 的强 parity 仍在。

---

## 3. 中置信 / 可精简（改结构、迁断言或保留 2-3 条代表，不裸删行为）

| # | 位置（当前行号） | 摘要与建议动作 | 类别 | 证据与判断 | 风险 | 预计减少 |
|---|---|---|---|---|---|---|
| M1 | `src/assemble/tests/unit/staff_pitch_test.cpp:125-149` | 整 case「临时记号在小节内延续到同位置后续符头」与 151-188 的「临时号按时间序延续/♮取消/再♯覆盖/小节线回 key」高度重叠；建议**先把 1 条同 `cx` 的保序延续断言迁入 151-188**，再删本 case。 | 合并 / 算法分支重复（中置信整 case） | 151-188 用 7 个同位置 A4、乱序下标、显式♯/♮及 key reset，覆盖“显式号 carry、♮覆盖、再♯、回 key”；本 case 是 3 个同位置 A4 的简化版。唯一增量是 `cx` 全相等时 `stable_sort` 的 `left < right` 兜底（`staff_pitch.cpp:121-131`）与默认无 `cx` 输入；这是退化输入，真实产品 notehead 多有 `cx`。 | **中**。不迁断言直接删会丢失“同拍同 cx 同位置”的稳定顺序分支；若认为该退化输入无需单独守，可直接删（−25 行/−6 断言）。建议迁 1 条后删，保留算法总体覆盖。 | 迁后约 **−1 case / −20–24 行 / 净 −5 断言行** |
| M2 | `src/assemble/tests/unit/rhythm_test.cpp:268-282, 284-305` | 把两条 dot 优先级回归合并为一个 TEST_CASE 的两个 `SECTION`：`dot_count=1` 且无 `DotMark` → Eighth+dotted；`dot_count=0` 且有过期 `DotMark` → Eighth+非 dotted。**两组断言全保留**。 | 测试气味（相似 fixture / 成对回归） | 两者守不同生产分支：前者防忽略 measure 的 `dot_count`，后者防重算几何覆盖。合并不是删行为，共享 skeleton/symbols/measures 的重复建 fixture。 | 低；只是合并结构，失败时仍按 SECTION 区分。若团队偏好成对 case 可读性，可不动。 | 约 **−1 case / −8–10 行 / 0 断言** |
| M3 | `src/assemble/tests/unit/rhythm_slide_pair_test.cpp:160-185, 187-206` | 把 legato pair 与 shift pair 两条几乎相同的 setup 合成一个 case 的两个 SECTION，分别保留 `kLegatoSlideTo`/`kShiftSlideTo` 及 origin/dest/slur 空断言。 | 测试气味（重复 setup） | 两 kind 是不同语义枚举和输出位，必须都测；但 skeleton/symbols/columns 只差 `pair_slide(..., true/false)`。不改变断言与覆盖。 | 低；合并时别误共享一个 symbols。（H7 的 361 重复单独删。） | 约 **−1 case / −12–14 行 / 0 断言** |
| M4 | `src/assemble/tests/unit/track_rows_test.cpp:336-340, 815-816, 838` | 删三处循环/选择里的重复断言：① 336-340 的 `vocal_only` 校验块（all 三轨 331-335 已先验证 errors/lossy 空，缺省 target 326-329 也验证过）；② 815-816 循环内 `has_value`+`midi` 已被 818-825 四条完整 `Pitch` 相等覆盖（循环仍保留 tab/string/fret/kind 检查）；③ 838 的 `written_pitch->midi==40` 已被 837 完整 `Pitch` 相等覆盖。 | Lazy/Duplicate 断言（循环扇出） | ① 选择 all 时已含 vocal，验证聚合会报非目标 lossy（对照 `track_model_test:643-647`）；② 完整 Pitch 含 midi；③ 同。删的是聚合重复与字段重复，行为断言仍在。 | **低-中**。① 若以后 validator 改成“仅 selected 才报错”的非单调行为，all 空不再蕴含 vocal 空；当前实现按 selected 聚合。②/③纯字段重复，风险低。循环省下的运行断言比源码行多（815-816 各 4 次、838 4 次）。 | **−8 行 / −5 断言行**（总计运行断言约减 14 次，源码行口径外多 9 次） |
| M5 | `src/assemble/tests/unit/track_model_test.cpp:387-396` | 在 406 `to_json(roundtrip)==json` 前删 canonical 字段回查（presence/staves/program/key/pitch/piano staff 等 9 条）；**必须保留 398-404 的旧投影重建断言**（v2 JSON 不含 projection，406 覆盖不到）与 385-386 校验/tracks 数。 | Duplicate 字段回查（中置信） | 387-396 的字段都在 v2 `tracks` JSON 中，相等即覆盖；398-404 是 `from_json` 重建 legacy projection，独立行为，**不可当重复删**。 | 低；只损失单字段失败定位。若愿保留代表，可留 389/390/394 等；表按全删计。 | 约 **−10 行 / −9 断言行** |
| M6 | `src/assemble/tests/unit/track_model_test.cpp:64-75` | 可选：删除 fixture helper `sync_target_projection` 内 3 条 `REQUIRE`（target 有值、target 非空、target staff 在范围）。 | fixture 自检（§2.1 明确不写 fixture 数据自检） | 这些断言只证明测试夹具 `canonical_document()` 拼得对，不经过任何产品行为；后续 `sync_target_projection` 的赋值/测试断言才覆盖产品。 | 很低；若夹具自己写坏会从清晰 REQUIRE 变成后面赋值/断言失败或解引用错误，属测试维护代价，不影响产品保护。 | −3 行 / −3 断言行（运行重复随调用次数放大） |
| M7 | `src/writers/tests/unit/gp7_test.cpp:204-214` | 低优先：零 slur 的负例 case 可并入首例 `133-157` 作第二个 SECTION，保留“无 slur 文档不写 `<Legato>`/`Hopo`”断言；不建议裸删。 | 默认负例合并信号（中置信） | 159/216 的 disjoint/grouped 已覆盖“某些未连拍无 Legato”，但**整篇零 slur**路径仅此 case；若 writer 对空 slur 列表误写 Legato，其它 slur 用例因 `count_of` 预期会失败，但无法覆盖“只空表特判”的怪 bug。 | 低-中；保留零 slur 文档即可，无需为行数整删。若团队判定风险极低可删，但我不放高置信。 | 并入约 **−1 case / −8–9 行 / 0 断言** |

**中置信合计**：全部执行（含 M1 迁断言、M2/M3/M7 合并、M5/M6 可选项）约 **−4 cases / −75 行 / −22 断言行**；合并/迁移行数为约数。只取优先级较高的 M1–M4 约 **−3 cases / −54 行 / −10 断言行**。M5/M6 是可选精修；M7 可保留不动。中置信项均不应在未迁断言/未保留另一分支时直接裸删整块行为。

---

## 4. 明确保留、容易误删的项（及理由）

1. **`write_score_test.cpp:54-84`（空 staff_symbols）与 `86-141`（LayoutResult 重载）全保留（仅删 H8 一行）。** 54 是 `write_score` 入口唯一走“空 staff symbols→4 列默认兜底→装配 `column_no_head`→strict 拒绝不落盘”的路径；虽然 `rhythm_test:332-361` 断言了默认四分时值，`write_score` 入口与 strict 是独立失败面。86 是唯一覆盖“装配 lossy + 写层 lossy 合并顺序、装配有损 strict、写层有损 strict、`write_score(layout)` 与直接 `write_gp7` 字节一致”的测试；CLI A5 两例都断言 `layout.lossy_reasons.empty()`（`a5_write_score_contract_test.cpp:75,128`），**没有测装配 lossy 合并**，不能替代。
2. **`common/tests/unit/review_write_test.cpp:35-50, 62-96` 的 case 1/3/4 全留。** 35-50 是 `images=false` 只写 annotations 的唯一直接层覆盖（purify dump 只间接用 `{false,true}`，未断言 `pages==0`/无 PNG/JSON layer+item 内容）。62-72 未知 kind 先报错且目标目录不生成，是 fail-before-write 的唯一负例。74-96 的故障注入看似与 CLI `review_publish_test.cpp:44-70` 重复，但 CLI 的 `write_page_review`/`write_single_measure_review` 先自行 `create_directories`（`review_page.cpp:86-91,144-149`），文件占位时在 CLI 层即失败，**并未进入** common 的 `create_directories` 失败分支（`review_annotations.cpp:26-31`）或 `cv::imwrite` PNG 失败分支（51-54）；两处分支不同，都保留。
3. **`validate_tie_test.cpp:86-196` 两 case / 8 SECTION 全保留。** 它测 raw `ScoreDocument` 经 `write_gp7` 的 tie 模型校验、`E_WRITE` 及不落盘；`rhythm_tie_test.cpp` 测 assembly 对坏 tie 的降级（改 `kNormal` + `tie_dropped`）。两条链路不同：raw/from_json/CLI 读入的文档仍可带非法 tie，写层必须拒；assembly 正确时不该接收这些 invalid tie。`after_rest/dead/empty/fret_mismatch/skip_beat` 是 validator 状态机不同前驱分支，不能缩成只测一个；连续/跨小节/和弦局部 tie 是正例，也别删。
4. **`track_model_test.cpp:347-407, 409-464, 466-756` 保留主体。** v2 多轨往返、v1/缺 `schema_version` 迁移、目标/缺席/对齐/交叉校验、写轨选择、坏 JSON 都是外部 `score_doc.json`（`write_command.cpp:25` 仍 `from_json`）与公开校验 API 的契约；v1 不是“已被端到端替代的旧兼容重复”，CLI 没有 v1 端到端。特别注意 398-404 的旧投影重建断言：v2 JSON 的 `header` 只写 title/artist/tabber/tempo（`dump.cpp:299-303`），不含 target 投影，`to_json(roundtrip)==json` 覆盖不到它们，不能当 M5 一起删。
5. **`assemble_test.cpp:63-129` 默认调弦与多小节展开/谱号传播保留。** 默认调弦 `{28,33,38,43}` 虽是常量，但它是无 tuning metadata 时的产品兜底地基与 warning，属音乐输出而非 config 默认值表；本文件 84 行是唯一直接断言“未给 tuning 仍落默认调弦并告警”的位置。crop 时间忽略旧 `time_beats=4` 的 308-350 是真实回归，保留。
6. **`rhythm_test.cpp:247-266, 332-401, 403-447` 保留，勿因与 assemble/write_score 相似删。** 332 的默认四分列虽与 `write_score_test:54`、`assemble_rhythm_order_test` 相邻，但 `write_score_test:54` **没有断言 duration==Quarter**，只断言 4 拍数量；332 的 `duration==Quarter` + alignment defaulted/matched 是独有增量。403（不补猜休止拍）、425（`measure<=0` 的 key_change 忽略）、363（staff 音高定位弦品）、307（双附点显式 lossy）都是边界/负例；`rhythm_tie_test.cpp` 7 例全部保留。
7. **`staff_pitch_test.cpp:69-123, 151-297` 保留；只把 125-149 作为 M1 候选。** 这是低层真实几何/音高算法：线/间/加线、调号与临时号时间序、和弦重弦分配、最低把位；不能因直接调 `detail::*` 就当 helper 测试删。treble 基音与临时号（234-266）、同拍和弦（268-297）都无等价覆盖（track_rows 只覆盖部分集成样例）。同文件 190-232 的“异 staff”尾部（228-231）其实是拿全新 `StaffSymbols` 再调一次，名不副实；但成本小、断言仍验新小节/独立集合行为，保留不删。
8. **`musicxml_test.cpp` 15 cases 保留（仅 H9 一行）。** MusicXML 有意不复用 `validate_score`（`musicxml_plan.cpp:11-15`）：非法 slur 按 lossy 跳过、缺席小节写整小节休止、空 staff 只 warning、unknown key/clef 写层策略；这些与 assemble model error 不是重复。868 行/大量精确 XML 断言是用户可见格式与序列化契约（repeat/ending/barline、导航六种、tempo、逐 staff key/clef、tie/slur、voice/backup/forward、strict 不落盘），不能按长 setup 删；导航六种映射虽是枚举表，但落的是 MusicXML 标签/词与 sound 属性，属输出协议。
9. **`gp7_test.cpp` 6 cases 全保留（204-214 仅可选合并）。** slur Legato 链（起点/中间/终点、相邻合并、重叠 OR 合并+lossy、端点 voice 过滤、strict）、GPIF 元素顺序、key 冲突取首 key/相同 key 不冲突/major 冲突/fifths 越界 `E_WRITE` 都是真实写层算法与输出契约；`no_slur` 是不建议裸删的零 slur 负例，只可并入首例。
10. **`track_assembly_test.cpp:169-385, 409-450` 与 `track_rows_test.cpp:197-850` 5 cases 全保留（仅 H4/M4 局部）。** 多行 target 非首轨装配、非目标占位/缺席不重排、frame-local rest 对齐 bug 回归（451-528）、T23 逐格生效 clef/key 与 unknown→known、CP5 临时号作用域（714-850）都是 T18B-Consumer 接线独有；每 case 长 fixture 是接线复杂度，不是可删理由。`track_assembly` 目标缺席硬错误（366-385）和 TAB/谱面音高不一致 warning 不 lossy（409-450）也保留。
11. **`effective_meta_dump_test.cpp:125-185, 187-213` 两 case 保留。** 125 锁每小节生效 clef/key 的 JSON 形状/校验；187 是 `assemble::dump` 写 `score_doc.json` 路径与文件的唯一直接测试（CLI `write_command` 的 dump 接线未在单测断言实际 score_doc 文件）。H5 只删内部重复回查，不删 dump case 或 JSON 结构。
12. **`rhythm_slide_pair_test.cpp` 其余 7 cases 保留。** 目标校验失败五种 drop+`slide_dropped`、和弦局部/歧义、tie 优先清 slides、staff-only 无 TAB 路径都属真实 slide 边界与降级；160/187 仅可 M3 合并，208 单侧 in/out 保留，383 tie 优先、409-458 staff 路径保留。
13. **`validate_score_test.cpp` 3 cases 与 `assemble_rhythm_order_test.cpp` 1 case 保留。** 42-57 锁“model 合法但只超 writer 表示范围（string_count/tuning/fret/tempo/repeat_*）时 validate_score 不报错”，是 assemble 与 writer 的职责边界，不因“只测不报错/像默认值”删；59-70 /72-84 是公开校验错误的顺序/文案与 slur 范围。`assemble_rhythm_order_test` 的孤儿列 x 交错、休止丢数字顺序、alignment matched/defaulted/dropped 与 lossy 顺序，`rhythm_test:332-361` 只覆盖单列 defaulted 计数，不能替代。

---

## 5. 跨套件重复覆盖对照

| 行为 | 本范围 / 相邻套件的覆盖 | 判断与动作 |
|---|---|---|
| review 只写 PNG、不写 annotations.json | common `review_write_test.cpp:52-60`（直接 `{true,false}`） vs CLI `review_publish_test.cpp:72-86`（`write_single_measure_review` → 同一 `write_review`） | **真重复**；删 common 整 case H1，CLI 例为唯一保留覆盖（当前已修改文件不改）。 |
| `write_review` 故障注入（目录/PNG 写失败） | common `74-96` vs CLI `review_publish_test.cpp:44-70` | **看似重复，实则不同**：CLI 先建目录再调 common，失败在 CLI 包装的 `create_directories`；common 的 stage_dir/PNG 分支未被 CLI 走到。保留。 |
| legacy 与 canonical 校验 warnings/lossy 等价 | `track_model_test.cpp:654-702`（非空 gap/empty/incomplete 实例） vs `track_assembly_test.cpp:386-406`（实际装配全空实例） | **重复且后者更弱**；删 H4 后者 section，保留前者。 |
| 未知 clef 枚举被 `from_json` 拒绝 | `track_model_test.cpp:741-747`（`alto`，两位置） vs `treble_clef_test.cpp:199-202`（`soprano`） | **重复**；删 H6 的 treble 段，track_model 保留。 |
| 装配 lossy / 写层损失 / strict / 字节 | `write_score_test.cpp:86-141`、`write_score_test:54-84` vs CLI `a5_write_score_contract_test.cpp:48-151`、`write_stage_test.cpp:50-101` | **不是替代关系**：A5 两个 case 的 layout 均无 lossy（75、128），仅覆盖写层 lossy / CLI wrapper 等价；`write_score_test:86` 才跑装配 `column_no_head`、装配+写层双侧与顺序、`write_score(layout)` vs `write_gp7` 原始字节。保留两套；A5 标题“装配+写层双侧有损”与断言不符（旁证，不在本次修改范围）。 |
| tie 状态机 | `rhythm_tie_test.cpp:153-358`（assembly 降级 `tie_dropped`） vs `validate_tie_test.cpp:86-196`（write 对 raw invalid tie `E_WRITE` 不落盘） | **不同失败面**：一个保护装配输出合法，一个保护外来文档不进 GP7。两者都保留。 |
| 结构记号/导航/调号/拍号 | `assemble_test.cpp:87-129,210-306`（模型字段/装配 lossy） vs `musicxml_test.cpp:603-850`（XML barline/ending/repeat/导航/tempo/逐 staff key/clef 写出） | **不同层**：模型保留不写 lossy vs 写层具体 XML 输出与 lossy skip；不是重复。均保留。 |
| 逐格生效 clef/key | `track_rows_test.cpp:530-712`（由 rows 装配生成 canonical 生效曲线+写谱拼写） vs `effective_meta_dump_test.cpp:125-213`（手工模型校验/JSON/dump 往返） vs `track_assembly_test.cpp:254-362`（多行 target/非目标元数据接线） | **同一模型字段，三种来源/失败面**：分别抓组装接线、序列化和目标投影。保留三处，只 trim H5 内部重复。 |
| GP7 key/格式范围 | `validate_score_test.cpp:42-57`（model 不管 writer 范围） vs `gp7_test.cpp:326-386`（key 冲突 lossy/strict、fifths>7 `E_WRITE`） vs `musicxml_test.cpp:852-868`（unknown key/clef XML 行为） | **职责分工**，不可互删；验证“model 合法、writer 按各自格式拒/降级”。 |
| 空小节 / kEmpty / slur 错模型 | `validate_score_test.cpp:72-84`、`validate_tie_test`（model error） vs `musicxml_test.cpp:202-236,270-316,549-600`（lossy 或 warning + 可写） | MusicXML 有意与 `validate_score` 不同（`musicxml_plan.cpp:11-15`），非重复；两边都保留。 |
| 默认四分 TAB 列 / orphan 列 | `rhythm_test.cpp:332-361` vs `assemble_rhythm_order_test.cpp:40-141` vs `write_score_test.cpp:54-84` | 分别覆盖 alignment 状态、孤儿顺序/over-rest lossy、write_score 入口/严格拒绝。332 的 duration Quarter 不在 54，不能互删。 |
| 列帧 / 行帧 review | 新增 `cli/tests/api/review_all_rows_test.cpp`（review 逐行 render） vs `track_rows_test.cpp:451-528`（assembly rest 用 row-local frame） | 不同层，非重复；新增 CLI 测试按工作树保守保留。 |

**结论**：真正的跨套件重复集中在 review PNG-only 小 case、legacy 校验 parity 的弱 section、未知 clef 枚举三条；其余“看起来重复”多为“低层算法 / 装配接线 / 序列化 / 写出协议 / CLI 包装”的不同失败面。本范围不缺真实行为测试，主要冗余在**断言回查和 fixture**。

---

## 6. 汇总与 Top 建议

- **起始**（快照 16:37）：17 文件 / **100 cases** / **6,298 行** / **1,394 断言源码行**（历史运行断言 1,691，本次未运行）。
- **高置信全执行**：**−1 case / −62 行 / −39 断言源码行** → 约 **99 cases / 6,236 行 / 1,355 断言行**（行 −1.0%，断言源码行 −2.8%）。
- **若再取全部中置信（含 4 个合并/迁移 case，行数为约数）**：再约 **−4 cases / −75 行 / −22 断言行** → 合计约 **95 cases / 6,161 行 / 1,333 断言行**。只取 M1–M4 约 −3 cases / −54 行 / −10 断言。建议不要为了 cases 数把中置信强删成无可替断言。
- **未纳入高置信整删的项**：MusicXML 15 cases、GP7 6 cases（仅可选合并 1 个零 slur 负例）、rhythm/tie 20 cases、track_rows 5 cases 的真实算法/集成/结构/错误/安全问题；staff_pitch 仅 1 个重叠 case 放中置信，其余 6 个算法 case 明确保留。长 setup 与断言多不等于低价值。
- **未执行验证**：只读审阅，未构建/未跑测试；删除后需按 AGENTS 重配再跑相关 `writers_tests`/`assemble_tests`/`common_tests`（以及保留的 CLI review 测试），并同步 AGENTS 测试计数（若执行删除）。本报告只写 `build/tmp/test_deletion_review/writers_assemble.md`。

**Top 优先级（性价比）**

1. **先删 H1 + H2**：`common/tests/unit/review_write_test.cpp:52-60` 整 case（有 CLI 同一 `write_review` 调用等价覆盖）与同文件 `41` 的 `total_ms==0.0` 默认统计；这是唯一干净整 case，风险最低。
2. **再做 H5 + H4**：`effective_meta_dump_test.cpp:173-183,205-211` 17 条“全量 JSON 相等之后再逐字段回查”与 `track_assembly_test.cpp:386-406` 弱 legacy parity section；前者收益最大（−17 断言），后者−21 行。务必保留 dump 文件/JSON 结构、`to_json(roundtrip)==json`、`track_model` 强 parity 与 398-404 投影断言。
3. **顺手删低价值单条**：`track_model_test:292-297` 平凡 pitch helper、`treble_clef:199-202` 重复未知 clef、`rhythm_slide_pair:361`、`write_score:71`、`musicxml:843`；这些合起来 −13 行/−10 断言，且不删任何行为分支。
4. **中置信首选 M1 + M4 + M5**：`staff_pitch:125-149` 迁一条同 cx 断言后合并（−1 case/约 −20 行），`track_rows:336-340,815-816,838` 去聚合/完整 Pitch 重复（−8 行），`track_model:387-396` 在 equality 之后去 canonical 回查（−10 行）但 **398-404 必须保留**。
5. **不建议本范围整 case 大砍**：`musicxml`、`gp7`、`rhythm_tie`、`track_rows`、`track_assembly` 主体与 `validate_score`/`validate_tie` 均守真实输出/边界/回归；剩余收益主要来自断言回查，没必要为指标牺牲行为保护。
