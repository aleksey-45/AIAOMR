# writers 层只读审计（task-4）

> 范围：`include/aiaomr/writers/api.hpp`、`src/writers/**`、writers 测试；联动核对 CLI writer 装配参数与 `skeleton/measure` 公共类型消费。生产代码约 2.6k 行（不含测试 1.45k 行）。方法：只读源码逐行回读；未构建、未跑 ctest/PyGuitarPro oracle/assessment、未发网络。行号以当前工作树为准，路径相对仓库根；旧审计对照 `docs/archive/review/20261129writer_semantics_audit.md`、`docs/archive/review/20261201stupid_code_audit.md`。

## 1. ScoreDocument 装配链路（当前实现）

```text
skeleton.meta/measures + measures.cells + staff_symbols
 └─ assemble_layout (assemble.cpp:86-400)
    1. header：string_count 4..7、tuning 长度/标准调弦、tempo 120 兜底 (94-131)
    2. 显示格校验（index 严格递增、非空，133-152）；MeasureData 按 index 去重取第一份 (154-168)
    3. build_rhythm (170-178) ── rhythm.cpp:423-450
       collect_events：符干/符头→拍事件；无符干符头单列；RestData→休止 (rhythm_events.cpp:148-262)
       tab_column_page_x：x_ratio→页面 x (rhythm_events.cpp:51-58,144-146)
       align_columns：非休止事件 × TAB 列的保序 1-1 单调 DP (rhythm_align.cpp:12-76)
       build_cell_rhythm：按事件顺序累加 tick；孤儿列插在事件间；tie/音高/默认时值/休止 (rhythm.cpp:140-421)
    4. 小节线/反复/结尾/导航→GP5 与 lossy (180-271)；多小节展开、拍号/调号/反复/结尾、beats 复制 (273-365)
    5. 未匹配 MeasureData / repeat_open / 缺拍号 lossy (374-394)
 └─ write_gp5 (api.cpp:316-366)：validate (69-277)→strict 写层 (327-331)→encode_gp5 (encode.cpp:438-480)
    →先 .tmp 再 MoveFileExW/rename (345-356)；装配 lossy 的 strict 由 CLI write_stage.cpp:40-44 另拦。
```

## 2. 分级问题

### P1（可产出错误乐谱、静默丢证据或使保护失效）

