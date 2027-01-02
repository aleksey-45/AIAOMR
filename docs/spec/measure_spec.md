# measure 实现规范（measure spec，TAB-only 阶段）

> 状态：TAB-only 已实现（初稿 2026-11-17；2026-12-19 文档校正）。**TAB 读取只输出机械列事实，
> 不产出时值/Beat/小节自洽；时值/Beat/对齐由 assemble 从 staff 符号推导。**
> 上级设计见 [outline.md §1.5](../architecture/outline.md)；本文是编码依据。

## 0. 范围

- 输入：一个小节的显式投影 `skeleton::MeasureInput`（A4；A12-2 起四个 reader 只收它）+ `MeasureContext`；**TAB 读谱为主，另由 staff 子阶段读五线谱符头/符干/横梁与休止**。
- 输出：该显示格的 TAB 事实——按 x 从左到右的列，每列是同时发声的音（弦号/品位/连音/闷音）。
  `MeasureData` 不含 Beat/时值字段；`time_beats/time_beat_type` 只透传 skeleton 拍号。
- 不做：时值、Beat、小节拍号自洽、跨小节连音、多小节展开（这些归 assemble 拼装层）。
- 对所有谱面都要能尝试：P（扫描谱）与 V（视频拼接页）走同一套代码，差异只由成像域/模板和裁片
  尺度决定；V 不承诺准确率，只保证不崩、有可复核证据。

## 1. 输入契约（层间边界，A12-2）

四个单格 reader（`read_measure` / `read_staff_symbols` / `read_rests` / `audit_measure`）
**只收** `skeleton::MeasureInput`（A4 显式投影；A12-2 全量切换）。`MeasureInput` 的契约字段：

| 字段 | 用途 |
|---|---|
| `image` | 小节裁片（已裁掉 header），只读像素（来自窗口 `MeasureCropImages`） |
| `staff_image` / `tab_image` | 首个 staff / TAB 行裁片（多行系统时优先用；缺省回退 `image`） |
| `tab_lines` | 4–6 根 TAB 弦的裁片内 y（升序；相对 `tab_image`，无该图时相对 `image`） |
| `staff_lines` | 五线 y（相对 `staff_image`；仅 `read_rests`/staff 子阶段使用） |
| `deg` | 谱线间距 px（尺度归一基准之一） |
| `index` | 报告编号 |
| `glyph_exclusions` | 本格内已识别字形的局部排除区（系统内拍号变更等），裁片坐标；检测跳过 |
| `box` / `staff_local_box` / `tab_local_box` / `rows` | 裁片框、子图/行局部框、行结构（多行 staff/rest；T15 元数据） |
| `row_images` | 与 `rows` 同下标的行图（T14 清理行图；缺图按 `local_box` 从 `image` 现裁） |
| `slide_margin_left` / `slide_margin_right` | TAB 滑线跨格邻域条（仅 `read_measure`） |
| `time_beats` / `time_beat_type` | 本格生效拍号（0=未知）；只透传，不参与判定 |
| `multi_rest_count` | >1：多小节休止格（阶段编排按契约跳过读取） |
| `MeasureContext.strings` | 弦数（TAB 弦号：1=最低音弦） |
| `MeasureContext.time_beats/time_beat_type` | 本格生效拍号（0=未知）；TAB 读数不用，只透传到 `MeasureData.time` |

`MeasureInput` 不含 `MeasureCrop` 的页面/全局视图字段（`page/system/printed/header_clipped/
tab_box`）。页窗口流式化后，阶段入口改收 `const skeleton::ScoreMeta&` +
`const skeleton::MeasureCropWindow&`（整格几何数据 + 仅本窗口有效的 `MeasureCropImages`）；
measure 只按 `MEASURE_ALLOWED_FIELDS`/`MEASURE_ROW_ALLOWED_FIELDS` 白名单读 `MeasureCrop`/
`MeasureRow`，不读图像字段（像素只从 `MeasureCropImages` 取）。唯一投影入口是
`read_measure_cells`/`read_staff_cells`/`read_measure_rows`（`api/cells.cpp`/`row_cells.cpp`）
内的 `skeleton::measure_crop_input(crop, images)`；
相邻对由 `skeleton::measure_neighbor` 投影成 `MeasureNeighbor` 显式传入
`complete_cross_measure_connectors(crops, neighbors, symbols)`。该契约由
`tools/check_layers.py`（静态扫描）约束；旧 measure seam 测试已随 2026-12-19 测试清理删除。
多行 staff 的行偏移用 `MeasureRow.local_box`（相对 `image`），不读 `box`。
子图帧与多行（T15/T16）：单行 `staff`/TAB 分别用 `staff_image`/`tab_image`，缺图时按对应
`*_local_box` 从 `image` 现裁。**多行系统（T14 multi-staff）的清理行图在窗口
`MeasureCropImages.rows[]`（与 `MeasureCrop.rows` 同下标；`keep_crop_sub_images=false` 时
owned crop 行仍填；`row.lines` 相对行图；`local_box` 相对 `crop.image`）**，不是从未清理的
`crop.image` 现裁；T16 读目标行图、T17 读全部 kept 行图（不合并）。`staff_image/staff_local_box/staff_lines` 兼容字段始终指向目标 staff 行，
`tab_image/tab_local_box/tab_lines` 指向目标轨 TAB 行；legacy 1staff+TAB 路径 `rows=[]`，
`staff_image` 仍为页图裁片（旧行为不变）。

`MeasureRow` 元数据（T15 生成、T16/T17 透传；T23 起 clef/key 为生效值）：
`kind/box/local_box/lines` 之外带 `track/staff/instrument/transpose_semitones/target/
row_index/clef/clef_explicit/key_fifths/key_explicit`；`row_index` 是 `SystemLayout.rows`
下标；`target` 每系统恰一个 kept staff 行（TAB/kNumber=false）；`track/staff/instrument/
transpose` 为已解析的有效值（keys/piano 同轨不同 staff、目标 bass 省略 instrument→bass、
transpose=-12）。`clef/clef_explicit/key_fifths/key_explicit` 从 T15 header 证据经 T23
逐格传播为生效写谱值（`explicit=false`=unknown≠0；`key_fifths=0` 为合法 C/Am）。
`MeasureInput.rows` 原样拷贝 `MeasureRow`（A4 投影；含上述元数据），`row_images` 原样拷贝
窗口 `MeasureCropImages.rows`；目标缺失/多 target/
track 与 meta 不一致由 measure 的 `validate_target_rows` 报 `E_MEASURE_FAILED`。
**T20/T25 更新**：逐行 header clef 的 treble 判定在 F 路径返回 bass 时仍会复检高谱号带
并覆盖假 bass（Hello 的 vocal/trumpet/alto/keys-top/piano-top=treble，trombone/
keys-bottom/piano-bottom/bass=bass；guitar treble-8 仍为 bass，已知 gap）。keys/piano
双 staff 的 T17 行读取/元数据不变；GP7 写层把同一 Track 的 staff0/staff1 写成两个 Staff
（各自有效 clef；写谱 key 在 `MasterBar` 跨轨共享，冲突记 `key_conflict`），见
`gp7_format_notes.md` §2/§3。

补充（多行小节）：`MeasureInput.rows` 是小节垂直结构；没有 tab 行（如 `staff,staff` 钢琴双谱表）时
TAB 读数**不在本谱范围内**：不调用 `read_measure`，该格 `columns=[]`、`abstain=nullopt`，
只记 `tab_row_missing` warning（不画红 X、不影响 staff/rests）。T16 起 **不再合并多 staff 行**：
`read_staff_symbols`/`read_staff_cells.symbols` 只读 target 行（T16 目标链），`read_staff_rows`
逐 kept staff 行独立返回 row-local `StaffRowSymbols`；T17 `read_measure_rows` 逐 kept 行读
symbols+rests（见 §4.1）。

A2/A12-2 阶段编排（`read_measure_cells(meta, window, inputs, options, staff_symbols)` /
`read_staff_cells(meta, window, inputs, options)` / `read_measure_rows(meta, window, ...)`）：
多小节休止、无 TAB 行、audit 调度、staff 行选择与
相邻对跨小节弧都在 measure 层内完成。入口在层内用 `skeleton::measure_crop_input(crop, images)`/
`measure_neighbor` 投影，再只把 `MeasureInput`/`MeasureNeighbor` 传给 reader 与
`complete_cross_measure_connectors`；`time_*`/`multi_rest_count` 由调用方经 `MeasureCellInput`
显式传入。CLI 只传窗口 `MeasureCropWindow` + `ScoreMeta` + `MeasureCellInput`，做失败项映射、
事件与汇总；窗口按页边界切，跨小节弧只在同页同 system 的相邻对补检。

A4/A12-2 坐标/投影契约：

- 显式投影：skeleton 公共 `MeasureInput` + `measure_crop_input(crop, images)` 只复制 measure/assemble
  契约字段（含 `box`、`time_beats/time_beat_type/time_source`、`multi_rest_count`；不含
  `page/system/printed/header_clipped/tab_box`）。A12-2 起四个单格 reader 已改收
  `MeasureInput`；`MeasureCrop`（几何/数据）+ `MeasureCropImages`（窗口像素）只留在 skeleton
  公共 API（`SkeletonResult`/dump/review）。
- 相邻对：`complete_cross_measure_connectors(crops, neighbors, symbols)` 只收
  `span<const skeleton::MeasureInput>` + `span<const skeleton::MeasureNeighbor>`；pair 几何由
  `skeleton::measure_neighbor(left, right)` 显式投影（`same_system/gap_px/overlap_px/
  min_height_px`），measure 不读 `page/system/box`；`tools/check_layers.py` 的 A7 6 处
  `TODO A4` 豁免已删除（`CONTRACT_EXEMPTIONS` 为空）。
- 页面 x 单源：`skeleton::staff_frame_offset/staff_page_x`、`skeleton::tab_page_frame/
  tab_page_x`。staff：多 staff 行（可读行 = kind=staff、lines≥2、local_box 非空；
  keep=false 仅 local_box）时符号已在 `crop.image` 帧、偏移 0；单 staff 行相对 staff 子图，
  偏移 = `staff_local_box` 左上角（缺框=0）。TAB：`tab_page_frame` 的 x = box.x +
  tab_local_box.x，宽 = tab_image 宽 → tab_local_box 宽 → crop.image 宽（= `read_measure`
  实际读取的 TAB 图宽，`x_ratio` 以它为分母）。assemble 事件 x 与 review 标注共用这些 helper。
  `crop.box` = 裁片框（页面坐标，= image 左上角），不是切分网格框。
- 坐标帧（P0-14）：rests/hook/dot 的 box 在 `crop.image` 帧，review 只加 `crop.box` 偏移
  （不能再加 `staff_local_box`）；staff 符号单行加 staff 帧、多行按裁片帧；TAB evidence 加
  tab 读取帧。

## 2. 数据契约

```cpp
enum class SlideKind { kIntoFromAbove, kIntoFromBelow, kOutUpwards, kOutDownwards,
                       kShiftSlideTo, kLegatoSlideTo };
struct TabNote  { int string; int fret; bool tied{false}; bool mute{false};
                  std::optional<SlideKind> slide_in; std::optional<SlideKind> slide_out; };
// string 1=最低音弦；slide_in/out = 数字左右两侧检测到的滑音斜线（无则 nullopt）
struct TabColumn{ float x_ratio; std::vector<TabNote> notes; double confidence{0.0}; };
struct MeasureData { int index; int time_beats{0}; int time_beat_type{0};
                     std::vector<TabColumn> columns;
                     std::vector<Evidence> evidence; std::optional<Abstain> abstain;
                     std::vector<Warning> warnings; };
struct MeasureContext { int strings; int time_beats{0}; int time_beat_type{0}; };
```

- 拍号排除区：`read_rests`/`read_staff_symbols` 先按 `crop.glyph_exclusions` 把对应像素从二值/浮点
  墨图中抹掉（多 staff 行时换算到行裁片坐标）；休止候选框与排除区相交时记
  `rest_timesig_glyph` evidence 并跳过，避免系统内拍号数字被当休止/符头。
- `time_*` 只透传（dump 出 `"time"`，供 assemble 拼装时值与写出）；不参与 TAB 读数；
  TAB 读取本身不产生 Beat/时值。

- `columns` 按 `x_ratio` 升序；同列 `notes` 按弦号排序；空 `columns` = 该格没有 TAB 数字
  （休止/多小节休止格），**不是** abstain。
- `x_ratio = 列中心 x / TAB 读取裁片宽`（`read_measure` 实际读的图宽：`tab_image` 宽 →
  `tab_local_box` 宽 → `crop.image` 宽），0..1；只在裁片内归一化，不依赖页面坐标/页宽。
- `tied`：TAB 的 `(3)` 括号音（不重新弹响）；`mute`：闷音 `x`（走 §3.2 分类评分门控与 §4 流程）。
- `abstain` 只用于"整格 TAB 不可扫"（扫描不可用/带太小/弦数不一致等），带原因码；0/1 条 TAB 线
  属 Error `missing_tab_lines`（不是 abstain）。
- 弦数不一致（`crop.tab_lines.size() != context.strings`）：保持 abstain（原因码
  `tab_strings_mismatch`），同时写同名 warning，便于和"真读不出"区分；不改读数语义。

## 3. 归一化口径（重点）

### 3.1 单位归一（不用绝对像素）

所有几何阈值都以 **TAB 弦距** `tab_spacing` 为单位（`tab_lines` 相邻中位间距 px）：

- 带范围：`tab_lines.front()-0.5·spacing` 到 `tab_lines.back()+0.5·spacing`；
- 块宽/高/面积：`block_*_deg × spacing`；
- 弦号判定：块中心到最近弦线 ≤ `string_center_max_deg × spacing`；
- 滑弦剔除：同弦中位高/宽的比例（无量纲）；
- 多字形合并间隙、列合并间隙：`× spacing`。

`deg`（五线间距）只作尺度参考/配置单位来源，TAB 判据统一用弦距，天然支持 P/V 不同缩放。

### 3.1.1 TAB 数字/括号统一比例带（M3）

P/V 共用同一套比例判据（不再按 class 两套绝对表）：

- 数字块：宽 `0.25–0.80 × spacing`、高 `0.68–1.00 × spacing`，另加无量纲 aspect
  `宽/高 ∈ [0.20,1.60]`（单字≈0.6–0.75、两位粘连块可到 ~1.5；过宽/过细残片挡掉）；
  面积下限仍 `block_min_area_deg2 × spacing²`。
- 括号 `(3)`/`(12)`：高 `0.80–1.60 × spacing`、宽 ≤`0.35 × spacing`，另加形状条件
  **“没有贯穿全高的竖笔”**（单列墨迹高度 < 0.92 × 字形高）——括号是弧线，弧的任一列最多
  0.75–0.88 倍字高。这条不能省的实测原因：视频字体（da_shi/stay）的品数字 “1” 是
  w≈0.345 spacing、h≈0.86 spacing 的窄高竖笔，完全落在括号尺寸带里；只按宽高判定会把
  整首的 1 当括号剥掉（da_shi 曾丢 83 个 1，并且 “10/12” 被读成 “0/2”）。P 窄品数 “1”
  （h≈0.77 spacing）本来就在包络外，不受影响。
