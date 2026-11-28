# 符尾检测计划（历史设计，已废弃）

> 本文是早期 centerline 方案，仅作历史记录。
> 当前实现见 [20261124flag_bay_plan.md](20261124flag_bay_plan.md)（连通块白区计数）。

## 1. 目标与非目标

### 1.1 目标

1. 对每根无梁 stem 得到 `flag_hooks`：`-1` 未定、`0` 无符尾、`1..3` 钩。
2. 每条符尾独立成 `FlagMark`：中心线、钩序号、外接框、shared root。
3. 符尾方向按谱面事实：
   - up-stem：自由端在顶部，符尾向右、**向下**（朝符头）；
   - down-stem：自由端在底部，符尾向右、**向上**（朝符头）；
   - 不旋转、不做 180° 镜像，down 不翻到左下。
4. 从自由端向符头方向、逐 1px 列生长；每列过平滑曲线判据。
5. 只在 stem 上找；不扫整条谱带。
6. 不擦像素，不预设行/列为空白；谱线/符干/符头都保留。

### 1.2 非目标

- 不做横梁、附点、时值、Beat、对齐、GP5。
- 不改 rest、TAB、层结构、AI。
- 不用真值图替代 assessment 真实扫图，不把合成图放进 assessment 门。

## 2. 输入与硬约束

- 输入：`crop.staff_image`、`crop.staff_lines`、`crop.deg`、`StaffSymbols.stems`、`beam_layers`。
- 只处理 `beam_layers==0`；`-1` 不做符尾。
- 不修改图像；所有阈值以 `deg` 为单位，1px 只是采样步长。
- 图像测试只用 assessment 原图/CLI 产物；GP 渲染图见 §6.1，只作合成参考源。

## 3. 算法

### 3.1 自由端

- up 取 stem 最上方墨迹行；down 取最下方。
- 贴裁片边 → `flag_hooks=-1`。
- 方向定义：`t` = 自由端 → 符头；`u` = 向右。up 的 `t` 向下，down 的 `t` 向上。

### 3.2 种子

在自由端 `t∈[0,0.8deg]`、`u=1–3px` 找侧向墨迹 run：

- 与 stem 自由端相连（≤0.15 deg）；
- 厚度 0.12–0.40 deg；
- 多个候选按离自由端近、厚度接近排序；
- 先长主路径，再按 3.4 分叉。

### 3.3 逐列生长

沿 `u` 每次 1px：

1. 最近 3–5 列中心拟合二次曲线，预测 `t̂`；
2. 本列候选 = `t` 方向墨迹 run；
3. 四道闸：
   - 残差 `|t-t̂| ≤ max(1.5px, 0.10deg)`；
   - 曲率 `|t-2t₋₁+t₋₂| / (Δu²(1+t'²)^{3/2}) ≤ 6/deg`；
   - 厚度变化 ≤30%，基准取路径中位数；
   - 与上一列 run 重叠 ≥30%，或 gap ≤1px。
4. 长度：<0.6 deg 不记；>4.0 deg 停，不硬补。
5. 谱线交叉：不删行；单列厚度异常不否决整条路径。

### 3.4 分叉

- 一列一个 run 分成两个：已有路径保留一个，另一个连续 ≥2 列、长度 ≥0.3 deg 时出生新路径。
- 分离后不共用 run；根部允许共享，记 `shared_root_deg`。
- 两条路径共享 >0.5 deg 仍不分开 → `flag_hooks=-1`。
- 每条路径独立验收、独立 `FlagMark`；一条失败不废其他。

### 3.5 全局柔顺验收

| 指标 | 初值 |
|---|---:|
| 总转角 Θ | 0.5–2.5 rad |
| 曲率均匀度 Q | ≤2.5 |
| 最小曲率半径/笔画宽 ρ | ≥2.0 |
| 弧长/弦长 L/c | 1.02–1.30 |
| 弓高/弦长 h/c | 0.03–0.20 |
| 二次拟合残差/c | ≤0.02 |

### 3.6 失败

- 长度/曲率/拟合不过：该条不记；
- 两钩分不开、自由端贴边、stem 缺自由端、`beam_layers=-1`：不猜；
- 不写原因码表，`-1` 即未定，细节进 dump 短备注。

## 4. 数据与 API

```cpp
struct FlagMark {
    int stem_index{-1};
    int hook_index{1};
    std::vector<PointF> centerline;  // 裁片坐标，自由端→符头
    common::Rect box;                 // 符尾墨迹框，不含 stem
    float shared_root_deg{0.0f};
};
// StaffSymbols: std::vector<FlagMark> flags;
// Stem: int flag_hooks{-1};
```

- dump：`staff_<idx>.json` 增 `flags[]`、`stem.flag_hooks`。
- review：亮粉色 `#F48FB1` 中心线粗带 70% 填充；每条符尾整体填色，不写标签。
- 配置：`configs/measure.toml` 的 `[measure.staff.flags]`，默认值与代码一致，config parity 测试。

## 5. 配置初值

| 键 | 初值 | 单位 |
|---|---:|---|
| `seed_t_max_deg` | 0.8 | deg |
| `min_len_deg` | 0.6 | deg |
| `max_len_deg` | 4.0 | deg |
| `residual_max_deg` | 0.10 | deg |
| `curvature_max` | 6.0 | 1/deg |
| `thickness_min_deg` | 0.12 | deg |
| `thickness_max_deg` | 0.40 | deg |
| `thickness_change` | 0.30 | 无量纲 |
| `overlap_min` | 0.30 | 无量纲 |
| `gap_max_px` | 1 | px |
| `max_shared_deg` | 0.5 | deg |
| `theta_min/max` | 0.5/2.5 | rad |
| `q_max` | 2.5 | 无量纲 |
| `rho_min` | 2.0 | 无量纲 |

