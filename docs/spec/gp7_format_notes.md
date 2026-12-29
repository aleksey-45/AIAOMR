# Guitar Pro 7（`.gp`）写出格式笔记

> 状态：2026-12-24（Guitar Pro 7 `.gp` 迁移后）。适用范围：`writers` 的 Guitar Pro 写出路径
> `write_gp7`（`include/aiaomr/writers/api.hpp`，实现 `src/writers/gp7/`），以及
> `write_score` 统一入口；canonical 模型与拼装在 `assemble` 层。旧二进制格式说明已归档到
> `docs/archive/spec/`（历史资料，不作当前实现依据；归档索引见 [docs/archive/README.md](../archive/README.md)）。

## 1. 产物与容器

- 产物：Guitar Pro 7/8 可读的 `.gp` 文件（ZIP；主文件为 GPIF XML `Content/score.gpif`）。
  产品链纯 C++（`src/writers/gp7/`：`write.cpp` / `gpif.cpp` / `gpif_xml.cpp` / `zip.cpp`），
  运行时无 Python 依赖。
- ZIP 为 **store**（不压缩）条目，CRC32、本地头 + 中央目录 + EOCD；当前写出条目：
  `VERSION`（内容 `7.0`）、`Content/`、`Content/PartConfiguration`、`Content/score.gpif`。
  不照抄真实 GP8 的 15+ 条目（`meta.json`/ScoreViews/Stylesheets 等读取端不要求）。
- `Content/PartConfiguration`：每轨 1 字节 flags——TAB 轨（`string_count > 0`）写 `0x03`
  （五线谱 + TAB），非 TAB 轨写 `0x01`（仅五线谱，读回 `showTablature=false`，避免钢琴等
  被显示成空 TAB 谱表）。
- 原子落盘：先写 `<out>.tmp` 再改名（Windows `MoveFileExW` / POSIX `rename`）；失败清理临时文件，
  不产出半成品。校验/`strict` 拒绝不落盘。

## 2. GPIF 结构

根为 `<GPIF>`，主要节点（`src/writers/gp7/gpif_xml.cpp`）：

- 版本/编码：`GPVersion=7`、`GPRevision required="12021" recommended="12023">12025`、
  `EncodingDescription=GP7`。
- `Score`：`Title`/`Artist`/`Tabber` 等元数据（CDATA 转义）；`MasterTrack` 含 `Tracks` 列表与
  `Automations`（`Type=Tempo`，`value = tempo 2`，Bar=0 / Position=0）；`AudioTracks` 为空；
  `Tracks` 下每轨写 `Name`、`Sounds/MIDI/Program`（GM program）、`Transpose`、
  `InstrumentSet`（静态 acousticPiano 描述；回放 program 由 Sounds 决定）、`Staves`、`Bars`。
- `Tracks[*]/Staves`：每轨 1..N 个 Staff（双谱表 = 同一 Track 两个 Staff；不是两条独立轨）。
  Staff 写 `Clef`（`G2` treble / `F4` bass）、`Tuning`（`Pitches` 低→高；非 TAB 轨也写占位）。
- `MasterBars`：每小节一个 MasterBar，含 `Key`（`AccidentalCount` / `Mode` / `TransposeAs`）、
  `Time`（`"beats/beat_type"`）、`Bars`（按 staff-major 列出全部所选轨/谱表的 bar id）。
- `Bars`：每 bar 的 `Voices` 固定 4 槽（`id` 或 `-1`）；每槽对照一个 `Voice`（`Beats` 为 beat id
  列表）。canonical 的 `beat.voice` 为 0..3；**每 bar 每 staff 最多 4 个声部，超出 `E_WRITE`**。
  不同 voice 的拍各自成链，reader 沿 voice 链读回。
- `Rhythms`：按 `(NoteValue, AugmentationDot)` 去重，`ref` 引用。`NoteValue` 覆盖
  Whole/Half/Quarter/Eighth/16th/32nd/64th，附点写 `AugmentationDot` 个数（当前模型只支持单附点）。
