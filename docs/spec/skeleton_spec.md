# skeleton 实现规范（skeleton spec）

> 状态：Draft v0.1（2026-11-17）。上级设计见 [architecture/outline.md](../architecture/outline.md) §1.4/§5；
> 计划见 [plan/20261116skeleton_plan.md](../plan/20261116skeleton_plan.md) 与
> [plan/20261117skeleton_s2_targets.md](../plan/20261117skeleton_s2_targets.md)（实测口径）。
> 本文件记录**已实现**的契约、判据与已知边界，不是新架构。

## 0. 范围

- 输入：`purify::PurifiedSet`（净化页、content、mask、seams、source_id）与 `SkeletonOptions`。
- 输出：`SkeletonResult{ScoreMeta meta; vector<MeasureCrop> measures; vector<SkeletonWarning> warnings}`。
- 只做**结构**：系统带、显示格框/裁片、谱号/调号/拍号、P0 结构记号、印刷号/多小节休止计数；
  不读音符（归 measure 层）、不调 AI、不写 `.gp5`。
- P 类全量；V 类先做 hanabi 全曲结构门；S 类只 smoke。

## 1. 关键口径：显示格 vs 展开小节

- `measures` 是**显示格**顺序（跨页 1..N），不是 GP5 展开后的小节序。
- GP5 的连续空小节段在谱面上画成一条多小节休止条（1 个显示格，上方印计数）。
  故 `display_cells = gp5_measures - empty_measures + rest_runs`。
- `MeasureCrop.multi_rest_count > 1` 表示该显示格代表 N 个实际小节；M4 负责展开。
- 评估 `measure_count` 比较 `sum(multi_rest_count)`；`measures.size()` 只作显示格数。
- 实测口径（2026-11-17）：
  | 单元 | 显示格 | sum | truth |
  |---|---:|---:|---|
  | kletka | 65（26/32/7） | 65 | 65 |
  | night_dancer | 81（21/24/24/12） | 102 | 102 |
  | old_man_and_sea | 58（整页） | 137 | GP5 只转录前 38 小节（truth_scope 1–38 = 17 格/38） |
  | hanabi (V) | 69 | 107 | 107 |

## 2. 坐标与裁片

- `SystemLayout.band`、`MeasureCrop.box` 都是 **purified page 坐标**（左上角原点、像素）。
- **小节垂直结构**：`SkeletonOptions.layout_rows`（来自 recognition rows / `--rows`，空=按现有 staff+TAB 配对）；
  `SystemLayout.rows` 与 `MeasureCrop.rows` 按自上而下记录每一行：
  - `RowKind = kStaff | kTab | kNumber`；TAB 的弦数是 tab 行内部属性，不是行类型。
  - `SystemRow.lines` 是页面坐标；`MeasureRow.box/image/lines` 是行裁片，`lines` 相对行裁片左上角。
  - staff 可以多行（如钢琴双谱表）；tab 行内部由 M3 按 `tab_lines` 弦距读数字。
- `MeasureCrop.staff_lines/tab_lines`、`deg` 相对**裁片左上角**；M3 不回查 meta。
  兼容字段只放**首个** staff 行 / 首个 tab 行；多 staff 行由 measure/staff 逐 `rows` 行读；
  `MeasureRow.local_box` 是行框相对 `measure.image` 的位置（measure 多行合并只读它，不读 `crop.box`）。
- `MeasureCrop.glyph_exclusions`：系统内已识别、但没有从裁片里切掉的字形 bbox（如行末 courtesy 拍号），
  相对 `measure.image`；measure 层检测（休止/符头/符干/横梁）跳过这些像素。系统内换调/换谱号/换拍号
  已在骨架层从小节左缘切掉（见 §3.2），不再进 `glyph_exclusions`。
- 裁片：切分框先**横向裁掉左右边界装饰**（小节线；反复记号按 `marks` 边界类型补足圆点宽度），
  再**纵向**外扩 `crop_margin_deg=0.5`、横向不外扩；系统首格 x0 提到 header 右缘
  （`header_clipped=true`）；裁片超 `max_crop_px` 只 warning（M2 不缩放）。
  边界装饰裁切口径：像素法从边缘向内搜 `boundary_trim_search_deg=1.6` deg 内的墨迹，
  只有"装饰墨迹 + ≥0.25deg 空白间隔"才裁（内容紧贴边界时宁可不裁）；反复记号（宽度超窗）
  按 `BarlineMark` 类型把裁切量补到 `marks.repeat_dot_reach_deg + 0.8` deg。
header 已裁过的系统首格（`box_index==0 && header_clipped`）**跳过左缘装饰裁切**：左缘是 header 右缘、
不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉（hanabi 视频帧实测）。
- **系统内签名字形裁切**：逐小节左缘检测到的换调/换谱号/换拍号字形（§3.2）优先整格左移（切线必须在
  staff+TAB 带都无墨的空白列）；整格切不动时**只切 staff 行**（签名只在 staff 带，TAB 行保持原样，
  避免切掉 TAB 字样/首音数字），切不动就保留并记 `signature_crop_unsafe`。header 整格切线被 TAB 带
  墨迹挡住时同样退回只切 staff 行（不再直接记 `header_cut_unsafe`）。`MeasureCrop.box` 仍是网格框，
  逐行实际左缘看 `rows[].box` / `staff_local_box`。
- 同一输入重复运行，`skeleton.json` 与 `measure_*.crop.png` 必须逐字节一致（已实测）。

## 3. 检测流水线（src/skeleton/）

