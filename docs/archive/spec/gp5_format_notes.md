# GP5 子集写出格式笔记

> 状态：Draft（2026-11-27；2026-12-21 assemble 提取后归属校正）。范围：`writers`（GP5 writer）层
> 只用纯 C++ 写出的 GP5 字节布局；canonical 模型与拼装在 `assemble` 层。
> 目的：替代 PyGuitarPro sidecar；PyGuitarPro 只作开发期 oracle，不进产品运行链。

## 1. 来源与边界

- 格式事实来自公开的 GP5 逆向资料与对 PyGuitarPro 0.11 输出文件的**黑盒字节观察**
  （同一份 `ScoreDocument` 先由 PyGuitarPro 写出，再逐字节比对），**没有复制其源码**。
- 本文只覆盖 `assemble::ScoreDocument`（供 writers 的 GP5 writer 消费）需要的子集；不含多轨、多声部、和弦图、歌词、
  鼓谱、RSE 细节、效果器链、页面文本自定义。
- 写入策略：**先写 `<out>.gp5.tmp`，再原子改名**；任何校验失败不产出文件。

## 2. 文件骨架（写顺序）

| 段 | 内容 | 备注 |
|---|---|---|
| version | `0x18` + `FICHIER GUITAR PRO v5.10` + 6 个 0 | byte-size string，字段宽 30 |
| info | title/subtitle/artist/album/words/music/copyright/tab/instructions | int-byte-size string；notice 条数 0 |
| lyrics | trackChoice=0；5 行 ×（起始小节 1 + 空串） | 固定 5 行 |
| master effect | I32 100、I32 0、11 个 0 | 均衡 10 段 + gain |
| page setup | A4 210×297、边距 10/10/15/10、比例 100、`0xFF 0x01`、10 个模板串 | 模板串照 GP 默认值 |
| tempo | tempoName、tempo、hideTempo、song key、octave | 默认 `Moderate` / 120 / 0 |
| midi channels | 64 ×（I32 音色 + 6 × I8 + 2 个 0） | 通道 0/1 用本轨音色；通道 9 写 -1 |
| directions | 19 × I16(-1) | Coda/Segno/Fine 等标记槽位 |
| master reverb | I32 0 | |
| counts | measureCount、trackCount(1) | |
| measure headers | 逐小节 flags + 变更字段 | 见 §4 |
| track | 单轨，见 §5 | |
| measures | 逐小节：voice1、voice2（空）、lineBreak | 见 §6 |

## 3. 整数与字符串

- 全部小端；`I8` 有符号、`U8` 无符号、`I16`/`I32` 小端有符号。
- `byte_size_string(s, field)`：`U8(len)` + `len` 字节 + 右侧补 0 到 `field`。
- `int_byte_size_string(s)`：`I32(len+1)` + `U8(len)` + 字节。
- `int_size_string(s)`：`I32(len)` + 字节。
- 文本一律先转 **cp936（GBK）**；编不进去报 `E_WRITE`，不写 `?`。空串写成长度 0。

## 4. 小节头 flags

| bit | 含义 | 我们的写法 |
|---|---|---|
| 0x01 | 拍号分子 | 首小节恒写；之后仅变化时写 |
| 0x02 | 拍号分母 | 同上 |
| 0x04 | 反复开始 | `repeat_open` |
| 0x08 | 反复结束 | `repeat_close >= 0`，写 `repeat_close + 1`；取值 2..126，避免 i8 溢出 |
| 0x10 | 反复结尾段 | `repeat_alternative` |
| 0x20 | marker | 未支持 |
| 0x40 | 调号 | 首小节恒写；之后仅变化时写 |
| 0x80 | 双小节线 | `BarlineStyle::kDouble/kFinal`；GP5 无独立 final 类型，final 按 double 写出并记 warning |

写值顺序：`U8(flags)` → 分子 → 分母 → repeatClose(+1) → marker → 调号两个 I8
（fifths，0=大调/1=小调）→ repeatAlternative → 四字节 beam 组 → 结尾占位 0 → tripletFeel。
非首小节在 flags 前多一个 0 字节。

## 5. 单轨字段

