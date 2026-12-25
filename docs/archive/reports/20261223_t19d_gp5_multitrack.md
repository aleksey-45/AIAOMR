# T19D GP5 多轨 + 非吉他投影（2026-12-23）

状态：**实现完成，待 lead 正式构建/全量门禁**。范围：`include/aiaomr/writers/api.hpp`、`src/writers/**`、
`tools/file_size_tiers.py`、本报告；未改 assemble/skeleton/CLI/purify。T19（canonical 目标轨消费）按 lead
指示并入本任务：`tracks` 非空 + 默认选择 = target-only 单轨，字节与旧单轨 golden 一致；`tracks` 为空走旧
legacy 路径（字节不变）。T19B（`--write-tracks` CLI 接线）不在本任务。

## 1. 结论摘要

| 能力 | 结果 | 证据 |
|---|---|---|
| 旧单轨 golden | 不变（`c11f93c8…` / `a4f1acb8…`） | canonical target-only 与 legacy 输出字节/诊断相同（测试） |
| 3 轨多轨（Bass TAB + Vocal + Trumpet） | 可写，`trackCount=3`、共享 header 一次、时间优先 bodies、逐轨 name/channel/program/flags2/clef | golden `4c41574d…`（1962B），PyGuitarPro 0.11 读回 PASS |
| 7 轨上限 | 可写；通道对跳过打击乐通道 9（用 10..15） | golden `456272eb…`（2692B），读回通道 `(0,1)(2,3)(4,5)(6,7)(10,11)(12,13)(14,15)` |
| 非目标 staff-only 单轨虚拟网格 | 写谱/实音 MIDI 0..127 全覆盖；notation-only、无 TAB/和弦图 | golden `825bbffd…`（3000B），读回 128 个 `realValue` = 0..127 |
| 实调 key 投影 | 写谱 key + 移调换算为共享实调 key；冲突/越界 `E_WRITE`；未知 key → `key_unknown` lossy + 占位 | 测试（alto_sax -9：写谱 A→实调 C；trumpet 写谱 C→实调 Bb 冲突等） |
| 单轨字节保持 | 目标-only 默认路径（空选择）与显式只列 target 字节相同；legacy 路径不变 | 测试 |
| 不支持项 | 多谱表轨（T19D 当时；T25 起非 TAB 2-staff 已支持，见文末 T25 后续）、>7 轨、staff-only 滑音、虚拟网格无可用弦和弦、name>40B、未知 TrackId → `E_WRITE` 不落盘 | 测试 |

## 2. API

`writers::WriteOptions` 增 `std::vector<common::TrackId> tracks`（默认空）：

- **空** = 默认 target-only：`tracks` 非空时只写 `document.target` 轨（模型校验走 1 参
  `assemble::validate_score(document)`，保持旧目标单轨 warning/lossy 文案与顺序）；`tracks` 为空走旧
  legacy 单轨路径。
- **非空** = 按给定 TrackId 顺序写一份多轨 GP5：去重保序；允许只写非目标轨或任意子集（不自动补
  target）；未知 id → `E_WRITE`（`write_tracks: 未知 track 'x'`）；模型校验走 2 参
  `assemble::validate_score(document, selection)`（errors 全轨；warnings/lossy 汇总所选轨）。
  `all` 由调用方（T19B）展开为 `document.tracks` 的 id 列表；旧单轨文档（`tracks` 为空）显式选择 → `E_WRITE`。
- `WriteResult` 增 `int tracks`（写出轨数；旧单轨 = 1）。
- 入口不变：`write_gp5(document, path, options)`、`write_score(layout, path, options)`、
  `write_score(skeleton, measures, metadata, path, options, staff_symbols)` 全部透传 `WriteOptions`。

## 3. 多轨容器（T05 结论落地）

`src/writers/gp5/project.{hpp,cpp}` 把文档投影成 `Gp5Projection`（headers + tracks + 逐轨小节），
`encode.cpp` 只负责字节布局：

