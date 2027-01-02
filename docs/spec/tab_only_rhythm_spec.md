# TAB-only 节奏读取规范（tab-only rhythm spec）

> 状态：草案，待实现（2027-01-03）。范围：guitar/bass 的目标轨**只有 TAB（无 staff 行）**的单元与产品路径。
> 关联：[实施计划](../plan/20270103_tab_only_rhythm_plan.md)、[现状分析报告](../reports/20270103_tab_only_guitar_units_and_duration_analysis.md)、[AGENTS.md](../../AGENTS.md)。

## 0. 规则（normative，冲突时以本节为准）

- **R0（TAB-only 默认有节奏层）**：对 guitar/bass，若目标轨**只有 TAB、没有 staff 行**，就**默认 TAB 有节奏层**，从 TAB 自身的符干/符梁/符尾/附点/连线/休止读出时值。不做“先检测有没有节奏层再决定读不读”的运行时分类；不得因读不到节奏就回退成“只有品位 TAB”或默认四分。
- **R1（否则不考虑节奏）**：目标轨不是 TAB-only（存在 staff）时，**不考虑 TAB 节奏**，保持现有 staff 节奏路径。staff+TAB 中的 TAB 仍只是音高/弦位来源；纯 staff 单元不变。
- **R2（两类 TAB 的代码边界）**：TAB-only 节奏层与“只有品位的 TAB”（staff+TAB）共用数字/列/几何，但节奏层是独立代码；`TabColumn`/`TabNote` 不加节奏字段，staff+TAB 路径不依赖节奏模块（§4）。
- **R3（拍号）**：TAB-only 从 TAB 头/行首读拍号（初始拍号；换拍按 §3.2），不默认 4/4；`bar_ticks` 由拍号定。staff+TAB 从 staff 读，不变。
- **R4（调号）**：TAB-only 不读调号；装配层用目标音高推断合理调号。**任何有 TAB 的目标**（TAB-only 或 staff+TAB）都以推断调号为准；若 skeleton/staff 读到的调号缺失或与推断不一致，用推断值覆盖/填入；纯 TAB 只靠推理。staff-only 保持原调号读取。详见 §6。
- **R5（谱号）**：TAB-only 不读谱号；装配层按乐器给默认（bass→bass clef，guitar→treble clef）；skeleton 的 clef 门对 TAB-only 不作硬门。staff+TAB/staff-only 的谱号读取不变。
- **R6（不猜）**：时值/休止/连音读不出、或每小节 tick 对不上时，返回显式 lossy/abstain；**不能**用 `column_no_head` 默认四分补差，也不能静默丢事件。

## 1. 范围与非目标

**做**：
- guitar/bass、目标轨 TAB-only 的节奏读取：符干/符梁/符尾/附点/连音/休止（含多小节休止）→ `TabRhythmEvent`，以及每小节 tick 校验。
- 目标为 TAB-only 时的拍号读取（TAB 头/行首）；tab-only 的目标/行计划/骨架目标贯通（依赖计划 P0）。
- 装配层调号推断与覆盖（对所有有 TAB 的目标）；TAB-only 默认谱号。
- 评估用 truth 对照与证据/dump（仅 TAB-only 路径；旧输出不变）。

**不做**：
- staff 节奏算法/阈值、staff 符头/休止检测、staff+TAB 的节奏来源（不变）。
- 只有品位的 TAB 的时值读取；TAB-only 若实际上没有节奏层，按 R0 是读取失败（lossy/abstain），不另设 pitch-only 回退。
- tuplet（三连音/连音组）检测；数据中无 tuplet，遇到时显式 unsupported（§9）。
- capo 读取/建模、拍号推断、调号从 TAB 识别、和声分析。
- 音高正确性（照旧由调弦+品位；m24 truth 修订是数据修正，不是本规范）。

## 2. 两类 TAB 与代码边界

| 类别 | 例子 | 节奏来源 | 是否走本规范 |
|---|---|---|---|
| TAB-only（带节奏层） | `P/bass/tu_ran_hao_xiang_ni`、`V/guitar/haruhikage_tab`、`V/guitar/tenshi_ni_fureta_yo_tab` | TAB 自身节奏层 | **是** |
| staff+TAB（TAB 只有品位） | `V/bass/haruhikage`、`P/bass/doukoukai` 等 | staff | **否**（R1） |
| staff-only | `P/piano/*`、`P/clarinet/*` 等 | staff | 否 |

