# 提取 assemble（拼装）层计划（2026-12-21）

> 基线：writers 重构（`9346777`）之后；开工前 HEAD `4218fad`（含 2026-12-21 slide/slur/tie 与文件档位合并）。
> 触发条件已成立：拼装结果
> （`ScoreDocument`/`LayoutResult`）将由 GP5 之外的常见消费者复用。
> 目标：在 measure 与 writers 之间新增 `assemble` 层，拥有 canonical 乐谱模型与拼装逻辑；
> `writers` 变成纯目标格式写出器（第一个仍是 GP5）。

## 0. 非目标（本计划不做）

- 不实现 MusicXML/MIDI/PDF 等第二消费者；本计划只做层边界与模型归属。
- 不改 rhythm/对齐/tie/音高算法，不改现有 lossy/warning 的**内容与顺序**，不改阈值。
- 不改 GP5 字节（minimal/features sha golden 必须原样通过）、CLI 产物路径
  （`writers/score_doc.json`、`writers/alignment.json` 暂不改名；改名另案）。
- P0–P2 不改 `ScoreDocument` JSON schema（`schema_version=1`、`layer:"writers"` 暂不改）；
  §1.3 已批准的模型缺口在 P3 单独提交（additive 字段，旧 JSON 可读）。
- 不新增 `IWriter`/注册表/虚接口/兼容转发别名；各 writer 是独立函数，只共享值类型。
- 不改 `write_score` 的 strict/合并语义；不改 CLI 的事件 schema。

## 1. 目标结构

```
recognition → purify → skeleton → measure → assemble → writers（gp5、…） → cli
```

- `assemble` 允许依赖：`common`, `skeleton`, `measure`, `assemble`。
- `writers` 允许依赖：`common`, `assemble`, `writers`；**不再直接 include skeleton/measure**。
- `cli` 允许集合新增 `assemble`。
- `assemble` 是终点前的模型层：只消费 measure/skeleton public 值类型；不 include writers。

### 1.1 类型与函数归属

从 `writers/api.hpp` 迁到 `include/aiaomr/assemble/api.hpp`：
`DurationValue`, `SlideKind`, `NoteKind`, `Note`, `BeatKind`, `Beat`, `BarlineStyle`,
`Measure`, `ScoreHeader`, `WriterMetadata`, `LossyReason`, `AlignedColumn`,
`MeasureAlignment`, `ScoreDocument`, `LayoutResult`，以及
`assemble_layout`, `to_json(ScoreDocument)`, `from_json`, `dump`, `dump_alignment`。

留在 `writers/api.hpp`：`WriteOptions`, `WriteResult`, `ScoreWriteResult`,
`write_gp5`, 两个 `write_score` 重载（它们调用 assemble 后再调 GP5 编码，是 GP5 的便利入口）。

`src/assemble/`（内部）：

| 子域 | 文件 | 来源 |
|---|---|---|
| `layout/` | `assemble.cpp`, `score_meta.*`, `rhythm*`, `staff_pitch.*`, `ticks.hpp`, `validate.*` | 原 `src/writers/score_doc/` 原样搬（开工时 **14 个源文件**；平铺上限 15，新增文件须另起子域） |
| `evidence/` | `dump.cpp` | 原 `src/writers/dump.cpp`（模型 JSON + alignment JSON，只读 sink） |
| `tests/` | `assemble_test`, `assemble_rhythm_order_test`, `rhythm_test`, `rhythm_tie_test`, `rhythm_slide_pair_test`, `staff_pitch_test` + `test_main.cpp` | 原 writers 测试 |

`src/writers/` 保留：`api.cpp`, `gp5/*`, `tests/unit/{gp5_encode_test,gp5_fidelity_test,write_score_test}`。
`validate_tie_test.cpp` 留 writers（它经 `write_gp5` 公共入口测错误路径；模型内部单测可另加，不搬）。
所有命名空间：`writers::ScoreDocument` 等改为 `assemble::ScoreDocument`；
`writers::detail` 的拼装 helper 改 `assemble::detail`。GP5 内部保持 `writers::detail`。

### 1.2 计划内的常见消费者与模型契约

本计划只建层，不写这些消费者；它们共同决定 `ScoreDocument` 要成为稳定的公共模型：

| 消费者 | 需要 assemble 提供 | 本计划 |
|---|---|---|
| GP5 writer（现有） | 现有 `ScoreDocument` 值类型 | 迁层，字节不变 |
| MusicXML / MIDI / PDF / 打印 | 同一模型：时值、tie/slide/mute、弦/品/音高、拍号调号、反复/结尾 | 只保证模型可被独立 include，不实现写出器 |
| review / 只读 GUI | `LayoutResult` + `alignment` 诊断 + `source_index` | 保留 JSON/alignment 导出 |
| 分析/统计工具 | 只读 `ScoreDocument` 值类型 | 随层公开 |