- 五个旧 `video_block_*`/`video_paren_*` 配置键已删除（M3 起不再参与几何判定）；P/V 共用同一套
  数字块几何与括号包络（常量在 `digits/candidates.cpp`），V 差异只保留软模板/细笔画。

### 3.2 字形归一化（模板匹配前的固定流程）

1. **mask 来源**：TAB 带内二值掩码（灰度 < 自适应阈值 `cut`）的连通域外接框；
   括号 `(3)` 先按形状剥离（只统计数字字形）。
2. **二值化**：mask 非 0 → 1（归一化前不再做灰度加权）。
3. **等比缩放**：`scale = min(16/w, 24/h)`，按面积平均（area-average box filter）
   缩放到 `round(w·scale) × round(h·scale)`；**不拉伸长宽比**。
4. **居中 + padding**：置于 16×24 画布中心，四周补 0（`offset=(canvas-resized)/2`）。
5. **高斯模糊**：对整张 16×24 画布做可分离 5 抽头高斯
   （核 `[1,4,6,4,1]/16`，σ≈0.8，边缘复制）；padding 的 0 也参与卷积。
6. **L2 归一**：`canvas / ||canvas||₂`；模板侧同样归一。
7. **相似度**：cosine；每个数字取所有模板变体的最大值。双闸：`accept_min`（最高分下限，
   默认 0.75）与 `margin_min`（第一/第二名分差下限，默认 **0.02**，沿用旧 v0 口径），
   两者都过才判该数字；否则原因码 + abstain 该块。

模板数据格式（`src/common/glyph_match/digit_templates.cpp` 的 `tab_soft_digit_templates()` 与 `text_digit_templates()`）：

- 规范化画布 **16×24、行优先**、**2 hex/像素（6bit 灰度）**；数据每数字 **3 个**：
  1 个中心模板 + 2 个差异较大的特殊变体（分类时取 3 个变体的最高分）。
- 候选池四类：P 三曲实测（truth 反推 k-means）、P/staff_gallery（GP8 600dpi 合成页，GP truth
  反推）、旧印刷号二值模板多粗细变体、SVG 冷启动字形（`assets/glyphs/*.svg`，旧 v0 资产）。
  离线在 16×24 画布上按余弦距离取中心（medoid）+ 两个最远来源变体，数据已冻结进
  `src/common/glyph_match/digit_templates.cpp`，来源与选法写在模板文件头。
- P 三首真实扫描谱没有 0/4/9 品位，这几类的中心/特殊来自 gallery 与 SVG；gallery 与 V 视频
  截图是同一套刻印字形（同字 16×24 余弦 ≥0.98），V 的 9/0/4 等同形字直接受益。
- **闷音 X**：和品数走同一条分类链（标签 10，模板来自 SVG 资产 `x.svg`，并入同一模板文件）。
  每个候选都同时用数字假设（0–9）与 X 假设（0–9+X）各分类一次；只有**单候选、非括号**、X 假设
  accepted 且明显优于最佳数字（X−最佳数字分差 ≥ `kMuteOverDigitMarginMin=0.10`，或数字假设本身
  不 accepted）时才判 mute，否则回落到数字假设——不再用“X 单独候选带/x_like 候选才允许 mute”
  作为分类门（`x_like` 只用于候选生成与不并块）。X 尺寸随刻印字体变化：细体 `x` 比数字矮
  （alphaTab 实测约 `0.49×0.56` 弦距），粗体 `x` 更宽（GP PDF 约 `0.77–0.80×0.86–0.89` 弦距，
  V 视频 `tenshi` 约 `0.64×0.79` 弦距）。候选入口包络（`digits/candidates.cpp`）取宽 `0.42–1.05`、
  高 `0.48–1.05` 弦距、双向宽高比 ≤`1.35`、面积 ≥`0.06` 弦距²，且 `x_like` 不走滑弦斜线剔除、
  不并数字块；该包络只作候选入口与过滤边界，判为 X 时块 `mute=true`、`value=0`（不猜品位，JSON `mute:true`，evidence
  kind=`tab_mute`、label=`X`）。多字形块或括号内出现 X accepted → 不猜（glyph_unreadable）。
  历史分类级实测（P/V 语料）：V 的 16 个真实 X 全部判 mute；4215 个数字分量中 X 从未领先，无误判 mute。
  2026-12-30 候选级补充实测（修复 `x_like` 尺寸带与滑音误删前，`x` 在 `plan_b`/`yuushinron`/
  `go_go_maniac` 全量 `tab_mute` 检出为 0；修复后对照 `kletka`/`night_dancer` 等无 X 单元仍为 0 误报，
  逐单元效果以当前 A/B 报告为准）。
- **5/6、6/8 防混淆（负向证据）**：V 视频里 5 与 6、6 与 8 的模板分常只差 0.001–0.03，普通双闸会拒。
  只在 top1/top2 恰为该对且分差 <0.05、调用方 margin 闸 ≤0.05 时启用：
  1) 5/6：从 5/6 模板统计"5 有墨且 6 无墨"和"6 有墨且 5 无墨"像素集，字形在两集合的覆盖率差
     ≥0.10 时选覆盖高者（正向加分/负向扣分）；覆盖不足时退回结构特征（前 40% 行有接近满行
     墨迹 → 5，否则 6），仍不明确则拒收。
  2) 6/8：同一 16×24 归一化画布、同一判别性像素覆盖率口径（有效像素 ≥8、覆盖率差 ≥0.10），
     从 6/8 模板统计"6 有墨且 8 无墨"/"8 有墨且 6 无墨"像素集；8 没有 5 的顶横杠特征，**不做
     `top_bar` 回退**，覆盖率不可判时保持拒收（不猜）。
  不新增阈值、不改 `accept_min`/`margin_min`。其它数字类**不做**额外防混淆（只做 5/6 与 6/8）。
- **括号带**：统一包络，高 `0.80–1.60 × spacing`、宽 ≤`0.35 × spacing`，并要求无贯穿全高的
  竖笔（见 §3.1.1；常量在 `digits/candidates.cpp`）。P/V 不按 class 分叉。

### 3.2.1 16×24 字形模板格式（统一记录/解码，分域匹配）

- 16×24 归一化字形模板统一为 `common::GlyphTemplate{width,height,label,encoding,hex}` +
  `common::decode_glyph_template`（`include/aiaomr/common/glyph_template.hpp` /
  `src/common/glyph_template.cpp`）。编码只描述存储：`kBinaryPacked`（skeleton 印刷数字、拍号主/补充）、
  `kSoftNibble`（skeleton 计数粗衬线软模板、staff BLSME 符头原型）、`kSoft6Bit`（TAB 数字/闷音软模板）。
- 各域仍保留自己的归一化/匹配/阈值（印刷数字单字识别实现统一收拢在 `common/glyph_match`）：TAB 用
  `GlyphClassifier` 的 letterbox + blur5 + L2 + cosine + margin + 5/6、6/8 签名；skeleton 印刷号/计数用
  `normalize_digit_mask_cv`/`normalize_digit_soft_cv` + `classify_printed_digit`/`classify_count_glyph`
  （三粗细变体取最高分 + 孔洞先验）；marks 的拍号数字仍用 `normalize_mask`/`canvas_cosine` 与模板取
  最高分。不强行合并签名与阈值。
- TAB 去重后 31 张：0–9 每类 1 中心 + 2 特殊（D4/D9 各 1 张逐字节重复已删）+ 闷音 X 3 张；
  skeleton：印刷数字 10、拍号主 2、拍号补充 7、计数软 7。
- 不属于该格式：staff 符头/休止使用 BLSME 真实字形资产的变尺寸匹配，不套 16×24 统一记录：
  - **head（2026-12-22 B1）**：`src/measure/staff/head/head_prototype_data.inc`（compact hex 资产，
    56 行 / 14,163 B）保存 6 个 `common::GlyphTemplate` soft-nibble 原型（solid0/1、half0/1、
    whole0/1；每类偶数下标为 proposal，共 3 个初筛模板；复核每类对 2 个原型取 max NCC）及产品
    `kHeadClassFrames`（solid 1.32×0.84@−35°、half 1.32×0.96@−35°、whole 1.624×1.072@0°）。
    `head_templates.cpp::templates_for_deg` 按 deg 重采样匹配图 + 权重图（不旋转，不再现场生成
    合成椭圆/环；`compact_templates` 与 `kCoarseNccMin` 已删）；`HeadFrame` 与匹配图解耦，只供
    几何 mask/audit/review 椭圆与 stem 锚点。细节见 §4。
  - **rest**：`src/measure/staff/rest/rest_template_data.inc` 为 compact 扁平 ASCII
    （'#'=ink、'.'=paper；11 原型：quarter 2 / eighth 3 / 16th 3 / 32nd 3，每类首个为 proposal，
    共 4 proposal + 7 verifier；按 `deg/17` 重采样）。16/32 走整字形模板，**不再由 eighth+hooks
    派生**；`rest_template.cpp` 做单模板初筛 + 同类多原型复核，`rest_template_match.cpp` 仍是
    shared 1px 容差评分内核（coverage/precision/score）。
  - accidental（ASCII 二值 sharp/flat/natural，按候选框重采样）共用 `common::glyph_match` 内核。
  这些是变尺寸字形匹配，强行套 16×24 记录会改行为。

### 3.3 列归一

- 同列判定：块中心 `|Δx| ≤ columns.chord_gap_deg × spacing`；否则新列。
- 列顺序按中心 x 升序；`x_ratio` 由 TAB 读取裁片宽归一（不随页面缩放变化）。

### 3.4 V 视频尺度（M3 后只保留成像域差异）

P/S 与 V 的数字块几何共用一套判据（宽/高/aspect，见 §3.1.1）；括号也统一一套包络
（§3.1.1 / `digits/candidates.cpp`），不再按 class 切换。V 的成像差异只影响分类器模板与局部灰度：

- **字形模板**：V 不再持有专用模板（原 V 软模板已删除）；与 P 共用 §3.2 的模板（每数字 3 个：
  1 中心 + 2 特殊，候选池含 gallery）。gallery 与 V 同为 GP8 刻印，补上 V 的 0/4/9；V 若出现
  新字体差异，按 holdout 流程补通用字体模板，不按曲目加模板。
- 限制：gallery 模板来自 P 合成单元，不进 V truth；现行独立 holdout 为 da_shi/stay_with_me/yuai
  （`core.splits.HOLDOUT_UNITS`，truth 仍为最小集），新增 V 曲目 / 重标定时只在改完后评一次，
  不回调阈值。
- 五个旧 `video_block_*`/`video_paren_*` 配置键已删除（M3 起不参与判定）；括号成像包络常量在
  `digits/candidates.cpp`。

### 3.5 page/truth 冲突登记

truth 与页面内容不一致时，不改 truth、不猜：在 `expected/measure.json` 写
`truth_conflicts{cells, printed, kind, reason, excluded_from}`；评估在列出的指标中排除这些格，
coverage 仍按全部 expected cells 计算。机制保留，但当前没有登记项：hanabi 于 2026-11-20
换用户真实 GP（`truth/hanabi.gp`，303 音 / 56 tie-in / 53 休止 beat）后，
旧 6 格（printed 85/89/93/97/101/105）的视频 TAB 与新 truth 逐格一致，`truth_conflicts` 已清空。

## 4. 检测流程

1. 校验 `crop.image` 非空/可解码、`crop.deg>0`、`tab_lines` 至少 2 条且严格递增且在裁片内；
   0/1 条线固定为 Error `missing_tab_lines`（`E_MEASURE_FAILED`，不进入扫描、不猜；1 条线也没有
   弦距可算）；`tab_lines` 数 ≠ `context.strings` → Abstain `tab_strings_mismatch`；
2. 连通域候选（带内、不抹弦线）→ 尺寸/面积/弦距过滤 → 括号剥离 → 两位数合并 →
   滑弦斜线剔除 → 数字/X 分类（双闸；X 走 §3.2 评分门控）；