- 全曲 **一份** `MeasureHeader`（key/time/barline/repeat 共享；跨轨 key 由投影统一解析，见 §5）。
- 轨道区：仅首轨前 1 字节占位；N 个 track block；全部轨后 1 字节（N=1 与旧字节相同）。
- track block：`flags1=0x08`；name（cp936，≤40B，超长 E_WRITE 不截断）；string_count/tuning（低→高
  内部口径反转写 GP5 高→低槽位）；port=1；channel/effect（+1）；fret_count；flags2（TAB `0x43` /
  staff-only `0x02`）；clefTranspose/Secondary；其余 RSE/保留字段同旧单轨。
- measure bodies 按**时间优先**：`m1t1..m1tN, m2t1..m2tN, …`；每轨每小节必有 body（缺席见 §7）。
- MIDI 通道表 64 项：所选轨 primary/effect 写该轨 GM program；`channel%16==9` 的 4 条（9/25/41/57）写
  `-1`；其余未用写 `25`（与旧单轨及 T05 probe 一致）。

**通道对**（首 16 通道内相邻成对并避开通道 9）：`(0,1)(2,3)(4,5)(6,7)(10,11)(12,13)(14,15)` → 最多
**7 轨**（`kMaxGp5Tracks=7`）。>7 → `E_WRITE`。跨端口（channel≥16）分配 T05 未验证，不猜。

**GM program**：`TrackHeader.program` 显式优先（0..127，越界 E_WRITE）；空则按乐器缺省：
bass 33（旧目标一致）、guitar 25、vocal 53、keys 4、piano 0、trombone 57、trumpet 56、soprano_sax 64、
alto_sax 65、tenor_sax 66、baritone_sax 67、sax 65、other 48。T18B 非目标 `program=nullopt` 时自动取缺省
（不要求显式字段）。unknown/drums 由 assemble validate 拒绝。

## 4. 非吉他（staff-only）投影

- 判定：`TrackHeader.string_count == 0` → notation-only（`flags2=0x02`，无 TAB/和弦图），**不套**真实
  调弦；`string_count>0` 的 TAB 轨保留真实 tuning/string/fret（`note.tab`）。
- 虚拟 7 弦网格：GP5 弦 1=最高，高→低 `[108,90,72,54,36,18,0]`，`string_count=7`、`fret_count=36`；
  写谱音高先算实音 `sounding = written_pitch.midi + transpose_semitones`（assemble validate 已保证
  0..127）。
- 单音映射 = T05 规则：高→低第一条满足 `0 <= sounding - tuning <= 36` 的弦，`fret=sounding-tuning`。
  覆盖 MIDI 0..127（实际最大 fret 19）。
- 和弦：同拍按音高升序贪心占用未用弦（每音可用弦为调弦区间上的连续段，等价区间匹配最优贪心）；
  仍无可用弦 → `E_WRITE`（`虚拟 7 弦网格上无可用弦`；GP5 同拍同弦不允许重复，T05 未验证和弦映射）。
  可表示例 `{48,52,55}` 成功；不可表示例 `{60,62,64}` E_WRITE。
- tie：沿用上一拍同音高音高的弦位（`previous` 映射），保证 GP5 tie 同弦；找不到前拍弦位 → E_WRITE。
- 滑音：staff-only 轨的滑音在虚拟网格上无确定弦位映射 → `E_WRITE`（显式拒绝，T17 当前不产
  staff-only 滑音）。
- clef：非 TAB 轨 `clefTranspose = clefTransposeSecondary = header.clef_transpose`（T18B 非目标为 0 →
  `(0,0)`，单谱表 treble；与 T05 probe_01 的 Vocal/Trumpet 一致）。canonical 的 `kBass`/`kTreble`
  谱号显示**不投影**到 GP5（T05 未验证；T20 后如需按谱号显示另立任务）。
- 轨道 name：`TrackHeader.name`，空则回退 `TrackId`；cp936 编码失败或 >40 字节 → E_WRITE。

## 5. 全局实调 key 投影（GP5-only 取舍）

- 每物理小节：对所选轨中 `present` 的轨取 `StaffMeasure.key`（写谱 key），按
  `transpose_key_fifths_shift(transpose_semitones)` 换算成实调 fifths：
  `t mod 12 → [0,-5,2,-3,4,-1,6,1,-4,3,-2,5]`（-2→-2、-9→-3、-14→-2、-21→-3、-12→0；八度不变）。
  与乐器表一致：Bb 乐器写谱 D(+2)→实调 C(0)；Eb 大六度写谱 A(+3)→实调 C(0)。
