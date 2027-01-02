# TAB-only 吉他单元（春日影 / 相遇天使）与「TAB 读时值」可行性分析（2027-01-03）

类别：**C（评估单元新增 + 分析报告；未改产品代码/阈值）**。规则「guitar/bass 只有 TAB 时默认 TAB 可读出时值」尚未实现，本报告给出当前缺口、可行性判断与实现方案。

## 1. 新增单元

- `assessment/V/guitar/haruhikage_tab`：春日影 (MyGO!!!!!) — 吉他 TAB（三弦吉他 改编）。11 张视频截图（3 页滚动、含重叠），6/8、♩=97、Standard tuning、Capo fret 4；m1–102。`instruments=guitar:tab*`、`instrument=guitar`、`strings=6`、`stitch_domain=video_row`、`truth=null`（dev-only smoke）。
- `assessment/V/guitar/tenshi_ni_fureta_yo_tab`：相遇天使 (Tenshi ni Fureta Yo!) — 吉他 TAB（三弦吉他 改编）。13 张视频截图，覆盖 4 页中的 1/4–3/4（m1–78；**第 4 页未提供**），4/4、♩=100、Standard tuning、Capo fret 3。其余配置同上。
- 两个单元都是 **TAB-only**：无 staff 行，只有 6 线 TAB；本地 `check_units --strict` 通过（dev-only=20、ready=19）。
- 按 `.gitignore`（`assessment/V/`，0f75a185 起 V 类视频语料只存本地、不入库），这两个单元**不提交**；本次只提交本报告。
- 当前直接运行仍是 `E_BAD_ARGUMENTS`：`--instruments 'guitar:tab*'` → `instruments[0]: staves need at least one staff score; TAB-only instrument output is not supported`；`--rows 'tab:guitar*'` → `target '*' must be on a kept staff row`。这两个单元在规则实现前会记 dev-only smoke 失败（下次 sweep 会把它们算进 fail，dev_smoke 不再是 18/18），见 §3。

## 2. 规则（待实现）

> 如果吉他或者贝斯只有 TAB（没有 staff 行），则默认 TAB 可以作为节奏/时值来源：由 TAB 的符干、符梁、符尾、附点、连音线（tie）、休止符等读出时值；TAB-only 的 guitar/bass 允许把 target 放在 TAB 行。

落地含义：
1. 行计划/目标：`guitar:tab*`（或 bass:tab*）合法；target 行可以是 TAB；无 clef/key（TAB 本身不提供），pitch 由 tuning+capo+fret 决定（音高不在本报告范围）。
2. 节奏来源：目标轨**没有 staff 符号**时，`measure` 产出 TAB 列的节奏信息，`assemble` 用它生成 RhythmEvent/Beat；有 staff 时保持现状（staff 符号为主，TAB 列只对齐音高）。
3. 读不出来时显式 lossy/abstain（如缺符干/符梁证据、时值合计与拍号不符），不静默按四分音符猜。

## 3. 当前缺口（实测 + 代码位置）

### 3.1 行计划 / 目标选择

- `include/aiaomr/common/row_spec.hpp`：`validate_row_plan` 要求 target 必须在 kept **staff** 行（~L294–301）；`row_plan_from_instruments` 对 `!has_staff` 直接报 `TAB-only instrument output is not supported`（~L395–397）。
- `src/skeleton/api/targets.cpp`：`assign_system_tracks` 也要求 target 在 staff（~L63–66）；`tab_count==1` 时要求 TAB 上方有 kept staff 并取它当 target（~L92–110）；无 staff 时 `target_unknown: no kept staff rows`（~L131）。
- `src/measure/internal/row_frame.hpp::target_staff_row_index` / `validate_target_rows`：只把可读 **staff** 行当目标；TAB-only 无 staff 会报 `no readable staff row`。

### 3.2 purify（V 视频行模式）