| 字段 | 值 |
|---|---|
| flags1 | 0x08（可见） |
| 名称 | `Bass`，byte-size string 固定 40 |
| 弦数 | `string_count`（4..7；GP5 调弦只有 7 个槽位） |
| 调弦 | 7 × I32，GP 顺序（1 = 最高弦，IR 低音弦在前需反转）；不足补 0 |
| port / channel / effectChannel | 1 / 1 / 2（写的是 channel+1） |
| fretCount / offset | `fret_count` / 0 |
| 颜色 | `255,0,0` + 1 个 0 |
| flags2 | 0x43（tablature + notation + diagramList） |
| autoAccentuation / bank / humanize | 0 / 0 / 0 |
| clefTranspose | `clef_transpose`（贝斯 -12） |
| clefTransposeSecondary | 最低弦 MIDI < 35 时 12，否则 0 |
| 保留 | I32 100 + 12 个 0 |
| RSE | 4 × I32(-1) + 4 个 0 + 两个空 int-byte-size string |
| 轨道区结尾 | 1 个 0 |

## 6. 小节、拍、音符

- 每小节固定写 2 个 voice：voice1 的 beat 列表 + voice2 计数 0；最后 `U8 lineBreak`。
- 空小节（0 拍）允许写出（truth 里 old_man 有 24 个），但会记 warning + `lossy_reasons` 的
  `empty_measure` code；不补休止。
- 没读出来的 beat 写 `BeatKind::kEmpty`：GP5 status=empty + 可选 beat text（如
  `UNREADABLE: glyph`），既不补音也不补休止；`WriteResult.incomplete_beats` 计数，
  同时在 `lossy_reasons` 写 `incomplete_beat`，并在 `write.done`/stderr 里报出来。
- 部分可读的 beat 可以写 normal + text 标记（保留已读音符），只进 warning，不计入
  `incomplete_beats`、不算 lossy。writer 不会把结构错误自动降级成空拍，避免掩盖 bug。
- 拍 flags：0x01 附点、0x40 非 normal 状态；rest 写 status=2。时值字节：
  whole=-2、half=-1、quarter=0、eighth=1、sixteenth=2、thirtySecond=3、sixtyFourth=4。
  `assemble::DurationValue`（whole..sixtyFourth，值 1..64）是乐理量；上面是 GP5 写层映射出的字节，
  模型不携带 GP5 编码值。
- 音符存在性用 `U8 stringFlags`：`1 << (7 - gp_string)`。
- 音符 flags：0x20（type+fret 必有）、0x04（ghost）、0x08（有 note effects）。
  顺序：`U8 flags`、`U8 type`（1 normal / 2 tie / 3 dead）、`I8 fret`（tie 写 0）、
  `U8 flags2`；有 slur 或滑音时再写 `U8 effectsFlags1`、`U8 effectsFlags2`：
  - `effectsFlags1 = 0x02`：hammer-on/pull-off 位，GP5 用它表达 slur/legato（MuseScore
    `importgtp-gp5` 的 `EFFECT_HAMMER` → `createSlur`；PyGuitarPro 读成 `effect.hammer`）。
    GP5 的 slur 是“连续位”：从第一个带 0x02 的音起，到第一个不带 0x02 的音止；模型用
    `Measure.slurs`（`SlurSpan{from_beat,to_beat}`，端点为本小节 `beats` 闭区间下标）表达语义连音，
    GP5 writer 把它投影为 `[from_beat, to_beat)` 的拍标位（终点拍不标）；`kind`（`kSlur`/`kHammerOn`/
    `kPullOff`，JSON 名 `slur`/`hammerOn`/`pullOff`）按端点发声音高判定，不改 GP5 位与字节。
    带 shift/legato `slideTo` 的起点音不标 hammer/legato 位（既有语义）。
    **边界**：GP5 没有独立 slur 记号；GP8 打开这种 GP5 时显示的是 H/P 加弧线（实测
    `slur_writer_test.gp5` 为 `H H H` + 弧），不是 GP8 的 `<Legato>` 独立 slur。
    独立 slur 只存在于 GP6+/GP8 GPIF；GP5 路径可保真到 hammer/pull 或 legato slide。
  - `effectsFlags2 = 0x08`：有滑音时置位，后跟 `U8 slideMask`；slur 与滑音可同时存在，
    此时 flags1=0x02、flags2=0x08、再写 slideMask。
  - 滑音类型是 `assemble::SlideKind` 语义枚举（0..5，不带位值）；GP5 的 `slideMask` 位
    （0x01 shift、0x02 legato、0x04 outDown、0x08 outUp、0x10 intoFromBelow、0x20 intoFromAbove）
    在 `src/writers/gp5/encode.cpp` 的 `slide_mask` 显式映射；JSON 枚举名（shiftSlideTo 等）不变。