- 所有所选轨的实调 key 必须一致（fifths+major）；不一致 → `E_WRITE`（`measure N: 实调 key 冲突：track
  'a' … 与 track 'b' …`）；实调 fifths 超出 -7..7 → `E_WRITE`。不挑一轨覆盖。
- 写谱 key 缺失（`nullopt`）：**不算冲突**而是未知 → 汇总 lossy `key_unknown` + warning（`实调 key 有 N
  处未知…`）；实调 key 取其它所选轨的已知实调，若该小节无任何已知 key 则沿用上一小节实调，首小节用 C
  大调占位。`strict` 时 `key_unknown` 拒绝且不落盘。T18B 过渡期非目标 key 可为 nullopt（T23 补全）。
- 只选非目标/无已知 key 轨 → C 大调占位；只选缺席小节 → 沿用上一小节并计未知。
- 共享 time 只有一份（`document.measures`），不存在跨轨拍号冲突；barline/repeat 同样共享。
- `song.key` 仍恒写 C（与旧单轨 golden 一致）；有效调号在共享 MeasureHeader。GP5 无乐器半音移调
  字段 → 谱面写实音/实调，**不是**原印刷移调谱（已知取舍；MusicXML 后置再保留写谱）。

## 6. 目标单轨字节保持（T19）

- legacy（`tracks` 为空）：字段仍来自 `ScoreDocument.header/measures`，投影后编码结果与改前逐字节
  相同（旧 21 个 writer 测试含两处 sha golden 全过）。
- canonical target-only（`tracks` 非空、选择空）：仅写 target 轨；目标 track 的 name/program/
  clef_transpose/tuning/tab 与旧口径一致时字节相同。测试用 canonical 等价文档核对：
  `c11f93c8…`（最小两小节）、`a4f1acb8…`（特性覆盖：附点/十六分/ghost/dead/tie/滑音/5 弦/换拍号/换调号/
  反复/结尾），并比较 bytes/warnings/lossy/incomplete_beats 完全一致；slur/pair-slide 投影（含起点
  抑制 hammer）与旧单轨字节一致。
- `validate_gp5_format` 增 canonical 重载：tempo/repeat 同旧文案；逐轨 string_count 4..7、tuning 长度/
  严格递增/0..127、fret_count 0..36、clef_transpose ±24、program 0..127、多谱表拒绝；错误带
  `track 'id': ` 前缀，追加在 assemble 模型错误之后。

## 7. 缺席小节 / 不支持项 / lossy

- 非目标 `present=false` 小节：GP5 每轨每小节必有 body → 写 **0 beat 空小节**（不补休止/音符、不改
  小节号）；key 由其它所选轨确定时**不计 lossy**。参考：present 但 0 beat 的 `empty_measure` 字节与
  absent 相同（诊断不同）。若只选缺席轨/无 key 证据 → `key_unknown`。
- 显式 `E_WRITE`（不落盘）：一轨 >1 staff（`多谱表（N staff）GP5 写出未验证（T05）…`）、>7 轨、未知
  TrackId、旧单轨文档显式选择、staff-only 滑音、虚拟网格无可用弦和弦、name >40 字节、canonical 格式
  越界、实调 key 冲突/越界、assemble 模型错误。
- lossy：`key_unknown`（新增）；`navigation_dropped`、`empty_measure`、`incomplete_beat`、
  `duration_sum_mismatch` 等沿用。顺序：导航 → 投影 → 模型校验（旧单轨顺序不变）。

## 8. 验证与证据

**PyGuitarPro 0.11 oracle golden**（`build/tmp/t19d_verify/make_goldens.py`；合成文档，不涉及真实
裁片/模板）：