实测（无 row plan，`--until purify --dump`）：
- `ordered_sequence`（春日影）：输出 1 页；6 线 TAB 块被当成 `kind=staff, lines=6` 的 staff 行，多个 TAB 行被塞进同一 system（11/5/1/6…行）。
- `video_row`：春日影输出 3 页，但每页 1 个 system、把 14 个左右 6 线 TAB 块都堆在该 system 的 `staff` 行里；相遇天使输出 3 页（第 4 页输入缺失），同样 1 system/page、14 行 `staff`。
- 原因：`video_row` 的 `declared_staff_rows = declared_staff_lines/5`、`band_is_complete_row` 要求 `staff_lines>=5 && tab_lines>=3`（或纯 staff 页）——TAB-only 带 `staff_lines=0` 不满足，且 6 线 TAB 块在 V 两槽路径被记成 staff。`row_model.hpp` 的 `kRowCompleteStaffLines=5`、`kRowMinTabLines=3` 没有 TAB-only 完整行分支；`system_rows.cpp` 的 `pure_staff_page = declared_tab_strings == 0` 也没有「只有 TAB」的分支。
- 现有 `SystemBandBlock`（TAB-only 带只有 1 个 kTab 块）支持的是 **layout/P 路径**；V 的 `ordered_sequence`（冻结）与 `video_row` 只支持 staff+TAB 或纯 staff。两个新单元按行模式视频用 `video_row`，TAB-only 支持需要加在 `video_row`。

### 3.3 skeleton header / 谱号

- 系统 header 探测按 staff 行（`detect_system_header` 的 `staff_rows` 来自 `RowKind::kStaff`；无 staff 时 fallback 把整条 `staff_lines` 当一行）→ TAB-only 无 clef/key 可读；而 **拍号**（6/8 或 4/4）印在 TAB 行左端，需要单独在 TAB-only header 上读（或由单元/映射提供），否则 assemble 的 6/8 小节 tick 校验会按默认 4/4 走错。

### 3.4 measure：TAB 只有列/品位，没有时值

- `src/measure/tab/tab_digits.*`：已能读 6 线 TAB 的数字块 → `TabColumn{x_ratio, notes[]}`（同 x 的和弦/单音、`tied` 括号 tie、`mute` X、slide）。`read_measure` 只输出 `TabColumn`/`TabNote`，**不产 Beat/时值**（module_contracts 亦如此写明）。
- 现有 `TabColumn` 没有符干/符梁/符尾/附点/休止字段；`src/measure/tab` 目录下没有 TAB 节奏符号检测模块。

### 3.5 assemble：节奏只来自 staff 符号

- `src/assemble/layout/rhythm.cpp::build_cell_rhythm`：`events` 由 `symbols`（staff 符号：notehead/stem/beam/flag/dot/rest）经 `collect_events` 生成；TAB 列只在 `tab_usable` 时参与 `align_events_to_columns` 的音高对齐。目标 TB（TAB-only）没有 staff symbols → `events` 空，而 `columns` 非空 → 全部列为 unmatched，最终按 `column_no_head` 以默认四分音符补写（且 tie/slur 只由 staff 事件表达）。即：**当前不能从 TAB 得时值**。

## 4. 可行性判断

**结论：可行，属于中等工作量；难点主要不在符号本身，而在两条前置链路（TAB-only 的行/系统/目标贯通 + 拍号/小节边界），以及 tie/slur、附点/符尾的判定。**

### 4.1 两首谱面里实际出现的节奏符号（已核对截图）

- 符干：全部从 TAB 下方垂下（向下 stem），和弦（同一 x 多个品位）共用一根；个别单音有符尾（如 相遇天使 m1 的第二个音、m22 等）。
- 符梁：单梁（八分）/双梁（十六分）在 TAB 下方连接成组；6/8 的 3 个八分组、4/4 的四分组/十六分跑动都可见。
- 符尾：未成梁的八分/十六分单音（数量少，形态是符干末端的小钩）。
- 附点：数字/符干右侧的小圆点（如 相遇天使 m10、m22、m23、m29…；6/8 中的附点节奏）。
- tie/slur：括号数字 `(2)`/`(3)`/`(0)`（TAB 自己的 tie 记号，`scan_tab_digits` 已标 `tied`）；数字上方弧线（同弦同品为 tie、H/P 击勾弦为 slurs，需区分）；`<12>` 泛音、`X` 闷音、波浪箭头扫弦不影响时值。
- 休止：这两首基本是连续拨弦（未见明显独立休止符；X 是闷音音符）；通用实现仍要支持 TAB rest。
- tuplet：这两首未见连音数字（数字是品位/弦号；不要误把 3 当三连音）。
- 共同条件：干净数字排版、单声部（无多声部符干方向）、速度/拍号清楚（6/8、4/4）、无多小节休止。

