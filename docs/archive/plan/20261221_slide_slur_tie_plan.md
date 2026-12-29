# slur / tie / slide 检测、输出与评分计划（2026-12-21）

> 本轮只写计划，不改代码。范围是贝斯五线谱 + TAB 的 `tie`、独立 `slur`、`sl.`（legato slide）、
> `shiftSlideTo` 与单侧 slide；H/P 单独归类，不混入 `sl.`。

## 0. 已确认的决定（本计划的硬约束）

1. **slide 斜线检测角度统一为 10°–75°**：五线谱 staff slide 与 TAB slide 的 `min_angle_deg` 都从 20° 降到 10°；上限 75° 不变。tie/slur 弧仍走现有弧形/厚度门，不套用直线角度。
2. **`sl.` 必须写入输出并参与评分**：不是只留 evidence。融合出的 `legato_slide` 必须能到 `writers`、GP5 和 `staff` 评分。
3. **SlideTo 两类都必须加入**：`legatoSlideTo`（`sl.`）与 `shiftSlideTo`（有 slide pair、无弧）都要有检测产出、writer 写入、truth 和评分。只有单侧斜线的 `into/out` 仍是另一类，不冒充 SlideTo。
4. **严格视觉语义**：第一版只按“同一对符头的 slide 线 + 弧 → `sl.`”融合；有 slide 无弧 → `shift_slide`。`sl.` 文本本身暂不作为 legato 证据；`sl.` 文本识别另立任务，不靠它猜。
5. **tenshi 补 staff truth**：用 GP5 truth + expected/measure 生成，不读检测器输出；补完后把它的 4 条 `legatoSlideTo` 纳入评分。

`night_dancer` bar51 是规则的边界样例：原图是 `sl.` 文本 + 直斜线，没有第二条弧。按本轮严格规则，它归 `shiftSlideTo`，原 truth 中的 `slur_ranges kind:"legato_slide"` 要被 `slide_pairs` 的 shift 条目取代；如果以后确认该文本本身应作为 legato 证据，另开 `sl.` 文本检测，不把它偷偷算成 `sl.`。

## 1. 现状基线（影响改法的既成事实）

- 五线谱：`detect_staff_slides()` 先检 `StaffSymbols.slides`；随后把每条 slide 的**整个 bbox** 从 `connector_source` 抹掉，再 `detect_connectors()` 得 `connectors(kind=tie|slur)`。slide 框若盖住弧，弧一并消失。
- tie/slur 当前按“同谱线/同间/cy 差 ≤ 0.3deg”分类；分类在 connector scan，真正的弦/品校验到 writers 才做。同一 arc 墨迹可被多个 head 对重复配出（`stay_with_me` cell93 出现 1 弧 4 条 connector）。
- `cross_measure` 只把相邻格 staff 图拼接后补跑 connector scan：只补 tie/slur，不补 slide，不融合；跨小节弧一端 head 为 -1；writer 对 slur 要求两端 head ≥ 0，所以跨小节 slur 目前不写出。
- TAB：`tab_slides` 只产出单音 `intoFromBelow/intoFromAbove/outUpwards/outDownwards`；两侧都有数字的斜线直接拒绝，因此不产出 `shiftSlideTo`/`legatoSlideTo`。括号 `(n)` 的 `tied` 是另一条 tie 线索。
- writer：`StaffSymbols.slides` 完全不被使用；`TabNote.slide_in/out` 才映射到 `writers::Note.slides`。`shiftSlideTo`/`legatoSlideTo` 在枚举和 GP5 编码中存在，但检测端无生产者。
- 评分：`staff_tie_arcs`、`staff_slur_arcs`、`gp5_marks` 都是 record-only；`slur_ranges` 的 `legato_slide`/`hammer` 不计独立 slur；当前没有 legato/shift SlideTo 的 expected/actual，也没有 `tenshi` 的 staff truth。
- 真样本事实：
  - v4 stress：truth 为 60 tie、28 独立 slur、80 legatoSlideTo pair、8 单侧 slide；是 `sl.` 的主验收样本。
  - `night` bar51/cell33：staff slide 未检出；connector 把直斜线报成 slur 0→1；图无弧。
  - `tenshi` bars 15/51/59/98：GP5 truth 有 4 条 `legatoSlideTo`；对应 cell 有 staff slide，但无 connector 弧；没有 staff truth。
  - `yuai` cell67：同一 head pair 同时出现 slur + slide，必须先验证 slide 不是弧/符干误检；cell13 有跨小节 slur（from_head=-1）。
  - `da_shi` cell71/172：H/P 弧当前被报成 slur，且无 slide；不能因融合变成 `sl.`。
  - `old_man` bar46 在 staff truth scope 外；不扩大 scope。

## 2. 目标语义（判定表）

