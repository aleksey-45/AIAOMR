# skeleton 实现规范（skeleton spec）

> 状态：Draft v0.1（2026-11-17）。上级设计见 [architecture/outline.md](../architecture/outline.md) §1.4/§5；
> 计划见 [plan/20261116skeleton_plan.md](../archive/plan/20261116skeleton_plan.md) 与
> [plan/20261117skeleton_s2_targets.md](../archive/plan/20261117skeleton_s2_targets.md)（实测口径）。
> 本文件记录**已实现**的契约、判据与已知边界，不是新架构。

## 0. 范围

- 输入：`purify::PurifiedSet.systems[]`（系统条：系统图/mask/虚拟 page 几何/page_rect/行结构与来源）
  与 `SkeletonOptions`；`pages[]` 只提供虚拟页元数据（默认无页图）。T4 起 skeleton 不读取
  `PurifiedPage.image/mask` 作为识别输入；同页系统条用于重建临时页级灰度做页级 flatten/cut。
- 输出：`SkeletonResult{ScoreMeta meta; vector<MeasureCrop> measures; vector<SkeletonWarning> warnings}`。
- 只做**结构**：系统带、显示格框/裁片、谱号/调号/拍号、P0 结构记号、印刷号/多小节休止计数；
  不读音符（归 measure 层）、不调 AI、不写 `.gp`/MusicXML。
- P 类全量；V 类先做 hanabi 全曲结构门；S 类只 smoke。

## 1. 关键口径：显示格 vs 展开小节

- `measures` 是**显示格**顺序（跨页 1..N），不是写出格式（`.gp`）展开后的小节序。
- 谱面的连续空小节段画成一条多小节休止条（1 个显示格，上方印计数）。
  故 `display_cells = truth_measures - empty_measures + rest_runs`（`truth_measures` 为结构/
  measure truth 的展开小节数）。
- `MeasureCrop.multi_rest_count > 1` 表示该显示格代表 N 个实际小节；M4 负责展开。
- 评估 `measure_count` 比较 `sum(multi_rest_count)`；`measures.size()` 只作显示格数。
- 实测口径（2026-11-17）：
  | 单元 | 显示格 | sum | truth |
  |---|---:|---:|---|
  | kletka | 65（26/32/7） | 65 | 65 |
  | night_dancer | 81（21/24/24/12） | 102 | 102 |
  | old_man_and_sea | 58（整页） | 137 | truth 只转录前 38 小节（truth_scope 1–38 = 17 格/38） |
  | hanabi (V) | 69 | 107 | 107 |

## 2. 坐标与裁片

- `SystemLayout.band`、`MeasureCrop.box` 都是 **purified page 坐标**（左上角原点、像素）；
  `MeasureCrop.box` 是**裁片框**（= `crop.image` 左上角，已含横向裁剪/纵向外扩/左切），
  不是切分网格框。
- **小节垂直结构**：`SkeletonOptions.layout_rows` 仅保留 legacy 单 pattern 声明一致性提示
  （与 purify `systems[].rows` 做 `layout_conflict` 检查，以 purify 为准；CLI 多 pattern
  不传，避免伪冲突）；行结构真源是 purify 消费有效 `RowPlan` 后的 `systems[].rows`
  （T13；见 `row_plan_spec.md` / `purify_system_contract_spec.md` §11）。
  `SystemLayout.rows` 与 `MeasureCrop.rows` 按自上而下记录每一行：
  - `RowKind = kStaff | kTab | kNumber`；TAB 的弦数是 tab 行内部属性，不是行类型。
  - `SystemRow.lines` 是页面坐标；`MeasureRow.box/image/lines` 是行裁片，`lines` 相对行裁片左上角。
  - staff 可以多行（多轨/钢琴等）；tab 行内部由 M3 按 `tab_lines` 弦距读数字。
- **逐行轨/目标元数据（T15）**：`SystemRow` 与 `MeasureRow` 都带 `track`（有效
  TrackId）、`staff`（轨内 staff 下标，0 起；TAB 行复用目标 staff）、`instrument`
  （有效 instrument）、`transpose_semitones`（有效写谱→实音移调；目标 bass=-12）、
  `target`（本系统目标行；每系统恰一个 kept staff；TAB/kNumber=false）。
  `MeasureRow` 另带 `row_index`（SystemLayout.rows 下标）、`clef/clef_explicit/
  key_fifths/key_explicit`。**T23 起这四项是生效写谱值**（不再只是 header 证据）：
  `MeasureRow`=本显示格生效值；`SystemRow`=该行本系统首显示格生效值；`clef_explicit`/
  `key_explicit` 表示**已知**（bass/treble 或有效 fifths，含继承/首值；`fifths=0` 是
  合法 C/Am；`false`=unknown≠0）；原始 header 证据只留在 skeleton 内部 `RowHeader`/
  `HeaderRef`（T15 目标选择在传播前用它）。下游按行读 `MeasureRow` 值，不得用全局
  `meta.clef/key` 覆盖。`ScoreMeta.target_track/target_staff` 记录全曲目标轨与目标
  staff 下标。
- **目标选择（T15**，`src/skeleton/api/targets.cpp`）：TAB 存在时目标=TAB 上方最近 kept
  staff，必须 instrument bass 或省略（省略→bass）且 clef kBass；显式 `*` 必须就是该行；
  无 TAB 时 bass 候选=kept staff（instrument bass/省略且 clef kBass），恰一即目标，
  多个须显式 `*`，零个报错；旧兼容：系统恰 1 个 kept staff 且 clef unknown 时选它并记
  `target_clef_unknown_legacy`。硬错误 `E_SKELETON_FAILED`，message 以稳定 code 开头：
  `target_unknown`、`target_ambiguous`、`target_not_bass`、`target_not_nearest`、
  `target_track_conflict`、`multiple_tab_rows`、`track_layout_invalid`（默认分组失败：
  非目标 unknown/sax 无显式移调/隐式重复/显式冲突）、`track_staff_layout_mismatch`
  （同 TrackId 的 kept-staff 形状跨系统不一致）。轨道默认分组用
  `common::resolve_track_layout`（keys/piano 相邻同乐器行同 track、staff 0/1；显式
  `@track` 分轨；transform/transpose 用表/显式）；整轨跨系统缺席允许，再出现时形状须
  一致；目标 track/staff 跨系统必须一致。kNumber 无 track/staff=0/instrument unknown/
  transpose 空/target=false。
- `MeasureCrop.staff_lines/tab_lines`、`deg` 相对**裁片左上角**；M3 不回查 meta。
  兼容字段 `staff_*` **始终指向目标 staff 行**，`tab_*` 指向目标轨 TAB 行（T15/T16）；
  多 staff 行由 measure 逐 `rows` 行读。**T14 multi-staff crop**：`fill_multi_row_crops`
  对多 staff（非 legacy pair）使用 `ConsumedSystem.row_crops`：有 crop 的 staff/TAB
  行以 `crop.box.y..y1` 为权威行界（不做空白行切分；kNumber 等无几何行排除在
  all_cropped/切分之外，仅保留零高占位 MeasureRow）；行页框 x 先按逐行 header/
  signature/TAB 谱号切线裁，再与 measure 列相交，从 `crop.image` 切出 `MeasureRow.image`
  （即使 `keep_crop_sub_images=false` 也填，保证 measure 读去外来墨迹的行）；`row.lines`
  相对行图；`row.local_box` 相对 `measure.image`。legacy 1 staff+TAB 路径保持不变
  （`MeasureCrop.rows` 为空、用页图裁 `staff_image/tab_image`）。
- `staff_frame_offset` 恒返回 `staff_local_box` 左上角（T15 起多 staff 也用目标 staff 行
  子图/裁片帧，不再对多行返回 `{0,0}`）；`staff_page_x`/`tab_*` 同源。`MeasureRow.local_box`
  是行框相对 `measure.image` 的位置。