- `ScoreDocument` JSON（`schema_version=1`，additive）：
  - `measure.clef`：`"bass"`/`"unknown"`（`Measure.clef`，从 skeleton 的 `ScoreMeta.clef`/
    `clef_changes` 按显示格传播；GP5 不消费，字节不变）；
  - `measure.slurs`：`[{from_beat, to_beat, kind:"slur"|"hammerOn"|"pullOff"}]`（端点为本小节
    `beats` 闭区间下标）；
  - `navigations`：`[{measure, kind}]`（`kind` = `segno`/`coda`/`fine`/`dc`/`ds`/`to_coda`；
    沿用显示格 index 语义）。
  `Note.slur` bool 已删除；旧 JSON 的 `note.slur` 被忽略，缺新键按 unknown/空/缺省读回；GP5 byte
  layout 对既有样本不变。
- 拍结尾再写 `I16` GP5 display flags（0）。
- 弦号换算只在一处：`gp_string = string_count - ir_string + 1`。

## 7. 已知坑（来自 PyGuitarPro 0.11 实测，写实现时必须避开）

1. `Note.type` 默认是 `rest(0)`；普通音必须显式写 1，否则文件在别的 reader 里可能被当成休止。
2. tie 的 fret 在文件里写 0，读回时按同弦前一个音解析。模型校验（`assemble::validate_score`，
   `write_gp5` 写出前调用）要求 tie 必须接**紧邻前一拍**的同弦同品非 dead 音（休止/空拍清链；
   跨小节允许），不满足即 `E_WRITE`；拼装时对不满足的 tie 降为普通音并记 `tie_dropped`
   （lossy，`--strict` 拒绝）。
3. 调号不能用 `hasattr` 猜（`F# minor` 与 `F minor` 都能命中），要用 `(fifths, major)`
   的拼写表；30 个组合在 0.11 里都存在。
4. `clefTransposeSecondary` 缺省时 PyGuitarPro 会按最低弦音高算成 12，不是 0；保持一致才能字节对齐。
5. MIDI 通道表 64 条都要写；`channel % 16 == 9` 的 4 条（9/25/41/57）音色写 -1，
   其余未用通道写 25。
6. 页面文本是模板串（`%title%` 等），不是歌曲字段本身。
7. 非 Windows 构建暂不做 cp936 转换：非 ASCII 文本直接报错（后续用 libiconv 补齐）。

## 8. 验证

- 产品运行链只写文件，不做 roundtrip（C++ 侧没有 GP5 reader）。
- 测试/评估用 PyGuitarPro 解析 C++ 产物：小节数、拍号、调号、调弦、每拍 `duration/dots/rest`、
  每音 `string/fret/tie/slide/slur`（`effect.hammer`）与 `ScoreDocument` 逐项相等；同一文档
  两次写出 sha256 相同。
- 已做字节级比对（C++ 输出 == PyGuitarPro 0.11 输出）：
  - 最小两小节谱：`c11f93c8…`（1466 字节）；
  - 特性谱（附点/ghost/dead/tie/滑音/和弦/5 弦/换拍换调/反复）：
    `a4f1acb8…`（1593 字节）。
  - cp936 中文标题单独覆盖（Windows-only 测试，断言标题按 GBK 字节写出）。
  这些 sha 已写进 `src/writers/tests/unit/gp5_encode_test.cpp`；改编码器导致 sha 变化时，
  必须重新跑 oracle 比对，不能直接改常量。
- 真实 truth 语义回归（本次实跑，入口见 §10）：night_dancer 102 小节 / 494 拍 / 352 音；
  old_man_and_sea 38 / 111 / 111（含 2 条 slide、24 个空小节）；hanabi 107 / 356 / 303
  （含 56 条 tie）。三首逐小节、逐拍、逐音与 truth 对比全部一致。
- 可选第二 reader：alphaTab（Node，dev-only；引入前需单独批准）。

## 10. 开发/测试入口

`write` 子命令是不经过 staff 节奏推导的旁路，用于单独驱动 native writer 做编码器测试：

```powershell
# truth.gp5 -> ScoreDocument JSON（PyGuitarPro，dev-only）
.\.venv\Scripts\python.exe tools\assessment\truth_to_score_doc.py `
  --truth assessment/P/bass/night_dancer/truth/night_dancer.gp5 `
  --out build/tmp/nd.score_doc.json

# JSON -> .gp5（纯 C++，不读图）
build\ninja\src\cli\aiaomr.exe write `
  --score-doc build/tmp/nd.score_doc.json --out build/tmp/nd.gp5 --json