- **P1-1 跨小节 tie 断链。** `previous_notes` 每次 `build_cell_rhythm` 开头清空（rhythm.cpp:205），只有 `event.tie_in && !previous_notes.empty()` 才延续（:296-303）；首拍 tie_in 落入 staff 音高分支写普通音，TAB `(n)` 因 `previous=-1` 记 `tie_dropped`（:318-334）。但 measure 把跨小节弧挂到右格 `tie_in`（measure/staff/cross_measure.cpp:241-243,259-268），validate 的 `last_fret` 也跨小节保留（api.cpp:115-116,223-229）：验证允许而装配无法产出。测试仅覆盖小节内 tie（rhythm_test.cpp:106-128）。
- **P1-2 读 `crop.time_*`（skeleton 的 dump/review 字段），小节长度双源。** skeleton 注释明确 `time_*` 不许下游据此做识别计算（skeleton/api.hpp:183-188,215-218）；writers 却用 `crop.time_beats/time_beat_type` 算 `bar_ticks` 和整小节休止（rhythm_events.cpp:140-142,243），未知时回落硬编码 3840（rhythm.cpp:143-148）；assemble 实际优先 `MeasureData.time_*`、再 `meta.time_signatures`（assemble.cpp:293-308）。二者不一致（crop 4/4、data 3/4，或 crop=0 但 meta 有拍号）时，休止拍/多小节休止/alignment 诊断按错误拍长算，事后才报 gap/overflow。`check_layers.py` 只对 measure 层做字段白名单（tools/check_layers.py:47-63,108-123），writers 越界无门禁。
- **P1-3 附点在 writers 二次几何判定，与 measure 已有关联结果不一致。** measure 已关联附点并写 `NoteHead.dotted/dot_count`、`DotMark`（measure/staff/marks/dot_scan.cpp:94-143）；writers 又以硬编码阈值（head 宽高 0.25、dx∈[-2,0.7deg]、dy≤0.8deg）重算 `confirmed_dot_count`（rhythm_events.cpp:109-132）：有符干只看重算值（:185-189），无符干双附点看 `head.dot_count`、单附点看重算（:223-228）。分叉时附点静默丢失/误判，只表现为时值错、不产生 `duration_defaulted`。旧审计 20261201:204 已点，当前仍在。
- **P1-4 tie 链在休止/空拍不清，dead 也进链。** 休止分支 `continue` 前不更新 `previous_notes`（rhythm.cpp:289-293），休止后的 tie_in/`(n)` 可接到休止前同弦音（:296-303,318-334）；validate 的 `last_fret` 同样不因 rest/kEmpty 清空（api.cpp:168-195,223-229），不拦截；dead 音会更新 `last_fret`（:230-232），可被后续 tie 当前音（旧审计 20261201:203、20261129:23；当前仍在）。无相关测试。
- **P1-5 多行 staff 坐标依赖未导出的合并，默认运行与 `--dump` 可能不同。** writers 以 `has_multi_staff_row` 判断多行并以 origin=0 还原页面 x（rhythm_events.cpp:32-49；注释把权威指到 CLI `review_page_build staff_frame_of`）。但 measure 合并要求 `!row.image.empty()`（measure/staff/symbols/staff_symbols.cpp:57-61），而 CLI 默认无 dump/review 时 `keep_crop_sub_images=false`（pipeline_stages.cpp:317；pipeline_stages.hpp:55-57）→ `rows[].image` 为空、不合并，符号只相对首 staff 行裁片（measure/api/crop_input.cpp:9-18），writers 却按已合并算，x 偏移且只读首行。根因横跨 measure/writers，需联合修。
- **P1-6 `tie_in` 是事件级、整拍套用，且无符干符头永不置 `tie_in`。** 任一 connector 的 `to_head` 命中任一 head 即置 `event.tie_in=true`（rhythm_events.cpp:190-197），随后该事件所有 TAB 音都按同弦前音标 `kTie`（rhythm.cpp:318-335）；和弦只有一声部延音时会波及其他音。无符干符头分支完全不扫 connectors（rhythm_events.cpp:206-230），该拍 tie 永远丢失；`RhythmEvent.heads` 只写不读。

### P2（契约/鲁棒性/一致性）