编辑/可写 GUI 需要的可变模型与往返语义不在本计划内；若加入，另评模型与证据归属。

### 1.3 模型缺口范围决议（2026-12-21 用户确认）

基础反复（`repeat_open`/`repeat_close`/`repeat_alternative`）已在模型中，不在下表的“反复”项。
下列三项**纳入本次计划**（P3，模型/JSON 行为变更，不混进 P0 机械搬运）：

| 项 | 内容 |
|---|---|
| **每小节谱号** | `Measure` 增 `clef`（沿用 `skeleton::Clef`；当前只有 `kBass/kUnknown`）。assemble 从 `ScoreMeta.clef/clef_changes` 按显示格传播（rhythm 里的 `effective_clef` 提升为共享 helper）；`to_json/from_json` additive 字段（旧 JSON 缺省按现行行为）；GP5 不消费 ⇒ GP5 字节不变。给 MusicXML/打印用。 |
| **反复导航** | `ScoreDocument` 增导航记号列表（segno/coda/fine/`D.C.`/`D.S.`/to-coda，取 `skeleton::ScoreMeta.navigations`，显示格 index 语义）。assemble 不再直接丢；GP5 writer 仍不写导航 ⇒ 由 GP5 writer 产出等价的 `navigation_dropped` lossy（`write_score` 对外 code/顺序保持）；其他 writer 可以写。 |
| **slur 区分** | 把 `Note.slur` 的 bool（GP5 hammer/legato 位）升为语义连接：至少区分 **hammer-on / pull-off / generic slur**（起止 + kind）。来源为 measure 的 `ConnectorMark` slur + 弦/品/音高方向；判不出的保留 generic slur，不猜。GP5 writer 继续投影到现有 hammer/legato 位（字节不变）；MusicXML writer 才能写 `<hammer-on>/<pull-off>/<slur>`。 |

**明确延后（本计划不做）**：tuplet/连音（是普遍缺口，之后做；需 measure 先补 tuplet 观测）、弱起/pickup、
速度变化、bend/harmonic/vibrato/palm mute/slap/pop/accent/staccato/let ring 等技巧记号、
歌词/和弦符号/力度/指法/左右手标记/排版/回放效果。

**明确不需要**：多声部。贝斯默认单声部；同拍和弦/双音 = 一个 Beat 多个 Note（同时值）。
独奏贝斯、双指点弦、低音+旋律编配另议。

## 2. 阶段与提交

每一项独立 commit、可回滚；P0 是纯搬运（行为不变），P1/P2 是归属清理（仍保 GP5 输出）。

### P0 — 建层 + 机械搬运（行为不变）

1. 新建 `include/aiaomr/assemble/api.hpp`：剪切上表类型与声明；`writers/api.hpp` 改为
   `#include "aiaomr/assemble/api.hpp"` 并保留 GP5 writer 部分。
2. 搬目录/文件：`src/writers/score_doc/` → `src/assemble/layout/`；
   `src/writers/dump.cpp` → `src/assemble/evidence/dump.cpp`；改 include 路径与命名空间。
   测试按上表搬；writers 测试 target 缩小，新建 `aiaomr_assemble_tests`。
3. CMake：根 `add_subdirectory(assemble)` 放在 measure 之后、writers 之前；
   `aiaomr_assemble` 链接 common/measure/skeleton；`aiaomr_writers` 只链接 common+assemble；
   `aiaomr`/CLI 测试按需加 assemble 链接（public 传递优先，能自动覆盖就不手写）。
4. CLI：`src/cli/**` 中 `writers::WriterMetadata/ScoreDocument/LayoutResult/LossyReason/`
   `to_json/from_json/dump/dump_alignment/assemble_layout` 改 `assemble::`；
   `write_gp5/write_score/WriteOptions/WriteResult` 仍 `writers::`。
5. `tools/check_layers.py`：`ALLOWED_LAYER_INCLUDES` 增 `assemble`；writers 集合删
   skeleton/measure、增 assemble；cli 增 assemble；`PUBLIC_HEADER_BUDGETS` 增
   `include/aiaomr/assemble/api.hpp`（按非空行登记，writers 预算相应下调）。同步
   `docs/architecture/module_contracts.md`（新增 assemble 模块表，writers 缩为 GP5 writer）、
   `docs/architecture/outline.md`（层图、§1.6 拆出 §1.5b/新 §1.6 assemble）、
   `AGENTS.md` 的“五层单向”为“六层单向”，以及 grep 到的 “writers 装配” 表述。

验收（P0）：7 个原有测试 target + 新 `aiaomr_assemble_tests` 全过（case 总数不减少，
只是搬家）；GP5 minimal/features sha golden 原样通过；`ScoreDocument` JSON 往返字节一致；
CLI `write`/`--dump` 输出路径与内容不变；`check_layers --strict-submodules`、
`check_format`、`health` 7/7、`pytest` 67 通过；`git diff -M` 主要是 rename。

