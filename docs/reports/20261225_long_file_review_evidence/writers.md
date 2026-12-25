# 长 C++ 文件审阅（writers / assemble / purify / CLI 测试）

日期：2026-12-25。范围：任务列出的 6 个文件 + 补充的 `src/cli/tests/unit/paths_test.cpp`，共 7 个。  
性质：只读架构审阅；未修改源码 / 测试 / 档位登记，未构建、未跑测试、未做 git 操作。本报告是唯一写入文件。  
行数口径：统一用官方口径 `len(Path(f).read_text(encoding='utf-8').splitlines())`，已实测；简报中的旧数
为去空行口径，本报告全部用官方数。文中路径均相对工作目录 `E:\Workspace\AIAOMR`。

判断依据：

- `docs/archive/plan/20261221_file_merge_plan.md` §2.1（第 43–55 行）：先说清一句话职责；混装才按变化原因拆；
  行数只是触发复核；稳定共享协议 / 多调用方 / 可独立测试才留独立模块；只有一个调用方、只是按行搬尾部的
  helper 不是模块。
- `tools/file_size_tiers.py`：S≤300、M≤500、L≤1000、X 无上限；7 个文件当前均登记为 L（第 384–388、
  399–404 行；`paths_test.cpp` 为第 388 行）。L 余量按 `1000 - 实测行数` 计。
- `docs/architecture/outline.md` §1.6、`docs/architecture/module_contracts.md` §2.7（writers）、
  `docs/spec/gp7_format_notes.md`、`docs/reports/20261224_gp7_migration_audit.md`（最近一次 MusicXML
  拆分与 GP7 审计）及 `docs/reports/20261224_accidental_scope.md`（`track_rows_test` 扩容记录）。

---

## 1. `src/writers/musicxml.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **602 行**；登记 **L**（余量 398）；`tools/file_size_tiers.py:399`。
- 一句话：把已校验的 canonical 文档按 MusicXML 4.0 score-partwise 序列化，负责 tie/slur 落点、
  staff/voice 时间游标与备份/推进，并直接写文件返回 `WriteResult`。写前结构规划与诊断已不在本文件。

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–19 | includes；文件头说明（第 17–19 行明确职责：tie/slur 布局 + 元素序列化 + 时间游标） |
| 21–37 | 匿名 namespace 别名；`kDefaultVoiceStride = 4` |
| 39–58 | tie/slur 局部记账类型：`NoteTieFlags`、`MeasureTies`/`PartTies`、`MeasureSlurs`、`TiePreviousNote` |
| 60–104 | `xml_escape`、`duration_type` |
| 106–259 | 片段写出器：休止/整小节休止/文字/forward/backup（106–143）；key/clef/attributes（145–194）；左右小节线/tempo/导航/pitch（196–259） |
| 268–324 | `build_measure_ties`：按 (staff, voice) 跨小节找紧邻前拍同音高起点，休止/空拍清链 |
| 326–393 | `write_voice`：单 voice 拍输出；note 级 `<note>`、tie、slur notations、和弦/休止/`kEmpty` 的 forward |
| 395–431 | `effective_absent_measure`（缺席小节按 Staff 初值+变化曲线推生效 key/clef）；`voice_stride_for` |
| 435–600 | 公开入口 `write_musicxml`：选轨/规划/诊断与 strict 拦截（438–454）；XML prolog/part-list（455–471）；逐轨逐小节属性/barline/导航/每 staff slur 与 voice 单元/backup-forward/收尾（472–569）；同步写文件（570–589）、填 `WriteResult`（590–599） |

尺度：XML 相关本地 helper 约 300 行，入口约 166 行；没有第二个对外入口，helper 全在匿名 namespace。

### 3) 证据化判断：**不应拆（保留 L）**

- **真正可分离的职责已经拆走**。`src/writers/musicxml_plan.hpp:3–5` 明确定位：写前规划/诊断归 plan，
  `musicxml.cpp` 只做 tie/slur 布局与序列化；`musicxml_plan.cpp`（378 行，M）承载 `build_structure_plan`
  （84 行起）与 `collect_diagnostics`（169 行起）。`docs/reports/20261224_gp7_migration_audit.md:25`
  记录：`musicxml.cpp` 1000 → 602，新增 plan 67+378 行，纯搬移、15 个测试通过、`tempruyuan` 字节相同；
  当前余量 398。现在再拆，等于把刚归拢好的“结构/诊断 vs 序列化”边界继续按标签切碎。
- **剩余部分是同一序列化机制**。`write_musicxml` 的每一段都依赖同一组局部类型和输出顺序：tie 记账
  → slur number 分配 → voice 单元 → backup/forward 回退量 `max(total, ticks)` → 右小节线；元素标签和
  游标顺序必须成对修改，测试也主要通过同一份 XML 检查前后位置。分拆“元素写入数组 / tie-layout /
  voice 游标”会要求导出局部类型或新增内部头，调用方仍只有 `write_musicxml` 一个（多调用方、稳定协议
  均不成立）。
- **行数不是理由**：602 < 1000，L 档诚实。音乐 XML 要素多但都服务于一个目标格式，不像 `paths_test`
  那样能清晰列出互不相干的变化面。若未来只涨到 ~1000 且仍是这一机制，先按 §2.1 复核是否诚实升 X 或
  做 TU 内函数化，不建议再按标签新建文件。
- **回归锚点**：现有 `[writers][musicxml]` 15 case / 17 SECTION；上一次拆分已有字节基线证据（审计报告
  第 62 行 `tempruyuan` SHA 不变）。本文件不需要为“结构规划”新开拆分。

### 4) 不拆的理由与后续触发 / 验证

- 不拆：单一职责（MusicXML 文本编码）+ 唯一入口 + 匿名 helper；逻辑边界是“XML 里的先后依赖”，按文件
  切会把一个序列化机制拆成多个单调用片段，且净增头/接口行。
- 后续触发：仅当增长至超过 1000 且入口/游标逻辑显著变复杂时，先做 **TU 内** 提取（如把 484–558 的
  逐小节 voice 单元/回退逻辑收为 `write_measure` 局部函数），再评估是否仍是一机制；当前不做。