- **P2-1 孤儿列补拍无网格/冲突检查，且会推后后续事件；outline 与实现已漂移。** `emit_orphan` 无条件写 `kDefaultDuration=quarter`（rhythm.cpp:26,214-254），仅在 x 容差内落在休止时丢弃（:256-264）；插入后 `tick` 顺序累加（:266-276,356-357），后续 matched 事件整体后移；`bar_ticks` 仅用于诊断/多小节（:143-148,201）。outline §1.6:133-137 声称“按拍号网格补 1 拍、无拍号/冲突丢弃、code `beat_filled_for_orphan_column`”，实际代码与 spec §11:178,196 用 `column_no_head`，全仓无 `beat_filled_for_orphan_column`。1/8 等小节孤儿默认四分即 overflow。
- **P2-2 整小节/多小节休止只支持可表示为单个（附点）时值的拍号。** `whole_bar_rest` 只枚举 whole..64 的 0/1 附点（rhythm_events.cpp:275-294）：4/4、3/4、6/8 可（12/8 可用附点全音符），5/4(4800)、7/8(3360)、9/8(4320) 等不行。多小节走 lossy+空小节（rhythm.cpp:149-158）；单小节 full-bar 静默退回 `rest.kind`（rhythm_events.cpp:242-249），事后才报 gap/overflow。测试仅 4/4、3/4（rhythm_test.cpp:153-181,210-224）。
- **P2-3 空心无符干一律判全音符。** `head_duration` 中空心+有符干=二分、无符干=全（rhythm_events.cpp:83-90），无符干分支直接写 whole（:206-218）；二分符干漏检会静默写成全音符、无 `duration_defaulted`，与“不猜”不符。
- **P2-4 重复 measure index 的裁决分裂。** assemble 的 `data_by_index` 取第一份并报 `measure_data_duplicate`，消息称“读数取第一份”（assemble.cpp:154-168）；`build_rhythm` 的 `cells_by_index[cell.index()] = &cell` 后写覆盖（rhythm.cpp:432-442），beats/rests 实际取最后一个 cell。同 index 两份数据不同时拍号/多小节检查取 A、音符取 B；测试只验 lossy 与输出小节数（assemble_test.cpp:273-282）。
- **P2-5 小节线/反复结束/结尾目标缺失可静默丢。** `place_barline` 仅 target<1 报 `barline_unmatched`（assemble.cpp:194-200），但 `bar.measure<=0` 仅 warning（:206-210），target 不在 `display_indices` 时只写 map 从不消费；`close_at` 只查 `display<1`（:187-193），`repeat_close` 无对应格不报 lossy；ending 超出末格也静默（:251-266）。assemble 只校验 index 严格递增、未校验连续（:139-152）；与 `repeat_open_lost`（:374-381）不对称。
- **P2-6 `RestData` 仅在 `staff_symbols` 非空时被消费。** `collect_events` 只在 `symbols != nullptr` 时调用（rhythm.cpp:161-172），但 rests 来自独立的 `cell->rests`；API 的 `staff_symbols` 默认为空（api.hpp:206）。只给 TAB+RestData 时休止被忽略、TAB 数字不会被 `column_over_rest` 拦截而直接写成音符。生产 CLI 每格总有 StaffSymbols 对象（staff_stage.cpp:24-39），暂不显现，但 API 默认路径无保护。
- **P2-7 strict 语义与公共头文档不准确。** `api.hpp:165-166` 称 strict 对“任何 lossy（含装配降级）”返回 E_WRITE，但 `write_gp5` 只看到写层 validate 的 lossy（api.cpp:322-331）；装配 lossy 由 CLI `write_stage.cpp:40-44` 另拦，直接调用 `assemble_layout`+`write_gp5(strict)` 不会拒绝。另 `api.hpp:8-9,198-202` 称“缺音高用 staff 谱面音高…两种兜底都逐条标 lossy”，实际 staff-pitch 兜底仅 warning（rhythm.cpp:403-407），不计 lossy（与 outline:129、spec §11:181 一致），会误导 strict 预期。
- **P2-8 对齐 DP 严格 1-1、无多列合并，且无直接单测。** `align_columns` 每次匹配同时消耗 event 与 column（rhythm_align.cpp:46-50,62-67），`columns_of_event` 的 vector 实际永远 ≤1（rhythm.cpp:187-197）；若 TAB 和弦因 x 间距被拆成多列（measure `chord_gap_deg` 分组，tab_columns.cpp:66-75）而 staff 仍是一个和弦事件，多余列会变孤儿默认四分，生成额外拍。容差 0.75deg、score 1000 距离归一、跳行优先（rhythm_align.cpp:10,27,42-54,69-73）；回读回溯未发现错配（matched 继承被 prev 过滤），但无 `align_columns` 单测；隐含要求 columns 按 x 升序（measure 已排序，tab_columns.cpp:127-130）。
- **P2-9 CLI 事件/产物顺序与配置面不一致。** `write.done.lossy_reasons` 是 `{code,message}` 数组（pipeline_measure_stages.cpp:399-405），同 run 的 `run.finished.lossy_reasons` 是数量（:421-427）；`write` 子命令先 dump 后写（write_command.cpp:33-43），`run` 路径写完才 dump（pipeline_measure_stages.cpp:384-392）。`configs/` 无 writers.toml；`--tuning` 只限 0..7 个（options.cpp:157-159），MIDI 范围/严格递增、tempo/fret/transpose 范围延后到 validate（api.cpp:86-106）；`--title` 缺省回退 `--song` 且无 warning（pipeline_measure_stages.cpp:350-357）。