| 视觉/关系 | 语义 | 输出（GP5 起点音） | truth 字段 | 评分项 |
|---|---|---|---|---|
| arc 两端同音高（或现有 tie 判定） | `tie` | `NoteKind::kTie`（延续音） | notes 的 `tieOrigin/tieFromPrevious` | `staff_tie_arcs`（沿用） |
| 同一对符头的 slide 线 + arc | `legato_slide` = `sl.` | `legatoSlideTo`（slide mask 0x02），不写 slur/hammer 位 | `slide_pairs` kind=legato | `staff_legato_slide_to`（新增，进评分） |
| 同一对符头的 slide 线，无 arc | `shift_slide` | `shiftSlideTo`（slide mask 0x01） | `slide_pairs` kind=shift | `staff_shift_slide_to`（新增，进评分） |
| 只有 arc，无 slide | 独立 `slur`（H/P 除外） | 沿用 `note.slur` → hammer/legato 位 | `slur_ranges` kind=slur | `staff_slur_arcs`（沿用） |
| 单侧斜线（数字左/右） | `single_slide` | 沿用 `intoFromBelow/Above`、`outDownwards/Upwards` | expected/measure 的 slides + `single_slides` | 沿用 `tab_slide_notes` / `gp5_marks` |
| H/P 弧 | `hammer` / `pull` | 沿用 hammer 位（与独立 slur 同为该位） | `slur_ranges` kind=hammer | 不并入 `sl.`；独立记录 |

判定规则：

- **tie 优先**：同音高弧不进 slur，也不与 slide 融合成 `sl.`；tie 命中时清空 slides。
- **同一对端点**：只融合 `(from_head, to_head)` 完全一致的 slide 与 arc；必须两端都有 head。不按 bbox 相交/同小节合并；一个跨多音的独立 slur 不因夹着 slide 变成 `sl.`。
- **一对一**：一个 arc 墨迹只归一个 head 对；一条 slide 最多归一个 head 对；多条候选或匹配歧义时宁可不融合，不重复输出。
- **两份不同墨迹**：slide 与 arc 的框/折线不能基本重合；如果 slide 检测落在弧的墨迹上，视作 slide 误检，不升级为 `sl.`。
- **单侧不融合**：`from_head=-1` 或 `to_head=-1` 只按单侧 slide 证据；跨小节 pair 另列。
- **H/P 不猜**：没有 slide 的 H/P 弧绝不因 arc-only 被当作 `sl.`；其独立 slur 误报用 truth kind 暴露，后续再做 H/P 文本识别。
- **一个关系只出现一次**：legato 既有弧又有 slide，但语义上只算一个 `legato_slide`；它只进 legato 指标，不再算独立 slur，也不重复算 slide pair。

## 3. 检测侧改法

### 3.1 staff slide（先做，独立于弧）

- 角度门改 10°–75°（`StaffSymbolOptions::Slides.min_angle_deg`）。
- 增加**以符头对为引导的滑线候选**：在两个符头之间的 ROI 内，先去掉纯谱线/stem/beam/flag/符头影响，再拟合直线；要求线性残差、厚度、填充率、角度均合格，并分别贴近两端符头。保留现有单侧斜线检测。
- 保留 `max_residual_deg` 的直线性要求；对与弧/符头/符干重合的候选做互斥：**slide 框与弧框高度重合 → 判定 slide 是弧的误检**，不输出 pair slide。
- 修 `night` bar51 漏检：直斜线必须能产出 pair slide（shift_slide），而不是消失；修 `tenshi` 对应 cell 的重复 slide（同一 pair 多条只留一条，歧义记 warning）。
- `StaffSymbols.slides` 保留原始检测证据；新增融合后的 `slide_pairs`。单侧斜线仍保留在原 `slides` 中，不强行凑 pair。

### 3.2 connector scan 的输入与去重

- **不要整框擦 slide**。把 `connector_source` 的擦除从 `slide.box` 改为沿滑线中心线的窄带（或保留原图候选再交叉确认）；目标：弧不被 slide 框吞掉，同时不因滑线与弧粘连而变粗。
  - `tenshi` 的 4 条 legato：先确认是“弧被整框擦掉”还是原图无弧；有弧但被擦掉就必须恢复；原图确实无弧则按严格规则不能产出 `sl.`，如实暴露。
- connector 候选进入输出前按同一连通墨迹去重：一个弧只配一个 head 对；多 head 和弦取端点匹配最好的一对，歧义则不输出多条。直接消除 `stay` cell93 类重复。
- 弧的 bow/厚度/填充率/轨迹平滑门保持；`height*1.2 <= width` 等斜线排除门保留（tie/slur 仍不是 slide 直线）。
- 检测顺序仍是 raw slide → 去滑线中心带 → raw arc；融合在两者完成后。slide 的 10°–75° 不改 arc 门。

### 3.3 融合与输出结构

- 在 `StaffSymbols` 增加融合结果 `slide_pairs`：
  - `kind = legato_slide | shift_slide`；
  - `from_head`、`to_head`；
  - slide 几何（box/points）；
  - legato 时带 arc 几何（box/points），该 arc 不再进 `connectors`。
- 融合后 `StaffSymbols.connectors` 只保留独立 `tie`/`slur`；`slides` 保留原始证据，不作为 `sl.` 的计数源；`slide_pairs` 才是 `sl.`/SlideTo 的唯一语义输出。
- `staff.json` 增加 `slide_pairs`（及 summary 计数）；多行 system 合并时同步平移并重绑 head 下标（与现有 connectors/slides 的合并一致）。
- 顺序：

```text
detect_staff_slides -> raw slides
make connector input (remove slide centerline only)
detect_connectors -> raw arcs
fuse(raw slides, raw arcs) -> connectors(独立 tie/slur) + slide_pairs(legato/shift)
```

### 3.4 跨小节与边界