3. 按 x 分列（§3.3），每列内按弦号排序；不可读块/越界块只进 evidence（原因码），不猜；
4. staff 子阶段（`read_staff_symbols`，独立于 TAB）：**BLSME 真实原型匹配（2026-12-22 B1）**。
   `src/measure/staff/head/head_prototype_data.inc` 保存 6 个 soft-nibble 原型
   `[solid0, solid1, half0, half1, whole0, whole1]`；每类偶数下标为 proposal（共 3 个初筛模板），
   复核对同类 2 个原型取 max NCC。`head_templates.cpp::templates_for_deg(deg)` 按 deg 重采样
   匹配图 + 权重图（不旋转、不再现场生成合成椭圆/环）；每类共享 `HeadFrame{width_deg,height_deg,
   angle_deg}`，几何 mask/audit/review 椭圆与 stem 锚点只读 frame，与匹配图解耦。
   **初筛**只扫 3 个 proposal：B1 新 3 个 class-specific floor `kProposalSolidNccMin=0.53`、
   `kProposalHalfNccMin=0.50`、`kProposalWholeNccMin=0.35`，分别是复核入口
   `kSolidCheckNccMin=.58`、`kHollowNccMin=.55`、`kHollowGeometryCheckNccMin=.40` 减 .05 的跨
   verifier 召回余量（outlier 字体 Leland whole / Engraver half 的 proposal0 可能弱于 verifier1；
   只影响初筛召回、不改变接受/拒绝）；coarse/refine/full-res 共用该 floor。**复核**在峰值附近 ±2px 对同类 2 个原生尺寸 verifier 原型
   各做一次 `matchTemplate`，取 max NCC 为 `prototype_score`（写 `HeadObservation.raw_ncc`/
   `RawNoteHead.raw_ncc`；不再是旧合成模板 raw NCC），并用类 frame 算实心墨/覆盖率/洞比/形状等
   观察量。家族硬门仍为 solid `kSolidNccMin=0.72`、hollow `kHollowNccMin=0.55`（本轮沿用旧值，
   C4 仍记 legacy，待 dev/C3 measured 重标）。`head.check.solid_interior` = prototype_score≥0.58
   且 frame 椭圆内部实心墨≥0.85；离谱线弱匹配（分数更低）无独立放行路径，只按主族门判定。
   空心入口 prototype_score≥0.40 进 `head.check.whole_note_geometry`（只收 HollowLarge：
   覆盖率≥0.82、洞比例≥0.18、实测宽高比 1.2–2.6、洞圆度≥0.65、质心偏移≤max(1.3px,0.10×实测头宽)）；
   `head.check.hollow_coverage_narrow` 为填洞覆盖率 [0.68,0.70) 且主洞形状干净的窄带检查。
   **B1 改动的 4 个阈值**：`kHalfHoleRatioMax` .62→.72、`kWholeHoleRatioMax` .48→.60、
   `kHollowCoverageMin` .80→.70、`kHollowCoverageCheckMin` .78→.68（BLSME frame 实测：half 原型
   洞比 .41–.67/真实页 .32–.41、whole .41–.55/真实页 .38、真实页 half 覆盖率 .72–.87；旧 .80 会漏
   .72–.79）；源码注释观测不是 p25/median/n_pos/n_neg 分布，C4 以 derivation 记录、非 measured。
   **加权 ZNCC（WZNCC）** 仍按 Σw(I−μIw)(T−μTw)/√(Σw(I−μIw)²·Σw(T−μTw)²) 计算（权重图：墨 1.0、
   1px 过渡 0.6、外环 2–4px 软带 0.2、更外围 0；空心洞内 0.5；谱线行降权 0.25，±2px 对齐取最大），
   但只在 decision accepted 后计算，供 `off_staff_min_evidence=0.78` placement/证据与
   `RawNoteHead.weighted_ncc`/`notehead_score` 诊断，不是实心/空心判定放行门。`RawNoteHead.raw_ncc`
   与 `weighted_ncc` 保留；扩展判定符头（`extended`，accepted && !raw）的分数写 staff.json evidence
   `notehead_score`（label `raw=… wz=…`），raw 通过符头不额外写 evidence。
   **B1 head 决策表（OCVDE 试点，2026-12-16）**：`src/measure/staff/head/decision.cpp` 把候选复核
   改为 `Observation → Candidate → Verification → Decision → Evidence`：`HeadObservation` 只放
   观察量（prototype_score、椭圆内实心墨、覆盖率/洞面积比/最大洞形状、实测头尺寸、凸包实心度
   `solid_shape_ok`、外圈白比例/侧白、豁免区位置；WZNCC 不属于 `HeadObservation`，只在 accepted
   后用于 placement/证据与诊断）；`evaluate_head` 对固定表一次执行、不短路（4 行具名
   检查：族硬门 `head.gate.family_ncc` + 上列 3 条表内检查规则（solid_interior /
   hollow_coverage_narrow / whole_note_geometry），每行 `rule_id/score/threshold/passed/reason`；
   不适用行 `passed=true` 且 reason `not_applicable`），并同批求值后置 gate（覆盖率 ≥0.70 或 [0.68,0.70) 窄带、
   洞比例/形状、实心凸包、豁免区/外圈白环/横向两侧白），产出 `Decision{accepted,extended,hollow,
   rule_id,reason}`（被拒取旧检查顺序第一道未过门）。4 条表内/placement 保留规则带 B6 trace 元数据并按旧触发
   条件写 trace；gate 行只进 Decision、不写 trace。
   `staff.symbols` 的网格容差/离谱线 placement 同属该表模型：`evaluate_head_placement` 产出
   `head.gate.grid_tolerance` 或 `head.placement.offstaff_tolerance` 行与放宽后容差。旧
   `gate_family`/`accept_hollow_candidate`/逐条 `record_trace` 分支、`CandidateEval` 及未读字段
   （`Hit.raw_ncc`、`HollowHoleStats.count/area/width/height`、`RingSides.total`、
   `CandidateContext.scratch`）已删除；决策表结构/rule_id 不变（BLSME 阈值与观察量见上）。
   实心凸包实心度 `solid_enough`（candidate.cpp）：只看 frame 椭圆内墨迹；无面积 >1 轮廓/低墨 →
   `best_solidity=0` → 拒绝（不再默认放行），阈值沿用既有 `.62`（非新增 C4 规则）；有墨但凸包
   实心度低于 `.62` 同样拒绝。
   `score_split_no_blank`（skeleton 未给 staff/tab 子图）时按 `tab_lines` 从整格兜底切出
   staff 带再读符号。
   谱线擦除（M6，`staff/staff_common.*`）：不再固定 `tol_px=1/max_thickness=3`。先实测
   谱线光栅厚度 `measure_staff_line_thickness_px(binary, staff_lines)`：沿每条谱线行按列
   （步长 cols/160）在 ±0.25×行距内找竖向暗 run，剔除 >max(3,round(0.25×行距))px 的跨符干/
   符头粗 run，取 run 厚度的中位，再用 [0.5×中位, 1.5×中位] 内的近中位过滤；返回 px 与
   deg=px/行距（样本 <8 返回 0）。`pure_staff_line_mask` 默认用实测参数：
   `tol_px=clamp(0.5×px,1.0,4.0)`、`max_thickness=clamp(max(3,round(1.5×px)),3,12)`；
   测不到时回退旧默认 1.0px/3px。`glyph_ink_without_staff_lines`、flag/head/accidental/rest
   的擦线路径都走同一入口。实测：清晰扫描 px≈1–2（deg 0.059–0.118），视频/拼接厚线
   px≈2–3（deg 0.15–0.23）→ 自动放宽 tol/厚度上限，避免厚线擦不净或固定 3px 误擦。
   顶缘梁/连音线残片：谱表上方、距裁片顶 y=0 ≤3.3deg、高<0.80deg、宽高比>1.30 的候选过滤并记
   `notehead_top_edge_fragment`（不再用 `0.20×image.height` 比例；近顶真实高音/远离顶扁形保留）。
   休止分两条路径：**whole/half 是线位锚定的小矩形**（`rest_decision.hpp`，hang/top_line=1 →
   whole，sit/bottom_line=2 → half，共用 `kRect*` 常量）；**四/八/十六/三十二分走 BLSME 原型**
   （`rest_template_data.inc` 11 原型：quarter 2 / eighth 3 / 16th 3 / 32nd 3；`rest_template.cpp`
   每类取首原型单模板初筛，再对同类全部原型复核取最高分。模板只按 `deg/17` **等比缩放**
   并按 deg 缓存（`rest_templates_for_deg`），候选框只提供中心；不再把原型拉伸到候选框
   w×h。1px 容差评分直接走 `common::glyph_match::score_binary_at`；旧
   `internal/template_match.hpp` 兼容层已删除，测试直测公共 `scan_line_binary`）。16/32 直接走整字形模板，**不再由 eighth+hooks
   派生，旧 `find_multi_rests`/`accepts_hook`/`accepts_low_hook` 与 9 条旧 constexpr 门已删
   （`rest.template.extra_hook_gate` 随之删除）**。
   64th 当前只有枚举/名称，没有检测产出；`RestTypeSpec` 与 84 个类型槽位已删除（§4.4）。
   模板只用 1px 容差形状门（coverage/precision/score）产出四/八/十六/三十二分休止；B6-2 已净删
   raw 门失败后的 WZNCC 补收规则（历史名称 `rest.rescue.template_wzncc`；canonical 52,154 次
   尝试 0 passed、最高 WZNCC 0.714<0.82；all-archived 179,290 次尝试 0 passed），raw 不过即拒收、
   不再补收。B1 新 9 个门：proposal `kRestProposalMinCoverage=.80`/`PrecisionRatio=.62`/`Score=.78`
   （只负责召回的松门）；长休止（quarter/eighth 共享）verify `kRestVerifyMinCoverage=.85`/
   `kRestVerifyMinPrecisionRatio=.775`/`kRestVerifyMinScore=.873`（C3 `V_dpi_x_scale/hanabi/
   dpi-150_scale-1.40` 真 8th .8756–.878/.779–.783、同网格假 8th .8709；旧 `.78/.88` 误拒；
   quarter 真 ≥.905、无新 FP）；16/32 short verify `kRestShortVerifyMinCoverage=.90`（C3 hanabi
   低 scale 假 16th .851–.884 vs 真 16/32 最低 .922）、`kRestShortVerifyMinPrecisionRatio=.66`/
   `Score=.80`。长休止/短 verify 为 dev 观测分离，其余门待 BLSME dev 标定；C4 全记 derivation、
   **非 measured**（见 §4.4）。
   谱线外符头（加线/延伸音）：网格按五线边缘间距外推，但外推位与实际印刷位仍有 2–6px 误差，
   旧 `notehead_off_staff` 容差 0.20–0.22deg 会把合法高音/低音判出界。现对“离谱外线
   ≥0.75deg、WZNCC/内部实心墨证据≥0.78、离谱外线≤4.0deg”的候选把容差放宽到
   `off_staff_tol_deg=0.55`（`StaffSymbolOptions::NoteHeads::off_staff_*`，内部默认值）。
   M5 已删除早期的 ±10px“椭圆内部墨/外圈白”blob 局部搜索（无正例的死代码）：off-staff 只保留
   deg 外推 + 几何证据闸，不再搜索像素邻域。实测谱线外无印刷符头的列（只有符干+梁）不会
  因放宽容差被误加成符头。上限 2.5→4.0deg：现有 truth 最大离谱外线 2.95deg
   （night_dancer），A+C 加线裁切后高音能进裁片，留 ~1deg 余量；gallery 648/648、
   night_dancer 352/352 在 4.0 下无新增误检。
   B6-2 保留 `head.placement.offstaff_tolerance`（canonical 3,564 attempts/3,564 hits；
   all-archived 9,298/9,298），预算声明见 §4.2 与 trace 顶层 `rule_budgets`。
   大裁片粗筛（`head/scan.cpp`）：半分辨率模板匹配 + 局部极大后，每模板仍按粗响应取前 64 峰
   作**主候选**（集合/顺序与旧实现一致）；其余过阈值粗峰按粗响应降序作为**补漏候选**，只在
   “0.5·deg 去重框内没有已接受符头”时回全分辨率小 ROI 复核，通过后与主候选同走 finalize。
   原因：全局 top-64 截断会让梁/符干/谱线等非符头峰把真符头峰挤出（contrast_p10 bar23
   漏 7 头并连带丢 ♯ 关联、jpeg_q50 bar76 漏 3 头；两份裁片见 `src/measure/tests/fixtures/`）；
  补漏只在主候选没覆盖的位置生效，因此在 B0 的 baseline 5 单元与其余 C3 条件上逐字节不变（B1 起
  head 候选/模板已改，不再宣称逐字节不变）；补漏被拒
   候选不写 trace（观察预算仍只覆盖主候选）。`test_head_coarse_overflow.cpp` 锁这两条回归。
   临时记号部分：先做**临时记号字形预检**
   （♯/♭/♮ 模板 1px 容差评分 + 尺寸/面积/margin 闸 + 八分休止区分，不关联符头），
   把字形框扩 1px 作为符头白环统计的**豁免区**；符头检测后对预检字形按“符头左侧 +
   类别音高锚点 + 无更近符头”关联，关联成功才输出 accidentals。白环其余部分完整统计，
   不再整片忽略左环。
   附点：只在**符头右侧/休止右侧**窗口取小圆点，线上音符的附点在线上方间，支持双附点与
   dotted rest（`StaffRest.dotted/dot_count/dot_boxes`）。同一 stem 的和弦音头发生二度错位时，
   dot 的 dx 窗口改以组内最右头 cx 为共享水平锚点（`detect_dots` 传 stems），y 仍按各成员
   `target_y` 匹配；无 stems 时退化为逐头窗口。候选填充率用连通域真实墨面积
   `CC_STAT_AREA / (w*h) ≥ 0.45`（不再用 bbox 面积比自身）；空心环/十字/细笔画被拒、实心点通过，
   尺寸/面积闸仍按 bbox 包络。关联到符头时还要求点的宽/高 ≥ 0.25×该符头 box（过滤 3×4/3×5px
   梁边/噪声碎片），并沿用 measure 既有 dx/dy 窗口；**`head.dot_count`/`rest.dot_count` 是
   assemble 的唯一附点来源**（assemble 不再按 0.25/0.7deg 二次重算；staff_gallery 距离右缘约
   1.2–1.3deg 的真附点也保留）。紧贴小节线（≤5deg）且成列/离符头远的记号按转调 key signature
   排除。见 `docs/archive/plan/20261124accidental_dot_plan.md`。
   staff 侧滑音斜线（2026-12-21 候选优先重构）：整格一次检测，`cells[].slides` 保留原始
   证据，再由 `slide_fusion.cpp` 融合成 `cells[].slide_pairs`：与连音弧共用 `mark_ink` 的
   clean（去谱线、抹 stem/beam/flag 框）；滑线再抹符头框与临时记号框，整格一次连通域与直线
   拟合（角度 10–75°、90 分位残差 ≤ `max_residual_deg`、厚度/填充率），整格合并共线残段
   （`slide_scan.cpp`）。每条线用 x 索引查两端局部符头：两端不同、左→右、相对面缺口
   ≤ `kPairFaceGapDeg`、跨度 ≥ `pair_min_length_deg`（被已检出临时记号截断的短残段例外）
   → pair；只有一端或同一端贴头 → 单侧（端点沿原墨迹只补 1deg 内缺口，仍做符头重叠门）。
   **不再按符头对切 ROI，也没有 pair/single 两条扫描路径**；同一 pair 多条同墨候选按残差/
   cost 去重。滑线只擦中心线窄带（半宽 0.5deg），不再整框擦（同框内的 legato 弧保留）；
   临时记号框也从连音弧输入里抹掉；连音弧扫描前跨符干断口按 `kStemBridgeDeg` 补墨。
   融合：只把同一 `(from_head,to_head)` 或连续 slide 链完整覆盖的 slur 弧升级为
   `legato_slide`（弧移出 connectors）、有 slide 无弧为 `shift_slide`；tie 优先；slide 与弧
   同墨视作误检（`slide_on_arc_ink`）；重复/歧义记 warning；单侧不融合。
   连音弧：候选优先（`connector_scan.cpp`）。在共用 clean 上桥接 stem 断口、擦 pair slide
   中心线窄带与临时记号框，再抹符头框；整格一次连通域，每个细弧候选只 profile 一次
   （跨度/高度/厚度/填充率/bow/逐列平滑/中心线高度覆盖）。两侧端点用 x 索引局部查符头，
   取端点总代价最小的 `(from,to)`（并列歧义不输出）；**不再按头对枚举，也不再用全局
   `ink_id` 归组去重**。`max_span_deg` 40（覆盖 legato 长弧/整小节 slur）、`max_height_deg` 6、
   `head_y_tol_deg` 6；三连音括线的高度集中在两端竖钩，实测中心线 y 范围/框高 0.34–0.44，
   已接受 connector 0.56–0.97，由 `kMinCenterlineHeightRatio=0.5` 剔除；同音高但中间还有
   符头的多音弧归类 `slur`，`tie` 只连相邻同音高音。
   跨小节 tie/slur：同系统相邻小节的 staff 图横向拼接，`max_span_deg` 按 `kCrossSpanFactorRatio`
   （2× 单格上限 = 80deg）放宽后补跑 connector scan，只保留 box 真正跨过两格边界的弧，挂到
   右格（tie_in 所在小节）；跨小节 `slide_pairs` 本版不做。相邻判据按
   deg（`gap = right.box.x - left.box.x1()`，来自 `skeleton::measure_neighbor` 投影；要求同
   page/system、纵向重叠 ≥ 较小框高的一半、`gap ∈ [-2px, max(2px, 1.2deg)]`）：skeleton 的
   measure box 之间有栏距，2px 硬门会把 gallery bar54→55 这类正常相邻格拒掉。
5. 证据：可读块 `kind=tab_digit`、tie 块 `kind=tab_tie`、闷音块 `kind=tab_mute`（label=`X`）、
   滑音斜线 `kind=tab_slide`（box=斜线框，label=`slide <SlideType> <弦字母>:<品>`，`points` 为沿
   斜线回采的墨迹折线）、原因码块 `kind=<reason>`，
   均带 `label`：`<弦字母>:<品>`（4/3/2/1 弦 = G/D/A/E，如 `G:4`、`D:11`），tie 前缀 `tie `，不可读块为 `abstain <reason>`；
5. 整格不可扫 → `abstain{reason}`；否则返回 columns。