### 4.1.1 与五线谱的版面/可读性对比（实测）

- 这两份 TAB-only 版面**明显比五线谱干净**，主要赢在音高定位与符号尺寸：无谱号/调号/临时升降号/加线，6 条等距线 + 大号数字（约 30 px，五线谱符头约 12 px）；弦/品是离散值，不存在符头压线/间/加线的歧义。
- 节奏符号本身与五线谱同源（符干/符梁/符尾/附点/连线），但**都画在 6 线 TAB 下方的空白区**（向下符干），不压谱线、不与符头重叠；tie 弧线也在数字上方空白处。相比钢琴五线谱（双谱表、和弦、密集符梁、休止、连音组、多声部），符号分割应更容易。
- 代价：TAB 没有符头的实心/空心冗余，也基本不出现独立休止符；二分/全音符如何表示需要先按实际数据确认（见 4.3 第 2 条）。"干净"主要降低的是音高/版面难度，不能直接推出时值检测更简单。
- 例外噪声：波浪箭头扫弦（m9/m15/m16/m19 等）、`X` 闷音、`H`/`P` 连线、泛音 `<12>`、括号 tie、上方弧线 tie；这些不是时值主体，但会与符干/符尾/连线检测争抢连通域。

### 4.2 可复用的现有模块

- 列位置与和弦分组：`scan_tab_digits` → `TabColumn`（x_ratio、notes、tied、mute、slide）已覆盖；`x_ratio` 可直接映射到 page x 作节奏符号的横轴锚点。
- 几何/连通域工具：`measure/staff/symbols/` 的 stems/beams/flags/dots/rests 检测逻辑（线距/粗细/连接/附点/休止模板）可作为 TAB 版实现的参考；但不能直接对 6 线 TAB 跑 staff 符头检测（TAB 的“符头”是数字，不是椭圆）。
- 节奏装配：`assemble/layout/rhythm.cpp` 的 event→beat、tie、dot、slur、小节 tick 校验、`column_no_head`/`duration_defaulted` lossy 机制可复用。

### 4.3 难点/未知项（按大小）

1. **TAB-only 贯通**（最大）：purify `video_row` 的完整行判定/分组、skeleton rows 只有 `tab`、target=tab、header 时间签名、measure `target_staff_row_index`；`ordered_sequence` 冻结不动。
2. **二分/全音符在 TAB 里怎么区分**：这两首里看到的是四分/八分/十六分/附点/连音（长音多靠 tie 延长或附点），没有看到独立二分/全音符的明确字形；若遇到，TAB 通常用无符尾符干表示二分（与四分同形）或靠小节 tick 和约束消歧——**需要先按两首实际数据确认，不能默认猜**。
3. **符尾与符梁**：单梁=八分、双梁=十六分；符尾是弯曲小钩，容易和符干/梁端/连音弧粘连；建议先检测符干端点与梁层数，符尾作为无梁符干的单独分类（可用模板/几何）。
4. **tie vs slur**：括号数字已是强 tie 证据（`TabNote.tied`）；上方弧线：同弦同品为 tie（延续不重击），H/P 为连音（各自仍是新的时值事件）；弧线检测可参考 staff 的 slur/tie 逻辑，但 TAB 的弧在数字上方、没有 staff 的椭圆锚点。
5. **拍号**：6/8（3 个八分为一拍组）与 4/4 的 bar_ticks 必须从 TAB-only header 读到；没有拍号时不能猜默认 4/4（会整小节 tick 校验失败）。
6. **休止符**：这两首没有，但产品规则需要；TAB 休止符在 TAB 下方（与 staff 休止同形），可复用 rest 符号检测（坐标/线数要换）。
7. **音高与 capo**：标准调弦+Capo fret 4/3；TAB 品位是相对 capo 的；发音 = tuning + fret + capo。属于音高/写出范围，不影响节奏检测，但 assemble 的 target pitch context 要设置。
8. **数据不足**：两首都无 truth/expected；相遇天使第 4 页缺；`schubert` 等已有 dev-only 项提示 TAB-only 单位没有期望值，只能先做 smoke + 人工抽检/截图核对。