| 文件 | 职责 | 关键判据（单位：deg=五线间距 px） |
|---|---|---|
| `system/preprocess.cpp` | 灰度、自适应阈值、行 run、墨迹跨度 | p80-60 阈值（60..200）；行覆盖 >0.60；行组厚 ≤max(6, 2.5×q1 gap) |
| `system/lines.cpp` | 五线组 + TAB 组配对 | 五线 5 条、间距 ±25%；TAB 4–6 条、间距 >1.2deg；gap 2–20deg；短末行按自身墨迹宽 |
| `measure_split/measure_split.cpp` | 系统内小节切分 | 连续暗列 → run；run 间距 ≤1.5deg 合并成一条小节线；TAB 带贯穿 ≥0.75，TAB 无内部竖线时回落五线带（≥0.90）；反复线簇合并；首末装饰线剔除；多小节休止粗条不切 |
| `meta/measure_signatures.cpp` | 逐小节左缘签名（调/谱/拍号）字形与裁切输入 | 复用 header 字形窗/几何闸：谱号必须 F 谱号点对、调号按竖笔组、拍号数字模板分 ≥0.8；只出能过闸的字形，判不准不裁（§3.2） |
| `meta/meta.cpp` | 系统 header：谱号/调号/拍号 + header 右缘；系统内拍号变更事件 | header 字形窗 10.5deg；低音谱号宽 1.2–3.2deg、高 ≥3.3deg + 右侧圆点；调号竖笔组高 1.8–3.0deg；拍号 0–9 模板（含第二套字体模板，见 §3.1）；只在 explicit 且值变化时记变化（缺印≠变化） |
| `system/marks.cpp` | P0 结构记号 | 小节线覆盖 ≥0.85 五线带、成对细线间距/粗细分类；反复 `|:`/`:|` 圆点在第 2/3 间；`xN` 文字模板（高 0.45–1.80deg）；ending 括号（宽 ≥5deg、离谱顶 ≥1.2deg、端点钩）；navigation 只记录、低置信只 warning。**边界归属**：`|:` 在分格边界时归**右侧格左缘**（`side=start`），`:|` 归**本格右缘**（`side=end`）；左缘与右缘用独立槽位，避免被同格普通单线覆盖 |
| `system/printed_chain.cpp` | 印刷号链 + 多小节计数 | 位置带 0.35–3.0deg、锚定 ≤0.5deg；**字号带 P/V 共用**：数字高/deg ∈ [0.60, max(1.0,1.70)]（M2 起不再按类两套字号表，上限是视频模糊上包络，长宽比/面积/模板分闸不变）；多位合并 0.6deg；计数大字 1.4–3.2deg、模板分 ≥0.45；V 仅保留局部灰度/粘连拆分等成像域参数；休止粗条扫描**包含谱线行**（粗条常压在线上，单根线只有 1 行会被厚度闸挡掉） |
| `crop/crop.cpp` | 小节裁片框、边界装饰裁切、header 裁除 | 横向裁边界（像素搜索 + BarlineMark 补足反复记号宽度）；纵向先按墨迹团把超高音符/符梁扩进框内（上下各 <=12 deg，允许 <=6 行空白），再外扩 `crop_margin_deg` |
| `api.cpp` | 编排、全局 meta、号链校验、dump | 号链：`printed == prev_printed + prev_multi_rest` 否则 `printed_chain_broken`；multi_rest_count 来自计数大字；`BarlineMark` 按 (measure,side,kind) 稳定排序去重；反复栈配对，不配对 → `repeat_unclosed` warning（不失败） |

人工审核图不在 skeleton 层：CLI 按阶段统一写 `page_XXX.<stage>.review.png`（见 manual_review_spec）。

**V header 兜底（`meta.cpp`/`crop.cpp`）**：V 帧左侧可能被 UI 水印挡住、系统首格检出 `clef_not_found`；
此时 header 并串法允许"第一个墨迹块"作为起点（仅 V），header 右缘再按五线+TAB 带内跳过横线的
空白列吸附（最多回退 28px；起点已是空白列则不动），保证调号/拍号被裁掉又不切到首个音符。
V 的 header 窗口放宽到 13deg、墨带 pad 至少 1.2deg（拍号 4/4 上下叠、比谱表高，旧 10.5deg 窗口会把它
截在 window 外）；实测 hanabi 系统首格的时间拍号被裁掉、首音完整。

**V 印刷号浅灰/粘连补救（`printed_number.cpp`）**：视频里小节号可能是浅灰（笔画灰度约 185–215，
页级 cut≈195）或两位数字在横杠处粘连。只在 `video_scale=true` 生效，**默认开启**
（`SkeletonThresholds::Printed` 默认值 = `configs/skeleton.toml [skeleton.video]` 的值；两者必须一致）：
- 号行搜索带局部阈值 = clamp(带均值 − `video_printed_local_cut_offset`，页级 cut，
  页级 cut + `video_printed_local_cut_max_raise`)，再夹到
  [`video_printed_local_cut_min`, `video_printed_local_cut_max`]（灰度级 0–255）。只放宽灰度，
  字号/长宽比/面积门槛与模板分门限不变。
- 宽连通域（宽高比在 `video_printed_merged_min_aspect`–`max_aspect`）在块宽
  [`window_min_ratio`, `window_max_ratio`] 区间按列墨数谷
  （谷 ≤ `video_printed_merged_valley_ratio`×中位列墨数）拆成单字；拆出的每块必须独立过
  尺寸/长宽比/面积与数字模板门槛，否则保留原块（仍被原门槛拒收）——宁可不 recover，不硬拼。
- 两路结果只“补缺”：页级 cut 已给出 token 的位置不替换；新增 token 还要求逐字
  `模板首名−次名分差 ≥ video_printed_recovered_digit_margin`，且与已有 token 中心距
  ≥ `video_printed_recovered_center_gap_deg`（deg）。号链校验仍是最后一道闸；判不准保持 0。