判定只由**目标行结构**（目标轨是否有 staff 行）决定，不靠“图里有没有符干”的运行时分类；代码共享/独立边界：

- **共享**：`measure/tab/` 的 TAB 线几何、数字块/`TabColumn`/`TabNote`、`x_ratio`、括号 tie、slide/mute、连通域/模板/印刷数字等；`assemble` 的 `RhythmEvent`/`Beat` 基础设施和 tick 校验；`common` 的通用几何。
- **独立**：新增 `measure/tab_rhythm/`（或同层独立模块）：stem/beam/flag/dot/tie arc/rest/multi-rest 检测、时值映射、短符干=二分/无符干=延续的风格能力、tie-in 无数字处理、tick 校验。只能由 TAB-only 目标进入；staff+TAB 路径不编译/不调用其语义。
- **共享核心不感知节奏**：`TabColumn`/`TabNote`/`scan_tab_digits` 语义不变；`TabNote.tied` 仍只表示括号 tie。无数字 tie-in、弧线、符干/梁/尾/附点/休止由节奏模块另产事件。
- **装配层另加**：节奏源选择（§7）与调号推断（§6）都是独立关注点；调号推断**不是**节奏模块的一部分，且对所有有 TAB 的目标生效。

## 3. 时间基准与输入契约

### 3.1 tick / duration
- `TICKS_PER_BEAT = 480`（quarter）。4/4 = 1920 ticks；6/8 = 1440 ticks（6×八分）。unit 以 skeleton/measure 语义为准。
- 基值：32 分=60、16 分=120、八分=240、四分=480、二分=960、全音符=1920。附点 ×1.5（4d=720、8d=360、2d=1440）；双附点 ×1.75（当前语料没有；通用表可留，未验证）。
- 每小节合计 `sum(event.duration_ticks) == bar_ticks`；多小节休止格按 `count × bar_ticks` 展开。tie-in 是独立事件（占时间），但不新起音（§5.5）。

### 3.2 拍号（R3）
- TAB-only 初始拍号从 TAB 头/左端读出（本批：P《突然好想你》4/4；`haruhikage_tab` 6/8；`tenshi_ni_fureta_yo_tab` 4/4）。**不得默认 4/4**；读不到 → `tab_rhythm_time_signature_missing` lossy/abstain，不进入时值判定。
- 当前语料无换拍。以后若 TAB 头/系统头印换拍，按同一拍号读取器扩展；未实现前遇换拍 → `tab_rhythm_time_signature_change_unsupported` lossy。
- staff+TAB 的拍号仍来自 staff（不变）。

### 3.3 输入/输出数据模型（建议；不改变既有结构语义）
- `MeasureInput` 已有 `tab_image`/`tab_lines`/`deg`/`rows`/`time_beats`/`time_beat_type`/`multi_rest_count`。TAB-only 目标行 `kind=tab` 且目标轨无 staff 行；`time_*` 来自 skeleton（§3.2）。
- 新增节奏读取结果（仅 TAB-only 目标；staff+TAB 为 `nullopt`/不输出）：

```cpp
enum class TabRhythmEventKind { kNote, kRest, kMultiRest };
struct TabRhythmNote {
    int string{0};  // 1..strings；1=最低音弦（TAB）
    int fret{0};
    bool tie_in{false};   // 本事件是上一音的延续（不新起音）
    bool tie_out{false};  // 延续到下一事件
};
struct TabRhythmEvent {
    float x_ratio{0.0f};
    TabRhythmEventKind kind{TabRhythmEventKind::kNote};
    int duration_ticks{0};   // 本事件时值（含附点；尚未做 tie 合并）
    int base_ticks{0};       // 基值（如 480/240）
    int dot_count{0};
    std::vector<TabRhythmNote> notes; // 和弦/单音；rest/multi-rest 为空
    int multi_rest_count{0}; // kMultiRest 的计数；duration=count*bar_ticks
    double confidence{0.0};
};
struct TabRhythmReading {
    std::vector<TabRhythmEvent> events;
    int total_ticks{0};
    std::vector<common::Warning> warnings;
    std::optional<Abstain> abstain;
};
```

