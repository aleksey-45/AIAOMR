# 横梁检测计划（当前实现）

> 旧版“每根 stem 固定 x、逐行水平 run”已废弃；本文件描述现在代码里的算法。

## 1. 输入与目标

输入：staff 裁片二值墨迹、`deg`、全部 `Stem`。

输出：

- `StaffSymbols.beams`：每层梁的四角 `BeamMark`；
- 每根 `Stem.beam_layers`：该 stem 自由端向符头方向的梁层数，0..3，未知为 -1。

硬约束：

- 不擦像素，不整行/整列排除；
- 梁必须是近似平行四边形；
- 共享层与单 stem 局部层都要处理；
- 同组梁厚度必须接近；
- 贴裁片边缘只丢该层。

## 2. 主流程

### 2.1 相邻同向 stem 配对

按 x 排序 stem；相邻两根同向且间距不超过 `max_pair_gap_deg` 才配对。

```text
A = 左 stem 自由端（up ? y_top : y_bottom）
B = 右 stem 自由端
a = (B.y - A.y) / (B.x - A.x)
```

A→B 是梁外沿的初始斜线，允许后续按第一层中心线微调。

### 2.2 沿斜线推进 x，逐 x 沿 y 扫描

x 从 `A.x` 到 `B.x`；每个 x：

```text
y_start = round(A.y + a * (x - A.x))
direction = 朝符头（up ? +1 : -1）
```

从 `y_start` 沿 **y 方向**取连续墨段：

- 太薄（谱线/抗锯齿）的段跳过；
- 太厚（stem/梁汇合）的段不当作层；
- 连续墨段之间的 gap 不超过 `max_stack_gap_deg` 才认为还是同一组梁。

第 1/2/3 段分别是层 1/2/3。

### 2.3 按 x 覆盖生成层

每个层收集 `(x, top, bottom)`：

- x 之间 gap 不超过 `max_column_gap_deg` 才归为同一层；
- 每层拟合上下沿，要求斜率差 ≤ `slope_tol`；
- 厚度按 `cos(slope)` 归一；绝对厚度 `0.25–0.65 deg`，与 stem 宽度比 `1.5–5.0`；
- 厚度 CV ≤ `thickness_cv_max`；
- 长度至少 `min_layer_width_deg`。

每层独立成 `Band`，所以：

- 共享层覆盖两根 stem；
- 单 stem 的 x+1/x+2 层只覆盖局部 x，仍然保留。

### 2.4 合并与分配

- 相邻 pair 产生的同层 `Band` 若 x 重叠，或 gap 很小且中心线接近，则合并；
- `Band` 记录来源 pair 的两根 stem；
- 来源 stem 只要 x 落在 band 的 x 范围内（含 `attach_tol`）就分配；
- 非来源 stem 额外要求自由端到中心线距离 ≤ `attach_band_deg`；
- 按自由端到中心线距离排序得到层号；
- 第一层宽度要求 `min_width_deg`；后续层允许 `min_layer_width_deg`；
- 同 stem 各层厚度与中位数差超过 `thickness_layer_tolerance` 的不计层；
- 超过 `max_layers` 记 -1。

### 2.5 平行四边形面积放行

对每层四角：

```text
左上 (x0, y_top(x0))
右上 (x1, y_top(x1))
右下 (x1, y_bottom(x1))
左下 (x0, y_bottom(x0))
```

用 `fillConvexPoly` 生成 mask：

```text
coverage = mask 内墨迹像素 / mask 像素
```

要求：

- `coverage >= min_ink_coverage`；
- 逐列墨迹覆盖率 ≥ `min_column_coverage` 的列占比 ≥ `min_column_fraction`。

不通过就丢该层。分母用光栅 mask 面积，不用外接矩形，避免斜梁两侧白三角稀释。

## 3. 参数

全部在 `StaffSymbolOptions::Beams`；当前默认：