### P1 — 模型校验 vs GP5 格式限制（保 GP5 行为）

现在 `validate.cpp` 混了两类约束，拆：

| 约束 | 归属 |
|---|---|
| measure.index 连续、source_index 单调、beat/note 结构、tie 前驱链、同拍同弦唯一、时值合计、空小节/空拍/不完整拍 | `assemble/layout/validate.cpp`（模型不变量） |
| 调号 -7..7、拍号取值集合、时值枚举合法 | `assemble/layout/validate.cpp`（模型合法性） |
| `string_count 4..7`、tuning 长度=弦数 / 严格递增 / MIDI 0..127、`fret_count 0..36`、`clef_transpose ±24`、`tempo 30..320`、`repeat_close -1 或 2..126`、`repeat_alternative 0..255` | `writers/gp5/validate_format.cpp`（GP5 可表示范围） |
| 文本 cp936/255 字节上限（已在 encode 内） | writers/gp5（不动） |

`write_gp5` 先跑 GP5 格式约束、再跑 `assemble::detail::validate_document`（或按原错误顺序
组合）；模型不变量与错误文案不变。**先固定单故障用例 + 当前错误文案快照**，多故障时的错误
拼接顺序若变，作为唯一的预期变更在提交说明里列出（warning/lossy 顺序不动）。
`incomplete_beats`、判定/`lossy_reasons` 仍由 `assemble::validate_document` 产出。

测试调整：`validate_tie_test` 继续以 `write_gp5` 为入口不变；新增注释说明模型/格式归属。

### P2 — assemble 语义约定 + writers 目标格式投影

1. assemble 的“约定格式”是**内部乐谱语义模型**（`ScoreDocument`/`Beat`/`Note` + 不变量 +
   诊断），不是任何目标格式。目标格式的编码值、位掩码、长度/范围上限、排版、回放细节都归
   对应 writer 的映射/风格化，不写进模型语义。
2. `SlideKind` 用语义枚举（shift/legato/out/in…），不再把 GP5 的 0x01..0x20 当模型值；
   `writers/gp5` 的 `slide_mask` 显式映射到 GP5 bitmask。JSON 名称/往返保持。
   `DurationValue` 的值（每全音符等分数）本身是乐理量，保留；注释去掉“与 GP5 代码一致”。
3. `repeat_alternative` 位掩码保留（volta 是乐谱概念）；GP5 的范围检查在 writer。
4. `LossyReason` 结构保留在 assemble；目标格式表达不了的损失由各 writer 追加到自己的
   `WriteResult.lossy_reasons`（当前无新增，现有 code 不动）。
5. 可选（单独 commit，非必须）：`WriterMetadata` 改名 `AssembleMetadata`；若不做就在注释
   写明它是 assemble 的输入元数据。

验收（P2）：`SlideKind` 相关 GP5 sha 不变；JSON 往返不变；纯语义枚举改动单独 commit。

### P3 — 已批准的模型缺口（§1.3；每项独立 commit）

1. **每小节谱号**：`Measure.clef` + 传播 + JSON；测试：跨格换谱号得到正确 clef；
   GP5 字节 golden 不变。
2. **反复导航**：`ScoreDocument` 导航列表 + JSON；assemble 不再产 `navigation_dropped`，
   改由 GP5 writer 产出同名 lossy；测试：含 segno/coda 的文档经 assemble 保留、
   `write_score` 的 lossy code/顺序与现在一致。
3. **slur 区分**：语义连接（hammer-on/pull-off/generic slur）+ GP5 投影；测试：
   H/P/普通 slur 在模型可区分、GP5 写出字节不变。

约束：以上均保持 GP5 字节 golden 不变；`ScoreDocument` JSON 新字段走 additive/缺省；
`write_score` 对外 warning/lossy code 与顺序保持。每项只补最小行为回归。

## 3. 全量验收（最终）

- 所有 C++ 测试套：`aiaomr_assemble_tests` 新增；writers 现有测试（含
  `rhythm_slide_pair_test`）拆分后总 case 数保持（P0–P2）；7 个旧 target 全绿；P3 只增必要回归。
- GP5：`gp5_encode_test` 两个 sha golden、`gp5_fidelity_test` 原样通过；`write_score_test`
  strict/合并顺序不变。
- 边界门禁：`check_layers --strict-submodules`（新层允许集合生效、writers 不再能 include
  skeleton/measure）、`check_format`、`check_config_defaults`、`check_spec_counts`、
  `health_units`、`health_calibration_registry`、`health_px_thresholds` 7/7；`git diff --check`；
  `pytest`（动工前以实测基线为准；当前 78）。