## 5. 实现方案（建议顺序）

### P0：规则与目标（1–2 天，先做）
1. `row_spec`：guitar/bass 允许 `tab*`（target 在 TAB 行）；非 guitar/bass 仍拒；`validate_row_plan` 的 target 检查放行 `kind=tab` 且 instrument ∈ {guitar,bass}（或未知默认 bass）；补 `--rows`/`--instruments`/JSON 三入口测试。
2. `purify/video_row`：`band_is_complete_row` 增加 TAB-only 分支（1 个 kTab 块、4–6 弦且无 staff 块）；`extract_bands_structured` 的 declared staff rows 为 0 时按 TAB 行分组；V 两槽输出不要把 6 线 TAB 写进 staff 行，改为 `kind=tab`；row assembler/dedupe 的 `(staff_lines, tab_lines)` 兼容。
3. `skeleton`：rows 只有 tab；`assign_system_tracks` 允许 target=tab（无 staff 时不要求 clef，`clef=unknown` 即可写谱）；`detect_system_header` 对 TAB-only 行：不读 clef/key，读拍号（6/8）/header_right；`target_staff_row_index`/`validate_target_rows` 接受 target 为 TAB 行（measure 目标链本来就是读 TAB 列）。
4. `measure/assemble` 最小贯通：`read_measure` 对 TAB-only 正常产出 `TabColumn`；`assemble` 在 target 无 staff 符号时用 TAB 列建 beat（P1 之前可先以显式 lossy `column_no_head` 占位，保证不静默；但不作为最终）。

### P1：TAB 节奏符号检测（1–2 天）
- 新增 `measure/tab/rhythm`（或 `measure/tab/rhythm.cpp`）：输入 `MeasureInput.tab_image`、`tab_lines`、`TabColumn` 列表、`deg`；输出每列：`stem` 有无/方向、`beam_count`(0/1/2/3)、`flags`、`dots`(0/1/2)、`tied`（沿用 `TabNote.tied` + 弧线）、`rest` 候选。
- 步骤：
  a. 符干：在每列 x 附近（±0.25deg）找 TAB 最下弦到下方 ~2.5deg 的竖直墨 run；和弦多列同一符干→按 x 聚合；无符干（全/二分？）按数据确认。
  b. 符梁：符干下端 y 附近的水平粗条（单/双/三）；按连通域/垂直投影层数分类；与 stem x 坐标连接、分组（组内 stem 数=beam 组）。
  c. 符尾：无梁 stem 的末端附近短弯钩（小面积、向一侧）；模板/几何分类；无尾且无梁 → 四分。
  d. 附点：列右侧（~0.3–0.8deg）小圆点（直径 0.2–0.4deg、面积阈值），与 X 闷音/音位数字区分（在数字中线附近、独立小圆）；dots 1–2。
  e. tie/slur：先用户括号 `tied`；再看数字上方弧线（同弦同品→tie；不同品→slur/H/P 事件仍有时值）；tie 不产生新 attack，延长前一事件（跨小节要状态传递）。
  f. 休止：TAB 下方的 rest 字形（这两首无，通用补）；与符干/符梁区分（无 stem 连接、模板）。
  g. base duration：无梁无尾 stem→四分；1 梁/尾→八分；2→十六分；3→三十二分；dots ×1.5/1.75；再按 tie 合并；生成 column 的 `RhythmSpec{duration, dotted, tied, tuplet?}`。
  h. 校验：每小节 tick 合计 vs 拍号（6/8=6 八分；4/4=4 四分），不符 → lossy `duration_sum_mismatch`/`tab_rhythm_unreadable`，不默认猜。