- 建议挂在 `MeasureData` 的独立侧车（如 `std::optional<TabRhythmReading> tab_rhythm`），由 TAB-only 路径填充；**不写入 `TabColumn`/`TabNote`**，不改既有 JSON/dump 字段的字节（仅 TAB-only 增加 `tab_rhythm` 输出）。
- 音符事件与共享 `TabColumn` 按 x/onset 对齐；共享列仍只负责弦/品；tie-in 无数字时从 tie-out 继承 `(string,fret)`；事件带 tie 标记，由装配层合并。

## 4. 符号读取规范

所有几何判定用 **TAB 弦距/`deg`/相对长度**（禁绝对 px 判定）；新阈值须按 [threshold_policy](../architecture/threshold_policy.md) 给 derivation/owner/selection_method，并进 calibration registry。下表“px”仅为当前语料实测说明。

### 4.1 符干（stem）
- **按列**：同一 x 的和弦共一根干；节奏是列属性，tie 逐音。TAB 样本全部向下垂在 TAB 下方；实现不得假定方向（允许向上）。
- **长干无梁无尾 = 四分**（长干 ≈ 2.4–2.5×弦距）。
- **截断/短干 = 二分**（短干 ≈ 1.0×弦距，约长干 0.4×；顶端更低、底端与长干对齐）。这是本渲染风格的能力：只有《突然好想你》观察到；truth 17 个二分全部对应短干；48 个单小节格均一致（有二分的小节短干数=二分个数，无二分的小节无短干）；两个吉他单元没有二分。若某风格没有短干，不应强制产生二分。
- **无干**：m69 的全音符 `(12)` 是 tie 延续，无干；休止/多小节休止有自己的字形/粗条。无干且无 tie 的音**不默认全音符** → `tab_rhythm_stem_missing` lossy/待确认。
- 短干不能是符尾/休止/梁端的短竖碎片：先定列干，再判干型；flag/rest 产生的短 run 不参与“二分”判定。

### 4.2 符梁（beam）
- 层数 1/2/3 → 八分/十六分/三十二分；本单元 1/2 层。梁本身不额外加时值；组边可有 partial beam/stub（不是符尾/不是音）。
- 斜梁：不能只按行水平 run 判（m20 单梁按行只测到 36px，实际跨 6 根干）；用梁四边形/斜率/连通域与干端连通分组。
- **休止可在梁组内**：m38 的十六分休止在双梁组内，梁跨越其上；休止无干不能把梁组截断；“休止时值（字形）+ 梁层”应一致，否则 lossy。
- 附点音符可在梁组内：m37 附点八分的附点在梁端下方；dot 搜索不能只在数字旁。
- 6/8 的三八分一组、4/4 的四八分/十六分组只是显示分组；**不做 tuplet**；不得把组当三连音。