- **A4 坐标/投影**：`skeleton::measure_crop_input(crop)` 显式投影（`MeasureInput`）只含 measure
  契约字段（`box/image/.../rows/glyph_exclusions/time_*/multi_rest_count`，不含页面视图）；
  `measure_neighbor(left, right)` 给相邻对几何（同 page/system、gap、纵向重叠、较小高度），
  measure 跨小节补检不读 `crop.page/system/box`；`staff_frame_offset/staff_page_x` 与
  `tab_page_frame/tab_page_x` 是 assemble 事件 x 与 review 标注的单源（多 staff 行=裁片帧，
  单行=staff 子图帧；TAB 宽按 tab_image→tab_local_box→crop.image）。多 staff 行判定为
  kind=staff、lines≥2 且 `local_box` 或 `image` 非空（`keep_crop_sub_images=false` 时
  `row.image` 为空、仅 `local_box`，仍按多行）。
- `MeasureCrop.glyph_exclusions`：系统内已识别、但没有从裁片里切掉的字形 bbox（如行末 courtesy 拍号），
  相对 `measure.image`；measure 层检测（休止/符头/符干/横梁）跳过这些像素。系统内换调/换谱号/换拍号
  已在骨架层从小节左缘切掉（见 §3.2），不再进 `glyph_exclusions`。多行 T16 行读取时
  glyph_exclusions 由调用方按 `row.local_box` 平移到行帧。
- 裁片：切分框先**横向裁掉左右边界装饰**（小节线；反复记号按 `marks` 边界类型补足圆点宽度），
  再**纵向**外扩 `crop_margin_deg=0.5`、横向不外扩；系统首格 x0 提到 header 右缘
  （`header_clipped=true`）；裁片超 `max_crop_px` 只 warning（M2 不缩放）。
  边界装饰裁切口径：像素法从边缘向内搜 `boundary_trim_search_deg=1.6` deg 内的墨迹，
  只有"装饰墨迹 + ≥0.25deg 空白间隔"才裁（内容紧贴边界时宁可不裁）；反复记号（宽度超窗）
  按 `BarlineMark` 类型把裁切量补到 `marks.repeat_dot_reach_deg + 0.8` deg。
header 已裁过的系统首格（`box_index==0 && header_clipped`）**跳过左缘装饰裁切**：左缘是 header 右缘、
不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉（hanabi 视频帧实测）。
- header 整格切线被 TAB 带挡列时退回**只切 staff 行**：staff 切线提案放宽到“左侧 header 字形串右缘”
  （`RowHeader.header_string_right`，含未识别出字形框的调号/拍号），仍只落在空白列；TAB 行不动。
- **staff/TAB 分隔行**（`find_blank_split`）：判断“整行无墨”时忽略最左/最右各 5px（边缘小节线），
  并忽略**贯穿间隙 ≥70% 行的竖直结构**（小节线/反复线，含 V 帧里被 p80-60 阈当墨迹的浅灰小节线）；
  符干/符梁只穿过间隙一段，仍按墨迹，避免从符干中间切。
- **TAB 谱号裁切**：系统首格 TAB 行左缘的竖排 “TAB” 字样（`tab_clef_cut_x`：列投影 + 纵向跨度
  ≥2×弦距 + 宽度闸）裁到谱号右缘，measure 只读品数；切分失败时也建 `tab_box/tab_image` 供 measure 用。
- **系统内签名字形裁切**：逐小节左缘检测到的换调/换谱号/换拍号字形（§3.2）优先整格左移（切线必须在
  staff+TAB 带都无墨的空白列）；整格切不动时**只切 staff 行**（签名只在 staff 带，TAB 行保持原样，
  避免切掉 TAB 字样/首音数字），切不动就保留并记 `signature_crop_unsafe`。header 整格切线被 TAB 带
  墨迹挡住时同样退回只切 staff 行（不再直接记 `header_cut_unsafe`）。`MeasureCrop.box` 是裁片框
  （= `crop.image` 左上角），逐行实际左缘看 `rows[].box` / `staff_local_box`。
- 同一输入重复运行，`skeleton.json` 与 `measure_*.crop.png` 必须逐字节一致（已实测）。

## 3. 检测流水线（src/skeleton/）

| 文件 | 职责 | 关键判据（单位：deg=五线间距 px） |
|---|---|---|
| `system/preprocess.cpp` | 灰度、自适应阈值、行 run、墨迹跨度 | p80-60 阈值（60..200）；线行 = 行覆盖 >0.60 **且** 最长水平连续暗段 ≥0.5×该行墨迹跨度（连续性是与采样尺度无关的线判据，避免把高分辨率下的斜梁横切行当谱线）；行组厚 ≤max(6, 2.5×q1 gap) |
| `api/page.cpp` | 页级 system 消费 | 只消费 purify `systems[]`（band/deg/rows 直接用；±2 px 行线精修见 §3.3）；不做整页行检测/配对；页面 `systems` 为空记 `skeleton_systems_missing` 并跳过 |
| `measure_split/measure_split.cpp` | 系统内小节切分 | 连续暗列 → run（与 marks 共用 `internal/barline_evidence` 的扫描/细线过滤/聚簇/圆点连通域）；run 间距 ≤1.5deg 合并成一条小节线；TAB 带贯穿 ≥0.75，TAB 无内部竖线时回落五线带（≥0.90）；反复线簇合并；首末装饰线剔除；多小节休止粗条不切；右缘补线以系统自身竖线证据右端（两带 run 的 max(last)，含被 thin 过滤删掉但覆盖/core 已过的 ≥2px staff run）为基，不取整页内容框右端 |
| `meta/measure_signatures.cpp` | 逐小节左缘签名（调/谱/拍号）字形与裁切输入 | 复用 header 字形窗/几何闸：谱号必须 F 谱号点对、调号按竖笔组、拍号数字模板分 ≥0.8；只出能过闸的字形，判不准不裁（§3.2） |
| `meta/meta.cpp` | 系统 header：谱号/调号/拍号 + header 右缘；系统内拍号变更事件 | header 字形窗 10.5deg；低音谱号宽 1.2–3.2deg、高 ≥3.3deg + 右侧圆点；调号竖笔组高 1.8–3.0deg；拍号 0–9 产品空间 BLSME 数字库（无旧模板 fallback，见 §3.1）；只在 explicit 且值变化时记变化（缺印≠变化） |
| `system/marks.cpp` | P0 结构记号 | 小节线覆盖 ≥0.85 五线带（与 split 共用 `internal/barline_evidence`；带/覆盖含等号/列间隙/簇间距/圆点窗为显式参数）、成对细线间距/粗细分类；反复 `|:`/`:|` 圆点在第 2/3 间；`xN` 文字模板（高 0.45–1.80deg）；ending 括号（宽 ≥5deg、离谱顶 ≥1.2deg、端点钩）；navigation 只记录、低置信只 warning。**边界归属**：`|:` 在分格边界时归**右侧格左缘**（`side=start`），`:|` 归**本格右缘**（`side=end`）；左缘与右缘用独立槽位，避免被同格普通单线覆盖 |
| `system/printed_chain.cpp` | 印刷号链 + 多小节计数 | 位置带 0.35–3.0deg、锚定 ≤0.5deg；系统首格弱锚定先按“号底边 gap 与同系统已读号中位值最接近”选、再按模板分（只有首格有号时才退回纯模板分），避免谱面上方标题/文字碎片读成的假数字抢号；**字号带 P/V 共用**：数字高/deg ∈ [0.60,1.00]（页级 cut；浅灰兜底 0.35–1.40，见下；长宽比/面积/模板分闸不变）；多位合并 0.6deg；计数大字 1.4–3.2deg、模板分 ≥0.45；V 仅保留局部灰度/粘连拆分等成像域参数；休止粗条扫描**包含谱线行**（粗条常压在线上，单根线只有 1 行会被厚度闸挡掉） |
| `crop/crop.cpp` | 小节裁片框、边界装饰裁切、header 裁除 | 横向裁边界（像素搜索 + BarlineMark 补足反复记号宽度）；纵向先按墨迹团把超高音符/符梁扩进框内（上下各 <=12 deg，允许 <=6 行空白），再外扩 `crop_margin_deg` |
| `api.cpp` | 编排、全局 meta、号链校验、dump | 号链：`printed == prev_printed + prev_multi_rest` 否则 `printed_chain_broken`；multi_rest_count 来自计数大字；`BarlineMark` 按 (measure,side,kind) 稳定排序去重；反复栈配对，不配对 → `repeat_unclosed` warning（不失败） |