### P2：assemble 接线（0.5–1 天）
- 在 `TabColumn`（或并列 `TabRhythm` 表）加节奏字段/结构；`build_cell_rhythm`：当目标轨无 staff 符号且存在 TAB 列时，直接从列生成 `RhythmEvent`（每个和弦列一个事件，duration/attack/tie），不再走 `collect_events`；`align_events_to_columns` 在事件与列同序时 1:1；tie/slur 状态沿用 `PreviousNotes`；rest 生成 Rest beat。
- 有 staff 的旧路径完全不动；`column_no_head` 只在真有列无事件时作为 lossy 回退（TAB-only 不应触发）。

### P3：验证（0.5–1 天）
- 合成单元测试：单梁/双梁/符尾/附点/和弦共干/括号 tie/上方 tie/slur/休止/6/8 与 4/4 小节 tick；错误时值走 lossy。
- 两个真实单元：先 dev smoke（exit 0、measure cells/columns/notes 计数、duration_sum_mismatch 应为 0 或可解释）；再人工抽检若干小节（m1, m5, m14, m22, m23, m36, m50, m64, m74 等含 tie/附点/符尾的格子）核对拍数与时值。
- 回归：8 套件、37 单元 sweep；新增单元加入 dev smoke 后期待 18/18→20/20（需先实现 P0/P1）；如果暂时不实现，应把这两个单元排除出 sweep 或明确接受 fail，避免基线计数悄悄变差。

## 6. 工作量/结论

- P0 贯通是前置且风险最大（purify/skeleton 的 TAB-only 行/系统/目标/拍号）；P1 节奏符号在干净排版下可行性高（stem/beam/flag/dot/rest 均为规则几何，和现有 staff 检测同源）；P2 接线小。
- 若只支持这两首（6/8、4/4、单声部、无 tuplet、无独立休止），P1 可较快；通用化需补休止、二分/全音符约定、多声部/符干上下、跨小节 tie、tuplet 与多小节休止。
- 当前尚未实现规则；两单元已加入本地评估集（dev-only，`assessment/V/` 不入库），`guitar:tab*` 会被行计划校验拒绝，下一次 sweep 会计入失败，这是有意暴露的缺口，不是回归。
## 7. 追加：突然好想你 bass P 单元（TAB-only + 真值）

2027-01-03 追加 `assessment/P/bass/tu_ran_hao_xiang_ni`：P、bass、4 弦、`instruments=bass:tab*`，truth 来自用户提供的 GP7；本单元**已 ready**（本地 `check_units --strict`：ready=20 / dev-only=20）。

### 7.1 去简谱 / 去水印

- 输入：用户提供的 3 页 JPEG（1620×2160；sha256 page1 `3c091341…`、page2 `2c655b37…`、page3 `58f6a577…`；板凳音乐「原版伴奏·贝斯谱」《突然好想你》）。原图每行 4 线 TAB 下方印有简谱，页眉有「板凳音乐」灰条、二维码与客服文案。
- 产物：`images/page_001..003.png`（sha256 `ff7db141…`、`9ecb57e7…`、`174d9c8a…`）。
- 抹除规则（详见单元内 `whiteout.json`）：页眉行 0–252 全宽；16 个系统在 TAB 节奏符号与简谱之间的空白带中点 `zcut` 起整行抹白；左侧大括号（顶部卷曲 + 主干）一并抹除；贯穿简谱的小节竖线裁到 TAB 底部（`tab_bot+3`，±3px 去 anti-alias）。
- 保留：4 线 TAB、TAB 自带的节奏/休止/连线（如 m38 的八分休止在 TAB 中也有）、`TAB` 字、`sl.`、`>`、括号 tie、`X` 闷音、扫弦波浪箭头；以及标题「突然好想你」/五月天/作词作曲、♩=70、段落/小节号、页码。
- 校验：与原始 JPEG 逐像素 diff，改动像素全部落在允许矩形内、且全部为纯白；保留像素与原始完全一致。改动量 page1 138,584 / page2 175,414 / page3 133,701 px，outside=0。变换脚本与原始 JPEG 只在 `build/tmp/sudden_miss_you/`（不入库）；`whiteout.json` 记录源/产物 sha256 与每系统 `band/tab_lines/tab_top/tab_bot/gap/zcut/long_cols`。

