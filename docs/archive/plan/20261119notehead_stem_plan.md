# 20261119 符头/符干检测计划（休止符之前）

状态：v0.3。符头实际改为旧版解析椭圆模板 NCC（不擦谱线）；`--until staff`、品红 review、rest_near_note、stem 实际宽度已接线；配置解析和真实标定待做。
关联：`docs/archive/plan/20261118rest_plan.md`、`docs/spec/measure_spec.md`。

## 1. 目标

当前 rest 候选在整条五线谱带内扫所有墨迹，再靠尺寸/钩数/TAB 闸过滤。yuai 一次产生 900+ 候选，绝大多数是符头、符干、符梁和碎片；休止符只占极小一部分。r16 又常和符尾/符干混淆。

本计划把顺序改成：

```text
skeleton MeasureCrop
  → 符头检测（本小节全部符头先做完）
  → 符干检测（所有符头完成后才开始）
  → 休止符检测（用符头/符干做负证据/掩码）
```

注意：符头和符干不是逐符号交替做。必须先完成当前 `MeasureCrop` 的全部符头检测，再进入符干检测。

目标：

1. 先稳定检出符头，包括实心和空心；
2. 再对每个符头检出符干；
3. rest 候选生成前排除符头/符干区域，减少 900+ 噪声；
4. review 仍是页级阶段合成图，不产生分图。

非目标：

- 不判音高、不判时值、不判符尾/符梁；
- 不处理附点、连音、装饰音、grace note；
- 不替代 TAB 读取；
- 首版不做全曲端到端，只做 P + yuai 片段验证。

## 2. 放置位置

放在 measure 层内部，作为 `staff` 子模块：

```text
src/measure/staff/
  noteheads.cpp      # 符头候选与分类
  stems.cpp          # 符干检测
  rests.cpp          # 已有；改为可接收 StaffSymbols
  rest_candidates.cpp
  staff_internal.hpp
include/aiaomr/measure/api.hpp
```

不新增层。CLI 只编排，不写业务逻辑。

新增 public API 草案：

```cpp
enum class NoteHeadFill { kFilled, kHollow };
enum class StaffPosition { kOnLine, kInSpace };

struct NoteHead {
    common::Rect box;       // crop 像素
    float cx{0};
    float cy{0};
    int line_index{-1};     // 最近线 0..4
    int space_index{-1};    // 0..3；线上时 -1
    StaffPosition position{StaffPosition::kOnLine};
    NoteHeadFill fill{NoteHeadFill::kFilled};
    float width_deg{0};
    float height_deg{0};
    float aspect{0};
    float confidence{0};
};

struct Stem {
    common::Rect box;
    float x{0};             // 垂直中心 x
    float y_top{0};
    float y_bottom{0};
    bool up{false};         // 从符头向上/向下
    float length_deg{0};
    std::vector<int> notehead_indices;  // 可挂多个符头
    float confidence{0};
};

struct StaffSymbols {
    int index{0};
    std::vector<NoteHead> noteheads;
    std::vector<Stem> stems;
    std::vector<Evidence> evidence;
    std::vector<Warning> warnings;
};
```

`read_rests` 增加可选输入：

```cpp
Result<RestData> read_rests(const skeleton::MeasureCrop& crop,
                            const MeasureData& tab,
                            const StaffSymbols* symbols,
                            const RestOptions& options);
```

默认传 nullptr，保持旧调用兼容；有 symbols 时启用排除逻辑。

## 3. 输入契约

只读 `MeasureCrop` 的小节级信息：

```text
crop.image
crop.deg
crop.staff_lines   // 5 条，相对裁片左上角
crop.index
```

不读 `crop.box / page / system / printed / multi_rest_count / header_clipped`；页面坐标只由 CLI/review 使用。

所有几何阈值用 deg；px 只允许出现在“谱线行忽略半径”这类与渲染像素直接相关的实现细节，并在配置中注明。

## 4. 符头检测

### 4.1 预处理