- 验证（若以后做 TU 内整理）：`aiaomr_writers_tests.exe "[musicxml]"`；已有输出基线对比 `.musicxml`
  字节；不涉及 `musicxml_plan` 的结构测试则不应变化。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- 未发现可删的死代码或明显重复序列化实现；上一轮已清掉冗余 guard/未用 include（审计报告第 26 行）。
  不建议为压行数重写标签拼接。
- 仅可读性整理：`write_musicxml` 里 per-staff 的 `staff_slurs`、`staff_voices`、`staff_has_beats`
  靠平行下标对齐（505–558），可收成一个局部 struct；不减行，当前不必要。

---

## 2. `src/writers/gp7/gpif.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **674 行**；登记 **L**（余量 326）；`src/writers/gp7/gpif.cpp` 在 `tools/file_size_tiers.py:400`。
- 一句话：GP7 格式可表示范围校验 + 把所选 canonical 轨投影为 GPIF 值对象，并按固定顺序累积投影期
  warning / lossy。GPIF XML、PartConfiguration、ZIP、落盘分别已在别的文件。

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–39 | includes、设计口径（TAB/pitched-only、移调、tie/slur、precondition）与已知校验分工 |
| 46–89 | “旧单轨文档”分支：`synthesize_legacy` 合成 `bass` TAB 轨（canonical 不经过） |
| 91–150 | `KeyResolution` + `resolve_written_keys`：MasterBar 跨轨共享 key、首 known key、缺/冲突计数与小节号 |
| 154–212 | `validate_gp7_format`：tempo 30..320；legacy 头部（tuning/string_count/fret_count/clef_transpose）；canonical 所选轨 program/缺省 |
| 214–672 | `project_gp7`（约 459 行，单一长函数）：legacy/轨道 resolve（216–228）→ key 冲突/未知 warning+lossy（229–265）→ 逐轨（277–588）：轨头/调弦/程序、每小节 clef 曲线、slur OR/Legato（338–401）、voice 0..3 检查与分桶（403–419）、note 投影与 TAB/pitched-only 错误（435–534）、tie 链扫描（542–586）→ 全局 warning/lossy（590–670） |

### 3) 证据化判断：**不应拆（保留 L）**

- **外层阶段已经分开**：`gpif_xml.cpp`（433 行）只做值对象→XML/PartConfiguration；`write.cpp`（180 行）
  只做入口校验编排/strict/ZIP/原子落盘；`zip.cpp` 只做容器。`gpif.cpp` 剩下的是同一格式契约的
  “检查能否表示 + 投影成值对象”，这是 GP7 写层唯一需要同步维护的语义面。审计报告第 11–12 行结论即
  “主链路职责清楚，不建议为压行数硬拆”。
- **校验与投影耦合，且只有一个消费方**：`gpif.hpp:80–85`、`gpif.cpp:36–39` 明确 precondition：
  `write_gp7` 先 `validate_score` + `validate_gp7_format`，再 `project_gp7`；第 294 行直接依赖
  `validate_gp7_format` 已保证 `resolve_program` 有值。两者是前后置条件的一对，不是独立模块。
  `validate_gp7_format` 和 `project_gp7` 的外部调用都只来自 `write.cpp:104/111`；若把校验搬成
  `gpif_validate.cpp`，只是新增单调用片段并让格式上限在两处漂移。
- **长函数不等于文件混装**：`project_gp7` 的 459 行确实长，但内部是固定顺序的一次投影：选轨/key →
  逐轨逐 staff/拍/音 → tie → 投影 lossy；同一组局部计数 `slur_*`/`ghost_count`/`tie_*` 只在末尾聚合，
  warning/lossy 顺序是契约（`gp7_format_notes.md` §5、`outline.md` §1.6）。审计报告第 37–39 行已明确：
  可拆 `project_track`/`link_ties`/`append_projection_diagnostics`，但“净增行数、必须保持 error/warning/
  lossy 顺序与文案逐字不变；本轮保留为后续可读性改进”。这是 TU 内分段，不是文件级拆分。
- 674 仍留 326 到 L 上限，当前没有“必须为行数处理”的压力；拆 file 增加内部头/导出面，收益远低于风险。

### 4) 不拆的理由与后续触发 / 验证

- 不拆：单一格式契约（validate+project）使“能校验的范围”与“投影分支/错误”保持同处；xml/zip/入口已
  分开，无剩余独立边界。
- 若后续增长超过 1000 或同函数新增多类规则：优先在 **`gpif.cpp` 内部**提取 `project_track`、
  `link_ties`、`append_projection_lossies`（保留 `Gp7Projection`/计数入参），再判断是否真有独立协议；
  不先按函数切新 `.cpp`。若最终仍需切，必须以现有字节/错误顺序做回归锚点。
- 回归锚点：`aiaomr_writers_tests.exe "[gp7]"`（6 case）；真实写出的 `.gp` 字节/读回证据见
  `gp7_format_notes.md §7` 与审计报告第 62–63 行。任何 TU 内提取都要求 output/警告顺序不变。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- **可抽的重复构造**：`project_gp7` 有 7 处重复拼 `track '<id>': measure <n>: ...` 错误前缀
  （409–414、458–462、467–471、477–481、490–495、505–509、514–517）。可加局部 `where(header.id, number)`
   helper 缩短约 20–30 行；必须逐字保留现有错误文案与顺序。属于内聚性整理，不是拆文件的前奏。
- **可读性候选（不现在改）**：slur OR/重叠判定（338–401）、tie 链扫描（542–586）、warning/lossy 聚合
  （590–670）各自是清晰阶段，可作局部 helper；会增函数边界/净行，且改动风险集中在顺序/计数。
- 未发现可删死代码或重复校验；审计报告第 27 行记录不可达预校验已清掉，本轮不再重复“精简”名义删分支。

---