- `Beats`：`Dynamic=MF`（模型暂无力度）、`Rhythm` 引用、`Legato`（slur 链，见 §4）、
  `FreeText`（`beat.text`；`kEmpty` 无 text 时写 `UNREADABLE` 以区分“未读出”与休止）、`Notes`
  （休止/空拍不写 `Notes`）。休止 `kRest` 与占位 `kEmpty` 在 GPIF 都是无音符 beat；`kEmpty`
  另由 `FreeText` 标记并计入 `WriteResult.incomplete_beats`。
- `Notes`：`Properties` 写音高与位置（见 §3）；`Tie`（见 §4）；`InstrumentArticulation=0`。

## 3. 音高与移调

- **TAB 轨**（`track.header.string_count > 0`）：Note 用 `String = tab.string - 1`（GPIF 0 基，
  对应 `Tuning` 低→高）与 `Fret = tab.fret`；读取器用 `tuning[string] + fret` 得实音。
  `tab.string` 必须在 `1..tuning.size()`；`tuning + fret` 的实音必须在 `0..127`。
- **非 TAB 轨**：Note 只写 pitched-only 属性——`ConcertPitch`、`TransposedPitch`、
  `Octave`（`midi/12`）、`Tone`（`midi%12`）、`Midi`，**不写 `String`/`Fret`**；不受固定弦域/
  调弦限制。实测 MIDI 0..127（alphaTab 1.9.0 与 MuseScore 4.7.8 读回正确，见 §7）。
  真实 GP7/8 样本中未观察到 pitched-only 写法；Guitar Pro 本体未验证。
- **移调**：`Track/Transpose = track.header.transpose_semitones`（alphaTab
  `displayTranspositionPitch`）。实音 `sounding = written_midi + transpose`；
  `ConcertPitch`/`Midi`/`Octave`+`Tone` 用实音，`TransposedPitch` 用写谱拼写。
  实音越界 `0..127`、TAB 轨缺 `tab`、非 TAB 轨缺 `written_pitch` → `E_WRITE`。
- 调号：GPIF 的 `Key` 在 `MasterBar` 上跨轨/跨谱表共享。每小节按所选轨/谱表遍历顺序取**第一个
  已知 key** 写 `MasterBar.Key`；同一小节其它已知 key 不同 → 计数并记 `key_conflict` lossy
  （不 `E_WRITE`）；全部缺失 → 按其它所选轨 / 上一小节 / C 大调占位并记 `key_unknown` lossy；
  `fifths` 超出 `-7..7` 仍是非法输入 `E_WRITE`。
- 谱号：每 bar 写 `Clef`（treble=`G2`、bass=`F4`），随 per-staff `clef` 变化；`kUnknown` 按
  `clef_transpose` 缺省谱号写出并记 warning（不 lossy）。
- 调弦：TAB 轨用 `header.tuning`；非 TAB 轨缺调弦时写默认 6 弦 `[40,45,50,55,59,64]` 占位，
  仅 warning（pitched-only 音高不依赖调弦）。
- 速度：`header.tempo` 写 `MasterTrack` Tempo automation（`tempo 30..320`，越界 `E_WRITE`）；
  assemble 缺省按 120 并记 warning。速度变化/中途 tempo 未建模。

## 4. tie 与 slur

- **tie**：Note 级 `<Tie origin="true" destination="false"/>`（起点）/`<Tie origin="false"
  destination="true"/>`（终点）/中间音两者皆 `true`。canonical 的 `NoteKind::kTie` 是延续音；
  投影时在同 track/staff/voice 的**紧邻前一拍**找同音高起点（TAB 轨同 string+fret，非 TAB 轨同
  写谱音高）；休止/空拍清链，跨小节允许。找不到前音 → 不写 tie，计 `tie_unmatched` lossy。