| 参数 | 默认 | 用途 |
|---|---:|---|
| `scan_max_deg` | 2.2 | 沿 y 搜索深度 |
| `lead_in_deg` | 0.2 | 外沿到第一层允许的偏移 |
| `min_width_deg` | 0.8 | 第一层最小 x 宽 |
| `min_layer_width_deg` | 0.15 | 局部层最小 x 宽 |
| `slope_tol` | 0.25 | 上下沿斜率差 |
| `thickness_min_deg` | 0.25 | 归一厚度下限 |
| `thickness_max_deg` | 0.65 | 归一厚度上限 |
| `thickness_min_ratio` | 1.5 | 厚度/stem 宽下限 |
| `thickness_max_ratio` | 5.0 | 厚度/stem 宽上限 |
| `thickness_cv_max` | 0.50 | 层内厚度 CV |
| `thickness_layer_tolerance` | 0.20 | 同 stem 各层厚度差 |
| `max_stack_gap_deg` | 0.6 | 层间 gap |
| `max_layers` | 3 | 最大层数 |
| `attach_tol_deg` | 0.15 | x 范围容差 |
| `attach_band_deg` | 0.50 | 非来源 stem 自由端到中心线 |
| `max_pair_gap_deg` | 15.0 | 可配对 stem 最大间距 |
| `max_column_gap_deg` | 0.25 | 同层列 gap |
| `min_ink_coverage` | 0.80 | 平行四边形墨迹覆盖率 |
| `min_column_coverage` | 0.70 | 单列覆盖率 |
| `min_column_fraction` | 0.70 | 合格列占比 |

## 4. 明确的失败/边界

- 裁片左右缘：只丢贴边层；
- 第一层太窄 → 该 stem `-1`，不把后续层当 layer 1；
- 来源 stem 的局部层不要求与邻居同宽，但仍要过平行四边形覆盖；
- 不同 pair 的梁不跨大 gap 合并；
- 不猜：无法形成平行四边形或覆盖不足的层直接丢弃。

## 5. 验证

- 独立 truth 规范见 [docs/spec/beam_truth_spec.md](../../spec/beam_truth_spec.md)：`assessment/<class>/<instrument>/<unit>/expected/beams.json` 从 measure 时值派生，不读检测结果；
- 当前基线：ND 351 stem `exact=1.000`、Hanabi `exact=0.986`（4 个 `2->1` 待抽检）；
- `staff fixture` 真图：`beams > 0`，至少一根 stem 两层，所有 beam 的 stems 非空；
- ND m6：高 stem `beam_layers=2`，共享主梁 + 单 stem 第二层；
- `staff.json` 两跑一致；
- `check_layers.py`、`check_spec_counts.py` 通过；
- 真实页 review：亮紫 70% 填充四边形只落在梁上，落在 stem/谱线/白区的候选被覆盖率门拒绝。

## 6. V 视频帧薄符干（2026-11-24 修）

视频帧/压缩会把符干量化到 **1px**，而梁厚是按 deg 量的。`scan_pair` 把
`stem_width_px` 传进 `build_band` 做比例闸：

```text
thickness_min_ratio * stem_width <= 梁厚 <= thickness_max_ratio * stem_width
```

1px 符干时允许梁厚只有 `1.5–5px`，实际梁厚 `6–8px`，整条梁被拒。实测
`V/yuai` 126 个“梁样 stem 对”只检出 40 个（32%）；被拒的梁墨迹又被
`flag_scan` 当成符尾（118 个 flag 里 80 个是宽≥14、高≤12 的梁块）。
`stay_with_me`/hanabi 符干 2–4px，不受影响。

修复：`scan_pair` 里有效符干宽取 `max(2.0, 实际 stem 宽)`。video/压缩帧不再
用亚像素符干当比例基准；deg 绝对厚度门（0.25–0.65 deg）和覆盖率门不变。

实测（同一输入）：

| unit | beams | flags | beam-like flags | 梁样对覆盖 |
|---|---:|---:|---:|---|
| yuai 修前 | 98 | 118 | 80 | 40/126 |
| yuai 修后 | 246 | 14 | 3 | 121/126 |
| stay_with_me | 358 | 142 | 3 | 325/354（不变） |
| hanabi | 108 | 37 | – | 108/108（不变） |

gallery S02 flag 验收不变（20 flags / 36 hooks）；`ctest` 6/6。
