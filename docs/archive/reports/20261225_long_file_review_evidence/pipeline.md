# pipeline 组长文件审阅报告（当前工作树）

> 性质：只读架构审阅。未修改任何源码、未构建、未运行测试、未做写 Git 操作；本文件是唯一写入物。
> 范围：当前工作树中官方口径超过 500 行的 16 个 C++ 非测试文件（含后来补入的 3 个同域文件）。
> 口径：行数一律为 `len(Path(f).read_text(encoding='utf-8').splitlines())`，不是去空行口径；去空行数仅在个别处作参考。档位取自 [file_size_tiers.py](<E:/Workspace/AIAOMR/tools/file_size_tiers.py>)。
> 结论仅针对 2026-12-25 本次工作树；工作树有未提交改动（本组 16 个文件里 6 个有 diff），后续合入/继续修改后应重看。
> 判定背景：[20261221_file_merge_plan.md](<E:/Workspace/AIAOMR/docs/archive/plan/20261221_file_merge_plan.md>) §2.1：先一句话说清职责；需要“还有/顺便”串互不相干的事才是混装；一句话自然、改动集中、只是到档线就诚实改档；边界独立性（稳定共享协议、多调用方、可独立测试）才配独立文件；不要按行数驱动拆。

## 0. 总判断

- **没有文件达到“必须拆”**：未发现因混装多个互不相干职责而导致修改必须同步三四个文件、或必须拆才能正确演化的结构问题。下面所有“可拆/回并”都是结构整理建议，不是正确性缺陷。
- **1 个优先处理：`signature_helpers.cpp`** —— 两组函数互不调用、各只有一个消费者，是旧“压到 500 行以下”留下的拼装文件（文件头注释自认）；建议删死函数后**回并到两个实际消费者**，而不是继续拆小文件。若坚持保留独立文件，则按调用方拆两份，但这会制造两个单消费者 helper TU，不符合合并 plan 第 3 条。
- **2 个可拆（非必须）：`assemble/evidence/dump.cpp`（X→写/读两个 L）、`rhythm_events.cpp`（把落拍辅助迁回唯一消费者 `rhythm_align.cpp`，或拆出约 260 行的 S 文件）**。两者当前行为都正确，L 或“单一 codec”解释也勉强成立，收益主要是变化原因隔离。
- **1 个观察项：`validate.cpp`（927 行）**——离 1000 只有 73 行，结构校验与节奏/tie 状态机有自然缝，但共享状态多、拆出需新增内部头，当前收益低。
- 其余 **12 个文件不建议拆，保持 L/X**：一句话职责成立，改动集中，或本来就是多调用方的共享内部协议；`row_ownership.cpp` 是唯一保留的 X。
- 汇总：16 个文件 = 2 个 X（`row_ownership.cpp`、`dump.cpp`）+ 14 个 L；官方行数 507–1317。下表与 Top 3 见文末。
- 本组工作树未提交 diff（相对 HEAD，`git diff --numstat`）：`row_ownership.cpp` +99/−19、`measure_split.cpp` +119/−83、`signature_helpers.cpp` +75/−97、`meta_shared.cpp` +50/−19、`head/scan.cpp` +77/−0、`key_match.cpp` +9/−7；其余 10 个无未提交改动。未提交变化均已在各节按当前内容计入。

---

## 1. `src/purify/crop/row_ownership.cpp` — 保持 X，不拆（P3）

1. **当前行数/档位**：1317 行（去空行 1282），X 档；工作树 +99/−19。一句话职责：**对 multi-staff system 做逐行墨迹归属（row / shared / decoration），并由归属结果生成每行清洗裁片与共享小节线列表。**
2. **结构地图**（全部在匿名 namespace + 一个入口函数内）：
   - 1–108：头注释、6 个纯几何常量、`RowG`/`BarRun`/`Bar`/`Comp`/`Lab`/`Feat` 数据结构和 4 个纯小函数（`clamp_int`、`x_overlap`、`vert_dist`、`median_of`）。
   - 110–1315：唯一入口 `compute_row_cut`，内部按数据流顺序分阶段：
     - 110–198 行几何/工作窗（band 外扩、`run_covers_row`）；
     - 199–239 二值墨迹与 staff/TAB 线像素（保留跨线符头）；
     - 241–396 共享小节线：列 run → `Bar`→`bar_mask`、`shared_barlines`；
     - 398–608 非结构 ink 的 8 连通分量 + 特征分类（core/thick/arc/pure-ledger）；
     - 610–1180 归属规则：band 外装饰过滤、`glyph_like`、pass 0 歌词装饰、setter、pass 1 core/触带/ledger 残差、`nearest_owned`、pass 1b/2/2b、pass 3 arc、pass 4 剩余、兜底 shared 切片；
     - 1182–1315 行裁片物化：按 `kRow`/`kShared` 收集像素与 y 范围、复制线/小节线、填 `RowCrop`。