人工审核图不在 skeleton 层：CLI 按阶段统一写 `page_XXX.<stage>.review.png`（见 manual_review_spec）。

**legacy 整页系统检测已删除**：原 `system/lines.cpp` 的 `find_systems`（五线组+TAB 组配对）不再
存在，也没有回退开关；`SkeletonOptions.systems_from_purify` 字段已删除。`system/preprocess.cpp`
（`to_gray`/`flatten_illumination`/`adaptive_cut`/`line_runs`/`ink_extents`）与 `api/row_detect.cpp`
（V 行兜底 `detect_spurious_tolerant_row`、排序 key 过滤/排序）是保留的共享代码。原
`system/lines/{staff,tab,layout}.cpp` 已无生产调用（仅剩旧 `tab_spacing_test`），待后续清理。

**B2 barline 证据同源（`internal/barline_evidence.*`）**：`measure_split` 与 `system/marks/barlines`
共用一份竖线扫描（列投影 → run → 存在宽线时滤细线）、聚簇与反复圆点 8 邻域连通域计数；
两者差异只通过 `BarScanSpec`、圆点窗口与 `RepeatDotRowFrame` 显式承载：split 严格覆盖 `>`、
单 staff 深墨比 0.55、圆点整像素 reach 与相对圆整带顶的行；marks 覆盖 `>=`、
`bar_column_merge_deg` 列间隙、`repeat_gap_deg` 簇间距、不滤细线、圆点左右各内缩 1 列与
未圆整 `staff_top` 的页面绝对行。默认阈值/判定/JSON 不变；split 仍优先 TAB 带而 marks 只读
五线带（带/阈值差异保留，不合并）。purify `row` 的重复 barline 检测不在本层，未动。

**V header 兜底（`meta.cpp`/`crop.cpp`）**：V 帧左侧可能被 UI 水印挡住、系统首格检出 `clef_not_found`；
此时 header 并串法允许"第一个墨迹块"作为起点（仅 V），header 右缘再按五线+TAB 带内跳过横线的
空白列吸附（最多回退 28px；起点已是空白列则不动），保证调号/拍号被裁掉又不切到首个音符。
V 的 header 窗口放宽到 13deg、墨带 pad 至少 1.2deg（拍号 4/4 上下叠、比谱表高，旧 10.5deg 窗口会把它
截在 window 外）；实测 hanabi 系统首格的时间拍号被裁掉、首音完整。

**印刷号/多小节计数浅灰兜底（`printed_number.cpp` / `number_tokens.cpp` / `printed_count.cpp`）**：
视频截图里小节号/计数大字可能是浅灰（比页级 p80−60 阈值浅），页级阈值一个都读不出时：
- **号链**：仅当整行一个号都读不出，才用号行带内背景 p90−16 作局部阈值（上限 240，
  且须 ≥ 页级 cut+8）重扫；只补 `printed==0` 的格，已有读数不替换。浅灰兜底里把最终字号闸
  放宽为 0.35–1.40deg（V 号实测 20–21px，deg=17 时约 1.18–1.24deg；上限取计数大字最小字高
  `Count::digit_min_height_deg`，低于它的字形不可能是计数大字）；几何/模板分/号链校验不变。
- 限制：V 的号仍可能因字号/定位差异漏读（yuai 只读到部分系统）；浅灰粗条/计数大字的
  识别尚未接入，多小节休止的 `multi_rest_count` 在 V 上暂不可靠。判不准保持 0，不硬猜。

### 3.1 拍号变更事件（系统内 + courtesy）

- 系统**首格**的拍号由 header 负责（含换行重印）；header 没读出行时才补扫首格（可向左进入 header 裁除区）。
- 其余每格起点扫 `[box.x, box.x+min(6deg, 宽/3)]`：split 字形几何 + 上下数字模板，**两半都过阈值**才产出事件；
  模板分低于 `header.change_digit_accept` 丢弃（宁缺勿滥），判不准不硬判。
- 系统末 `[末格右缘 − 4deg, 末格右缘]` 的 courtesy 拍号记 `source=courtesy`，只作提示、不改本系统。
- 多位数字（12/8）支持：先按列间隙拆 1–2 位；笔画相连时取中部墨量最少列切分；几何放宽到宽 ≤3.5deg、高 ≤5.5deg。
- 拍号数字匹配用产品空间 **BLSME 数字库**（`system/timesig_digits`：BLSME 五字体 timeSig0–9 均值原型，
  16×24 产品画布，每数字 K=2，候选 0=proposal）：10 个 proposal 打分选最佳数字 → 只验证该数字的 K 个候选，
  verify 分 ≥ `marks.beat_type_digit_accept` 才接受；**无旧 beat_type/备选字体模板 fallback**。多位数字的
  每个 run 须 ≥ `header.timesig_half_min_width_deg`（1px 碎片不再拆出假数字）。印刷号仍用 text 模板与
  计数软模板（`common::GlyphTemplate`/`decode_glyph_template`，16×24）；拍号 BLSME 库不走该编码。
- 输出：`meta.time_sig_events[] = {measure, page, system, row_index, box, beats, beat_type, source, confidence}`；
  跨行按 (measure, 值, x±0.4deg) 去重，同格不同值记 `time_signature_row_conflict`。
- 合理性闸：分母只接受 2/4/8/16/32、分子 1–32，其余视为噪声字形误配。
- **逐小节传播（T3）**：优先级 = header（系统首格）> 变更事件（同格多条取最高 confidence）> 继承上一格；
  未知保持 0。结果写 `measures[].time = {beats, beat_type, source}`，
  `source = header | change | courtesy | inherit`；`meta.time_signatures` 由传播结果重建为“首值 + 值变化点”。
  同一小节 header 与事件冲突记 `time_signature_header_conflict` / `time_signature_courtesy_conflict`
  （header 胜），同格事件互相冲突记 `time_signature_event_conflict`。

**灰度归一（`system/preprocess.cpp::to_gray`）**：谱线/小节线必须是黑色（低亮度且近中性）。转灰度时按 RGB
色度归一：`max(R,G,B)-min(R,G,B) > 8` 的彩色像素按亮度二值化（亮→纸白、暗→墨黑），使彩色 UI 叠色
（黄色小节高亮、青/蓝播放头、蓝进度条）不会参与"暗列/暗行"判定——播放头不会被当成小节线切分小节，
黄色高亮下的暗色谱线恢复为墨；近中性像素（纸/墨/灰线/抗锯齿）保持原灰度。

### 3.2 逐小节签名字形与裁切

- header（系统首格）的谱号/调号/拍号字形框由 `meta.cpp` 记录在 `RowHeader.clef_box/key_box/time_box`；
- 系统内**每个小节**的左缘窗口（6deg 内）再扫一遍：格首小节线列跳过；F 谱号必须右侧点对 ≥2；
  调号按竖笔组 ♯/♭ 计入；拍号必须几何过闸且数字模板分 ≥ `header.change_digit_accept`；
- 只认严格可读的字形，几何像但读数不过闸的一律不裁（宁可不裁也不切内容）；
- F 谱号的冒号点对算谱号字形的一部分：`RowHeader.clef_box`/`clef_key_right` 和
  `SignatureGlyph.box` 都包到点对右缘，header/签名切线落在点对之后，不会把谱号与冒号拆开；
