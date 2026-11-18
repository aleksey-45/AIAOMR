# measure 实现规范（measure spec，TAB-only 阶段）

> 状态：Draft v0.2（2026-11-17）。范围调整：**先只做 TAB 读谱**；节奏（时值/Beat/小节自洽）
> 暂停，等待重新设计（见 [measure_plan](../plan/20261117measure_plan.md) §11）。
> 上级设计见 [outline.md §1.5](../architecture/outline.md)；本文是编码依据。

## 0. 范围

- 输入：一个小节的裁片（`skeleton::MeasureCrop`）+ `MeasureContext`；**只读 TAB**。
- 输出：该显示格的 TAB 事实——按 x 从左到右的列，每列是同时发声的音（弦号/品位/连音/闷音）。
- 不做：时值、Beat、小节拍号自洽、跨小节连音、多小节展开（这些属后续 rhythm 重设计/M4）。
- 对所有谱面都要能尝试：P（扫描谱）与 V（视频拼接页）走同一套代码，差异只由 `video_scale`
  和裁片尺度决定；V 不承诺准确率，只保证不崩、有可复核证据。

## 1. 输入契约（层间边界）

`read_measure` **只允许**消费：

| 字段 | 用途 |
|---|---|
| `crop.image` | 小节裁片（已裁掉 header），只读像素 |
| `crop.tab_lines` | 4–6 根 TAB 弦的裁片内 y（升序） |
| `crop.deg` | 谱线间距 px（尺度归一基准之一） |
| `crop.index` | 报告编号 |
| `MeasureContext.strings` / `video_scale` | 弦数（GP5 编号）、V 尺度开关 |

禁止读取 `crop.box/page/system/printed/multi_rest_count/header_clipped`（页面/全局语义归 skeleton
与 M4）；`staff_lines` 本阶段不使用。该契约由 `tests/api/layer_contract_test.cpp`（改页面字段输出
不变）与 `tools/check_layers.py`（静态扫描）强制。

## 2. 数据契约

```cpp
struct TabNote  { int string; int fret; bool tied{false}; bool mute{false}; };  // string 1=最低音弦
struct TabColumn{ float x_ratio; std::vector<TabNote> notes; double confidence{0.0}; };
struct MeasureData { int index; std::vector<TabColumn> columns;
                     std::vector<Evidence> evidence; std::optional<Abstain> abstain;
                     std::vector<Warning> warnings; };
struct MeasureContext { int strings; bool video_scale{false}; };
```

- `columns` 按 `x_ratio` 升序；同列 `notes` 按弦号排序；空 `columns` = 该格没有 TAB 数字
  （休止/多小节休止格），**不是** abstain。
- `x_ratio = 列中心 x / 裁片宽度`，0..1；只在裁片内归一化，不依赖页面坐标。
- `tied`：TAB 的 `(3)` 括号音（不重新弹响）；`mute`：闷音 `x`（当前无样本，恒 false，不猜）。
- `abstain` 只用于"整格 TAB 不可扫"（线位非法/裁片过小/扫描不可用），带原因码。

## 3. 归一化口径（重点）

### 3.1 单位归一（不用绝对像素）

所有几何阈值都以 **TAB 弦距** `tab_spacing` 为单位（`tab_lines` 相邻中位间距 px）：

- 带范围：`tab_lines.front()-0.5·spacing` 到 `tab_lines.back()+0.5·spacing`；
- 块宽/高/面积：`block_*_deg × spacing`；
- 弦号判定：块中心到最近弦线 ≤ `string_center_max_deg × spacing`；
- 滑弦剔除：同弦中位高/宽的比例（无量纲）；
- 多字形合并间隙、列合并间隙：`× spacing`。

`deg`（五线间距）只作尺度参考/配置单位来源，TAB 判据统一用弦距，天然支持 P/V 不同缩放。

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
- **V 括号带**：`video_paren_min_height_deg=0.80`、`video_paren_max_width_deg=0.32`（yuai/stay 的
  括号高约 0.90 弦距；V 数字 "1" 宽约 0.35 仍被排除）。

### 3.3 列归一

- 同列判定：块中心 `|Δx| ≤ columns.chord_gap_deg × spacing`；否则新列。
- 列顺序按中心 x 升序；`x_ratio` 由裁片宽归一（不随页面缩放变化）。

### 3.4 V 视频尺度（video_scale=true）

P/S 用上面的默认口径；V（视频截图）在 `MeasureContext.video_scale=true` 时：

- **字号/括号带**改用 `MeasureThresholds.video_scale`（`configs/measure.toml` 的 `video_*` 键，
  单位仍是 TAB 弦距）：数字宽 ≥0.25、高 ≥0.68；括号高 1.02–1.45、宽 ≤0.30。
  原因：视频里品数 "1"（高 0.88–0.92、宽约 0.35）会落进 P 的括号带被误剥。