### P3（死代码、文档漂移、小项）

- 死代码/未用数据：`beat_from_event`（rhythm_events.cpp:265-273；声明 rhythm_internal.hpp:38）无调用；`collect_events` 的 `unknown_heads/double_dots` 出参从未读取（rhythm.cpp:167-172；rhythm_events.cpp:148-152）；`RhythmEvent.heads` 只写不读（rhythm_events.cpp:171,213）；`PlacedBeat.x` 除 orphan 诊断外不用（rhythm.cpp:70-75,220,291,356）；assemble 末尾空 measures 检查不可达（assemble.cpp:396-398）。
- 注释/文档漂移：`pipeline_measure_stages.cpp:324-325` 仍写“当前 beats 为空”，实际装配已填；`assemble.cpp:317-319` 写“展开后 beats 仍为空”，实际 rhythm 已写整小节休止（rhythm.cpp:149-151）；`encode.cpp:333-334` 注释“最低音弦 < A#2(34)”，MIDI 34 是 A#1（阈值 35 本身与 spec §5:71 一致）；旧审计路径 `src/writers/evidence/dump.cpp` 已不存在，现为 `src/writers/dump.cpp`；`rhythm_events.cpp:42-45` 把坐标权威指向 CLI review，而非 skeleton/measure 公共契约。
- 小项：`AlignedColumn.status`、`LossyReason.code` 为自由字符串；`from_json` 缺 `schema_version` 仍接受（dump.cpp:241）；`measure_data_unmatched` 对 index==0 不报（assemble.cpp:382-388）；`to_json` 对非法枚举静默回退默认名（dump.cpp:15-65）；`validate` 不检查 beat 音符数>7/文本长度，错误延后到 encode（encode.cpp:367-371,392-400）；`staff_pitch` 读 `symbols.accidentals` 而非 `NoteHead.accidental`（staff_pitch.cpp:55-70,100-101）。

## 3. 耦合、分层与可读性

- **分层本身干净（正面）**：writers 源码只 include `writers/measure/skeleton/common` 的 public 头，无跨层内部头；`score_doc` 不碰字节布局，`gp5/encode.cpp` 只依赖 writers 值类型；CLI 只编排。
- **越界判断/重复业务**：除 P1-3 的附点外，writers 还重复 skeleton 的调号/谱号/拍号传播（assemble.cpp:45-82 vs rhythm.cpp:101-136；两处 `effective_key` 对 `measure<=0`/排序处理还不一致），以及页面 x 换算（rhythm_events.cpp:32-58 vs CLI review_page_build.cpp:31-36；tab 归一化又反向依赖 measure/api/tab_columns.cpp:109-130）。skeleton 把 `box`、`multi_rest_count` 与 `time_*` 一并标成 dump/review 视图（skeleton/api.hpp:183-188），但 writers 合法需要前两者、且实际用了 `time_*`，契约需拆分。
- **重复实现/magic numbers**：`kTicksPerQuarter=960` 三处（rhythm.cpp:23、rhythm_events.cpp:18、api.cpp:22）；3840 硬编码（rhythm.cpp:147）；duration tick 三套（rhythm_events.cpp:20-30、api.cpp:60-66、encode.cpp:92-104）；deg 回落 17.0 两处（rhythm.cpp:178、rhythm_events.cpp:154）；附点几何/score 1000/容差 0.75/反复结束默认 x2 等未命名或入配置；`DurationValue/NoteKind/SlideKind` 枚举在 rhythm/validate/encode/dump 多处重复枚举。
- **大函数与隐式状态**：`assemble_layout` 315 行、`build_cell_rhythm` 282 行、`validate` 209 行，分别混合 header/结构/展开、对齐/生成/tie/兜底/诊断、header/小节/音符校验；`build_cell_rhythm` 用 lambda 捕获 `tick/previous_notes/orphan_*` 等 10+ 局部状态，`event.tie_in`、`previous_notes`、`columns` 顺序、tick 与 x 的关系都是隐式不变量。旧审计 20261201:251 已列出这三处，当前更大。
- **注释**：整体“为什么”写得较好（rhythm_events.cpp:109-132、rhythm.cpp:255-264、encode.cpp:45-69）；但存在上述漂移与跨层指代，读代码需以实现为准。