- V 视频尺度几何：谱号高度下限统一使用 `clef_min_height_deg`（不再有 ×0.88 分支；帧压缩把 F 谱号压到 ≈3.29deg，调阈值时必须回归 V）；
  冒号两点糊成一个高块时按一对点计（高度 ≤1.8×`clef_dot_max_deg` 且宽度不变）；
- “谱号+冒号+调号”被列投影粘成一段超宽列段时，header 会在该列段内找面积最大的
  “谱号实体块”当谱号（调号簇各字形是细笔画，不会被选中）；
- 粘连调号簇（视频帧 4 个升号连成一段，宽/高像拍号）在逐小节扫描里按连通域或竖笔分布拆回：
  只认横向并排（拍号数字是上下叠、中心 x 重合→否决），簇命中即可裁切；读不准时
  `fifths=0`（review 画 `K?`），不硬猜调；
- 调号只在小节**系统内变更/重印位置**检测并裁切。印谱里调号一般只在系统首格（header 后）
  出现；系统内临时换调的印法本层暂不识别（记已知边界，不猜）。音符前的临时升降号
  （和弦/#、♭）形状与调号相同，判据是“右侧 4deg 内存在同一线/间中心高度的符头”→ 当临时号，
  不按调号裁；调号簇若与谱号框重叠（谱号冒号碎片）也丢弃；
- V 视频帧拍号数字模板常读不出：系统首格的拍号用列投影结构兜底——上半、下半各一个数字块、
  中心 x 对齐、中间有横向空白缝；结构确认后按拍号裁切，`beats/beat_type=0`（review 画 `T?`），
  不猜拍数；
- 签名切线先向右找第一条“除谱线外无墨”的空白列再向左吸附（`next_blank_column`）：
  斜体字形/检测窗口截断会让 item 右缘小于真实墨迹右缘，只向左搜索会切进字里；
- 签名裁切对旧单行路径（`system.rows` 为空、只有 staff_lines）同样生效；
- 检测结果写 `meta.signature_glyphs[] = {measure, page, system, row_index, kind, box,
clef|fifths|beats+beat_type, confidence}`，同时用于裁切与 review。显式读到的换调/换谱号
会补进 `meta.clef_changes/key_changes`（与 header 变更按 measure 合并、去重连续同值）。
谱号枚举 T20 起为 `kBass`/`kTreble`/`kUnknown`：高谱号（G 谱号）在独立“高谱号带”
（半高 `clef_max_height_deg/2 + band_pad_deg`）用 T02 soft NCC 原型（2 treble + 2 bass，
观测墨浓度 `1-gray/255`，谱线 mask 排除线行）分类；仅 top=treble 且
score ≥ `clef_match_accept`(0.40)、margin ≥ `clef_match_min_margin`(0.30) 才写
`kTreble` + `clef_explicit=true`，否则保留原 warning 与 `kUnknown`（模糊不猜）。候选高度不设上限
（`clef_max_height_deg` 只用于高谱号带半高；宽度下限/上限与高度下限仍是几何门）：Hello guitar
treble-8 簇（G 谱号+八度 8，实测 2.70×8.27deg，score .427/margin .350）也写 `kTreble`。多 staff
系统逐行用自身线距中位数（首行沿用 purify `system.deg`）；F 圆点对/谱号几何仍为 bass
主路径，treble 候选返回未确认时保留原 `clef_not_found`/`clef_dots_missing`。T20 坐标/
阈值/证据见 `docs/archive/reports/20261223_t20_treble.md`。调号只能给出 `fifths`，`key_major`
默认 `true` 但**没有调式证据，不猜关系大小调**（limitation，待可靠调式/音符证据再修）；
V 谱号高度下限统一取 `clef_min_height_deg`，无 ×0.88 分支。

**T20 结构修复（T25 同期）**：F 路径即使已返回 `kBass`，高谱号带 soft NCC 仍参与判定；
treble 过门且被确认时**覆盖假 bass**（旧行为下 Hello 页的调号墨迹块被 F 路径数成 3 个
圆点而误判 bass）。**不新增阈值/constexpr**；回归 `treble_clef_test` “treble 后的点状
墨迹…” case。Hello page-01 当前逐行：vocal/trumpet/alto_sax/keys-top/piano-top =
`kTreble`，trombone/keys-bottom/piano-bottom/bass = `kBass`；**guitar 也为 `kTreble`**
（treble-8 不单独过滤 8：放宽接受门并移除候选高度上限后，8 所在簇 score .427/margin .350
过门，key=-2、time=4/4）。该修复改变的是逐行 header 生效谱号，
T15 目标选择/`meta.tracks`/写层消费随之更新；详见 T25 报告
`docs/archive/reports/20261223_t25_writer_twostaff.md`。

**调号/换调（T21，2026-12-23）**：header 与系统内 mid-measure 调号段共用
`classify_key_glyph` + `resolve_key_sequence`（`src/skeleton/meta/key_match.cpp`）：
- 候选列 run 紧框只提供字形中心；T01 `sharp/flat/natural` 原型按
  `width_deg/height_deg × deg` **等比缩放**并缓存（`clef_acc_binary_prototypes_for_deg`），
  不再重采样到 run w×h；在 band 内按中心取同尺寸 ROI，模板谱线行墨迹先清零，再做
  **binary F1（1px 容差）**；3 类全原型取 max 得 top/second/margin；过门
  `key_match_accept=0.80`、`key_match_min_margin=0.03`、`key_match_min_width_deg=0.45`
  （T01 合法最窄 ♮ 原型 0.668deg×0.70≈0.468；纯符干 0.21–0.35deg 被宽度门排除）。
- 已确认的 ♯/♭ 计入 fifths 并入 `key_box`/`key_right`；确认后遇不过门的字形（符干/符梁
  等正文）**立即断链**，不再扩 `key_box`/`header_right`；尚无确认调号且有笔画候选时仅保留
  旧 header 切线兜底并记 `key_region_uncertain`（message 说明未匹配 sharp/flat/natural
  原型），不猜 fifths。旧实现把首音符干（单竖笔）当第 3 枚 ♭，是 night_dancer m73/m76 与
  tenshi 10 处额外 `key_changes` 的根因。
- 序列语义：`♯` 已见 ♭ / `♭` 已见 ♯ / |fifths|>7 或混合 → unknown（`key_uncertain`）；
  `♮` 抵消一个已有升降号，当前 0 时的 ♮ 视为取消旧调的开头（忽略），之后的新 ♯/♭ 计数；
  仅 ♮ 或 ♮+新号且到 0 → **已知 `fifths=0`**（`key_explicit=true`，不是 unknown≠0）；
  空序列 → unknown。`key_major` 仍恒 true（无调式证据，不猜关系大小调）。
- mid-measure 同分类器，确认字形产出已知 `kKey` glyph `confidence=1.0`（含 `fifths=0`）；
  宽簇/混合/超上限仅 `confidence=0.4`（unknown，仅裁切，不记 change）。T23 以
  `confidence>=0.5` 为 known 门（1.0 已知 / 0.4 未知）；全局 `meta.key_changes` 为纯 change
  （初始声明不算），T21 新增阈值 C4 登记见 `calibration_registry.md`（T24 重建）。
