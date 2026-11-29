# writer 层只读审计（2026-11-29）

> 任务 task-76：只读审计 writer 层“数据丢失/契约违背/静默截断/顺序未校验”。
> 方法：只读 `include/aiaomr/writers/api.hpp`、`src/writers/**`、`src/cli/write_command.cpp`、
> `src/cli/pipeline*.cpp`、`docs/spec/gp5_format_notes.md`、`docs/architecture/outline.md`；
> **不改 writers/CLI/config/tests**，未运行写盘实验。量级均为代码路径推断。

## 0. 结论速览

| ID | 优先级 | 位置 | 一句话 |
|---|---|---|---|
| P0-1 | P0 | `docs/architecture/outline.md:104` vs `src/writers/score_doc/assemble.cpp:136-168,170-190,216-232` | 架构契约说“GP5 表达不了的内容在装配阶段**拒绝**”，实现是 **只 warning、静默丢弃**（double/final、navigation、ending 非法、缺拍号默认 4/4）——契约违背 |
| P0-2 | P0 | `assemble.cpp`（LayoutResult.warnings）+ `src/cli/pipeline.cpp:97-106` | 装配 warning **没有产品出口**：`--until write` 直接返回 `kNotImplemented`；`assemble_layout` 全仓无调用者。一旦接线，上述丢弃不会有任何失败/标记 |
| P0-3 | P0 | `src/writers/api.cpp:247-289`、`src/cli/write_command.cpp:36-73` | 成功写出没有 fidelity/lossy 标志：`incomplete_beats` 仅计数并 print；空小节/时值合计不等等只 warning，`write` 仍 **exit 0 写文件**，下游无法区分“完整写出”与“子集降级” |
| P1-1 | P1 | `assemble.cpp:140-146,154-161,200-255` | `repeat_open[bar.measure+1]` 在右缘/末格 start 时 key 无匹配，**静默丢反复开始**无 warning（`std::map` 不越界 UB，但与 `repeat_close` 的 warning 行为不对称） |
| P1-2 | P1 | `src/writers/evidence/dump.cpp`（from_json）、`src/writers/api.cpp:58-206` validate、`assemble.cpp:192-232` | 顺序未校验：`source_index` 全层不读不校验；`measure.index` 只在非 0 时校验；JSON 缺 `index` 时默认 position → 乱序 document 会**原样写出**，没有警告 |
| P1-3 | P1 | `assemble.cpp:96-98,216-232`、`src/writers/api.cpp:88-94` | tempo 只有单个值：skeleton 无 tempo 变化检测，缺省静默 120 无 warning；缺拍号默认 4/4 **只对第一次告警**，后续小节静默 4/4 |
| P1-4 | P1 | `src/cli/pipeline.cpp:28-33,97-106` | `--until` 帮助文案含 `write`，但实现返回 `kNotImplemented`（M4 未接线）；writer 产品路径不存在，只有 `write` 开发旁路 |
| P2-1 | P2 | `src/writers/gp5/encode.cpp:46-59` | `ByteWriter::byte_size_string/int_byte_size_string` 自身静默截断（latent）：**当前**所有可变文本调用点已先检查长度（标题/artist/tabber 超 255 字节均 E_WRITE），但 helper 契约仍会截断，未来新增调用点易踩 |
| P2-2 | P2 | `src/writers/gp5/encode.cpp:74-76,203-217` | `from_channel_short` 魔数映射 `((v>>3)-1)+1`（104→13、64→8、0→1）无注释/无语义测试，只靠字节 golden；与 PyGuitarPro 的一致性未在文档中说明 |
| P2-3 | P2 | `src/writers/api.cpp:120-126` | `repeat_alternative` 只校验 0..255：assemble 只产生 1..8 位掩码，但外部 JSON 可写 >8 位（GP5 语义/reader 行为未验证），无 warning |
| P2-4 | P2 | `src/writers/api.cpp:58-206` | warnings 是自由字符串（`vector<string>`），无结构化 code；调用方/assessment 无法按类别判定（incomplete vs empty-measure vs duration-sum） |
| P2-5 | P2 | `src/writers/api.cpp:180-197` | tie 链用全局 `last_fret`：dead note 会更新 last_fret（rest 不更新），`tie` 到前一个 dead 音（品相同）会被接受；GP5 里 dead 无音高，tie 语义存疑，无测试覆盖 |
| P2-6 | P2 | `docs/spec/gp5_format_notes.md:79-84` vs `api.cpp:199-206` | 文档化行为 vs 实现口径差：空小节/空 beat/部分可读 beat 的 warning 已文档化（不算违背）；**时值合计 != bar_ticks** 只有 warning、文档未提，属“静默接受结构不完整小节” |