3. **拆/不拆理由**：
   - 头文件 [row_ownership.hpp](<E:/Workspace/AIAOMR/src/purify/crop/row_ownership.hpp>) 只暴露 `RowCutResult` 与 `compute_row_cut`；生产调用只有 [cut.cpp](<E:/Workspace/AIAOMR/src/purify/system/cut.cpp#L88>) 的 `cut_row_ownership`（由 `apply.cpp` 两处调用），没有第二个外部消费者，也没有按阶段暴露的接口。
   - 测试经 `cut_row_ownership` 端到端观察像素： [row_ownership_cut_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/row_ownership_cut_test.cpp>) 4 个用例（tight gap / brace 与高 shared / kDrop / legacy 单行不变），新增 [row_ledger_band_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/row_ledger_band_test.cpp>) 1 个用例（band 外加线音符入行、分离装饰不入行）。
   - 本轮 +99/−19 的改动横跨工作窗外扩（151–176）、内容线识别（273–333）、band 外装饰（613–621）、未决 gap 的 `band_clip` 兜底（1174）、裁片 y 切分与复制（1189–1249）。它们都读写同一组 `R/comps/labs/bars/row_pixels`，是一个机制里加强同一语义（“只保留本行自己的墨迹并保证裁片完整”），不是多个变化方向。
   - 阶段间通过大量局部 lambda（`gap_index`、`ledger_residual`、`glyph_like`、`nearest_owned`、`set_row`/`set_shared`、`shared_band`、`grow`）捕获局部状态；若把任一段抽成独立文件，要么搬运整个上下文结构，要么改成跨 TU 的中间协议，行为风险高，且没有独立测试目标。这正是 X 档的适用理由（超过 1000 且拆块破坏同一机制），不是“行数超 1000 所以 X”。
4. **结论**：**不应拆，保持 X**。X 的定位诚实：单一“逐行归属 + 由归属裁片”的算法，只有一个入口和一种输出。若以后增长，优先做**同 TU 内函数级**提取（例如把 1182–1315 的裁片物化提成 `materialize_row_crops`），而不是新文件；当前没有这个必要。
5. **可精简（只指出）**：`Comp::cx`（468 赋值）、`Comp::thick_n`（51/498）、`Feat::deg`（478）只写不读，可删并随之去掉 `sumx` 累加；604–608 对 `core`/`thick_core` 的二次赋值是冗余（509–510 已填好，注释也写“已在循环内填好”）；591–601 对 `pure_ledger` 的多次赋值可合并。未发现死分支。静态审阅未跑测试。

---

## 2. `src/assemble/evidence/dump.cpp` — 可拆（X → 写/读两个 L），建议但非必须（P2）

1. **当前行数/档位**：1102 行（去空行 1041），X 档；本文件无未提交改动。一句话职责：**canonical `ScoreDocument` 的 v2 JSON 写出、alignment JSON 写出，以及 `score_doc.json` 的读回（v2 / v1 迁移、旧目标投影回填）。**
2. **结构地图**：
   - 16–130：枚举↔字符串映射表（写侧 `*_name`）；
   - 132–334：canonical JSON 构造（`key_json`、`pitch_json`、`resolved_written_pitch`、`canonical_note_json`、`canonical_beat_json`、`staff_measure_json`、`track_json`、`to_json_v2`）；
   - 336–420：`derive_tracks_from_legacy`（旧单轨内存文档→target-only Track）；
   - 424–432：public `to_json`（tracks 空时现场合成 canonical）；434–1064：读侧（`bad_json`、required/optional 取值、`*_from_name`、`pitch_from_json`、`canonical_note_from_json`→`canonical_track_from_json` 686–818、`build_legacy_projection` 821–866、`parse_v2_document` 868–928、`parse_legacy_document` 930–1039、`from_json` 1041–1064）；
   - 1066–1100：`dump`（score_doc.json）与 `dump_alignment`（alignment.json）两个文件 sink。
3. **拆/不拆理由**：
   - 写路径（16–432、1066–1100，约 450 行代码）与读/迁移路径（434–1064，约 630 行）是同一 schema 的两个方向。在“一个 JSON codec”这个解释下 X 勉强诚实；但变化原因明显分两轴：写侧新增字段/输出顺序/`dump_*` 文件语义，读侧 JSON 容错/v1 兼容/旧投影重建。当前工作树外的近期提交 `9f200e1f`（assemble 提取）、`f4d16396`（clef/nav/slur 加字段）、`d385cd44`（GP7 迁移）都同时动到两侧；T23 的 effective meta 也同时回填旧投影和 JSON 形状。修改一次要跨两半，说明两半有耦合，但**独立 bug 通常只落一侧**（例如 parse 缺字段、`migrate_legacy` 回填错误 vs 写出字段缺失），隔离后回归面更清晰。
   - 公共接口稳定：[assemble/api.hpp](<E:/Workspace/AIAOMR/include/aiaomr/assemble/api.hpp#L296-L323>) 的 `to_json/from_json/dump/dump_alignment` 不变。生产调用：[write_command.cpp](<E:/Workspace/AIAOMR/src/cli/pipeline/write_command.cpp#L25>) 用 `from_json` 读回，[pipeline_measure_stages.cpp](<E:/Workspace/AIAOMR/src/cli/pipeline/pipeline_measure_stages.cpp#L421-L424>) 用 `dump`/`dump_alignment`。
   - 测试经公共 API 覆盖往返： [track_model_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_model_test.cpp>)（9 cases，含 v2 往返、v1/缺失 schema_version 迁移、v2 坏 JSON）、[effective_meta_dump_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/effective_meta_dump_test.cpp>)（2）、[treble_clef_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/treble_clef_test.cpp>)（3）、[track_assembly_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_assembly_test.cpp>)（2），以及 CLI 写路径测试。拆后现有测试仍覆盖两侧公共契约，不需要新增测试证明行为。
   - 不是“必须拆”：当前 1102 行可一次读通，函数命名清楚，没有正确性问题；X 也可用“canonical JSON codec”辩护。但从档位纪律看，X 只有两个名额，`row_ownership` 更像真正不可分；把 dump 变写/读两个 L，X 不用于藏两方向 + 旧兼容。
4. **若拆，具体边界**：
   - 保留 `src/assemble/evidence/dump.cpp` 为**写侧**：16–334、336–432（`derive_tracks_from_legacy`、public `to_json`）、1066–1100；预计约 **470–490 行（M；加头/注释若擦过 500 就如实 L）**。
   - 新增 `src/assemble/evidence/from_json.cpp`（或 `dump_read.cpp`）为**读侧+迁移**：434–1064（读 helper、v2/v1 parser、`build_legacy_projection`、`migrate_legacy`、`from_json`）；预计约 **650–690 行（L）**。
   - 共享只有两类：写侧 name 表（读侧 `navigation_from_name`/`slur_kind_from_name` 反查要用 `navigation_name`/`slur_kind_name`）与 `derive_tracks_from_legacy`（读侧 `migrate_legacy`、写侧 legacy `to_json` 兜底都用）。建议加一个**只含声明的**内部头 `src/assemble/evidence/codec_internal.hpp`（约 25–35 行，S；按规则登记为独立 hpp），声明这两类函数；不要在头里放实现或内联体。`bad_json`/required_* 等读专用 helper 留在读侧匿名 namespace。
   - 风险：**低—中**。纯搬运、不改算法/key 顺序/默认值/错误文案；注意 `to_json` 的 legacy 现场合成、`migrate_legacy` 回填 beats、`parse_v1` 默认值三处不可顺手统一；匿名 namespace 可见性与 `#include` 调整；新增/删源文件后按仓库约定重配 CMake。测试同上，另跑 assembler/CLI 写路径回归即可确认行为不变。
   - 替代：若不想新增内部头，可让读侧文件承接 `derive_tracks_from_legacy`，写侧仅通过该头调用；或暂不拆，把 X 仅解释为 codec 并接受本次审阅的“两轴”注记。**不建议**按 v1/v2 再拆成三个文件（旧迁移与 v2 共用取值/校验 helper，拆三块只会增加协议面）。
5. **可精简（只指出）**：`parse_v2_document`（868–928）与 `parse_legacy_document`（930–1039）重复 header 字段、navigations、time/repeat/barline 等解析段（约 50–60 行相似代码），可抽读侧小 helper 减少漂移；但两者默认值与可选字段语义不同（v2 无 measure.key/clef/slurs、v1 有），合并时须保留差异，不建议为行数做。未见死分支。

---

## 3. `src/assemble/layout/tracks/validate.cpp` — 不拆，保持 L；以后可选（P3）

1. **当前行数/档位**：927 行（去空行 889），L 档；无未提交改动。一句话职责：**`validate_score` 的 tracks 路径：校验 canonical `ScoreDocument` 的共享小节/轨道结构/旧目标投影一致性，并逐 staff 检查音符/节拍时值、tie/slide 状态机和空拍/时值 lossy 统计。**
2. **结构地图**：
   - 1–104：include、枚举穷举、`ScopeState`/`Scope`/`DiagnosticsState`/`EffectiveStaff`/`effective_staff`；
   - 107–155 `validate_shared_measures`；156–201 `same_pitch/same_tab/same_note/same_beat/same_slurs`；
   - 202–282 `legacy_projection_populated`/`validate_projection`；
   - 284–413 `validate_track_structures`（轨道/Staff/小节/行生效 clef-key/目标轨）；
   - 415–476 `append_lossy_reasons`、`clear_tie_state`、`report_slide_pending_break`、`note_range_check`；
   - 478–586 `validate_note`（TAB 与 staff-only 两分支，tie/slide/音域/staff 归属）；
   - 589–676 `validate_beat`（休止/空拍/同拍重复/前驱推进）；678–781 `validate_staff_measure`（slur 范围、时值合计、双声部状态）；
   - 785–925 唯一导出入口 `validate_track_document`（target 解析、scopes/selection、两轮遍历、文档结束 slide pending、汇总）。
3. **拆/不拆理由**：
   - 生产调用链： [layout/validate.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/validate.cpp>) 的 public `validate_score` → 本文件 `validate_track_document`；写出侧 [gp7/write.cpp](<E:/Workspace/AIAOMR/src/writers/gp7/write.cpp#L101-L102>) 调用 `validate_score`。入口只有 `validate_track_document` 一个；所有内部 helper 在匿名 namespace，无其他 TU 直接调用。
   - 测试：[validate_score_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/validate_score_test.cpp>) 3 个用例（模型不变量、slur 范围、不代表写层范围），大量覆盖经 [track_model_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_model_test.cpp>)（9 cases）、[track_rows_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_rows_test.cpp>)、[track_assembly_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_assembly_test.cpp>) 的校验断言，及 CLI/写路径。
   - “一句话职责”成立：它只做“模型不变量校验并汇总 errors/warnings/lossy”，错误/警告的**固定顺序**本身就是输出契约（旧行为）。结构/投影校验（107–413）与节奏/音符状态机（415–781）知识域不同，但都服务于同一入口、同一输出；拆开后 `Scope`/`ScopeState`/`DiagnosticsState`/`effective_staff`/`same_*` 等仍要通过内部头共享，入口还需跨两 TU 维持顺序，收益低。
   - 927 < 1000，L 档诚实：同域内没有第二个可独立变化并独立测试的输出；不愿为 73 行余量新增协议面。
4. **结论**：**不拆，保持 L**。以后若超过 1000 或增加新的校验族，再考虑在 415 附近分：`validate_structure.cpp`（107–413 + 入口的 target/scope 构造，约 400–450 行）+ `validate_rhythm.cpp`（415–781，约 380–450 行），共享类型放 `tracks/validate_internal.hpp`；届时用现有 `validate_score_test`/`track_model_test` 锁定错误/警告顺序。今天不建议。
5. **可精简（只指出）**：入口末尾 897–908 与 909–920 两段报告文档结束 slide pending 的循环几乎相同，可抽一个 helper；`validate_note` 的 TAB 分支（543–557）与 staff-only 分支（575–585）重复 tie 不能 ghost/不能带 slide/tie 前驱等检查，可抽检查 helper。`valid_duration`/`valid_clef` 是穷举 switch，非死分支，不建议删。未发现死代码。

---

## 4. `src/assemble/layout/rhythm_events.cpp` — 可迁回/可拆，当前保持 L 亦可（P2；Top 3 第三）

1. **当前行数/档位**：756 行（去空行 734），L 档；无未提交改动。一句话职责目前要分两句：**A. 把 staff 符头/符干/休止/连线构造为按 x 排序的 `RhythmEvent`（含附点梁修正、双声部、leading rest、slur/pair slide 标注）；B. 为落拍阶段提供 tie 目标、staff-only 音高/和弦弦品、整小节休止等映射 helper。**
2. **结构地图**：
   - 19–71 常量、`rest_kind_duration`、`head_duration`；
   - 73–103 `append_rest_events`；105–201 匿名 `slur_kind`、`annotate_slurs`、`annotate_pair_slides`；
   - 205–237 `effective_time_signature`、`bar_ticks_for_time`；
   - 239–505 `collect_events`：符干事件 246–304、无符干空心和弦 305–358、休止+排序 359–361、附点八分后同梁第二音改十六分 362–391、并行声部/leading rest 392–501、slur/slide 标注 502–504；
   - 507–526 `whole_bar_rest`；528–539 `predecessor_fret`；541–546 `sounding_pitch`；548–609 `tab_tie_targets`；611–634 `match_tie_predecessor`；636–754 `fill_staff_pitch_beat`（tie 前驱/staff-only 写谱音高/和弦弦品分配/整拍 empty 兜底）。
3. **拆/不拆理由**：
   - 出口都在 [rhythm_internal.hpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm_internal.hpp>) 声明，供 [rhythm.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm.cpp>) 与 [rhythm_align.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm_align.cpp>) 使用：`rhythm.cpp:149` 调 `whole_bar_rest`，`:174` 调 `collect_events`；`rhythm_align.cpp:207` 调 `tab_tie_targets`，`:336` 调 `fill_staff_pitch_beat`。`predecessor_fret`/`sounding_pitch`/`match_tie_predecessor` 也在 `rhythm_align` 的落拍/滑音校验路径内使用。
   - 测试经 `assemble_layout` 端到端覆盖 A+B： [rhythm_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_test.cpp>) 13 cases（时值/休止/slur/voice/dotted/tie 继续/TAB 默认）、[rhythm_tie_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_tie_test.cpp>) 7、[rhythm_slide_pair_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_slide_pair_test.cpp>) 8、[staff_pitch_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/staff_pitch_test.cpp>) 7、[assemble_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/assemble_test.cpp>) 10、[assemble_rhythm_order_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/assemble_rhythm_order_test.cpp>) 1；没有直接调用 helper 的独立单测。
   - A 与 B 的变化原因不同：事件时序/声部/休止/标注 bug 改 `collect_events` 及匿名 helper；tie/音高/弦品映射 bug 改 528–754。当前工作树无改动；历史上 rhythm_events 参与 6 个提交（含 T25 纯 staff、无 TAB 通路的弦分配、GP7 迁移），改动横跨两段，但大多数是在 `collect_events` 内。
   - 但 756 < 1000，L 档本身诚实；B 段 248 行中除 `whole_bar_rest`（`rhythm.cpp` + 本文件 `append_rest_events` 两个消费者）外，其余只被 `rhythm_align` 使用。按合并 plan §2.1.3“唯一调用方、无独立复用价值、只是按行搬尾部的 helper 不是模块，应并回”，最合适的不是新建 `rhythm_ties.cpp`，而是把 528–754 迁到唯一消费者 `rhythm_align.cpp` 的匿名 namespace，并删掉 `rhythm_internal.hpp` 中这些 helper 的跨 TU 声明（保留 `whole_bar_rest` 声明）。
4. **建议边界（若执行；非必须）**：
   - 首选“**迁回消费者**”：`rhythm_align.cpp` 523 → 约 **750 行（L）**（吸收 528–754，约 227 行；仍是“对齐+落拍+后处理”同一阶段）；`rhythm_events.cpp` 756 → 约 **529 行（L，比 M 多 29 行）**；不新增文件、不新增头（`rhythm_internal.hpp` 反而删掉约 40 行声明）。若还想让 events 落到 M，可把 `whole_bar_rest` 也迁出；但它有两个消费者，按 plan 应留共享声明，不必为档位硬凑。
   - 备选“**拆出独立小文件**”：新增 `rhythm_ties.cpp`（507–754，约 248 行代码 + include ≈ **260–270 行，S**）；`rhythm_events.cpp` 约 **508 行（L，仅超 M 8 行）**；接口继续用 `rhythm_internal.hpp`，无需新头，但会多一个只服务 `rhythm_align` 的小 TU，不如迁回。
   - 风险：**低—中**，纯搬运；保持函数行为、tie/音高回退顺序、`whole_bar_rest` 返回语义不变；移到匿名 namespace 后删对应声明，保证无 ODR/链接问题。现有 rhythm/tie/assemble 测试即可验证；不需新增测试。
   - 若什么都不做：保持 L 可以接受；在摘要中列为“第三值得整理（通过迁回而非继续拆）”。
5. **可精简（只指出）**：`totals_of` lambda（423、431）捕获 `bar_ticks` 但不用，有 `(void)bar_ticks;`，可去掉捕获；`annotate_slurs`（132–139）与 `annotate_pair_slides`（169–176）各建一次相同 `event_of_head`，可合一个小 helper（此前 plan 说暂不改）；leading rest 的时值搜索（468–481）与 `whole_bar_rest`（507–525）逻辑相似，可共享。未发现死分支。

---

## 5. `src/skeleton/meta/meta_shared.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：674 行（去空行 648），L 档；工作树 +50/−19。一句话职责：**skeleton header 检测的共享几何协议：高谱号带候选/soft NCC 评分、header 墨迹列段与字形链、拍号可读性、谱号/调号/拍号右缘与 header 切线落值。**
2. **结构地图**：
   - 19–109 擦线半径常量、`clef_line_erase_pad_px`、`score_clef_candidate`（soft-template weighted ZNCC + 谱线 mask）；
   - 113–140 `header_window_px`、`row_median_deg`；144–194 高谱号带连通域 x-overlap 聚类；
   - 198–256 `detect_clef_in_high_band`、`clef_match_is_treble`；
   - 258–301 `staff_left_edge`；303–368 `fallback_header_right`；
   - 370–403 `header_items`；405–442 `digit_canvas`；
   - 444–488 `find_clef_index`；490–549 `resolve_band_clef`（含 F 圆点对/冒号并入 clef_box）；
   - 551–562 `header_timesig_readable`；564–636 `header_chain_end`（调号/拍号/正文链终止）；638–672 `resolve_band_header_right`。
3. **拆/不拆理由**：
   - 是真正的共享协议，多调用方：[meta.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta.cpp>)（header 主流程，71–285）、[measure_signatures.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/measure_signatures.cpp>)（`header_window_px/header_items/detect_clef_in_high_band/clef_match_is_treble/row_median_deg`，54–366）、[signature_helpers.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/signature_helpers.cpp>)（`header_timesig_readable`，353、436）、[timesig_events.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/timesig_events.cpp>)（`header_items/digit_canvas`，52、86、235）。多处是跨模块共享的小协议，不是单调用 helper。
   - 本文件当前改动 +50/−19 集中在 `header_chain_end`（564–636）与 `resolve_band_header_right`（638–672）的拍号/调号结构证据和右缘，是同一“header 角色识别/切线”机制里的收紧；没有出现不同职责各自增长。
   - 测试经 header 路径间接覆盖： [treble_clef_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_clef_test.cpp>)（6 cases，高谱号带 soft NCC/F 圆点/多 staff 行距/谱号变化）、[key_signature_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/key_signature_test.cpp>)（8，含链不断于正文/临时号）、[treble_key_cluster_header_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_key_cluster_header_test.cpp>)（2）、[header_cut_first_note_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/header_cut_first_note_test.cpp>)（2）、[effective_meta_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/effective_meta_test.cpp>)（4）、[systems_from_purify_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/systems_from_purify_test.cpp>)（5）。
   - 674 < 1000；单一“header 几何/字形角色 → 切线”的阶段。若拆成 clef 候选（约 30–109、155–256 的 soft-NCC 检测）与 header 链/右缘（370–672），两者通过 `HeaderItem`/`ClefCandidate`/`BandHeader`/阈值结构共享，且 `header_items`、`find_clef_index`、`resolve_band_clef`、`detect_clef_in_high_band` 在调用方交错使用，收益低于新增协议面。
4. **结论**：**不拆，保持 L**。以后若过 1000 或新增谱号/签名类型，可只把高谱号带 soft-NCC 候选集群拆到 `meta_clef.cpp` 作为 2 调用方的内部模块；当前不按行数触发。
5. **可精简（只指出）**：`resolve_band_clef` 506–527 的圆点扫描与（若按 §9 回并后）`measure_signatures.cpp` 的 `scan_clef_dots` 25–55 思路重复，阈值组合略不同，可在保持行为时统一成共享圆点扫描；`header_timesig_readable` 551–562 与 `signature_helpers.cpp` 538–546 重复“read_timesig_glyph + confidence gate”，可共享。未发现死分支；不建议为行数压注释。

---

## 6. `src/skeleton/measure_split.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：636 行（去空行 601），L 档；工作树 +119/−83。一句话职责：**从竖线 run / 反复圆点 / 右缘补线 / 尾格证据得到 system 内小节框 `find_measure_boxes`。**
2. **结构地图**：
   - 18–33 小节线宽常量、`row_matches_line`；38–141 `repeat_side`、`interior_count`、`tail_box_has_content_ink`、`column_run_spans_content`、`page_border_tail_is_pseudocell`；
   - 148–151 `split_bar_spec`；164–219 `single_staff_run_has_attachment`（孤立小节线的臂长/上方横臂/边界豁免）；
   - 229–280 `scan_staff_row_band`（严格覆盖/深墨比/thin 过滤/孤立或宽豁免/右缘窄候选）；290–332 `merge_staff_row_bands`（多 band 共识/宽度/边缘合并）；338–364 `split_staff_band_runs`（单/多 staff 带选择）；366–388 `TabBandRuns`/`split_tab_band_runs`；
   - 394–415 `split_select_bar_runs`；424–447 `split_extend_runs_to_right_edge`；454–482 `split_drop_page_border_tail`；
   - 486–547 `split_build_measure_boxes`（聚簇、行首反复并入首格、左界、最小宽过滤、尾格）；551–636 `find_measure_boxes`（TAB-only 早退、staff/tab 带扫描、选带、右缘锚、shared_barlines 合并、兜底框）。
3. **拆/不拆理由**：
   - 生产入口只有 `find_measure_boxes`，调用方 [system_plan.cpp](<E:/Workspace/AIAOMR/src/skeleton/api/system_plan.cpp#L141>)；其余 helper 只经 [measure_split_internal.hpp](<E:/Workspace/AIAOMR/src/skeleton/measure_split_internal.hpp>) 暴露给既有单测，不是第二个生产模块。[barline_evidence.hpp](<E:/Workspace/AIAOMR/src/skeleton/internal/barline_evidence.hpp>) 已把列 run/圆点扫描等共享底层单独抽出，本文件只保留 split 专属带选择/覆盖/阈值/框构造。
   - 当前 +119/−83 改动集中在 `scan_staff_row_band`/`merge_staff_row_bands`/`split_staff_band_runs`（221–364）的多 staff 逐带规则与 `find_measure_boxes` 的 shared_barlines/右缘调用段，仍是“竖线证据→小节框”的同一机制；不存在“顺便再做另一件独立事”。
   - 测试针对当前 helper 与端到端： [measure_split_system_edge_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/measure_split_system_edge_test.cpp>) 5 cases（multi-staff 共享竖线、shared_barlines 落 header、右缘补线、印刷号横臂）、[measure_split_thin_right_edge_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/measure_split_thin_right_edge_test.cpp>)（thin 过滤与右缘候选）、新增 [measure_split_staff_bands_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/measure_split_staff_bands_test.cpp>)（逐行分带+按带证据合并）、[tail_box_evidence_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/tail_box_evidence_test.cpp>)（保留 6/8 窄尾格）、[measure_m21_repeat_boundary_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/measure_m21_repeat_boundary_test.cpp>) 的边界用例。
   - 636 < 1000；486 附近“证据收集→框构造”虽然有自然缝，但两者共享 `runs/right_edge/tolerance/warning` 语义，所有阈值决策串在一个函数序里；拆开需要搬 `TabBandRuns`、`SplitPart` 级别的中间协议，收益低。
4. **结论**：**不拆，保持 L**。不按已存在的两条阶段切新文件；以后若超过 1000，可再把 `find_measure_boxes` 的“带证据采集”（229–447）抽为内部函数，或把框构造（486–547）提成接收 `runs/tail cluster` 的 helper（同 TU）。
5. **可精简（只指出）**：未发现死代码/死分支；注释中包含大量实测依据与“宁可不丢真小节”等决策理由，不建议为行数删注（删了也仍 >500）。`split_staff_band_runs` 的单/多 staff 分支共用 `scan_staff_row_band`，已是去重形态；无需合并改档。

---

## 7. `src/measure/staff/head/scan.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：601 行（去空行 579），L 档；工作树 +77/−0。一句话职责：**模板匹配从 staff 裁片检出符头候选：粗筛（全分辨率或 1/2+overflow）→逐候选复核/复核下补漏→本轮叠置和弦白环重核→按 prototype NCC 排序去重。**
2. **结构地图**：
   - 18–98：ink_fraction 门/`ScanBuffers`/`prepare_content_rect`/`allocate_scan_buffers`；
   - 103–115 `HeadCandidate`/`CoarseCandidates`；117–219 `collect_coarse_candidates`（模板降采样、matchTemplate、稀疏局部极大、积分图预筛、粗峰 primary/overflow 划分）；
   - 221–232 新增 `add_head_occluders`（已接受实心头椭圆写入白环豁免）；
   - 234–493 `scan_templates`：模板族挂起候选 248–334（粗筛/全分辨率+计时统计）；实心排序与空心类序 335–365；主候选复核+收集被拒实心（含 trace 起止）366–406；overflow 补漏 407–446；**本轮**和弦叠置多轮重核 447–491（`failed_solids`/`add_head_occluders`/擦旧 trace）；
   - 496–541 `finalize_hits`（prototype_score 排序、0.5·deg 去重、`RawNoteHead` 填充）；
   - 545–599 唯一导出入口 `find_template_noteheads`（选模板、裁剪内容、buffers/Context、调用 scan→finalize、汇总计时）。
3. **拆/不拆理由**：
   - 唯一消费者是 [staff_symbols.cpp](<E:/Workspace/AIAOMR/src/measure/staff/symbols/staff_symbols.cpp#L72>) 的 `find_template_noteheads` 调用；外部接口只有 [head_scan.hpp](<E:/Workspace/AIAOMR/src/measure/staff/head/head_scan.hpp>) 的入口和输出结构。`HeadScanScratch`/`HeadScanStats`/`CandidateContext` 等使粗筛与复核共用同一批缓冲与 stats。
   - 测试是端到端经 `read_staff_symbols`，不直接测内部 helper： [test_head_scan_checks.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_head_scan_checks.cpp>) 9 cases（含新增“紧邻三音和弦中间符头不被白环误拒 tempruyuan M36”与“无夹心两音不凭空多检出中间头”）、[test_head_coarse_overflow.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_head_coarse_overflow.cpp>) 2（top-64 overflow 补漏）、[test_head_decision.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_head_decision.cpp>) 5（决策表/扩展检查）、[test_staff_gallery_hollow.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_staff_gallery_hollow.cpp>) 与 [test_staff_fixture.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_staff_fixture.cpp>)。
   - 新增 77 行的和弦叠置重核全部嵌入 `scan_templates` 的现有“主复核→overflow→finalize”顺序中：它只消费 `PendingCandidate`、`verify_candidate`、`CandidateContext`、`hits`、`trace`，没有独立输出/调用者，也不改变外部接口。讨论“把重核单拆一个文件”需要把 `PendingCandidate/FailedSolid`、`verify_candidate` 暴露成跨 TU 协议，且候选状态机顺序必须保持，不划算。
   - 601 仅比 M 多 101 行；粗筛/复核/排序一个阶段本身是完整职责。保持 L 诚实。
4. **结论**：**不拆，保持 L**。若以后复核策略继续膨胀过 1000，先在**同 TU**把 407–491 的重核提成接受 `CandidateContext`/`templates`/`hits`/`failed_solids` 的局部函数；不需要新的头或文件。当前不做。
5. **可精简（只指出）**：未发现死代码；新代码中 `FailedSolid` 的 trace 擦除/重插逻辑较绕但每个分支都有用途（主复核被拒保留负样例、重核通过改写过 trace），不建议顺手重写。`ScanBuffers` 的统计/缓冲字段都仍在使用。

---

## 8. `src/purify/stitch/system/seam_dedupe.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：597 行（去空行 567），L 档；无未提交改动。一句话职责：**两段系统带是否为同一行的共享判据：行采样/平滑、内容 NCC、印刷号行 NCC、结构/切边相容性、`match_row_bands` 汇总。**
2. **结构地图**：
   - 14–164 行去重常量与匿名 helper：`row_compare_edge_cols`、`smoothed_column_sample`（5×5 盒式平滑+列采样）、`make_row_sample`/`make_row_raw_sample`、`row_match_input`（按 FrameBands 缓存）、`median_line_spacing`、`clipped_line_gap_compatible`；
   - 168–184 导出 `column_sample`；186–252 `row_ncc_window_values` + 导出 `row_ncc_window_with_offset`/`row_ncc_window`；
   - 254–416 行内容 NCC：`dark_in_row`、`RowStats` 构建/缓存、`ncc_from_sums`、`row_content_ncc_impl`（24 行分段中位数、±6 shift、去线行）、public `row_content_ncc`；
   - 418–523 行号 NCC：`row_number_ncc_impl`（号行墨量可用性、±6 对齐）、public `row_number_ncc`；
   - 525–542 `row_structure_compatible`；544–595 `match_row_bands`（结构/部分 TAB/缺一根 staff 线的残带放行、min_segments、各分支阈值决定 matched）。
3. **拆/不拆理由**：
   - 明确是**多调用方共享内部协议**：[system_seam.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/system_seam.cpp#L174>) 和 [sequence.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/system/sequence.cpp#L344>) 用 `match_row_bands`；行模式 [row_coverage.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/row/row_coverage.cpp>) 用 `column_sample`/`row_ncc_window`/`row_number_ncc`；[row_dedupe.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/row/row_dedupe.cpp>) 用 `row_structure_compatible`/`row_content_ncc`/`row_number_ncc`；[row_residual.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/row/row_residual.cpp>) 用三件套。头 [system_internal.hpp](<E:/Workspace/AIAOMR/src/purify/stitch/system_internal.hpp>) 的 `BandRowSample`/`RowStats`/`RowMatch` 是共享协议。
   - 把这些判据留在独立文件正是 plan §2.1.3 的“稳定共享协议、多调用方”理由；`column_sample`、`row_ncc_window` 等还被 row 模式复用，拆得更碎会重复维护阈值/样本缓存。
   - 历史提交多为 perf/缓存（`984295a6`、`2fe12666`、`7dbb0746`）和阈值归类，集中在采样/统计/匹配链，是同一机制的性能与口径改进。
   - 测试： [system_merge_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_merge_test.cpp>) 4 cases（缝中合并、重复帧丢弃、无关帧、>6 线粘连）、[system_completeness_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_completeness_test.cpp>) 2（选更完整帧/去重）、[system_merge_row_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_merge_row_test.cpp>) 2（乱序帧去重打包）、[system_merge_preserve_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_merge_preserve_test.cpp>)（页边界/来源唯一，走 stitch 输出）。没有直接调用 `row_number_ncc` 的单元测试；回归走 stitch/row API。
   - 597 < 1000；L 诚实：同一“判定同一行/去重”职责，只是证据来源（内容、号行、结构、切边）多。
4. **结论**：**不拆，保持 L**。不按“NCC 数学/结构策略”拆两个文件，因为最终 `matched` 阈值与 shift 语义耦合，两个 stitch 路径都依赖同一结果。
5. **可精简（只指出）**：`row_ncc_window_with_offset`（244–247，导出 7 参）当前仓库没有非零 `column_offset` 调用方，唯一内部使用是 `row_ncc_window`（249–252）传 0；可收成单一 6 参入口并删 [system_internal.hpp](<E:/Workspace/AIAOMR/src/purify/stitch/system_internal.hpp#L153-L154>) 的对应声明，同时更新“供 row_content_ncc 分段调用”的旧注释（`row_content_ncc_impl` 实际用带缓存的 stats 路径而非该 window helper）。`kMaxRowShift` 在 328 与 464 各定义一次；内容/号行两套 shift+NCC 累计循环（346–406 vs 489–506）相似，可在同文件内共享小 helper。非死分支不影响正确性。

---

## 9. `src/skeleton/meta/signature_helpers.cpp` — 拆回/回并到两个调用方；不再继续拆小（P1，优先整理）

1. **当前行数/档位**：577 行（去空行 564），L 档；工作树 +75/−97。**一句话职责不成立**：它同时承担 **(A)** `measure_signatures.cpp` 的签名字形裁切/兜底 helper（F 圆点、拍号组件结构、粘连调号簇、竖笔兜底），以及 **(B)** `meta.cpp` 的系统 header 调号链扫描与调号/拍号/调号右缘落值；A、B 两组**互不调用、各自只有一个消费者**。
2. **结构地图**：
   - A 组（仅 [measure_signatures.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/measure_signatures.cpp>)）：
     - 19–22 `item_page_box`；24–55 `scan_clef_dots`；57–98 `accidental_has_following_notehead`（**当前全仓零调用，死函数**）；
     - 100–159 `time_signature_from_components`；161–244 `key_cluster_glyph`；246–279 `stroke_key_cluster`。
   - B 组（仅 [meta.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta.cpp>)）：
     - 281–529 `scan_band_key_chain`（`BandKeyChain` 输出；321–346 状态/`append_sharp_cluster`；347–527 链循环含拍号模板优先、♯簇/续接、临时号紧贴符头门、线位/序位门、next_is_key_or_time 判定）；
     - 530–556 `resolve_band_time_right`；558–575 `resolve_band_key`。
3. **拆/不拆理由（证据）**：
   - 文件头 14–15 自述“从 measure_signatures.cpp 拆出，保持单文件 <500 行”，这是旧行数驱动拆分的遗留。此前 [file_merge_plan](<E:/Workspace/AIAOMR/docs/archive/plan/20261221_file_merge_plan.md>) 把它列为“签名字形共享”灰区；按当前工作树核对，9 个函数中 8 个各有且仅有一个调用方、1 个为零调用，且两组互不引用（A 组被 `measure_signatures.cpp` 94/100/154/182/194/205/213/262/275 使用；B 组被 `meta.cpp` 241/245/249 使用）。没有“多调用方共享协议”，不符合独立文件条件。
   - **死代码证据**：`accidental_has_following_notehead`（60–98，42 行）全仓 grep 只命中 [meta_internal.hpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta_internal.hpp#L224>) 的声明与本文件定义，无任何调用；文档 [20261224_key_time_fix.md](E:/Workspace/AIAOMR/docs/archive/reports/20261224_key_time_fix.md) 明说它被 `accidental_has_tight_head` 取代、“保留但不再被调用”，而新函数在 [key_match.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/key_match.cpp#L253-L417>)。这是安全删除项（需同时删声明）。
   - 当前 diff 的实质变化只在 B 组：新增 `append_sharp_cluster`（333–346）并改写 `scan_band_key_chain` 的拍号/簇续接/临时号门（352–396、435–500），顶部还删掉了旧 `detect_timesig_region_right` 死代码（旧版 51 行，工作树已不在）。A 组在本次工作树未被改动 → 两组变化原因分离的直接证据。
   - 覆盖两组的测试： [key_signature_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/key_signature_test.cpp>) 8 cases（T21 header ♭/♯/♮、链不把符干当降号、混合 unknown、CP5-B 紧贴符头/♯簇）、[treble_clef_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_clef_test.cpp>) 6（其中 F 圆点对/缺圆点/多 staff 行距对应 A 组）、[treble_key_cluster_header_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_key_cluster_header_test.cpp>) 2、[key_signature_timeline_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/key_signature_timeline_test.cpp>) 1、[header_cut_first_note_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/header_cut_first_note_test.cpp>) 2、[effective_meta_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/effective_meta_test.cpp>) 4、[systems_from_purify_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/systems_from_purify_test.cpp>) 5。两组的测试入口分别是 `apply_signature_meta_changes`/`scan_row` 与 `detect_band_header`/`detect_system_header`，本来就分开。
   - 不是“必须拆”：当前构建与回归没有问题；但这是 16 个文件中最明确的混装（两个互不调用的单消费者包），且含确定死函数，优先级高于单纯为行数的候选。
4. **具体边界（推荐：删除文件、按消费者回并）**：
   - 先删死函数：`accidental_has_following_notehead` 60–98，及 [meta_internal.hpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta_internal.hpp#L224>) 声明。剩约 535 行（仍 >500，因此删除本身不改档位）。
   - **A 组回 `measure_signatures.cpp`**：把 19–22、24–55、100–159、161–244、246–279（共 214 行代码）移入其匿名 namespace；`measure_signatures.cpp` 477 → 约 **690 行（L，<1000）**。把仅剩本消费者使用的 `ClefDotScan` 等类型一并移入 `.cpp`（或暂留 meta_internal.hpp，非必须）；删除 meta_internal.hpp 中 `item_page_box`、`scan_clef_dots`、`time_signature_from_components`、`key_cluster_glyph`、`stroke_key_cluster`、`accidental_has_following_notehead` 声明。
   - **B 组回 `meta.cpp`**：把 281–575（约 295 行，含边界注释/空行）移入其匿名 namespace；`meta.cpp` 348 → 约 **640–645 行（L，<1000）**。`BandKeyChain` 只有本消费者，可在 `meta.cpp` 内定义或暂留头；删除 `scan_band_key_chain`/`resolve_band_time_right`/`resolve_band_key` 的声明。
   - 删除 `signature_helpers.cpp` 与 [file_size_tiers.py](<E:/Workspace/AIAOMR/tools/file_size_tiers.py>) 登记；按仓库约定增删源文件后重配 CMake（本次未执行）。`meta_internal.hpp` 可净缩约 50 行声明，文件数 −1，总代码不变。
   - 风险：**低**（逐字搬运进匿名 namespace、不改阈值/判定顺序/输出）；注意匿名 namespace 中若 A 组 helper 还引用 `meta_internal.hpp` 中其他函数（`header_timesig_readable`、`classify_key_glyph`、`glyph_strokes`、`stroke_kinds` 等）仍可通过共享头获得；所有声明删除需同步，避免重复定义/未声明链接错误。现有上述测试覆盖两组；无需新测试，只需编译+跑 skeleton 测试。
   - **备选**：若坚持保留独立文件，按调用方拆两份：`signature_glyphs.cpp`（约 214 行，S）+ `signature_chain.cpp`（约 292 行，S/M）；但 per plan §2.1.3 这是两个单消费者 helper TU，不如回并；不推荐。
5. **可精简（只指出）**：在 A/B 回并同时可清理的死/重复：已述死函数 60–98；`scan_band_key_chain` 内 300–303 的 `item_box` lambda 与 `item_page_box`（19–22）逐字重复（`item_box` 是页面坐标等价版本，可直接复用或保留一个 local helper）；479–482 的 `next_order = match.kind == KeyGlyphKind::kNatural ? natural_order : natural_order` 三元两支相同，是无意义条件；文件头“保持单文件 <500 行”注释已失真（现 577）。这些是顺手清理，不是拆分的理由。

---

## 10. `src/purify/page_finalize.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：568 行（去空行 538），L 档；无未提交改动。一句话职责：**purify 收口：把 stitch 页按 seam 切页或按 `page_max_side` 缩放，裁内容白边并同步 mask/seams/坐标，分配 `source_id`，写 `page_split`/`page_scaled`/degraded 等 warning。**
2. **结构地图**：
   - 23–53 `pad_id`/`join_source_ids`；55–140 `LineMetrics`、`median_of`、`long_line_rows`、`estimate_line_metrics`；
   - 142–191 `SplitPart`、`seam_inside_band`、`plan_seam_cuts`；193–204 `whole_page_parts`；206–231 `make_split_part`；233–260 `split_by_seams`；
   - 262–317 `page_scale_message`、`scale_seams_for_page`、`add_page_scale_warnings`（绝对 px 仅用作缩放后可检测下限守卫，代码注明）；
   - 321–387 `collect_unique_source_indices`、`append_split_parts`、`mark_degraded_report`；
   - 391–445 `frame_source_id`、`translate_system`、`crop_page_to_content`；
   - 447–492 `finalize_page`（scale→crop）；497–529 `source_names_for_page`；531–566 `append_stitched_pages`（max_pages、source_id、split、warning、degraded）。
3. **拆/不拆理由**：
   - 对外 4 个入口（`finalize_page`/`crop_page_to_content`/`append_stitched_pages`/`translate_system`）被不同 flow 使用：[p_flow.cpp](<E:/Workspace/AIAOMR/src/purify/p_flow.cpp#L333>)、[video_flow.cpp](<E:/Workspace/AIAOMR/src/purify/video_flow.cpp#L43>)、[scroll_flow.cpp](<E:/Workspace/AIAOMR/src/purify/scroll_flow.cpp#L128>)、[system/apply.cpp](<E:/Workspace/AIAOMR/src/purify/system/apply.cpp#L167>)、[restack.cpp](<E:/Workspace/AIAOMR/src/purify/system/restack.cpp#L189>)，但它们共享同一 `PurifiedPage`/`PurifyOptions`/warning 语义，是本层收口阶段，不是多个无关任务。
   - 这份文件在 [file_merge_plan](<E:/Workspace/AIAOMR/docs/archive/plan/20261221_file_merge_plan.md>) M6 中刚把 `page_finalize_internal.hpp` 的 inline 实现并回；当时目标就是 L 档单一收口模块。再按“尺度估计/切页/命名”拆出，会重现无独立调用方的 helper 文件。
   - 测试： [page_trim_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/page_trim_test.cpp>) 1 case 直接调 `crop_page_to_content`（裁白边同步坐标）；[purify_systems_api_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/api/purify_systems_api_test.cpp>) 覆盖 API 打页/restack 2 页/编号/页高、dump 开关等（7 cases）；[system_merge_preserve_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_merge_preserve_test.cpp>) 2 cases 在 stitch 输出层验证页边界与单帧超高切页（不直接进入 `append_stitched_pages`）。没有 `split_by_seams`/`source_names_for_page` 的直接单测；它们是静态/内部函数，全靠 API 间接回归。
   - 568 < 1000；L 诚实。一句话职责成立：一个“把拼接结果变成最终页集合”的收口阶段。
4. **结论**：**不拆，保持 L**。以后若过 1000，可把 seam 规划/切页（142–260）与缩放告警（262–317）提为同文件内 helper，或单独 `page_split.cpp` 作为被 `append_stitched_pages`/测试直接调用的子阶段；当前没必要。
5. **可精简（只指出）**：`source_names_for_page`（497–529）与 `join_source_ids`（31–53）是两份几乎相同的连续/非连续/part 后缀命名逻辑（约 30–40 行重复），可共用“id→name”映射 helper；从 M6 并回后保留了 16 处 `inline` 定义（均在 .cpp，仅为遗留，可顺手去掉）；`median_of` 参数为非 const 引用却只读，可改 const。无死代码/死分支。

---

## 11. `src/measure/tab/tab_slides.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：551 行（去空行 526），L 档；无未提交改动。一句话职责：**TAB 滑音斜线的纯几何检测（HoughLinesP → 过滤/沿墨追踪 → 连续性校验 → 贴边候选/清弦线第二视图 → 输出 `TabSlide` 几何），语义映射与绑定留给调用方。**
2. **结构地图**：
   - 18–42 判据注释、常量、`TabSlideSegment`；
   - 47–102 `extend_tab_slide_along_ink`（沿原斜率窄带追踪端点）；
   - 104–108 Hough 低召回参数；110–125 `gray_of`/`overlap_area`；128–247 `filter_segment`（长度/角度/数字笔画剔除/最近块关联/两侧块不猜）；
   - 252–294 `ink_points_of`（折线回采 + supported_columns）；
   - 298–303 `slide_kind_for`；305–321 `margin_slide_accepted`；
   - 323–504 `detect_slides_in_ink`：Hough 332–342 → 长度/连续性/数字关联过滤与边贴候选 344–466（正常斜线循环，含跨边界半截线 390–465）→ 无检出时清弦线第二视图 467–488 → 组装 489–503；
   - 506–549 `detect_tab_slides`（灰度 min/max 二值化、TAB band、调 `detect_slides_in_ink`）。
3. **拆/不拆理由**：
   - [file_merge_plan](<E:/Workspace/AIAOMR/docs/archive/plan/20261221_file_merge_plan.md>) M3 刚把 `tab_slide_tracking.cpp` 的 `extend_tab_slide_along_ink`/常量/`TabSlideSegment` 移回本文件并删声明；当前工作树已是合并后形态。若再按“追踪/过滤/输出”拆，会重做 line-driven 拆分的反向。
   - 消费方是 [tab_slide_binding.cpp](<E:/Workspace/AIAOMR/src/measure/api/tab_slide_binding.cpp#L34-L82>)（`detect_tab_slides`、`margin_slide_accepted`、`slide_kind_for`）；头 [tab_slides.hpp](<E:/Workspace/AIAOMR/src/measure/tab/tab_slides.hpp>) 的导出被 binding 与单测使用。追踪/过滤/组装在文件内闭环，没有外部阶段入口。
   - 测试： [test_tab_slides.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_tab_slides.cpp>) 9 cases（方向/数字笔画/远块/水平重叠/两侧块不猜/同块同侧留最长/邻域边界带/连续性）、[test_tab_slide_fallback.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_tab_slide_fallback.cpp>) 2（清弦线视图补检/原视图有检出时不启用）、[test_tab_slide_candidates.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_tab_slide_candidates.cpp>) 1（与品数字等高斜线不并块）。
   - 551 < 1000；L 诚实：“检测贴数字的滑音斜线”一个机制，核心判据串行且共享 `best` 合并/长度排序。
4. **结论**：**不拆，保持 L**（保持 M3 合并结果）。`detect_slides_in_ink` 同时含正常路径和贴边半截线路径，是同一候选池的两种形态；拆开会把 `ink_is_continuous`、`best` 排序、阈值参数拆到两个上下文。
5. **可精简（只指出）**：3–4 行 `<cstdio>`/`<cstdlib>` 未使用，可删；跨边半截线循环（390–465）与 `filter_segment`（141–247）重复了角度/长度/box/纵向偏差/块关联判据（阈值一致但放宽长度一半、仅方向反转），可抽共享小 helper；`kEdgeBandPx`（309）与 `kEdgeTouchPx`（346）都为 2，语义不同但可注明。未发现死分支。

---

## 12. `src/assemble/layout/rhythm_align.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：523 行（去空行 505），L 档；无未提交改动。一句话职责：**把 `RhythmEvent` 与 TAB 列按 x 对齐，逐事件/孤儿列落成 `Beat`，并在落拍后校验并附加 pair slide。**
2. **结构地图**：
   - 16–75 匿名 helper（默认四分、`note_kind`/`map_slide`/`to_writer_note`/`apply_tab_tie`）；77–79 `align_tolerance`；
   - 81–144 `align_columns`（非休止事件 vs 列 x 的单调 DP，score=命中×1000−归一化距离）；146–166 `align_events_to_columns`；
   - 168–228 `fill_tab_beat`（TAB 音符槽、与谱面音高的交叉 warning、`tab_tie_targets`、逐音 tie、matched 诊断）；
   - 230–268 `emit_orphan_beat`、`orphan_over_rest`；270–366 `place_event_beats`（多声部独立 tick、孤儿列按 x 交错、无列事件用 staff 音高、休止清 tie 链、尾部孤儿）；
   - 368–521 `apply_pair_slides`（按事件→落拍映射、起点/终点 head 对齐、歧义/前驱/中间同弦音/kind 校验、通过才写 slide）。
3. **拆/不拆理由**：
   - 顺序阶段由 [rhythm.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm.cpp#L190-L212>) 编排：先 `align_events_to_columns` 得列映射，`place_event_beats` 落拍，再 `apply_pair_slides` 后处理。文件对外只有 `align_tolerance`/`align_columns`/`align_events_to_columns`（[rhythm_align.hpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm_align.hpp>)）与 `CellRhythmState` 的落拍 helper（`rhythm_internal.hpp`）。
   - [file_merge_plan](<E:/Workspace/AIAOMR/docs/archive/plan/20261221_file_merge_plan.md>) M4 明确把 rhythm.cpp（编排）、rhythm_align.cpp（对齐/落拍）、rhythm_events.cpp（事件构造）视为三个可独立阶段，不整组合并；当前没有进一步拆的理由。`apply_pair_slides`（154 行）虽可独立测试（`rhythm_slide_pair_test.cpp` 8 cases），但它只接收 `CellRhythmState`、作为落拍后的一步；不共享给第二个生产调用者。
   - 测试： [rhythm_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_test.cpp>) 13、[rhythm_slide_pair_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_slide_pair_test.cpp>) 8（pair 起点/目标缺失→drop+lossy/和弦同音高歧义/tie 优先/无 TAB 的 staff 音高路径）、[assemble_rhythm_order_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/assemble_rhythm_order_test.cpp>) 1（孤儿列交错/休止上数字丢弃）、[rhythm_tie_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_tie_test.cpp>) 7。
   - 523 只比 M 多 23 行；L 档诚实——同一“落拍”阶段，所有校验/计数（`tie_dropped`、`defaulted_durations`、`orphans_written`、`pitch_mismatches`、`slide_dropped`）都归 `CellRhythmState`。
4. **结论**：**不拆，保持 L**。若按 §4 把 `rhythm_events.cpp` 的 tie/音高/弦品 helper 迁回本文件，本文件会到约 750 行但仍是单一“落拍/后处理”职责，仍 L；那是修正 helper 归属，不是继续拆本文件。
5. **可精简（只指出）**：未发现死代码/死分支；`map_slide` 的 default 是对 enum 穷举后的兜底，不属可删死分支。`apply_pair_slides` 的逐级早退（歧义→起点→中间→终点→音高）是同一校验序列，拆成小函数会传很多 `state/placed` 上下文，不建议为行数拆。

---

## 13. `src/skeleton/api/measure_cell_rows.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：516 行（去空行 503），L 档；无未提交改动。一句话职责：**把 skeleton 整格裁片切成行级 `MeasureRow` 子裁片：staff+TAB 旧两行路径与多行系统路径，并补 legacy 兼容字段及 slide 邻域像素。**
2. **结构地图**：
   - 9–11 文件职责注释；
   - 18–109 `tab_clef_cut_x`（TAB 竖排三字母的列投影检测：抹弦线、宽高/跨度门、返回右缘）；
   - 115–156 `row_has_ink`、`snap_split_to_blank`（行切线吸附空白并限相邻 staff 之间）；
   - 159–248 `fill_legacy_pair_rows`（单 staff+TAB：`find_blank_split`/中线兜底/header+签名切线、tab_box/staff_box、TAB 谱号裁切、失败 warning）；
   - 251–468 `fill_multi_row_crops`（目标行/T14 `RowCrop` 优先、几何行 vs kNumber 占位、多行空白切分/中线/snap/边界墨 warning、混合 crop y 界、逐行 header/签名左切、首格 TAB 谱号、`MeasureRow` 构造/crop切片、legacy staff_*/tab_* 兼容字段回填）；
   - 471–498 `attach_slide_margins`（左/右 0.5×TAB spacing 邻域像素）；502–514 `fill_measure_rows`（legacy_pair 分派、`attach_slide_margins`）。
3. **拆/不拆理由**：
   - 入口由 [measure_cell.cpp](<E:/Workspace/AIAOMR/src/skeleton/api/measure_cell.cpp#L432>) 调用；头声明在 [api/internal.hpp](<E:/Workspace/AIAOMR/src/skeleton/api/internal.hpp#L118>)；无第二生产调用者。两条路径是同一职责的两种输入形态，不是互不相干的事：`legacy_pair` 处理单 staff+TAB，`fill_multi_row_crops` 处理多个 staff/rows（包括 kNumber 占位、T14 crop）。
   - 测试： [multi_staff_track_matrix_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/multi_staff_track_matrix_test.cpp>) 3 cases（含直接调 `fill_measure_rows` 的多行/kNumber 用例）、[test_multi_row_keep.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_multi_row_keep.cpp>) 1（keep=false/true 逐行一致）、[test_multi_staff_target.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_multi_staff_target.cpp>)（多行优先 row.image/local_box 回退）、[test_measure_cells.cpp](<E:/Workspace/AIAOMR/src/measure/tests/unit/test_measure_cells.cpp>) 5、[measure_m21_repeat_boundary_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/measure_m21_repeat_boundary_test.cpp>) 2。
   - 516 只比 M 多 16 行，但两条路径都活跃、都由同一入口按 `legacy_pair` 分派；按路径拆成两个文件等于按历史兼容分叉，共享 `CellContext`/`MeasureCrop` 输出与同一 `tab_clef_cut_x`；不符合“独立变化原因”的硬条件。L 诚实。
4. **结论**：**不拆，保持 L**。若以后 multi-row 分支膨胀到 >1000，可以把 `fill_multi_row_crops` 里的“行框规划”（292–376）与“MeasureRow 构造/兼容字段回填”（378–468）提成同 TU 函数，不必新文件。
5. **可精简（只指出）**：首格 TAB 谱号裁切在 legacy 成功分支（217–229）、失败分支（237–246）与 multi 分支（361–376）重复三次，可抽一个“按 cut_x 调整 box/local_box/image”的局部 helper；`attach_slide_margins` 的 TAB spacing 中位数计算与 `tab_slides.cpp`/`measure` 内其它 spacing 计算思路相似，但依赖输入形态不同，不建议跨层合并。未发现死分支。

---

## 14. `src/assemble/layout/assemble.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：523 行（去空行 488），L 档；无未提交改动。一句话职责：**`assemble_layout` 的装配编排：header 默认/校验 → 显示顺序与 MeasureData 索引 → 节奏构建 → 小节展开/反复/结尾/小节线落位 → lossy 汇总 → canonical Track/Staff 构建。**
2. **结构地图**：
   - 28–53 `target_instrument`/`add_lossy`/`repeat_times`；56–123 `fill_header`（弦数/调弦/速度/转调默认与错误/ warning）；
   - 126–147 `validate_display_order`（index>0 严格递增）；149–181 `index_cells`/`measure_data_by_index`（重复格 lossy）；
   - 183–258 `BarlinePlan`/`collect_barline_plan`（反复 start/end/both、double/final、未匹配 lossy）；261–279 `collect_repeat_alternatives`（ending pass 位掩码、非法 lossy）；281–287 `count_total_measures`；
   - 289–301 `MeasureLoopState`/`MeasureCropInfo`；304–354 `prepare_crop`（多小节 count、有效拍号单源、legacy/多行 key/clef、多休止含 TAB 音符 lossy）；357–420 `append_measures`（展开、反复/结尾/小节线落位、挂 beats/slurs）；423–457 `report_assembly_losses`（固定顺序）；461–521 `assemble_layout` 总编排（header→navigations→order→cells→rhythm→barline/ending→measures→losses→canonical tracks→staff_rows）。
3. **拆/不拆理由**：
   - 产品调用：[writers/api.cpp](<E:/Workspace/AIAOMR/src/writers/api.cpp#L52>) 与 [cli/pipeline/write_stage.cpp](<E:/Workspace/AIAOMR/src/cli/pipeline/write_stage.cpp#L83>)；公共入口 [assemble/api.hpp](<E:/Workspace/AIAOMR/include/aiaomr/assemble/api.hpp#L313-L317>)。没有其他直接调用本文件 helper 的生产路径；barline/repeat 计划只在这里用。
   - 测试：[assemble_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/assemble_test.cpp>) 10 cases（多休止、拍号/调号/谱号变化+反复/结尾/导航、xN 默认 lossy、kRepeatBoth、非法输入、double/final 落位、末格反复丢失、缺拍号、MeasureData 重复/多余、crop.time 不覆盖）、[assemble_rhythm_order_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/assemble_rhythm_order_test.cpp>) 1，以及 rhythm/tie/slide/staff_pitch 系列（[rhythm_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/rhythm_test.cpp>)、[staff_pitch_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/staff_pitch_test.cpp>)、[track_assembly_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_assembly_test.cpp>)、[track_rows_test.cpp](<E:/Workspace/AIAOMR/src/assemble/tests/unit/track_rows_test.cpp>)、[write_score_test.cpp](<E:/Workspace/AIAOMR/src/writers/tests/unit/write_score_test.cpp>)）。
   - 523 仅比 M 多 23 行；所有函数在一条 `assemble_layout` 顺序里，barline/ending 汇总为 `BarlinePlan` 只服务 `append_measures`，是“装配”一个职责的子步骤。拆出 `repeat_plan.cpp` 会成单调用 helper，且 warning 顺序跨文件更难保；不值得。
4. **结论**：**不拆，保持 L**。fill_header 68 行虽自成段落，但也是装配入口前置校验，非独立模块。
5. **可精简（只指出）**：第 7 行 `#include <cstdio>` 未使用，可删；未发现死分支。注释多处强调 warning/lossy 顺序与旧实现一致，是行为契约，不应为行数改动。

---

## 15. `src/skeleton/meta/key_match.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：511 行（去空行 497），L 档；工作树 +9/−7。一句话职责：**判定“字形是调号/临时号/正文”的调号证据集：调号字形分类（模板门）、调号序列→fifths、调号线位/序位校验、紧贴符头排除与粘连 ♯ 簇分解。**
2. **结构地图**：
   - 1–31 注释、`better_score` 及 compare/coverage/precision 平局规则；
   - 34–159 `classify_key_glyph`（擦线 band 紧框、binary F1 模板族、窄竖笔门、字段/accept 门）；
   - 161–203 `resolve_key_sequence`（♯/♭/♮ 计数、混合/超 -7..7 uncertain、空不 explicit）；
   - 208–251 `key_bbox_slot_deg`（bass/treble ♯/♭ 槽位表）、`key_natural_slot_deg`（♮ 取消槽位）、`key_glyph_position_ok`；
   - 253–417 `accidental_has_tight_head`（右向 ROI 连通域、head-like 单组件/合并上下半、gap/dy/fill 等门）；
   - 419–509 `decompose_sharp_cluster`（宽块按列竖向墨程成对竖笔、slot/序位校验、`first_ordinal` 续接）。
3. **拆/不拆理由**：
   - 多调用方共享： [meta_shared.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta_shared.cpp#L585-L592>)（链末端 `is_timesig_geometry` 前判定调号/拍号）、[signature_helpers.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/signature_helpers.cpp#L405-L515>)（`scan_band_key_chain` 每项分类、线位门、next 判定）、[measure_signatures.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/measure_signatures.cpp#L87-L287>)（小节左缘调号识别与临时号排除）。`accidental_has_tight_head` 也被 `measure_signatures` 使用，是“调号 vs 临时号”判定的公共门，不是另起一类检测任务。
   - 当前 +9/−7 改动在 `accidental_has_tight_head` 尾部和 `decompose_sharp_cluster`，仍是同一“调号识别/排除”机制的证据收紧；没有新增独立入口。
   - 测试：[key_signature_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/key_signature_test.cpp>) 8 cases（含 CP5-B 紧贴同 y 符头不算调号、♯初始号后宽空心符头、粘连 ♯ 簇按双竖笔成对读出）、[treble_key_cluster_header_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_key_cluster_header_test.cpp>) 2、[treble_clef_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/treble_clef_test.cpp>) 中调号联动、[key_signature_timeline_test.cpp](<E:/Workspace/AIAOMR/src/skeleton/tests/unit/key_signature_timeline_test.cpp>) 1。
   - 511 仅比 M 多 11 行；L 档诚实。四类函数都服务于同一个判定“这个字形是不是调号、序位对不对、旁边是否紧贴真正符头；粘连簇怎么拆”，变化原因围绕同一阈值组/证据（`key_*` 阈值），拆开只增加调用面。
4. **结论**：**不拆，保持 L**。若以后过 1000，可考虑把 `accidental_has_tight_head`（165 行、含独立连通域扫描）作为“符头邻近证据”提到 `meta_shared`；但当前两个消费者都仍是调号 gate，没有独立可测边界，收益低。
5. **可精简（只指出）**：`key_bbox_slot_deg` 的 natural 分支（216–219 的 `kind == kSharp ? sharp : flat` 会把 natural 当 flat 槽）当前不可达：唯一调用之一 `key_glyph_position_ok` 在 240 行对 `kNatural` 直接 false，另一调用在 500 行明确传 `kSharp`；可注明或删 natural 语义（前提是确认未来无直接调用）。未发现其他死分支。

---

## 16. `src/purify/system/layout.cpp` — 不拆，保持 L（P3）

1. **当前行数/档位**：507 行（去空行 484），L 档；无未提交改动。一句话职责：**按 `RowPlan` 把检测到的系统带解释为 `ScoreSystem` 行布局：pattern 匹配/选择或推断，计算 core/band/deg，并产出布局 warning。**
2. **结构地图**：
   - 18–81 常量、`BandBlock`、`block_matches_row`、`make_row`、`kinds_text`；
   - 83–134 `RowMatch`/`match_pattern`（有序匹配、kNumber 不耗块、missing kept/~、未用块）；136–214 `PatternChoice`/`choose_pattern`（binding 优先、full match 多 rows 歧义、best/tied 歧义、0 匹配）；218–249 `grouping_staff_rows`（纯 staff 页分组 K）；
   - 251–283 `median_line_gap`/`system_deg`（staff 首行或 TAB 弦距/1.5 estimated）；
   - 286–360 `finalize_geometry`（rows 线 y→core/band/deg、相邻 band 不重叠、clipped）；`inferred_system`；362–372 `detected_band_rect`/`band_range`；
   - 376–505 `build_systems`（detect_params 覆写、K、bottom_band_requires_tab、`detect_system_bands_by_spacing`、纯 staff 分组警告、infer、逐带 choose/match→warnings→geometry、binding 缺失与 clipped warning）。
3. **拆/不拆理由**：
   - 入口 `build_systems` 唯一，生产调用 [system/apply.cpp](<E:/Workspace/AIAOMR/src/purify/system/apply.cpp#L83>)；其余匿名 helper 只供本入口。头 [layout.hpp](<E:/Workspace/AIAOMR/src/purify/system/layout.hpp>) 导出 `build_systems`。
   - 测试： [row_plan_layout_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/row_plan_layout_test.cpp>) 5 cases（2 staff+TAB pattern、未绑定/绑定、歧义、~ 缺失 vs kept 缺失、binding 无 system）、[system_layout_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/unit/system_layout_test.cpp>) 15 cases（推断、只 staff/丢 TAB 块、缺行、全不匹配、4 系统、页底短系统、TAB-only、band 分块等；grep 列表前 12 已列）、[purify_systems_api_test.cpp](<E:/Workspace/AIAOMR/src/purify/tests/api/purify_systems_api_test.cpp>) 7（含 RowPlan 绑定缺失页显式 warning）。
   - 507 仅比 M 多 7 行；这是 purify systems 路径拆分后的明确“布局”阶段：行匹配/选择、几何、warning 都属同一解释过程，不能把 pattern 匹配与几何再按行拆（它们通过 `PatternChoice/RowMatch` 直接串联）。L 档诚实。
4. **结论**：**不拆，保持 L**（不按 7 行差压回 M，也不拆）。当前工作树无改动。
5. **可精简（只指出）**：未发现死分支或重复块；`grouping_staff_rows` 的 `bound` vs `all` 规则是纯 staff 页警告的刻意语义，不宜合并。无需清理。

---

## 17. 汇总表

> 优先级：**P1**=下一次触碰该子域时优先做的结构整理；**P2**=可选、值得但非必须；**P3**=暂不建议动。verdict 中“保持/不拆”均指不新增拆分文件。

| # | 文件（官方行数/档） | 一句话职责 | verdict | 优先级 |
|---:|---|---|---|---|
| 1 | [row_ownership.cpp](<E:/Workspace/AIAOMR/src/purify/crop/row_ownership.cpp>)（1317 / X） | multi-staff 行墨迹归属 + 行裁片 | 不拆，保持 X（X 诚实） | P3 |
| 2 | [dump.cpp](<E:/Workspace/AIAOMR/src/assemble/evidence/dump.cpp>)（1102 / X） | canonical/alignment JSON 写 + 读回/v1 迁移/旧投影 | 可拆：X → 写 L + 读 L（非必须） | P2 |
| 3 | [validate.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/tracks/validate.cpp>)（927 / L） | tracks 模型结构/投影 + 音符节拍状态机校验 | 不拆，保持 L；以后可选 | P3 |
| 4 | [rhythm_events.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm_events.cpp>)（756 / L） | 事件构造标注 + 落拍 tie/音高辅助 | 可迁回 rhythm_align/可拆，当前保持 L | P2 |
| 5 | [meta_shared.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/meta_shared.cpp>)（674 / L） | header 谱号/列段/链/拍号/右缘共享几何 | 不拆，保持 L | P3 |
| 6 | [measure_split.cpp](<E:/Workspace/AIAOMR/src/skeleton/measure_split.cpp>)（636 / L） | 竖线/圆点/右缘/尾格证据 → 小节框 | 不拆，保持 L | P3 |
| 7 | [scan.cpp](<E:/Workspace/AIAOMR/src/measure/staff/head/scan.cpp>)（601 / L） | 符头模板粗筛→复核→去重（含和弦叠置重核） | 不拆，保持 L | P3 |
| 8 | [seam_dedupe.cpp](<E:/Workspace/AIAOMR/src/purify/stitch/system/seam_dedupe.cpp>)（597 / L） | 两带是否同一行：采样/NCC/结构/切边判据 | 不拆，保持 L（共享协议） | P3 |
| 9 | [signature_helpers.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/signature_helpers.cpp>)（577 / L） | 签名字形 helper + header 调号链/拍号落值（两组单消费者） | **拆回/回并两个调用方**（删死函数）；不回并则按调用方拆两份 | **P1** |
| 10 | [page_finalize.cpp](<E:/Workspace/AIAOMR/src/purify/page_finalize.cpp>)（568 / L） | 收口：切页/缩放/裁白边/坐标/source_id/warning | 不拆，保持 L | P3 |
| 11 | [tab_slides.cpp](<E:/Workspace/AIAOMR/src/measure/tab/tab_slides.cpp>)（551 / L） | TAB 滑音斜线几何检测 | 不拆，保持 L | P3 |
| 12 | [rhythm_align.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/rhythm_align.cpp>)（523 / L） | 对齐 TAB 列、落拍、孤儿、pair slide | 不拆，保持 L | P3 |
| 13 | [measure_cell_rows.cpp](<E:/Workspace/AIAOMR/src/skeleton/api/measure_cell_rows.cpp>)（516 / L） | 整格 → 行级 MeasureRow 子裁片/兼容字段 | 不拆，保持 L | P3 |
| 14 | [assemble.cpp](<E:/Workspace/AIAOMR/src/assemble/layout/assemble.cpp>)（523 / L） | `assemble_layout` 装配编排 | 不拆，保持 L | P3 |
| 15 | [key_match.cpp](<E:/Workspace/AIAOMR/src/skeleton/meta/key_match.cpp>)（511 / L） | 调号/临时号/正文的字形与线位/序位/簇证据 | 不拆，保持 L | P3 |
| 16 | [layout.cpp](<E:/Workspace/AIAOMR/src/purify/system/layout.cpp>)（507 / L） | RowPlan → 行匹配/推断/几何/warning | 不拆，保持 L | P3 |

计数：16 个文件；2 X + 14 L；0 个“必须拆”；1 个 P1（拆回/回并）；2 个 P2 可拆候选；13 个不拆（含 1 个“以后可选”）。

## 18. Top 3 最值得拆/调整

1. **`signature_helpers.cpp`（P1，回并/拆回，而不是拆更小）**：两条互不调用的单消费者函数组 + 42 行零调用死函数（`accidental_has_following_notehead`，已被 `key_match.cpp:253-417` 的 `accidental_has_tight_head` 取代），文件头承认是“保持 <500 行”拆分遗留；回并后 `measure_signatures.cpp` ≈690 L、`meta.cpp` ≈640 L，文件数 −1、共享头缩约 50 行，覆盖测试已按两个入口分开。证据最硬、收益确定。
2. **`assemble/evidence/dump.cpp`（P2，X → 写 L + 读 L）**：写侧约 470–490 行（M/L 边界）与读/迁移侧约 650–690 行（L）各自有独立失败模式；X 仅剩 `row_ownership` 一个，更符合“X 不藏多职责”。公共 API 与往返测试稳定，风险低—中，需一个小型只声明内部头承载写侧 name 表与 `derive_tracks_from_legacy`。
3. **`rhythm_events.cpp`（P2/P3，优先“迁回落拍辅助”到 rhythm_align，或拆出 S 级 `rhythm_ties.cpp`）**：528–754 的 tie/音高/和弦弦品 helper 基本只服务 `rhythm_align`（唯一例外 `whole_bar_rest` 有两个消费者），适合按 plan §2.1.3 回并到唯一消费者（`rhythm_align` 约 750 L，`rhythm_events` 约 529 L），无需新头；比拆成单调用小 TU 更符合既有合并原则。收益中低、非紧急。

> 紧随其后（观察项第 4）：`validate.cpp`（927 L）——结构/投影（107–413）与节奏/音符状态机（415–781）有变化原因差异，但共享 `Scope`/`DiagnosticsState` 且当前未过 1000；等触碰或增长时再按 §3 的缝拆，并新增 `validate_internal.hpp`。

## 19. 仅指出、未实施的跨文件清理清单（本次不改）

- `signature_helpers.cpp` 60–98 `accidental_has_following_notehead` 零调用，已由 `key_match.cpp::accidental_has_tight_head` 取代（文档亦确认）；删除它和 `meta_internal.hpp:224` 声明。附带：`item_box` lambda 与 `item_page_box` 重复；`479–482` 三元两支相同。
- `row_ownership.cpp`：只写不读字段 `Comp::cx`、`Comp::thick_n`、`Feat::deg`；604–608 冗余二次拷贝；591–601 重复赋值。
- `rhythm_events.cpp`：`totals_of` 不使用 `bar_ticks`（`(void)bar_ticks;`）；`event_of_head` 构造两处重复；leading-rest 与 `whole_bar_rest` 时值搜索重复。
- `seam_dedupe.cpp`：`row_ncc_window_with_offset` 无非零 offset 外部调用，可收成单一入口并清理 `system_internal.hpp` 声明/旧注释；`kMaxRowShift` 两处定义、两套 shift+NCC 循环可共享 helper。
- `page_finalize.cpp`：`join_source_ids` 与 `source_names_for_page` 两套相同命名逻辑；16 个遗留 `inline` 定义；`median_of` 可为 const 引用。
- `tab_slides.cpp`：未使用 `<cstdio>/<cstdlib>`；跨边半截线与 `filter_segment` 的几何判据重复可抽 helper。
- `assemble.cpp`：未使用 `<cstdio>`；`validate.cpp` 末尾两段 slide-pending 报告循环/`validate_note` 两个分支的 tie 检查可小去重；`measure_cell_rows.cpp` 三处首格 TAB 谱号裁切可抽 helper。
- 以上均为“只指出”，没有改源码；本次不验证任何测试状态。报告结束。