### 3.1 拍号变更事件（系统内 + courtesy）

- 系统**首格**的拍号由 header 负责（含换行重印）；header 没读出行时才补扫首格（可向左进入 header 裁除区）。
- 其余每格起点扫 `[box.x, box.x+min(6deg, 宽/3)]`：split 字形几何 + 上下数字模板，**两半都过阈值**才产出事件；
  模板分低于 `header.change_digit_accept` 丢弃（宁缺勿滥），判不准不硬判。
- 系统末 `[末格右缘 − 4deg, 末格右缘]` 的 courtesy 拍号记 `source=courtesy`，只作提示、不改本系统。
- 多位数字（12/8）支持：先按列间隙拆 1–2 位；笔画相连时取中部墨量最少列切分；几何放宽到宽 ≤3.5deg、高 ≤5.5deg。
- 拍号数字匹配三套模板取最高分：主 beat_type（2/4）、text（0–9）、**备选字体**（MuseScore/GP8 实测提取，
  1/2/3/4/5/6/8）。备选模板只影响拍号数字，不用于印刷号。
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
- V 视频尺度放宽两处几何：谱号高度下限 ×0.88（帧压缩把 F 谱号压到 ≈3.29deg，卡 3.3 边界）；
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

### 3.3 消费 purify systems[]（P3）

- `SkeletonOptions.systems_from_purify=true`（默认）且 `PurifiedPage.systems[]` 非空时，
  跳过 skeleton 自己的整页行检测/系统配对，直接用 purify 的 `band/deg/rows`：
  `SystemLayout.band` 逐值等于 purify band（当前净化页坐标；restack 时是重排页），
  `rows[].kind/lines` 顺序取自 `ScoreSystem.rows`（已按声明排序）；小节切分、header 裁切、
  印刷号、计数大字仍走 skeleton 现有逻辑。
- `polish_system_lines=true`（默认）：在 band 内对每条行线做 ±2 px 墨迹行精修，只更新
  `rows[].lines`（并同步 `SystemCore.staff_lines/tab_lines`），不改 band/index/deg；
  找不到墨迹行时保留 purify 线位并记一次 `line_polish_failed`。
- `layout_rows`（CLI `--rows`）与 `systems[].rows` 不一致时记 `layout_conflict`，以 purify 为准。
- 旧路径（`systems` 为空或 `systems_from_purify=false`）走整页检测：`systems_from_purify=false`
  时整次 build 记一次 `skeleton_legacy_system_detect`；混合页（部分页有 systems）只在 systems
  为空的页记该 warning；整集全空是默认正常路径（不带 `--detect-systems`），不记 warning。
- P5 才删除旧整页检测代码；P3/P4 保留它作兜底。

## 4. SkeletonOptions / 阈值配置与失败语义

```cpp
struct SkeletonThresholds {          // 8 组、155 个阈值，默认值=层内实测常量
    CommonThresholds common;         // deg 估计/线 run/墨迹
    LinesThresholds lines;           // 五线/TAB 组配对
    SplitThresholds split;           // 小节切分（run 合并/TAB 覆盖/装饰线）
    CropThresholds crop;             // 裁片外扩/上限/header 裁除
    HeaderThresholds header;         // 谱号/调号/拍号
    MarksThresholds marks;           // 小节线/反复/xN/ending/navigation
    PrintedThresholds printed;       // 印刷号五道闸
    CountThresholds count;           // 多小节休止计数大字
};
struct SkeletonOptions {
    bool video_scale = false;        // V 类（CLI 按 class 设置）：字形/位置带换视频尺度；配置项
    int max_pages = 64;              // 配置项
    int max_measures = 4096;         // 配置项
    std::vector<RowKind> layout_rows;  // 运行期：小节垂直结构（recognition rows / --rows）
    bool keep_crop_sub_images = true;  // 运行期：是否预存子图；不对应 TOML 键，CLI 按 dump/review 设置
    bool systems_from_purify = true;   // 运行期：优先消费 purify systems[]（§3.3）；不对应 TOML 键
    bool polish_system_lines = true;   // 运行期：消费 purify systems 时 ±2 px 精修行线位；不对应 TOML 键
    SkeletonThresholds thresholds;   // 默认=实测常量；CLI 从 configs/skeleton.toml 覆盖
};
Result<SkeletonOptions> load_options(const common::Json& config);  // [skeleton] 及嵌套子段
```

- `keep_crop_sub_images`/`systems_from_purify`/`polish_system_lines` 是**运行期选项，不是配置键**（不占 158 键），由调用方按需设置。
  默认 `true`（历史行为，`staff_image`/`tab_image`/`rows[].image` 全部预存）；`false` 时只填整格
  `image` 与 `staff_local_box`/`tab_local_box`/`rows[].local_box`，measure 层按局部框现裁，
  省掉每格一份子图拷贝。CLI 在 `--dump`/`--review` 时设 `true`，普通运行设 `false`。
  两种模式下 staff 符号与 TAB 读数逐字段一致（由 staff fixture/CLI 回归覆盖）。

- 配置：`configs/skeleton.toml` 按子模块嵌套：`[skeleton]` 只放 3 个配置 options
  （`max_pages`/`max_measures`/`video_scale`），阈值按代码消费方分进
  `[skeleton.common]`/`.lines`/`.split`/`.crop`/`.header`/`.marks`/`.printed`/`.count`/`.video`
  子段（8 组阈值；`.common` 装 split/marks 共用判据，`.video` 单独装 V 尺度键；叶子键名不变）。
  共 158 键 = 3 配置 options + 155 阈值，每个键有唯一消费者；单位 deg/px 写进键注释。
  `load_options`：嵌套子段优先，旧扁平 `[skeleton]` 同名键作 fallback（兼容旧配置）；
  缺键/坏类型回退默认，类型严格（bool/int/double 不隐式互转），未知键忽略；CLI 的合并配置包含该文件，
  **不带 `--config` 也生效**；`video_scale` 在 load 后按 class 覆盖。