- 第一阶段只支持**本格内** `SlideTo` pair；`from_head=-1` 的跨小节弧不参与融合，也不计入 slide_to 评分。
- 跨小节 tie 沿用现有 `complete_cross_measure_connectors` → writer tie 路径。
- 跨小节 `sl.`/SlideTo 单列后续任务：需把相邻格 slide 线也纳入拼接上下文，再与跨格弧配对；writer 还要验证下一小节目标音。当前不静默假装支持，也不把跨格 pair 计成 0 误报。
- 现有 `cross_measure` 只补 connector；本轮不把它改成“整格 slide+connector 重跑”的模糊 fallback。

## 4. 输出与 writer

目标是 `legatoSlideTo` 和 `shiftSlideTo` 都能从检测走到 GP5，并且写入位置正确：

- **位置**：GP5 的 pair slide 记在 **origin 音**上；destination 靠同弦后续音确定。只给起点音写 `legatoSlideTo`/`shiftSlideTo`，不走 `TabNote.slide_in/out` 的单侧位；单侧 in/out 输出保留原路径。
- **legato**：`writers::Note.slides` 加 `legatoSlideTo`；`note.slur=false`，不写 `effectsFlags1=0x02`；`effectsFlags2` 的 slide 位 + mask 0x02。GP8 应显示 `sl.`（及弧），与 v4 truth 的 origin flag 2 only 一致。
- **shift**：origin 加 `shiftSlideTo`（mask 0x01），不写 slur/hammer 位。
- **独立 slur**：继续走 `event.slur` 的 hammer/legato 位；**legato pair 不再给区间加 `event.slur`**，避免同一个 `sl.` 又额外写 H 标记。
- **映射**：`collect_events` 得到 head→event，再把 pair 的 `from_head/to_head` 映射到事件；用音高/TAB 弦把 origin 匹配到 `TabNote`（和弦按 head 精确匹配），destination 只用于校验。`RhythmEvent` 需带 pair slide 的起点 head + 目标校验信息，不能只给整拍所有音符加 slide。
- **校验/降级**：origin 没有同弦目标、目标不是下一同弦事件、目标弦/品不一致、跨拍被休止/空拍/其他事件打断、和弦映射歧义 → 不写该 slide，记 `slide_dropped` lossy，不写坏目标。tie 与 slide 冲突时 tie 优先并清 slides。无 TAB 列时按 `fill_staff_pitch_beat` 的音高→弦品路径同样校验。
- **输出面**：`staff.json.slide_pairs`（检测）、writer JSON 的 note.slides（`legatoSlideTo`/`shiftSlideTo`）、最终 GP5；测试用 PyGuitarPro 读取 effect.slide / alphaTab 检查 origin-destination，GP8 渲染抽检 `sl.`；单侧仍检查 in/out bit 不变。
- **正例缺口**：当前真实语料只有 legato 正例（v4、tenshi truth）；`shiftSlideTo` 的真实正例可用 `night` bar51（按严格规则改写 truth）加 writer oracle；若 `night` 最终不采用，需补一个明确带 shiftSlideTo 的 fixture，不能只靠合成单测交付。

## 5. truth 与评分

### 5.1 truth

- **独立 slur / H/P** 继续用 `slur_ranges`：`kind` 缺省或 `"slur"` 为独立 slur；`"hammer"`/`pull` 单列；legato 不再作为独立 slur。
- **pair slide** 用 `slide_pairs`，至少：
  `bar`、`from_beat`、`to_beat`、`from_string`、`from_fret`、`to_string`、`to_fret`、`kind: "legato_slide"|"shift_slide"`（按现有 truth 的 beat/string/fret 坐标约定；旧 `[[bar,beat],[bar,beat],"legato"]` 归一化读入）。
- **一个 legato 只记一次**：新 truth 一律进 `slide_pairs`；旧单元 `slur_ranges kind:"legato_slide"` 作为 legacy 别名归一化，若同一 pair 两处都有则去重，不能双计。独立 slur 仍只在 `slur_ranges`。
- `night` bar51：从 `legato_slide` 改为 `slide_pairs` 的 `shift_slide`，`slur_ranges` 去掉该条，`staff_slur_arcs` expected 0。
- `tenshi` staff truth：由 GP5 truth + expected/measure 生成全部 bars/beats/notes（829 notes；沿用现有 staff truth 的 hollow/tie/stem/beam 约定），加 4 条 `slide_pairs`（bars 15/51/59/98，kind=legato_slide，坐标取自 GP5 的 slide 音与后继音）；独立 `slur_ranges=[]`；manifest 加 `staff_truth`。不从 detector 复制数字；hollow/notes 等按已有生成办法核对。
- 单侧 slide 继续由 `expected/measure.json` 的 `effect.slides` / 现有 `single_slides` 提供，不塞进 `slide_pairs`。

### 5.2 评分

新增两个 **staff 评分指标**（不是 evidence-only）：