已核实**不成立/需纠正**的线索（见 §1.1）：`int_byte_size_string` 静默截断标题→**当前不成立**
（encode 层显式 `E_WRITE`）；`repeat_open` “越界 key”→**是 std::map 无匹配静默丢**，不是内存越界。

## 1. 逐条核实（对应任务线索）

### 1.1 “api.hpp 承诺不截断/不替换，但 encode 静默截断 255 字节”——不成立（已闭环），但 helper 有 latent 风险
- `include/aiaomr/writers/api.hpp:136-138` 承诺“结构/范围/编码不合法返回 E_WRITE，**不做任何截断或替换**”。
- `src/writers/gp5/encode.cpp:46-51` `byte_size_string` 按固定 field 截断；`:54-59`
  `int_byte_size_string` 用 `substr(0,min(0xFF,size))` 截断——**helper 自身会截断**。
- 但当前所有可变文本调用点已**先行检查并返回 E_WRITE**：
  - `encode_text()`：title/artist/tabber `>0xFF` 直接报错（`encode.cpp:130-141`，注释“超长必须报错，
    不能静默截断”）；
  - `write_beat()`：beat text 先 `utf8_to_cp936` 失败报错，再 `size()>0xFF` 报错（`encode.cpp:375-385`）；
  - 其余 `int_byte_size_string/byte_size_string` 调用点都是字面量（`FICHIER GUITAR PRO v5.10`、
    `Bass`、`Moderate`、`%title%` 等）。
- 结论：**当前没有静默截断的数据路径**；`ByteWriter` 截断是防御性实现，属“未来调用点契约不清”的 P2
  （建议 helper 返回 Result/断言，或注释“调用方必须已校验长度”）。
- 另一个真实小缺口：`validate()` 不检查文本长度（`api.cpp:58-206` 无长度项），错误要等 encode 阶段才报；
  仍发生在写文件前，行为正确，只是分层检查不一致（P2）。

### 1.2 validate 只 warning、write_command 仍 exit 0——“成立”，但要区分文档化行为
- `src/writers/api.cpp` `validate()` 中以下只 `warnings`（`write_gp5` 不失败）：
  - `measure.beats.empty()` → “没有 beat（空小节）”（`api.cpp:127-132`）；
  - `BeatKind::kEmpty` → 计数 + warning（`api.cpp:150-160`）；
  - 时值合计 `total_ticks != bar_ticks` → warning（`api.cpp:199-206`）；
  - （`beat.notes` 为空是 error、rest 带音符是 error、notes>7 在 `write_beat` 是 error，正常。）
- `src/cli/write_command.cpp:36-73`：`write_gp5` 成功即 `emit write.done` 并 `return 0`；
  warnings 只写 stderr 与 `write.done.data.warnings`；`incomplete_beats` 只作为字段打印。
- 文档化：`docs/spec/gp5_format_notes.md:79-84` 明确“空小节允许写出但 warning”“kEmpty 写空拍并计入
  incomplete_beats”，**这些是设计行为**；但“时值合计 != bar_ticks”只有 warning、文档未说明（P2-6）。
- 线索里“缺拍号默认 4/4、double/final、navigation、ending 非法只 warning”实际在 `assemble.cpp`
  （不是 `validate`），见 P0-1。