原因码（稳定字符串）：`missing_tab_lines`、`tab_band_too_small`、`string_unknown`、
`string_out_of_range`、`glyph_unreadable`、`too_many_glyphs`、`tab_scan_unavailable`。

### 4.1 阶段编排与整格失败可观测（A2）

- `read_measure_cells(meta, window, inputs, options, staff_symbols)`：按窗口显示格逐个产出
  `MeasureCell`（与 `window.measures` 一一对应、同序；全局 index）。多小节休止格（`inputs[].multi_rest_count>1`）
  不读 TAB/rests，`measure.columns=[]`/`abstain=nullopt`，`rests` 为空 `RestData`，audit 记
  `audit_skipped_multi_rest` 与 `CellAuditState::kSkippedMultiRest`；无 TAB 行
  （`skeleton.meta.string_count<=0`）保持 §1 语义（`tab_row_missing` warning，不是 abstain/失败），
  rests/audit 仍按调度执行。`audit` 只在 `MeasureCellsOptions.run_audit=true`（CLI：`--dump` 或
  `--review`）时执行，成功/失败记 `kExecuted`/`kFailed`；产品路径 `kNotRequested` 且 `cell.audit` 为空。
- 整格 TAB 读失败不再从结果中消失：`cell.measure`/`rests`/`audit` 为空，失败项进 `cell.failures`
  （`{index, stage="measure", code="E_MEASURE_FAILED", message}`）；rests/audit 失败同样进
  `cell.failures`（stage=`rests`/`audit`）并保留原 warning（`rest_failed`/`audit_failed`）。TAB 失败格
  不跑 rests/audit（audit 需要时记 `kSkippedCellFailure`），其余格不受影响；有 `MeasureData` 的
  格数为 0 时（没有任何格产出 measure 数据；多小节休止格仍产空 `MeasureData`，计入 cells）
  CLI 仍 `run.failed(E_MEASURE_FAILED)` exit 1，run.failed.message 带逐格失败项/原因，并把
  逐格失败原因写 stderr。
- `read_staff_cells(meta, window, inputs, options)`（T16 目标链）：多小节休止格跳过（不读图、
  不记 `cell_ms`）；返回 `StaffReadResult{symbols, rows, failures, row_failures, cell_ms}`：
  - `symbols` 与 crops 一一对应，只含**目标** staff 行（多行不合并）；`read_staff_symbols`
    按 `row.target` 选目标（多 staff 0/>1 target、row 元数据 track/staff 与
    `meta.target_track/target_staff` 不一致或缺失 → `E_MEASURE_FAILED`）。
  - `rows` 为全部 kept staff 行（cell-major、行自上而下）的 `StaffRowSymbols`
    `{index,row_index,staff,track,instrument,transpose_semitones,clef,key_fifths,
    key_explicit,target,symbols,rests?}`；target 行也出现在 `rows`（内容与目标链一致）；
    clef/key 为 T23 生效值（`key_explicit=true` 含继承/首值/0；false=unknown≠0）。
  - 目标行整格失败不阻断整曲：失败项进 `failures`（stage=`staff`）并向该格
    `symbols.warnings` 追加 `staff_symbols_failed`；非目标行读失败只进 `row_failures`
    （stage=`staff_row`/`rest_row`）并在对应 `rows[].symbols.warnings` 记
    `staff_row_failed`，不阻断目标。逐行读用 `read_staff_rows(crop, options)`，每行
     row-local 帧（`row_images`，T14 clean crop）+ 元数据；目标行跨小节 tie/slur 由
    `complete_cross_measure_connectors` 补齐（按相邻对）。
- `read_measure_rows(meta, window, inputs, staff_options, rest_options)`（T17 其它 kept 轨；
  `src/measure/api/row_cells.cpp`）：入参与 `read_staff_cells` 同形（`MeasureCellInput`
  显式传 time/multi_rest_count），返回 `StaffRowsReadResult{rows, failures}`：
  - 遍历每格 `crop.rows` 的全部 symbol staff 行（不读 TAB；staff-only 空 `MeasureData`
    约束下读 rests；`rests` 在 `crop.image` 帧，不合并）；`rows` 为 cell-major、每格
    行自上而下（含 target 行；legacy `crop.rows` 空 → `rows` 为空，目标链不变）。
  - 多小节休止格（`multi_rest_count>1`）不读图，保留空 symbols 占位行；非目标行失败进
    `failures`（stage=`staff_row`/`rest_row`，不阻断其余行/目标）；跨小节 tie/slur 按
    `(track,staff)` 跨格匹配逐行补齐（target 行仍以 T16 目标链为准）。
  - 消费者（T18B-Consumer/T19B）：`rows` 传入 `assemble_layout(..., staff_rows)`；
    assemble 跳过 `row.target`，用非目标行生成 StaffMeasure 的 beats/slurs/写谱 pitch；
    per-row `clef/key/key_explicit` 已是 T23 生效值，直接作为该格 StaffMeasure 生效值
    （known/unknown 变化均记 change，`key_explicit=false`→unknown/null，不再读 global
    meta）；空/缺行保持 present 空占位并按 writer lossy/校验暴露。
- 汇总单源：`measure::summarize(result)` 产出 `MeasureSummary{cells,columns,notes,abstained,rests,
  failures,audit_warnings}`；TAB 四计数沿用 `detail::summarize`（`tab/geometry.cpp`），`rests`/
  `failures`/`audit_warnings` 在同一函数补齐。`measure.json.summary` 只写前四项（旧字节不变）；
  CLI `measure.done`/`run.finished` 的 8 个字段与 stdout 都取同一份。
`MeasureCell` 另带运行期字段 `failures`/`read_attempted`/`audit_state`/`read_ms`/`rests_ms`/
  `audit_ms`（不进 dump；CLI 据此汇总 `measure_cell_ms`、`measure_rests_sum`、`measure_audit_sum`）。

### 4.2 B6 decision trace、具名检查规则与预算（B6-2 + DE-RESCUE）

- 导出：`dump/staff/head_decision_trace.json`、`dump/measure/rest_decision_trace.json`
  （`schema_version=2`，只观测，不改 `staff.json`/`rests.json` 字节）。`cells[].decision_trace[]`
  字段：`rule_id/rule/scope/target/evidence/check_kind/score/threshold/passed/accepted/reason/
  cell/page/box?`；`hits = passed && accepted`，`page=-1` 由 skeleton 回填。
- B1（head 决策表试点，2026-12-16）：trace 的 rule_id/字段/顺序与 B6-2 一致（上表 4 条 head 规则
  即决策表 `kRuleRows` 行；`head.placement.offstaff_tolerance` 由 `evaluate_head_placement` 产出）；
  决策表新增的后置 gate 行只进内部 `Decision`（`rule_id/reason`），不写 trace，不新增 JSON 字段；
  C6 `checks`/ablation 的 rule_id 与预算口径随 DE-RESCUE 同步。
- B1（rest 决策表，2026-12-16；2026-12-20 去死字段）：`src/measure/staff/rest/rest_decision.hpp` 是 rest 的
  `Observation → Decision → Evidence` 唯一判定入口；`rests.cpp` / `rest_template.cpp` 只采集观察、
  生成候选与装配，不再写第二份 guard/模板合并算法。结构法小矩形 guard 一次求值，产出
  `RestGlyphDecision{accepted,kind,anchor_line,evidence_kind,evidence_label,content_box_missing}`
  （写后不读的 `rule_id`/`reason` 已删除；下列名称只表示判据顺序，不是输出字段）：按顺序
  `near_note`、`accidental_glyph`（与已接受临时记号框重叠≥0.25 较小框面积 →
  `rest_accidental_glyph` evidence）、`timesig_glyph`、`band_clipped`（bbox 贴分析带上下界 →
  `rest_shape_unknown`/`band_clipped`）、`multi_rest_bar`（按内容宽≥0.5×、高≤2.5deg）、`dot_noise`
  （静默，不写 evidence）、`size`、`tab_clear`、`shape`、`rect_signature`（小矩形签名，
  2026-12-20 由 type_signature 更名）；失败只写首个未过 guard 的 evidence
  （kind/label 与旧输出逐字一致；名字变更只影响该拒收分支），
  `rest_content_box_missing` 仍按旧时点每格一次。旧 `hang&&sit` 歧义分支不可达（anchor 单值），
  已删除 `rest_ambiguous_whole_half` 及 `Features` 的 `edge_*`/`ink_*`/`hook_boxes` 死字段。
  模板候选合并前先按 `rest.confidence`（模板 score）降序、同分按 x/y 升序排序
  （`order_template_candidates`），再按序并入（`merge_template_candidates`）；避免低分误配
  （如 quarter 字形上的 8th 假命中）因 bbox 更靠左而先入列、用下面的异类型重叠 guard 阻断高分
  正确候选。guard 阈值不变。
  模板合并 guard（同位置同类型替换 `replace`、异类型重叠≥0.25 阻断 `blocked`、quarter/eighth 与
  16/32 钩组重叠≥0.25 压制 `multi_suppressed`）与整小节回退（`full_bar` 居中/独一/无 TAB 内容；
  缺内容框用裁片中心并记 `full_bar_fallback_crop_center` 诊断）均为 `rest_decision` 的显式条目，
  只进内部 Decision、不恢复 B6-2 已删的 5 条 trace-only 规则。TAB 不可用检查
  `rest.check.tab_unavailable` 的行为在 `evaluate_rest_glyph` 的 tab_clear gate
  （`RestGlyphContext.tab_abstain`；`rests.cpp::tab_clear` 只做重叠观察）；trace 保留上表 1 条
  rest 规则（`rest.check.tab_unavailable` 由 `evaluate_tab_unavailable` 写出）；B1 已删除
  `rest.template.extra_hook_gate` 与 `find_multi_rests`（16/32 改 BLSME 整字形模板）。
  模板 1px 形状门内核不变；B6 `rule_budgets` 更新为 head 4 条 + rest 1 条（见下表）。
- B6-2 新增顶层 `rule_budgets:[{rule_id,budget_per_page,budget_source,enforced}]`：
  **只声明保留规则**；`enforced=false` 表示只观测、不截断、不改 accept/reject。
  预算值取 canonical trace 证据（B6 7 单元 dev4+holdout3、wave14 当前 exe 5 单元、
  C3 全量扰动 109 条）每页 attempts 的 `observed_max`（`budget_source` 注明），不是判定门；
  归档 756 个 trace（含 H1/H2 噪声/压力实验）的每页 max 更大（如 solid_interior 93,664、
  offstaff_tolerance 2,747），仅作后续 C3/B1 收紧前的监控基线。
- 保留规则（canonical 合计 attempts/passed/accepted；预算=observed_max/page）：

| rule_id | canonical att/passed/accepted | budget_per_page |
|---|---|---|
| `head.placement.offstaff_tolerance` | 3564/3564/3564 | 679 |
| `head.check.solid_interior` | 103819/10945/765 | 24326 |
| `head.check.hollow_coverage_narrow` | 249/87/87 | 55 |
| `head.check.whole_note_geometry` | 38/38/38 | 19 |
| `rest.check.tab_unavailable` | 1/1/0（all-archived 62/62/10） | 1 |

  说明：实心扩展检查的 765 个 accepted 全部过 `solid_interior`（235 个同时过 WZNCC、0 个仅靠
  WZNCC）。B1（2026-12-22）删除 `rest.template.extra_hook_gate`（原 1689/929/929、budget 342）：
  16/32 改由 BLSME 整字形模板复核替代，不是无替代删除；其余 5 条保留规则/预算数值不变。
- B6-2 净删（全量 trace 无独立保留贡献或 0 命中；helper 真删，不改观测输出；旧名见
  `assessment.md`/历史证据）：`head.rescue.solid_wzncc`、`head.rescue.hollow_wzncc`、
  `head.rescue.hollow_geometry_fallback`、`head.rescue.hollow_aspect`、
  `rest.rescue.template_wzncc`、`rest.template.multi_suppressed`、`rest.template.replace`、
  `rest.template.blocked`、`rest.override.multi_rest_gate_skipped`、
  `rest.override.full_bar_fallback`。完整 keep/delete 审计与 holdout/扰动证据见 B6-2 报告；
  C6 `checks` 的 `budget_status` 由 `not_declared` 改为 `declared`（全部观测规则有声明；
  部分声明=partial；无声明仍 not_declared）。
- **DE-RESCUE（2026-12-17）**：消融开关 `AIAOMR_RESCUE_ABLATION`（`src/measure/internal/
  rescue_ablation.hpp`）、`test_rescue_ablation.cpp`、`tools/assessment/protocols/
  rescue_ablation.py` 与 `common.run_cli_measure(env_extra=...)` 专用注入已删除；DE-RESCUE 当时
  保留的 6 条规则改名为普通 check/placement/template（上表）；B1（2026-12-22）删除
  `rest.template.extra_hook_gate` 后当前为 **5 条**（head 4 + rest 1）。trace `rescue_kind`→`check_kind`、
  `schema_version 1→2`；内部 `rescued`→`extended`、`HeadRescueState`/`head_rescue_state`→
  `HeadCheckState`/`head_check_state`、`override_passed`/`override_check`→
  `placement_passed`/`placement_check`、`*Rescue*` 常量→`*Check*`、reason
  `*_rescue_passed`→`*_check_passed`。判定逻辑与阈值不变，staff/rests/measure/audit 与当时
  写出产物逐字节不变；RESCUE-1 的 disable-all/逐条消融证据保留在 `assessment.md` 与历史 `ablation*.json`
  （旧字段名/旧 rule_id 仅作历史存档）。C4 registry 由 root `--build` 重建。

**历史名称（仅用于阅读 DE-RESCUE 前证据）**：`head.rescue.solid_interior`→`head.check.solid_interior`；
`head.rescue.hollow_coverage_narrow`→`head.check.hollow_coverage_narrow`；
`head.rescue.whole_note_geometry`→`head.check.whole_note_geometry`；
`head.override.offstaff_tolerance`→`head.placement.offstaff_tolerance`；
`rest.override.tab_unavailable`→`rest.check.tab_unavailable`；trace `rescue_kind`→`check_kind`；
schema_version 1→2；`ablation_disabled` reason 已随开关删除。

### 4.3 符干/横梁/符尾参数职责（Wave 1-C / Wave 2-C / Wave 3-C / Wave 4-F/G，2026-12-19）

逐项默认值/来源行号见 `docs/spec/measure_parameters.md` §4–§6；这里固定职责边界。Wave 1
范围是职责澄清、pair 接入 `max_layers`、恒真检查删除与重复顶点公式合并；Wave 2 完成
`Stems::aspect_min` 删除（W2-A）与 stem 宽统一夹取（W2-B；10 个 dev 单元 A/B 输出一致）；
Wave 3 完成 `Beams::thickness_cv_max` 删除（10 个 dev 单元 A/B 与 Wave 2 candidate 一致）。
Wave 4 完成 `Beams::orphan_tol_deg` 与 14 个 `Flags` 接受阈值显式化
（10 个 dev 单元 A/B 输出一致）；Wave 4-B A/B 结论：列覆盖门删除（证据见下），
`thickness_min_ratio` 保留，pair 厚度预筛与 `build_band` adaptive 厚度门双源保留。
2026-12-20 删除悬空符干合成救援与 `Stems::rescue_x_tol_deg`/`rescue_min_len_deg`：
Otsu 二值未找到符干时，用 `prepare_staff_ink` 已生成的 hysteresis 二值图重试同一套
`Stems` 门（不合成几何、不改阈值）。