- `staff_legato_slide_to`：expected = truth `slide_pairs` 中 `legato_slide`（按 bar/端点）；actual = staff 融合 `slide_pairs` 中 legato；给出 expected/actual/matched、diff bars、P/R/F1。
- `staff_shift_slide_to`：同上，kind=shift。
- 首版先按 bar 计数对齐（与现有 `slur_arcs`/`tie_arcs` 一致）；同时输出 per-bar expected/actual 与 diff，后续可升级为 `(bar, from, to, kind)` 精确集合匹配。
- `staff_slur_arcs`：expected 只含独立 slur；actual 只数 `connectors kind=slur`；legato 的弧不再计入 slur。`staff_tie_arcs` 口径不变。
- `staff.gp5_marks` 的 slide 计数按语义 pair 统计（一条 legato 只算一次）；不得 raw `slides` + `slide_pairs` 双计。
- **进入 verdict**：`staff_legato_slide_to`、`staff_shift_slide_to` 与其 truth 覆盖的单元在报告 marks 中可见，并计入 staff 评分/verdict（expected==actual 且 diff_bars 为空）；实现初期可用 record-only 核数，但交付前必须开 gate。没有 truth 的旧 V 单元标 `pending`，不把“未标注”当 expected 0。
- 不因 `sl.` 开 gate 就把 `tie/slur` 的旧 record-only 直接改成硬门；tie/slur 的口径/误报清单按现有记录继续暴露，等数据稳定另评。
- v4 stress 验收目标：legatoSlideTo expected/actual 80/80、shift 0/0、独立 slur 28/28、tie 60/60、单侧 slide 8/8；diff 归因到具体 bar，不修改 truth 迎合检测。
- `tenshi`：legato expected 4（bars 15/51/59/98），独立 slur expected 0；实际数原样报告。若 0，先定位是 slide 漏检、弧被擦掉、还是原图确实无弧；不把 GP truth 改成 shift 来迁就。
- `yuai` cell67 不计成双关系；`stay` cell93 只留一条；`da_shi` H/P 不进 legato；`night` 不再有 slur 误报（按严格规则转 shift）。

## 6. 实施顺序、文件与提交拆分

每个阶段独立可验证、可回滚；不并发构建。

1. **P0 基线冻结**：用当前构建对 v4 与旧单元导出 staff/measure/write 基线到 `build/tmp/slide_slur_tie/`；把 `night`/`tenshi`/`yuai`/`stay`/`da_shi` 的现有输出和 truth 映射记入本计划；确认上述语义与 `night` 的 shift 归类。产出：baseline + 失败清单，不改生产代码。
2. **P1 slide 检测**：staff/TAB 角度 10°–75°；staff slide 符头对引导、去误检/漏检；connector 输入改中心线擦除；一弧一 head 对去重。产出：单测 + 旧单元前后 `slides`/`connectors` diff；不得只改善 `night` 而破坏 v4。
3. **P2 融合与数据**：加 `slide_pairs`、融合、`staff.json`、多行合并重绑；`connectors` 只留独立 tie/slur。产出：单测、JSON 契约测试、v4/旧单元读数。
4. **P3 writer**：`legatoSlideTo`/`shiftSlideTo` 起点映射、目标校验、tie 冲突、lossy 原因、GP5/JSON 输出；PyGuitarPro/alphaTab/GP8 抽检。产出：writer 单测 + 真样本写回。
5. **P4 truth 与评分**：`slide_pairs`/legacy 归一化、`staff_legato_slide_to`/`staff_shift_slide_to`、staff report 列、gate；`tenshi` staff truth + manifest；night truth 更新。产出：pytest、staff evaluate、报告。
6. **P5 收尾**：10°–75° 与新增阈值的 measured 分布/阈值登记、spec 文档（`measure_spec`/`assessment`）、全量 C++/pytest/health、未验证项；跨小节 SlideTo 单列后续 backlog，不在本轮伪装完成。

主要落点（实现时按层边界）：

- `include/aiaomr/measure/api.hpp`：`Slides.min_angle_deg=10`、`TabSlides.min_angle_deg=10`、`StaffSlidePair`/`slide_pairs`；
- `src/measure/staff/marks/slide_scan.cpp`、`connector_scan.cpp`（或新增独立 fusion TU）；
- `src/measure/staff/symbols/stems_marks.cpp`、`merge.cpp`；
- `src/measure/evidence/staff_dump.cpp`；`src/measure/api/tab_slides*`（角度/边界不变）；
- `src/writers/score_doc/rhythm_events.cpp`、`rhythm_align.cpp`、`api.cpp`/validate；`src/writers/gp5/encode.cpp`（用已有 slide mask，无需新格式）；
- `python/aiaomr_assess/staff/staff.py`、`report_sections.py`；`assessment/V/bass/tenshi_ni_fureta_yo/truth/staff_symbols_truth.json` + manifest；`assessment/P/bass/night_dancer/truth/staff_symbols_truth.json`；
- 测试：`test_slide_scan`/`test_connector_scan`/`test_cross_measure`、staff fixture、writer `rhythm_test`/`gp5_encode_test`、pytest staff truth/metrics。

## 7. 测试与验收

