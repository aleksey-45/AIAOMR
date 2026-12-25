# BLSME 统计模板生成报告（2026-12-22）

- 日期：2026-12-22
- 范围：BLSME 统计原型生成、模板预算与初步验证
- 读者：AIAOMR 维护者、后续模板接入实现者

范围：**BLSME** = Bravura（含 GPBravura/GP8）、Leland、Sebastian、Finale Maestro、Finale Engraver。  
PGM（Petaluma、GoldenAge、MuseJazz）、Gonville、Sibelius Opus 不在范围内。  
字体文件与渲染只在 `build/tmp/font_study/`（`build/` 已 gitignore），不提交、不分发；仓库只保留文字记录。

生成器：[`tools/font_templates.py`](../../../tools/font_templates.py)
产物：`build/tmp/font_study/templates/{manifest.json, blsme_templates_contact_sheet.png, *.png}`

**留档/材料副本**（可随 docs 提交，不含字体二进制）：[`docs/research/figures/blsme/`](../../research/figures/blsme/README.md)，含 contact sheet、manifest、17 个 mean 原型 PNG。`build/tmp` 下的版本是可复现原始输出；`assessment/review/` 仅用于临时人工审图，且被 gitignore，不作为长期留档。

## 目标

把“符头/休止模板”从手工椭圆环与 GP8 frozen bitmap，改为 **BLSME 的统计原型**：

- 每类 2–3 个模板；
- 模板由 5 个字体的真实 glyph 估计，不是合成椭圆；
- 同时保留“哪些字体能共用模板”的统计证据。

## 方法

1. **字形**：从 5 个 OFL OTF 渲染 7 类 SMuFL glyph（`noteheadBlack`、`noteheadHalf`、`noteheadWhole`、`restQuarter`、`rest8th`、`rest16th`、`rest32nd`）；whole/half rest 是结构几何，不做模板。
2. **归一化**：512px 渲染 → 裁 ink bbox → 等比缩进 128×128 画布（内框 112px）→ 居中 → z-score。保留宽高比/倾角，不做旋转归一；归一化后的统计量只描述形状，不替代 later 产品侧的尺度。
3. **统计量**：字形间距离 `d = 1 - NCC`；对 5 个字体枚举 K=1..3 的划分，选 within-cluster medoid cost 最小的划分（k-medoids，5 个点可穷举）。
4. **原型**：最终用簇内 **mean glyph**（像素均值，统计原型）；同时报告 medoid（真实字形）作对照。均值原型会比 medoid 略糊，但所有类的最差覆盖均更高。
5. **K 选择**：BLSME 是闭集；按“每类 2–3 个”的范围，选最小的 K∈{2,3}，使 **in-set worst-case NCC ≥ 0.95**；若 K=3 仍不到 0.95，保留 K=3 并明确标记。silhouette 与 LOO 只作诊断，不用于挑 K。
6. **LOO**：留一字体（用其余 4 个字体建模板，测留出字体）作为“未见字体”压力；它不是闭集 BLSME 的验收指标。

## 结果

| 类别 | K | in-set min NCC | in-set mean NCC | LOO min | silhouette | 簇（字体） |
|---|---:|---:|---:|---:|---:|---|
| solid | 2 | .980 | .990 | .929 | .619 | BLSM / E |
| half | 2 | .961 | .979 | .875 | .527 | BLSM / E |
| whole | 2 | .967 | .978 | .783 | .702 | BSME / L |
| quarter_rest | 2 | .952 | .956 | .824 | .415 | BLM / SE |
| eighth_rest | 3 | .959 | .973 | .832 | .413 | BS / L / ME |
| 16th_rest | 3 | .945 | .972 | .748 | .243 | B / LME / S |
| 32nd_rest | 3 | .946 | .974 | .793 | .378 | BLE / S / M |

缩写：B=Bravura，L=Leland，S=Sebastian，M=Finale Maestro，E=Finale Engraver。

**共 17 个模板**（solid 2 + half 2 + whole 2 + quarter 2 + eighth 3 + 16th 3 + 32nd 3）。

- 若产品继续用“eighth + hooks”派生 16/32，则 16/32 的 6 个模板可以不用，模板数降为 **11**（solid 2 + half 2 + whole 2 + qrest 2 + eighth 3）；但独立 16/32 模板显示它们各自需要 3 个簇。
- solid 用 1 个模板也过 0.95（min .951），但按“每类 2–3 个”的约定保留 2 个，把 Engraver 单独成簇（min .980）；half/whole/qrest 需要 2 个；eighth/16th/32nd 需要 3 个。
- **不是**“一套规则一个模板通吃所有类”：solid/ring/rest 形状拓扑不同；共享的是归一化/匹配/复核规则。
- LOO 明显低于 in-set（whole .783、16th .748）：这说明 **BLSME 是闭集覆盖证据，不是未见字体泛化证据**；不能写成 open-set font generalization。
- 16th/32nd 的 silhouette 偏低（.243/.378），且 K=3 中出现了单字体簇；它们是最需要候选级/退化验证的两类，不能只凭 in-set .945/.946 宣称稳定。

## 这轮已完成 / 未做

**已完成**

- 清理 BLSME 范围外资产（PGM、Opus、legacy Maestro 样张、GPBravura 临时字体、旧 BLSG 图/metrics、一次性脚本）。
- 生成 16 个统计模板 + manifest + contact sheet。
- 统一 BLSME 口径；M/E 为 OFL SMuFL 字体。

**未做（下一步）**

- 未改产品 C++：`head_templates.cpp` 仍是合成椭圆；`rest_template_data.inc` 仍是 GP8 frozen bitmap。
- 未做候选级评测、hard negatives、C1–C4 acquisition；因此目前不能替换 `kHollowNccMin` 或声称准确率提升。
- 模板的绝对尺度（deg/px）与归一化/重采样方式还需接到产品匹配器时再定；不能把 128×128 原图直接当产品模板。
- 均值原型边缘较糊；接入前要比较 mean vs medoid、二值化/权重和 FP 率。

## 复现

```powershell
.\.venv\Scripts\python.exe tools\font_templates.py
```

默认从 `build/tmp/font_study/fonts/` 读取 5 个 OTF，写 `build/tmp/font_study/templates/`。字体不进入仓库；留档副本手动复制到 `docs/research/figures/blsme/`。