### 1.3 `repeat_open[bar.measure+1]`“越界 key”——是“无匹配静默丢”，非内存越界
- `assemble.cpp:140-146`：`std::map<int,bool> repeat_open`，右缘 start 写 `repeat_open[bar.measure+1]`；
  `:154-161` `kRepeatBoth` side=end 同样写 `bar.measure+1`。
- 消费处只有 `:255` `measure.repeat_open = repeat_open[crop.index]`（`map::operator[]`）；
  末格右缘 start 的 key = 显示格数+1 **永远查不到、且无 warning**（对比 `close_at()` 在
  `display<1` 时有 warning，`assemble.cpp:120-127`）。
- 影响：反复开始丢失 → 输出 GP5 反复结构错误（开头 repeat 标记缺失），只在人工打开 GP 时发现。
- 建议：对 `repeat_open` key 做存在性校验（> 总显示格数/<=0 → warning 或 error），或改成
  “边界→事件列表”再统一消费；至少 warning `repeat_open_lost`。
- 验证：assemble_test 增加“末格右缘 kRepeatStart/kRepeatBoth”“key 超界”用例，断言 warning。

### 1.4 source_index/measure 顺序未校验——成立
- `source_index` 只在 `api.hpp:82` 定义与 `evidence/dump.cpp` to_json/from_json 序列化；
  **writer 编码/validate 完全不读**，也不校验单调性。
- `validate()` 只校验 `measure.index != 0 && measure.index != number`（`api.cpp:101-105`）；
  `from_json` 对缺 `index` 的 JSON 默认 `position`（`evidence/dump.cpp` from_json），因此
  **显式 index 乱序被拒，省略 index 的乱序被接受**。
- `assemble_layout` 直接按 `skeleton.measures` 顺序展开（`assemble.cpp:192-232`），不校验
  `crop.index`/`printed` 单调或跨页连续（skeleton 侧有 `printed_chain_broken` warning，但 writer/assemble
  不读 skeleton warnings）。
- 影响：score_doc.json 或 skeleton 顺序错误 → GP5 小节顺序错误，无任何失败/警告。
- 建议：`validate` 无条件要求 `measure.index == number`（或对缺失 index 要求显式标记），
  并校验 `source_index` 单调不减；assemble 校验 `crop.index` 单调 + `printed` 连续性（或转发 skeleton warnings）。
- 验证：gp5_encode_test 增加“index 乱序/缺 index/source_index 乱序”用例，期望 E_WRITE 或 warning。

### 1.5 GP5 子集限制与无 lossy 标志——成立，且与架构契约冲突
- 子集：单 track、4..7 弦、无 tempo change、无 double/final/navigation/ending
  （`gp5_format_notes.md:10-12,57-75,156-164`；`outline.md:103-108`）。
- `WriteResult` 只有 `incomplete_beats`/`warnings`，**没有 lossy/fidelity 字段**；`write.done` 也没有；
  GP5 文件本身无“本文件是子集”标记。
- `outline.md:104` 写“GP5 表达不了的内容在装配阶段**拒绝**，不猜”，而 `assemble_layout` 对
  double/final（`assemble.cpp:136-168`）、navigation（`:187-190`）、ending 非法（`:170-185`）、
  缺拍号（`:216-232`）全部 **warning 后继续**——与架构契约直接矛盾（P0-1）。
- 建议：二选一并写进 spec——
  (a) 真“拒绝”：装配返回 E_WRITE/`Abstain`，由调用方决定；
  (b) 降级：`WriteResult.lossy_reasons[]` + `write.done.lossy=true` + CLI `--strict`
  （有损即非 0 退出），assessment/监控按 lossy 门处理。
- 验证：assemble_test 对 nav/double-final/ending 断言 error 或 lossy；CLI 集成测 strict 退出码。

