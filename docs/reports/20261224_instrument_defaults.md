# 2026-12-24 乐器表/缺省语义与纯 staff 目标扩展（CP6）

## 范围与基线

- 基线：`19918047`（master 与 pure-staff 分支的 merge 基线）。
  该基线收口了 T25/T20/T21/T23 与 pure-staff 分支的 6 笔改动；当时 gates：
  C++ 8 套件 + health 7/7 + pytest 104。
- 本报告记录基线之后的第一笔“乐器/缺省”改动；不改 truth/expected/assessment 原图。
- 用户方向：乐器列表取**摇滚乐队 + 交响乐团常见乐器（打击乐除外）+ unknown**；
  **只有 guitar/bass 需要 TAB/弦数/调弦/品数**，其它乐器（含小提琴）不走 TAB；
  一个乐器多少轨/staff 应可显式写出；能缺省的信息不写死。
- CLI 与识别层边界（回答“是否短路识别层”）：`--rows`/`--instruments` 只覆盖行计划；
  **同时给 `--class P|V|S` 时** recognition 走 `class-hint` 短路（不加载 prompt、不联网、
  不调 AI，CLI 计划直接覆盖 row_plan）；只给结构而**不给 `--class`** 时仍会跑 AI 取
  class/instrument，AI 行观察随后被 CLI 计划无条件覆盖（缓存只存 AI 观察、不固化 CLI 计划）。

## 1. 乐器表扩展（`include/aiaomr/common/instrument.hpp`）

新增 19 个常见乐器（保留旧枚举值不变，避免字符串/缓存在旧值上漂移）：

- 键盘/电声：`electric_piano`、`organ`、`harpsichord`（保留 `keys`、`piano`）。
- 木管：`flute`、`piccolo`、`oboe`、`english_horn`、`clarinet`、`bass_clarinet`、
  `bassoon`、`contrabassoon`（保留四种常见萨克斯与泛称 `sax`）。
- 铜管：`french_horn`、`bass_trombone`、`tuba`（保留 `trumpet`、`trombone`）。
- 弦乐：`violin`、`viola`、`cello`、`double_bass`、`harp`。
- 不含：鼓/打击乐（旧 `drums` 仍保留仅为明确拒绝/`~` 丢弃；不进入可写列表）、
  ukulele/banjo/mandolin/lute/sitar/oud 等民谣/世界乐器、次中音号/cornet/flugelhorn 等
  非“摇滚乐队+交响乐团核心”的扩展（如以后需要再按同一表加）。
- 别名：`bass_guitar`/`electric_bass`→bass，`acoustic_guitar`/`electric_guitar`→guitar，
  `synth`/`synthesizer`→keys，`horn`→french_horn，`violoncello`→cello，
  `contrabass`/`upright_bass`→double_bass 等；规范名 roundtrip。

每件乐器的默认字段：

| 字段 | 说明/例子 |
|---|---|
| transposition（written→sounding） | bass/guitar/double_bass/contrabassoon -12；piccolo +12；trumpet/clarinet -2；alto sax -9；tenor sax -14；baritone sax -21；english horn/french horn -7；bass clarinet -14；其余常见为 0；sax/other/unknown/drums 无隐式值（sax/other 需显式 transpose；unknown/drums 不可作可写轨），显式 transpose 可覆盖 |
| pitched | 除 unknown/drums 外均为 true |
| `instrument_has_tab` | **仅 bass、guitar**；其它全部 false |
| `default_string_count` | bass=4，guitar=6，其它=0（不适用/未知） |
| `default_tuning` | bass 4/5/6/7 弦=原 E1A1D2G2 表；guitar 6 弦=E2A2D3G3B3E4，7 弦加 B1；其它 nullopt |
| `default_staves` | 仅 piano/keys=2；其它 pitched=1；unknown/drums=0（用户确认；仅缺省，可被显式 instruments/staves 覆盖） |
| `default_staff_kinds`（`common/row_spec.hpp`） | 仅 staves 未列时：guitar/bass=`staff+tab`；piano/keys=`staff+staff`；其它 pitched=`staff`；unknown/drums 空 |
| `default_program` | 原有 GM program 保持不变；新增如 violin 40、viola 41、cello 42、double_bass 43、harp 46、flute 73、piccolo 72、oboe 68、english_horn 69、clarinet/bass_clarinet 71、bassoon/contrabassoon 70、french_horn 60、tuba 58、bass_trombone 57、organ 19、harpsichord 6、electric_piano 4 |

`sax`/`other` 仍无隐式 transpose（必须显式给量）；`drums`/`unknown` 无音高、无 program。
真实 identity 字符串只按规范名，不因新表改变；旧测试的旧表 roundtrip 保持。