- **slur**：GPIF 用 **Beat 级 `<Legato origin="..." destination="..."/>` 链**（不是 `<Slur>`
  节点，也不写 `HopoOrigin/HopoDestination`）：起点 `true/false`、中间 `true/true`、终点
  `false/true`。canonical `StaffMeasure.slurs` 的 `from_beat`/`to_beat` 是本小节扁平 `beats`
  闭区间下标；要求两端 `voice` 相同，且只对 `[from,to]` 内该 voice 的拍标 Legato（中间夹着的
  其它 voice 拍跳过）。所有 `SlurKind`（kSlur/kHammerOn/kPullOff）都按乐句 Legato 写；
  HOPO 技法另议。
  - 非法范围（负下标 / `to <= from` / 越界）由 `assemble::validate_score` 直接拒绝
    （`E_WRITE`），不会进入投影。
  - 端点 voice 不同 → `slur_unrepresented` lossy。
  - 同 voice 区间内部重叠（如 `[0,3]` + `[2,5]`）会被 OR 合并成一条连续链 → 计
    `slur_overlap_merged` lossy；仅共享端点的相邻链（`[0,2]` + `[2,4]`）是正常连续链，不记 lossy。

## 5. 当前未写出的内容（lossy / warning）

GP7 写层对模型已有但当前不写出/有损的字段逐条记 warning + `LossyReason{code,message}`，
不静默丢弃；`--strict` 时任何 lossy（含 `write_score` 合并进来的装配 lossy）都在落盘前
`E_WRITE` 拒绝。

| code | 触发 |
|---|---|
| `navigation_dropped` | `ScoreDocument.navigations` 非空（segno/coda/fine/D.C./D.S./To Coda） |
| `barline_unrepresented` | 非 `kSingle` 小节线（double/final 等） |
| `repeat_unrepresented` | `repeat_open` / `repeat_close` / `repeat_alternative`（反复、ending） |
| `ghost_unrepresented` | `note.ghost`（按普通音写出） |
| `slide_unrepresented` | `note.slides` 非空（滑音未写出） |
| `dead_note_unrepresented` | `NoteKind::kDead`（闷音按普通音写出） |
| `tie_unmatched` | 延续音找不到紧邻前拍同音高起点 |
| `key_unknown` / `key_conflict` | 见 §3 |
| `slur_unrepresented` / `slur_overlap_merged` | 见 §4；非法范围由 `validate_score` 拒绝，不在此表 |
| 模型校验 lossy | `validate_score` 的 `empty_measure` / `incomplete_beat` / `duration_sum_mismatch` / `duration_gap` / `duration_overflow` / `tie_dropped` 等 |

仅 warning（不 lossy）：`clef_unknown`、非 TAB 轨缺调弦的 `tuning` 占位。

**MusicXML 是并列的完整结构输出**：`write_musicxml` 支持双谱表、repeat/ending/barline/
navigation、tempo direction、逐 staff key/clef，以及 tie/slur；GP7 writer 有损的反复/小节线/
导航结构应以 MusicXML 为准。GP7 记 lossy 的 ghost/slide/dead 在 MusicXML 里真正编码：闷音写
`<notehead>x</notehead>`、括号音写 `<notehead parentheses="yes">`、pair 滑音在起点/终点写
`<slide type="start|stop" number="N"/>`（配对规则与 `apply_pair_slides` 同口径；找不到合法后继记
`slide_unmatched` lossy，legato/shift 与单侧方向只记 warning）。`aiaomr run --until write
--musicxml` 同一次运行另写 `<out>/<song>.musicxml`；`--write-tracks` 对两种格式同一语义。

## 6. 校验与错误（`E_WRITE`）

`write_gp7` 先跑 `assemble::validate_score`（模型不变量；`options.tracks` 非空时按所选轨），
再追加 `validate_gp7_format` 的错误（模型错误在前、格式错误在后），任何 error 即返回
`E_WRITE`、不落盘；之后再投影、聚合 lossy、判 `strict`、生成 GPIF/ZIP 并原子落盘。
`validate_gp7_format` 检查（只列关键项）：

- `tempo` 30..320；旧单轨文档（`tracks` 为空）不接受显式 `options.tracks`，并校验 legacy 头部：
  `string_count`/`tuning` 一致、`tuning` 严格递增（低→高）且 MIDI 0..127、`fret_count` 0..36、
  `clef_transpose` -24..24。