- 默认配置下行为与 M2 冻结结果逐字节一致（P 三曲 skeleton.json 回归验证）。
- 单系统失败：warning 后继续；整页无系统：`no_system` warning；**所有页都无系统/无裁片** →
  `E_SKELETON_FAILED`（`kSkeletonFailed`）。
- 判不准不猜：谱号/调号/拍号读不出 → Unknown + `clef_unknown/key_unknown/time_unknown`；
  印刷号不可读 → `printed=0` + 原因码；计数不可读 → `multi_rest_count=1`。
- 行排序（M7）：不再由类（`video_scale`）驱动。有序页输入默认按输入页序逐页处理（每页内保持检测顺序，`systems[].page` 单调）；只有显式运行期选项 `options.system_sort_printed=true`（旧滚动视频 legacy）才跨页收集并按行首印刷号全局排序。
  skeleton 先逐行检测印刷号（`detect_printed_chain`），取每行首个 >0 printed 为 key；
  key 先过滤误读（`printed.sort_key_median_ratio`：key > 已知 key 中位数 × 该倍数 → 判误读、
  丢弃 key 回退插值，记 `printed_key_outlier`；相邻行同号保留 stable 并记
  `printed_key_duplicate`；排序后相邻已知号跳变 > `printed.sort_key_chain_jump_ratio` × 中位
  跳变只记 `printed_key_chain_jump`，不硬丢 key —— 行序本来不可知，硬丢合法大号会排错段落）。
  缺号行按相邻已知号插值/首尾外推，全缺号保持原相对顺序，再 stable 排序后构建 cells。
  排序生效时记 `systems_reordered` warning（含原→新映射摘要，不失败）；排序异常回退原序并记
  `systems_reorder_failed`。P/S 不排序（保持既有逐页顺序）。
- V 行模式合并行兜底：purify 行模式把跨帧 partial 合并行与普通行一样打包进页，但页缝残留的
  视频 UI 横条会插进等距线组、破坏 legacy 行检测的连续 5 连窗口导致整行丢失。对带跨帧合并
  证据（`PurifiedPage.system_origins` 非空）的行模式页，在未被任何 system core 覆盖、且高度
  ≥ 页内 system core 中位高 × 0.7 的纵向空档里做容错行检测（staff 5 连 + TAB 4–6 连，允许
  窗口混入 1–2 条杂线）；补回时记 `system_row_recovered`，找不到记
  `system_row_recovery_failed`（不静默丢行）。P/S 与本来有序的 V（旧拼接路径无 origins）不跑。
- TAB 线组恢复（`system/lines.cpp`）：line_runs 为丢横梁/厚黑带，对厚度 > 2 的行组只保留
  coverage ≥ 0.85 的行；视频叠色/页缝会把真 TAB 弦变成 3–4 px 厚、coverage 0.66–0.81，整根被
  丢掉后只剩 2–3 弦，measure 层会 `tab_strings_mismatch` 整格弃权（da_shi 10 格、71 个 TAB 音符）。
  完整 4–6 弦在 runs 里找不到时，在 staff 下方 TAB 带按 coverage ≥ 0.55 重扫灰度行，找回丢线并
  重试等距 4–6 连；补回时记 `tab_lines_recovered`；重扫仍凑不齐才退回旧的 2–3 弦 partial（记
  `tab_band_partial`，measure 层按 staff band 降级切分）。
- UI 竖线伪小节（`api.cpp`，M6 起去 `video_scale` 分支）：播放进度线等饱和彩色竖线在 to_gray
  里按“暗彩色→墨”映射成黑竖线，会被 measure_split 当小节线切出 1.8–2.4 deg 的窄伪格（一侧是
  UI 线、另一侧是真小节线、格内除谱线外无字形墨）。三条同时满足（窄格 < 3 deg + 边界列在 system
  纵向范围有 UI 证据 + 格内近中性黑墨 < 1%）才把伪格并入相邻真小节（左边界并进前一小节，右边界
  并进后一小节），记 `measure_ui_barline_merged`；判不准不合并，记
  `measure_ui_barline_suspect`（不静默留空白格）。
  **UI 证据优先级**：① purify 页 UI mask（`PurifiedPage.mask`，255=无证据/UI）可用（非空且页
  content 覆盖率 ≥0.0002）时，用“伪格边界列 ±搜索半径内 mask 比例 ≥0.20 + 伪格内 mask 比例
  ≥0.01”作主证据；② mask 不可用/覆盖为 0 时回退原彩色暗像素几何判据（边界列彩色暗像素
  ≥0.5），不按 P/V 类名猜。干净谱面（P mask 全 0、无彩色暗像素）两条路径都 no-op，输出不变。
- 多小节休止判据收紧（`system/printed_count.cpp`）：`has_multirest_bar` 要求粗条厚度明显大于
  谱线光栅。**M2 起厚度门 P/V 共用且按实测线厚归一化**：先沿 box 横向采样每条谱线中心的
  竖向暗 run，取中位厚度/deg 作为 `line_thickness_deg`（无样本时退回 `count_bar_min_thickness_deg`），
  要求粗条厚 ≥ 3×`line_thickness_deg`，并夹在 [0.15, 0.50]deg 的合理区间（下限防 1px 淡线把
  粗条门降到噪声级，上限防极糊成像把真实休止条整类拒掉）。粗条列跨度取行内最长连续段并要求
  实心填充；0.35–0.6deg 的窄粗条还要求跨度内除谱线/粗条外墨占比 ≤ `count_bar_max_glyph_ratio`
  （音符/符干/beam 会落进跨度，直接否掉）。≥0.6deg 的实心粗条自带排他性（音符不可能形成
  12px+ 实心横条），只看厚度/跨度/填充率。`printed_chain_check` ④b 的“号差补 count”只在上述
  强粗条证据成立时才允许，号差本身不再能把格判成多小节休止（补出的 count 夹在 ≤99）。