- **符干（`Stems`，9 项）**：`group_x_tol_deg` 只做同 x 和弦分组；相邻 x 簇若音级相邻
  （二度）、中心错位不超过头宽且能找到共享 stem，则按错位二度并组；两簇各有不同 stem
  （同 x 上下声部/双向符干）保持独立。详见 `docs/spec/chord_rules.md`。`x_right_min_ratio`/
  `x_right_max_deg` 是向上/向下符干共用的搜索窗参数（历史名 `x_right_*`，不是只向右）；
  `width_max_deg`/`length_min_deg` 是带形尺寸门；`ink_coverage_min` 是沿途暗行覆盖率。
  `drift_max_deg` 是各列相对 core（最长）列的自由端 y 差（不是 x 漂移）；`attach_gap_deg` 是带中心到
  符头椭圆顶点的最大 x 距离；`gap_deg` 是列追踪唯一断口门（连续空白超过
  `max(1px, round(gap_deg×deg))` 即停止）。Wave 1-A 已删除 `ColumnStroke::max_gap` 及
  `ColumnInfo.good` 中的恒真二次检查；`beam_stem_vertex` 与 `head_stem_vertex` 曾各自实现
  同一旋转椭圆顶点公式，Wave 1-A 起共用 `symbols/internal.hpp` 内部接口 `head_stem_vertex`
  （`stems_marks.cpp` 调用处再转 `float`）。Wave 2-A 已删除 `aspect_min`：默认
  `length_min_deg`/`width_max_deg` 下该长宽比门在常规谱表尺度被长度/宽度门隐含（仅极小
  deg 的 1px 取整边缘可能独立生效），仓库内无调用方覆写；10 个 dev 单元 A/B 输出一致后删除。
  `find_stem_for_group` 先扫 Otsu 二值图（`ink_full`）；无候选时再用已有 hysteresis 图
  （`ink_rich`，`weak_ratio=0.4`）重试，选中结果仍走正常 `Stems` 门并写 `confidence=0.8`。
  `ink_rich` 在临时记号预检之后同样按 `crop.glyph_exclusions` 抹除，回退不会从拍号排除区
  检出符干（`prepare_staff_ink`；预检输入保持原行为）。
  实测 V/hanabi 第 71 小节（cell 44）x=154 的真符干在 Otsu 下只有 26/57 行过阈（下段
  gray 149–178 被漏掉，且顶点探测窗内无暗点，任何 `Stems` 参数都无法锚定）；hysteresis
  下 57/57 行连续，重试得到 x=154、宽 1px、长 3.2353deg 的正常 stem（头顶点到干心 4.54px，
  在 `attach_gap_deg=0.45` 的 7.65px 内）。符头组共 5,030 个，Otsu 漏掉 25 组；重试只在
  hanabi cell44 与 V/tenshi cell65 2 组得到真干（其余 23 组仍无 stem），相对基线净新增
  V/tenshi cell65 的 x=273 真符干；8/10 单元输出逐字节不变，5 个 staff truth 门全过。
- **横梁（`Beams`，20 项）**（2026-12-21 重写：beam 4 文件 743 行，其中 `.cpp` 628 行
  = `scan.cpp` 479 + `layers.cpp` 149；旧 5 文件 1,050 行 `.cpp`）：
  - 模型：横梁是“相邻同向 stem 自由端锚定的、近似平行的粗墨带族”；不擦谱线、不擦 stem。
    `scan_max_deg` 是自由端向符头方向最大扫描距离，`lead_in_deg` 是预测 y 到首个暗 run 的偏移，
    `max_stack_gap_deg` 是同列相邻层最大间隙，`min_pair_gap_deg`/`max_pair_gap_deg` 是成对间距
    上下限。`attach_tol_deg`/`attach_band_deg` 是非源 stem 的 x/y 认领门；`orphan_tol_deg` 是源
    stem x 容差下限与孤立带救援半径：源 stem 用 `max(attach_tol_deg, orphan_tol_deg)` 且跳过 y 门，
    无 stem 的孤立带按源 stem `orphan_tol_deg` 救援。
  - 扫描：相邻同向、非同一 x 的 stem 连线，逐列从自由端向符头方向取 y 暗 run，按自由端向内编号
    0..`max_layers`-1（≤0 关闭；默认 3）；同层列按 `max_column_gap_deg` 切成候选段；两列时补中点
    （不造墨，只为拟合），≥3 列进入拟合。
  - 拟合/判定：最小二乘拟合中心线；列厚只保留 `[0.6,1.6]×`中位厚；上下边斜率差 ≤ `slope_tol`；
    `thickness_min_deg`/`thickness_max_deg` 是终审厚度带（pair 预筛按 0.5×/1.6× 放宽）；
    `thickness_min_ratio` 只卡梁厚/符干宽下限；`min_layer_width_deg`（≥2px）是 `build_band`
    最小带宽；`min_ink_coverage` 是唯一 polygon 整体覆盖率门；`min_width_deg` 只用于逐 stem 首层
    宽度门。`stem_width_min_deg`/`stem_width_max_deg` 夹取全格 stem 框宽中位/deg，pair/merge 共用。
  - 合并/归层：同层候选段按 x 重叠/间隙 ≤ `max_column_gap_deg` 且 y 差 ≤
    `min(0.75×vertical_thickness, 0.35×deg)` 合并，合并后重跑拟合/闸；band 按 x 覆盖与 free-end y
    认领 stem。每个 stem 的已认领 band 按自由端距离排序，用中位厚 ±`thickness_layer_tolerance`、
    首层/后续层宽度门计数；`beam_layers` 为层数（首层过窄/超 `max_layers` 为未知 -1，无 band 为 0）。
    `ink_float` 非空时，在避开 stem 的列上取灰度剖面，峰数 > band 层数则用
    `min(剖面层数,max_layers)` 补粘连双梁；灰度空则只按二值带数。
  - 2026-12-21 重写删掉：页面自适应阈值（厚度/斜率/成对间距/最小宽度改为固定 `option×deg`）、
    逐级 staffline edge-trim retry、15 个诊断计数与调试日志；保留并简化了 x/y 合并。10 单元 A/B core JSON
    10/10 与重写前逐字节一致，5 truth counts 全过（见 `docs/archive/plan/20261221_beam_redesign.md`）。
    风险：未见的极厚梁/强斜率/谱线粘连不再有旧自适应兜底；若出现新难例，应补更小的最小自适应，
    不回退旧 1,050 行实现。旧 `kStaffLineEdgeTolPx` px 豁免随 retry 删除；px legacy 59→58、
    px 豁免 19→18。
- **符尾（`Flags`，16 项）**：2 项 ROI（`max_len_deg`/`max_width_deg`，从 stem 自由端向符头
  方向的纵向长度、从 stem 右侧向外的横向宽度，各自至少 4px）+ 14 项接受阈值；`Flags`
  不再只是 ROI。`detect_flags` 只在 `beam_layers == 0` 的 stem 上运行：`beam_layers > 0`
  先清零 `flag_hooks` 并跳过，`< 0`（未知）置 `-1` 并跳过。14 项为（Wave 4-C，原
  `flag_scan.cpp`（含已并入的 `flag_bays.cpp`/`flag_internal.hpp`）的 8 个 constexpr 与字面量迁入，默认
  逐项不变）：
  - 墨量/尺寸：`min_root_area_deg2=0.015`（根连通块）、`min_ink_area_deg2=0.042`（拆钩总墨量 /
    bay 入口）、`min_group_area_deg2=0.028`（清理后总墨量/每组）、`min_box_deg=0.24`
    （ROI/根块/bay 最小边）、`min_glyph_width_deg=0.55`、`min_glyph_height_deg=0.90`
    （清理后符尾 bbox 最小宽/高，替换旧 `0.55/0.90` 字面量，避免与 ROI `max_width_deg` 混淆）。
  - bay 白区：`bay_thickness_min_deg=0.18`、`bay_thickness_max_deg=0.60`、
    `min_barrier_thickness_deg=0.06`、`bay_min_area_deg2=0.04`、`bay_max_area_fraction=0.55`、
    `bay_min_contact_ratio=0.10`、`bay_min_barrier_count=3`；
    `bay_mask_max_thickness_deg=0.18` 决定白区连通性里可穿越的细横线（staff/ledger）厚度上限，
    只影响 bay 屏障 mask、不删真实笔画。
  - derivation（C4 derived；owner=`measure.staff.flags`；selection/derivation 逐项登记在
    registry）：面积/边长四项是旧 deg=17 像素等效 4/12/8/4px 按 deg²/deg 归一
    （`0.015×17²≈4.3`、`0.042×17²≈12.1`、`0.028×17²≈8.1`、`0.24×17≈4.1px`）；
    `min_glyph_width/height_deg` 取 gallery deg17 真符尾 17–27×22–69px 的下方留边
    （`0.55×17≈9.4`、`0.90×17≈15.3`），高于 stem AA 细条 5px 与 partial 梁 stub 高 12px；
    `bay_thickness_min/max_deg` 由既有实测真白区 0.33–0.42deg 取 `0.18≈0.55×0.33`/
    `0.60≈1.43×0.42`；`bay_min_area_deg2` 由最小白区厚度 0.18deg 的等圆面积
    `π(0.09)²≈0.0254deg²` 取 `0.04≈1.57×`；`bay_mask_max_thickness_deg` 依据旧
    `flag_bay_plan §3.2` 细横线 2–3px；`min_barrier_thickness_deg` 由 1px@deg17≈0.0588deg；
    `bay_max_area_fraction`/`bay_min_contact_ratio`/`bay_min_barrier_count` 为旧
    `flag_bay_plan §3.4/§3.4.1` 的面积/接触/均值可测性下限。均为几何/既有注释推导，未编造
    measured 分布。selection_method 逐项为：前三项
    `area_normalization_from_deg17_px_floor`、`min_box_deg` 为
    `linear_normalization_from_deg17_px_floor`、glyph 宽/高为 `measured_gallery_range_margin`、
    bay 厚 min/max 为 `measured_bay_thickness_range_margin`、`bay_mask_max_thickness_deg` 为
    `geometric_derivation_from_thin_line_thickness`、`min_barrier_thickness_deg` 为
    `raster_floor_normalized_to_deg`、`bay_min_area_deg2`/`bay_max_area_fraction`/
    `bay_min_contact_ratio`/`bay_min_barrier_count` 为
    `geometric_derivation_from_bay_diameter`/`..._from_bbox_fill`/`..._from_contact_perimeter`/
    `geometric_derivation_for_barrier_mean`。
  - 旧 8 个命名常量（`kMinInkAreaDeg2`/`kMinGroupAreaDeg2`/`kMinBoxDeg`/`kBayMaxThicknessDeg`/
    `kMinBarrierThicknessDeg`/`kFlagMinAreaDeg2`/`kBayThicknessMinDeg`/`kBayThicknessMaxDeg`）
    与旧字面量已删除。机械量仍留内部：root 搜索 pad 0.8deg（≥3px）、bay margin 0.15deg、
    barrier radius 3px、细横线 run≥max(6, 2/3×bbox宽)、1–4px 光栅 floor（含 `min_glyph` 3px）、
    `hook_count` clamp(1..3)、最多 2 个 bay。

### 4.4 休止参数职责（2026-12-20）

- **whole/half（小矩形）**：`rest_decision.hpp` 的 `kRect*`（9 项）只描述小矩形：
  width 0.8–1.6deg、height 0.18–0.60deg、fill≥0.82、aspect 1.8–8.0、area 0.10–0.95deg²、
  hooks=0；`hang(top_line=1)` 选 whole，`sit(bottom_line=2)` 选 half。原 `RestTypeSpec`
  whole/half 两行数值相同，已逐项保留为常量；不再有按类型的 12 字段槽位。
- **quarter/eighth/16th/32nd（BLSME 模板，2026-12-22 B1）**：`rest_template.cpp` 每类先扫 1 个
  proposal（`rest_template_data.inc` 中该 kind 的首原型；quarter 2、eighth/16th/32nd 各 3 个原型），
  候选再对同类全部原型重采样到同一框评分取最高；`rest_template_match.cpp` 仅保留 shared 1px
  容差形状内核。**9 个门**：
  - proposal（只负责召回，松于 verify）：`kRestProposalMinCoverage=0.80`、
    `kRestProposalMinPrecisionRatio=0.62`、`kRestProposalMinScore=0.78`；
  - 长休止 verify（quarter/eighth 共享，task-39 将原 eighth 专属门合并重标定）：
    `kRestVerifyMinCoverage=0.85`、`kRestVerifyMinPrecisionRatio=0.775`、
    `kRestVerifyMinScore=0.873`（原 `.78/.88`）。C3 `V_dpi_x_scale/hanabi/dpi-150_scale-1.40`
    （deg20）真 8th score .8756–.878/precision .779–.783，低于旧 `.88/.78` 而漏 c28/c42；同网格假
    8th score .8709。修复后目标 rest_f1 .8421/.70→**.9524/.90**（与 B0 同值）；无 eighth 专属门/
    无逐 cell 特判；quarter 真 ≥.905，实测无 quarter 新 FP；hanabi full 34/36、P_extra 84 条件
    0 变化、core 66=65/66；
  - 16/32 verify：coverage 单列 `kRestShortVerifyMinCoverage=0.90`（B1 初版曾用公共 .85，
    C3 hanabi rot±2_scale-0.70 的 16th 假命中 coverage .851–.884 过门、而 5 单元真 16/32 最低
    .922；task-29 恢复 1.0），precision/score 沿用旧 extra-hook 门
    `kRestShortVerifyMinPrecisionRatio=0.66`、`kRestShortVerifyMinScore=0.80`。
  quarter 贴中线、eighth 贴第二低线、16/32 贴最低线，均在原始二值图（不擦谱线）上做 1px 容差
  评分；旧 `kRestGlyphMin*`/`kRestExtraHookMin*`/`kRestLowHookMin*` 9 条已删，16/32 **不再由
  eighth+hooks 派生**（`find_multi_rests`/`accepts_hook`/`accepts_low_hook` 已删）。
- **整字形前提与候选优先级（2026-12-25，restfix）**：`find_components` 给贴分析带上下界
  （`band_pad_deg=0.5deg` 的带窗口边界，机械量）的残缺连通域标 `touches_band_edge`；结构法记
  `band_clipped`，无锚线模板路径跳过该连通域。跨谱表的高 arpeggio 波线被窄带截出的下半段
  过去可误配 quarter rest（tempruyuan M13/M80）；完整 rest 字形均落在带内。模板候选合并前，
  无锚线整字形候选（独立主路径）优先：与整字形候选重叠≥`kTemplateOverlapBlockMin` 的锚线
  局部候选让位（`drop_anchor_candidates_covered_by_components`），避免 8th 局部命中遮住 16th
  整字形（tempruyuan M4 由 8th 改回 16th，框取整字形）；模板路径同样剔除与已接受临时记号
  重叠的候选（`drop_accidental_candidates`），结构法在 guard 中同口径拒收（M57 假 8th 完全落在
  降号框内）。`kTemplateOverlapBlockMin=0.25` 为既有模板重叠常量，未新增/放宽数值门。