## 2. 缺省/目标接线（本轮最小闭环）

- **显式两级“乐器→谱”写入口（用户确认结构）**：
  - `common::InstrumentPlan/InstrumentEntry/StaffEntry`：顶层乐器条目从上到下；条目内 `staves`
    从上到下；`staves` 为空/未列才用 `default_staff_kinds`，列了就严格按列表（数量/顺序/kind）；
    同乐器不同演奏声部/轨用相同 instrument、不同 id 的多个条目；同一条目多 staff = 一轨多谱；
  - CLI `--instruments '[id=]instrument[:kind,kind...][*]'` 用 `;` 分隔条目（例：
    `keys;k=keys:staff,staff;p1=piano:staff,staff;bass=bass:staff,tab`），与 `--rows` 二选一；
    `*` 标该条目目标（第一个 staff）；`~drums` 保留为 drop 行（不写成轨）；省略 kind 才用缺省；
  - JSON/RowPlan 同样接受 `{"instruments":[{"id","instrument","staves":["staff","tab"],"target","transpose_semitones","drop"}]}`
    （与旧 `patterns` 二选一），归一化为同一 RowPlan；`--rows` 保留低层入口；
  - 归一化在 `common::row_plan_from_instruments`：每行带显式 @track；逐条校验（非 guitar/bass
    列 tab 报错、不得自动补默认、至少一个 staff、一个 target、id 唯一；3 staff 可进入结构层）；
  - 无 TAB 目标选择：优先唯一 bass；无 bass 时唯一 guitar；再无 fretted 才唯一其它 pitched
    staff；显式 `*` 可指定任意可赋值 pitched；TAB 目标仍 guitar/bass/省略。
  - 缺省明确为缺省：显式 `bass:staff` 不补 TAB；显式 `guitar:staff` 不补 TAB；`piano` 条目缺省
    2 staff 同一轨；`vocal` 等 1 staff；`organ:staff,staff,staff` 作为结构可接受。
- `fill_header`（`src/assemble/layout/assemble.cpp`）：
  - **先取目标乐器**（来自 skeleton 目标行的 `target`/`instrument`；旧单行缺失默认 bass）；
  - 非 TAB 乐器：不使用弦数/调弦/品数（显式 tuning 报错，recognition string_count 忽略）；
    `string_count=0`、`tuning` 空、`clef_transpose=0`；
  - bass/guitar：无 TAB 弦数提示时按乐器缺省弦数（bass 4、guitar 6）并记 warning；
    调弦未提供时按 `default_tuning(instrument, string_count)` 取，bass 旧 warning 文本保持；
  - 非 fretted 乐器不再进入“必须 4..7 弦 / 必须标准贝斯调弦”的检查。
- `build_canonical_tracks`（`src/assemble/layout/tracks/model.cpp`）：
  - 目标轨头不再写死 `Bass/kBass/33/-12`；instrument/name/transpose/program 来自目标行与
    乐器表；目标 TAB 只有在 `instrument_has_tab` 时才有 string_count/tuning/clef_transpose；
    非 TAB 目标 header `string_count=0`、`tuning` 空、`clef_transpose=0`；
  - `resolve_target_meta` 的目标 transpose 先取显式 row 值，否则按目标乐器默认表（旧的
    bass 仍 -12；新乐器按表）。
- 目标选择（`src/skeleton/api/targets.cpp`）：
  - 有 TAB：目标必须为 TAB 上方最近 staff，且乐器是 guitar/bass/省略（默认 bass）；
    clef 只要求已知（TAB 目标 bass/guitar 均可），单 staff + clef unknown 仍 legacy warning；
  - 无 TAB：`*` 显式目标可为任意可赋值的 pitched 乐器（含 violin/vocal 等）；
    无显式目标时优先唯一 fretted/bass 候选，否则**唯一 pitched staff**可选；
    多 staff 非 fretted 无 `*` 仍 `target_unknown`（需显式）；多 bass/guitar 候选仍歧义；
  - 原有 `target_not_bass` 仅用于：TAB 上方非 fretted 乐器、或 explicit target 非 pitched/
    不可赋值。
- 目标轨 `name`：bass 仍 `"Bass"`，其它用 track id（如 `"violin"`）。
- 测试：
  - `recognition serialize_test`：新增新乐器 roundtrip、别名、transpose、TAB-only、
    default string/tuning、default staves/program 断言；
  - `skeleton multi_staff_target_test`：无 TAB 的 vocal 单行/显式 `*`、单行 violin、
    单行 guitar 可选目标；TAB 上方 violin 仍 `target_not_bass`；
  - `cli paths_test`：`staff:violin`、`staff:flute,staff:french_horn,staff:keys` 合法；
  - 原 `assemble_test` 的 bass 调弦 warning 文本保持。