- 印刷号字号带（M2，`system/printed_number.cpp`）：token 验收统一用
  `数字高/deg ∈ [glyph_min_height_deg, max(glyph_max_height_deg, video_glyph_max_height_deg)]`
  （当前 0.60–1.70deg），P/V 共用同一几何带；不再有 `video_scale` 专用字号预滤。视频模糊通过
  局部灰度 cut、粘连拆分、模板分门限等成像域参数处理；宽搜带 0.35–2.60deg 只用于连通域候选，
  不用于 token 验收（否则上方计数大字会被读成小节号）。
- V 粗体“1”误读 4（`system/printed_number.cpp`）：视频粗体 1 的顶部帽旗+右列竖干会被 P 细字体
  模板匹配成 4（da_shi 行模式页 “21”读成“24”，又经号差放大成多小节休止）。若被判 4 的字形
  很窄（宽/高 ≤0.55）、右列竖干贯穿 ≥85% 行、横向长墨迹只出现在顶部 35%，则改判 1；只
  `video_scale` 生效、只改 4→1。
- 常用 warning code：`no_system`、`no_barlines`、`printed_chain_broken`、`systems_reordered`、`systems_reorder_failed`、
  `printed_key_outlier`、`printed_key_duplicate`、`printed_key_chain_jump`、
  `system_row_recovered`、`system_row_recovery_failed`、
  `tab_lines_recovered`、`tab_band_partial`、
  `measure_ui_barline_merged`、`measure_ui_barline_suspect`、
  `printed_jump_unexplained`、`repeat_count_unreadable`、`ending_pass_unreadable`、
  `repeat_unclosed`（反复 start 没配上 end，例如 V 视频截断/页面范围不足，不失败）、
  `time_uncertain`、`signature_crop_unsafe`（检测到签名但签名右侧找不到可切的空白列）、
  `string_count_mismatch`（后续系统 TAB 弦数 ≠ 首系统，只告警不改读数）、
  `layout_conflict`（`--rows` 与 purify systems rows 不一致，以 purify 为准）、
  `skeleton_legacy_system_detect`（回退旧整页检测；显式关开关或混合页空页时记）、
  `line_polish_failed`（band 内找不到墨迹行，保留 purify 线位）、
  `crop_scaled`、`max_pages_exceeded`、`max_measures_exceeded`。

### 4.1 `configs/skeleton.toml` 默认值（逐键）

`SkeletonOptions` / `SkeletonThresholds` 的逐键默认值如下（键 = TOML 键，
默认值 = `configs/skeleton.toml` = `include/aiaomr/skeleton/api.hpp` 的 struct 默认值，
由 `tools/check_config_defaults.py` 校验）。语义与单位见本节上文与 TOML 键注释，
本表只记默认值。`[skeleton]` 段是 3 个配置项；`[skeleton.common]` 到
`[skeleton.count]` 是 8 组阈值（`SkeletonThresholds` 的嵌套 struct，键名去掉组前缀后
对应字段名）；`[skeleton.video]` 是 V 视频尺度的印刷号/计数键，映射到
`SkeletonThresholds::Printed` / `::Count` 的 `video_*` 字段。运行期选项
`layout_rows`/`keep_crop_sub_images`/`systems_from_purify`/`polish_system_lines`/
`system_sort_printed` 不是配置键，不在表内。

#### `[skeleton]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `max_pages` | `64` | 单次输出页数上限 |
| `max_measures` | `4096` | 全曲显示格上限 |
| `video_scale` | `false` | V 类视频截图尺度（deg 更小、字形相对更大）；CLI 按 class 设置 |

#### `[skeleton.common]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `repeat_dot_max_deg` | `0.8` | 圆点外接框长边上限（deg） |
| `repeat_dot_min_area` | `6` | 圆点连通域面积下限（px^2） |

#### `[skeleton.lines]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `staff_lines` | `5` | 五线谱线数 |
| `line_spacing_tol` | `0.25` | 等间距容差（相对中位间距） |
| `tab_spacing_ratio` | `1.2` | TAB 弦间距 / 五线间距 下限 |
| `tab_gap_min_deg` | `2` | 五线末线到 TAB 首线的间距下限（deg） |
| `tab_gap_max_deg` | `20` | 同上上限（deg） |

#### `[skeleton.split]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `staff_bar_coverage` | `0.9` | 五线带竖线贯穿率下限（0..1） |
| `tab_bar_coverage` | `0.75` | TAB 带竖线贯穿率下限（0..1） |
| `bar_cluster_gap_deg` | `1.5` | 同一小节线的多根竖线合并间距（deg） |
| `bar_cluster_gap_px` | `3` | 合并间距的像素下限（px） |
| `min_measure_width_px` | `3` | 最小小节框宽（px） |
| `repeat_reach_deg` | `1.2` | 反复圆点相对小节线簇的搜索半径（deg） |
| `repeat_dot_row_tol_deg` | `0.4` | 圆点中心到 1.5/2.5deg 行的容差（deg） |
| `interior_margin_deg` | `0.25` | 剔除系统首尾竖线的内缩量（deg） |
| `tab_band_trusted_deg` | `2.5` | TAB 带可信的最小高度（deg） |
| `edge_gap_deg` | `5` | 所选带终点距右缘超过该值时补线（deg） |
| `edge_take_deg` | `3.5` | 补线：另一带贴右缘的容差（deg） |
| `edge_clear_deg` | `2` | 补线：与已选末条线的净距（deg） |