## 3. `src/writers/tests/unit/musicxml_test.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **868 行**；登记 **L**（余量 132）；`tools/file_size_tiers.py:402`。
- 一句话：`write_musicxml` 公有行为的回归集合——音符/休止/voice 计时、tie/slur、双谱表、结构记号/
  导航/tempo、诊断与 strict 不落盘。

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–24 | 头注释、includes、测试 support `using` |
| 28–129 | 本地 helper：`has_warning`（28–32）、`count_of`（34–41）；文档构造器 `single_measure_document`（44–59）、`voice_beat`（61–65）、`piano_beat`/`piano_quarters`（67–81）、`staff_def`（83–93）、`piano_measure`（95–101）、`piano_document`（103–119）、`measure_xml`（121–129） |
| 133–167 | 单谱表写谱音高/调号/移调/整小节休止（2 SECTION） |
| 169–268 | tie/slur；`kEmpty` 不伪装休止且标 incomplete/strict；非法 slur 跳过记 `slur_out_of_range`（3 case） |
| 270–340 | 空小节按拍号写整小节休止时长；缺 `written_pitch` E_WRITE（2 case） |
| 342–381 | 非法 beat 形态（normal 无音/rest 带音/empty 带音，3 SECTION） |
| 383–547 | 多 voice backup/forward（3 SECTION）；双谱表 staves/clef/staff/voice、双声部对齐、双谱表 tie（3 SECTION，2 case） |
| 549–601 | 双谱表 `kEmpty`、空小节/缺席按 staff 整小节休止 |
| 603–807 | repeat/ending/barline（3 SECTION）；六种 navigation 与越界去重（2 SECTION）；tempo 仅首小节/0 不写（1 SECTION） |
| 809–868 | 逐 staff key/clef 变化；未知 key/clef 的 warning/lossy（2 case） |

合计 **15 TEST_CASE、17 SECTION**；8 个 case 无 SECTION。15 个 case 均调用 `write_musicxml`，断言真实
XML 片段/`WriteResult`/strict 不落盘，没有 fixture 自检或纯映射表。

### 3) 证据化判断：**不应拆（保留 L）；接近上限，先设触发条件**

- **只是自然的场景集合，不是多子域硬塞**。全部围绕同一 `write_musicxml` 契约：正常序列化、两谱表
  扩展、结构记号、错误/lossy/strict。SECTION 分组按“同一输出的不同方面”，共用构造器与
  `measure_xml`/`count_of` 观察输出。测试数量多和单 case 长来自 XML 断言粒度，不是拆分依据。
- **拆分会把共享夹具拆开**。`single_measure_document`（44–59）被单谱表/非法 slur/空拍/坏 beat/
  voice 等大量 case 复用；`piano_document`/`piano_measure`/`staff_def`/`piano_quarters` 服务 4 个双谱表
  case；`measure_xml` 用于几乎全部结构/双谱表断言。若按“结构记号 vs 音符序列化 vs 错误”拆文件，需要
  把这些 builder/helper 搬入新的独立夹具头（约 100+ 行）或复制多份，而原文件仍约 650 行，收益主要是
  文件数量变多、回归仍需跑同一个 `aiaomr_writers_tests`，没有独立调用方/独立编译单元收益。
- **当前 868 < 1000，余量 132**；现有回归已被前一审计确认全部保留（审计报告第 46 行）。因此本轮不动。
- **触发点**：若新增结构/nav/tempo 测试使总量超过 1000，先做共享 helper 去重，并只在“结构记号”形成
  独立变化面时考虑抽出 `musicxml_structure_test.cpp`（候选为 603–807，约 205 行/3 case，另需共享
  `musicxml_fixtures.hpp` 约 100+ 行）。这会增加总行/测试私有头，需先证明维护收益，不是默认路径。

### 4) 不拆的理由 / 以后拆分边界（备选，不现在执行）

- 不拆：单一目标格式的公有行为集合，共享同一个被测入口和文档/XML 观察器；按主题切只会碎化夹具，
  没有稳定共享协议需要独立文件。
- 以后若拆（仅作记录）：保持 `single_measure_document`、`piano_*`、`staff_def`、`measure_xml`、
  `count_of` 在共享夹具头；结构组（603–807）独立后，主文件约 650–680 行（仍 L），新文件约
  250–300 行（含 includes/共享头引入，S/M 边界实测后定档）；共享头约 110–140 行，独立登记（S/M）。
  需重新配 CMake，跑 `[musicxml]` 与整个 writers 套件；当前收益不足，不提出执行。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- `has_warning`（28–32）与 `count_of`（34–41）和 `gp7_test.cpp:29–46` 语义重复（同 target 两个 TU）；
  可并入已有 `multitrack_fixtures.hpp`（306 行 L，加约 20 行仍 L）或 writer 测试小 support 头，减少
  重复约 15–20 行。审计报告第 46–48 行已把“重复 builder 跨测试抽取”留作下次触及测试时做；不建议为了
  拆文件而先搬。
- `single_measure_document` 与 `gp7_test.cpp:48–61` 的 `slur_document` 同形但不完全相同；可合并通用
  最小文档构造器，但两张格式的断言不同，优先只抽真正无格式语义的 `has_warning/count_of/measure_xml`。
- 文件头注释（1–2 行）只提“静默降级/单谱表基础”，已落后于现状（双谱表/结构/nav/tempo）；下次触及
  时补一句范围即可。
- 不建议删任何回归：15 个 case 各自覆盖 fail-loud、strict 不落盘、字节排序/`forward`/`backup` 或结构
  去重，未见重复场景。`two_staff_document()`/`simple_document()` 来自共享夹具，勿再在本地复制。

---

## 4. `src/assemble/tests/unit/track_rows_test.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **850 行**；登记 **L**（余量 150）；`src/assemble/tests/unit/track_rows_test.cpp`，
  `tools/file_size_tiers.py` L 段。
- 一句话：`assemble_layout(..., staff_rows)` 对非目标 per-row `StaffRowSymbols` 的消费回归：生成
  beats/写谱 pitch/rest、tie/slur、row-local 帧、逐格生效 clef/key、临时号继承；目标 TAB 链保持不变。

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–20 | 头注释（T18B-Consumer / T17 rows）；includes、namespace 别名 |
| 22–147 | helper：`make_heads`（22–43）、`make_whole_rest`（45–54）、`row_base`（56–72）、`staff_row`（74–88）、`tab_row`（90–98）、`fill_crop_rows`（100–115）、`make_target_measures`（117–139）、`metadata`（141–147） |
| 149–193 | `skeleton_fixture`：2 系统、vocal/piano(2 staff)/bass+TAB，3 小节；**仅第 199 行调用一次** |
| 197–350 | **T18B-Consumer 基础**：非目标 vocal/piano staff-only 生成 4 拍/整小节休止/缺席；target TAB 不变；target/all/vocal `validate_score`；v2 JSON 往返 |
| 352–449 | **非目标行跨小节 tie + slur**（hammer-on 0→1；右小节 `from_head=-1` tie；写谱音高） |
| 451–528 | **row-local 帧**：非目标行 symbols 以 `local_box` 对齐 rest（否则符号错序） |
| 530–712 | **T23**：目标/非目标逐格生效 clef/key（unknown→已知、变化曲线、written pitch 随格内 key） |
| 714–850 | **CP5-A**：非目标 staff-only 临时号作用域（♯→沿用→♮→沿用）；target 音高仍只取 string/fret |