# 写出的 .gp5 与 truth 做语义对比
.\.venv\Scripts\python.exe tools\assessment\truth_to_score_doc.py `
  --truth assessment/P/bass/night_dancer/truth/night_dancer.gp5 `
  --out build/tmp/nd.score_doc.json --written build/tmp/nd.gp5
```

102 小节 CLI 写墙钟中位约 37 ms（含进程启动与 JSON 解析）；同一 JSON 两次输出 sha256 相同。
`write` 仍是开发/测试旁路（ScoreDocument JSON -> .gp5，不读图）；产品路径是
`run --until write`（`assemble_layout` -> native encode，见 §11）。

热路径基准（同一进程重复写，摊掉启动/JSON 解析）：

```powershell
build\ninja\src\cli\aiaomr.exe write `
  --score-doc build/tmp/nd.score_doc.json --out build/tmp/nd.gp5 --repeat 1000
```

night_dancer（102 小节）：约 1.1 ms/次（含写盘）；峰值工作集约 13.7 MB，1000 次不增长
（无泄漏）。编码热路径已去掉每拍的 map/vector 分配，并给 ByteWriter/JSON 容器预留容量。

## 9. 与 PyGuitarPro 0.11 的有意差异

1. 普通音符显式写 `type=1`。PyGuitarPro 的 `Note.type` 默认 `rest(0)`，不显式设置时会写 0；
   0 在 GP5 语义里不是 normal。我们的产物在真实 reader 里更稳，也因此不与“默认构造”的
   PyGuitarPro 输出字节相同（oracle 比对时两边都显式写 normal）。
2. `repeatAlternative` 写原始位掩码。PyGuitarPro 的 `writeRepeatAlternative` 对 >1 的掩码
   会写成“最高置位后的位置”（例如 3 写成 2），语义损失；我们保留完整掩码。字节 golden
   只覆盖 `repeat_alternative=1`。
3. 不做 `Note.type` 的静默降级、不写 `?` 占位；编不进去直接 `E_WRITE`。

## 11. 数据保真：lossy / strict 契约

产品路径 `aiaomr run --until write` = `writers::write_score`（`assemble::assemble_layout` -> 合并
装配 lossy -> native GP5 encode），写出 `<out>/<song>.gp5`。assemble 填布局 + beats：**时值/休止优先来自
staff 符号**（符头填充、符干+梁层/符尾钩、附点、tie、`RestData` 休止；`src/assemble/layout/rhythm`），
**音高优先来自 TAB**，TAB 列按页面 x 对齐最近的 staff 节奏事件；缺 tempo/调弦等全局信息由 CLI
`--title/--artist/--tabber/--tempo/--tuning/--fret-count/--clef-transpose` 提供，缺项按默认值
写出并记 warning。

附点计数以 measure 的 `notehead.dot_count`/`rest.dot_count` 为唯一来源（measure 在关联时按
“点宽高 ≥ 0.25×符头 box”过滤梁边/噪声碎片）；assemble 不再用 0.25/0.7deg 几何二次重算。

有效拍号由统一 helper 解析（`MeasureData.time` 优先 → skeleton meta 拍号 → 4/4 defaulted），
`assemble_layout` 与 `rhythm` 共用同一结果；拼装不再读取 `crop.time_beats/time_beat_type`，
默认 4/4 只作为显式声明后的 fallback。

**只有一侧有证据也写出音符**（2026-12-05 起的装配策略）：
- TAB 列没有符头时值：按默认四分音符补写一个 beat，记 `column_no_head`（落在休止上仍丢弃）。
- 符头没有 TAB 列：用 staff 谱面音高（谱系 `staff_pitch.cpp`：谱号最下线 + 线/间 step +
  调号 + 显式 ♯/♭/♮，再按 `clef_transpose` 换算发声音高）→ 调弦上取最低把位的弦/品；
  写 warning，不算 lossy（音高有谱面证据）。
- 符头时值读不出（实心无符干/双附点）：按默认四分音符写出，记 `duration_defaulted`。
- 只写出一部分音高（和弦里某个音判不出）时整拍保留 `kEmpty`，不写半截和弦。
- 全局缺拍号仍按 4/4 写出并记 `time_signature_defaulted`；缺证据的地方逐条进 lossy，不静默。

