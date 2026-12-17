# 符尾白色区域计数计划（v0.3）

> 日期：2026-11-24。状态：实施中。
> v0.1 的“每列 run 数”已被实测否定；v0.2 的“任意方向白区”也修正为：
> **只有右开口白区或完全封闭白区才算**。左/上/下开口的一律是背景或异常，不算 bay。

## 0. 结论先行

```text
单尾：0 个 bay
双尾 c：1 个右开口 bay
三尾 ε：2 个右开口 bay

hook_count = bay_count + 1
```

候选白区只允许两类：

1. **完全封闭**（内部 hole，不接触 ROI 边界）；
2. **右开口**（接触 ROI 右边界，但不接触左/上/下边界，且被 flag 墨迹围住）。

以下都不算：

- 左/上/下开口；
- 外部背景；
- 被 rest 或相邻符号带进来的大面积白区。

## 1. 视觉结论

gallery S02 的真实字形：

```text
单尾：1 根笔画
双尾：c 形，两段，形成一个开口白区
三尾：ε 形，三段，形成两个白区
```

多钩不是从 stem 分叉出去的独立枝条，而是沿 stem 叠着的叶瓣。骨架会把这些叶瓣边缘拆成大量假
spur；竖截面 run 数也会被单钩自身曲率骗到。白色区域数更接近“有几个钩间空腔”。

## 2. 目标

- 单尾 -> hook_count=1；
- 双尾 -> hook_count=2；
- 三尾 -> hook_count=3；
- 不依赖 skeleton、endpoint、尖端；
- 不要求先分离 rest；通过窗口/连通块过滤避开；
- ND 133/133 不能回退；
- gallery S02 20 flags / 36 hooks。

## 3. 算法

### 3.1 输入与 ROI

- `cleaned`：已去纯谱线像素的 binary；
- `stem`；
- `deg`；
- 以 stem 自由端为根，取右向窄带；
- 取与根连通的 flag 墨迹块，得到局部 `ink` 与 bbox。

### 3.2 可穿越的细线

白区计数前必须处理两类线：

1. ordinary staff lines；
2. 高音区的额外 ledger lines。

它们都会把一个大白区切成两块，导致 bay 数虚高。

做法：

- 在局部 bbox 内检测 **细长水平线像素**：
  - 水平长度占 bbox 宽度的比例高；
  - 竖向厚度 ≤ 2–3px；
- 这些像素在“白区连通性”里标记为 **可穿越**；
- 它们仍然是 flag 的墨迹屏障的一部分，但白区可以跨过它们连起来；
- 不能直接整行删除，否则会把真实笔画切断。

### 3.3 白区标签

在局部 bbox 内：

```text
barrier = flag ink（不含可穿越细线）
white   = !barrier
```

对 `white` 做连通域标记，得到候选白区。

### 3.4 排除外部背景

不能把所有白色区域都算 bay。对每个白区计算：

- area；
- 与 flag 墨迹的接触周长；
- 是否接触 bbox 左/上/下/右边界；
- 是否就是外部大背景。

候选条件：

```text
enclosed:
  touches_left == false
  touches_top == false
  touches_right == false
  touches_bottom == false

right_open:
  touches_right == true
  touches_left == false
  touches_top == false
  touches_bottom == false
  contact_with_flag >= min_contact_ratio
  area in [min_bay_area, max_bay_area]
```

其它情况一律不算 bay。

#### 3.4.1 bay 厚度与坝体厚度比例

bay 不能太薄（只是抗锯齿缝、谱线残缝），也不能太厚（外部背景、rest 空腔）。
要求：

```text
thickness_ratio = bay_thickness / barrier_thickness
0.5 <= thickness_ratio <= 1.5
```

定义：

- `bay_thickness`：白区在 ROI 内、排除右边界泄漏后的最大内切圆直径；
- `barrier_thickness`：与该白区相邻的符尾墨迹（坝体）的平均笔画宽度；
- 坝体宽度用距离变换/法向截面得到，不用 bbox；
- 若白区接触 ROI 边界，距离变换时把边界当墙，防止外部背景把厚度撑大。