- 验证结果（lead 2026-12-23 22:18 回填）：night_dancer/tenshi `key_changes` 已为 `[]`、
  与 T30 truth 一致；`go_go_maniac` 的“首音临时号不进调号”守门实测反而使初始调号 -4→+2、
  key_changes 27→18 并破坏 3 个合成测试，**已回退**；当前 go_go 初始 -4、仍残留 27 条
  `key_changes`（含 -5/-3/+3 假读，且与 truth 8 条真实换调之间有显示格索引偏移），记为
  已知 residual，不隐藏/不当作通过。`p12` system4（旧深擦线回退已删，本轮未重跑）读数可能只到 -1，
  非 truth 硬门（p12 e2e 正常）；无调号印刷保持 unknown、不推断 C/Am；仅取消部分旧号的
  ♮ 记法会读成 0 而非保留调（限制见 `20261223_t21_key.md` §6）。最终 skeleton **45 cases /
  711 assertions**、assemble **65 cases / 1127 assertions**、truth **5/5**。

**擦线改为实际墨迹上下沿 + 逐像素纯线擦除（2026-12-25 CP8 收尾）**：删除旧固定 pad 方案
（`kLineRowPadPx`、`ink_band(..., erase_pad/erase_wide_rows)`、`kClefLineEraseRadiusDeg`、
`kHeaderClefFallbackEraseDeg`/`kFallbackClefMinHeightDeg` 深擦线回退、rest 的
`kLineRowPadPx` 循环与宽行 fallback、crop/api 的 `center±2` 硬编码）。
- **数据模型**：`InkBand` 存逐像素 `erased`（1=纯线像素被清零）+ `line_spans`（实际线带
  几何行，页面绝对坐标）；`LineInkMask` 给独立 ROI 同口径 mask。不再有整行 `erased_rows`。
  字形模板 mask 逐像素复用 `band.erased`（`classify_key_glyph`、`score_clef_candidate`）。
- **真实上下沿**：`line_ink_spans` 先按行 `gray<cut` 墨总量（≥50% 峰、触带边或覆盖≥80%
  带宽）求连续行；若本带内某线无深墨核心、binary 无有效行，或 binary 上下沿外仍有
  ≥10% 带宽深墨（binary 只抓核心行、漏灰度 halo），整组改用 `gray_line_span`：行中位
  灰度暗度、相对像素阈值(2/5 峰)覆盖、离中心最近显著行向上下扩展到覆盖 0.75–1.3× seed
  的连续行。`line_ink_mask` 再把与线带相邻且行覆盖≥80% 带宽的深墨行并入几何范围。
  判断全部用带宽比例/线距比例（seed 容差 0.1·deg）/实测厚度，无固定 px 分界。
- **逐像素纯线判据（`line_ink_mask`）**：对本带内每条深墨线，统计各列在线带行范围内的
  `gray<cut` 像素数；线厚取正 thickness 的中位实测（不是固定 1/2/3 行）。某一列若
  ①有墨越出线带邻接行（竖直符干/斜笔/符头等字形）或 ②本列墨厚 > 实测线厚，则整列保留
  （字形覆盖）；否则该列在线带内的深墨像素判为纯线并清零。线本身没有深墨的列（浅灰线
  只有 >cut 灰度）不擦任何深色像素。
- **字形几何/模板保留**：`InkBand::at_without_line_rows` 提供“线带几何行视为空”的旧口径
  视图，仅用于需要断线几何的消费者：key cluster 竖笔分解/`glyph_components`/`column_runs`/
  `glyph_strokes`、tight-head 形状门、拍号 split/模板、header 切线/空白列。clef T02/key
  模板使用 `erased` 逐像素 mask + 保留字形像素的 band。这样 Hello 的 4–5 行厚 halo 不再
  把 clef/key/time 笔画整行切断；V hanabi 密集 header 不会因保留线墨把相邻字形粘起来。
- **V 5♯ 簇相对过滤**：完整擦线后个别列露出 2px(.12deg)碎片；`decompose_sharp_cluster`
  在簇内按中位笔宽过滤 <0.75× 中位的碎片（真竖笔 .13–.21deg 同簇粗细相近），不提高旧
  绝对 `key_cluster_stem_min_width_deg`（保住 go_go/parade 真 2px 笔）。
- **tight-head merge gap**：由 ROI `line_spans` 实际线带连续行数给出；形状门用 line-free
  几何视图（纯线擦除保留字形连通，但 old 口径需要断线 head-like 判别）。实测恢复了
  P 的 `aitsura`/`doukoukai`/`seiza`/`tenkyuu` 临时号误入调号回归。
- **切线/空白列行几何**：`line_geometry_rows(height, lines, spans)` 取实际线带上下沿与线中心
  实测容差（0.1 线距）行并集；局部纸底起伏会让整页线只在部分列达到 cut，`line_ink_spans`
  求不出时仍须把已知线中心附近视为谱线，否则 `safe_header_cut` 找不到空白列、首格会把
  clef 连同 header 带入 staff 检测（多出 hollow 符头）。仅用于切线/空白列几何，不改擦线
  或字形 mask；`crop.cpp`/`measure_cell.cpp`/`measure_cell_rows.cpp` 使用该并集。
- `rest_candidates.cpp` 的 `actual_line_rows` 仍按二进制行实际总量/触边/80% 带宽整行擦；
  skeleton 侧逐像素纯线擦除由 `src/skeleton/system/line_ink.cpp` 承载。阈值/证据见
  `docs/reports/20261225_line_ink_erasure.md`。

### 3.3 消费 purify systems[]（唯一系统来源）

- skeleton 只消费 `PurifiedSet.systems[]`（按虚拟页升序、每页完整系统组），不再做整页行检测/
  系统配对，也没有页像素 legacy 回退：直接用 purify 的 `band/deg/rows`：
  `SystemLayout.band` 逐值等于 purify band（当前净化页坐标；restack 时是重排页），
  `rows[].kind/lines` 顺序取自 `ScoreSystem.rows`（已按声明排序）；小节切分、header 裁切、
  印刷号、计数大字仍走 skeleton 现有逻辑。
- 某页无系统（如调用方未开启 purify 系统行识别）：该页记 `skeleton_systems_missing`
  （message 含 0 起 page index 与 `page skipped`）并跳过，不产出系统、
  不回退、不猜；其它页有 systems 时继续构建，所有页都空时 `build_skeleton` 返回
  `E_SKELETON_FAILED` 且 Error 消息拼入该 warning。
- `polish_system_lines=true`（默认）：在 band 内对每条行线做 ±2 px 墨迹行精修，只更新
  `rows[].lines`（并同步 `SystemCore.staff_lines/tab_lines`），不改 band/index/deg；
  找不到墨迹行时保留 purify 线位并记一次 `line_polish_failed`。
- `layout_rows`（legacy 单 pattern/旧 flat rows 投影）与 `systems[].rows` 不一致时记
  `layout_conflict`，以 purify 为准；多 pattern CLI 不再传 `layout_rows`（T15/T19B），由
  T13 的 per-system pattern 绑定/匹配保证真源，不产生伪冲突。
- **T14 `shared_barlines` 接入小节切分（T15）**：`ConsumedSystem.shared_barlines` 拷贝自
  purify `ScoreSystem.shared_barlines`（内部共享小节线 x，升序；不含最左起始线/brace）。
  `ensure_plan_boxes` 先检测系统 header，将 `shared_barlines` 中 `x <= header.max_header_right()`
  的项丢弃（header 区内的拍号/谱号竖笔可能被 ownership 误判；Hello page-01 的 4/4 竖笔
  513 在 header_right=541 内被丢弃），其余补入 `find_measure_boxes` 的整带竖线 run 集合
  （已有 scan run 在 `bar_cluster_gap_deg*deg` 容差内覆盖的 x 不重复；无起始 run 时以 x0
  补左界，header 切分再裁）。Hello page-01：起始 run 360..363 + 共享 730,1094,1498,1831,
  2202,2544,2950,3317 → 9 个分界 → **8 个显示格**；legacy/空列表逐位保持旧扫描。
  `detect_structure_marks` 的 barline/反复证据仍走自身五线带扫描，尚未消费 shared 列表。
- **T14 RowCrop 消费**：见 §2（多行 `MeasureRow.image` 来自 per-row owned crop；`kNumber`
  无 crop 仅零高占位）；legacy 1staff(+TAB) 不进入 ownership，行为不变。