- grep 清零：`writers::ScoreDocument|writers::LayoutResult|writers::assemble_layout|
  writers::to_json|writers::dump`（测试/文档注释中的历史叙述按需更新）。
- 文档：outline/module_contracts/AGENTS 用语与实现一致；C4 registry 无阈值改动，
  若引用行号漂移按 `tools/calibration_registry.py --build` 处理并在提交说明记录。

## 4. 风险与回滚

- **公共 API 断点**：类型/函数跨公共头移动，所有调用点（cli、tests、assessment JSON 读取
  只依赖 schema 不动）一次性更新；不做旧命名空间 alias（AGENTS 禁止兼容壳）。P0 单独 commit，
  出问题 revert 一个提交。
- **头预算**：`check_layers` 强制 `PUBLIC_HEADER_BUDGETS`；新层头按实际非空行登记，writers
  下调；先评审再调表，不绕过检查器。
- **依赖方向**：`assemble` 不得 include writers；`dump` 放 `assemble/evidence/` 后需符合
  evidence 只读 sink 入边规则（只由同在 assemble 的入口/自身 include）。若 check_layers
  对 evidence 路径有额外规则，先调整目录（如 `assemble/dump.cpp`）不绕过检查。
- **错误顺序**：P1 拆分后多错误拼接顺序可能变化，提交说明列明；单故障文案/golden 不变。
- **规模**：约 2.5k 生产行 + 约 1.3k 测试行是 rename/move，diff 大但逻辑零改；P1/P2 另计。
  不做“顺手重构/阈值调整”，避免把层迁移与行为变化混在一个 diff。
- **平铺上限**：开工时 `src/writers/score_doc/` 实际 14 个源文件（`rhythm_marks.cpp` 已在前序
  提交合并），搬成 `src/assemble/layout/` 后仍 14 个；上限 15，再新增文件需放进现有文件或
  另起子域。

## 5. 结果（2026-12-21，已完成）

- P0 `9f200e1`：assemble 层建成（`include/aiaomr/assemble/api.hpp`、`src/assemble/layout` 14
  源文件、`src/assemble/evidence/dump.cpp`、`aiaomr_assemble_tests`），writers 只剩 GP5
  writer；新增公开 `ScoreValidation`/`validate_score`；六层工具/文档/校准 registry 同步。
  P1 `f4b63d8`：GP5 可表示范围拆到 `writers/gp5/validate_format.*`（`write_gp5` 模型 errors
  在前、格式 errors 在后）。P2 `46dd737`：`SlideKind` 语义枚举 + `slide_mask` switch。
  P3 `f4d1639`：`Measure.clef`、`ScoreDocument.navigations`、`Measure.slurs`/`SlurKind`/
  `SlurSpan`（`Note.slur` bool 删除；`[from_beat,to_beat)` 投影为 GP5 hammer 位），JSON
  additive；导航 lossy 移到 GP5 writer。docs 随后同步。
- 实现补充：P0 把 `validate_score` 设为公开模型校验入口（原计划写内部 validate）；P3 加了
  slur span 范围校验（防 JSON 造越界 span 让 encode 越界索引），端点音高决定
  hammer-on/pull-off/generic slur（相等/未知→generic）。
- 生产净行数（`src+include` 非测试）：开工基线 50,207 → 50,581 **+374 行**（其中
  writers+assemble 范围 +369）；测试 +434 行。未新增阈值/C4 规则（registry 因 3 条 constexpr
  豁免 source 改路径而重建，计数不变：450 规则、114+137 阈值、303 constexpr、133 sample）。
- writers+assemble 测试：开工前 writers 57 cases/548 assertions；完成后 assemble
  **44/442** + writers **21/212** = **65/654**（+8 cases/+106 assertions，均为
  clef/navigation/slur/校验归属行为回归）；C++ 总数 246 cases；CTest **15/15**、pytest
  **77 passed**、health **7/7**、`check_layers --strict-submodules`、`check_format`、
  `check_config_defaults`、`check_spec_counts`、`health_units`、`health_calibration_registry`
  （`--strict-evidence`）、`health_px_thresholds`（`--strict`）、`git diff --check` 全过。
- 行为变更（有意）：模型校验不再含 GP5 范围；多故障错误顺序为模型 errors→GP5 errors；
  JSON 增 `clef`/`navigations`/`slurs` 并删 note `slur`（旧 JSON 的 `note.slur` 被忽略）；
  导航不再在装配阶段 lossy，GP5 仍产生同名 lossy/warning 且 strict 以“文件有损”拒绝；
  GP5 字节 golden（c11f…/a4f1…）原样通过。
- 未做：tuplet/pickup/速度变化/技巧/多声部（按决议延后）；C3/C4/多尺度与 10 单元 A/B、
  Guitar Pro oracle 重跑未做（只跑现有 golden/单测）；`check_tidy` 未跑。