### 7.2 truth（GP7）与 expected

- truth：用户提供 `突然好想你.gp`（GP7 容器 VERSION 7.0 / GPIF 8.0.0；原 sha256 `d15e5a2c…`；20,711 bytes）。2027-01-03 按用户要求修订两处：① m58 改为全部休止：仅改 GPIF `Beat id=129` 的 `Rhythm ref 2(Quarter)→0(Whole)`（m58；bar id 57；voice 51）；② m24 tick240 的音从 `(3,4)` 改为 `(3,5)`：仅改 GPIF `Note id=12` 的 `<Fret>4→5</Fret>`、Concert/TransposedPitch `F#→G`、Midi `42→43`（`Slide Flags 2` 保留，legatoSlideTo 起点随之为 5→7）；其余 XML 与 zip 成员不动。m18 未动（原本即整小节休止）。最终 `truth/tu_ran_hao_xiang_ni.gp` sha256 `c71c0666…`（20,577 bytes）；详见单元内 `truth_edit.json`。
- truth 读回（修订后）：75 小节、282 音、1 轨 `Acoustic Bass`、4 弦标准调弦 `[43,38,33,28]`（G2 D2 A1 E1）、4/4、♩=70、D 大调（fifths=2）；空小节 runs 1–19、58–59、70–75；tie_in 6、slide 30、hammer 0、无多声部小节；时值直方图 `1:1, 2:17, 4:31, 4d:13, 8:148, 8d:12, 16:60`；**bar_mismatch=0**（原 m58 仅 1 个四分休止 480 ticks vs bar 1920；修订后 m58 = 1 个整小节休止 1920 ticks）。仅 m24、m58 的 measure truth 变化（m24 tick240 由 `(3,4)` 改为 `(3,5)`；slide 起点随之）；结构/音符数/其余 73 小节不变。
- 与图核对：标题/艺人/4-4/♩=70/D 大调一致；空小节与图片多小节休止一一对应（1–4×4、5–12×8、13–19×7、58–59×2、70–75×6）。`empty_runs` 把 1–19 合为一段，图片分成 3 个计数格；修订后 m58、m59 都是整小节休止，与图 m58–59 的 2 小节休止一致；m18 未动（原本即整小节休止）。m24 tick240 修订后 truth `(3,5)`（G，degree 4）与图上 TAB 的 5（slide 5→7）及原简谱的 4 一致；m24 其余音及 m20–23 均对得上。
- `expected/skeleton.json`：由 truth + 图面多小节休止构建，`layout_pending=true`（pages/systems 待人工冻结）；`display_model=explicit`（5 段），75 小节 → 53 显示格；`truth_scope=full 1..75`、`sum_multi_rest=75`、`note_count=282`；`p0_marks.multi_rests` 5 条（display_index 1/2/3/42/53，count 4/8/7/2/6）；`meta`：4/4、bass、D 大调、4 弦。
- `expected/measure.json`：`make_expected.py --freeze-measure --reason ...` 生成，因 m58、m24 修订重冻（version 3；`truth_sha256` = 最终 GP sha `c71c0666…`；`truth_scope` 同上；pending 记录 tie 6 / slide 30；无 bar mismatch；gated=true）。
- 校验：`check_units --strict` 通过（ready=20 / dev-only=20）；`make_expected.py --check --unit tu_ran_hao_xiang_ni`：skeleton cells=53 sum=75、measure cells=53 expanded=75 notes=282 tpb=480 tie=6 bar_mismatch=0，0 failed；全量 `make_expected.py --check`：skeleton=17/measure=17/failed=0。
- `truth_edit.json`：记录 m58（Beat 129）与 m24（Note 12）修订（源/最终 sha256、mismatch 前后、精确 XML 改动）与 m18 未动。