- V 行模式页的容错行兜底（`api/recover.cpp`）保留：只在已有 purify systems 的空档里用
  `detect_spurious_tolerant_row` 补回带跨帧合并证据的行，补回行 `from_purify=false` 并记
  `system_row_recovered`；页面 systems 为空时不跑兜底。

## 4. SkeletonOptions / 阈值配置与失败语义

```cpp
inline constexpr int kStaffLineCount = 5;  // 五线谱固定 5 线；不是配置项

struct SkeletonThresholds {   // 8 组阈值；仅 common/lines/split/crop 对外可配
    CommonThresholds common;  // 圆点/多位数合并（split/marks/printed/count 共用）
    LinesThresholds lines;    // 五线/TAB 组配对
    SplitThresholds split;    // 小节切分
    CropThresholds crop;      // 裁片
    HeaderThresholds header;  // 谱号/调号/拍号：内部算法常量
    MarksThresholds marks;    // 小节线/反复/xN/ending/navigation：内部算法常量
    PrintedThresholds printed;// 印刷号：内部算法常量
    CountThresholds count;    // 多小节休止计数：内部算法常量
};
struct SkeletonOptions {
    int max_pages = 64;             // 配置项
    int max_measures = 4096;        // 配置项
    bool system_sort_printed = false;  // 运行期：旧滚动 V 跨页按印刷号整批排序
    std::vector<RowKind> layout_rows;  // 运行期：已知垂直结构（仅 layout_conflict 检查）
    int string_count_hint{0};          // 运行期：无 TAB 谱面的弦数提示（来自 recognition/--strings）
    bool keep_crop_sub_images = true;  // 运行期；不对应 TOML 键
    int window_pages{2};               // 运行期：系统批入口的虚拟页窗口（0=整批）；CLI 按系统窗口切片
    purify::PurifyClass input_class{purify::PurifyClass::kP}; // 运行期：输入域
    bool polish_system_lines = true;   // 运行期；不对应 TOML 键
    SkeletonThresholds thresholds;     // 未配置的组使用层内默认常量
};
```

- 配置面只保留 24 键：`[skeleton]` 的 `max_pages/max_measures`，以及
  `[skeleton.common]`/`.lines`/`.split`/`.crop` 的布局/切分/裁片策略。
- `string_count_hint` 是运行期提示（CLI 由 recognition 的 `string_count` 透传；无 TAB 的
  fretted 乐器需要弦数提示）；不来自 TOML，也不参与阈值/默认值三方表。
- `window_pages`/`input_class`/`system_sort_printed` 是运行期选项（系统批入口窗口与旧 V
  整批排序）：不对应 TOML 键，也不参与配置键数；`build_skeleton` 从 `PurifiedSet.report.cls`
  覆盖 `input_class`。T3 起 CLI 使用 `--window-systems`（默认 8、合法 1–16、按整页系统组原子收窗）；
  `window_pages` 只保留 `build_skeleton(span<systems>)` 等 API 入口，`system_sort_printed=true` 时整批单窗。
- `header`/`marks`/`printed`/`count` 的几何、模板分、形状带是检测器内部常量（4 组共 113 字段：
  header 49（T20/T21 treble/key 门 + CP5-B 16 个真实数据 key-head/time 门）+ marks 33 +
  printed 17 + count 14），
  默认值在 `include/aiaomr/skeleton/api.hpp`，不再从 TOML 覆盖；在
  `tools/check_config_defaults_lib/exemptions.py` 显式豁免并校验结构/字段数（C4 registry 已登记
  全部 120 阈值字段），不是遗漏的配置项。
- 五线谱固定 5 条谱线（`kStaffLineCount`）；TAB 行数由输入决定，不在这里配置。
- V 的差异只保留在 purify 的额外净化；skeleton 不再有 `video_scale` 分支。
- `load_options`：`[skeleton.<module>]` 子段优先，旧扁平 `[skeleton]` 同名键 fallback；
  缺键回退默认；未知键/坏类型/非 table 段返回 `E_CONFIG_ERROR`（本层 loader 是唯一键清单与
  校验器，CLI 不再维护第二份 schema）；`max_pages`/`max_measures` 由 CLI 合并配置。

**可配阈值默认值**（与 `include/aiaomr/skeleton/api.hpp`、`configs/skeleton.toml` 三方一致，
由 `tools/check_config_defaults.py` 校验；`max_pages`/`max_measures` 见上方结构体默认值）：

#### `[skeleton.common]` —— 反复圆点 / 多位数合并

| 键 | 默认值 | 说明 |
|---|---|---|
| `repeat_dot_max_deg` | `0.8` | 反复圆点外接框长边上限（deg） |
| `repeat_dot_min_area_deg2` | `0.015` | 圆点连通域面积下限（deg²） |
| `repeat_dot_reach_deg` | `1.2` | 圆点相对小节线簇的搜索半径（deg） |
| `repeat_dot_row_tol_deg` | `0.4` | 圆点中心到 1.5/2.5deg 行的容差（deg） |
| `merge_gap_deg` | `0.60` | 多位数合并：水平间隙（deg） |
| `merge_dy_deg` | `0.15` | 多位数合并：底边差（deg） |
| `merge_dh_ratio` | `0.10` | 多位数合并：字高差比例 |

#### `[skeleton.lines]` —— 五线组 + TAB 组配对

| 键 | 默认值 | 说明 |
|---|---|---|
| `line_spacing_tol` | `0.25` | 等间距容差（相对中位间距） |
| `tab_spacing_ratio` | `1.2` | TAB 弦间距 / 五线间距下限 |
| `tab_gap_min_deg` | `2.0` | 五线末线到 TAB 首线的间距下限（deg） |
| `tab_gap_max_deg` | `20.0` | 同上上限（deg） |

#### `[skeleton.split]` —— 系统内小节切分

| 键 | 默认值 | 说明 |
|---|---|---|
| `staff_bar_coverage` | `0.90` | 五线带竖线贯穿率下限（0..1） |
| `tab_bar_coverage` | `0.75` | TAB 带竖线贯穿率下限（0..1） |
| `bar_cluster_gap_deg` | `1.5` | 同一小节线多根竖线的合并间距（deg） |
| `min_measure_width_deg` | `0.15` | 最小小节框宽（deg） |
| `interior_margin_deg` | `0.25` | 剔除系统首尾竖线的内缩量（deg） |
| `tab_band_trusted_deg` | `2.5` | TAB 带可信的最小高度（deg） |
| `edge_gap_deg` | `5.0` | 所选带终点距系统右端超过该值时补线（deg） |
| `edge_take_deg` | `3.5` | 补线：另一带贴系统右端的容差（deg，±窗口） |
| `edge_clear_deg` | `2.0` | 补线：与已选末条线的净距（deg） |

右缘补线的“右缘”基准是**该系统自身竖线证据的右端**（staff/tab 两带 run 的 `max(last)`），
不是整页内容框右端（`page width`）：页面右侧因噪声/裁白边多出的留白不会把真右小节线挤出
`edge_take_deg` 窗口（task-94：V σ15 page 宽 2494→2550 时仍补回 TAB 带缺的右端小节线）。
候选 run 须落在 `[系统右端 − edge_take_deg, 系统右端 + edge_take_deg]` 且与已选末线净距
> `edge_clear_deg`；两带都没有 run 时退回整页内容框右端（`runs.size()<2` 原样返回，不新增框）。
该基准只改变几何锚点，不新增阈值/px 常数/单元特判。