- **64th**：当前无检测器，不产出。
- **`RestThresholds::global`（9 项）**：结构候选的带/碎片合并/全局尺寸/TAB 重叠/附点窗口；
  不参与模板 scorer。原 `types`、`RestTypeSpec` 与 `[measure.rests.types.*]` 已删除。
- 证据：rest 侧 C4 derived = `rest_decision` 9 项 + `rest_template` 9 项 = **18 条**（owner=
  `measure.staff.rest`，逐项 derivation；selection_method：verify coverage 为 `legacy_verify_gate_preserved`、
  long-rest precision/score 为 `measured_separation_low_dpi_long_rest`、16/32 precision/score 为
  `legacy_short_verify_gate_preserved`、短 verify coverage 为 `measured_separation_short_coverage`、
  proposal 为 `b1_proposal_margin_from_verify`）。长休止 `.775/.873` 与短 `.90` 来自 C3 低 DPI/
  低 scale 的 dev 分离观测；其余沿用旧门值、proposal 为初筛松门；**均非 measured**，不编造
  p25/median 分布。B1 5 truth rest counts 通过只作 dev 验证，不等于 C4 measured 或泛化证明。

### 4.5 二值化原语与复用（2026-12-20）

- **唯一 Otsu 实现**：`src/measure/internal/image.cpp` 的 `otsu_threshold`/`ink_mask`；
  默认 `gray <= otsu` 为墨。`make_ink_masks(gray, 0.4)` 一次 Otsu 同时产出 `ink_full`
  （Otsu 反相）与 `ink_rich`（Otsu 强墨 + 8 连通弱墨）。
- **staff**：`prepare_staff_ink` 对 staff 帧调用一次 `make_ink_masks`，`ink_full`/`ink_rich`
  共用阈值；排除区在 accidental 预检后同时抹掉 full/float/rich（语义未变）。
- **休止**：单行 `read_rests` 在带高校验通过后建一次 crop `InkMasks`；结构候选只复用 `gray`
  并在五线带 ROI 内做 Otsu，模板路径用 `ink_rich`，附点用 `ink_full`。带内历史包含边界
  `gray <= otsu+1` 显式保留（`rest_candidates.cpp`），10 单元 A/B 逐字节一致。
- **audit**：`audit_measure` 用 `make_ink_masks(...).ink_rich`，仍独立计算，不共享 rest 的
  跨函数缓存。cells 级 `CellInk` 试点输出一致但生产净 +46 行、墙钟收益约 0.1–0.2s/3 单元，
  未采用；P2-2 跨 reader 部分仍未做。详见 `docs/archive/plan/20261220_otsu_consolidation.md`。
- 有休止+audit 的单行格 Otsu 计算：原 6 次（staff 2 + 带 1 + 模板 1 + 附点 1 + audit 1）
  降为 4 次（staff 1 + 带 1 + 全 crop 1 + audit 1）。

## 5. 导出与审核

- `measure.json`：`{schema_version:2, layer, summary{cells,columns,notes,abstained},
  measures[{index, columns[{x_ratio, notes[{string,fret,tied,mute,slide_in?,slide_out?}],
  confidence}], evidence[{kind,box,label,confidence,points?}], abstain, warnings}]}`；
  `slide_in/out` 是 SlideType 名（如 `intoFromBelow`），无则省略；`evidence.points` 是斜线
  `tab_slide` 的墨迹折线（无则省略）。
  A2：存在整格/子步骤失败时，顶层额外写 `cell_failures:[{index,stage,code,message}]`
  （`stage`=`measure`|`rests`|`audit`，按 cells 顺序）；无失败时不写该键，旧 JSON 字节不变。
  `measures[]` 仍只含有 TAB 子结果的格（失败格不混入，`summary.cells` 口径不变）；`rests.json`/
  `audit.json` 只收各自子结果。CLI `measure.done`/`run.finished(until=measure)`：`failures` 仍为
  TAB 整格失败数；有失败时另带同源 `cell_failures` 数组；stderr 逐条
  `aiaomr: <stage>: cell <index>: <code>: <message>`（`stage`=`measure`|`rests`|`audit`）。
- `rests.json` + `annotations.rests.json`：休止字形（kind/bbox/hook_bboxes/color `#00FFFF`）。
- 训练候选只读导出 `--dump-training-glyphs <dir>`（默认关闭、CLI 运行期路径，不进 TOML config）：
  由 `measure::export_training_tab_candidates` 在与 `read_measure` 同一候选管线（弦带→尺寸/括号/X
  初筛→滑音剔除，共享 `prepare_tab_candidates`）产出的候选里，**导出全部非括号单字候选**（不受
  产品分类是否接受或 `blocks.cpp` 是否丢弃未读出 `x_like` 的影响），供研究仓后续贴标签（0–9 + X）。
  写到独立目录，**不改 `measure.json`/`skeleton.json` 字节与 schema，不含 truth/标签，也不含产品预测
  `value`/`label`**（避免标签泄漏；同一开关也驱动 skeleton 的非 TAB 导出，见研究仓
  `docs/contracts/product-research.md`）：
  - `<dir>/glyphs/c<cell_index>_g<glyph_index>.png`：1 通道二值 mask PNG（像素 255=墨、0=背景，
    与 `GlyphClassifier` 输入的 `Candidate.mask` 逐像素一致）；
  - `<dir>/gray/c<cell_index>_g<glyph_index>.png`：1 通道灰度字形裁剪 PNG（来自同一 `tab_input`
    灰度页，按候选 bbox 原尺寸裁出；ink 暗、纸亮；保留抗锯齿与页面灰度；数据层输入，不保证等于
    当前二值分类器输入）；
  - `<dir>/contexts/c<cell_index>_g<glyph_index>.png`：1 通道灰度上下文裁剪 PNG（来自同一
    `tab_input` 帧，给人工复核/truth 对齐看邻字与谱线；**不是**分类器输入）；
  - `<dir>/cells/cell_<cell_index>.json`：`{schema_version:3, kind:"tab_glyph_training_export",
    cell_index, coord_space:"tab_input", bbox_format:"[x, y, x1, y1]", mask_ink_value:255,
    gray_polarity:"ink_dark", scan_reason, spacing, candidate_count,
    candidates:[{candidate_id, glyph_index, bbox, width, height, tab_line_index, string, mask_path,
    gray_path, context_path, context_bbox, context_width, context_height}]}`；`gray_path` 指向
    `gray/...`（尺寸等于 `width × height`）；`context_bbox` 与 `bbox` 同为 `tab_input` 坐标（与
    `[x, y, x1, y1]` 格式一致、包含候选框并在帧边界内裁剪），`context_width/height` 与上下文
    PNG 尺寸相同；
    候选按 `(line, x, y)` 排序后编号，重跑字节一致；
  - 多小节休止格（`multi_rest_count > 1`）与无 TAB 行格不导出；导出目录/写盘失败返回 `E_TOOL`
    （`kToolError`）并中止本次运行，不静默跳过。
- `staff.json`：`{schema_version:6, layer:"staff",
  summary{cells,noteheads,stems,beams,flags,accidentals,dots,connectors,slides,slide_pairs,
  legato_slide_to,shift_slide_to},
  cells[{index, noteheads[{box,cx,cy,line_index,space_index,position,fill,width_deg,height_deg,
  angle_deg,ellipse_width_deg,ellipse_height_deg,ellipse_angle_deg,aspect,confidence,dotted,dot_count,accidental?}], stems[{box,x,y_top,y_bottom,up,
  length_deg,notehead_indices,beam_layers,confidence}], beams[{quad[[x,y]×4],layer,stems[]}],
  flags[...], accidentals[{box,kind,notehead_index,center_x,center_y,confidence}],
  dots[{box,notehead_index,center_x,center_y,confidence}],
  connectors[{kind:"tie"|"slur",from_head,to_head,box,points[[x,y]...]}],
  slides[{from_head,to_head,box,points[[x,y]...]}],
  slide_pairs[{kind:"legato_slide"|"shift_slide",from_head,to_head,
               slide{box,points[[x,y]...]},arc{box,points[[x,y]...]}?}],
  evidence[{kind,box,confidence,label}], warnings[{code,message,where}]}]}`。
`connectors` 是融合后的**独立** tie/slur 连音弧：本格内两端都关联到符头；同音高**且两端之间
没有其他符头** 时才判 tie，否则 slur（多音弧端点同音高也不当 tie）；同音高判据为“两端同谱线
（合法 `line_index` 0..4 且相等）、同间（`space_index` 0..3 且相等）或 `|cy 差| ≤ 0.3deg`”，
上半/下半谱表同规则（`-1` 是线上/间内哨兵，不参与比较）；每个连通弧候选按端点局部符头
组合取端点代价最小者，并列歧义不输出；
跨小节弧由 staff 阶段在两格 staff 图拼接后补检，挂到右格，跨越端 `from_head` 或
  `to_head` 为 -1；`points` 为弧墨迹折线（左→右）。`slides` 是五线谱侧滑线**原始证据**，与
  TAB slide 分开；斜线端点贴住至少一个符头才输出，单侧滑线另一端为 -1 或与近端同 head
  （from_head==to_head）；与弧墨迹重合的单侧残片会在融合时从 slides 剔除。
  `slide_pairs` 是融合后的 pair slide（两端不同 head、本格内）：`legato_slide` 带 `arc`（被消费
  的 arc 已从 connectors 移除）；`shift_slide` 无 `arc`；`kind/from_head/to_head/slide/arc`
  字段见上，summary 另给 `slide_pairs` 总数与 `legato_slide_to`/`shift_slide_to`。
  弧判定除尺寸/厚度/fill/bow 外还有**轨迹平滑性闸**：逐列墨迹均值 y 的相邻跳变
  `<= max_point_step_deg`（0.20deg）。连音弧一定是平滑弧线——实测真弧（staff_gallery 8 条
  tie TP）逐列跳变 ≤0.07deg，而把符头/横梁残迹串起来的折线可达 0.58deg（parade M2 的两条
  黄色 FP：端点恰落在符头中心、中间竖直跳 12px）。span/端点参数按实测未收紧：真弧 span
  1.20–3.57deg（短的也能检出）、端点到符头框边缘 0.13–0.67deg、端点到符头中心 y 差
  0.28–0.58deg。2026-12-21 按 v4 stress 长弧把 `max_span_deg` 放到 40、`max_height_deg`
  放到 6、`head_y_tol_deg` 放到 6；保留 `height*1.2 <= width` 的横扁弧闸与逐列轨迹平滑闸，
  并新增中心线 y 范围/框高 ≥ `kMinCenterlineHeightRatio=0.5` 的覆盖闸，剔除高度只来自两端
  竖钩的三连音括线（moujiki 23 个假 tie）；中心线总纵向行程/纵向范围 ≤
  `kMaxTrajectoryVariationRatio=5.0` 剔除多次往复的颤音波浪线（doukoukai cell54）。两者
  避免把短斜线/梁残片/括线/波浪线当 slur。
  `kind ∈ {sharp, flat, natural}`；临时记号只在符头左侧窗口产出，`notehead_index` 必有值；
  `dotted/dot_count` 与 `dots[]` 同源。
  不含 `timings`/`counts`（每次运行都会变，写进去会让逐字节比对失效，那些走 `staff.done`）。
  浮点固定 4 位小数，`cells` 按 `index` 升序，字段按 key 排序。
- **梁/符干几何归一化（M2/M5，`staff/beam/{scan,pair,adaptive,band}.cpp` +
  `staff/symbols/stem_scan.cpp`）**：梁厚/符干宽比不再用固定 px 基准。`pair` 用两端 stem
  框宽/deg，`adaptive`/`merge` 用全格框宽中位/deg，统一夹在
  `[stem_width_min_deg, stem_width_max_deg]=[0.08,0.15]deg`（`stem_px≥1` 自带 1px AA 下限；
  Wave 2-B，10 个 dev 单元 A/B 输出一致）；`adaptive`/`merge` 的夹取值即
  `BeamAdaptive.stem_width_deg`，`pair` 用本地夹取值，梁厚换算成 deg 后做 ratio 闸（不再用
  固定 2px 折算 deg：P 归一化到 deg30 后 2/30 低于实测符干宽，ratio 闸会误拒同层带、梁数
  翻倍）。成对符干最小间距改为
  `max(1px, min_pair_gap_deg*deg)`（默认 0.06deg）。参数职责详见 §4.3；`polygon_ink_coverage`
  只按整体覆盖率判定（Wave 4-B 删除逐列两门）。
  厚梁字体（V 视频截图，实测梁厚 0.5–0.65deg）另需两条（2026-12）：
  ① `BeamAdaptive` 的梁厚样本按**上四分位**估计而不是中位数——同格非梁相邻 stem 对会在自由端
  高度采到 1–2px 谱线，样本数常多于真梁，中位数把厚梁估薄、ratio 上限随即误拒真实梁；
  ② ratio 闸**只卡下限**（梁比符干还薄=量到谱线/抗锯齿），上限交给按 deg 归一化且会随实测
  抬高的 `thickness_max_px`，避免符干 2px 量化误差把 0.6deg 的厚梁判成“过厚”。
  stem 追踪的 drift/attach/width 均为 `*_deg × deg`（`drift_max_deg` 是各列相对 core 列自由端 y 差，
  `attach_gap_deg` 是贴头端 x 距离，`width_max_deg` 是带最大宽）；M5 起断口容差
  `gap_deg{0.15}`，内部 `max(1px, round(gap_deg×deg))`，Wave 1-A 起是列追踪唯一断口门。
  剩余 px 仅保留为抗锯齿/扫描窗余量（±2px、`+2` band 分隔、`max(2,…)` 下限），不作语义阈值。
- 不再生成单格 overlay/contact 图：人工审核只看页级 `page_XXX.staff.review.png`（staff 子阶段）
  与 `page_XXX.measure.review.png`；`measure.json`、`staff.json` 与页级图同为 review 真源。