### 4.3 符尾（flag）
- 无梁干的弯钩：1/2/3 尾 → 八分/十六分/三十二分；本单元单尾为主（m21/m22/m26/m28 等），m24/m36 为“尾+附点”的附点八分；十六分基本在双梁组内，通用支持双尾。
- 符尾位于干下端一侧，会形成短竖 run（实测 21px 级碎片）；不能当短干/第二根干；先找干、再找梁/尾；梁组内的短梁头不是符尾。
- 与 `sl.`、`/`、`\`、tie 弧区分：符尾在干端（下）；tie/slide 弧在上方/数字间；slide 是新起音。

### 4.4 附点（dot）
- 位置在节奏层：干端右侧（附点四分 m21/m22）、尾/干端（附点八分 m24/m36）、梁端/梁下（m37）、休止块右侧（m60 附点二分休止）。**TAB 的附点不在数字旁**（数字旁的点是简谱，已抹）；m37 是反例。
- 单附点 ×1.5；双附点 ×1.75 未出现（通用可留）。一个 dot 只归属最近的干/休止；rest dot 不归属 stem；不与 `sl.`、`>`、泛音 `<>`、滑音线混。

### 4.5 连音（tie / slur）
- **tie** = 同弦同品、同音高延续；**不新起音**，合并时值；事件仍占时间。本单元 6 个 tie-in：m24（16 分→8 分）、m38（16 分→16 分）、m45（16 分→16 分）、m46（16 分→16 分）、m53（8 分→8 分）、m68 half→m69 whole。**两边时值可不同**；tie-in 的节奏值按它自己的干/梁/尾（或 m69 的小节剩余 1920）读，再合并。跨小节传状态；继承 tie-out 的 `(string,fret)`；note 评分中不算新音。
- **表示**：同小节 tie-in 为**无数字的干**（m38 已确认；m24/m45/m46/m53 目测同型，实现前逐格钉死）；m69 为 `(12)` 无干（跨小节）；`(n)` 括号为 tie-in（吉他单元也有）。无数字 tie-in 是新情况，**不能**在 `scan_tab_digits` 里硬凑；由节奏模块以“列干 + 弧 + tie 链”表达。
- **弧 ≠ tie**：不同品、`sl.`、`/` `\`、H/P 为**新起音**（truth 30 个 slide）。m37 的 `sl.` 10→12、m38 的 `sl.` 7→9 是新音；m24 同时有 slide（图 5→7）与 tie（7→延续干），要拆开；m38 是 slide + 十六分休止 + tie。
- 若“连音”包含三连音：本规范不覆盖（数据无）；三连音需 numeral+组检测，另立规则。

### 4.6 休止（rest）与多小节休止
- 休止字形在 **TAB 线内**：m60 附点二分休止（块+点）+ 八分休止；m24、36、38、45×2、46×2、55 共 8 个十六分休止；m38 的在双梁组内。
- 休止是**时间事件**（`kRest`/`kMultiRest`），不是 `TabColumn`；无音高/无 attack，不进 note F1，但必须参与小节 tick 合计；时值由休止字形（+附点）定；梁组内与梁层交叉验证。不要用“空列/没有数字”当休止。
- **整小节/多小节休止**：粗横条 + 印刷计数（4/8/7/2/6）→ `count × bar_ticks`；本单元 27 个整小节（1–19、58–59、70–75）压成 5 个多小节格（1–4、5–12、13–19、58–59、70–75；1–19 拆为 4/8/7）。expected 的多小节格无 beats，运行时必须生成 rest；m58 修订后 m58/m59 都是整小节休止。单小节全休止也走 `kRest`（全休止字形/整小节）；无字形证据不得当休止。
- 休止字形与数字 `7`、符尾形近，需模板/几何分类；`X` 闷音是音不是休止；多小节计数用印刷数字（共享 glyph 识别，但位置/大小不同）。

## 5. 小节校验与失败语义
- 校验：每小节 `sum(duration)`（含 rest；tie-in 只计一次时间）== `bar_ticks`；多小节 `count × bar_ticks`；tie 链闭合（有 tie_out 必有 tie_in，且同弦同品）；tie-in 无数字时继承前一音；每个 note/rest 事件必须有节奏证据。
- 不通过 → 显式原因码 + lossy/abstain，不默认补差、不静默丢事件；原因码建议：`tab_rhythm_unreadable`、`tab_rhythm_stem_missing`、`tab_rhythm_tie_unresolved`、`tab_rhythm_rest_unreadable`、`tab_rhythm_multi_rest_mismatch`、`tab_rhythm_duration_sum_mismatch`、`tab_rhythm_time_signature_missing`、`tab_rhythm_unsupported_tuplet`（实现时定稿）。
- `column_no_head` 默认四分只保留给旧的、非 TAB-only 节奏的装配回退路径（legacy/staff 或 staff+TAB）；TAB-only 节奏路径不得使用。
- 旧 staff+TAB/纯 staff 路径的 JSON/dump/错误语义逐字节保持（除新增只在 TAB-only 出现的字段）。

## 6. 调号推断与覆盖（装配层，R4）

- **触发**：目标轨含 TAB（TAB-only 或 staff+TAB）。staff-only：跳过推断，保持 skeleton/staff 的 key。
- **输入**：目标轨的音高（当前为 `tuning + fret` 的 written pitch；capo 尚未在产品建模，`writers` 固定 `CapoFret 0`；若后续接入 capo，必须与本规范同一“写谱 pitch”口径）。按**时值**计 pitch class 直方图（未定音高不计）。
- **候选与打分**：`fifths ∈ [-7, 7]`，大调音阶 pitch class 集；`cost(fifths) = Σ duration_ticks(不在该音阶的 pitch class)`；取 `cost` 最小。平手：① `|fifths|` 小者（变音记号少）；② `fifths ≥ 0`（升号侧）优先；③ 仍平手取 `fifths` 小者。只定调号（`fifths`）；`major` 先写 `true`（关系小调共享调号）。
- **应用**：TAB-only → 写推断值（忽略 skeleton 的无/旧 key）；staff+TAB → 若 skeleton key 缺失或与推断不同，用推断覆盖；否则保留（等价）。全部记录推断与覆盖证据。
- **sanity**：`P/bass/tu_ran_hao_xiang_ni` 用 truth 音高（282 音）算：D 大调（+2）调外 5,640/89,280 ticks = 6.3%，G 大调（+1）7.5%；选 D 大调，与 truth 和原简谱 `1=D` 一致。
- **不变**：`key_changes` 当前语料没有；TAB-only 不产生 key_changes；staff+TAB 保留 skeleton 读到的 key_changes（初始 key 被覆盖时不改后续变化；遇到有 key_changes 的 TAB 单元再评估）。无音高证据（全休止）→ 不推断；TAB-only 记 `key_inferred_no_evidence`（不伪造；输出可用 0 但必须带原因）。
- **评估门**：有 TAB 的目标，skeleton 的 `key_ok` 只记录（不作硬门；否则无调号 TAB 必然撞）；装配层推断/覆盖是输出侧事实。staff-only 的 key 门不变。
- **clef**：TAB-only 不读谱号；装配层按乐器默认（bass→bass clef；guitar→treble clef），skeleton clef 门对 TAB-only 只记录；staff+TAB 的 clef 读取/门不变。

## 7. 节奏源选择（装配层）

- 目标轨 staff 行存在 → **只用 staff 节奏**（现有 `build_cell_rhythm`/staff symbols）；TAB 节奏不参与（R1）。
- 目标轨 TAB-only → 用 `TabRhythmReading` 生成 RhythmEvent/Beat；按事件 tie_in/tie_out 合并；rest 生成休止 beat；`kMultiRest` 展开 count 小节；使用该格拍号；**不回退 staff**。
- `TabRhythmReading` 缺失/abstain/lossy → 显式失败/降级（不得默认四分）；行为与原因写 dump/review。
- 共享 assemble 管线（RhythmEvent/Beat/小节校验）尽量复用；不复制一套装配器；不改变 staff 路径行为。

## 8. 评估与预期（当前语料）

- 本规范首先服务于 `P/bass/tu_ran_hao_xiang_ni`（ready；truth 75 小节/282 音；17 个二分、1 个全音符（m69 tie-in）、6 个 tie-in、30 slide、37 rest beats、5 个多小节格；最终 truth sha256 `c71c0666…`，expected/measure v3）。
- 参考成功判据（实现阶段）：
  - 拍号 4/4；调号推断 D 大调；每小节 tick 合计=1920；
  - 读出的二分=17、全音符=1（tie-in）、tie-in=6、多小节 4/8/7/2/6、休止事件（含 8 个十六分、m60 附点二分+八分）与 truth 一致；
  - 53 个显示格的 note/rest/tie/duration 与 expected/measure.json 对账（先 record-only，稳定后硬门）；
  - `V/guitar/haruhikage_tab`（6/8）与 `V/guitar/tenshi_ni_fureta_yo_tab`（4/4）dev smoke pass + 人工抽检（无 truth；无二分）；
  - staff+TAB 的 `V/bass/*` 等**节奏/旧读取路径**不变，但其调号输出按 R4 推断/覆盖（本地 40 单元 = ready 20 / dev-only 20 回归；旧 37 单元基线保持；见计划）。
- 新评估指标/门（若加）须先在报告/计划列 expected/actual 口径与来源；不得拿 truth 当输入。

## 9. 未决/限制
- 只有品位 TAB-only（无节奏层）不在本规范支持范围；按 R0，读不到节奏 → lossy/abstain，不做 pitch-only 回退。
- 三连音/tuplet 不支持；遇 tuplet numeral → explicit unsupported。
- `key_changes`、换拍、capo 建模、谱号变化未覆盖；`major` 仅 default true；调号推断只按大调音阶+最少调外时值，未做 key-profile/主音分析（可后续增强）。
- 吉他单元的和弦/tie 逐音语义、无 truth 的 V 单元、以及 m24/m58 truth 修订之外的 pitch 核对，留待实现/评估时验证。