## 3. 验证状态

- 最终全量复跑（本报告增量 + CP5-B 同工作树，15:34 构建）：ctest **15/15**（8 个 C++
  套件 + health 7/7）；recognition 30 cases/533 assertions、cli 39/819、writers 31/421、
  skeleton 50/764、measure 97/12084；pytest 104 passed。
  GP5 新增 3-staff E_WRITE 回归：若调用者要求 GP5 产物且同一轨 ≥3 staff，报错不落盘。
- **non-fretted 目标端到端探测（已通过）**：
  `build/ninja/src/cli/aiaomr.exe run --input assessment/P/bass/gallery_without_tab/images/page_001.png
  --out build/tmp/cp6_violin5 --rows "staff:violin" --class P --until write --write-tracks violin`
  → exit 0；写出 `page_001.gp5` 3683 B、22 小节、0 incomplete beats；PyGuitarPro 读回：
  1 轨名 `violin`、channel instrument 40（GM Violin）、`clefTranspose=0/0`、非 TAB。
  另用新入口复测：`--instruments "violin" --class P --until write --write-tracks violin`
  → exit 0、`page_001.gp5` 3647 B、22 measures。
  修复点：`rhythm.cpp` 的 TAB 列只对 `tuning` 非空的 TAB 目标启用（staff-only 不得消费
  TAB 数字列）；`tracks/model.cpp` 的 target note canonical 补全在非 TAB 目标保留
  `written_pitch` 且不把 target instrument 强制改为 bass；`validate.cpp` 的 target 只要求
  pitched，不再要求 bass。仍 lossy=true（tempo 默认 120、staff 音高 warning），这是
  gallery 原 truth/lossy 口径，不是本次新增。
- T25 真实 multi-track（Hello `--write-tracks keys,bass`）目标仍是 bass；本次未改变
  bass target 的 header/tuning 字节路径（bass program 33/transpose -12/name 保持）。
- 未在本轮重跑 p12/truth 全链；作为后续回归。
- 用新入口跑 Hello page-01：`--instruments "vocal;trumpet;alto_sax;trombone;keys;piano;guitar:staff;bass:staff;~drums" --write-tracks keys,bass`
  → exit 0、8 measures、1915 B（keys 缺省 2 staff 同一轨；guitar/bass 显式只 staff；~drums drop）。

## 4. 仍未做的边界（诚实记录）

1. **GP5 的 staff 上限（用户确认）**：两级结构可显式列 1..N 个 staff（入口接受 3+，如
   `organ:staff,staff,staff`）；但**若调用者要求产物是 GP5 且某乐器 ≥3 个 staff，写出必须报错**
   （T25 `validate_track` 已对 >2 staff / TAB 多谱表 / 非 treble+bass 双谱表 E_WRITE）；
   不拆轨。当前 GP5 仅支持非 TAB 单谱表或 T25 的 treble+bass 双谱表轨。MusicXML writer
   （一个 part 多 staves）尚未实现，未来可直接消费该两级结构；本轮不宣称 MusicXML 可写。
2. **clef 扩充**：当前 `skeleton::Clef` 仅 unknown/bass/treble；viola 的 alto clef、
   cello/bassoon/trombone 的 tenor clef 尚未有枚举/读取/默认值，因此这些乐器的默认
   谱号/缺省 staves 只是“缺省建议”，不能声称全链可读；需要下一笔加入。
3. **目标选择默认的 non-fretted 端到端**：单页 `gallery_without_tab`+`staff:violin` 已跑通
   `--until write`（见 §3）；但真实弦乐/多 staff（piano/keys 多谱表、viola alto clef、
   cello tenor clef 等）尚未做整页验证，3 页 gallery/truth 也未全量重跑；T25 >2 staff 限制
   仍在。
4. **`--clef-transpose`/`--fret-count`/`--title` 等仍为 CLI 全局默认**：本轮只把
   assemble 目标的 header 按乐器/是否 TAB 分支；非目标 `TrackHeader` 仍用 24/0；
   CLI 缺省解析尚未统一到一个乐器默认表（后续统一）。
5. `drums`/`sax`/`other` 仍保留旧拒绝语义；`other` 不在新增常见列表内，但作为显式
   transpose 的兜底保留。

本轮是“乐器表 + 缺省与 TAB-only 语义”的第一笔；基线合并（19918047）保持独立可回滚。