- `audit.json`（残差墨迹覆盖审计，schema_version=1，只读观测，不参与判定）：
  v3 M5（task-80，用户决策）：**只保留 mask/覆盖率像素统计，删除 uncovered 候选检测**。
  P2-8 起删除候选兼容壳：`ResidualCandidate`、`CoverageAudit::candidates`、
  `CoverageMetrics::candidates_removed`、`ResidualGuess`/`residual_guess_name` 均已从 API 删除；
  audit.json 不再输出 `cells[].candidates`、`summary.cells_with_candidates`、
  `summary.candidate_total`、`metrics.candidates_removed`。
  P2-8 续（task-30）删除恒零 site/attachment 兼容面：`CoverageMetrics` 的 `site_count`、
  `site_rate_per_100_symbols`、`site_area_deg2_median`、`site_area_deg2_p90`、
  `attachment_components`、`attachment_ratio`、`clipped_rate`、`by_label`、`suppressed_by`，
  audit.json 同步删除 `metrics` 下的上述字段与 `summary` 下的 `sites_total`、
  `site_rate_per_100_symbols`、`attachment_components_total`、`attachment_ratio`、
  `clipped_rate`、`by_label`、`suppressed_by`（`schema_version` 仍为 1；上述删除属 breaking
  removal，旧 dump 里的已删字段由读取方忽略，读取方需容忍缺失）。
  `{schema_version:1, layer:"measure", cells[{index, uncovered_ink_ratio,
  warnings[{code,message,where}], metrics{unexplained_ink_rate,explained_coverage,
  mask_coverage{hard,soft,symbol,ui,header},residual_ink_pixels,symbol_ink_pixels,
  residual_components,detected_symbol_count,mask_undercover_rate}}],
  summary{cells,warning_total,detected_symbols_total,unexplained_ink_rate,explained_coverage,
  mask_coverage_mean{...},residual_ink_pixels,symbol_ink_pixels,
  residual_components_total}}`。
  旧 dump 中已删除的 candidates/site/attachment/clipped/by_label/suppressed_by 字段被读取方忽略。
  **已删除的实现**（task-80 之前 v3 M1–M4）：残差 fragment 生成、局部二次复核 reason/score、
  label（structural/text_like/edge_clipped/known_unsupported/attachment）、site 聚合与
  候选截断、attachment/abstain 的候选解释、`residual_*` warning 明细。
  计算口径（mask 精修版，task-34；见 `docs/archive/plan/20261129mask_refine_plan.md`）：
  `crop.image` Otsu+hysteresis 二值墨迹后分四通道 mask：

  | 通道 | 内容 | 语义 |
  |---|---|---|
  | hard_structure | 谱线/TAB 弦线中心（按实测线厚自适应加宽）、图像边界 `kBorderMarginDeg`、已知 barline 窄条 | 必须 mask |
  | soft_structure | 行线宽带、符干/beam 邻域 | 只降权/标记 surrounding，不删除像素 |
  | symbol_shape | 已检出符号的精确形状：符头椭圆、符干线段、beam quad（`kBeamMaskPadDeg`）、符尾中心线+墨点、连音弧折线、休止框/钩、附点圆、临时记号框、staff 侧滑音斜线折线、TAB evidence 框 ∪ 相交同列 ink 连通域 | 已解释墨迹；**只收 accepted evidence**（见下） |
  | ui / header | 饱和彩色 UI（含膨胀）、skeleton `glyph_exclusions` + number 行局部排除区 | 局部，不整块 |

  **P0-5 evidence accepted/rejected 语义**：不新增公共 JSON 字段，按 kind 判定
  （`src/measure/internal/evidence_semantics.hpp`）：accepted = `notehead_score`（只对最终存活的扩展
  判定符头输出）+ TAB 内容证据（`tab_digit`/`tab_tie`/`tab_mute`/`tab_slide`）；
  `notehead_top_edge_fragment`/`notehead_off_staff`/`notehead_flat_shape` 与 rest 的
  `rest_near_note`/`rest_accidental_glyph`/`rest_timesig_glyph`/`multi_rest_bar`/
  `rest_shape_unknown`/`rest_tab_overlap`/`rest_content_box_missing` 等为 rejected；
  `full_bar_fallback_crop_center` 为 diagnostic。
  多小节休止条门：`width_deg ≥ 0.5×crop.staff_local_box.width`（内容框宽 ≥0.2×image.width 才有效；
  缺内容框记 `rest_content_box_missing` 并跳过该门，不猜页宽；不再用 `0.5×image.width/deg`）。
  rejected/diagnostic 不进 symbol mask，未登记 kind 默认 rejected。slides/accidentals/dots 按符号
  形状进 mask 并计入 `detected_symbol_count`（`notehead_score` 不重复计数）。
  **仍在 TODO**：谱表外加线（ledger lines）无独立检测器/几何来源，未并入 hard mask，加线墨迹会留在
  residual，本版不声称已修。

  残差：`residual = ink −(hard∪symbol∪ui∪header)`，**不做全局长横/长竖形态学删除**；
  `uncovered_ink_ratio = 残差墨迹 / 行区带内有效字形墨迹（去掉 hard mask）`。
  归一化指标（每 cell 的 `metrics`；summary 同名字段为整单元聚合，分母只用内容墨迹/已检符号数，
  不用整页像素/分辨率）：
  `unexplained_ink_rate = residual_ink/(residual_ink+symbol_ink)`（内容=ink 去掉
  hard/UI/header；不含行区带外），`explained_coverage = symbol_ink/(residual+symbol)`；
  `mask_undercover_rate = 1 − symbol_ink/(symbol mask 邻域内 ink)`（检测几何欠覆盖的像素比）；
  `mask_coverage.hard/soft/symbol/ui/header`（占有效内容墨迹比）；
  `residual_components` = 残差连通域数（纯像素统计，不是候选 site）；
  `detected_symbol_count` = noteheads+stems+beams+flags+rests+connectors+slides+accidentals+dots
  + TAB 内容证据（`tab_digit`/`tab_tie`/`tab_mute`/`tab_slide`）数；accepted evidence 与 mask
  同源，rejected/diagnostic 既不进 mask 也不计数。
  summary 保留 raw total（`residual_ink_pixels`/`symbol_ink_pixels`/`residual_components_total`/
  `detected_symbols_total`）与聚合归一化值（`unexplained_ink_rate`/`explained_coverage`/
  `mask_coverage_mean`）；不再含 `candidates`/`candidates_removed`/`candidate_total`/
  `cells_with_candidates` 与 `sites_total`/`site_rate_per_100_symbols`/`attachment_*`/
  `clipped_rate`/`by_label`/`suppressed_by`（P2-8 删除）。
  warning 码：`uncovered_ink`（像素比例超 `AuditOptions.min_uncovered_ratio`，`where=null`）、
  `mask_blindspot`（mask 覆盖异常：symbol>60% 有效墨迹或 total>90%，message 带 hard/soft/
  symbol/ui/header 覆盖率）、`audit_unsupported`（空 crop/deg 非法）、`audit_failed`、
  `audit_skipped_multi_rest`（多小节休止格按契约不读 staff/TAB，不算漏检）。
  `cells` 按 index 升序；同输入两跑逐字节一致。

  标定常量（实现见 `src/measure/audit/internal.hpp`（`audit_masks.cpp`/`audit_metrics.cpp`），
  单位 deg=谱线间距，改动需同步本表并跑 audit 回归）：

  | 常量 | 值 | 含义 |
  |---|---|---|
  | `kBorderMarginDeg` | 0.1 | 图像边界硬 mask 宽度（deg） |
  | `kSoftLineBandPx` | 2.0 | 行线软带半径（只降权，不删除） |
  | `kContentZoneStaffDeg` / `kContentZoneTabDeg` | 1.6 / 1.5 | 有效字形行区带扩展 |
  | `kBeamMaskPadDeg` | 0.1 | beam 形状 mask 膨胀（线宽比例） |
  | `kMaskSuspiciousSymbolRatio` / `kMaskSuspiciousTotalRatio` | 0.60 / 0.90 | mask_blindspot 阈值 |
  | `AuditOptions.min_uncovered_ratio` | 0.06 | uncovered_ink warning 阈值（结构体默认，非 TOML 键） |

- **audit 坐标帧**（统一换算到 `crop.image` 帧一次）：单 staff 行（非多行且 `staff_local_box` 非空）
  符号读自 staff 子图，audit 加 `staff_local_box.x/y`；多行 staff（>1 行）已逐行按 `local_box`
  换算回 `crop.image`，不再加偏移；rests 直接在 `crop.image` 帧；TAB evidence 加
  `tab_local_box.x/y`；hard mask 行线按 `rows[].local_box.y` 收集全部同类型行（多行 staff/tab 都
  进 hard mask），无 rows 时回退 `staff_lines`/`tab_lines` 加对应 `local_box.y`。
- 人工审核页**完全不引用 audit 数据**：不画 uncovered 红框、candidate 框、audit mask、
  audit label/文本或 audit summary；review 只画 measure/staff/skeleton/purify 的正常检测证据。
  `audit.json` 仅离线生成供评估（`review_page` 的 `write_page_review` 不接收 audits 参数）。
- 同输入两跑：`measure.json`、`rests.json`、`staff.json`、`audit.json` 逐字节一致。

### 5.1 数值精度（`common::json_number`）

measure 层所有 JSON 的浮点字段统一在序列化边界量化到 **4 位小数**：

| 量 | 处理 |
|---|---|
| 几何（px / deg / deg²）、分数、比率、覆盖率 | `common::json_number(v)` → 4 位小数 |
| 像素坐标 / 计数 / index / tick | 整数，不经过 helper |
| 毫秒计时 | 只出现在事件流（`*.done`），由 `round_ms` 保留 1 位小数，不进 dump |

- 为什么要量化：`float` 字段直接赋给 `Json` 会被提升成 `0.100000001490116` 这类尾巴，
  且随编译器 / FMA 收缩变化，逐字节回归会飘；quantize 后同一输入的字节与机器无关。
- 量化只改**写出值**，不改计算与内存中的精度；阈值判定仍用原始 `double`/`float`。
- `NaN`/`Inf` 写成 `0`，避免 JSON 里出现 `null` 或序列化抛异常。
- 新增 dump 字段必须走 `common::json_number`，不要直接把浮点赋给 `Json`。
- 覆盖：`measure.json`（`x_ratio`/`confidence`/`evidence.points`）、`rests.json` 与
  `annotations.rests.json`、`staff.json`、`audit.json`（全部 rate / coverage / deg² 字段）。

## 6. 评估（TAB-only 指标）

- `tab_note_f1`：expected=truth 每显示格的**新弹响**（`tie_in=false`）`(cell,string,fret)` 多重集；
  actual=检测的 `tied=false` 块；多重集 P/R/F1（P 门 ≥0.95）。
- `tab_tie_notes`（记录）：actual tied 块 vs truth `tie_in` 数。
- `tab_slide_notes`（P 硬门；V 记录）：actual=dump note 的 `slide_in`/`slide_out`；expected=
  expected note 的 `slides` 列表；键 `(cell,string,fret,slide)` 多重集，P 单元 expected>0 要求
  完全匹配、expected=0 要求 0 误报（old_man_and_sea 2/2），V 单元 truth 无滑音数据只记录。
- truth/expected 的 notes 记录可选 `slides`（truth 侧 SlideType 名，6 种）与
  `hammer`（truth 侧 hammer 标记）；当前语料 old_man m32 2 条 slide、0 hammer。滑音斜线检测
  见 `docs/archive/plan/20261127connection_marks_plan.md`。
- `tab_column_order_ok`（记录）：每格 truth 按 tick 分组 vs actual 按 `x_ratio` 列序列，完全相同的格数。
- `fabrication`（门=0）：actual 非 tied 音不在 expected 新弹响集合内的数量。
- `measure_coverage`（门=1.0）：非 abstain 显示格 / expected cells（空列休止格也算 covered）。
- `abstain_rate`、`crop_ok`、`deterministic`、`fatal_free` 照旧。
- 单元范围：P 三曲 truth 门；**V/hanabi 也按 truth 硬门**（`expected.gated=true`，truth 为用户
  2026-11-20 提供的真实 GP 转出的 `hanabi.gp`；69 格新弹响 247 个、0 差异），当前
  `expected.truth_conflicts` 为空；冲突机制保留，供以后页面/truth 不一致时登记；
  V/yuai、V/stay_with_me 无 truth → dev-only smoke（跑通/不崩/schema/overlay 可 decode，
  记录 columns 数，不比准确率）。

## 7. 已知限制

0. staff 子阶段：临时记号与附点只做符号级识别；临时记号的 `notehead_index=-1` 表示右侧
   符头漏检（目前 ♭ 紧贴符头时符头模板外圈白环校验会失败），下游音高暂不能消费；
   附点休止、反复圆点（小节线两侧）不产出。

1. 节奏（时值/Beat/拍号自洽/跨小节 tie）不在 measure 层：由 assemble 拼装从 staff 符号推导
   （基础实现已接入；时值/Beat/tie 由 assemble 拼装，写出见 `docs/spec/gp7_format_notes.md`）；节奏域（复杂时值组合/拍号变化/
   连音等）待重新设计。TAB 侧只识别括号 tie，staff 弧由 staff 子阶段读。
2. 闷音 `x` 已接入评分门控（§3.2/§4）；V 实测 16 个真实 X 全部判 mute，P 数字无误判；无 X 证据时
   不判 mute（不猜）。
3. V 视频尺度：V 阈值已落地（§3.4），字形模板与 P 共用 §3.2 的每数字 3 个模板；gallery（GP8 合成）
   与 V 同刻印但非 V 实拍，V 仍无独立 truth holdout；新增 V 曲目需先评估再承诺准确率。
4. 连音延续音（TAB 不印数字、只有 staff 弧）本阶段识别不到，TAB 指标按"新弹响"口径比较；
   `tab_tie_notes/tab_column_order_ok` 为记录项（视频多数 tie 不印数字，天然偏低）。
5. slide 的 TAB 斜线检测已接入（P 硬门 old_man 2/2；V 因 GP truth 缺滑音数据只记录）。
   斜线用 `HoughLinesP`（概率采样，短/浅线对图像宽度敏感）在“本格 + 左右邻域”扩展图上再补
   一遍：映射回本格后**完全落在本格图内**的补检线直接接受（墨迹属于本格，本格图漏检是采样
   随机性）；落在邻域条的只接受与本格边界带 ±2px 相交的截断线，完全在邻域且离边界 >2px 的
   邻格内部滑线不接受（防邻格内部滑线误绑）。
   hammer/pull（H/P 字母）未接入；五线谱侧 tie/slur 弧与同系统跨小节补检已接入（§4 staff 子阶段），
   见 `docs/archive/plan/20261127connection_marks_plan.md`。
6. 三连音/多声部等不影响 TAB 数字读取，只影响后续节奏层。

## 配置默认值（`configs/measure.toml`）

measure 只保留五线谱休止的 `[measure.rests]` 几何带（9 键，长度单位 = 五线间距 deg，
面积单位 = deg²）。TAB 数字/滑音/模板/列合并阈值已内聚为算法常量，默认值在
`include/aiaomr/measure/api.hpp`，不再从 TOML 覆盖。

- 校验（`load_options` / `load_rest_options`）：缺段/缺键回退默认值；`[measure]` 顶层只允许
  `rests`；`[measure.rests]` 只允许下表 9 个全局键，**没有 `types` 子段**（原
  `[measure.rests.types.<kind>]` 槽位与 `RestTypeSpec` 已于 2026-12-20 删除，传入时报
  `unknown config key: measure.rests.types`）。未知键/坏类型/非 table 段返回
  `E_CONFIG_ERROR`，不静默回退；CLI 的 `--config` 合并结果由这两个 loader 校验（无第二份
  schema）。

### `[measure.rests]`

| 键 | 默认值 | 说明 |
|---|---|---|
| `band_pad_deg` | `0.5` | 谱表带上下余量 |
| `merge_overlap` | `0.35` | 碎片合并：x 重叠比例下限 |
| `merge_gap_deg` | `0.6` | 碎片合并：纵向间隙上限 |
| `min_area_deg2` | `0.02` | 结构候选全局噪声底；小矩形/模板另有各自门 |
| `min_width_deg` | `0.35` | 最小宽度 |
| `max_width_deg` | `1.7` | 最大宽度 |
| `min_height_deg` | `0.18` | 最小高度 |
| `max_height_deg` | `3.6` | 最大高度 |
| `tab_pad_deg` | `0.55` | 下方 TAB 数字窗口外扩 |