合计 **5 TEST_CASE、0 SECTION**；每个 case 都走同一个 `assemble_layout` 非目标行消费入口，均为真实回归。

### 3) 证据化判断：**不应拆（保留 L）；先整理夹具构造**

- **同一集成路径的自然场景集合**。5 个 case 是同一 consumer 的 5 个行为面（基础生成、tie/slur、
  row-local 帧、T23 生效 soft meta/clef/key、CP5 临时号）；共享同一批输入类型与期望形状。任务编号
  T18B / T23 / CP5-A 不同，但都经 `apply_staff_rows` 这条路径落地；按编号拆文件会把一条行为的回归
  分散到三处。
- **文档也把它们作为一条回归线保留**：`docs/reports/20261224_accidental_scope.md:72–78` 记录该文件
  850 行 L，“新增集成 case…；既有 1–4 与 T23 曲线用例保留”。即 CP5 不是另起模块，而是追加到同一
  consumer 回归集。本审阅与之一致，不重拆。
- **长度来自内联数据而非多个子域**：每个 case 自带完整 skeleton（track/row/system/crop）和
  MeasureResult 表格，并与精确 pitch/beat/key/validation 断言对应；这些数据是场景语义的一部分。
  没有独立 fixture 自检、没有重复用例；只是测试数少（5）而每例长。
- 850 仍小于 1000（余量 150）；若为压到 M 而拆，必须新建共享 fixture 头或复制约百行 setup，造成
  “改一个字段要改三四文件”，违背 §2.1 第 2 条。

### 4) 不拆的理由与后续触发 / 验证

- 不拆：单一 consumer 集成行为、5 个自然独立回归；拆只会把共享夹具和场景数据拆碎。
- 后续触发：若超过 1000，先在**同文件**提取参数化夹具 builder（见下），通常会减少几十行；若去重后
  仍 >1000，且 T23 的 per-cell meta 与 CP5 的 accidental 继承已各自拥有独立公共入口/需要单独回归集，
  才考虑拆 `track_rows_meta_test.cpp` / `track_rows_accidental_test.cpp` 并抽共享 `track_rows_fixtures.hpp`；
  当前不满足“独立调用方/稳定共享协议”条件。
- 验证（若做 TU 内夹具整理）：`aiaomr_assemble_tests.exe "[assemble][track][rows]"`（5 个 case 均带此
  tag）；另可跑全 `aiaomr_assemble_tests.exe`。不涉及生产接口，行为期望不变。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- **最明确的重复是测试 setup**：
  - 第 2/3/5 个 case 各自手写相同的 3-row system + 单 crop + 4 列 MeasureResult（354–396、453–496、
    716–761）；`make_target_measures()` 只在 200/619 被调用，未覆盖这三处；
  - `skeleton_fixture()` 只在第 199 行使用，其他 case 重复“string_count/target/clef/key/time_signatures
    + system rows + crop 循环”的骨架；
  - 可抽 2–3 个**小**局部 helper（如 `make_single_system_crop(rows, x_range...)`、`make_measure_result`
    重载/常量列），预计消去约 50–100 行同形构造，同时保留每 case 的真实几何/元数据差异与注释。
    不要做成把所有 scenario 压成一张大表——这些差异正是回归语义。
- `staff_row`（9 参）/`row_base`（10 参）调用重复且难读；若后续还要加多轨场景，可考虑小配置 struct
  或默认参数，但不是本轮必要改动。
- 5 个 case 的 `validate_score` 断言（如 325–340、442–448、523–527、696–711、840–849）是“消费后模型
  合法”的一部分，不是重复测试；保留。
- 未见可删的测试或工具函数；`make_whole_rest` 等都有调用。

---

## 5. `src/assemble/tests/unit/track_model_test.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **756 行**；登记 **L**（余量 244）；`src/assemble/tests/unit/track_model_test.cpp` L 段。
- 一句话：canonical track/staff/pitch 模型契约回归——公共 pitch 拼写 helper、v2 JSON 往返、v1 迁移、
  `validate_score` 模型不变量/旧投影/选轨、坏 JSON 拒绝。**其中首条 `pitch` case 实际属于 common 值工具。**

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–16 | 头注释（T18A canonical 模型）；includes、namespace 别名 |
| 17–61 | builder：`note_beat`/`rest_beat`/`tab_note`/`staff_note`/`staff_measure` |
| 63–95 | `sync_target_projection`：把 target staff 内容同步到旧 `Measure` 投影/header；仅被 257 调用 |
| 97–259 | `canonical_document()`：3 小节 3 轨（vocal 非目标/第 2 小节缺席；bass 目标 TAB+换调；piano 双 staff），预先投影 |
| 261–287 | 校验断言 helper：`has_error_containing` / `has_warning_containing` / `has_lossy_code` |
| 291–345 | **`pitch` 单测**：`common::pitch_midi/pitch_valid/parse_pitch_step/pitch_from_midi` 的 MIDI↔拼写、降/升号调、边界 |
| 347–407 | v2 往返：多轨/staff/写谱音高/缺席/key_changes |
| 409–464 | v1 / 缺 `schema_version` 旧单轨迁移 target-only |
| 466–523 | `validate_score`：缺席/target/measure_index/对齐/effective clef-key/key_changes/staff 一致（7 SECTION） |
| 525–570 | `validate_score`：写谱 pitch/移调/TAB 交叉校验（5 SECTION） |
| 572–620 | 旧目标投影一致性（可选投影）/canonical-only 跳投影/unknown key 比对（3 SECTION） |
| 622–652 | 选轨校验：target-only / selected vocal / all / unknown id 的错误与 lossy 归属 |
| 654–702 | 目标-only 校验的 warnings/lossy 与旧单轨迁移路径一致 |
| 704–756 | v2 坏 JSON：schema/tracks/target/pitch/note 字段/key-cleft 枚举，未知键忽略（6 SECTION） |