- 灰度化后转浮点墨迹图（`1 - gray/255`），**不擦谱线**。
- 模板匹配直接在整张裁片上做；谱线是水平细线，不匹配椭圆模板，不需要先分割。
- 不做整页重采样。

### 4.2 候选生成：解析椭圆模板 NCC

按旧版路线生成实心/空心椭圆模板：

```text
宽：1.0 / 1.1 / 1.2deg
高：0.8 / 0.9 / 1.0deg
角度：-15 / -5 / 0deg
空心：椭圆环，环宽约 0.24deg
```

对每个模板做 `matchTemplate(TM_CCOEFF_NORMED)`；峰值提取用**稀疏路径**：先按 NCC 下限阈值化，`findNonZero` 后只对过阈值的点检查局部极大，不做全图 dilate + 全像素扫描。NCC 下限先 0.68，候选中心取模板中心。

仅符头阶段：模板按 deg 缓存（同页/同尺度复用）；匹配只在墨迹内容 bbox 上做，外侧按最大模板半宽扩一圈，避免贴边符头被裁掉。

### 4.3 候选验收

- 模板窗口内墨量占比 0.30–0.88；
- 横向/纵向 span >= 0.60；
- 高度约 0.75–1.15deg、aspect <= 1.5；
- 同位置多模板命中按中心距离去重，保留最高分；
- 位置、高度相似后再进入符干。

### 4.4 空心符头

- 同时生成实心椭圆与空心椭圆环模板；
- 用实心/空心模板最高分判类型；
- 空心环宽先按 0.24deg；
- 空心 whole note 没有符干；空心 half note 有符干；
- review 不区分实心/空心颜色，统一品红染色。

### 4.5 位置判据

符头中心只能落在两种位置：

```text
线上：  |cy - 线位置| <= line_tol_deg
线中央：|cy - 相邻线中点| <= space_tol_deg
```

位置搜索是**整张裁片**，不是五线谱带；五线上下继续按 `±0.5deg、±1deg、±2deg…` 延伸，**不检测临时谱线**。也就是：

```text
L0, L1, L2, L3, L4
L0-1deg, L0-2deg, ...
L4+1deg, L4+2deg, ...
```

以及它们之间的中点。不要因为符头在五线外就丢弃。

初值：

```text
line_tol_deg  = 0.20
space_tol_deg = 0.22
```

两者都不满足则拒绝，记 evidence `notehead_off_staff`。这里不使用“中心相对中间线偏移”字段，只看贴线/贴间。

### 4.6 高度相似

同一系统内符头高度应接近：

- 每个 system 先估中位高度 `h_med`；
- 接受 `0.75 * h_med <= height_deg <= 1.25 * h_med`；
- 超出记 `notehead_height_outlier`；
- 不跨 system 共用中位数，V 拼接页按 page/system 分别估。

### 4.7 去重与合并

- 同一位置多个重叠候选，按圆度/面积/置信度保留一个；
- 符头与符干相连时，只从“圆头”区域取 bbox，不把符干算进宽高；
- 符头被谱线切成上下两半时，允许按 x 重叠 + 纵向 gap 合并，但合并后仍必须过圆度/位置判据；
- 不把两个相邻符头合并：x 中心距小于 0.6 * 中位宽度时视为同一候选，否则分开。

### 4.8 输出

`NoteHead` + evidence：

```text
notehead_ok
notehead_off_staff
notehead_not_round
notehead_height_outlier
notehead_hollow_ok
```

首版不做 AI，不做模板。

## 5. 符干检测

**该小节所有符头都检测、去重完成之后**，才进入符干检测。不是每检出一个符头就立刻找符干。

符干只在符头上下搜寻：以和弦组的符头为锚点，向上/向下扫描；不扫描整条五线谱带，不在符头左右其它位置找直线。