判不出音高、也没有 TAB 数字的拍保留 `kEmpty` 并进 lossy。

- `assemble::assemble_layout` 返回 `LayoutResult.lossy_reasons`（`LossyReason{code,message}`，结构化 code）：
  GP5 子集外的结构不再只 warning/静默丢，逐条标记。code 集合：
  `barline_unmatched`、`ending_pass_invalid`、
  `ending_range_invalid`、`time_signature_defaulted`、`repeat_open_lost`、
  `repeat_close_unmatched`、`measure_data_duplicate`、`measure_data_unmatched`、
  `multi_rest_count_invalid`、`multi_rest_tab_notes_dropped`、
  `tie_dropped`（tie 找不到紧邻前一拍同弦同品非 dead 音——含休止后/空拍后/和弦局部不匹配——时
  降为普通音，不写坏 tie）、
  `repeat_count_defaulted`（反复结束已检出但次数不可读→按 x2 写出；`--strict` 拒绝）、
  `duration_defaulted`（符头时值读不出→四分音符）、
  `column_no_head`（TAB 列没有 staff 时值证据→四分音符补写）、
  `column_over_rest`（TAB 数字落在休止上→丢弃）、
  `multi_rest_beat_unsupported`。
  double/final 小节线已接线：GP5 只有 double 位，final 按 double 写出并记 warning（不 lossy）。
  （`navigation_dropped` 自 P3 起由 GP5 writer 追加，不在 `LayoutResult.lossy_reasons`；见下条。）
- 导航记号（P3）：`assemble_layout` 保留 `ScoreDocument.navigations`、不再产 `navigation_dropped`；
  GP5 写不出导航，`write_gp5` 追加等价 warning（`导航记号未写出（N 处）`）与 `navigation_dropped`
  lossy（排在 `validate_score` 检出项之前；`write_score` 再把装配 lossy 放最前，对外 code/warning
  顺序与改前一致）。strict 下该 lossy 由 `write_gp5` 按“文件有损”拒绝（`E_WRITE`、不落盘）；
  GP5 字节不变。
- `assemble::validate_score`（`src/assemble/layout/tracks/validate.cpp`，`write_gp5` 写出前调用）**只做
  模型不变量/合法性**（measures 空/超过 10000、measure.index 连续、`source_index` 单调、
  `time_beats`/`time_beat_type`、`key_fifths` -7..7、beat/note 结构、时值枚举合法、tie 前驱链、同拍同弦唯一、
  `slide_pending`、slur span 范围等）。其“可写出但不完整”经 `write_gp5` 统一进
  `WriteResult.lossy_reasons`：`empty_measure`、`incomplete_beat`、`duration_sum_mismatch`、
  `duration_gap`、`duration_overflow`（按 code 聚合计数）。`validate_score` 的模型错误（tie 找不到
  紧邻前拍同弦同品音、rest/empty 带音符、同拍同弦重复、时值/弦号/品位/小节顺序非法等）使
  `write_gp5` 返回 `E_WRITE`，不落盘。
- GP5 可表示范围（P1 起）：`writers::detail::validate_gp5_format`（`src/writers/gp5/validate_format.{hpp,cpp}`）
  检查 `string_count` 4..7、`tuning` 长度=弦数/严格递增/MIDI 0..127、`fret_count` 0..36、
  `clef_transpose` ±24、`tempo` 30..320、`repeat_close` -1 或 2..126、`repeat_alternative` 0..255。
  `write_gp5` 先收集 `validate_score` 的模型 errors，再追加格式 errors（多故障时模型错误在前、
  格式错误在后，相对旧版是一处预期顺序变更；单故障文案不变）。
- `WriteResult.lossy = !lossy_reasons.empty()`；`write.done` 与 `run.finished` 的 `lossy_reasons`
  同为 `[{code,message}]` 数组（空数组也输出），human 摘要暴露 `lossy` 与 `lossy_reasons`，
  stderr 逐条打印 `lossy: <code>: <message>`。
