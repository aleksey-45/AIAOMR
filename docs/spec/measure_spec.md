# measure 实现规范（measure spec，TAB-only 阶段）

> 状态：Draft v0.2（2026-11-17）。范围调整：**先只做 TAB 读谱**；节奏（时值/Beat/小节自洽）
> 暂停，等待重新设计（见 [measure_plan](../plan/20261117measure_plan.md) §11）。
> 上级设计见 [outline.md §1.5](../architecture/outline.md)；本文是编码依据。

## 0. 范围

- 输入：一个小节的裁片（`skeleton::MeasureCrop`）+ `MeasureContext`；**TAB 读谱为主，另由 staff 子阶段读五线谱符头/符干/横梁与休止**。
- 输出：该显示格的 TAB 事实——按 x 从左到右的列，每列是同时发声的音（弦号/品位/连音/闷音）。
- 不做：时值、Beat、小节拍号自洽、跨小节连音、多小节展开（这些属后续 rhythm 重设计/M4）。
- 对所有谱面都要能尝试：P（扫描谱）与 V（视频拼接页）走同一套代码，差异只由 `video_scale`（成像域/模板，几何判据已统一）
  和裁片尺度决定；V 不承诺准确率，只保证不崩、有可复核证据。

## 1. 输入契约（层间边界）

`read_measure` **只允许**消费：

| 字段 | 用途 |
|---|---|
| `crop.image` | 小节裁片（已裁掉 header），只读像素 |
| `crop.staff_image` / `crop.tab_image` | 首个 staff / TAB 行裁片（多行系统时优先用；缺省回退 `crop.image`） |
| `crop.tab_lines` | 4–6 根 TAB 弦的裁片内 y（升序；相对 `crop.tab_image`，无该图时相对 `crop.image`） |
| `crop.staff_lines` | 五线 y（相对 `crop.staff_image`；仅 `read_rests`/staff 子阶段使用） |
| `crop.deg` | 谱线间距 px（尺度归一基准之一） |
| `crop.index` | 报告编号 |
| `crop.glyph_exclusions` | 本格内已识别字形的局部排除区（系统内拍号变更等），裁片坐标；检测跳过 |
| `MeasureContext.strings` / `video_scale` | 弦数（GP5 编号）、V 成像域/模板开关（M3 起几何判据统一） |
| `MeasureContext.time_beats/time_beat_type` | 本格生效拍号（0=未知）；TAB 读数不用，只透传到 `MeasureData.time` |

禁止读取 `crop.box/page/system/printed/multi_rest_count/header_clipped/tab_box/time_*`（页面/全局语义归
skeleton 与 M4）。该契约由 `tools/check_layers.py`（静态扫描）强制。
多行 staff 的行偏移用 `MeasureRow.local_box`（相对 `crop.image`），不读 `crop.box`。

补充（多行小节）：`crop.rows` 是小节垂直结构；没有 tab 行（如 `staff,staff` 钢琴双谱表）时
TAB 读数**不在本谱范围内**：不调用 `read_measure`，该格 `columns=[]`、`abstain=nullopt`，
只记 `tab_row_missing` warning（不画红 X、不影响 staff/rests）；staff 行由 measure/staff 子阶段
按 `crop.rows` 逐行读，多 staff 行的框换算回裁片坐标后合并。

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
struct MeasureContext { int strings; bool video_scale{false};
                        int time_beats{0}; int time_beat_type{0}; };