**符干没有负形状判定**：不做“不是符干”的形状分类，不写方框/数字/斜线负样本，也不用负形状阈值排除候选。只使用正判据：右侧、垂直、总长度、厚度、方向、与符头挂接。搜索区域限制在五线谱带内，TAB 区域不进入搜索；这是区域约束，不是负形状判定。

### 5.1 搜索窗口

只在这个窗口内上下扫描，不扩到整条谱带：

```text
x 中心约在 chord_group.cx + 0.25 * width .. chord_group.right + 0.35deg
y 向上：从组内最上符头 top 向上搜
y 向下：从组内最下符头 bottom 向下搜
```

“符头偏右的正上方或正下方”是硬约束：stem x 必须在符头右侧带内，不能在符头左侧，也不在符头左右其它位置扫全高直线。

### 5.2 垂直直线判据

用列投影/垂直 run-length，不用全图 Hough：

- 每列找连续暗像素 run；
- 允许 1–2 px 缺口（谱线/抗锯齿），配置 `gap_px`；
- 总长度：和弦组最上符头到最下符头的 stem 垂直跨度 `>= 2.0deg`；
- **只有下界 2.0deg，没有上界**：长符干一直搜索到图/谱带边界，不因“太长”拒绝；
- **不是**每个符头到 stem 端点单独算 2deg。和弦的 stem 是一个整体，防止把跨多个符头、单段较短的和弦 stem 排掉；
- 水平漂移 `|x_center - x_center_at_top| <= 0.20deg`；
- 厚度 `<= 0.45deg`；
- 长宽比 `>= 4`；
- 搜索区域限定在五线谱带内，TAB 区域不进入搜索；不对 TAB 数字做负形状分类。

### 5.3 和弦组与挂接

先按 x 分组，而不是逐个符头独立找 stem：

- 同 system、`|cx_i - cx_j| <= group_x_tol_deg=0.25` 的符头组成和弦组；
- 同一和弦的组成音符不可能有不同时值，所以它们共享一个 stem；
- 只要组内**至少一个**符头检出了 stem，就把这个 stem 挂到组内所有符头；
- 不应要求每个符头都单独检出 stem；
- whole note 不参与 stem 挂载（见 5.4）；
- stem 总长度按组内最上/最下符头的跨度计算。

方向与连接：

- `up`：stem 从组内最上符头向上；
- `down`：stem 从组内最下符头向下；
- 必须与任一符头边界相接，或间隙 <= `attach_gap_deg=0.15`；
- 一个 stem 可以挂多个同 x 的符头（和弦），所以 `notehead_indices` 是数组；
- 一个和弦组若同时有上下两个 stem 候选，取总长度更长/更连续的一个；另一个记 evidence。

### 5.4 whole note 强制无 stem

- whole note（空心 whole）**强制没有 stem**；
- 如果 whole note 附近检出了 stem，不挂接，记 `whole_note_with_stem` evidence；
- whole note 和弦也没有 stem；
- 不因为“没找到 stem”删除符头；`Stem` 缺失只影响后续时值，不影响符头成立。

### 5.5 输出 evidence

```text
stem_ok
stem_too_short
stem_not_vertical
stem_wrong_side
stem_no_attach
stem_ambiguous_direction
```

## 6. 与 rest 的衔接

rest 仍按现有候选/分类流程，但增加两道使用 `StaffSymbols` 的排除：

1. **bbox 重叠否决（当前实现）**：rest 候选与任一 NoteHead/Stem 的 bbox 重叠面积占较小框比例 ≥30% 时不产出，记 `rest_near_note`。
2. **后续可加像素/候选掩码**：把符头/符干像素从 rest 候选 mask 中排除；首版先用 bbox，简单可回退。

保守原则：

- 全/二休止通常远离符头/符干，排除不会伤到它们；
- 若 rest 候选与符头/符干只有极小重叠，不否决；
- 仍保留 TAB 硬闸；
- 仍不处理多小节格（CLI 已跳过）。

验收：

- P 三曲 rest F1 不下降；
- yuai 候选数明显下降；
- 人工看 r16 是否从 `type_signature`/`r4` 中释放出来。

