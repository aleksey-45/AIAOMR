# 提取 assemble（拼装）层计划（2026-12-21）

> 基线：writers 重构完成后（commit `9346777`）。触发条件已成立：拼装结果
> （`ScoreDocument`/`LayoutResult`）将由 GP5 之外的常见消费者复用。
> 目标：在 measure 与 writers 之间新增 `assemble` 层，拥有 canonical 乐谱模型与拼装逻辑；
> `writers` 变成纯目标格式写出器（第一个仍是 GP5）。

## 0. 非目标（本计划不做）

- 不实现 MusicXML/MIDI/PDF 等第二消费者；本计划只做层边界与模型归属。
- 不改 rhythm/对齐/tie/音高算法，不改现有 lossy/warning 的**内容与顺序**，不改阈值。
- 不改 GP5 字节（minimal/features sha golden 必须原样通过）、`ScoreDocument` JSON schema
  （`schema_version=1`、`layer:"writers"` 暂不改）、CLI 产物路径
  （`writers/score_doc.json`、`writers/alignment.json` 暂不改名；改名另案）。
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
| `layout/` | `assemble.cpp`, `score_meta.*`, `rhythm*`, `staff_pitch.*`, `ticks.hpp`, `validate.*` | 原 `src/writers/score_doc/` 原样搬（14 个源文件，≤平铺上限 15） |
| `evidence/` | `dump.cpp` | 原 `src/writers/dump.cpp`（模型 JSON + alignment JSON，只读 sink） |
| `tests/` | `assemble_test`, `assemble_rhythm_order_test`, `rhythm_test`, `rhythm_tie_test`, `staff_pitch_test` + `test_main.cpp` | 原 writers 测试 |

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

### P2 — 去 GP5 风味（模型层可复用）

1. `SlideKind` 枚举值改为语义值（不再等于 GP5 bitmask）；GP5 的 `slide_mask` 用显式
   switch 映射到 0x01..0x20。JSON 名称/往返保持。`DurationValue` 的值本身就是乐理分数
   （每全音符等分数），保留；只把注释“与 GP5 代码一致”去掉。
2. `RepeatAlternative`/`repeat_alternative` 位掩码语义保留在模型（volta 是乐谱概念）；
   GP5 的范围检查在 writer。
3. `LossyReason` 保留在 assemble；本阶段不拆 code 集合。GP5 特有损失将来由
   `WriteResult.lossy_reasons` 追加（当前无新增，现有 code 不动）。
4. 可选（单独 commit，非必须）：`WriterMetadata` 改名 `AssembleMetadata`；若不做就在注释
   写明它是 assemble 的输入元数据。

验收（P2）：`SlideKind` 相关 GP5 sha 不变；JSON 往返不变；纯语义枚举改动单独 commit。

## 3. 全量验收（最终）

- 所有 C++ 测试套：`aiaomr_assemble_tests` 新增；writers 原 49 cases 拆分后总 case 数保持；
  7 个旧 target 全绿。
- GP5：`gp5_encode_test` 两个 sha golden、`gp5_fidelity_test` 原样通过；`write_score_test`
  strict/合并顺序不变。
- 边界门禁：`check_layers --strict-submodules`（新层允许集合生效、writers 不再能 include
  skeleton/measure）、`check_format`、`check_config_defaults`、`check_spec_counts`、
  `health_units`、`health_calibration_registry`、`health_px_thresholds` 7/7；`git diff --check`；
  `pytest` 67。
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

## 5. 结果（完成后回填）

- P0/P1/P2 状态、生产净行数、测试 case/assertion、门禁命令结果：待填。
