# Hollow 测量与 0.55 阈值审计

日期：2026-12-22  
代码版本：`6357acc`（临时诊断探针，已 revert；见 `build/tmp/hollow_diag/instrumentation.patch` 与 `summary.json`）  
范围：4 个完整 staff truth 单元（`staff_gallery`、`night_dancer`、`kletka`、`hanabi`，49 hollow）+ `tenshi` stress（9）+ 无 truth 的 V/old 单元（仅作侧证）。

## 怎么测的

在 `verify_candidate` 加临时只读日志（不改变判定），记录所有进入复核的空心候选（`raw_ncc ≥ 0.40` 的模板候选；本层粗筛 floor 0.45/0.50 已在前面）及其 `HeadObservation`。再把最终 `staff.json` 的 hollow 与日志匹配，得到 **最终接受的 TP**；日志中 `accepted=0` 的 hollow 候选作为 **被拒候选**。  
`raw_ncc` 是环模板在 `TM_CCOEFF_NORMED` 下的原始 NCC（0.55 门用的就是它）；`coverage` 是填洞后覆盖率；`hole_ratio` 是洞面积 / 模板椭圆面积。

> 注意：`kWholeRingRatio = 0.55`（画全音符环模板的内/外半轴比，`head_templates.cpp:248`）和 `kHollowNccMin = 0.55`（家族 NCC 下限，`internal.hpp:31`）是两回事；本文只审计后者，并顺带看环模板。

## 测量结果

### 1. 干净 truth：两种 hollow

| 量 | 二分 `hollow_small`（n=45） | 全音符 `hollow_large`（n=4） |
|---|---:|---:|
| `raw_ncc` min | 0.580 | **0.571** |
| p25 | 0.642 | 0.601 |
| median | **0.709** | **0.617** |
| p75 | 0.725 | 0.634 |
| max | 0.758 | 0.653 |
| `coverage` min / med | 0.801 / 0.860 | 0.887 / 0.905 |
| `hole_ratio` min–max | 0.333–0.525 | 0.324–0.390 |
| 由 `hole_ratio` 粗估的 `sqrt` | 0.577–0.725（med 0.644） | 0.569–0.625（med 0.601） |
| `hole_circ` min–max | 0.566–0.730 | 0.708–0.870 |
| 实测 aspect min–max | 1.09–1.23 | 1.67–1.97 |
| `raw < 0.55` | 0 / 45 | 0 / 4 |
| `raw < 0.60` | 2 / 45 | 1 / 4 |
| `raw < 0.65` | 13 / 45 | 3 / 4 |
| `raw < 0.70` | 19 / 45 | **4 / 4** |
| 走 `extended`（几何 fallback） | 0 | 0 |

**全部 49 个 clean TP**：`raw_ncc` 0.571–0.758，p25 0.638，median 0.703，p75 0.724。  
分单元看，`staff_gallery`（GP8 导出）明显偏低：small 21 个 0.580–0.727；large 3 个 0.571–0.653。`night_dancer` small 0.708–0.736；`hanabi` small 0.703–0.758；`kletka` 0.697。

### 2. 被拒 hollow 候选（clean truth 上）

| 单元 | n | `raw_ncc` | coverage | 备注 |
|---|---:|---|---|---|
| `staff_gallery` | 5 | **0.501–0.543** | 0.863–0.971 | 全为 `hollow_small`；走 `head.check.whole_note_geometry` 被拒；hole_ratio 0.361–0.454、ring_white 0.610–0.738 |
| `tenshi` | 2 | 0.523–0.539 | 0.420 | coverage 直接拒（明显不是 head） |

即 clean truth 中：**被拒候选最大 raw = 0.543；TP 最小 raw = 0.571**。0.55 落在这 0.028 的间隙里。

### 3. 阈值扫描（只做 raw 门，不含其他门）

| raw 门 | TP retained | TP lost | 被拒候选 raw-pass |
|---:|---:|---:|---:|
| 0.50 | 49/49 | 0 | 7/7 |
| 0.52 | 49/49 | 0 | 4/7 |
| 0.54 | 49/49 | 0 | 1/7 |
| **0.55** | **49/49** | **0** | **0/7** |
| 0.57 | 49/49 | 0 | 0/7 |
| 0.58 | 47/49 | 2 | 0/7 |
| 0.60 | 46/49 | 3 | 0/7 |
| 0.65 | 33/49 | **16** | 0/7 |
| 0.70 | 26/49 | **23（含全部 whole）** | 0/7 |