| golden | sha256 | bytes | 读回要点 |
|---|---|---:|---|
| `oracle_multitrack3.gp5` | `4c41574d3b04e313c8eefb39a643c9947724e8a2d4fc1947bffbd2a4dcd074cb` | 1962 | 3 轨、共享 2 header、通道 0..5/程序 33,53,56、flags2 0x43/0x02、clef (-12,12)/(0,0)、和弦 {64,67}→(4,10)(5,31)、tie 60 读回 60 |
| `oracle_multitrack7.gp5` | `456272eb829c25334fdae5a5bd380a34aa6638de6eb4d2222b3a9dbb5f909bf8` | 2692 | 7 轨、通道对跳过 8/9（用 10..15）、程序 33+53×6 |
| `oracle_virtual128.gp5` | `825bbffdbba764713d713547713ae684944ede50cdcd5ea8bb949ac66e4bb097` | 3000 | 单轨 Vocal、flags2=0x02、clef 0/0、7 弦 [108..0]、fretCount 36、128 音 realValue=0..127 |

C++ 测试对上述三份 golden 做 sha 相等断言；另用 dev harness（`build/tmp/t19d_verify/emit_goldens.cpp`）
写出 C++ 实际字节并用 PyGuitarPro 直接读回（`verify_cpp_roundtrip.py`，24 项全 PASS）：C++ 字节 == oracle
字节，且多轨/虚拟网格语义逐项核对通过。

**C++ 测试**：新增 `gp5_multitrack_test.cpp`（S，golden/正向）+ `gp5_multitrack_error_test.cpp`（M，
错误/lossy）+ 共享 `multitrack_fixtures.hpp`（L）。独立测试运行（`build/tmp` 下用当前静态库编译
全部 6 个 writers 测试 TU，未走 cmake/ninja）：

```
All tests passed (407 assertions in 30 test cases)
```

= 既有 21 cases / 214 assertions 全过 + 新增 9 cases / 193 assertions。覆盖：单轨 parity（2 golden + slur/
slide）、3 轨 golden + 选择语义（默认 target-only/显式 target 同字节/去重/顺序/非目标单写）、7 轨
golden、虚拟网格 128 音 golden、alto_sax 实调换算、key_unknown lossy/占位/strict、缺席小节、未知
TrackId、旧单轨显式选择、多谱表、>7 轨、key 冲突、key 越界、不可表示/可表示和弦、staff-only 滑音、
name 40/41 字节、canonical 格式边界（string_count/tuning/fret_count/clef_transpose/program/tempo/
repeat_close）。

**lead 正式构建验收（2026-12-23）**：writers **30 cases / 407 assertions exit 0**；target-only 10/10
GP5 SHA 与 T19D 前一致（`cp2_gp5_base` vs `cp2_gp5_post_t19d`）。T19B 将接线 CLI `--write-tracks`
并传 `staff_rows`。

**T21 后勘误（CP3 最终，lead 2026-12-23 回填）**：上段 10/10 一致是 **T19D 当时**的结论，仍然
成立；T21 调号检测修复去除 night_dancer/tenshi 假 `key_changes` 等后，target-only GP5 对部分
单元**有意变化**：`P/night_dancer` 6771→6767、`P/slur_tie_slide_stress` 5747→5783、
`V/da_shi` 12003→12021、`V/tenshi_ni_fureta_yo` 11263→11243、`V/yuai` 同尺寸 SHA 变化；
其余单元不变。**CP3 最终 target-only 基线改为 `build/tmp/cp3_gp5/gp5_runs_summary.json`**
（不再以 `cp2_gp5_post_t19d` 为最终门）；多轨写出逻辑未变，不能把 T21 的预期调号变化当
T19D/T19B 回归。T19B（CLI 写轨选择/T17 rows 接线）已在 CP3 完成并验证。

**T25 后续（lead 2026-12-23，双谱表支持）**：T19D 当时对多谱表轨 `E_WRITE` 的记录是历史
事实；T25 起非 TAB、恰 2 staff 轨（上 treble+下 bass、`string_count=0`）可写为 GP5 双谱表：
`Gp5TrackMeasure.voice2`=staff1、`clefTranspose` 0/12、单谱表字节不变；TAB 双谱表/>2 staff/
谱号顺序不符仍 `E_WRITE`。golden `build/tmp/t19d_verify/oracle_twostaff.gp5` 1732B
（sha256 `08c32b7f…`）；writers 31/417。GP5 真实客户端大谱表渲染/归属未验证，详见
`docs/archive/reports/20261223_t25_writer_twostaff.md`。