细右缘候选（task-100）：staff 带 thin 过滤的 3px 门是“同带存在更宽 run 时删掉更窄的列 run”
（视频 UI 1px 细竖线防误切）。对比度/缩放会让真末小节线只有 2 列通过 `staff_bar_coverage`
与 `core`（<0.55·cut）门，整条 run 宽 2 被 thin 过滤删掉；TAB 带又没有右端线时，右缘补线的
`other` 带没有候选，末格仍会丢（V contrast-0.90×0.70、dpi-200×1.40 的 sys7/sys11，deg≈16–20）。
因此 `split_staff_band_runs` 复刻同一 thin 过滤时，把“覆盖+core 均已通过、仅 `width < thin 门`
被删”的 **≥2px** run 单独保留为右缘补线候选（追加进可选输出，不进入普通 run 列表、不参与
选带/内部线计数），并计入右缘 `max(last)` 锚与 `other` 候选；**1px run 仍直接丢弃、不进候选、
不当右缘锚**（UI 伪线不补）。`thin_filter_min_width` 默认（单 staff 3 / 多 staff 2）、
`staff_bar_coverage`、`core` 比与 `edge_*_deg` 均不变，不新增阈值/px 常数/单元特判。

#### `[skeleton.crop]` —— 裁片

| 键 | 默认值 | 说明 |
|---|---|---|
| `crop_margin_deg` | `0.5` | 裁片纵向（上下）外扩（deg）；横向不外扩 |
| `boundary_trim_search_deg` | `1.6` | 左右边界装饰（小节线/反复圆点）搜索窗（deg） |

- 单系统失败：warning 后继续；缺 purify systems 的页：`skeleton_systems_missing`（含 page
  index/page skipped）并跳过，所有页都无系统/无裁片 → `E_SKELETON_FAILED`（消息拼入已收集
  warnings）。判不准不猜：谱号/调号/拍号 Unknown + warning；印刷号 `printed=0`；
  计数不可读 `multi_rest_count=1`。

**P0 行为（2026-12-14 起）**：
- 尾格伪格剔除只认“双证据”：尾格**无内容墨迹**（排除谱线/TAB 弦线行 ±2px 与左右边界列 ±0.5deg）且右边界竖线贯穿 ≥85% 内容高度并贴内容顶/底 ±0.5deg；否认真窄尾小节（如 staff_gallery bar 26）。删除旧的“尾格宽×2 < 中位宽”与 `edge_guard`。
- TAB-only / 无 staff 行：无 staff 行的系统逐条记 `tab_only_unsupported`（page/system/原因）；整页无 measure crop 时 `E_SKELETON_FAILED` 消息拼接已收集 warnings；混合页保留 layout 并警告；不猜。
- `clip_header`：保留 erase 顺序，erase 后同步重映射 marks/printed/拍号事件（旧 box0 左缘反复保留、其余 -1；旧 box0 印刷号在新首格无号时回填）；非窄首格路径输出不变。窄首格真实页仍无端到端样本。
- `printed_chain_broken` 8 条为 pre-existing（号码印在拍号右侧、超出 `anchor_tol_deg`/printed=0），与尾格丢失无关；印刷号弱锚定另列 B5 子项。

## 5. 导出（dump / review）

`dump(result, DumpOptions{dir, json, images})` 只写 `skeleton.json`（整曲结果数据，无像素）；
裁片 PNG 由 `dump_crops(MeasureCropWindow, dir)` 按页窗口写出（窗口内像素）：

```
skeleton.json                 # schema_version=1；meta(string_count/clef/key/target_track/
                              #  target_staff/time_signatures/time_sig_events/clef_changes/
                              #  key_changes/signature_glyphs/barlines/repeat_counts/endings/
                              #  navigations/multi_rests/systems?) + systems[] + measures[] + warnings
measure_XXX.crop.png          # 每个显示格裁片
```

- 页窗口流式化（2026-12-27）：`MeasureCrop`/`MeasureRow` 只含几何/数据；像素在窗口的
  `MeasureCropImages`（`image/staff_image/tab_image/slide_margin_left/right`、与 `rows`
  同下标的 `rows[]` 行图）；`SkeletonSession::append_window → take_window → finish` 逐窗口
  消费，整曲 `SkeletonResult` 只累计数据。窗口期静默刷新拍号/生效谱号调号（不产出
  warning），`finish` 再按原顺序带 warning 跑一次收尾 pass。

- `systems[] = {index, page, band, deg, [contract 四字段], rows[]}`：行线位只在
  `rows[].lines`（不再复制首行 `staff_lines/tab_lines`）；`rows[]` 的 header 字段是
  检测/复核视图，语义真相在 `meta.*`。
  - T15 逐行元数据（所有行）：`track`（string；kNumber 为空串）、`staff`、`instrument`
    （`instrument_name`）、`transpose_semitones`（int 或 null）、`target`（bool；仅目标
    kept staff 行 true）。行序与 purify/T14 kept rows 一致（kDrop 已由 T14 移除；
    legacy pair 行结构仍 staff,tab）。
  - staff 行另带 header 证据：`clef`（`bass|treble|unknown`）、`clef_explicit`、
    `key_fifths`、`key_explicit`、`beats`、`beat_type`、`time_explicit`、
    `clef_key_right`、`time_right`、`header_right`（仅 staff 行；TAB/kNumber 保持默认）。
  - `meta.target_track`（string 或 null）、`meta.target_staff`（int 或 null）：全曲目标轨/
    目标 staff 下标（`ScoreMeta.target_track/target_staff`）；legacy 单 staff 也填
    `bass`/`0`。`meta.clef/key` 仍是全局旧视图，逐行有效值见 `rows[]`/T23 `meta.tracks`
    （T23 落地后以 per-track 为下游准；T15 的 MeasureRow clef/key 是初始 header 证据）。
  - **T14 多行 crop**：`MeasureCrop.rows[]` 对 multi-staff 系统含全部 kept staff+TAB 行
    （按系统行序；TAB 属于目标 track/staff 表示行，不新建 Staff），`row.image` 为清理后
    的行图（header/signature/TAB 左切后）；legacy pair 路径 `MeasureCrop.rows=[]`。
- **purify systems 契约字段（只增不改）**：本次 build 至少有一条 system 来自 purify
  （`from_purify=true`）时，顶层带 `"contract": "purify_systems_v1"`，且 `systems[]` 的
  **所有**条目都带 `from_purify`(bool)、`deg_estimated`(bool)、`merged_from[]`(frame/y0/y1)、
  `merge_confidence`(0..1)。旧整页检测已删除，成功 build 至少消费一条 purify system，
  因此正常产物总是带这些键；V 行兜底补回的条目 `from_purify=false`/`deg_estimated=false`，
  `merged_from`/`merge_confidence` 仍按重叠的 `system_origins` 回填（无匹配时为空/1.0）。
  只有空结果或纯合成结果（无任何 `from_purify=true` 条目）不输出 `contract` 与四字段。
  坐标：消费 purify 时 `band`/`rows[].lines` 都是当前净化页坐标（restack 时为重排页）。
- `measures[] = {index, printed, page, system, box, deg, tab_box?, rows[], multi_rest_count,
  time?, glyph_exclusions?, header_clipped}`：measure 输入契约字段（image/staff_image/tab_image/
  staff_lines/tab_lines/deg/index/staff_local_box/tab_local_box/glyph_exclusions）不进 JSON；
  `staff_box` 已删除，`tab_box` 只供 review 标注。A4：`box` 是裁片框（= image 原点，页面坐标），
  `multi_rest_count`/`time_*` 是 measure 的真实契约（经 `MeasureCellInput`/`MeasureInput`
  显式传入；assemble 经 `MeasureData.time`/`ScoreMeta` 取得）；`page/system` 只经 skeleton 的
  `measure_neighbor`/页面 x helper 消费，measure 层不直接读 `MeasureCrop.page/system/box`。
  - `rows[] = {kind, box, lines, track, staff, instrument, transpose_semitones, target,
    row_index, clef, clef_explicit, key_fifths, key_explicit}`（T15 追加；每行一份，
    `row_index` 指向 `systems[].rows` 下标；legacy pair 路径为空数组）；T23 起
    `clef/clef_explicit/key_fifths/key_explicit` 为生效写谱值（见 §5.1）。