`staff_gallery` 的 5 个高 coverage 负例（0.863–0.971）满足 coverage/hole/shape/ring 的其余已记录条件；现在它们靠 raw<0.55 进入 `whole_required` 路径而被拒。**若把 raw 门降到 0.54 以下，它们会 raw-pass，绕过 whole 限制，可能变成假阳。**

### 4. 无 truth 单元（侧证，不能当准确率）

| 单元 | n（最终 hollow） | small raw 范围 | large raw 范围 | 备注 |
|---|---:|---|---|---|
| `da_shi_sui_xiong_kou` | 46 | 0.552–0.687（med 0.631） | **0.526, 0.532** | 2 个 whole 都低于 0.55，均靠 `extended` 几何 fallback 接受 |
| `stay_with_me` | 19 | 0.550–0.781 | 0.637–0.673 | 最低 small 正好 0.550 |
| `yuai` | 4 | 0.774–0.775 | 0.555–0.556 | whole 接近门 |
| `old_man_and_sea`（非 truth 覆盖区） | 4 | 0.643–0.693 | 0.551 | — |
| `tenshi`（stress，有 truth） | 9 | 0.687–0.733 | 0.700–0.725 | 无 `<0.55` |

## 为什么需要 0.55 这么低的门？

1. **环模板 raw NCC 本来就不高、且 whole 特别低。**  
   真实 hollow 全部 49 个的 raw 是 0.571–0.758（med 0.703），whole 只有 0.571–0.653（med 0.617）。  
   - 若按直觉把门抬到 0.65：丢 16/49（33%）；  
   - 抬到 0.70：丢 23/49（47%），且 **4/4 全音符全丢**。  
   所以 0.55 不是“随便低”，而是接近当前环模板/特征下真实 TP 的下沿。

2. **0.55 实际落在 clean truth 的可分间隙里，而不是一个宽松到没用的门。**  
   clean truth 中被拒候选最大 0.543，TP 最小 0.571；0.55 只比 TP 下沿低 0.021。  
   5 个 `staff_gallery` 高 coverage 负例（0.863–0.971）正是靠 raw<0.55 被挡；降到 0.54 以下就会放进 raw-pass。0.55 是一个 **紧的家族下界**，不是“低到没意义”的阈值。

3. **它不是最终判定阈值。**  
   0.55 只是 family floor；通过后还要 coverage ≥0.80、hole_ratio 区间、hole shape、ring white。只是在这 5 个 clean 负例上，其他门都太宽，**实际只有 raw 门在挡**；这也暴露了覆盖/几何门对“空心样圆洞”负例的区分力不足。

4. **whole 依赖两层低门槛：0.55 + 0.40 geometry fallback。**  
   `HollowLarge` 在 raw 0.52–0.54 时不是直接过 0.55，而是走 `kHollowGeometryCheckNccMin=0.40` 的 whole-note geometry fallback（`da_shi` 两个 whole raw 0.526/0.532，extended=2）。`yuai`/`old_man` whole 也在 0.55 附近。  
   这说明 **whole 的低 raw 是系统性的，不是偶然**；删 fallback 或抬 0.55 会直接伤 whole recall。

5. **但当前证据/注释有误，0.55 仍不应当作“已校准”结论。**  
   - `internal.hpp` 注释说“真空心环 NCC p25≈0.73、med≈0.76”；本次 clean 全量实测是 **p25≈0.638、med≈0.703**（staff_gallery GP8 明显拉低；whole 更低）。注释/实测不一致，需更新。  
   - `tools/calibration_registry.json` 中 `kHollowNccMin` 是 `constexpr`、`owner=unassigned`、`selection_method=unrecorded`；没有 measured 分布依据。  
   - `kHalfRingRatio=0.58` / `kWholeRingRatio=0.55` 是模板参数；由 `sqrt(hole_ratio)` 粗估真实洞/椭圆比约 0.644（half）/0.601（whole），看起来模板环偏厚（但这只是面积比粗估，不能直接当内外半轴比；需另行验证）。

## 结论与建议