```

- 拍号排除区：`read_rests`/`read_staff_symbols` 先按 `crop.glyph_exclusions` 把对应像素从二值/浮点
  墨图中抹掉（多 staff 行时换算到行裁片坐标）；休止候选框与排除区相交时记
  `rest_timesig_glyph` evidence 并跳过，避免系统内拍号数字被当休止/符头。
- `time_*` 只透传（dump 出 `"time"`，供 M4 时值/写谱）；不参与 TAB 读数。

- `columns` 按 `x_ratio` 升序；同列 `notes` 按弦号排序；空 `columns` = 该格没有 TAB 数字
  （休止/多小节休止格），**不是** abstain。
- `x_ratio = 列中心 x / 裁片宽度`，0..1；只在裁片内归一化，不依赖页面坐标。
- `tied`：TAB 的 `(3)` 括号音（不重新弹响）；`mute`：闷音 `x`（当前无样本，恒 false，不猜）。
- `abstain` 只用于"整格 TAB 不可扫"（线位非法/裁片过小/扫描不可用），带原因码。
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
- 括号 `(3)`/`(12)`：P 扫描件高 `0.85–1.60 × spacing`、宽 ≤`0.35 × spacing`；V 视频高
  `0.80–1.45 × spacing`、宽 ≤`0.32 × spacing`。括号弧的成像形态 P/V 差异较大（P 宽高、
  V 窄），当前按 `video_scale` 选成像包络，**数字块几何仍 P/V 共用**；后续改用弧长/端点
  shape 特征后合并为一套。注意不能用数字高比例替代：P 窄品数“1”会与 V 括号细弧重叠。
- `configs/measure.toml [measure]` 的 `video_block_*`/`video_paren_*` 五个键仍解析但
  **deprecated（M3）**：只作旧配置兼容，不参与几何判定；V 差异只保留软模板/细笔画与
  上述括号成像包络。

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
   默认 0.75）与 `margin_min`（第一/第二名分差下限，默认 **0.02**，沿用旧 v0 口径）
   与 `margin_min`（第一名与第二名分差下限），两者都过才判该数字；否则原因码 + abstain 该块。

模板数据格式（`src/measure/tab/tab_glyph_templates.*`）：

- 规范化画布 **16×24、行优先**；旧项目二值模板 1 hex/像素，P 实测软模板 **2 hex/像素（6bit 灰度）**；
- 旧模板来自 `archive/aiaomr-python-v0`（二值、`dilate×2`）；P 软模板由 truth 反推标签 +
  k-means（每数字 3 个变体）标定，来源与限制写在模板文件头；
- **闷音 X**：和品数走同一条分类链（模板标签 10，模板来自同一批 SVG 资产 `x.svg`）。X 比数字更宽
  更高（约 0.85–1.0 × 0.9–1.2 弦距），单独一条候选带（0.55–1.45 / 0.65–1.55 弦距、宽高比 ≤1.8），
  且**不并进数字块**（波浪线/连音线也不进）；分类为 X 时块 `mute=true`、`value=0`（不猜品位，
  JSON `mute:true`，evidence kind=`tab_mute`、label=`X`）。X 与数字混组 → 不猜（glyph_unreadable）。
- **SVG 冷启动模板**：旧 v0 的 `assets/glyphs/*.svg`（本项目刻印样本矢量化，0–9，无第三方字体）
  已迁入 `assets/glyphs/`，由 `tools/gen_tab_glyph_templates.py` 按同一 16×24 归一化流程生成
  `src/measure/tab/tab_glyph_svg_templates.cpp`（0–9 各 1 个 soft 模板 + 1 个 thin 变体）；
  P/V 分类都追加；模板按 48/64/80px 三种栅格化高度各生成 base + 腐蚀 thin 变体，V 追加 thin。
  补齐了 V 软模板缺的 0/5/7（V truth 集无这些品位）。
- **5/6 防混淆（负向证据）**：V 视频里 5 与 6 的模板分常只差 0.001–0.03，普通双闸会拒。
  只在 top1/top2 恰为 5/6 且分差 <0.05、调用方 margin 闸 ≤0.05 时启用：
  1) 模板相对判别像素：从 5/6 模板统计"5 有墨且 6 无墨"和"6 有墨且 5 无墨"像素集，字形在
     两集合的覆盖率差 ≥0.10 时选覆盖高者（正向加分/负向扣分）；
  2) 覆盖不足时退回结构特征（前 40% 行有接近满行墨迹 → 5，否则 6）；仍不明确则拒收。
  其它数字类**不做**额外防混淆（先只做 5/6）。
- **V 括号带**：括号高 `0.80–1.45 × spacing`、宽 ≤`0.32 × spacing`；P 为
  `0.85–1.60 / ≤0.35`（见 §3.1.1 的 imaging 包络）。`video_paren_*` 键仅 deprecated
  兼容，实际常量在 `tab_shapes.cpp`。

### 3.3 列归一

- 同列判定：块中心 `|Δx| ≤ columns.chord_gap_deg × spacing`；否则新列。
- 列顺序按中心 x 升序；`x_ratio` 由裁片宽归一（不随页面缩放变化）。

### 3.4 V 视频尺度（video_scale=true，M3 后只保留成像域差异）

P/S 与 V 的数字块几何共用一套判据（宽/高/aspect，见 §3.1.1）；括号因 P/V 成像形态差异
暂按 `video_scale` 选括号包络（§3.1.1）。`video_scale=true` 还影响分类器模板与局部灰度：

- **V 软模板**：分类器在 P 模板之外追加 V 模板（hanabi truth 反推标签 + k-means，
  k=min(5, max(1, 样本数//2))，6bit/像素）；2026-11-20 用新 truth 重跑：69 格 / 247 个新弹响 /
  248 个字形，23 张模板，gate 247/247。模板数据与 P 模板同文件、同 16×24 归一化流程。
- **薄笔画变体**：V 字形笔画更细时追加 64px 腐蚀 thin 模板（`tab_glyphs.cpp`）。
- 限制：V 模板的标定集含 hanabi；现行独立 holdout 为 da_shi/stay_with_me/yuai（eval_harness
  `HOLDOUT_UNITS`，truth 仍为最小集），新增 V 曲目 / 重标定时只在改完后评一次，不回调阈值。
- 旧 `video_block_*`/`video_paren_*` 五个配置键自 M3 起 **deprecated**：仍解析（config_test 契约），
  但几何判定不再读取；括号成像包络常量在 `tab_shapes.cpp`。

### 3.5 page/truth 冲突登记

truth 与页面内容不一致时，不改 truth、不猜：在 `expected/measure.json` 写
`truth_conflicts{cells, printed, kind, reason, excluded_from}`；评估在列出的指标中排除这些格，
coverage 仍按全部 expected cells 计算。机制保留，但当前没有登记项：hanabi 于 2026-11-20
换用户真实 GP（`truth/hanabi.gp` → `hanabi.gp5`，303 音 / 56 tie-in / 53 休止 beat）后，
旧 6 格（printed 85/89/93/97/101/105）的视频 TAB 与新 truth 逐格一致，`truth_conflicts` 已清空。

## 4. 检测流程

1. 校验 `crop.image` 非空/可解码、`crop.deg>0`、`tab_lines` 非空且严格递增且在裁片内；
2. 连通域候选（带内、不抹弦线）→ 尺寸/面积/弦距过滤 → 括号剥离 → 两位数合并 →
   滑弦斜线剔除 → 0–9 分类（双闸）；
3. 按 x 分列（§3.3），每列内按弦号排序；不可读块/越界块只进 evidence（原因码），不猜；
4. staff 子阶段（`read_staff_symbols`，独立于 TAB）：实心符头模板用 (a, e) 参数化
   （`width=2a`、`height=2a·sqrt(1-e²)`，a=半长轴（deg=staff spacing）、e=离心率；a/e/角度/
   孔比取自真实符头测量，不再用固定 px 网格）。**模板尺寸以 deg 表达**：实心 a 0.62/0.66/0.70、
   e 0.785/0.807（16 模板默认）；`HeadScanScratch` 另有 M4 聚类档 `compact_templates=true`
   时 ≤8 模板（实心 5 + 二分 2 + 全音符 1，A/B 见表；默认关闭作回滚开关）。
   候选生成仍用 raw NCC 低门 0.35；家族复核门保留旧行为（实心 0.72、空心 0.55）以保证
   gallery/hanabi 逐字节不变。复核不过门时用**加权 ZNCC（WZNCC）**：
   WZNCC = Σw(I−μIw)(T−μTw)/√(Σw(I−μIw)²·Σw(T−μTw)²)，模板预生成权重图（墨 1.0、
   1px 过渡 0.6、外环 2–4px 软带 0.2、更外围 0；空心族洞内 0.5），谱线行再降权 0.25，
   候选附近 ±2px 做局部对齐取最大。
   **WZNCC 门按同模板族相对分数**（M4）：用本页已确认（raw NCC 过本族门）符头的 WZNCC 中位
   ×0.85 作主门，并 clamp 到 [0.50, 绝对 fallback]；样本 <16 时直接用绝对 fallback
   （实心 0.68、全音符 0.52）。绝对门只作 fallback/上界，不再作为唯一门。救援候选仍叠
   原有几何闸：实心 NCC≥0.58 + 椭圆内部实心墨≥0.85（外圈白环下限 0.30）；空心 NCC≥0.40 +
   填洞覆盖率≥0.82、洞圆度≥0.75、质心偏移≤1.3px。诊断：`RawNoteHead.raw_ncc/weighted_ncc`
   保留在内部结构；救援符头的分数写 staff.json evidence `notehead_score`（label `raw=… wz=…`），
   raw 通过符头不额外写 evidence（保持 P/kletka、gallery 的 staff JSON 逐字节不变）。
   `score_split_no_blank`（skeleton 未给 staff/tab 子图）时按 `tab_lines` 从整格兜底切出
   staff 带再读符号。
   休止模板（`rest_template_match`）同一套 WZNCC：模板墨 1.0、1px 过渡 0.6、3px 外环 0.2，
   整行全黑谱线降权 0.25；raw 容差门（coverage/precision/score）不过且 WZNCC≥0.82、
   coverage≥0.80、precision≥0.55 时补收（da_shi/gallery/hanabi 实测残差候选 WZNCC
   达阈值者均为已收休止的邻位重复，输出逐字节不变）。
   谱线外符头（加线/延伸音）：网格按五线边缘间距外推，但外推位与实际印刷位仍有 2–6px 误差，
   旧 `notehead_off_staff` 容差 0.20–0.22deg 会把合法高音/低音判出界。现对“离谱外线
   ≥0.75deg、WZNCC/内部实心墨证据≥0.78、离谱外线≤2.5deg”的候选把容差放宽到
   `off_staff_tol_deg=0.55`（`StaffSymbolOptions::NoteHeads::off_staff_*`，内部默认值）。
   M5 已删除早期的 ±10px“椭圆内部墨/外圈白”blob 局部搜索（无正例的死代码）：off-staff 只保留
   deg 外推 + 几何证据闸，不再搜索像素邻域。实测谱线外无印刷符头的列（只有符干+梁）不会
   因放宽容差被误加成符头。
   临时记号部分：先做**临时记号字形预检**
   （♯/♭/♮ 模板 1px 容差评分 + 尺寸/面积/margin 闸 + 八分休止区分，不关联符头），
   把字形框扩 1px 作为符头白环统计的**豁免区**；符头检测后对预检字形按“符头左侧 +
   类别音高锚点 + 无更近符头”关联，关联成功才输出 accidentals。白环其余部分完整统计，
   不再整片忽略左环。
   附点：只在**符头右侧/休止右侧**窗口取小圆点，线上音符的附点在线上方间，支持双附点与
   dotted rest（`StaffRest.dotted/dot_count/dot_boxes`）。紧贴小节线（≤5deg）且成列/离符头远的
   记号按转调 key signature 排除。见 `docs/plan/20261124accidental_dot_plan.md`。
5. 证据：可读块 `kind=tab_digit`、tie 块 `kind=tab_tie`、滑音斜线 `kind=tab_slide`（box=斜线框，
   label=`slide <SlideType> <弦字母>:<品>`，`points` 为沿斜线回采的墨迹折线）、原因码块
   `kind=<reason>`，
   均带 `label`：`<弦字母>:<品>`（4/3/2/1 弦 = G/D/A/E，如 `G:4`、`D:11`），tie 前缀 `tie `，不可读块为 `abstain <reason>`；
5. 整格不可扫 → `abstain{reason}`；否则返回 columns。

原因码（稳定字符串）：`missing_tab_lines`、`tab_band_too_small`、`string_unknown`、
`string_out_of_range`、`glyph_unreadable`、`too_many_glyphs`、`tab_scan_unavailable`。

## 5. 导出与审核

- `measure.json`：`{schema_version:2, layer, summary{cells,columns,notes,abstained},
  measures[{index, columns[{x_ratio, notes[{string,fret,tied,mute,slide_in?,slide_out?}],
  confidence}], evidence[{kind,box,label,confidence,points?}], abstain, warnings}]}`；
  `slide_in/out` 是 SlideType 名（如 `intoFromBelow`），无则省略；`evidence.points` 是斜线
  `tab_slide` 的墨迹折线（无则省略）。
- `rests.json` + `annotations.rests.json`：休止字形（kind/bbox/hook_bboxes/color `#00FFFF`）。
- `staff.json`：`{schema_version:4, layer:"staff",
  summary{cells,noteheads,stems,beams,flags,accidentals,dots,connectors},
  cells[{index, noteheads[{box,cx,cy,line_index,space_index,position,fill,width_deg,height_deg,
  angle_deg,ellipse_width_deg,ellipse_height_deg,ellipse_angle_deg,aspect,confidence,dotted,dot_count,accidental?}], stems[{box,x,y_top,y_bottom,up,
  length_deg,notehead_indices,beam_layers,confidence}], beams[{quad[[x,y]×4],layer,stems[]}],
  flags[...], accidentals[{box,kind,notehead_index,center_x,center_y,confidence}],
  dots[{box,notehead_index,center_x,center_y,confidence}],
  connectors[{kind:"tie"|"slur",from_head,to_head,box,points[[x,y]...]}],
  evidence[{kind,box,confidence,label}], warnings[{code,message,where}]}]}`。
  `connectors` 是 v1 的 tie/slur 连音弧：两端都关联到本格相邻符头（同音高= tie、不同音高=
  slur），`points` 为弧墨迹折线（左→右）；跨小节/被裁片边缘切断的弧本期不输出。
  `kind ∈ {sharp, flat, natural}`；临时记号只在符头左侧窗口产出，`notehead_index` 必有值；
  `dotted/dot_count` 与 `dots[]` 同源。
  不含 `timings`/`counts`（每次运行都会变，写进去会让逐字节比对失效，那些走 `staff.done`）。
  浮点固定 4 位小数，`cells` 按 `index` 升序，字段按 key 排序。
- **梁/符干几何归一化（M2/M5，`staff/beam_scan.cpp` + `staff/stem_scan.cpp`）**：梁厚/符干宽比
  不再用固定 px 基准。符干宽取两端 stem 框宽/deg 后夹在
  `[stem_width_min_deg, stem_width_max_deg]=[0.08,0.15]deg`（1px 量化时仍有抗锯齿下限），
  梁厚换算成 deg 后与 `stem_width_deg` 做 ratio 闸；成对符干最小间距改为
  `max(1px, min_pair_gap_deg*deg)`（默认 0.06deg）。stem 追踪的 drift/attach/width 均为
  `*_deg × deg`（`drift_max_deg`/`attach_gap_deg`/`width_max_deg`）；M5 起断口容差
  `gap_deg{0.15}`（旧 `gap_px` 仅兼容保留，不再读取），内部 `max(1px, round(gap_deg×deg))`。
  剩余 px 仅保留为抗锯齿/扫描窗余量（±2px、`+2` band 分隔、`max(2,…)` 下限），不作语义阈值。
- 不再生成单格 overlay/contact 图：人工审核只看页级 `page_XXX.staff.review.png`（staff 子阶段）
  与 `page_XXX.measure.review.png`；`measure.json`、`staff.json` 与页级图同为 review 真源。
- `audit.json`（残差墨迹覆盖审计，schema_version=1，只读观测，不参与判定）：
  `{schema_version:1, layer:"measure", cells[{index, uncovered_ink_ratio,
  candidates[{bbox,area,ink_ratio,guess ∈ {head,rest,tab_digit,other}}],
  warnings[{code,message,where}], metrics{unexplained_ink_rate,site_rate_per_100_symbols,
  attachment_ratio,explained_coverage,mask_coverage{hard,soft,symbol,ui,header},
  site_area_deg2_median/p90,residual_ink_pixels,symbol_ink_pixels,attachment_components,
  residual_components,site_count,detected_symbol_count}}],
  summary{cells,cells_with_candidates,candidate_total,warning_total,sites_total,
  detected_symbols_total,unexplained_ink_rate,site_rate_per_100_symbols,attachment_ratio,
  explained_coverage,mask_coverage_mean{...},residual_ink_pixels,symbol_ink_pixels,
  attachment_components_total,residual_components_total}}`。
  task-36 起 `candidates` 表示 **site（聚合后的可疑站点）**，数量不再等于残片数；
  新增字段为 additive，旧读取方按旧字段仍可工作（schema_version 仍为 1）。
  计算口径（mask 精修版，task-34；见 `docs/plan/20261129mask_refine_plan.md`）：
  `crop.image` Otsu+hysteresis 二值墨迹后分四通道 mask：

  | 通道 | 内容 | 语义 |
  |---|---|---|
  | hard_structure | 谱线/TAB 弦线中心 ±1px（按实测线厚自适应加宽）、图像左右边界 2px | 必须 mask |
  | soft_structure | 行线宽带、符干/beam 邻域 | 只降权/标记 surrounding，不删除像素 |
  | symbol_shape | 已检出符号的精确形状：符头椭圆、符干线段、beam quad（含尾部 ±1.5deg 延伸补覆盖）、符尾中心线+墨点、连音弧折线、休止框/钩、附点圆、临时记号框、TAB 证据框（pad 8px）；全局 pad 2px | 已解释墨迹 |
  | ui / header | 饱和彩色 UI（含膨胀）、skeleton `glyph_exclusions` 局部排除区 | 局部，不整块 |

  残差 v2：`residual = ink −(hard∪symbol∪ui∪header)`，**不做全局长横/长竖形态学删除**；
  连通域按位置（staff 区/TAB 区/行区外）与形状做**局部二次复核**（只读，不写检测输出），
  得到内部 `reason ∈ {head_like, rest_like, tab_digit_like, arc_like, ambiguous_structural,
  structural_line, structural_left, text_like, unknown}` 与 `score`（仅审计排序）。
  `text_like`（印刷小节号/灰 UI 小字）、`structural_line`（行线残留）、`structural_left`
  （左缘 clef/调号/TAB 字样）在候选层剔除；`ambiguous_structural` 保留为候选（不删除像素）。
  候选门限：面积 ≥ max(16px, 0.08deg²)、bbox 不贴边、位置在谱表 ±1.6deg / TAB ±1.5deg 行区带内、
  bbox 尺寸 < 8deg；`adjacent_to_explained` = 候选 bbox 外扩 2px 与 symbol mask 相交
  （贴已检符号的漏检不直接 mask）。**v3 M1（task-41）：以下规则不再删除候选，只给 site 打标签**（标签只影响展示/统计，
  不参与判定；`candidates` 保留这些 site）：`structural`（clef/大号文字/左缘结构字形/
  内容界外页边文字/行线残段/TAB 证据边缘小残段）、`text_like`（印刷号/灰 UI 小字）、
  `edge_clipped`（裁片左右 0.5deg 边界带内的跨裁片弧/边缘结构笔画）、
  `known_unsupported`（谱表内连音弧、稀疏小字形、检测已标 glyph_unreadable/abstain/failure
  区域）。只有 attachment（贴 beam/stem/TAB evidence ≤6px）仍按 explained 处理、不产生候选
  （M2/M3 再标签化）。`audit.json` 候选新增 `labels[]`；metrics 新增 `clipped_rate`
  （edge_clipped site 占比）、`mask_undercover_rate`（symbol mask 邻域未覆盖 ink /
  (undercovered+symbol_ink)）、`by_label`（label→site 数）；summary 同步给 by_label/clipped_rate。
  v3 M2（task-43）：
  - **L0 页面结构层**：hard mask 只来自 skeleton rows 已知几何——谱线/TAB 弦线中心、
    图像边界、`glyph_exclusions`（signature/time 局部）、`rows[kind==number]` 整条号行；
    候选结构标签改为 **rows 音乐行区外**（号行/页边/标题）→ `structural`；
    删除 content_start/左缘 10%/内容右界/`structural_text` 字号阈值等按个案试出的特判。
  - **L1 符号/evidence 联合解释**：已检符号仍用精确形状 mask；TAB evidence 改为
    “evidence 框 ∪ 与框相交的同列 ink 连通域”（在 `ink−hard` 上取 CC），删除固定
    evidence pad 6/8/12 与 TAB 括号三条件；薄横条/极端长宽比统一用几何比例打 `structural` 标签。
  - attachment 解释间距从固定 6px 改为 `kAttachmentGapDeg=0.3`（deg 归一化）；仍归 explained。
  - site 标签体系（`edge_clipped/known_unsupported/structural/text_like`）、归一化指标
    （`unexplained_ink_rate/site_rate_per_100_symbols/explained_coverage/clipped_rate/by_label`）
    保持不变；audit.json 兼容。
  v3 M3（task-46）**阈值归一化**（全部按 deg/ratio/页面自适配；值来自 train kletka/hanabi 分位，
  不用 da_shi）：
  | 旧（绝对/经验） | M3 归一化 | 说明 |
  |---|---|---|
  | `kBorderMarginPx=2` | `kBorderMarginDeg=0.1` | 图像边界硬 mask |
  | `kMinCandidatePx=16` + `kMinCandidateAreaDeg2=0.08` | `kMinCandidateAreaDeg2=0.02` | 去掉 px 下限 |
  | `kHeadNearExplainedPx=2` | `kHeadNearExplainedDeg=0.1` | adjacent_to_explained |
  | `kUiMeanGrayMax=118`（绝对灰度） | `kUiWhiteRatioMax=0.55` × 页面 90 分位白场 | UI/灰字 text_like |
  | beam `quad pad 8px` + 尾部 1.5deg/0.3deg 补丁 | `kBeamMaskPadDeg=0.1` | 只按线宽比例膨胀，不再延长 |
  | 印刷号小字 `kTextMaxHeightDeg=1.0/kTextDigitMaxWidthDeg=1.9/kTextMaxInkRatio=0.56` | 删除（M2 起由 rows 号行/行区外标签处理） | 不再按字号阈值 |
  | `kStructuralText*` / `kLeftEdgeStructuralRatio` / `kStructuralLeft*` | 删除 | M2 起由 rows 已知几何替代 |
  标签（`known_unsupported/edge_clipped/structural/text_like`）**只打标签、不删 site**；
  唯一仍做 suppression 的是 attachment（贴已检符号/evidence 的 artifact），其计数输出到
  `metrics.suppressed_by{attachment:N}`（summary 同步聚合），audit.json 兼容（additive）。
  v3 M4（task-52）：
  - **取消最后的 component 级删除**：attachment 也改为候选保留 + `attachment` 标签；
    贴已检符号/evidence 的 explained 计数仍写入 `metrics.suppressed_by{attachment:N}`
    （语义是“归 explained 的 artifact 片段数”，不是被删除的候选数）。audit 只保留
    像素级解释 mask（hard structure/soft/symbol/ui/header）；没有任何 artifact 类型的
    “删候选”规则。
  - `max_candidates` 截断移到 site 聚合之后：先把残片按 1.5deg 聚成 site，再按上限截断，
    避免带 label 的 artifact 残片在聚合前被截掉导致标签丢失。
  - labels 只用于展示/统计（by_label/suppressed_by），不参与候选排序、过滤或合并优先级；
    代码里无 unit/cell 名。
  `uncovered_ink_ratio = 残差墨迹 / 行区带内有效字形墨迹（去掉 hard mask）`。
  候选聚合（task-36）：同一 cell 内距离 <1.5deg（或膨胀重叠）的残片并成一个 **site**；
  `candidates` 输出 sites（bbox=union、area=碎片面积和、guess=最高优先级 reason 的 guess），
  原始碎片数进 `residual_sites` warning message（`sites=N components=M other_suppressed=...
  attachment_suppressed=...`）；距已检 beam/stem/evidence ≤6px 的残片归 explained（只进
  attachment 抑制计数、不画框）；`other` 类 site 保留并打 `structural`/`known_unsupported` 标签
  （M1 起不再删除候选；holdout 评估按 audit_truth verdict 计 P/R）。
  归一化指标（每 cell 的 `metrics`；summary 同名字段为整单元聚合，分母只用内容墨迹/已检符号数，
  不用整页像素/分辨率）：
  `unexplained_ink_rate = residual_ink/(residual_ink+symbol_ink)`（内容=ink 去掉
  hard/UI/header；不含行区带外），`explained_coverage = symbol_ink/(residual+symbol)`；
  `site_rate_per_100_symbols = 100*site_count/max(1, detected_symbol_count)`，
  detected_symbol_count = noteheads+stems+beams+flags+rests+connectors+TAB evidence 数；
  `attachment_ratio = attachment_components/(attachment_components+residual_components)`；
  `mask_coverage.hard/soft/symbol/ui/header`（占有效内容墨迹比）；`site_area_deg2_median/p90`
  （site bbox 面积按 deg² 归一化）。summary 同时保留 raw total（`residual_ink_pixels`/
  `symbol_ink_pixels`/`sites_total`/`detected_symbols_total`/`attachment_components_total`/
  `residual_components_total`/`candidate_total`），以及聚合归一化值
  （`unexplained_ink_rate`/`site_rate_per_100_symbols`/`attachment_ratio`/`explained_coverage`/
  `mask_coverage_mean`）；per-class（P/V）分开看由 assessment 侧按单元 class 聚合（record-only）。
  warning 码：`uncovered_ink`（**有候选**且比例超阈值，`where`=首候选 bbox）、
  `uncovered_ink_no_candidate`（比例超阈值但候选全被门限/结构复核剔除，message 带
  text_like/structural 抑制计数——明确是掩码/门限盲区，不当漏检）、
  `mask_blindspot`（mask 覆盖异常：symbol>60% 有效墨迹或 total>90%，message 带 hard/soft/
  symbol/ui/header 覆盖率）、`residual_head`、`residual_rest`、`residual_tab_digit`、
  `residual_arc`、`residual_ambiguous_structural`（后者只在对应 reason 的候选存在时给，
  message 带 by_reason 计数）、`residual_known_limitation`（本期不输出的真实弧/稀疏字形抑制计数）、
  `residual_structural_suppressed`（结构字形/边缘残段/读不出区域抑制计数）；多小节休止格按契约不读 staff/TAB，只记
  `audit_skipped_multi_rest`，不算漏检。候选只报告形状，不猜音符/品位；`audit.json` 旧字段
  `bbox/area/ink_ratio/guess` 不变，reason/score/mask 统计只进 warning message（公共 API 不变）。
  `cells` 按 index 升序；同输入两跑逐字节一致。

  标定常量（task-34 mask 精修；实现见 `src/measure/audit/audit.cpp`，单位 deg=谱线间距，
  改动需同步本表并跑 audit 回归）：

  | 常量 | 值 | 含义 |
  |---|---|---|
  | `kBorderMarginPx` | 2 | 图像边界硬 mask 宽度 |
  | `kSoftLineBandPx` | 2.0 | 行线软带半径（只降权，不删除） |
  | `kMinCandidateAreaDeg2` / `kMinCandidatePx` | 0.08 / 16 | 候选最小面积（deg² 缩放，替代固定像素门） |
  | `kMaxCandidateWidthDeg` / `kMaxCandidateHeightDeg` | 8.0 / 8.0 | 候选 bbox 上限 |
  | `kContentZoneStaffDeg` / `kContentZoneTabDeg` | 1.6 / 1.5 | 候选位置分区扩展（谱表上下加线区/ TAB 行区） |
  | `kEdgeBandDeg` | 0.5 | 裁片左右边界带（跨裁片弧/边缘结构剔除） |
  | `kAttachmentGapPx` | 2.0 | 候选贴 beam/stem/evidence 的判定距离 |
  | `kKnownLimitationArcMaxInkRatio` | 0.28 | `known_limitation`（本期不输出弧/稀疏字形）ink_ratio 上限 |
  | `kStructuralTextMinHeightDeg` / `MaxInkRatio` / `MaxWidthDeg` | 1.7 / 0.45 / 2.0 | clef/大号文字结构字形剔除 |
  | beam 尾部延伸（quad x 跨度外扩 1.5deg）/ evidence mask pad | 1.5deg / 8px | 已检几何与印刷墨迹差的覆盖补偿 |
  | `kHeadNearExplainedPx` | 2.0 | `adjacent_to_explained` 判定距离 |
  | `kHeadWidthMinDeg`~`MaxDeg`、`kHeadHeightMinDeg`~`MaxDeg`、`kHeadMinInkRatio` | 0.45~2.4、0.5~2.2、0.45 | head_like reason |
  | `kRestHeightMinDeg`~`MaxDeg`、`kRestWidthMaxDeg`、`kRestMaxInkRatio` | 1.1~4.5、2.6、0.62 | rest_like（细/稀疏） |
  | `kWideRestWidthDeg` / `kWideRestHeightDeg` / `kWideRestMinInkRatio` | 1.45 / 0.70 / 0.25 | 横向休止（全/二分） |
  | `kArcWidthMinDeg` / `kArcHeightMaxDeg` / `kArcMaxInkRatio` | 1.6 / 1.5 / 0.45 | arc_like（tie/slur 残段） |
  | `kStructuralAspect` / `kStructuralMinInkRatio` | 4.0 / 0.45 | ambiguous_structural 长条判据 |
  | `kLineFragmentMaxHeightDeg` / `kLineFragmentMinWidthDeg` | 0.18 / 1.2 | 行线残留（structural_line） |
  | `kStructuralLeftGapDeg` / `kStructuralLeftMinHeightDeg` | 0.5 / 1.2 | 左缘结构字形（clef/号/TAB 字样） |
  | `kTextMaxHeightDeg` / `kTextDigitMaxWidthDeg` | 1.0 / 1.9 | 印刷号数字小字（text_like） |
  | `kUiMeanGrayMax` | 118 | 半透明 UI/灰字均值门 |
  | `kMaskSuspiciousSymbolRatio` / `kMaskSuspiciousTotalRatio` | 0.60 / 0.90 | mask_blindspot 阈值 |
  | `AuditOptions.min_candidate_area_deg2` / `min_uncovered_ratio` / `max_candidates` | 0.45 / 0.06 / 32 | 公共可调门限（API 参数，保持兼容） |
- 人工审核页对 `audit.json` 中非空 candidates 画红框（`abstain` 样式 + `uncovered <guess>` 标签）；
  P/hanabi 候选为 0 时不新增任何标注，review 图保持逐字节不变。
- 同输入两跑：`measure.json`、`rests.json`、`staff.json`、`audit.json` 逐字节一致。

## 6. 评估（TAB-only 指标）

- `tab_note_f1`：expected=truth 每显示格的**新弹响**（`tie_in=false`）`(cell,string,fret)` 多重集；
  actual=检测的 `tied=false` 块；多重集 P/R/F1（P 门 ≥0.95）。
- `tab_tie_notes`（记录）：actual tied 块 vs truth `tie_in` 数。
- `tab_slide_notes`（P 硬门；V 记录）：actual=dump note 的 `slide_in`/`slide_out`；expected=
  expected note 的 `slides` 列表；键 `(cell,string,fret,slide)` 多重集，P 单元 expected>0 要求
  完全匹配、expected=0 要求 0 误报（old_man_and_sea 2/2），V 单元 truth 无滑音数据只记录。
- truth/expected 的 notes 记录可选 `slides`（GP5 `NoteEffect.slides`，6 种 SlideType 名）与
  `hammer`（GP5 `NoteEffect.hammer`）；当前语料 old_man m32 2 条 slide、0 hammer。滑音斜线检测
  见 `docs/plan/20261127connection_marks_plan.md`。
- `tab_column_order_ok`（记录）：每格 truth 按 tick 分组 vs actual 按 `x_ratio` 列序列，完全相同的格数。
- `fabrication`（门=0）：actual 非 tied 音不在 expected 新弹响集合内的数量。
- `measure_coverage`（门=1.0）：非 abstain 显示格 / expected cells（空列休止格也算 covered）。
- `abstain_rate`、`crop_ok`、`deterministic`、`fatal_free` 照旧。
- 单元范围：P 三曲 truth 门；**V/hanabi 也按 truth 硬门**（`expected.gated=true`，truth 为用户
  2026-11-20 提供的真实 GP 转出的 `hanabi.gp5`；69 格新弹响 247 个、0 差异），当前
  `expected.truth_conflicts` 为空；冲突机制保留，供以后页面/truth 不一致时登记；
  V/yuai、V/stay_with_me 无 truth → dev-only smoke（跑通/不崩/schema/overlay 可 decode，
  记录 columns 数，不比准确率）。

## 7. 已知限制

0. staff 子阶段：临时记号与附点只做符号级识别；临时记号的 `notehead_index=-1` 表示右侧
   符头漏检（目前 ♭ 紧贴符头时符头模板外圈白环校验会失败），下游音高暂不能消费；
   附点休止、反复圆点（小节线两侧）不产出。

1. 节奏（时值/Beat/拍号自洽/跨小节 tie）未做，等重新设计；M4 写出 GP5 前必须补。
2. 闷音 `x` 无 P/V 样本，恒 false（走原因码，不猜）。
3. V 视频尺度：V 阈值/软模板已落地（§3.4）；模板已于 2026-11-20 按新 truth 重跑，
   但标定集=评测集、无独立 V holdout；新增 V 曲目需重标定后再承诺准确率。
4. 连音延续音（TAB 不印数字、只有 staff 弧）本阶段识别不到，TAB 指标按"新弹响"口径比较；
   `tab_tie_notes/tab_column_order_ok` 为记录项（视频多数 tie 不印数字，天然偏低）。
5. slide 的 TAB 斜线检测已接入（P 硬门 old_man 2/2；V 因 GP truth 缺滑音数据只记录），
   但 hammer/pull（H/P 字母）与五线谱 tie 弧仍未接入，见 `docs/plan/20261127connection_marks_plan.md`。
6. 三连音/多声部等不影响 TAB 数字读取，只影响后续节奏层。
