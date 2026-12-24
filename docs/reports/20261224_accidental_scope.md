# CP5-A 临时记号小节内作用域（task-27）

日期：2026-12-24。Owner：model-track。改动域：assemble 写层 + 测试 + 本报告。
状态：实现/合成测试已写入；**未由本 agent build**，等待 lead 统一构建/回归结果；真实页行为未测量。

## 1. 用户确认规则

- 临时号只对**当前小节**、**同一 staff**、**同一线/间**（同写谱 letter+octave）的后续音持续。
- 同位置新临时号/♮ 覆盖；♮ 之后后续同位置仍为 0（即使 key 原本升降）；再出现显式 ♯/♭ 再覆盖。
- 到小节线清空，下一小节回到 key signature（key 回调）。
- 不同八度、不同 staff、不同线/间不传播；同拍和弦各按各自线位。
- 显式临时号优先于 key；TAB target 轨音高仍由 `string/fret` 决定，不套 staff accidental carry；
  非目标 staff-only 轨/写谱音高使用该状态。

## 2. 集成现场与冲突解决

工作树为 `master(64962d8e)` 与 `bench/pure-staff(b333d11d)`（branch CP5-B chord 实现 `f04b8589`）的未收口集成。
本 agent 只在 lead 明确授权后编辑 assemble 冲突文件，**未执行 git add/commit/分支操作**，未碰
skeleton/purify/cli/tools。已解决并确认 `src/assemble/**` 无 `<<<<<<<` / `=======` / `>>>>>>>` marker：

- `src/assemble/layout/staff_pitch.cpp` / `.hpp`
- `src/assemble/layout/rhythm_events.cpp`
- `src/assemble/tests/unit/staff_pitch_test.cpp`、`track_rows_test.cpp`

其余 UU（cli/pipeline_stages、purify/system/layout、purify tests、tools/file_size_tiers）留给 lead/对应 owner。

## 3. 实现

### staff_pitch（assemble/layout/staff_pitch.cpp）

- 保留 master T20：`clef_base` 支持 bass（最下线 G2）与 treble（最下线 E4），未知谱号返回 nullopt。
- `staff_position(head, base)` 随谱号算 letter+octave（不再固定 G2 低音）；bass/treble 加线/加间用同一
  step 公式。写谱 `written = (octave+1)*12 + letter_semitone + accidental`；返回 `sounding = written +
  context.clef_transpose`（TAB target 为 −12，staff-only 写谱口径为 0）。
- 小节内 carry：`resolve_staff_pitches` 先按真实时间序排列该 measure 的符头：`cx` 升序；同拍和弦
  按 `cy` 自上而下、再按原下标（不依赖 `noteheads` 数组恰好有序）。状态 `map<(letter,octave), offset>`
  只保存“相对自然音的 offset 真值”；key 不在状态 key 内。顺序处理：
  1. 当前 head 有附着显式 ♯/♭/♮ → 使用该 offset 并写入/覆盖状态（多个附着取首个，同旧实现）；
  2. 否则同 `(letter,octave)` 有 carry → 使用 carry；
  3. 否则 `key_offset(letter,key_fifths)`。
  显式号取代 key；♮ 写 0 后续沿用 0；重 ♯/♭ 再覆盖。异八度（letter 同、octave 不同）不同 key；
  异线/间（letter/octave 不同）不同 key；每 staff 的 `symbols` 单独调用、互不共享状态。
- 小节线清空：状态只在一次 `resolve_staff_pitches` 调用内存在；`staff_head_pitch` 每次按本小节
  `symbols` 重新计算，下一小节自然回 key（调用方按 measure 调 `collect_events`/`build_staff_row_rhythm`）。
- 保留 branch `locate_fret` 与 `locate_chord_frets`（和弦不同弦分配）原实现。
- 无新增阈值/constexpr；沿用既有 `kLetterSemitones/kSharpOrder/kFlatOrder` 等表。

### rhythm_events（合并 master T18B 与 branch chord 分配）

`fill_staff_pitch_beat` 同时保留两边意图：

- `staff_only = pitch_context.tuning.empty()`：直接 `pitch_from_midi(pitch,key)` 写 `written_pitch`，
  `string/fret=0`、无 tab；tie 前驱按写谱 MIDI 唯一匹配（T18B 语义）；不重新分配弦。
- 非 staff-only（有调弦）：tie 沿用前驱并占用其弦（`blocked_strings`）；其余 normal 音符先收集
  `pending`，整拍经 `locate_chord_frets(pitches,tuning,fret_count,blocked_strings)` 分配互不相同的弦/品；
  无可行分配或任一音高缺失 → 整拍 kEmpty（不写半截和弦）；`ordered` 保持 event 原 head 顺序。
- TAB target 实际拍仍由 `fill_tab_beat` 用 TAB `string/fret` 写；canonical target `written_pitch` 仍按
  `sounding(string/fret+tuning) − transpose` 计算。staff carry 仅进入 `collect_events` 的谱面参考
  `event.pitches`（TAB 与谱面交叉校验 warning、slur hammer/pull 语义），不决定 TAB 音高。

## 4. 测试（合成行为回归）

`src/assemble/tests/unit/staff_pitch_test.cpp`（297 行，S）：