- **几何单测**：slide+arc 同 pair → 一个 legato；arc only → slur；slide only → shift；单侧 → single；tie+slide → tie；一弧多 head → 一条；slide 与 arc 重合 → 不融合；from=-1 → 不融合；10° 斜线可检出，9° 与 76° 拒绝（边界按配置）；未改变 `height*1.2<=width` 的弧门。
- **writer 单测**：legato 写 origin 的 0x02、不写 hammer；shift 写 origin 0x01；独立 slur 仍走 hammer；destination 缺失/错弦/错品/跨拍/歧义 → drop+lossy；和弦选对 note；tie 清 slides；单侧 in/out 位不变。
- **真样本**：v4 目标见 5.2；`tenshi` 4 条 legato；`night` shift 1、slur 0；`yuai` 不双计；`stay` 不重复；`da_shi` H/P 不变；旧单元 `tie/slur/slide` 无未解释退化。
- **门禁**：`check_layers`、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check`、health 7/7、C++/pytest 全过；新增/改动阈值有 derived/measured 证据与 C4 unit，10°–75° 的取舍和误检分布写回本计划或报告。
- **未验证/风险要写明**：10° 接近梁/谱线角度可能带来新误检；`sl.` 文本证据未做；H/P 文本未做；跨小节 SlideTo 未做；`tenshi` 若原图无弧会有 truth/图像不一致；shift 真样本若 `night` 不成立需补 fixture。任何一项不能用放宽门/改 truth 掩盖。

## 8. 本轮明确不做

- 不改 H/P 文本识别、不把 H/P 当独立 slur 或 `sl.`。
- 不做 `sl.` 文本 OCR/模板；不把 night 的标签直接当 legato。
- 不重写整个 staff 符号框架；只做 slide/connector 的独立证据、融合、输出和评分所需最小改动。
- 不把跨小节 SlideTo、全量 `shiftSlideTo` 新图像集塞进第一版；它们作为明确的后续任务，不静默计 0 或装作支持。

## 9. 执行记录（2026-12-21，本轮已执行）

### 9.1 P0 基线（旧 exe，staff schema 5；过程产物已清理）

| 单元 | cells | noteheads | tie | slur | raw slides | slide_pairs |
|---|---|---|---|---|---|---|
| P/slur_tie_slide_stress (v4) | 47（缺 bar48，既有 skeleton 分段缺陷） | 376 | 67 | 115 | 58 | 0（字段不存在） |
| P/night_dancer | 81 | 352 | 5 | 1（bar51 假 slur） | 0 | 0 |
| V/tenshi_ni_fureta_yo | 131 | 825 | 36 | 0 | 32 | 0 |
| V/yuai | 83 | 468 | 69 | 2（cell67 slur+slide 双计） | 15 | 0 |
| V/stay_with_me | 120 | 687 | 28 | 4（cell93 1 弧 4 connector） | 6 | 0 |
| V/da_shi_sui_xiong_kou | 旧 exe 无 staff dump | — | — | — | — | — |

基线 caveat：抓取于 writers 重构提交之前、旧 skeleton/旧 writer；与当前 cells 数、slide 原始数只作方向对比，不作严格等值回归。
v4 truth 目标：tie 60 个 origin（56 intra-bar + 4 跨小节；`staff_tie_arcs` 口径只算 intra）、独立 slur 28、legatoSlideTo 80、单侧 8。

### 9.2 落地内容

- 检测（P1/P2）：`include/aiaomr/measure/api.hpp`（`Slides.min_angle_deg/TabSlides.min_angle_deg=10`、`Slides.pair_min_length_deg=1.5`、`StaffSlidePair`/`slide_pairs`、`connectors` 长弧参数 40/6/6）；`src/measure/staff/marks/{slide_scan,slide_pair_scan,slide_fusion}.cpp`（pair ROI 直线 + 单侧路径 + 中心线擦除 + 临时记号框抹除 + 弧墨迹去重/同墨融合 + tie 优先/链式覆盖/歧义 warning）；`connector_scan.cpp`（`adjacent` 才 tie、全局 ink id 归组去重、跨符干断口相对半径补墨）；`symbols/{stems_marks,merge}.cpp`（只擦中心线窄带、多行平移重绑）；`cross_measure.cpp`（跨格补检上限 = 2×单格 `max_span_deg` = 80deg，避免单格放宽到 40 后跨格反而收紧）；`evidence/staff_dump.cpp`（schema 6：`cell.slide_pairs` + summary `slide_pairs/legato_slide_to/shift_slide_to`）。
- TAB：`tab_slides.cpp` + `tab_slide_tracking.cpp`（角度 10–75°；沿斜率窄带续接截断斜线后再做两侧数字判定；night 3—6 不再产出单侧假滑音）。
- writer（P3）：`rhythm_internal.hpp`/`rhythm_events.cpp`/`rhythm_align.cpp`/`rhythm.cpp`/`validate.cpp`（`RhythmSlide` + `apply_pair_slides`：head→event→同弦同品目标校验；legato 写 origin `legatoSlideTo` 且清 `slur`；shift 写 `shiftSlideTo`；tie 优先；失败记 `slide_dropped` lossy；`validate_note` 校验 SlideTo 目标弦/品/跨拍/结尾）；`staff.json.slide_pairs` → score_doc/GP5（用现有 slide mask，不改 GP5 编码格式）。
- 评分（P4，assess）：`python/aiaomr_assess/staff/staff.py`（truth `slide_pairs` dict/legacy 归一化、`slur_ranges` 别名去重、`legato_slide_to`/`shift_slide_to` 硬门、`single_slides` record、`gp5_marks` 不双计）；`cli.py`/`report_sections.py` 报告列；`assessment/P/bass/night_dancer/truth/staff_symbols_truth.json`（bar11/bar51 两条 shift）；`assessment/V/bass/tenshi_ni_fureta_yo` 本地 truth/manifest（V 语料不入库）；pytest `test_staff_slide_pairs.py` + route 测试。
- 测试：新增 `test_slide_fusion.cpp`、`test_slide_scan` 10.6°/9.2°/76° 边界、`test_connector_scan` 一弧多符头去重、`test_multi_row_keep` slide_pairs 平移/重绑、`rhythm_slide_pair_test.cpp`（8 cases）；`staff_dump_test`/`test_decision_trace` 更新 schema 6。measure 81 cases/11821 assertions、writers 57 cases/548 assertions。
- 删除：临时调试环境变量/打印/dump（`AIAOMR_DEBUG_SLIDE*`、`AIAOMR_DEBUG_CONNECTOR*`、writer debug print）；为满足 500 行上限拆出 `slide_pair_scan.*`/`tab_slide_tracking.*`/`rhythm_marks.cpp` 并删除 `<opencv2/imgcodecs.hpp>` 调试依赖。最终验证全部走 dump/单测，无需这些调试代码。

### 9.3 实测结果（最终 exe sha256 `FDE6F5C9…3254B`；瘦身后标准 `build/ninja` 重建 exe sha256 `016A8126…763C` 复核一致；exe/dump 过程产物已清理）

- **v4 stress**（47 格；`iter/v4`）：legato 77/80（仅 bar23 3/6）、shift 2/0（bar23 2 条）、独立 slur 28/28（bar25–32、41–47 全对；bar23 多 1 条 0→3、bar48 缺 1 条因该格不存在）、tie intra 56/56、单侧 8/8（bars 9/12/13/16/17/20/21/24）。
  - bar23 根因：`4→5` 的 ♯ 未检出 → `1→2` 滑线漏检、链 `0→1→2→3` 断 → 0→1 与 2→3 变 shift、残留 0→3 弧成 slur；writer 校验同步 drop 1 条（lossy `slide_dropped` measure 23）。未改 truth/未放宽门。
  - writer GP5 读回（PyGuitarPro）：47 measures；`legatoSlideTo 77`、`shiftSlideTo 1`、`outUpwards 4`、`outDownwards 4`；`NoteType.tie` 60/60（含 4 条跨小节 tie 输出，输出层达到 60）；独立 slur 的 hammer 位 95 个音，legato pair origin 上 hammer=0。bar23 与上面同一残差。
- **night_dancer**：`--until measure` **PASS**（exit 0，staff+measure+deterministic；heads 352/352、hollow 5/5、counts 0；legato 0/0、shift 2/2（bars 11、51）、slur 0/0）。bar11 与 bar51 同为 `sl.`+直斜线无第二弧、TAB 3→6 同弦 → truth 补 bar11 `shift_slide`（原 truth 只标 bar51；属 truth 补齐，不是按检测器输出改）。GP5 读回：2 条 `shiftSlideTo`（bars 11/51，S1 3→6），匹配。
- **tenshi_ni_fureta_yo**：`--until measure` **FAIL**（exit 1；measure pass）。滑门全过：legato 4/4（bars 15/51/59/98）、shift 0/0、slur 0/0；GP5 读回 4 条 `legatoSlideTo` 且 origin→dest 全匹配（S2 3→5/5/5/6）；检测到单侧 13 条全部写出（TAB `tab_slide_notes` 13 vs 23 record 缺口）。失败仅来自新增 staff truth 暴露的既有检出缺口：heads 791/829（missing 38 extra 34）、hollow 7/9、counts bars 8/13/53/57/65（5 bars/14 keys）、tie record 36/37（bar49）；`gp5_marks` record-only。未绕过结构门、未改 truth。
- **旧单元回归**（当前 exe 读数；V 无 slide truth 仅记录）：yuai cell67 `slur+slide` → 1 条 `legato_slide`（0→1，弧移出 connectors；slur 2→1，slides 15→26；cell13 `from_head=-1` 跨小节弧不融合、只新增 raw slide）；stay cell93 4 connector → 1 tie（tie 28→27、slur 4→3、slides 6→12、pairs 0，无 legato）；da_shi shift 2（cells 51/72）、legato 0（H/P 未变成 legato；无 truth 不判真伪）；hanabi tie 53/slur 0/slides 0/pairs 0。P 单元确定性 `--until measure`：kletka/night/old_man/parade/staff_gallery pass；`P/slur_tie_slide_stress` 仍 fail 于既有 purify `mask_size_matches`（与本轮无关；v4 用 CLI+verify 脚本验证）。tenshi/hanabi 等 V 无 truth 单元不作为硬门。
- **测试/门禁**：C++ 全量 7 套 238 cases / 14,119 assertions 全过（common 4/25、cli 28/648、skeleton 19/256、purify 31/686、recognition 18/135、measure 81/11821、writers 57/548）；pytest 77 passed、ruff clean；health 7/7（7 个检查器逐项 exit 0，见 §9.6 说明）；`check_layers --strict-submodules`、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`（candidates=73/entries=73/legacy=58/58）、`check_calibration_registry --strict-evidence`（violations=0）、`check_units --strict`、`git diff --check` 全过。C3 语料本轮不在工作区、未重跑（不声称 C3 结果）。