#### `[skeleton.crop]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `crop_margin_deg` | `0.5` | 裁片纵向（上下）外扩，单位 deg；横向不外扩 |
| `boundary_trim_search_deg` | `1.6` | 左右边界装饰（小节线/反复圆点）搜索窗，单位 deg |
| `max_crop_px` | `6144` | 裁片单边上限（px）；超出只 warning 不缩放 |

#### `[skeleton.header]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `header_region_ratio` | `0.45` | header 搜索窗宽上限占页剩余宽度比例（0..1） |
| `header_left_run_min_px` | `24` | 系统左边线：谱线行上连续暗 run 的最小长度（px） |
| `header_band_pad_deg` | `0.7` | 谱带上下各留的 pad（deg） |
| `header_window_deg` | `10.5` | header 字形搜索窗宽（deg） |
| `header_start_gap_deg` | `2` | 首个字形离系统左边线的最大间隙（deg） |
| `header_join_gap_deg` | `1.1` | header 字形串内部水平间隙上限（deg） |
| `header_end_pad_deg` | `0.4` | 串右缘外扩 pad（deg） |
| `header_block_min_area_deg2` | `0.02` | header 墨块面积下限（deg^2） |
| `header_line_row_pad_px` | `1` | 抹谱线行时每侧多抹的像素（px） |
| `clef_min_width_deg` | `1.2` | 谱号宽/高下限（deg） |
| `clef_max_width_deg` | `3.2` | — |
| `clef_min_height_deg` | `3.3` | — |
| `clef_dot_max_deg` | `0.9` | 谱号圆点外接框上限（deg） |
| `clef_dot_min_height_deg` | `0.2` | — |
| `clef_dot_min_area` | `6` | 圆点面积下限（px^2） |
| `clef_dot_reach_deg` | `1.5` | 圆点搜索窗：谱号右缘起（deg） |
| `key_run_min_width_deg` | `0.2` | 调号字形列段宽（deg） |
| `key_run_max_width_deg` | `2.2` | — |
| `key_min_height_deg` | `1.8` | 调号字形高度带（deg） |
| `key_max_height_deg` | `3` | — |
| `key_max_accidentals` | `7` | 调号升降号数量上限 |
| `barline_like_width_deg` | `0.5` | 小节线形字形：宽/高（deg），终止 header 链 |
| `barline_like_height_deg` | `4.2` | — |
| `header_item_staff_tol_deg` | `0.35` | header 字形必须落在谱表带内的容差（deg） |
| `timesig_run_min_width_deg` | `0.55` | 拍号列段宽（deg） |
| `timesig_run_max_width_deg` | `2` | — |
| `timesig_min_height_deg` | `3.2` | 拍号数字对高度带（deg） |
| `timesig_max_height_deg` | `4.2` | — |
| `change_digit_accept` | `0.8` | 系统内拍号变更事件：数字模板分下限（0..1） |

#### `[skeleton.marks]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `mark_bar_coverage` | `0.85` | 结构记号小节线贯穿率下限（0..1） |
| `mark_bar_column_merge_px` | `2` | 小节线列合并间隙（px） |
| `mark_repeat_gap_deg` | `2` | 小节线簇合并间距（deg） |
| `mark_repeat_dot_row_tol_deg` | `0.35` | 圆点中心到 1.5/2.5deg 行的容差（deg） |
| `mark_repeat_dot_reach_deg` | `1.2` | 圆点相对线簇的搜索半径（deg） |
| `mark_boundary_tol_deg` | `0.8` | 线簇中心到 box 右缘的容差（deg） |
| `mark_thick_line_deg` | `0.35` | 粗线（终止线）厚度下限（deg） |
| `mark_text_digit_accept` | `0.75` | 印刷小号数字模板分下限（0..1） |
| `mark_beat_type_digit_accept` | `0.75` | 拍号数字模板分下限（0..1） |
| `mark_stroke_peak_ratio` | `0.6` | 竖笔列投影峰值比例（0..1） |
| `mark_stroke_merge_px` | `2` | 相邻竖笔列合并间隙（px） |
| `mark_stroke_min_width_deg` | `0.06` | 竖笔宽度带（deg） |
| `mark_stroke_max_width_deg` | `0.4` | — |
| `mark_stroke_pair_gap_deg` | `0.9` | 双笔配对最大间距（deg） |
| `mark_stroke_align_tol_deg` | `0.3` | 双笔齐平容差（deg） |
| `mark_text_band_up_deg` | `3.4` | 谱表上方文字带：上界（deg） |
| `mark_text_band_gap_deg` | `0.5` | 文字带下界距谱线顶（deg） |
| `mark_text_glyph_min_height_deg` | `0.45` | 文字字形高度带（deg） |
| `mark_text_glyph_max_height_deg` | `1.8` | — |
| `mark_text_glyph_min_aspect` | `0.1` | 文字字形宽/高带 |
| `mark_text_glyph_max_aspect` | `1.5` | — |
| `mark_text_glyph_min_area_deg2` | `0.005` | 文字字形面积下限（deg^2） |
| `mark_text_token_gap_deg` | `0.35` | 文字 token 内字形间隙（deg） |
| `mark_x_times_back_deg` | `5` | xN 候选区：末格右缘向左（deg） |
| `mark_x_times_forward_deg` | `3` | xN 候选区：末格右缘向右（deg） |
| `mark_ending_bracket_min_width_deg` | `5` | ending 括号宽度下限（deg） |
| `mark_ending_bracket_max_height_deg` | `1.2` | ending 括号高度上限（deg） |
| `mark_ending_bracket_min_thin_ratio` | `4` | 括号宽/厚比下限 |
| `mark_ending_bracket_min_lift_deg` | `1.2` | 括号中心离谱线顶下限（deg） |
| `mark_ending_hook_min_drop_deg` | `0.35` | 端点钩向下最短长度（deg） |
| `mark_ending_hook_max_width_deg` | `0.25` | 端点钩横向容差（deg） |
| `mark_ending_pass_search_deg` | `2.5` | pass 数字搜索窗宽（deg） |
| `mark_navigation_min_glyphs` | `3` | 导航候选最少字形数 |
| `mark_navigation_min_width_deg` | `2.5` | 导航候选最小 token 宽（deg） |
| `mark_printed_anchor_exclude_deg` | `2` | 与格首锚点重合的排除半径（deg） |