- 入口边界（A5）：`writers::write_score(skeleton, measures, metadata, out, options, staff_symbols={})`
  是产品唯一入口（`ScoreWriteResult{layout, write}`，`layout` 供 `--dump`）；它调用
  `assemble::assemble_layout` 后再做 GP5 编码，并把装配的
  `warnings`/`lossy_reasons` 合并到 `WriteResult` 前部（`assemble_layout` 在前；写层的
  `navigation_dropped` 与 `validate_score` 检出项在后，导航在模型校验 lossy 前），`lossy` 由合并后
  的列表重算，strict 时任一侧有损都在落盘前返回 `E_WRITE`。已有
  `LayoutResult` 的调用方用 `write_score(layout, out, options)` 复用同一合并/strict 逻辑。
  `write_gp5(ScoreDocument, out, options)` 保留旧签名，契约收窄为“只校验/编码已装配文档”
  （模型不变量 + GP5 格式校验；可写出 lossy 含 `navigation_dropped` 与 `validate_score` 的
  `empty_measure` 等，不感知装配 lossy），供 `write` 子命令与编码器测试使用。
  CLI `write_stage` 只把 `--strict` 映射为 `WriteOptions.strict` 并上报结果，不再自行合并。
  `staff_symbols` 省略或传空向量安全：没有 staff 节奏证据时按 TAB 列默认四分或空小节处理
  （逐条 lossy，不越界、不猜休止）；有 staff 证据时行为不变。
- tick 数学单源：`src/assemble/layout/ticks.hpp`（quarterTime=960、全音符=3840）。
  `validate_score` 与 `rhythm` 的时值/小节 tick 共用 `duration_ticks`/`measure_ticks`；
  无法用整数 tick 表达的拍号在 `validate_score` 报错、在 rhythm 退回 4/4 默认。页面 x 换算仍由
  `assemble/layout` 内部 helper 负责，与 review 的共用留待 A4，本阶段未改数值。
- P2/P3 语义投影：`SlideKind` 为语义枚举（GP5 位值只在 `writers/gp5/encode.cpp::slide_mask`
  映射），`DurationValue` 1..64 为乐理量；`Measure.slurs` 的 `[from_beat,to_beat)` 投影为
  hammer/legato 位（`kind` 不改位）；`Measure.clef` 不参与 GP5 编码；`navigations` 由写层记
  lossy。GP5 字节 golden 不变。
- CMake 契约（2026-12-21 P0 提取 assemble 后）：`aiaomr_assemble` 以
  `PUBLIC aiaomr_common aiaomr_measure aiaomr_skeleton` 声明依赖；`aiaomr_writers` 只依赖
  `aiaomr_assemble`（+ common），不再直接链接/包含 skeleton/measure。
- `WriteOptions.strict=true`（CLI `--strict`）时：`assemble_layout` 有损 -> 写出前 `E_WRITE`；
  写层有损（`navigation_dropped` 或 `validate_score` 检出项）-> `write_gp5` 按“文件有损”`E_WRITE`；
  都不落盘，CLI 退出码 2（`fail` 对 `kWriteFailed` 返回 `kExitCodeWriteOrTool`）。
- 缺省表现信息（缺 tempo 按 120、缺调弦按标准贝斯调弦）只记 warning/不计 lossy：
  它们不丢记谱内容，只影响回放默认值。
- 顺序校验：`skeleton.measures` 的 `crop.index` 必须严格递增（否则 `E_WRITE`）；
  `ScoreDocument.measures[i].index` 必须等于 i+1；`source_index` 非 0 时必须单调不减
  （多小节展开可重复），乱序 `E_WRITE`。全 0 `source_index`（JSON 旁路）跳过来源校验。
- 文本不静默截断：title/artist/tabber/beat text 超 255 字节在编码前 `E_WRITE`；
  `ByteWriter` 的 byte-size/int-byte-size helper 遇到超长只置 overflow 标记，
  `encode_gp5` 末尾统一返回 `E_WRITE`，不写“长度字段说谎”的坏文件。

## 12. 多轨与其它轨写出（T19D/T19B，2026-12-23）

实现与验证详见 [`20261223_t19d_gp5_multitrack.md`](../reports/20261223_t19d_gp5_multitrack.md)、
`20261223_cp2_checkpoint.md` 与 T19B 验证记录；本节为格式/接线契约摘要。

### 12.1 多轨容器与投影（T19D）

- `write_gp5(document, path, options)` 的 `options.tracks`：空=默认 target-only
  （`document.tracks` 为空走旧 legacy 单轨路径；非空仅写 `document.target` 轨，行为/字节
  与旧单轨 golden 相同）；非空=按给定 TrackId 顺序写一份多轨 GP5（去重保序；允许任意
  子集/不含 target，不自动补 target；未知 id → `E_WRITE`）。模型校验：空选择走
  `validate_score(document)`（保留旧目标单轨 warning/lossy 文案）；显式选择走
  `validate_score(document, selection)`（errors 全轨；warnings/lossy 汇总所选轨）。