### 9.4 阈值 / C4 / px（全部 deg/ratio，本轮新增 px=0）

- 改默认（measure threshold keys）：`cal.mt.staff_symbols.slides.min_angle_deg` 20→**10**；`cal.mt.measure_thresholds.tab_slides.min_angle_deg` 20→**10**；`connectors.max_span_deg` 8→**40**；`connectors.max_height_deg` 2.2→**6.0**；`connectors.head_y_tol_deg` 3→**6.0**；新增 `slides.pair_min_length_deg=1.5`。证据/推导：plan 硬约束 + v4/tenshi 实测弧跨度 13.8/28deg、弧高 4.4–6deg、端点 y 5.7deg、真 pair 滑线 1.9–2.8deg；均 registration `derivation`+owner+selection_method，C4 `uncalibrated(derived)`（非 measured，不冒充已标定）。
- 新增 constexpr（同 owner `measure.staff.marks` / `measure.tab.slides` / `measure.staff.symbols` / `cross_measure`）：`slide_pair_scan` kPairRoiPadXDeg 1.5、kPairRoiPadYDeg 2.5、kPairFaceGapDeg 2.0、kAccidentalGapDeg 0.5、kPairDuplicateOverlapRatio 0.6；`slide_scan` kSlideResidualPercentileRatio 0.90、kSingleExtendDeg 1.0；`slide_fusion` kSameInkOverlapRatio 0.6、kSameInkToleranceDeg 0.25、kChainXEpsilonDeg 0.05；`connector_scan` kEndpointCostTieRatio 0.01、kStemBridgeDeg 0.15；`tab_slide_tracking` kInkTrackHalfWidthDeg 0.18（原 TAB 常量迁移保持）、kSlideContinuationMaxDeg 2.5；`stems_marks` kSlideEraseHalfWidthDeg 0.5；`cross_measure` kCrossSpanFactorRatio 2.0。全部有 derivation/owner/selection；C4 derived。
- px：原草稿的 `kStemBridgePx`、`kChainXEpsilonPx` 在 registry 准入时改为 `kStemBridgeDeg`/`kChainXEpsilonDeg`，**新增 px 规则 0、新增豁免 0**；px candidates 73、legacy 58/58 不变。删除 `kCrossMaxSpanDeg` 固定 20（被 `kCrossSpanFactorRatio` 取代）。C4 现状：450 条（calibrated 2 / comment 19 / uncalibrated 419，derived 55；admission `uncalibrated 374/374`、`comment_only 19/19`、`owner_unassigned 392/392`、`selection_unrecorded 392/392`、`px_rules 0/0`、`px_manifest_legacy 58/58`）；`--build`→`--strict-evidence`→`--freeze` 完成。