- 保留 incoming CP5-A 基础 carry test（A4♯→沿用→♮）与 CP5-B `locate_chord_frets` test。
- 新增 `临时号按时间序延续/♮取消/再♯覆盖/小节线回 key`：故意乱序数组，验证按 cx 时间序
  （A4 A♯→自然→♮→自然→♯→沿用），以及 key +5（A 原为 A♯）下 m1 显式♮后续仍 0、m2 回 key A♯。
- 新增 `只对同 staff 同 letter+octave 延续`：和弦 F3/G2 各按线位（G♭ 不影响 F3）、后续 G2 沿用♭；
  B2♯ 不传播到 B3；另一 staff 同线 G2 回 key 自然。
- 新增 treble：G4♯ 沿用到同线后续，F5/E4 不受影响，小节线回 G4 自然；key +1 下 F5→F♯5、G4 不变。

`src/assemble/tests/unit/track_rows_test.cpp`（850 行，L）：

- 新增集成 case：非目标 vocal staff-only 4×A4（head0 显式♯、head2 显式♮）经 per-row consumer 生成
  written MIDI 70,70,69,69（A♯4 两个→A4 两个）；target bass 同时给 4 个 TAB 列（string1/fret0）和
  带♯/♮ 的 target 谱面符号（期望 mismatch warning），target 4 拍仍全部是 TAB string1/fret0、
  canonical written E2(40)；默认 target 与 selected vocal/all validation errors 为空，vocal 无 lossy。
- 既有 track_rows_test 1–4 与 T23 曲线用例保留。

**测试要求（lead build）**：重建 assemble tests（含 `staff_pitch_test`、`track_rows_test`、其他
rhythm/chord/tie/slide/treble/T23 回归），以及 CLI/GP5/staff truth 回归；本 agent 未运行。

## 5. 文件行数 / 门禁

- `src/assemble/layout/staff_pitch.cpp` 325 行：S→**M**；`staff_pitch.hpp` 43 行（不计）。
- `src/assemble/layout/rhythm_events.cpp` 591 行：**L**（保持）。
- `src/assemble/tests/unit/staff_pitch_test.cpp` 297 行：S（≤300，保持）。
- `src/assemble/tests/unit/track_rows_test.cpp` 850 行：M→**L**。
- 本 agent 未改 `tools/file_size_tiers.py`（当时有未解决冲突，由 lead 合并）；请 lead 按上面改档。
- `check_format.py --verbose` 对这 5 个文件均 ok；`git diff --check` 仅换行 warning。`check_layers.py`
  当时因 `tools/file_size_tiers.py` 的未解决 marker 报 SyntaxError，未能完成层门禁；assemble 自身无 marker。
- 无新增阈值/校准规则/constexpr；无需 C4 registry 变更。

## 6. 未验证边界 / 已知限制

1. **未 build、未真实页回归**：以上仅设计+合成测试；真实 `black_shout`/`aitsura`/`go_go` 等页的
   accidental carry 改善未量化；由 lead/CP5 评估确认。
2. **写谱拼写**：canonical `written_pitch` 的 step/alter 仍由 `pitch_from_midi(midi, key_fifths)` 决定
   （staff-only 与 target 投影同一既有口径），不是“谱面线位字母+显式号拼写”。因此调外变音可能拼成
   等音异名（如 C 调谱面 B♭ 线→midi 46 会被拼为 A♯2；C 调 B♯→C3），MIDI/作用域状态正确但
   `Pitch` 字母/变音号可能与谱面写法不同。本次任务未改模型拼写 API（避免动 RhythmEvent/API/schema）；
   若验收要求 `written_pitch` step/alter 严格随线位+临时号，需另开字段/API 变更。
3. **TAB target**：实际 TAB 音高/拍未变；`event.pitches` 现在含 carry 用于交叉校验与 slur kind，
   故 mismatch warning 文本/数量及 `SlurSpan.kind` 可能与旧不同（warning 仍非 lossy；GP5 hammer 位
   只看 slur 存在，预期字节不变）；未跑 target-only GP5 golden 字节验证。TAB target no-TAB 回退
   （无数字列时用谱面音高定位弦品）会使用 carry 后音高 + chord 分配——这是有意的“写谱音高”路径。
4. **跨小节 tie**：下一小节状态回 key；staff-only tie 延续由 fill 分支复制前驱音（保留写谱 pitch），
   非 tie 同位置音符按 key。真实谱面的 courtesy accidental（跨小节再提示）未建模；若谱面在下一小节
   显式重画临时号则按显式号处理。
5. **同一 head 多个冲突显式号**：取 accidentals 向量中首个（旧行为）；不解决矛盾标记。
6. **同拍同线重复音/多声部**：同 cx 内按 cy 再下标顺序；异线不受影响；若同一线位重复（不常见），
   后来的同位置音沿用先处理者写入的状态。真实 `noteheads` 按 (cx,cy) 排序；手工构造若 cx/cy 全 0
   则退化为下标序。
7. **小节内换谱号/调号字形**：assemble 以该 measure 的 effective clef/key 为整格口径（T23）；同一小节
   中途 change 到不同 letter/octave 映射不建模（不在 CP5-A 范围）。
8. 非目标行 assemble 诊断（tie/slide dropped）仍不并入 target-only `LayoutResult`（T18B 既有边界）；
   本任务未改。