**静态门禁（writers 范围）**：`tools/check_format.py` 无 writers 差异（新文件已 clang-format）；
`tools/check_layers.py`（默认+`--strict-submodules`）无 writers 错误（writers api.hpp 74/80 非空行；
新文件档位已登记）；`git diff --check` exit 0。运行 `check_layers` 时另见非本任务在飞改动：
`include/aiaomr/skeleton/api.hpp` 477/470 非空行（其他 agent）、`src/measure/api/row_cells.cpp` 未登记
（其他 agent），与 writers 无关。

## 9. 未验证项 / 限制

- 未用真实 Guitar Pro 5 / MuseScore 客户端渲染验证；仅 PyGuitarPro 0.11 读回/字节。
- 多谱表（piano/keys 一轨两 staff）**T19D 当时不支持**：E_WRITE；T05 仅验证元数据可读写，
  客户端显示/归属未验证。**T25 后续已支持非 TAB 2-staff（上 treble+下 bass、voice1/2、
  clefTranspose 0/12）；真实客户端显示/归属仍未验证**（见文末 T25 后续）。
- 非 TAB 轨谱号固定 `(0,0)`（单谱表 treble）；canonical `kBass`/`kTreble` 不投影（T05 未验证；T20 后
  如需按谱号显示需另验证）。TAB 轨仍按旧口径 `clef_transpose` + secondary(最低弦<35→12)。
- 虚拟 7 弦网格是音高承载网格，不是真实指法；和弦映射仅单测/本报告样本验证，T05 未验证；不可表示
  和弦显式 E_WRITE。staff-only 滑音显式拒绝。
- 通道/端口：仅验证首 16 通道内 7 对（跳过 9）；跨端口未验证，>7 轨 E_WRITE。
- `key_unknown` 的占位（其它轨/上一小节/C 大调）是显式 lossy，不是写谱调号证据；`major` 生产端仍恒 true。
- `sax`(65)/`other`(48) 的 program 缺省仅为回放音色；移调仍由 canonical 显式量决定（T10/T18A 口径）。
- 缺席小节写 0-beat 空小节是 GP5 的最近投影（GP5 无 per-track 缺席表示），不保证客户端显示与“缺席”语义一致。
- T19B（CLI `--write-tracks` 接线/manifest/产物路径）不在本任务；T18B 需为 target 设 name="Bass"、
  program=33、clef_transpose=-12、tuning 与旧口径一致，才能保持 target-only golden。

## 10. 文件与行数

生产（src+include 非测试）净增约 **+759** 行（新增 project.cpp 523 + project.hpp 104；修改 api.hpp
+6、api.cpp +17、encode.cpp +13、encode.hpp +3、validate_format.cpp +86、validate_format.hpp +7）。
测试新增 1096 行（fixtures 523 + 正向 252 + 错误 321）。`tools/file_size_tiers.py` 新增 4 行登记：
`project.cpp` L、`gp5_multitrack_test.cpp` S、`gp5_multitrack_error_test.cpp` M、`multitrack_fixtures.hpp` L
（`encode.cpp` 原 L 不变）。未改 assemble/skeleton/CLI/purify/archive/outline。

## 11. 复跑

```
# golden（dev oracle，仅 build/tmp）
$env:PYTHONPATH='python'; .\.venv\Scripts\python.exe build\tmp\t19d_verify\make_goldens.py
# 独立 writers 测试（当前静态库；lead 正式构建后可跑 build/ninja/src/writers/aiaomr_writers_tests.exe）
pwsh -NoProfile -File build\tmp\t19d_verify\run_writers_tests.ps1
# C++ 输出 → PyGuitarPro 读回
pwsh -NoProfile -File build\tmp\t19d_verify\build_emit.ps1
$env:PYTHONPATH='python'; .\.venv\Scripts\python.exe build\tmp\t19d_verify\verify_cpp_roundtrip.py
```

正式构建需重新 glob 测试文件（新增 `gp5_multitrack_error_test.cpp` 与 `multitrack_fixtures.hpp`）。