- 写出布局：全曲一份共享 `MeasureHeader`（实调 key/time/barline/repeat）；轨道区首轨前
  1 字节占位，N 个 track block（`flags1=0x08`、name cp936 ≤40B、string_count/tuning、
  port=1/channel/effect、fret_count、`flags2` TAB `0x43` / staff-only `0x02`、
  clefTranspose/Secondary 等）；全部轨后 1 字节；measure bodies 时间优先
  `m1t1..m1tN, m2t1..m2tN, ...`，每轨每小节必有 body（缺席见 §12.3）。
- 通道对（首 16 通道相邻成对并避开打击乐通道 9）：`(0,1)(2,3)(4,5)(6,7)(10,11)(12,13)
  (14,15)` → 最多 **7 轨**，>7 → `E_WRITE`。MIDI 通道表 64 项按所选轨 program 写；
  `TrackHeader.program` 显式优先（0..127），缺省按乐器表（bass 33、guitar 25、vocal 53、
  keys 4、piano 0、trombone 57、trumpet 56、sax 65 等；unknown/drums 由 assemble
  validate 拒绝）。
- **非吉他 staff-only 轨**（`string_count==0`）：`flags2=0x02` notation-only，不写
  TAB/和弦图；虚拟 7 弦网格高→低 `[108,90,72,54,36,18,0]`、fret 0..36；写谱音高
  `sounding = written_pitch.midi + transpose_semitones` 单音取高→低第一条满足
  `0<=sounding-tuning<=36` 的弦；和弦按音高升序贪心占未用弦，无解 → `E_WRITE`；
  tie 沿用前拍弦位；staff-only 滑音在虚拟网格无确定弦位 → `E_WRITE`。
- **实音/实调投影**：每物理小节对所选轨 present 的 `StaffMeasure.key` 按
  `transpose_key_fifths_shift(transpose_semitones)` 换算实调；所选轨实调 key 必须一致
  （fifths+major），冲突/越界 `E_WRITE`；写谱 key 缺失（nullopt）不算冲突，记
  `key_unknown` lossy + warning，实调取其它已知轨或前一小节/C 大调占位，strict 拒绝。
  GP5 无乐器半音移调字段 → 非目标轨写谱面为**实音**（非原印刷移调谱；MusicXML 后置
  再保留写谱）；`song.key` 恒写 C 与旧 golden 一致；clefTranspose 取
  `TrackHeader.clef_transpose`（T18B 非目标 0）；单谱表非 TAB 轨 primary==secondary；
  **双谱表轨按 T25 固定 0/12（见 §12.1.1）**；canonical `kBass/kTreble` 单谱表不单独投影
  （T05 未验证 per-track 谱号显示）。

### 12.1.1 双谱表 notation-only 轨（T25，2026-12-23）

- 目前**仅 keys/piano 等非 TAB 2-staff 轨**可按一轨双谱表写出（GP5 无 per-note staff；
  T25 用 `clefTranspose` primary/secondary 声明大谱表）：
  - 校验（`validate_gp5_format`）：一轨恰 2 个 staff、`string_count==0`（TAB 轨不支持双谱表
    → `E_WRITE`）、上谱表 `kTreble` + 下谱表 `kBass`（否则 `E_WRITE`）；>2 staff 仍
    `E_WRITE`（仅支持单谱表或双谱表轨）。单谱表轨字节不变。
  - 投影（`project.cpp`）：`Gp5TrackMeasure` 增 `voice2`（单谱表轨为空 = GP5 voice 2 空）；
    双谱表轨 `voice1 = staff 0`（上谱表）、`voice2 = staff 1`（下谱表），`flags2=0x02`
    notation-only、虚拟 7 弦网格不变；`clef_transpose=0`、`clef_transpose_secondary=12`
    （上 treble / 下 bass）；`encode.cpp` 每小节 body 先写 voice1 再写 voice2（beat 计数
    计入两 voice）；每个 staff 独立 `previous` 映射（tie 不跨 staff）。
  - key：所选轨每物理小节在两 staff 上解析同一有效写谱 key，再按 `transpose_semitones`
    换算实调（跨轨/两 staff 冲突仍 `E_WRITE`；`key_unknown` 口径不变）。
  - 证据（lead）：`build/tmp/t19d_verify/oracle_twostaff.gp5` 1732B，sha256
    `08c32b7fb7bda4bb8c37cc4648361b351831ef6160cc129fdfd11439d62b1585`（双谱表 keys +
    bass 双轨 golden）；`gp5_multitrack_test.cpp` T25 case；原“多谱表拒绝”错误测试改名；
    单谱表既有 golden 全过。详见 `docs/archive/reports/20261223_t25_writer_twostaff.md`。