### 1.6 `from_channel_short` 映射——P2（魔数兼容性）
- `encode.cpp:74-76`：`min(max((value>>3)-1,-128),127)+1`；调用点仅 `encode.cpp:203-217` 的 MIDI channel
  默认 volume/balance/chorus/reverb/phaser/tremolo（104→13、64→8、0→1）。
- 事实：这是 GP5 channel short 的反向映射（GP5 内部值 = (v>>3)-1），但代码无注释、无单位；
  测试只校验字节 golden（`gp5_encode_test.cpp` 的 oracle 比对），没有语义断言。
- 结论：可能正确（PyGuitarPro 字节对齐是验收门），但“魔法数 + 未文档化 + 无边界测试”是 P2；
  建议注释来源（PyGuitarPro 实测）并对 0/64/104/127/255 加断言。

### 1.7 CP936——成立且是正面项
- `src/writers/gp5/text.cpp`：非 ASCII 走 `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS)` →
  `WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, &used_default)`；失败/`used_default` 均返回 E_WRITE
  （不写 `?`）；Linux/非 Windows 非 ASCII 返回明确 error（文档化限制）。
- 结论：符合 api.hpp 承诺；无问题（建议保持，若有跨平台 CI 补 Linux 行为测试）。

## 2. P0 详情

### P0-1 装配层“只 warning 丢弃”违背 outline“拒绝”契约
- 位置：`docs/architecture/outline.md:104`；`src/writers/score_doc/assemble.cpp:136-168`（double/final）、
  `:170-185`（ending 非法）、`:187-190`（navigation）、`:216-232`（缺拍号默认 4/4；只对第一次告警）。
- 事实：这些信息 GP5 子集表达不了，按 outline 应“拒绝”，实现全部 `result.warnings.push_back` 后继续。
- 风险：一旦装配接线，用户拿到“成功写出但结构缺 nav/double-final/ending”的文件；评估/人工都难以
  区分“完整”与“有损”，且 warning 只在 `LayoutResult` 里，没有下游消费者。
- 量级：推断——歌曲含 D.C./D.S./Fine/Coda/反复结尾时必中；P/V 语料中 nav/ending 常见程度未统计。
- 建议：按 §1.5 二选一；至少把 `LayoutResult.warnings` 提升为结构化 `lossy_reasons` 并贯通到 WriteResult。
- 验证：assemble_test 现有“nav/ending warning”用例改为断言 error 或 lossy 字段；写 GP5 后 CLI 断言。

### P0-2 装配 warning 无产品出口 + `--until write` 未实现
- 位置：`src/cli/pipeline.cpp:28-33`（允许 `--until write`）、`:97-106`（返回 kNotImplemented）；
  `assemble_layout` 全仓无调用者（`git grep assemble_layout` 只命中 api.hpp/assemble.cpp/tests）。
- 事实：产品运行链（`run --until write`）不存在；writer 只能通过 `write --score-doc ...` 开发旁路调用，
  且该旁路从 JSON 读、不经过 `assemble_layout`，所以装配层所有 warning/lossy 信息在当前 CLI 完全不可见。
- 风险：M4 接线时如果只“调 assemble_layout 再 write_gp5”，warning 会被静默吞掉；产品接口承诺
  （outline §1.6）与实现状态不一致。
- 建议：接线时明确 warning→事件/退出码契约；或在 M4 前把 `--until write` 标为未实现（帮助/校验移除）。
- 验证：CLI 集成测 `--until write` 返回明确未实现错误（当前确实 kNotImplemented，但帮助文案误导）。

### P0-3 成功写出无 fidelity/lossy 标志，exit 0 掩盖不完整
- 位置：`src/writers/api.cpp:247-289`（WriteResult 只 warnings/incomplete_beats）、
  `src/cli/write_command.cpp:36-73`（永远 return 0）。
- 事实：`incomplete_beats>0`、空小节、时值合计不等、beat text 标记等只影响 warnings/字段；
  CLI 退出码 0，文件已落盘（原子写保证无半成品，这点是正面项）。