- **V 软模板**：分类器在 P 模板之外追加 V 模板（hanabi truth 反推标签 + k-means，每数字 5 变体，
  6bit/像素）；镜像 gate 217/217。模板数据与 P 模板同文件、同 16×24 归一化流程。
- 限制：V 模板的标定集=当前唯一 V truth 单元（hanabi），**无独立 holdout**；新增 V 曲目需重标定。

### 3.5 page/truth 冲突登记

truth 与页面内容不一致时，不改 truth、不猜：在 `expected/measure.json` 写
`truth_conflicts{cells, printed, kind, reason, excluded_from}`；评估在列出的指标中排除这些格，
coverage 仍按全部 expected cells 计算。当前仅 hanabi 6 格（printed 85/89/93/97/101/105：
视频 TAB `6 6 6 1 1 1` vs GP truth `6 6 6 + tie(6)`）。

## 4. 检测流程

1. 校验 `crop.image` 非空/可解码、`crop.deg>0`、`tab_lines` 非空且严格递增且在裁片内；
2. 连通域候选（带内、不抹弦线）→ 尺寸/面积/弦距过滤 → 括号剥离 → 两位数合并 →
   滑弦斜线剔除 → 0–9 分类（双闸）；
3. 按 x 分列（§3.3），每列内按弦号排序；不可读块/越界块只进 evidence（原因码），不猜；
4. 证据：可读块 `kind=tab_digit`、tie 块 `kind=tab_tie`、原因码块 `kind=<reason>`，
   均带 `label`：`<弦字母>:<品>`（4/3/2/1 弦 = G/D/A/E，如 `G:4`、`D:11`），tie 前缀 `tie `，不可读块为 `abstain <reason>`；
5. 整格不可扫 → `abstain{reason}`；否则返回 columns。

原因码（稳定字符串）：`missing_tab_lines`、`tab_band_too_small`、`string_unknown`、
`string_out_of_range`、`glyph_unreadable`、`too_many_glyphs`、`tab_scan_unavailable`。

## 5. 导出与审核

- `measure.json`：`{schema_version, layer, summary{cells,columns,notes,abstained},
  measures[{index, columns[{x_ratio, notes[{string,fret,tied,mute}], confidence}],
  evidence[{kind,box,label,confidence}], abstain, warnings}]}`。
- `measure_XXX.overlay.png`：裁片底图 + 证据框/label + 列中心竖线（不重跑识别）。
- `measures_contact_N.png`：全曲小节 contact（原始裁片无损、按实际宽度逐行排版，多张续写）。
- `annotations.measure.json`：平铺 review 用（bbox/kind/label/color/measure）。
- 同输入两跑：JSON/overlay 逐字节一致。

## 6. 评估（TAB-only 指标）

- `tab_note_f1`：expected=truth 每显示格的**新弹响**（`tie_in=false`）`(cell,string,fret)` 多重集；
  actual=检测的 `tied=false` 块；多重集 P/R/F1（P 门 ≥0.95）。
- `tab_tie_notes`（记录）：actual tied 块 vs truth `tie_in` 数。
- `tab_column_order_ok`（记录）：每格 truth 按 tick 分组 vs actual 按 `x_ratio` 列序列，完全相同的格数。
- `fabrication`（门=0）：actual 非 tied 音不在 expected 新弹响集合内的数量。
- `measure_coverage`（门=1.0）：非 abstain 显示格 / expected cells（空列休止格也算 covered）。
- `abstain_rate`、`crop_ok`、`deterministic`、`fatal_free` 照旧。
- 单元范围：P 三曲 truth 门；**V/hanabi 也按 truth 硬门**（`expected.gated=true`，truth 为用户
  手写原始 GP 的等价 gp5），其中 `expected.truth_conflicts` 登记的 6 格 page/truth 冲突在
  `tab_note_f1/fabrication/tab_column_order_ok` 中排除（coverage 仍算）；
  V/yuai、V/stay_with_me 无 truth → dev-only smoke（跑通/不崩/schema/overlay 可 decode，
  记录 columns 数，不比准确率）。

## 7. 已知限制

1. 节奏（时值/Beat/拍号自洽/跨小节 tie）未做，等重新设计；M4 写出 GP5 前必须补。
2. 闷音 `x` 无 P/V 样本，恒 false（走原因码，不猜）。
3. V 视频尺度：V 阈值/软模板已落地（§3.4），但模板标定集=唯一 V truth 单元（hanabi），
   无独立 V holdout；新增 V 曲目需重标定后再承诺准确率。
4. 连音延续音（TAB 不印数字、只有 staff 弧）本阶段识别不到，TAB 指标按"新弹响"口径比较；
   `tab_tie_notes/tab_column_order_ok` 为记录项（视频多数 tie 不印数字，天然偏低）。
5. 三连音/多声部等不影响 TAB 数字读取，只影响后续节奏层。