合计 **9 TEST_CASE、21 SECTION**。`canonical_document()` 被直接调用 24 次，是其余 8 个 case 的共同夹具；
`sync_target_projection` 只在构造 `canonical_document()` 时用一次。

### 3) 证据化判断：**可拆但收益低 / 以后（仅 `pitch` 用例；主体保留 L，不拆）**

- **主体是一个模型契约域**：9 个 case 中 8 个都依赖同一个 `canonical_document()`，范围是“canonical 模型
  能否正确往返、迁移、校验、选轨”。model/JSON/validation 三个观察面共享同一份夹具和对象不变量；若
  按它们拆文件，需要抽约 270–300 行的共享 `track_fixtures.hpp`（builders + `sync_target_projection`
  + 163 行 fixture + 校验 helper）并复制 include/ns；总行数上升，原有依赖关系并未变成独立模块。当前
  756 行 L 余量 244，不值得为分类美学付这个成本。
- **唯一真正的跨子域 slip 是 `pitch` case（291–345）**：它只调用 `common::pitch_*`，不碰任何
  `assemble::Track/ScoreDocument`；`include/aiaomr/common/pitch.hpp:3` 写明 Pitch/pitch helper 由
  T18A **归 common**，由 T17/T19D 共用。它更自然的归属是 `src/common/tests/unit/` 的独立小测试；这是
  “common 值工具契约”与“assemble canonical 模型契约”两个独立子域/层，而非测试数量问题。收益小（仅
  ~55 行，已随 assemble 套件运行、无行为风险），所以列为**可拆但低收益/以后**，不要求本轮执行。
- 主体不拆：model 校验/JSON 往返是一个 `ScoreDocument` 契约的多个面，共享 fixture 的复用度很高
  （约 24 处），拆会碎化。当前结论不是“必须拆”。

### 4) 拆分边界（若以后执行，优先只做 pitch；主体边界备选）

- **低风险、建议在触及 common 测试时做**：
  - 新增 `src/common/tests/unit/pitch_test.cpp`（约 60–65 行，S）：移入 291–345 的 `pitch` TEST_CASE，
    只 include `aiaomr/common/api.hpp`/`common/pitch.hpp` + Catch，tag 可保留 `[pitch]`（或加 `[common][pitch]`）；
  - `track_model_test.cpp` 删除 291–345 后约 701 行，仍 L；行为断言不删；
  - `tools/file_size_tiers.py` 新增 `pitch_test.cpp` 到 S；`common` 测试 target 会自动 glob 新 cpp，但需
    重配；登记不改 `track_model_test`（仍 L）。
  - 命令：`.\tools\configure_dev.ps1`；`cmake --build build/ninja --target aiaomr_common_tests aiaomr_assemble_tests -j 20`；
    `build\ninja\src\common\aiaomr_common_tests.exe`；`build\ninja\src\assemble\aiaomr_assemble_tests.exe`。
    预期原文件 9→8 cases、common 新增 1 case；无 production/API 改动。
- **仅当主体 >1000 或 model/validate 拥有独立负责人时**再评估：抽 `track_fixtures.hpp`（约 270–300 行，
    含 17–95、97–259、261–287；按 300 线浮动登记 S/M），拆 `track_model_test.cpp`（JSON 往返/迁移/坏
    JSON，约 250–300 行）与 `track_validate_test.cpp`（校验段 466–702，约 250–330 行；或并入现有 84 行
    `validate_score_test.cpp` 到约 330–400 行）。这会增加总行和文件，当前收益不足，不建议现在动。
- 风险：搬 `pitch` 时测试二进制/断言计数变化属预期（套件间转移）；必须保持 `canonical_document` 与段
  内断言不动；新 cpp 未重配会被漏编。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- 上述 `pitch` 用例迁移是唯一明确的“归位”机会（约 −55 行原文件）。
- 17–61 的 builder 与 `src/writers/tests/unit/multitrack_fixtures.hpp:30–74` 同名同形（`note_beat`/
  `rest_beat`/`tab_note`/`staff_note`/`staff_measure`），属于**跨层测试夹具重复**；由于 assemble 测试
  不应依赖 writers 测试头，且共用头会引入跨层 include 风险，不建议为去重合并；保持各自层内独立更稳。
- `sync_target_projection`（63–95）只被 `canonical_document()` 第 257 行调用；可作为该 fixture 的内部
  步骤，但它是清楚的命名 helper，保留反而可读。
- 没有可删的测试；三个断言 helper 各自服务不同返回字段，保留。`has_warning_containing` 等不是重复的
  `has_error_containing`（字段不同），不要合并成泛型。

---

## 6. `src/purify/tests/unit/system_layout_test.cpp`

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **588 行**；登记 **L**（余量 412）；`src/purify/tests/unit/system_layout_test.cpp`，
  `tools/file_size_tiers.py` L 段。
- 一句话：purify “系统带检测 → 行配对/layout”回归：用合成 staff/TAB 线图覆盖
  `detect_system_bands[_by_spacing]` 的块的几何分组与 `build_systems` 的推断/声明配对、短带、无 TAB
  歧义、贴谱线横梁清理。

### 2) 结构地图

| 区间 | 内容 |
|---|---|
| 1–25 | includes、`using` 内部入口/参数（`build_systems`、`detect_system_bands*`、`GrayImage`、`SystemBand`/`SystemLayoutParams`） |
| 27–57 | 合成图基元：`blank`、`paint_line`、`paint_line_span`、`paint_lines` |
| 59–150 | 页面 fixture：`staff_tab_page`、`stitched_page`、`tight_systems_page`、`missing_tab_string_page`、`tab_only_page`、`short_bottom_band_page` |
| 152–220 | `multi_staff_tab_page`、`no_tab_page`、`short_bottom_staff_only_page`、`beam_rows_above_staff_page` |
| 222–255 | harness：`layout`/`infer_layout`（build_systems 包装）、`staff_rows`、`has_warning`、`check_full_rows` |
| 259–431 | **10 个 `[purify][system][layout]` case**：空声明推断（259–278）、只声明 staff 丢 TAB（280–293）、缺行 mismatch（295–309）、全不匹配丢带（311–324）、stitched 4 系统（326–347）、页底短带 deg（349–365）、纯 staff 页底短带（367–382）、紧邻系统不并（384–400）、缺 TAB 弦仍拼块（402–415）、TAB-only 推断（417–431） |
| 433–588 | **5 个 `[purify][system][band]` case**：1 staff+1 TAB 旧两槽/双检测路径（433–455）、N staff+TAB（457–495）、无 TAB 11 staff 分组（497–520）、无 TAB 2×11 与声明不整除歧义（522–552）、贴谱线横梁不把 5 线 staff 变 oversized（554–588） |