### 9.5 未验证 / 风险 / 后续

- 10–20° 浅斜线新增检出仅验证 v4 clean、tenshi/night 样本与合成边界；未跑 scale 0.7/1.4/2.0、DPI/JPEG/noise、旋转跨条件网格（C3 不在本地）。10° 附近梁/谱线/短弧风险以 ROI 残差+去重+融合兜底，未做分布标定。
- v4 bar23（未检出 ♯ 导致 legato 77/80、shift 2、bar23 slur 1）与 bar48（skeleton 缺格）为已知残差；tenshi 结构门（头/空心/计数）与 tie bar49 是既有检出缺口，新增 truth 把它暴露出来，未修。
- `sl.`/H/P 文本识别未做；跨小节 SlideTo 未做（`from_head=-1` 不融合、不计 0）；跨小节 slur 仍只在 writer 端按原 tie/独立 slur 路径（本轮只调整上限 2×，未做跨格 slide_pairs）；TAB 只产出单侧 in/out，pair SlideTo 全由 staff `slide_pairs` 驱动。
- da_shi/yuai/stay 的 shift/legato 读数无对应 truth，仅作回归观测；`da_shi` 新出现 2 条 shift 可能为误检，待真值。
- 生产净行数（src+include 非测试）：**+1297**（首版 +1494，瘦身后 −197：add 1626 / del 329）；测试净 +826（新单测 + 新增断言）；Python 非测试净 +358。`docs/spec/measure_parameters.md`/`calibration_registry.md`、`measure_spec.md`、`assessment.md`、`AGENTS.md` 已同步；`README.md` 为既有用户改动，未触碰。

### 9.6 瘦身与过程清理（同日二次提交）

用户指出生产净增 +1494 偏大后，做了「只瘦身、不改行为」一轮：