- **0.55 不是一个“奇怪地极低”的随意数**：在 clean truth 上它几乎正好卡在负例上沿（0.543）与 TP 下沿（0.571）之间；降低会放进高 coverage 假阳，抬高会丢 TP，尤其 whole 与 `staff_gallery`。
- **但它很脆**：余量只有 0.02–0.03；样本只有 49 个 hollow（4 whole）；`raw` 在 GP8/whole/V 上显著偏低；`da_shi` whole 0.526/0.532 要靠 fallback；`stay` small 0.550 已贴边。获取链（低清/模糊/压缩）下 raw 一旦下降，**HollowSmall 没有 whole geometry fallback，可能直接漏检**。
- **短期不要简单抬到 0.65/0.70**；也不要在没补假阳保护时降到 0.54 以下。
- **应做的 M-1 改进（按优先级）**：
  1. 在 dev/获取链上复测这条曲线（特别是 C1 low-res、C3 blur 对 raw 的影响）；不要用 truth 调门。
  2. 把 `kHollowNccMin` 的 measured 分布、owner、selection_method、TP/FP 计数正式写进 calibration registry；修正 `internal.hpp` 过时的 p25/med 注释。
  3. 对 **half** 也考虑几何 fallback（当前只有 HollowLarge 有），但必须加 hole/aspect/coverage 约束，避免放大上面 5 个高 coverage 负例；或让 learned verifier 处理 raw 0.50–0.58 的灰区。
  4. 若改善模板：试多环厚模板（或 `inner_ratio` 0.55–0.65 扫描）、真实/数据驱动环模板、参数化 whole 模板；目标是提高 whole/half 的 raw 下沿，而不是继续调决策表。
  5. 这组数据本身可以作为论文的 **motivating evidence**：手调 hollow 阈值卡在窄间隙、whole 与 half 分布不同、GP8 与 V 分数不同，说明“一个 raw NCC 门”不足以稳定解决 hollow；learning/geometry 的 allocation 值得研究。

## 局限

- 只有 4 个完整 clean truth 单元（49 hollow，其中 4 whole）；tenshi stress 9 个；`da_shi`/`stay`/`yuai` 无 truth，只能作侧证。
- 只统计进入复核的候选（hollow raw ≥0.40）；更低的 coarse 候选未进入日志。
- `accepted` 是 verifier 层，不是最终 staff 列表；本文用最终 `staff.json` 匹配；重复模板命中（98 accepted candidates → 49 final）未单独展开。
- 未做获取链扰动后的 hollow 测量；这正是下一步要补的。
- 临时探针已 revert；日志/摘要/探针 diff 在 `build/tmp/hollow_diag/`（不提交），不影响当前产品代码。

## 附加：模板/匹配重写的 pilot（看能不能把 raw 提上去）

已把 49 个 clean TP + 5 个 `staff_gallery` 硬负例从 `measure_*.crop.png` 裁出，确认 Python 重建的 ring-template raw NCC 与日志逐值一致（误差 <0.001，除 1 个模板尺寸差 1px 的边缘样本）。接触表：`build/tmp/hollow_diag/patches_half.jpg`、`patches_whole.jpg`、`patches_rejected.jpg`。

### 1. 只改 ring inner ratio / 多加几个 ring 模板：收益很小

在同一批 patch 上重算 ring template（half/whole 分开扫 inner_ratio）：

| 组 | 当前 ratio | 附近扫描结果 |
|---|---|---|
| half（n=45） | 0.58 | 0.58 仍是最好：TP min/med 0.580/0.709；0.60 → 0.580/0.693；0.56 → 0.549/0.656；0.62 → 0.545/0.682 |
| whole（n=4） | 0.55 | 0.48–0.50 略好：min 0.591（vs 0.571）、med 0.626（vs 0.617）；但只有 4 个 sample |

多 ring 模板取 max：half 的 TP min/med 基本不变（raw 0.58/0.709），whole 只把 min 从 0.571 提到 0.591；5 个 hard negative 的最大响应仍在 0.54 左右。  
**结论：继续拧 `inner_ratio` 或堆 ring 模板，不能从根本上解决 raw 低的问题。**

### 2. naive 椭圆内 mask 匹配：更差，别用

只在椭圆内部计算 masked NCC（试图忽略外接符干/梁）：