合计 **15 TEST_CASE、0 SECTION**；10 个通过 `build_systems`，5 个主要直接测 detector（其中多数组也再调
`layout` 验证下游）。所有 page fixture 均被使用，没有空构造器。

### 3) 证据化判断：**不应拆（保留 L）**

- **单一几何机制**：合成图 → 线块/带 → 行配对/deg/警告；`detect_system_bands_by_spacing` 和
  `build_systems` 是前后相连的两段，后 5 个 band case 同时断言 `build_systems` 的结果（如 475–493、
  571–587），前 10 个 layout case 也依赖相同块检测与同一批合成页面（`staff_tab_page` 用于 259/280/433）。
  拆成 `band_test` / `layout_test` 会把同一几何因果链拆开，必须复制或外移 fixture，改一个线距场景要
  动多文件，违背“修改集中”。
- **测试组是自然场景集合**：15 个 case 各自对应一个结构边界/真实 bug 形态（拼接页、短带、紧邻、缺弦、
  无 TAB 声明歧义、横梁行）；数量 15 不是拆分理由，组内断言均为真实 `ScoreSystem`/`SystemBand` 几何。
  没有 fixture 自检或纯枚举表。
- **588 行对 L 来说余量很大（412）**；现有布局核心 `src/purify/system/layout.cpp` 507 行、`band.cpp` 350 行
  已按机制分离，测试只验证组合结果，不需要跟着 detector/consumer 再造文件边界。
- 审计依据 `docs/archive/review/20261214_audit_evidence/layer_purify.md`（第 97 行所列覆盖）与保留决定
  `docs/archive/plan/20261221_purify_perf_test_cleanup.md`（第 107 行）都把 `system_layout_test` 列为要保留的
  行配对/丢行/短带边界测试；本轮不删不改。

### 4) 不拆的理由与后续触发 / 验证

- 不拆：同一系统排布机制及其端到端结果；检测测试与 layout 测试共享页面几何，不能独立变化而不互改。
- 若未来 >1000：先把合成页面/画线 helper 抽为 purify 测试共享夹具（也可同时解掉与
  `row_plan_layout_test.cpp` 的重复），再按变化面评估是否拆 band/layout；当前不建议。
- 验证（若做 TU 内 helper 共享）：`aiaomr_purify_tests.exe "[purify][system]"`（15 case：前 10 带
  `[layout]`，后 5 带 `[band]`，均有 `[purify][system]`）；整层 purify 测试另跑。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- **明确重复代码**：`blank`（27–33）、`paint_line`（35–42）与
  `src/purify/tests/unit/row_plan_layout_test.cpp:29–41` 的实现相同；后者还有 `paint_staff`/`paint_tab`。
  若触及 purify 测试，可抽到共有测试夹具（现有 `src/purify/tests/support.hpp` 88 行，或小页面 fixture
  头），消除两份拷贝并防第三份。约 20–25 行重复，不改变断言；当前不为此单独开任务。
- 同文件 helper 使用不一致：`has_warning`（244–246）只被后 4 个 band case 使用（492–493、511、518–519、
  542–543、550–551、584–587），前 7 个 layout case 仍直接写 `aiaomr::test_support::has_warning_code(...)`
  （269、277、292、307–308、323、346）；统一走本地包装可缩短/统一断言行，纯可读性。
- 不建议把 `short_bottom_band_page` / `short_bottom_staff_only_page`、或各 `no_tab_page` 调用压成通用
  参数表；它们的线距/宽度/声明差异正是回归意图，保留注释与具体几何。
- 无死页构造器或重复 case；15 个回归均保留。

---

## 7. `src/cli/tests/unit/paths_test.cpp`（补充纳入）

### 1) 行数 / 档位 / 一句话职责

- 官方实测 **543 行**；登记 **L**（余量 457）；`tools/file_size_tiers.py:388`。
- **一句话无法说清，实际是四个独立子域**：① `--input` 顺序/自然排序（paths.cpp）；② review 清理路径
  安全（options.hpp）；③ provider/stub-path 参数解析（options.hpp）；④ `--rows`/`--instruments`/
  `--write-tracks` 语法（rows.cpp）。文件名只覆盖第①项（1–109，约 20%），其余测试与路径无关。

### 2) 结构地图

| 区间 | 内容 | 实际被测生产面 |
|---|---|---|
| 1–17 | 头注释（只写 `--input` 顺序）；includes、aliases；`using write_text` | — |
| 18–74 | 本地临时目录 helper：`make_temp_root`（22–49，chrono 唯名 + 系统 tmp/acl 失败回落 cwd）、`make_temp_dir`（51–63，建 b/a/c.png）、`names`（65–72） | 仅测试辅助 |
| 76–109 | **路径 3 case**：多文件保持给定顺序（76–88）；目录按文件名自然序（90–100）；`natural_less` 超长数字串不抛（102–109） | `src/cli/core/paths.cpp`（149 行）`collect_images`/`natural_less` |
| 111–239 | **P0-1 review 清理安全，3 case**：`--review-group` 白名单（114–127）；`--review-root` 只允许受控生成目录——2 SECTION（129–181）；`clean_review_unit` 拒绝危险/只删合法目标——2 SECTION（183–239） | `src/cli/core/options.hpp` inline `is_valid_review_group`/`resolve_review_root`/`clean_review_unit` |
| 241–329 | **P0-12 provider/stub-path，1 case / 6 SECTION**：stub 缺 path、路径不存在、合法文件/目录、config 回退与 CLI 覆盖、非法 provider、deepseek 不需 stub；注释明说是 helper 语义（真实 exit 3 无自动测试） | `src/cli/core/options.hpp:321` `resolve_provider_options` |
| 331–543 | **T11 CLI 语法，5 case**：legacy 逗号 grammar/16 行上限（333–372）；新 token 语法 drop/instrument/track/target/@binding/合法保留乐器（374–413）；malformed grammar/kept instrument/binding（415–458）；`parse_write_tracks` target/all/ids/重复与畸形（460–488）；`parse_instruments` 顺序/默认/显式 staff-only/`~drums`/拒绝表（490–543，带 `[cli][rows]`） | `src/cli/core/rows.cpp`（407 行）+ `options.cpp` 接线 |