- canonical 轨：`program` 0..127（缺省由 `resolve_program` 取 GM program，无缺省则报错）。
  轨的 `string_count`/`tuning` 一致性、`fret_count >= 0`、每轨至少 1 个 staff、`key.fifths`
  -7..7、TAB `tab.string`/`fret` 范围与实音 0..127 由 `assemble::validate_score`（模型不变量）
  检查；未知 `TrackId` / 缺 target 由 `resolve_write_tracks`/`validate_score` 报错。
- 投影层另检查每 bar 每 staff 的 `beat.voice` 必须 0..3（最多 4 声部），以及 §3 的 tab/
  written_pitch/实音范围（`validate_score` 目前只校验 voice 0/1，voice 2/3 与 legacy 回推由
  这一层兜底）；`fifths` 越界、非法 slur 范围、缺省 program 缺失已由校验层拒绝。

不设：轨数上限、TAB 弦数 4..7 的 writer 限制、虚拟弦网格/音域限制（旧二进制 writer 的
7 轨 / 虚拟 6 弦 `40..109` 等限制已随旧 writer 删除）。canonical/assemble 仍对目标 TAB 轨的
`string_count` 要求 4..7（TAB 调弦槽位与 `TabPosition` 语义，属模型层，不是 GP7 编码限制）。

## 7. 验证与 oracle

- 开发期 oracle（不进产品运行链）：
  `tools/assessment/gp7_oracle/`（`@coderline/alphatab` 1.9.0 pin）——`read_gp.mjs` 读回
  `.gp` 并输出轨/staff/小节/音高/tie/legato 链摘要；`legacy_binary_to_gp7.mjs` 仅用于
  Phase 3 truth 迁移（旧二进制 truth 转 `.gp`）。
  MuseScore Studio 4.7.8 可 CLI 导入 `.gp`/`.musicxml` 交叉验证。
- 已验收证据（2026-12-24，详见 [迁移计划](../archive/plan/20261224_guitarpro_gp7_migration.md) §0 与
  `build/tmp/migration_phase0/`）：
  - 最小单谱表、双谱表、pitched-only 钢琴（MIDI 0..127）、tie 链（中间 both）与 Beat 级 Legato
    slur 链均可被 alphaTab 1.9.0 / MuseScore 4.7.8 读回；真实 GP8 fixture 28 条 slur =
    128 个 Legato beat，MuseScore 读成 28 个 Slur spanner。
  - `clarinet_VIII`：80 小节 / 457 音 / 3 tie / 31 slur；`Hebrides`：268 小节 / 451 音 /
    13 tie / 32 slur（m61 两条部分重叠合并为 31 条链并记 `slur_overlap_merged`）。
  - 钢琴样本 `Dancing Line`（13 系统×2 staff、64 小节；`--write-tracks all` 读回 1535 音）、
    `tempruyuan`（137 小节；`--write-tracks all` 读回 3386 音、8 对 tie；写谱 key 冲突记
    `key_conflict`）。两个样本不在仓库内，属外部/本地验证材料。
- **未验证/风险**：Guitar Pro 本体未安装未实测；真实 GP7/8 文件未观察到 pitched-only；
  MuseScore 4.7.8 打开完整 Hebrides 崩溃（源 6 个 ≥5 拍超满小节，`validate_score` 已报
  `duration_overflow`，诊断裁到 ≤4 拍后正常导入）。
- 读回/回归工具链：`write` 子命令可由 `ScoreDocument` JSON 直接驱动 `write_gp7`（不读图）：
  `aiaomr write --score-doc build/tmp/nd.score_doc.json --out build/tmp/nd.gp --json`；
  产品路径是 `aiaomr run --until write`（`assemble_layout` → `write_gp7`，写出
  `<out>/<song>.gp`）。测试/评估读回由 alphaTab/MuseScore/独立 GPIF reader 完成，产品运行链
  不含 reader。