#### `[skeleton.printed]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `printed_band_min_deg` | `0.35` | 号底边到谱线上线的位置带（deg） |
| `printed_band_max_deg` | `3` | — |
| `printed_search_min_deg` | `0.2` | 宽搜带（记录位置带外原因用）（deg） |
| `printed_search_max_deg` | `3.6` | — |
| `printed_anchor_tol_deg` | `0.5` | 号中心到小节线的最大水平距离（deg） |
| `printed_glyph_min_height_deg` | `0.6` | 印刷号字高带（deg） |
| `printed_glyph_max_height_deg` | `1` | 上界与 video_printed_glyph_max_height_deg 取 max 作为统一上限 |
| `printed_glyph_search_min_height_deg` | `0.35` | 宽搜字号带（deg） |
| `printed_glyph_search_max_height_deg` | `2.6` | — |
| `printed_glyph_min_aspect` | `0.12` | 印刷号宽/高带 |
| `printed_glyph_max_aspect` | `0.9` | — |
| `printed_glyph_min_area_deg2` | `0.008` | 印刷号面积下限（deg^2） |
| `printed_merge_gap_deg` | `0.6` | 多位数合并：水平间隙（deg） |
| `printed_merge_dy_deg` | `0.15` | 多位数合并：底边差（deg） |
| `printed_merge_dh_ratio` | `0.1` | 多位数合并：字高差比例 |
| `printed_max_digits` | `4` | 印刷号最多位数 |
| `printed_digit_accept` | `0.75` | 模板分下限（0..1） |
| `printed_digit_margin` | `0.05` | 第一名与第二名分差下限（0..1） |
| `printed_first_cell_inset_deg` | `0.5` | 首格左界内缩（deg） |
| `printed_sort_key_median_ratio` | `4` | key > 已知 key 中位数 × 该倍数 → 丢弃 |
| `printed_sort_key_chain_jump_ratio` | `6` | 相邻已知 key 跳变 > 中位跳变 × 该倍数 → warning |

#### `[skeleton.count]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `count_band_up_deg` | `3.3` | 计数带：谱线上线以上（deg） |
| `count_band_bottom_deg` | `0.05` | 计数带下界（deg） |
| `count_digit_min_height_deg` | `1.4` | 计数字形高度带（deg） |
| `count_digit_max_height_deg` | `3.2` | — |
| `count_digit_min_aspect` | `0.35` | 计数字形宽/高带 |
| `count_digit_max_aspect` | `1.05` | — |
| `count_digit_accept` | `0.45` | 模板分下限（0..1） |
| `count_hole_centroid_tol` | `0.18` | 最大内孔纵向重心容差（0..1） |
| `count_bottom_clear_px` | `2` | 字形底边离搜索带底边的最小距离（px） |
| `count_merge_gap_deg` | `0.6` | 两位数计数的合并间隙（deg） |
| `count_merge_dy_deg` | `0.15` | — |
| `count_merge_dh_ratio` | `0.1` | — |
| `count_max_digits` | `2` | 计数最多位数 |
| `count_bar_min_coverage` | `0.5` | 多小节休止粗条：行覆盖率下限（0..1） |
| `count_bar_min_run_ratio` | `0.5` | 粗条：行内最长连续墨迹/格宽下限（0..1） |
| `count_bar_min_thickness_deg` | `0.2` | 粗条：厚度下限（deg）；须明显厚于谱线光栅 |
| `count_bar_max_glyph_ratio` | `0.02` | 粗条列跨度内除谱线/粗条外的墨占比上限（音符/符干/beam） |
| `count_bar_row_pad_px` | `2` | 谱线行 ±px 不计入粗条（px） |
| `count_line_row_pad_px` | `1` | 擦谱线行时上下各扩的像素（px） |