实测（ND m2 raw staff，deg=17）：up x836/y61 与 down x590/y145 两根都只有 1 钩；
按局部切线归一后笔画厚度约 **4.4–5.0px = 0.26–0.29deg**；中心线弧长约 **1.9–2.3deg**；
flag-only 外接框约 **1.0 × 1.6–2.1deg**；up 中心线 dy/dx 为正（右下），down 为负（右上）。
因此厚度带 0.12–0.40 有余量，`max_len` 4.0 足够；seed 的 `u` 要允许 1–3px（根不一定紧贴 1px）。
2/3 钩仍无真实样本。

## 6. 真值与测试

### 6.1 真值来源

1. **真实 assessment 图**：主准确率门。
2. **GP 派生语义 truth**：`expected/beams.json` + 新增 `expected/flags.json`；
   不读检测器，只读谱面时值/梁组。
3. **GP 渲染图**：允许作为**合成参考源**，但必须：
   - 由独立渲染器（alphaTab/MuseScore）生成，不能由本仓库检测代码生成；
   - 标 `synthetic`，只放 `build/tmp/` 或 `tests/fixtures/synthetic/`；
   - 只用于形状/方向/2–3 钩视觉参考，或解析/几何 fixture；
   - **不能作为现有图像检测器的准确率门**。已实测：alphaTab/Bravura 渲染图的符头 NCC 最高约 0.48，
     低于代码实心模板阈值 0.68；真实 assessment 约 0.93。字体族不同，合成图不能替代真实扫描。
   - 几何 truth 可从 alphaTab `BoundsLookup`/SVG 导出；建议 `tools/gp_render/` 生成
     `page.png/page.svg/bounds.json`，manifest 带 `synthetic`、生成器版本、源 gp5 hash。

### 6.2 true flag 派生

`BeamNote` 增加 `duration_layers`：

```text
expected_beam_layers = beamed ? duration_layers : 0
expected_flag_hooks  = beamed ? 0 : duration_layers
```

`expected/flags.json` schema 与 `beams.json` 对齐：cell index、stem 顺序、duration_ticks、
beamed、expected_flag_hooks。只评估：

- `expected_flag_hooks>0` 的 stem 的钩数；
- `expected_beamed=true` 但检测器 `beam_layers=0` 的 stem 记 beam miss，不记符尾；
- `beam_layers=-1` 不参与符尾准确率。

### 6.3 测试表

| # | 测试 | 数据 | 验收 |
|---|---|---|---|
| F-T1 | heads/stems 回归 | 全部单元 | 当前基线 ND 352/351、hanabi 303/301；不因符尾计数变化 |
| F-T2 | rests/TAB 回归 | 全部单元 | rests、measure.json/TAB 指标不变 |
| F-T3 | 1 钩 | ND/hanabi 真实图 | 对 `expected_flag_hooks=1` 的 stem，`flag_hooks=1` 的 exact/recall 达到冻结门 |
| F-T4 | up/down | ND/hanabi | 两种 stem 都向右；up 右下、down 右上；抽真实样本人工复核 |
| F-T5 | 2/3 钩 | GP 渲染参考 + 真实样本（若有） | 只记录；当前 corpus 无真实 2/3 钩样本，不设门 |
| F-T6 | 边界/未定 | 全部单元 | `-1` 可解释，不大面积出现 |
| F-T7 | 确定性 | 全部单元 | 两跑 `staff_<idx>.json` 逐字节一致 |

指标：`flag_hook_exact`（1 钩）、`flag_1_recall`、`flag_unknown_rate`、`count_mismatch`；
2/3 钩只记录。kletka smoke；ND/hanabi 进 1 钩准确率门。

人工复核：只看 CLI 生成的 staff review；抽 10 个 1 钩、10 个 up、10 个 down、10 个 `-1`；
2/3 钩若用 GP 渲染图，必须并排标 `synthetic`，不能混入真实评估。

## 7. 验收与回归

- heads/stems/rests/TAB 计数不变；两跑一致。
- 1 钩准确率达到 ND/hanabi 冻结门；2/3 钩只记录。
- `flags_ms` 记录成本。
- 回退：`flags` 清空、`flag_hooks=-1`，不影响现有 staff 结果。

## 8. 里程碑

| 阶段 | 内容 | 验收 |
|---|---|---|
| F1 | `FlagMark`、`flag_hooks`、dump、config 段 | 编译；现有输出计数不变 |
| F2 | 种子 + 单路径生长 + 四闸 | 真实页 1 钩可复核 |
| F3 | 分叉 + 全局柔顺 + review | 真实页 up/down、`-1` 可复核；2/3 渲染参考 |
| F4 | ND/hanabi 1 钩准确率冻结 | 记录 actual 后设门 |

## 9. 待确认

1. 末端回勾是否允许 `du∈{+1,0,-1}`，还是只按列停？
2. 两钩共享根上限 0.5 deg 是否合适？
3. 低 deg V 是否合并相邻两列再算中心？
4. GP 渲染 synthetic 参考是否只放在 `build/tmp/`，不进入 tracked fixture？