## 7. CLI / review

新增阶段：

```text
--until staff     只到符头/符干，不跑 rest
--until measure   继续跑 rest（默认）
```

review 仍只输出页级阶段合成图：

```text
page_XXX.staff.review.png    # 符头 + 符干
page_XXX.measure.review.png  # 在前者基础上叠加 rest/TAB
```

不生成 `measure_XXX.overlay.png`、`measure_XXX.rests.overlay.png`、contact sheet。

staff review 只画几何标记，不染色、不写数字/标签，全部 1px：

```text
符头     品红 #FF00FF 旋转椭圆（模板角度）
符干     品红 #FF00FF 外框
降号 ♭   绿   #00FF00 外框（只标已检出后被判为 ♭ 的候选）
```

- 不染墨迹、不写 N/O/S 之类标签；
- 实心/空心不区分颜色；
- rest 阶段仍按现有 rest review 规则，不在这里重复标注；
- 不生成分图、contact sheet。

## 8. 配置（TOML，单位 deg）

```toml
[measure.staff.noteheads]
width_min_deg = 0.8
width_max_deg = 1.8
height_min_deg = 0.75
height_max_deg = 1.15
aspect_max = 1.5
circularity_min = 0.80
circularity_min_hollow = 0.65
fill_min = 0.30
fill_max = 0.82
line_tol_deg = 0.20
space_tol_deg = 0.22
height_similarity_min = 0.75
height_similarity_max = 1.25
hollow_ring_fill_min = 0.35
hollow_ring_fill_max = 0.90
dedup_dist_ratio = 0.60
close_px = 1

[measure.staff.stems]
group_x_tol_deg = 0.25
length_min_deg = 2.0          # 只有下界；和弦组总长度，无上界
x_right_min_ratio = 0.20
x_right_max_deg = 0.35
width_max_deg = 0.45
drift_max_deg = 0.20
attach_gap_deg = 0.15
aspect_min = 4.0

[measure.staff.rest_integration]
symbol_pad_deg = 0.10
overlap_reject_ratio = 0.30
```

所有键可由 `configs/measure.toml` 覆盖；未知键忽略，坏类型回退默认。

## 9. 测试

### 9.1 合成页

扩展 synthetic page factory：

- 实心/空心符头，分别落在线上、线间；
- 五线上方/下方延伸位置（line_index=-1 / 5）也能检出；
- 空心 whole note（强制无 stem）；
- 空心 half note（有 stem，ring fill >=0.35）；
- 符干向上/向下，和弦组总长度刚好 2.0deg 和超长；
- 和弦：同 x 多符头，只要一个符头检出 stem，全部挂载；
- 符头+符干+符梁；
- 符头被谱线穿过；
- 两阶段顺序：本小节所有符头先检出，再统一检符干；前一个符头无 stem 不影响后续符头；
- 非符头负样本：方框、数字、休止符、斜线。

### 9.2 单测/API

- 位置：线上/线间通过，偏离 0.3deg 拒绝；
- 圆度：正方形、细长矩形拒绝；
- 空心：有洞通过，实心不误判 hollow；ring fill <0.35 拒绝；
- 高度：离群高度拒绝；
- 符干：只测正判据——右侧、垂直、总长度、厚度、方向、挂接；不写“数字/方框/斜线被拒绝”的负形状测试，TAB 区域只靠搜索窗排除；
- 同 x 和弦：至少一个符头有 stem 时，所有符头都挂载；
- whole note：强制作无 stem；附近 stem 不挂接；
- 一个 stem 挂多个 notehead；
- 无 notehead 时 stem 不输出；
- `StaffSymbols* = nullptr` 时 rest 行为与旧版一致。

### 9.3 真实语料

- P：night_dancer、kletka、old_man_and_sea；
- yuai：dev smoke + 人工核对；
- 先 record-only 指标，不直接升硬门。

## 10. 评估指标