- 风险：自动化（assessment/CI/下游写 GP5 的脚本）把“成功”当“完整”；人工不打开 stderr/GP 不会发现。
- 建议：`WriteResult` 增加 `bool lossy; vector<string> lossy_reasons;`（additive），`write.done` 输出之；
  CLI 增 `--strict`（lossy/incomplete>0 → 非 0 退出）。
- 验证：gp5_encode_test 对 incomplete_beats>0 的 document 断言 lossy=true；CLI 集成测 strict 退出码。

## 3. P1/P2 摘要

- **P1-1 repeat_open 静默丢**（见 §1.3）：建议 key 存在性校验 + warning；补末格/右缘测试。
- **P1-2 source_index/顺序未校验**（见 §1.4）：index 无条件连续、source_index 单调；assemble 校验
  crop 顺序/printed 连续性或转发 skeleton warnings。
- **P1-3 tempo/缺拍号**：`ScoreHeader.tempo` 单值 + `WriterMetadata.tempo` 默认 120；
  `skeleton::ScoreMeta` 没有 tempo 变化字段，`assemble.cpp:96-98` 直接用 metadata.tempo 且**无 warning**；
  缺拍号默认 4/4 只对第一次告警（`assemble.cpp:224-232`）。建议：缺 tempo 时 warning“按 120 写出”，
  缺拍号每个变更点都记（或汇总条数）；验证：assemble_test 加“无 tempo→warning”“连续缺拍号”用例。
- **P1-4 `--until write` 文案/实现不一致**（见 P0-2）：帮助文案移除或实现接线。
- **P2-1 ByteWriter 截断 latent**（见 §1.1）：helper 改返回 Result 或加注释+断言。
- **P2-2 from_channel_short 魔数**（见 §1.6）。
- **P2-3 repeat_alternative>8 位**：`validate` 只查 0..255（`api.cpp:120-126`）；assemble 只产生 1..8 位；
  外部 JSON 可写 0xFF，GP5 reader 语义未验证；建议限制到 assembler 支持位或 warning。
- **P2-4 warnings 无 code**：`vector<string>` 无法机器分类；建议 `struct WriterWarning{code,message}`（additive）。
- **P2-5 tie 链与 dead note**：`last_fret` 在 dead 音后仍更新（`api.cpp:180-197`），tie 到 dead 同品会被接受；
  GP5 dead 无音高，语义存疑；建议 dead 后清空 last_fret 或加测试确认。
- **P2-6 空小节/时值合计口径**：空小节已文档化；时值合计 warning 未文档化，建议写入 spec 或升级 error。

## 4. 正面项（保持）
- 原子写：先 `<out>.gp5.tmp` 再 `MoveFileExW`/`rename` 替换；失败/异常清理 tmp，不留半成品
  （`src/writers/api.cpp:190-289`）。
- 结构/范围错误是 E_WRITE（弦号/品位/tie 链/tuning 单调/measure.index/时值枚举/文本编码），
  不写 `?`、不静默降级（`encode.cpp:375-385`、`text.cpp`）。
- 标题/artist/tabber 超 255 字节显式报错（`encode.cpp:130-141`）。
- `gp5_format_notes.md:156-164` 记录了与 PyGuitarPro 的有意差异（note.type、repeatAlternative、不写 `?`）。

## 5. 未验证 / 边界
- 只读代码，未构造 score_doc/GP5 做写盘实验；未用 PyGuitarPro oracle 复核 from_channel_short 与
  repeat_alternative>8 位等语义（属“未验证”而非“已成立”）。
- 未统计 P/V 语料中 nav/ending/tempo 缺失的实际频率，因此 P0 影响面是“有则必中”的推断。
- 未审计 `writers/tests` 覆盖缺口细节（只读结论：assemble_test 覆盖多小节/拍号/调号/反复/结尾 warning，
  未见 repeat_open 右缘/末格与 source_index 顺序用例）。
- 工作树有外部 WIP（writers 未被本任务修改）；行号以审计时工作树为准。