合计 **12 TEST_CASE、10 SECTION**（路径 3、review 3、provider 1、rows 5；0+4+6+0 个 SECTION）。

### 3) 证据化判断：**必须拆（职责混装；不是因 543 行）**

- **四个变化原因/生产面各自独立**：`paths.cpp` 的输入排序、`options.hpp` 的 review 删除边界、同头的
  provider/stub 路径解析、`rows.cpp` 的行计划/写出轨/乐器 grammar。任一处 bug 或新需求只需改对应
  子域；现在却都在 `paths_test.cpp` 里按 `P0-1`、`P0-12`、`T11` 任务段拼接。一句话职责必须用
  “还有/顺便”串起四件互不相干的事，符合 §2.1 第 1 条的混装定义。
- **文件命名与实际内容明显不符**：`paths_test.cpp` 的说明（第 1 行）只讲 `--input` 顺序，但 111–543
  行（约 80%）测的是 options/rows grammar；按文件名找测试会漏掉 review/provider/T11 覆盖，改
  `options.hpp` 或 `rows.cpp` 时也想不到该来 `paths_test` 更新。反过来，只看路径相关会误以为 543 行
  都是“路径测试”。
- **不是单纯行数问题**：543 < 1000，L 档本身不强制拆；即使缩到 300 行，四块职责仍是四块。把它们
  放在同一个 L 文件只是看起来“未超档”，不诚实。保持 L/改档都不能解决命名/归属/变化面割裂。
- **测试质量本身没问题**：12 个 case 都验证真实 helper 行为（安全拒绝/接受、parser 畸形、顺序），无
  fixture 自检、无重复测试、无硬编码映射自检；所以结论是“搬移归位”，不是删测试或减断言。P0-12 与
  `detect_systems_default_test.cpp` 的 T11 CLI 集成（170–280）、`write_stage_test.cpp` 的 `--write-tracks`
  映射是 CLI 端到端层，与这里的 parser/helper 直接语义互补，不应因拆分而删。

### 4) 拆分边界、新文件与行数估计

**主推荐：4 个子域文件 + 1 个仅测试用共享头；不变量 = 12 个 case 全部保留、10 个 SECTION 不变、断言逐字搬。**

| 新/保留文件 | 内容来源 | 估计行数 / 建议档 |
|---|---|---:|
| `src/cli/tests/unit/paths_test.cpp`（保留名） | 76–109 的 3 个路径用例 + `make_temp_dir`、`names`；头注释改为只讲路径顺序；include `core/paths.hpp`、`io.hpp`、共享 `temp_root.hpp` | 约 80–95 / **S**（登记由 L→S） |
| `src/cli/tests/unit/review_path_safety_test.cpp`（新） | 111–239 的 P0-1 三个用例及注释；include `core/options.hpp`、`io.hpp`、`temp_root.hpp` | 约 150–165 / **S** |
| `src/cli/tests/unit/provider_options_test.cpp`（新） | 241–329 的 P0-12 单用例 6 SECTION；include `core/options.hpp`、`io.hpp`、`temp_root.hpp` | 约 100–110 / **S** |
| `src/cli/tests/unit/cli_rows_test.cpp`（新；对应 `core/rows.cpp`） | 331–543 的 T11 五个用例及注释；include `core/options.hpp`（经其拿 common 类型）、Catch 等；不带临时目录依赖 | 约 230–245 / **S** |
| `src/cli/tests/unit/temp_root.hpp`（新，独立测试头） | 从 22–49 原样提取 `make_temp_root`（chrono 唯名 + 系统 tmp→cwd 回退、逐候选 create_directories、完整 error）；`#pragma once`；放 `aiaomr::cli::test_support`（或等价测试 namespace）做 `inline`；约 40–50 行 | 约 40–50 / **S**（独立 `.hpp` 必须登记） |

- 合计约 600–665 行（比 543 增约 60–120 行，主要来自 4 份各自 includes/头保护/namespace 和共享头；
  若各文件精简 include，可能略低）。所有文件均 ≤300，档位明确。**不推荐**把 review 与 provider 合为
  `cli_options_test.cpp`（会再次混装同一头下两个独立变化面）；若团队极度在意文件数，可将 P0-1+P0-12
  合为 `cli_options_test.cpp` 约 250 行 S 作为退让，但不如 4 文件方案诚实。
- **接口/头文件**：不改任何生产 API/public 头；新增的唯一非 `.cpp` 文件是测试私有 `temp_root.hpp`，不得
  被 production include，也不承载任何业务规则。`make_temp_root` 抽到 header 后保持原错误信息、临时
  目录 fallback 与唯一命名语义；`paths_test` 的 `make_temp_dir` 仍留原地（只有路径 case 用）；其余
  测试直接 `write_text`。`paths_test.cpp` 保持 `using aiaomr::test_support::write_text` 或各自显式
  `using`。
- **行为不变风险与约束**：
  1. 只搬测试与 helper，不改断言、不改生产代码；case 数应维持合计 12，SECTION 数合计 10（review 4、
     provider 6）；测试名/标签原样保留（末个 T11 的 `[cli][rows]` 等）。
  2. `make_temp_root` 的生命周期/清理必须保持：各 case 的 `fs::remove_all(base, ignored)` 不改；
     `make_temp_dir` 仍创建 b.png/a.png/c.png，目录命名保持唯一；不改为 `ScratchDir`（后者固定名/并行
     风险不同）。
  3. 新增 3 个 `.cpp` 与 1 个 `.hpp` 必须同步登记 `tools/file_size_tiers.py`（新 cpp/头均 S；原
     `paths_test.cpp` 由 L 改 S）；否则 `check_layers` 会报未登记/超档/失效。登记与拆文件同一提交。
  4. CLI/assemble/purify/writers 的 CMake 用 `GLOB_RECURSE ... CONFIGURE_DEPENDS`；新 `.cpp` 需重配
     才会进 target（`docs/build.md:189`）。旧 `paths_test.cpp` 保留不会重复编译同一测试。
  5. 新头放同目录，测试用 `#include "temp_root.hpp"`；不要写 `../` 相对路径，也不放生产 `core/`
     （它是 CLI test 自身夹具，不属于产品头/内部头）。
