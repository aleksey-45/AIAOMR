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
- `python/aiaomr_assess/staff/staff.py`、`report_sections.py`；`assessment/V/tenshi_ni_fureta_yo/truth/staff_symbols_truth.json` + manifest；`assessment/P/night_dancer/truth/staff_symbols_truth.json`；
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