不满足 0.5–1.5 的白区直接丢弃；丢弃后 bay 数异常则回退单钩。

### 3.5 bay 数 = 有效白区数

```text
bay_count = enclosed_count + right_open_count
hook_count = clamp(1 + bay_count, 1, 3)
```

不数：

- 左/上/下开口；
- 接触左/上/下边界的白区；
- 面积过大的外部背景；
- 接触 flag 周长太少的白区。

如果 bbox 太小、外部背景占满、或 bay_count >2，回退单钩。

### 3.6 与 rest 的关系

不强制先分离 rest。优先：

1. x 窗口限制在 stem 右侧；
2. flag 连通块只取 root 附近；
3. 若 rest 与 flag 粘连导致 bay 数异常（>2），回退单钩并记 warning。

后续如果粘连严重，再加窄颈切割；当前不把 rest 分离作为前置条件。

### 3.7 像素分组与 review

得到 hook_count 后：

- 取各个 bay 的 y 中心；
- 以 bay 中心为分界，把 ink 分成 hook_count 组；
- root 归 hook1；
- 每钩独立 `FlagMark`；
- review 颜色：

```text
hook1 #F48FB1
hook2 #E91E63
hook3 #AB47BC
```

70% alpha，只染该钩 ink。

## 4. API 变化

`Stem.flag_hooks`：1..3。

`FlagMark`：

- `hook_index`；
- `hook_count`；
- `ink`；
- `centerline`；
- `box`。

删除 skeleton/endpoint 拆分路径。

## 5. 测试

- gallery S02：
  - bar5 4×1
  - bar6 4×2
  - bar7 4×3
  - bar8 4×1
  - bar9 4×2
  - 20 flags / 36 hooks
- ND：133/133，exact_hooks=1.0；
- Hanabi：precision 不降，recall 不低于当前 0.743；
- 单钩不能被误判为 2/3；
- 无 skeleton/endpoint 依赖。

## 6. 风险

| 风险 | 处理 |
|---|---|
| staff/ledger line 把白区切两块 | 细线像素可穿越，不删笔画 |
| 单钩自身形成凹白区 | 接触比例/面积/数量上限；异常回退1 |
| rest 黏连增加白区 | 窗口 + bay<=2 + warning |
| 外部背景被当 bay | 面积/接触比例/边界过滤 |
| 白区数量 >2 | 回退单钩，不硬拆 |
| 像素分组颜色串 | bay 中心分界，root 归 hook1 |

## 7. 实施步骤

1. 删除/停用 xscan run 分类；
2. 新增 `flag_white_bays.cpp`：
   - 细线可穿越 mask；
   - 白区连通域；
   - 候选 bay 过滤；
   - 返回 bay 中心；
3. `detect_flags` 用 `hook_count = 1 + bays`；
4. 按 bay 中心分 ink；
5. 跑 gallery S02 / ND / Hanabi；
6. review 视觉确认；
7. ctest/pytest/check_layers。

## 8. 首轮结果（已接入）

实现：

- `flag_scan.cpp` 内 `count_flag_bays()`：
  - 局部 mask；
  - staff/ledger 细线像素可穿越；
  - 白区连通域；
  - 只接受 enclosed 或 right-open；
  - 面积/接触比例过滤；
  - bay/barrier 厚度比 0.5–1.5；
- `hook_count = 1 + bay_count`（上限 3）；
- `split_ink_by_bands()` 按 y 分组；
- review 按 hook_index 使用三种粉色偏移，70% 染色；
- skeleton/endpoint 路径已删除。

gallery S02：

```text
bar5 [1,1,1,1]
bar6 [2,2,2,2]
bar7 [3,3,3]
bar8 [1,1,1,1]
bar9 [2,2,2,2]
合计 20 flags / 36 hooks
```

ND：

```text
flags 133 / 133
exact_hooks 1.000
precision 1.000
recall 1.000
```

Hanabi：

```text
flags 24 / 35
exact_hooks 0.963
precision 1.000
recall 0.686
```

验证：

```text
ctest 6/6
pytest 122 passed, 5 skipped
check_layers exit 0
```