- **相关测试命令（本轮不执行）**：

```powershell
.\tools\configure_dev.ps1
cmake --build build/ninja --target aiaomr_cli_tests -j 20
ctest --test-dir build/ninja -R aiaomr_cli_tests --output-on-failure
ctest --test-dir build/ninja -R health_layers --output-on-failure
# 也可直接跑完整测试 exe，确认 12 case / 原断言全部保留：
.\build\ninja\src\cli\aiaomr_cli_tests.exe
```

  如使用 ctest health 全量：`ctest --test-dir build/ninja -L health --output-on-failure`（登记未完成时
  `health_layers` 会红，应在拆文件同一轮修好）。不需要改 writers/assemble/purify 的测试命令。

### 5) 先精简 / 删重复 / 减少测试重复的机会（仅指出）

- 拆分本身消除“路径文件中藏三套无关测试”的结构债；同时只保留一份 `make_temp_root`（共享头），不
  复制三份，是这次拆分的配套收益。
- `paths_test.cpp` 头注释（1 行）应改为只描述输入顺序；P0-1/P0-12/T11 的分段注释随测试原样搬，避免
  再次误导。
- 不建议删除/合并任何现有 case：路径 3、review 3、provider 1、T11 5 都覆盖具体拒绝/接受边界。与
  `detect_systems_default_test.cpp` / `write_stage_test.cpp` 的重叠是“helper 级 parser”对“CLI 端到端”；
  后者保持。若以后想减少重复的 `--rows` invalid 输入表，需确认测试目标层不同、期望错误来源不同再动，
  不在本次纯搬移里做。
- 可另记一个非架构缺口：P0-12 注释（242–244）说明坏参数→exit 3 的真实 CLI 路径无自动化覆盖；这是
  测试缺口，不是 `paths_test` 长的原因，本次拆分不应顺手加新测试（保持行为不变）。

---

## 汇总表

| 文件 | 实测 / 档位 / 余量 | 性质 | 结论 | 本轮动作 |
|---|---|---|---|---|
| `src/writers/musicxml.cpp` | 602 / L / 398 | 生产 writer | **不应拆**（保留 L）；结构/诊断已拆到 `musicxml_plan.*`，剩余单一序列化机制 | 不动 |
| `src/writers/gp7/gpif.cpp` | 674 / L / 326 | 生产 writer | **不应拆**（保留 L）；xml/zip/入口已分，校验+投影单一格式契约；长函数只做 TU 内可读性候选 | 不动 |
| `src/writers/tests/unit/musicxml_test.cpp` | 868 / L / 132 | writer 回归测试 | **不应拆**（保留 L，接近上限）；同一 `write_musicxml` 自然场景集，共享构造器 | 不动；下次触及先做 helper 去重 |
| `src/assemble/tests/unit/track_rows_test.cpp` | 850 / L / 150 | assemble 集成回归 | **不应拆**（保留 L，接近上限）；同一非目标行消费路径的 5 个回归面 | 不动；优先整理重复 fixture setup |
| `src/assemble/tests/unit/track_model_test.cpp` | 756 / L / 244 | 模型契约回归 | **可拆但收益低 / 以后**：仅 `pitch` 单测属 common；主体 8 case 共享 canonical 夹具，不拆 | 主体不动；触 common 时迁 `pitch` |
| `src/purify/tests/unit/system_layout_test.cpp` | 588 / L / 412 | purify 几何回归 | **不应拆**（保留 L）；检测/layout 同一几何机制，15 个自然边界场景 | 不动 |
| `src/cli/tests/unit/paths_test.cpp` | 543 / L / 457 | CLI helper/parser 测试 | **必须拆**：实际混装 paths / review 清理安全 / provider 配置 / rows grammar 四个子域，文件名只覆盖路径 | 拆为 4 个测试 + 1 共享测试头；L→S，新文件/头登记 S；重配后跑 CLI 套件 + health_layers |

> 没有文件建议改到 M 或 X；除 `paths_test.cpp` 及其新增文件外，其余 6 个保持 L，不因行数拆。

## Top 建议

1. **只做一件确定的拆解：`paths_test.cpp`。** 它不是“543 行所以要拆”，而是四件独立的事共用了一个
   文件/名字。按上表拆成 `paths_test.cpp`、`review_path_safety_test.cpp`、`provider_options_test.cpp`、
   `cli_rows_test.cpp` + 测试私有 `temp_root.hpp`；保留 12 case/10 SECTION 与全部断言，登记新文件 S、
   原文件 L→S，重配后运行 CLI 套件和 `health_layers`。不要将它留在 L 或改 X 来回避归属问题。
2. **其余 6 个维持 L，不继续拆。** MusicXML 已通过 `musicxml_plan.cpp` 拆走真正的“结构规划+诊断”
   变化轴；`musicxml.cpp` 剩余的是单一序列化机制。GP7 已有 xml/zip/入口分界；`gpif.cpp` 是校验+投影
   同一格式契约，674 行仍有 326 余量，长函数问题用 TU 内分段解决，不应新开单调用文件。
3. **两个接近上限的测试（`musicxml_test` 868、`track_rows_test` 850）先设“超过 1000 才复核”的触发。**
   增长时优先做文件内共享 helper/夹具整理；只有在出现独立变化轴时才考虑抽结构组/元信息组，并同步抽
   共享测试夹具。不要把测试数或任务编号当成拆分单位。
4. **低风险去重按“下次触及再做”排序**：① `musicxml_test`/`gp7_test` 的 `has_warning`+`count_of`；
   ② `system_layout_test`/`row_plan_layout_test` 的 `blank`/`paint_line`；③ `track_rows_test` 的
   系统/crop/MeasureResult setup；④ `track_model_test` 的 `pitch` case 迁 `src/common/tests/unit/`。
   只做归位/去重，不删行为回归，不跨层 include writers 测试夹具，不新增防御测试。
5. **保持行为证据链**：生产 writer 若将来做 TU 内提取，先保留 `.musicxml`/`.gp` 输出字节与 warning/
   lossy 顺序基线，跑对应 `[musicxml]`/`[gp7]`；本次纯测试搬移则以“完整 CLI 套件 + 原断言未改”验证，
   不动任何阈值/配置/校准 registry。