## 4. 算法/结构优化与简化清单

| 项 | 做法/依据 | 收益与风险 | 验证 |
|---|---|---|---|
| O1 拍号/小节长度单源 | assemble 先解析 effective time（data→meta），显式传给 rhythm；删 crop.time_* 读取；合并 effective_key/传播 | 修 P1-2/P2-2；调用面改动，需定 data/crop 冲突口径 | crop=0、crop≠data、5/4/7/8 全休止/多休止 |
| O2 tie 链状态机 | tie 链提升为跨小节状态（按弦 last {fret,beat kind}）；rest/kEmpty 清空；逐 head 算 tie_in；无符干也扫 connector；validate 同步 | 修 P1-1/P1-4/P1-6；改变带 tie 曲目输出，防乱连 | 跨小节/休止后/和弦局部/无符干 tie；重跑 oracle |
| O3 附点单源 | 删 `confirmed_dot_count`，直接用 `head.dot_count/dotted`；双附点走 `duration_defaulted` 带原因 | 去重复几何与 magic，修 P1-3；失去 writers 二次兜底 | measure 接受/旧判据拒绝样点；gallery staff 对拍 |
| O4 坐标契约收敛 | skeleton/measure 提供页面 x（或共享 helper），writers/review 共用；修 merge 的 `!row.image.empty()` 门槛 | 修 P1-5，去三处坐标实现；公共类型/边界变化 | 多 staff fixture 在 `--dump`/无 `--dump` 两路比 x/对齐/beat |
| O5 孤儿列网格规则 | 用解析拍号算 bar_ticks/beat 单位，按网格落位；放不下/冲突丢弃并记 lossy；统一 code 并同步 outline/spec | 行为可预期、不再推后事件；现有输出与 strict 结果会变 | 1/8、3/8、4/4 孤儿在首/中/尾、落休止、超拍 |
| O6 数据源/重复策略 | 一个 index→cell 映射供 assemble/rhythm 共用；重复 index 明确取一或报错；RestData 独立于 staff_symbols | 修 P2-4/P2-6；直接调用方语义变化 | 重复 index 取 A/B 不同 beats；仅 TAB+RestData |
| O7 拆分与门禁 | 拆 assemble（header/结构/展开）、build_cell_rhythm（align/发射/孤儿/诊断）、validate；共享 tick 常量；删 dead code；补 `align_columns` 与 P1/P2 回归 | 降隐式状态、减漂移点；重构 churn，易改坏 warning/lossy 顺序 | 先固定 warnings/lossy/alignment golden 顺序再等价重构 |

## 5. 做得好的部分