### 5.1 T23 逐轨/逐 staff 有效 meta 与 `meta.tracks`

- `ScoreMeta.tracks[]`（新 API `TrackMeta{track, staves[]}` / `StaffMeta{staff, clef,
  key?, clef_changes[], key_changes[]}`）：按 `(track, staff)` 独立传播；轨道/staff
  顺序 = `systems[].rows` 首次出现自上而下（仅 `kind=staff` 且非空 track 的行；TAB/
  kNumber 不进 tracks）。`meta.tracks[]` 的 `clef/key` = **首个已知生效值**（不是
  change）；之后与当前生效值不同才记纯 change（显示格 index；courtesy/未知/低置信/
  同值不记；同格多次变化折叠为最终值）。系统首格用 `RowHeader`（`clef_explicit`/
  `key_explicit` 才更新），系统内变化用 `signature_glyphs` 的 `kClef`/`kKey`
  （`row_index` 归属、x 序应用）；T21 已知字形门 `confidence >= 0.5`（1.0=已读出，
  含 ♮ 抵消的 `fifths=0`；0.4=几何命中不可读→不参与）；`kKey` 合法 -7..7（含 0），
  `kClef` 只接受 bass/treble（unknown 不改状态）；后续系统无 explicit header 继承。
  `MeasureRow` 回填每显示格生效值、`SystemRow` 回填本系统首显示格生效值。
- JSON（`skeleton.json` `schema_version` 仍 1，additive）：`meta.tracks = [{track,
  staves:[{staff, clef, key, clef_changes, key_changes}]}]`；`key` 为 `{fifths,major}` 或
  `null`（unknown≠0；0 合法）；`key_changes` 为 `[{measure,fifths,major}]`（纯变化，
  可出现 fifths=0）；`clef_changes` 为 `[{measure,clef}]`（bass/treble）；`time_signatures`
  仍是顶层 shared，不按轨各存。旧全局 `meta.clef/key/clef_changes/key_changes` **保留**
  （legacy 目标路径/旧评估 fallback/兼容视图，多轨时仍按旧首行规则取，不是逐轨真值）；
  下游用 `meta.tracks` 与 `measures[].rows`/`systems[].rows` 生效字段。
- legacy 单 staff+TAB（`crop.rows` 全空）：`meta.tracks` 由全局 `meta.clef/key/
  clef_changes/key_changes` 合成一轨一 staff；旧目标路径字节/行为不变。T17 行
  `StaffRowSymbols.clef/key_fifths/key_explicit` 复制生效值（measure 不再读全局）；
  T18B-Consumer 非目标行按生效值传播（`key_explicit=false`→unknown，变化可含 null）；
  canonical `Staff` 初始=首物理小节生效值（leading unknown 保留，首个已知处记变化）；
  `meta.tracks` 初始=首个已知值（已知边界，T03 比较 skeleton dump 的 meta.tracks）。
- 证据：`src/skeleton/tests/unit/effective_meta_test.cpp` 4 cases（逐 staff 传播/首已知
  初始/从未读出/legacy 合成）+ `src/assemble/tests/unit/effective_meta_dump_test.cpp`
  2 cases（canonical 校验/JSON/roundtrip/dump）；详见
  `docs/archive/reports/20261223_t23_effective_meta.md`。T21 调号模板与 night_dancer/tenshi
  extra changes 修复见 T21 报告；T20 treble 见 §3.2。

`review_dump` 已删除：人工审核图统一由 CLI 写 `page_XXX.<stage>.review.png`（见 manual_review_spec）。

CLI：`aiaomr run --until skeleton --dump ... --review --review-root ... --review-group ...`。

## 6. Assessment 门（P 3 单元 / hanabi）

- P：kletka / night_dancer / old_man_and_sea（truth_scope 限印刷 1–38）。
  门：`measure_count`（sum）、`system_count`、`structure_f1`（P0 marks，人工核对图面；
  kletka 的反复在 truth 中无标志，按图面 expected）、`clef_key_time_ok`、`multirest_exact`、
  `crop_ok`、`deterministic`、`fatal_free`；printed/system 只记录。
- V/hanabi：`sum(multi_rest_count)==107` 硬门；同时看 P0 marks/printed 链/裁片非空。
- yuai/stay_with_me：dev-only smoke（页/系统/裁片非空、review 可看），不进准确率门。
- expected 文件：`assessment/<class>/<instrument>/<unit>/expected/skeleton.json`（语义 only，不存像素框）。

## 7. 已知边界（M2）

1. `configs/skeleton.toml` 已接线（S9，`src/skeleton/config.cpp`；CLI 合并该文件；
   缺键回退默认；未知键/坏类型报 `E_CONFIG_ERROR`，不静默回退）。新增可配阈值必须同时加键与
   消费者；内部常量组见 §4 显式豁免。
2. V/hanabi：显示格 69 / `sum=107` 已达标；仍有 1 格印刷号 104 因播放头粘连未读出
   （`printed=0` + 链 warning，不猜），V header（调号/拍号）不硬门。
3. review 的 marks 像素位置是 M2 hook（barline=格右界、其他=格上方），等 S3 输出位置后替换。
4. 裁片超 `max_crop_px` 只 warning 不缩放；S 类未验证。
5. 全页大图依赖 P 净化 8192 长边；4096/denoise 下细线会丢。
6. `meta.multi_rests.first_measure` 是印刷号（无印刷号时退回显示格 index）；与
   `BarlineMark.measure`（显示格 index）语义不同，api.hpp 有注释。
7. hanabi 拼接页 sys4 的裁片只有 2 根 TAB 弦（purify 选帧缺陷，见 M2 review §5）。

### 7.1 T15/T16 目标/轨道与多行相关 warning / error（2026-12-23）

- 目标/轨道硬错误统一 `E_SKELETON_FAILED`，message 以稳定 code 开头（`src/skeleton/api/
  targets.cpp`）：`target_unknown`、`target_ambiguous`、`target_not_bass`、
  `target_not_nearest`、`target_track_conflict`、`multiple_tab_rows`、
  `track_layout_invalid`、`track_staff_layout_mismatch`。规则与 legacy 例外见 §2。
- `target_clef_unknown_legacy`：系统恰 1 个 kept staff 且 header clef unknown（有/无 TAB）
  时选为目标并记 warning（旧 1 staff 页兼容）；多 kept staff 不适用。
- **plan_b 已知缺口**：`plan_b`（ready P，guitar 目标、treble staff+TAB）在 target=bass
  规则下报 `target_unknown`（非 bass 情形 `target_not_bass`）；T30 expected 仍按 truth
  `track="guitar"`，不修改 truth/规则。支持 guitar 目标需另评审“显式 `*` 非 bass /
  legacy guitar target”，不在本轮。
- 新 warning：`crop_boundary_ink`（多行空白切分后仍有墨）、`score_split_no_blank`（staff/TAB
  间无空白行，既有）、`target_clef_unknown_legacy`。`layout_conflict` 仅 legacy 单
  pattern/flat rows 检查；多 pattern 不再产生。
- 多 staff 多 TAB（>1 kept TAB 行）→ `multiple_tab_rows` 硬错误；kNumber 行不进目标/track/
  几何，MeasureRow 零高占位（空 lines/image/local_box）。
- 切分：`no_barlines` 仍用于扫描不足两条一致竖线（legacy/无 shared）；multi-staff T14
  `shared_barlines` 在 header-zone 过滤后补入（§3.3），Hello page-01 8 格无 `no_barlines`。
- T16/T17 measure 侧每行读取/错误码见 `measure_spec.md` §4.1；T23 per-track effective
  meta/`meta.tracks` 已输出（见 §5.1）；T21 调号模板/key_changes 修复状态见 T21 报告。