- **共享 slide 直线几何**：把 `fit_slide_lines`（连通域→直线参数/90 分位残差）、`merge_collinear_slide_lines`、`head_point_gap` 从 pair 路径抽出，供单侧/pair/弧端点代价共用；`slide_scan.cpp` 删除重复的连通域拟合/合并实现（299→约 205 行，diff 净 −93）；`staff_dump.cpp` 新增 `points_json` 去掉 6 处点列序列化重复（329→307 行）。
- **合并内部头**：`slide_pair_scan.hpp` 并入 `slide_scan.hpp`、`tab_slide_tracking.hpp` 并入 `tab_slides.hpp`（少 2 个文件）；`kInkTrackHalfWidthDeg`/`kSlideContinuationMaxDeg` 的 C4 rule_id 随之迁到 `tab.tab_slides.*`，registry/seed/md 重建。
- **删开发期 `relation_only` 路径**：`staff.py` 删除 `_relation_truth_bars` 与结构门跳过分支，`cli.py` 删除 manifest 转发；测试删 `test_relation_only_uses_v4_measures_truth_without_structural_gates`（保留 `test_staff_unit_forwards_pending` 覆盖 pending 传递）；`staff.py` 净减 58 行（Python 非测试净 +358）。v4 最终验证改为 CLI dump + 对拍，不再依赖 relation_only。
- **行为不变证据**：v4 的 `staff.json`/`measure.json`/`score_doc.json`/`alignment.json` 瘦身前→后**逐字节相同**（sha256 前缀 475a058aa9840e10 / 42d3e643b267818c / bc66e53c6624159c / 0b8a92f4d5935b4d），GP5 读回计数相同；night/tenshi 的 `staff.json` 与 final2 **逐字节相同**（6973cf496d3eac4c / 532c6bd09240e2b5）；标准 `build/ninja` 重建 exe（sha256 `016A8126…763C`）v4 对拍相同、night 仍 PASS、tenshi 仍仅结构门 fail。
- **结果**：生产净增 **1494→1297（−197）**；C++ 测试不变 238 cases / 14,119 assertions 全过；pytest **77 passed**（删 1 个 relation_only 测试）；7 个 health 检查器逐项 exit 0。注：本会话中基础 Python 3.10 安装被外部清理，`.venv\Scripts\python.exe` 与 `ctest` 入口失效，pytest 与 7 个 health 检查改用 bundled Python 3.12 + venv site-packages 执行（同一组命令、结果如图）；`build/ninja` 已重建全部 7 个测试 exe 并跑通。
- **清理**：删除 `build/tmp/slide_slur_tie` 全部中间 dump/旧 exe bundle/备份/一次性 inspect×summarize 脚本与 `build_slide.bat`、`build/slide_ninja` 重复构建目录（3.3 GB）；保留标准 `build/ninja`（已更新）与 `build/tmp/staff_fixtures`（16 MB，measure fixture 单测用）。

## 10. 速度与内存分析（2026-12-25，v0.5.1 当前代码）

完整报告：[20261225_perf_memory_analysis.md](../reports/20261225_perf_memory_analysis.md)。本轮只分析，未改生产代码。

- 11 单元、1 warmup + 3 reps、`--until write --no-review`：total 中位合计 **37.0 s**；skeleton **40.4%**、purify **25.4%**、staff **13.9%**、measure **10.1%**；峰值最大 983 MiB。all 27 单次最大峰值 **1,946 MiB / 1.90 GiB（plan_b）**、中位 649 MiB（25/27 exit 0；`parade` target_ambiguous、`seiza` E_WRITE 既有失败）。
- `staff.done.timings_ms.connectors`（worker 求和）只占 staff worker 的 **15–17%**；其内部 **slide 49.4%、connector 44.0%、clean 4.2%、prep 2.1%、fuse 0.2–0.7%**。真正大的是**串行 cross-measure**：占 staff 墙钟 **39.7–42.1%**；按 `marks/8 + cross` 粗估，slide/tie/slur 路径占 staff 墙钟约一半、端到端 **8–11%**。`moujiki_natsu` 即使 0 slide/0 arc 也付 marks 457 ms + cross 462 ms。
- cross 细分：`concat` 10.4%、`gray+Otsu+ink` 42.0%、connector scan 25.1%、clean 7.0%、其它 15.5%；仅 25–65% 的相邻对被接受但全部付费。优先建议：去掉 `temp=left_crop` 等拷贝、并行独立相邻对、复用 per-cell binary 替代 RGB 拼接后重新 Otsu；融合本身不是优化目标。
- 内存：P 大页在 **staff 阶段建立高水位**，`staff−skeleton` 最多 **+768 MiB（plan_b 1191→1959）**；measure/write 不再抬升；V `stay`/`tenshi`/`yuai` 在 skeleton 已见顶。按代码量级，slide/connector 的 clone+`CV_32S labels` 瞬态约 18–19 B/px/活跃 worker，但更大的可避免项是全 cell `MeasureInput` 投影拷贝与 cross 的 `temp`/重复 combined；后者未做单分配 A/B。全 27 峰值均远低于 32 GiB，无 OOM 余量问题。
- 未验证：pre-feature 同机 A/B、分配级归属、线程数扫描、长时泄漏、TAB 滑线单独计时、C3/C4/holdout。
- 后续优化（2026-12-26）：measure 简单优化 + skeleton 二次分析与优化已落地，见 [20261226_perf_optimization.md](../reports/20261226_perf_optimization.md)。
- 第二轮（2026-12-27）：staff 阶段 `MeasureInput` 全量快照改轻量投影（plan_b staff 峰值 1947→1374 MiB）、cross-measure 先转灰再拼、staff 临时工作区提前释放/去克隆；全量单进程峰值 3734→2766 MiB（−25.9%），staff −10.3%。见 [20261227_perf_optimization_round2.md](../reports/20261227_perf_optimization_round2.md)。
- 第三轮（2026-12-27）：页窗口流式化（K=2 默认，可 1–4）——`SkeletonSession` 逐窗消费页图、`MeasureCrop` 去像素、measure 窗口 API、CLI 融合 P 管线与逐窗 review/dump；34 单元单进程峰值 3737→697 MiB（K=2，−81.3%）、进程树 7909→2391 MiB（−69.8%）；plan_b `--until staff` review full 3018→522 MiB；wall 无回归（K2 116.2 vs 基线 117.1s）；K=1/2/3/4 均测且产物互等。见 [20261227_page_window_streaming.md](../reports/20261227_page_window_streaming.md)。
- 追加尝试（2026-12-26 上午）：skeleton `StackedDigitBand` 模块（精确空行分割剪枝 + 模板范数缓存），见同一报告 §8。