先记录，后 gating：

```text
notehead_precision / recall / f1
notehead_position_ok   # 线上/线间
notehead_hollow_f1
stem_precision / recall / f1
stem_total_length_ok   # 和弦组总长度 >=2.0deg
rest_candidate_count_before / after
rest_glyph_f1 / fabrication（沿用现有）
```

P 有 truth 后先看 notehead/stem 的 per-type 统计；yuai 无 truth，只人工看。

## 11. 风险

1. 谱线擦除会切符头/空心；需要保留内部洞并避免过度闭运算。
2. 符头与符干/符梁粘连，bbox 会变大；不能用 bbox 宽高当唯一边界。
3. 空心符头与“谱线穿过内部”容易混；必须先擦线再判洞。
4. V 视频抗锯齿/压缩会让圆度、洞、细 stem 不稳定。
5. 符干可能被谱线切断；允许小 gap，但不能跨到相邻音符。
6. 和弦/多声部：一个 stem 多符头，一个符头也可能上下都有 stem；不要强制一对一。
7. TAB 数字/小节线/播放头：必须在 staff 带内排除，不能进入 notehead 候选。
8. 首版不做符尾/符梁，可能把符尾当 stem 或噪声；review 先人工确认。

## 12. 里程碑

| 阶段 | 内容 | 验收 |
|---|---|---|
| S0 | 类型/配置/合成页扩展 | 编译；合成符头可被候选生成 |
| S1 | 实心符头 + 线上/线间 | 合成页 100% 可检出，负样本拒绝 |
| S2 | 空心符头 + 高度相似 | 空心/实心区分；高度离群拒绝 |
| S3 | 符干检测 | 上/下、长度、右侧、挂接测试通过 |
| S4 | rest 候选排除 | P 三曲 rest F1 不降；yuai 候选数下降；bbox 30% + `rest_near_note` 已接线 |
| S5 | review + 指标 | staff/measure 页级图；record 指标 |
| S6 | yuai 人工核对 | r16 是否从 r4/type_signature 释放，记录结论 |

## 13. 待定问题

- 空心 half note 的 ring fill 先固定 0.35 下限，真实字体上是否要加启发式调整。
- 符头高度相似按 system 已定；V 拼接页仍按 page/system 分别估。
- rest 排除用 bbox 还是像素 mask；首版建议 bbox + 小 pad，简单可回退。
- 是否把 notehead/stem 结果写进 `MeasureResult`，还是只给 rest/review 用；建议先放 `MeasureResult.symbols`，不污染 TAB 评分。

## 8. 线/间网格用真实五线坐标（2026-11-24 修）

旧实现从 `middle` 按 `deg/2` 等距外推线/间位置（再 +0.05deg 偏移）。视频帧的五线间距
不严格等于 skeleton 报的 deg（V/yuai 实测 13.5px vs deg=14），外推到谱表下方第一条加线
会偏 2–3px；`space_tol_deg=0.22`（≈3px）把低音头全部判成 `notehead_off_staff`：
V/yuai M35/M37 各 5 个 `notehead_off_staff`（box y=97），各丢 5 个头/5 根 stem，
连带丢 2 条梁。

修复：`staff_grid.cpp::build_note_grid`：

- 五线内：线位置直接用 `crop.staff_lines[i]`，间位置用相邻线中点；
- 五线外：用边缘间距外推（上方 `lines[1]-lines[0]`，下方 `lines[4]-lines[3]`）；
- 不再用 `middle + step*deg/2 + 0.05*deg`。

效果（同一输入）：V/yuai M35 heads 4→9、stems 4→9、beams 3→5；M37 同样 4→9；
合计 heads 438→456、stems 431→451、beams 246→255，flags 仍 14。

回归：fixture 9312 断言全过（ND rest 81/21/11/1 exact、hanabi 头数不变）；gallery
逐小节六类 88/88 全等；gallery S02 flag 仍 20 flags/36 hooks；`ctest` 6/6。