### 7.3 当前运行状态（规则未实现）

- 进入 truth 硬门路径后：`run_assessment --case tu_ran_hao_xiang_ni --until measure` 在 CLI 参数期失败（`--instruments 'bass:tab*'` → `E_BAD_ARGUMENTS: ... TAB-only instrument output is not supported`），assessment 记 `status=error, exit=3`（不是准确率 fail，是参数拒绝）。
- 即使去掉显式行计划：`--class P` purify 报 `E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found ...`。原因：P purify 用 5 线 staff 组线距测 `source_deg`（`src/purify/p_flow.cpp`），纯 TAB 只有 4 线、没有 5 线组。
- 因此 P 类 TAB-only 在 §3 的缺口之外还多一个前置：**P purify 的尺度来源要支持 TAB 线距**（识别 4–6 线 TAB 块→用其线距/弦距推导 deg，保持 20–30deg 归一化；或由单元声明等价尺度，按 threshold_policy 记录来源）。否则 P 类 TAB-only 单元进不了 skeleton/measure。
- 影响：truth + expected 已就绪，但规则/P0 + P purify 修好前，本单元在 sweep 中记 error/fail；两个 V/guitar 单元仍 dev-only smoke fail。`check_units` 是静态检查，仍通过。
- 评价口径待确认：truth GP 是完整 GuitarPro 轨（含 staff 表示），图片只有 TAB。`eval_scope.metrics` 列有 `rows`，但当前未定位到独立的 `rows` 硬门实现；若将来启用行序列硬门，需要为 TAB-only 单元定义期望行序列（tab-only，而不是 truth 的 staff+TAB 行）。

## 8. 规则/计划文档（2027-01-03）

- **规范**：[tab_only_rhythm_spec.md](../spec/tab_only_rhythm_spec.md) — R0–R6（TAB-only 即默认 TAB 有节奏层，否则不考虑 TAB 节奏）、六类符号（符干/符梁/符尾/附点/连音/休止/多小节）、拍号、调号推断（所有有 TAB 的目标；纯 TAB 仅推断）、谱号默认、代码共享/独立边界、失败语义。
- **计划**：[20270103_tab_only_rhythm_plan.md](../plan/20270103_tab_only_rhythm_plan.md) — P0 行计划/目标/P purify/V video_row/skeleton；P1 TAB 节奏模块；P2 装配与调号推断；P3 评估回归；含任务范围、验收与风险。
- **口径收窄（以上述规范为准）**：运行时只按**目标行结构**判断——目标轨 TAB-only → 默认 TAB 有节奏层（读 TAB 节奏）；有 staff → 不考虑 TAB 节奏（staff 路径）。不再在运行时做“有没有节奏层”的分类；代码上仍把共享 TAB 列/几何与独立节奏模块分开。先前 §4/§5 中“先判断/区分类型”的表述以此为准。
- **拍号/调号/谱号**：TAB-only 拍号从 TAB 头读（不默认）；调号不读、装配层按目标音高推断；所有有 TAB 的单元（含 staff+TAB）以推断为准，缺失/不符则覆盖；纯 TAB 仅推断；TAB-only 谱号按乐器默认（bass→bass / guitar→treble），skeleton clef/key 门对相应 TAB 单元只记录、time 仍硬门。
- **§4.3 未决项已确认**：二分=短符干（17/17 对应；只有在《突然好想你》出现，两个吉他无二分）；全音符=没有独立字形，m69 是 half→tie 延续（`(12)` 无干），不是独立全音符；m24 修订后 slide 起点为 5。
- **现状**：以上规则尚未实现（P 单元仍被 `bass:tab*` 行计划与 P purify 5 线 staff 间距阻塞）；现行 `measure_spec`/`outline` 的“TAB 不产时值”仍是当前实现状态，实现后按计划 P3 同步。