### 12.2 CLI 写轨接线（T19B）

- `aiaomr run --write-tracks target|all|<TrackId,...>`（默认 `target`）：CLI 解析为
  `RunOptions.write_tracks`，写阶段映射到 `writers::WriteOptions.tracks`：
  - `target`（`WriteTrackSelection::kTarget`）→ `options.tracks` 空，走旧默认目标单轨
    路径；默认字节与 `--write-tracks target` 相同（Hello/p12 实测 target 字节一致）。
  - `all` → 展开为装配后 `document.tracks` 的 TrackId 列表（文档顺序），写一份多轨 GP5；
    无轨文档报 `E_WRITE`。
  - 显式 ids → 按给出顺序（重复在解析期报错，空/保留字 `target/all` 解析期报错）；
    未知 id 在装配后校验并报 `E_WRITE`（message `write_tracks: unknown track id 'x'
    (available: ...)`），不落盘；不自动补 target。
- 写阶段对非 `target` 选择调用 `measure::read_measure_rows`（T17）读取全部 kept staff
  行，经 `PipelineContext.staff_rows` 传给 `cli::write_score` → `writers::write_score`
  → `assemble_layout(..., staff_rows)`；`--until write` 默认 target 不读 T17 行（保持
  默认路径开销/文档/字节）。T17 行失败仅 stderr 报告（不阻断目标）；选中轨无可读内容
  时由 writer `empty_measure` lossy / strict `E_WRITE` 显式暴露，不静默漏轨。
- 证据：Hello page-01 `--write-tracks "bass,trombone,keys"` → 3-track GP5 2129B、8 小节，
  PyGuitarPro 读回 Bass/33、trombone/57、keys/4；未知 id `E_WRITE` 退出码 2；CLI 38/759
  通过。T25 后 Hello `--write-tracks "keys,bass"`（11 行 plan 含 `~drums`）exit0：
  `hello.gp5` 1930B、sha256 `00f8d76805d6822111d8ed34c8de4d30163b3ec529432b4b574110423955127a`；
  PyGuitarPro 读回 2 轨：keys clef `0/12`、虚拟 7 弦、program 4、notation-only，voice1
  m1=2/m2=8 音、m3–8 空、voice2 各小节休止；Bass TAB 4 弦 clef -12/12、program 33、
  全休止。**内容只部分可读**：m3–8 为 `%` 一小节反复记号未展开（空）、m1 whole-rest 读成
  1920、4 处 duration_sum_mismatch/duration_gap、6 处 empty_measure lossy + 上下谱表
  时值合计 1920≠3840 warning；这是结构写出 OK，不是 truth/准确率通过。p12 旋转页
  exit0 20 measures 2 tracks **2812B**（T25 校验/投影变化后 2813→2812；非 truth；key
  unknown 16 口径不变）。

### 12.3 限制 / 未验证

- **双谱表支持范围（T25）**：仅非 TAB 2-staff（上 treble + 下 bass、`string_count=0`）
  可写；>2 staff、TAB 多 staff、上/下谱号顺序不符仍 `E_WRITE`。**GP5 真实客户端的大谱表
  渲染/归属未验证**（仅 PyGuitarPro 读回 + 字节 golden）；voice1=staff0/voice2=staff1
  是 GP5 承载假设，非 per-note staff 证据；多 voice/多声部仍不在本期。
- **钢琴/其它轨真实内容未验**：Hello keys 上下 voice 仅部分读出（m1 whole-rest 1920
  残差、m3–8 `%` 反复未展开为空、时值合计/empty_measure lossy），不能当 truth/准确率
  通过；无其它轨 truth；真实钢琴双谱表跨 staff 归属/符干梁/符头读取未验证。
- GP5 全局实调 key 要求所有所选轨兼容，不同写谱调经移调换算后冲突会拒绝写出；非 TAB
  单谱表轨仍用实音/实调投影（非原印刷移调谱）。
- `--write-tracks all/ids` 对不存在的轨道/无内容轨依赖 writer `E_WRITE`/lossy；未对
  跨端口 channel≥16、>7 轨做支持承诺。