- 单向分层与依赖边界清晰：只用公共值类型；`score_doc`/`gp5` 解耦；GP5 字节细节只在 `gp5/encode.cpp`，弦号换算/调弦/音符排序均单点处理（encode.cpp:124-126,307-346,404-416）。
- 保真契约扎实：`LossyReason` 结构化 + `lossy` 汇总、layout/write 合并（write_stage.cpp:40-58）、`--strict` 写入前拒绝、写前 validate、原子写与失败清理（api.cpp:316-366）、超长文本 E_WRITE 不截断（encode.cpp:48-69,149-153,397-400,475-478）。旧审计 P0/P1 多已闭环。
- 确定性：`std::map`/排序固定顺序、note 按 GP5 弦号排序、JSON 往返与两次写 sha 断言（gp5_encode_test.cpp:240-253,341-352）、oracle 字节 sha 记录在 spec §8（gp5_format_notes.md:112-121）。
- 保守的 staff 音高：谱号未知/越界返回 nullopt（staff_pitch.cpp:85-88,105-107）；和弦任一音失败即整拍 empty 不写半截（rhythm.cpp:79-98,303-312）；`locate_fret` 最低把位、同品低音弦确定性（staff_pitch.cpp:111-129）。
- 映射完整：六种滑音 1:1（rhythm.cpp:38-54）；主分支 tie 先校验同弦同品再清 slides（:318-334）；`BeatKind/NoteKind` 在 encode 显式写 status/type，不写 `?` 占位（encode.cpp:348-419）。
- 测试对错误/损失路径覆盖广：非法文档、tie 链、重复弦、时值不符、空小节/空拍、文本上限、strict、JSON 往返、source_index、字节 header（gp5_encode_test.cpp:255-424；gp5_fidelity_test.cpp:63-193；assemble_test.cpp:161-330）；`whole_bar_rest` 已覆盖 3/4（rhythm_test.cpp:153-181）。

## 6. 重构红线

1. 改 GP5 字节布局/写序必须重跑 PyGuitarPro oracle 并说明原因；不得手改测试 sha（spec §8；gp5_encode_test.cpp:169-172,187-188）。
2. 不得放宽“不猜”：不加比例缩放、不做非网格外推、不拿剩余 tick 反推休止；孤儿/默认时值必须带 lossy。
3. 跨小节 tie 不能“整拍复制上一音”：必须按弦/品与 staff 弧证据匹配；休止、空拍、dead 不得成为 tie 前音。
4. 改/删 lossy code、strict 与原子写语义必须同步 CLI、assessment 与 spec §11 的 code 集合。
5. 不破坏 `ScoreDocument` JSON schema（schema_version=1）、枚举名与 `from_json` 兼容性；不把 writers 内部头暴露给 measure/skeleton，也不把 measure 业务判断继续搬进 writers；拆大函数前先固定现有输出顺序。

## 7. 旧结论复核与未覆盖范围

- **已修/已过时**：20261129 的装配无 lossy/strict、`--until write` 未接线、`repeat_open` 静默、顺序不校验、超长文本 E_WRITE 防护、非原子写均已闭环（见 §5）；20261201 的 3/4 整小节休止（现 rhythm_events.cpp:242-249,275-294）、休止 x（:241）、多行 evidence 平移（staff_symbols_extra.cpp:59-63）已修；`src/writers/evidence/dump.cpp` 旧路径已不存在。
- **仍存**：20261201 §3.1 的“休止不清 previous_notes”“无符干符头不查 connector、附点两套规则”仍在（见 P1-3/P1-4/P1-6）；大函数仍在（见 §3）。
- **文档需回写**：outline §1.6:130-137（孤儿网格/`beat_filled_for_orphan_column`/双附点直接不产 beat）与实现及 spec §11:168-214 分叉；`api.hpp:8-9,165-166,198-202` 的 lossy/strict 表述需按 P2-7 修正。
- **未覆盖**：未运行构建/ctest/PyGuitarPro oracle/assessment，实际失败率与真实曲目影响面（跨小节 tie、多行 staff、奇数拍休止、孤儿列、附点分叉出现频率）未统计；未逐行审 `staff_pitch_test.cpp`；未深入 CLI 除 writer 接线与事件 schema 外的路径；未做 GP5 字节的额外 oracle 验证。