- half：TP min 0.524 / med 0.661，反而比原 raw（0.580/0.709）低；hover 负例 max 0.607；
- whole：TP min 0.380 / med 0.491，明显更差。

原因：hole 白区、环厚、外圈/外接墨迹对“是不是空心环”都有信息；粗暴裁掉外围/只看内区会丢掉这些证据。若要“抗附着”，需要**先分离/掩码 staff line、stem、beam**，不是简单椭圆 mask。

### 3. 真正有希望：用真实 hollow 字形模板（不是合成 ring）

把 patch 归一化到 canonical（half 40×34，whole 60×31；只做尺寸归一，不做旋转），按 **leave-one-unit-out** 用其余单元的真实 hollow 做模板：

- `mean`：训练单元 patch 的平均模板；
- `exemplar / kNN`：取训练单元所有真实 patch 的最大 NCC。

在相同 canonical patch 上，对照“当前 synthetic ring 重采样到同尺寸”：

| 组 / 留出单元 | 当前 ring（TP min / med） | mean 模板（TP min / med） | exemplar（TP min / med） |
|---|---:|---:|---:|
| half / hanabi (19) | 0.730 / 0.752 | 0.693 / 0.803 | **0.766 / 0.897** |
| half / night (4) | 0.709 / 0.749 | 0.869 / 0.953 | **0.930 / 0.945** |
| half / staff_gallery (21) | 0.616 / 0.678 | 0.645 / 0.805 | **0.765 / 0.882** |
| half / kletka (1) | 0.716 / 0.716 | 0.937 / 0.937 | **0.940 / 0.940** |
| whole / staff_gallery (3) | 0.571 / 0.641 | 0.684 / 0.773 | **0.684 / 0.773** |
| whole / night (1) | 0.612 / 0.612 | 0.769 / 0.769 | **0.790 / 0.790** |

（注意：canonical resize 后对照组的 raw 与原始 raw 不同；只在同表内比较。）

5 个 `staff_gallery` 硬负例，用不含 `staff_gallery` 的模板打分：

- 当前 ring：0.501–0.558；
- mean：0.531–0.638；
- exemplar：**0.519–0.622**。

即 exemplar 把 half 的最小 TP 从 0.616 提到 **0.765**，而 hard-negative 仍 ≤0.622；TP 下沿与负例上沿之间的 gap 从约 0.058 扩到约 **0.143**。whole 也明显提高（min 0.571→0.684）。

另外，用 clean 4 单元的真实模板测试 V/no-truth 单元（仅侧证，无 truth）：`tenshi` half exemplar 0.884–0.912（ring 0.713–0.742），whole .821–.889（ring .727–.747）；`stay`/`yuai`/`old_man` 多数也明显高于 ring；`da_shi` 有 1 个 outlier（原因是 patch/几何不匹配），但多数 half 在 .8+。

### 4. 这对“是否重写”的含义

- 低 raw 的主因不是 0.55 选错，而是**合成 ring 模板与真实空心字形差异大**：真实 glyph 有不同环厚、stem/flag 附着、staff line 穿过、GP8/视频渲染差异；whole 更明显。
- **只改 ring 参数**不值得；**改用真实字形模板/多原型匹配**值得做，且效果量级远大于调 0.55。
- 推荐先做 **可落地的 B1 方案**：收集训练单元的 hollow 真实模板（half/whole 分开；保留多原型或 exemplar），按 deg/角度归一（canonical 或按当前 geometry bucket），在候选复核中取 max NCC；保留 coverage/hole geometry 门；在新 raw 分布上重新校准门限，而不是继续使用 0.55。
- 重写范围建议控制在 **hollow 候选复核/模板层**，不先重写整个 staff 头检测：候选生成仍可保留；先验证原型数、归一化方式、延迟、跨单元/获取链稳定性。
- **复杂/暂不做**：简单椭圆 mask、单纯 ring ratio 扫描、直接上 CNN——对比收益不大；learned verifier 可作为后续，但先把真模板 baseline 做好。
- 实现前必须做的验证：LOO 模板集（不能使用 test 单元）、全候选池 + acquisition 条件重跑、FP/召回、模板库大小/延迟；whole 只有 4 个 clean truth，模板要多源/合成补充或保留 geometry fallback。