### 显式豁免（不进 TOML 的层内阈值结构）

以下阈值由 `include/aiaomr/measure/api.hpp` 结构体默认值提供，**不是** `configs/measure.toml`
的键；`tools/check_config_defaults_lib/exemptions.py` 逐项登记结构/字段数/原因并校验
（`check_config_defaults.py` 的 `summary exemptions` 输出），按 D6 不把算法阈值灌进 TOML，
也不做“只接一半”的 half-config。C4 registry 已登记其中 136 个可解析字段；`RestThresholds`
只有 9 个全局字段，无按类型槽位；whole/half 小矩形门 9 项 + BLSME rest 模板门 9 项 = 18 条
C4 derived constexpr（B1 head 另有 4 个改值阈值 + 3 个 proposal floor 共 7 条 derivation；
`kSolidNccMin`/`kHollowNccMin` 仍为 legacy）。B1 后 registry 共 **449** 条（skeleton 114 +
measure 136 + constexpr 199）；measured 2 / derived 67 / legacy 380；相对 B0 的 new/changed=16
（3 新 proposal + 9 rest 新门 + 4 head 改值），全部 derivation、非 measured。

| 结构 | 字段数 | 现状与原因 |
|---|---|---|
| `StaffSymbolOptions` | 8 组 / 106 | `read_staff_cells` 的默认参数 `const StaffSymbolOptions& = {}`（`include/aiaomr/measure/api.hpp`；原 CLI `staff_stage` 自行构造已删除）；无 TOML loader；接 106 键需完整键表/校验/测试，按 D6 暂留结构默认值 |
| `AuditOptions` | 1（`min_uncovered_ratio=0.06`） | CLI 默认构造（`src/cli/pipeline/pipeline_measure_stages.cpp`）；不单独为 1 个键开 TOML（避免 half-config） |
| `MeasureThresholds` | 4 组 / 20 | `ReadOptions` 无 TOML 键；`[measure]` 顶层只允许 `rests`；TAB 数字/滑音/字形/列阈值内聚为算法常量 |

- 覆盖口径：`[measure.rests]` 9 键是唯一 TOML 默认值表，`check_config_defaults.py` 校验
  `spec_covered=9/9`；全仓 52/53，余 1 为 `recognition.string_count` 显式 skip。
- 非 skip 的 TOML 键若在 spec 缺默认值，checker 报 `UNCOVERED` 并 exit 1（fail-closed）。

## 量纲与常数（M-74 审计修订）

- 长度统一用 `deg`（五线间距）；面积一律 `deg² = deg*deg`，禁止把 `deg` 当面积（`flag_scan`
  原 `0.10*deg` 已修为 `0.015*deg²`）。
- 当前四个层内常量（**暂不是 configs/measure.toml 键**，后续统一进 ImagingParams/loader）：
  - `flag_min_area_deg2 = 0.015`（符尾连通域面积下限；deg≈17 时≈4px²）
  - 符尾钩间白区厚度 `[0.18, 0.60]deg`（真符尾实测 ~0.33–0.42deg，deg17/deg30 一致；
    原 white/dark 厚度比值 0.5–1.5 随光栅化漂移，已改按 deg 归一的绝对厚度）
  - `refine_min_area_deg2 = 0.028`（符头 refine 连通域下限；deg≈17 时≈8px²）
  - 谱线厚度：复用 `measure_staff_line_thickness_px` 实测，`max_thickness = max(3, 1.5×实测线厚 px)`；
    LEDGER 线长度 `1.3*deg`（原 10px 下限改为防 0 的 2px）。
  - full-bar rest 居中：用 `MeasureInput.staff_local_box` 横向内容中心 ±10% 内容宽；无内容框时
    回退旧 crop 中心并记 evidence `full_bar_fallback_crop_center`。
- 配置注记（2026-12-16 A6 第二阶段复核）：`StaffSymbolOptions` / `AuditOptions` /
  `MeasureThresholds` 不进入 `configs/measure.toml`，见 §配置默认值
  “显式豁免”；`StaffSymbolOptions` 是 `read_staff_cells` 的默认参数（`api.hpp` 的 `= {}`，原
  CLI `staff_stage` 已不再自行构造）、**没有 TOML loader 链路**，禁止只加 TOML 键而无解析
  （避免假 config）。若后续接入统一 ImagingParams/loader，须整组暴露并同步 spec/checker/测试，
  不做 half-config。

## 休止候选：谱线残留不参与碎片合并（H1，2026-12-16；PX-1 相对化）

- `find_components` → `merge_fragments`：高度 ≤ `max(1 行, 0.05·deg)` 的横条（厚谱线在
  实际擦线行外的残留/抗锯齿边；`rest_candidates.cpp` 的 `actual_line_rows` 按行实际墨迹
  总量/触边/覆盖从谱线上下沿求擦除行，不再有固定 `center±pad`；PX-1 前写死 1px）**不并入扁平小字形**
  （另一碎片高度 ≤deg，即整/半休止）；并入高块（符头/符干/梁残片）仍按原规则，既有 evidence
  不变。实测 staff deg 20–30.5 → 0.05·deg=1.0–1.5px（原生只认 1px 残条）；1.4× 缩放到 deg≈28–43
  时门槛 1.4–2.1px，可覆盖 2px 残条。`count_hook_bands` 的 1px 守卫同步删除（单行在 protrude
  判据下本就产不出 band）。
  - **1 行下限（光栅机械底）**：bbox 高度是整数行数；P 尺度归一化后 deg 可到 19.3–19.5，
    0.05·deg=0.965–0.975 **<1px**，若直接与整数高度比较，最小 1 行残条永远不算残条，H1 门在
    deg<20 失效。故 `mergeable` 取 `max(1.0, 0.05·deg)`：1.0 只是“至少 1 行”的量化底，不是
    可调判定阈值；deg≥20 时 0.05·deg≥1，与原值逐位相同。
- 证据（kletka `scale_140`）：整休止主体被谱线行切成两段，上方 1px 残条被 `merge_gap_deg=0.6`
  并回后 bbox 14→18px、fill 0.99→0.817（<whole `fill_min=0.82`）而失配；跳过残条合并后
  字形 35×14px（fill 0.99）正常命中。无残条的整/半休止路径不变；deg=20/40 的合成单测锁
  2px 残条在 deg=20 仍合并、deg=40 不并入扁平字形且高块（>deg）仍合并。
- 证据（kletka P `rotate ±2°×scale 0.70`，2026-12-17；历史旧固定 pad 口径）：整页 0.70
  归一化后 deg=19.5；第 3 根谱线跨 3 行（裁剪坐标 125–127），旧 `center±1` 只擦 124–126，row 127 的 1px 残条（~42% 宽，
  <50% 整行清理门）被 `merge_gap_deg·deg=11.7px` 并进下方 9px 的整休止候选（23×10→23×20，
  高 1.03deg > whole `height_max_deg=0.60`）→ `rest_shape_unknown`，真值 64/65 漏检；取
  `max(1 行,0.05·deg)=1px` 后残条保持独立、整休止 23×10 正常命中（identity 0.70 该谱线仅
  2 行、全被擦掉，本来通过）。合成单测 `test_rest_fragment_merge.cpp` 锁 deg=19.5 的
  “1px 残条不并入 23×10 整休止、仍并入高块（>deg）”，deg=20/40 旧用例不变。

## 滑弦斜线候选与两视图检测（H2，2026-12-16）

- `filter_slide_candidates`：滑弦斜线判据 = 同弦候选内 `width >= slide_width_ratio × height`
  且 `height <= 同弦候选高度中位`（旧判据还要求“明显矮于数字”）。数字字形实测宽高比 0.33–0.74、
  闷音 X 0.83、斜线 0.96–1.00；视频/量化后斜线可与品数字等高，漏网后会成为字形候选：与相邻
  数字并块使整块不可读（丢列）、或作为数字块挡住 Hough 斜线与最近数字的绑定。
- `detect_slides_in_ink` 两视图：原视图经下方连续性校验后一条滑线都找不到时，清掉“整行过半是墨”
  的贯穿弦线行后再跑一次 Hough（斜线在缺口两侧仍共线，由 `maxLineGap` 跨过）补检；原视图已检出
  滑线时不再跑第二视图，第二视图也不覆盖原视图已检出的 `(数字块, 侧)` 框/点，避免横梁边缘误判。
- 证据（old_man_and_sea）：`shift_y_p8` 全高 `/` 不再挡绑定、`\` 不再与 `A:8` 并块，
  cell11 恢复 2/2 滑音（`tab_slide_notes` 0→1.0、TAB F1 0.9955→1.0）；`screenshot_070_q70`
  cell11 由清线视图补出 `/`、`\`（`tab_slide_notes` 0.6667→1.0）；cell22 横梁无误检。
- 沿段墨迹连续性（`tab.slide.ink_continuity`，2026-12-17）：候选 Hough 段必须在**整段每一列**的
  既有墨迹跟踪带（`±kInkTrackHalfWidthDeg·spacing`，与 `ink_points_of` 回采同一带）内都有墨，
  即回采到的有墨列数 == 段覆盖列数 `dx+1`（在 `<2` 点端点退化**之前**统计）；不满足的候选不写入
  `best`/不接受（正常关联、M-79 跨边界半截斜线、清弦线第二视图同一入口生效）。原因：Hough 的
  `maxLineGap` 会把互不相连的两块墨迹（如谱表首反复记号的细竖线与下圆点）桥接成看似合法的短
  斜线；这类“断笔”不是印刷滑音。**不是阈值**：不新增数值/`px`/luma/chroma，不改
  `min_length_deg`/角度/链接间隙等既有阈值，无单元/样本特判；`rule_id` 仅作文档/注释标识
  （当前 `tab_slides` 无 decision trace/预算机制，不写 trace；无新阈值 → C4 阈值 registry 无变化、
  无 `px` 例外）。证据：full 156 共 669 条 `tab_slide` evidence，663 条逐列覆盖 1.0（42 条 gated
  真滑音、167 old_man、496 条 V record-only 全部连续）；6 条不连续 = kletka 2 条误报
  （jpeg-q80×1.40 cell27 缺 5 列、contrast-1.10×0.70 cell31 缺 3 列）+ staff_gallery 4 条无
  measure truth 的记录（非门禁）。合成单测见 `src/measure/tests/unit/test_tab_slides.cpp`
  （连续笔画通过；缺 1 列 / 两段间留 4 列空白的桥接段被拒）。

## staff slide / tie / slur / slide_pairs（2026-12-21）

按 `docs/archive/plan/20261221_slide_slur_tie_plan.md` 执行（assemble/writers 端见 assessment 文档与 `docs/spec/gp7_format_notes.md`）：

- **TAB slide 角度 10–75°**：`MeasureThresholds.tab_slides.min_angle_deg` 20→10（staff `Slides`
  同步）。night bar11/bar51 的 `3—6` 连音滑线实测 ~11°，Hough 只报靠近一端的一小段；
  `tab_slides.cpp` 沿斜率窄带（`±kInkTrackHalfWidthDeg`）把线段续到真实墨迹端点
  （最大 `kSlideContinuationMaxDeg` 弦距），再重新做数字关联/两侧块检查：两侧都有数字的
  连线不产出单侧 `into/out`（`tab_slide_notes` night 2→0），真单侧斜线（old_man 2/2、
  kletka 0/0）不变。`test_tab_slides.cpp` 锁边界/续接。
- **staff slide 检测**：候选优先：整格一次直线/共线残段提取 + 两端局部符头锚定，pair 与
  单侧共用同一条路径；去掉按符头对切 ROI 与 pair/single 两套扫描；只擦滑线中心线窄带
  （0.5deg 半宽），弧扫描后再融合。`slides` 保留原始证据，`slide_pairs` 为融合结果
  （schema v6 见上）。
- **tie/slur 分类**：候选优先：整格一次连通域 + 每候选一次 profile + 端点局部符头锚定；
  去掉按符头对枚举、ROI 重复 CC 与全局 ink id 去重；相邻同音高 → tie（弧端点中夹着其他
  符头时是多音弧 → slur）；长弧参数按 v4 实测放开（见上）；三连音括线由中心线高度覆盖闸剔除。
- **truth/评分**（`assessment.md` §3.2/§3.3）：truth `slide_pairs` dict
  `{bar,from_beat,to_beat,from_string,from_fret,to_string,to_fret,kind:"legato_slide"|"shift_slide"}`
  与 legacy `[[bar,beat],[bar,beat],"legato"]` 归一化。`staff.json` schema<6 或 truth 无 `slide_pairs`
  → pending；有 truth 时 `legato_slide_to`/`shift_slide_to` 按 bar 精确匹配并进 verdict
  （fail → failures）；`tie_arcs`/`slur_arcs` 仍 record-only。`truth_marks` 的 slide 计数按
  “融合 pair + raw 单侧/同 head 斜线”语义计，一条 legato 只算一次。
- **v4 stress 基线**（`P/slur_tie_slide_stress`，47/48 格——skeleton 缺 bar48 是既有分段缺陷）：
  tie intra 56/56、单侧 slide 8/8（bar9/12/13/16/17/20/21/24）、独立 slur 总 28/28（bar23 多 1、
  bar48 缺 1）、legato 77/80、shift 2/0（bar23 的 3 条 legato 滑线被未检出的 ♯ 遮挡而漏 + 2 条
  shift 误报；writer 同步 `slide_dropped` 1 条）。**未用放宽门/改 truth 掩盖**。
- **night**：bar11 与 bar51 同为 `sl.`+直斜线无第二弧 → `shift_slide` 各 1 条（truth 补齐 bar11，
  原先只有 bar51 的 slur 记录）；slur 0/0。**tenshi**：4 条 legatoSlideTo（bars 15/51/59/98）
  4/4 pass、shift 0/0、slur 0/0；新增 staff truth 暴露既有头/空心/计数缺口
  （heads 791/829 missing 38 extra 34、hollow 7/9、bars 8/13/53/57/65 counts）仍 fail，未改 truth。
- **C4/px**：新增/改阈值均为 deg/ratio（无新增 px）：`slides.min_angle_deg=10`（staff/TAB）、
  `slides.pair_min_length_deg=1.5`、`connectors.max_span_deg=40`、`max_height_deg=6`、
  `head_y_tol_deg=6`、`kCrossSpanFactorRatio=2` 及 slide 扫描/融合的 `*Deg`/`*Ratio` 常量；
  `kStemBridgePx` 改为 `kStemBridgeDeg=0.15`；`kChainXEpsilonPx` 改为 `kChainXEpsilonDeg=0.05`。
  registry 由 `tools/calibration_registry.py --build` 生成，`--strict-evidence` violations=0。
- **未验证/风险**：10–20° 新增浅斜线检出的跨条件网格（scale/DPI/noise/rotate）未跑；V 视频帧
  bar98 的滑线被谱线切断靠共线残段合并恢复（阈值基于 v4/tenshi 单批实测）；跨小节 SlideTo、
  H/P 文本、`sl.` 文本识别未做；`tenshi` 结构门失败与 bar48 skeleton 缺口是前置问题。