#### `[skeleton.video]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `video_printed_band_min_deg` | `0.3` | V 视频尺度：位置带下界（deg） |
| `video_printed_glyph_min_height_deg` | `0.8` | V 视频尺度：字高带（deg） |
| `video_printed_glyph_max_height_deg` | `1.7` | 视频模糊上包络：与 P 上界取 max 作为统一上限 |
| `video_printed_digit_accept` | `0.55` | V 视频尺度：模板分下限 |
| `video_printed_merge_gap_deg` | `0.8` | V 视频尺度：多位数合并间隙（deg） |
| `video_printed_merge_dy_deg` | `0.25` | — |
| `video_printed_merge_dh_ratio` | `0.25` | — |
| `video_printed_anchor_tol_deg` | `0.65` | V 视频尺度：锚定容差（deg） |
| `video_printed_relaxed_number_cut` | `true` | 号行搜索带改用局部灰度阈值 |
| `video_printed_local_cut_offset` | `25` | 局部阈值 = 带均值 − offset（灰度级 0–255） |
| `video_printed_local_cut_max_raise` | `25` | 相对页级 cut 的最大抬高（灰度级） |
| `video_printed_local_cut_min` | `80` | 局部阈值下限（灰度级） |
| `video_printed_local_cut_max` | `235` | 局部阈值上限（灰度级） |
| `video_printed_split_merged_digits` | `true` | 粘连数字按列墨谷拆字 |
| `video_printed_merged_min_aspect` | `1.05` | 宽/高超过它才尝试拆 |
| `video_printed_merged_max_aspect` | `2.2` | 超过它不拆（不是两位数） |
| `video_printed_merged_window_min_ratio` | `0.3` | 拆字谷搜索窗：块宽比例下界 |
| `video_printed_merged_window_max_ratio` | `0.72` | 拆字谷搜索窗：块宽比例上界 |
| `video_printed_merged_valley_ratio` | `0.5` | 谷列墨数 ≤ 比例×中位列墨数才拆 |
| `video_printed_merged_max_digits` | `4` | 拆字最多位数 |
| `video_printed_recovered_digit_margin` | `0.04` | 新增 token 首名−次名分差下限 |
| `video_printed_recovered_center_gap_deg` | `0.8` | 与页级 token 中心距下限（deg） |
| `video_count_cut_ratio` | `0.7` | V：计数分段阈值 = cut * 该比例（0..1） |
| `video_count_merge_gap_deg` | `0.8` | V：两位数计数合并间隙（deg） |
| `video_count_merge_dy_deg` | `0.25` | — |
| `video_count_merge_dh_ratio` | `0.25` | — |
| `video_count_bar_min_coverage` | `0.4` | V：粗条三闸放宽 |
| `video_count_bar_min_run_ratio` | `0.3` | — |
| `video_count_bar_min_thickness_deg` | `0.35` | deprecated（M2）：粗条厚改为 ≥3×实测线厚（夹 0.15–0.50deg） |

## 5. 导出（dump / review）

`dump(result, DumpOptions{dir, json, images})`：

```
skeleton.json                 # schema_version=1；meta(systems/clef/key/time/time_sig_events/
                              #  signature_glyphs/barlines/repeat_counts/endings/navigations/
                              #  multi_rests) + measures(+time+glyph_exclusions) + warnings
measure_XXX.crop.png          # 每个显示格裁片
```

- `systems[] = {index, page, band, deg, rows[]}`：行线位只在 `rows[].lines`（不再复制首行
  `staff_lines/tab_lines`）；`rows[]` 的 header 字段是检测/复核视图，语义真相在 `meta.*`。
- **P3 条件字段（只增不改）**：本次 build 至少有一条 system 来自 purify
  （`from_purify=true`）时，顶层多一个 `"contract": "purify_systems_v1"`，且 `systems[]` 的
  **所有**条目都带 `from_purify`(bool)、`deg_estimated`(bool)、`merged_from[]`(frame/y0/y1)、
  `merge_confidence`(0..1)；混合页里走旧检测的条目写 `false/false/[]/1.0`。纯旧路径（默认运行或
  `systems_from_purify=false`）**不输出**这些键，schema 与旧版逐字节一致（回归门依赖它）。
  坐标：消费 purify 时 `band`/`rows[].lines` 都是当前净化页坐标（restack 时为重排页）。
- `measures[] = {index, printed, page, system, box, deg, tab_box?, rows[], multi_rest_count,
  time?, glyph_exclusions?, header_clipped}`：measure 输入契约字段（image/staff_image/tab_image/
  staff_lines/tab_lines/deg/index/staff_local_box/tab_local_box/glyph_exclusions）不进 JSON；
  `staff_box` 已删除，`tab_box` 只供 review 标注，measure 不读页面坐标。

`review_dump` 已删除：人工审核图统一由 CLI 写 `page_XXX.<stage>.review.png`（见 manual_review_spec）。

CLI：`aiaomr run --until skeleton --dump ... --review --review-root ... --review-group ...`。

## 6. Assessment 门（P 3 单元 / hanabi）

- P：kletka / night_dancer / old_man_and_sea（truth_scope 限印刷 1–38）。
  门：`measure_count`（sum）、`system_count`、`structure_f1`（P0 marks，人工核对图面；
  kletka 的反复 GP5 无标志，按图面 expected）、`clef_key_time_ok`、`multirest_exact`、
  `crop_ok`、`deterministic`、`fatal_free`；printed/system 只记录。
- V/hanabi：`sum(multi_rest_count)==107` 硬门；同时看 P0 marks/printed 链/裁片非空。
- yuai/stay_with_me：dev-only smoke（页/系统/裁片非空、review 可看），不进准确率门。
- expected 文件：`assessment/<class>/<unit>/expected/skeleton.json`（语义 only，不存像素框）。

## 7. 已知边界（M2）

1. `configs/skeleton.toml` 已接线（S9，`src/skeleton/config.cpp`；CLI 合并该文件；
   缺键回退默认、坏类型报错）。新增阈值必须同时加键与消费者。
2. V/hanabi：显示格 69 / `sum=107` 已达标；仍有 1 格印刷号 104 因播放头粘连未读出
   （`printed=0` + 链 warning，不猜），V header（调号/拍号）不硬门。
3. review 的 marks 像素位置是 M2 hook（barline=格右界、其他=格上方），等 S3 输出位置后替换。
4. 裁片超 `max_crop_px` 只 warning 不缩放；S 类未验证。
5. 全页大图依赖 P 净化 8192 长边；4096/denoise 下细线会丢。
6. `meta.multi_rests.first_measure` 是印刷号（无印刷号时退回显示格 index）；与
   `BarlineMark.measure`（显示格 index）语义不同，api.hpp 有注释。
7. hanabi 拼接页 sys4 的裁片只有 2 根 TAB 弦（purify 选帧缺陷，见 M2 review §5）。


