# T01 BLSME 9 原型资产与合成验证集（2026-12-23）

- 状态：**完成**；task-4（T01 / CP1）
- 范围：BLSME 谱号/临时记号 9 个统计原型、C++ 可解码 `.inc`、合成验证集与闭集/LOO 证据；
  **只用 BLSME 合成资产**，无真实裁片/真实页面裁图进入模板或验证集。
- 相关：[多谱表与谱号/调号/临时记号计划](../../plan/20261222_multistaff_clef_acc_plan.md)、
  [BLSME 模板生成](20261222_blsme_template_generation.md)、
  [B1 结果](20261222_blsme_b1_result.md)、
  [BLSME 重构范围](20261222_blsme_template_refactor_scope.md)

## 0. 结论摘要

- 9 个原型：`treble_clef` 2、`bass_clef` 2、`sharp` 1、`flat` 2、`natural` 2（K=2/2/1/2/2）；
  mean 原型，proposal 为每种 kind 的 0 号（共 5 个 proposal；proposal 同时可作 verifier）。
- 闭集最差 NCC：**.9504 / .9407 / .9606 / .9210 / .9538**；LOO 最差 NCC：
  **.8564 / .8243 / .9387 / .7938 / .8545**（与计划 §1.3 的 `.950/.941/.961/.921/.954` 与
  `.86/.82/.94/.79/.86` 一致）。闭集强、LOO 明显偏低：**只证明闭集覆盖，不是未见字体泛化**。
- 产品数据：[`include/aiaomr/common/glyph_templates/clef_acc_template_data.inc`](../../../include/aiaomr/common/glyph_templates/clef_acc_template_data.inc)
  （53 行 / 54,502 B；tight `kSoftNibble`，无边框、无降采样）+
  [`clef_acc_templates.hpp`](../../../include/aiaomr/common/glyph_templates/clef_acc_templates.hpp)
  （82 行 / 3,045 B；kind/proposal 查询 + 小解码助手，复用现有 `common::decode_glyph_template`）。
  无运行时字体/Python 依赖；未改任何 matcher/CLI/阈值/C4 registry。
- 合成验证集：**1,500 主样本 + 90 eighth-rest 硬负样本 = 1,590 样本**，5 字体 × 5 类 × 5 尺度 ×
  12 条件（clean/noise/blur/degrade），另含 45 个 held-out-font LOO 原型 PNG 与 90 个
  `flat` vs `rest8th` 硬负样本；数据在 `build/tmp/font_study/clef_acc_validation/`，精简分布
  留档于 [`docs/research/figures/blsme/clef_acc/validation_digest.json`](../../research/figures/blsme/clef_acc/validation_digest.json)。
  **本文不选任何生产阈值**；T24 负责选型与 C4。
- 未做/未验证：未跑全量 C++ 构建/测试/health（避免与并行任务冲突）；参考评分器是 Python 模型，
  非 T02 C++ 内核；合成样本是**孤立字形 patch**（无谱线叠加、无候选生成/关联/连通域），真实页
  阈值性能**未 measured**。详见 §8。

## 1. 生成与导出链（可复现）

生成器 [`tools/font_templates.py`](../../../tools/font_templates.py) 新增 `--suite clef-acc`；
原 `--suite head-rest`（默认）行为保持，17 个 head/rest 原型不受影响。导出器
[`tools/font_template_export.py`](../../../tools/font_template_export.py) 新增 `--suite clef-acc`，
原 head/rest 导出/`--check` 行为保持。

```powershell
# 1) 生成 9 个原型 + manifest + contact sheet + 合成验证集（约 13 s）
.\.venv\Scripts\python.exe tools\font_templates.py --suite clef-acc

# 2) 导出 .inc 到 build export，并安装到 include/...（默认 --install-inc）
.\.venv\Scripts\python.exe tools\font_template_export.py --suite clef-acc
# 3) 双向校验：build export 与已提交头一致
.\.venv\Scripts\python.exe tools\font_template_export.py --suite clef-acc --check
# 4) 原 head/rest 导出校验（未回归）
.\.venv\Scripts\python.exe tools\font_template_export.py --check
```

- 字体仍只从 `build/tmp/font_study/fonts/`（5 个 OFL OTF）读取，不提交字体二进制。
- 生成输入/输出均为同一个 128×128 canonical 归一化（512px 渲染 → tight bbox → 等比缩进 112px
  → 居中 → mean 原型），与 2026-12-22 的 17 模板生成口径一致。
- 固定 K 的划分规则：对每种 kind 枚举 5 字体的划分，取**最差闭集 NCC 最大**的划分（并列时按
  mean NCC、字典序）；mean 原型取簇内 alpha 均值。LOO 沿用 2026-12-22 manifest 的口径（留一
  字体，其余 4 字体做 medoid-cost 划分的 mean 原型、`k=min(K,4)`），因此 LOO 数值与计划引用
  一致；LOO 在 manifest 中仅作 held-out 压力诊断，不用于选 K/挑模板。
- 复跑确定性：连续两次生成/导出，6 个关键输出（manifest、`.inc`、export manifest、
  `validation_digest/summary/scores`）SHA256 全不变。

## 2. 闭集 / LOO（来自 `clef_acc_templates/manifest.json`）

| kind | glyph | K | 簇（字体） | in-set min | in-set mean | in-set max | LOO min | LOO mean | LOO max | silhouette |
|---|---|---:|---|---:|---:|---:|---:|---:|---:|---:|
| treble_clef | gClef U+E050 | 2 | B,L,M / S,E | **.950411** | .964211 | .973261 | **.856449** | .893077 | .925869 | .287255 |
| bass_clef | fClef U+E062 | 2 | B,S,M / L,E | **.940722** | .946318 | .954590 | **.824273** | .876862 | .909213 | .023705 |
| sharp | accidentalSharp U+E262 | 1 | B,L,S,M,E | **.960631** | .968454 | .978392 | **.938674** | .950516 | .965607 | 0 |
| flat | accidentalFlat U+E260 | 2 | B,L,S / M,E | **.921049** | .947314 | .959720 | **.793837** | .858808 | .929986 | .299250 |
| natural | accidentalNatural U+E261 | 2 | B,M / L,S,E | **.953779** | .967343 | .985212 | **.854502** | .911393 | .953877 | .349782 |

（B=Bravura，L=Leland，S=Sebastian，M=Finale Maestro，E=Finale Engraver。）

- 每字体 in-set/LOO 全部取值、pairwise NCC、medoid 来源、源 bbox@512 及 K=1..3 诊断候选见
  `manifest.json`（schema `aiaomr/blsme-clef-acc-templates@2`；相对 12-22 旧 manifest 只增加
  `in_set_max/loo_mean/loo_max/medoid_source/k_candidates` 等字段，闭集/LOO 数值不变）。
- K=3 诊断（manifest `k_candidates`）：闭集 min 升至 .9637/.9578/.9845/.9491/.9792，但 LOO min
  并非一致改善（treble .8516、bass .8250、sharp .9315、flat .8016、natural .8463）；K 由计划
  固定为 2/2/1/2/2，**不按闭集继续加模板**。
- 读法：in-set 是闭集 BLSME 覆盖；LOO 是"用其余 4 字体建原型、测留出字体"的压力下限。flat/bass
  的 LOO 最低（.7938/.8243），T20/T22 的阈值必须覆盖低分字体，不能以闭集 .95 当门。

## 3. 产品资产接口（C++）

导出结果（`build/tmp/font_study/clef_acc_templates/export/export_manifest.json` 同源）：

| 顺序/kind | id | proposal | tight px | width_deg × height_deg | 目标@17 px | 来源簇 |
|---:|---|---|---|---:|---:|---|
| 0 / 0 treble | treble_clef_0 | 是 | 43×112 | 2.661 × 7.198 | 45×122 | B,L,M |
| 1 / 0 treble | treble_clef_1 | 否 | 43×112 | 2.672 × 7.188 | 45×122 | S,E |
| 2 / 1 bass | bass_clef_0 | 是 | 95×112 | 2.776 × 3.471 | 47×59 | B,S,M |
| 3 / 1 bass | bass_clef_1 | 否 | 97×112 | 2.773 × 3.402 | 47×58 | L,E |
| 4 / 2 sharp | sharp_0 | 是 | 41×112 | 0.984 × 2.772 | 17×47 | B,L,S,M,E |
| 5 / 3 flat | flat_0 | 是 | 41×112 | 0.865 × 2.484 | 15×42 | B,L,S |
| 6 / 3 flat | flat_1 | 否 | 40×112 | 0.887 × 2.516 | 15×43 | M,E |
| 7 / 4 natural | natural_0 | 是 | 28×112 | 0.668 × 2.871 | 11×49 | B,M |
| 8 / 4 natural | natural_1 | 否 | 30×112 | 0.714 × 2.750 | 12×47 | L,S,E |

**数据格式**（`clef_acc_template_data.inc`，命名空间 `aiaomr::common::glyph_templates::blsme`）：

- `ClefAccPrototypeRecord`：`glyph{width,height,label,encoding,hex}` + `id`、`kind_name`、`kind`、
  `proposal`、`sources`（紧凑缩写）、`tight_width/height_px`、`width_deg/height_deg`、
  `image_width/height_px_at_17`。
- `glyph.encoding = kSoftNibble`，每 px 1 hex（0=纸，f=墨），row-major，紧贴 alpha>1/255 的 tight
  bbox；**无 padding、无下采样**（最大 tight 边 ≤112 px）。`label` 即 kind；`sources` 为簇成员缩写。
- 二进制画布：`decoded.alpha >= 0.5`，等价于 nibble ≥ 8（4-bit 量化下 `rint(alpha*15)≥8` ⇔
  `alpha≥0.5`）；与 PNG 的 alpha≥0.5 墨点数一致（见 §4 验证）。
- 物理尺寸：`width_deg/height_deg` = 簇内源 bbox@512 均值 /128（`render_px=512` 时 128 px/deg，
  SMuFL 1 deg=0.25em）。渲染到目标 deg 的像素尺寸为
  `lround(width_deg*deg) × lround(height_deg*deg)`，再按该画布评分。
- `kClefAccPrototypes` 数组顺序即上表 `[0..8]`；`kClefAccKindBegin = {0,2,4,5,7}`，
  `kClefAccKindCount = {2,2,1,2,2}`；`kClefAccPrototypeCount = 9`。
- 解码头 `aiaomr/common/glyph_templates/clef_acc_templates.hpp`：
  - `enum class ClefAccKind { kTrebleClef=0, kBassClef=1, kSharp=2, kFlat=3, kNatural=4 }`；
  - `kClefAccKindNames = {"treble_clef","bass_clef","sharp","flat","natural"}`；
  - `clef_acc_kind_begin/count`、`clef_acc_proposal_index`、`clef_acc_kind_name`、
    `clef_acc_prototypes()`；
  - `decode_clef_acc_prototype(record) -> DecodedClefAccGlyph{width,height,alpha,binary}`；
    `alpha` 为 0..1 soft 画布，`binary` 为 0/1 画布（同宽高）。
  - **只读 helper，无阈值、无匹配算法**；soft 加权 ZNCC / binary F1 由 T02 统一内核提供。
- 没有新增 `.cpp`/独立 `.hpp` 到 `src/`：解码头为 header-only inline（复用已有 common
  `decode_glyph_template`），因此无需 `tools/file_size_tiers.py` 改动，也不触发 CMake 重配/构建。
- **bass 圆点**：`fClef` 原型只含 F 谱号本体（不含两点）；T20 的 bass 候选框/几何仍按计划
  "bass box 包圆点"，模板分数只评价字形本体。
- 无运行时字体/Python 依赖：头文件只含静态十六进制数据与 `std::array`/`vector`。

## 4. C++ 解码验证（独立轻量编译，不触发全量构建）

`build/tmp/t01_compile_check.cpp` 直接 include `clef_acc_templates.hpp`，用 g++ 12.2 编译：

```powershell
& 'D:\Program Files\Dev-Cpp\MinGW 12.2\mingw64\bin\g++.exe' -std=c++20 -Wall -Wextra -Iinclude `
  build/tmp/t01_compile_check.cpp src/common/glyph_template.cpp -o build/tmp/t01_compile_check.exe
.\build\tmp\t01_compile_check.exe
```

结果：compile exit 0、run exit 0；9 个原型全部解码，宽高/hex 长度一致，5 个 proposal，
`kind` 计数 `2/2/1/2/2`，binary 墨点与 PNG alpha≥0.5 统计一致（treble 1359/1354、bass 2788/3032、
sharp 1962、flat 1627/1413、natural 1537/1555）。该检查只读头文件与 `.inc`，不改产品链。
（未用 MSVC 构建；MSVC 全量构建/单测留 T31/集成时执行，见 §8 未验证项。）

静态门禁：`ruff check tools/font_templates.py tools/font_template_export.py` 通过；新头文件经
clang-format 后 `check_format` 不再报我方文件（并行工作树还有其它任务文件的格式/层检查报错，
与本任务无关）；`check_layers` 报错仅 `src/recognition/api.cpp` 的 S 档超限（其它任务），我方
`common` 头/`.inc` 无层间违规；`git diff --check` 我方 tracked 文件通过。

## 5. 合成验证集设计

位置：`build/tmp/font_study/clef_acc_validation/`（9.15 MB；build 目录 gitignore，可复跑）。

- 样本：5 类 × 5 字体 × 5 尺度 × 12 条件 = **1,500 主样本** + 90 硬负样本（`eighth_rest`
  `rest8th` U+E4E6，5 字体 × 3 尺度 × 6 条件）→ **1,590 PNG**、`scores.jsonl` 1,590 行。
- 尺度：`scale ∈ {0.70, 0.82, 1.00, 1.24, 1.50}` 相对 `deg=17`，即目标 staff-space 尺寸
  `deg ∈ {11.9, 13.94, 17.0, 21.08, 25.5}` px；每个字体的目标 patch 尺寸按**该字体自己**的
  512px 源 bbox × deg/128 取整，再缩进 8px 白边画布。保留每字体真实字形比例/大小差异。
- 条件（family / name / 参数）：
  - clean：`clean`；
  - noise：`noise_005`（sigma .05）、`noise_012`（sigma .12）；高斯噪声只加在字形支撑邻域；
  - blur：`blur_08`（Gaussian sigma .8px）、`blur_15`（1.5px）；
  - degrade：`low_contrast`（alpha×0.60）、`erode`（3×3 二值腐蚀 1 次）、`dilate`（3×3 膨胀 1 次）、
    `pixelate_x2`（2× 面积降采样后最近邻放大）、`jpeg_q50`（JPEG q=50）、`rotate_p2` / `rotate_m2`
    （±2° 双线性旋转，白底填充）。
- 观测 bbox：对退化后的 patch 取 `alpha≥0.5` 的紧 bbox，记录 `observed_bbox/width/height` 与
  `target_bbox/width/height`；即评分按产品"候选 bbox 紧贴墨迹、模板重采样到该 bbox"的形态。
- 硬负样本：`rest8th` 的 5 字体 × scales {0.82,1.00,1.24} × 条件 {clean, noise_012, blur_08,
  low_contrast, clip→ jpeg_q50, rotate_m2} = 90，保存于
  `images/hard_negative_eighth_rest/`，仅用于 `flat` vs 八分休止复判证据，**从不参与模板或 LOO
  原型构建**。
- LOO 原型：每个 held-out 字体各有 9 个 mean 原型（用其余 4 字体、k=min(K,4)、medoid-cost 划分，
  与 manifest LOO 同口径）→ 45 个 PNG 存于 `loo_prototypes/<held_font>/`；
  `validation_manifest.json` 的 `loo_banks` 记录每字体的簇成员/prototype 文件。
- 每样本元数据：`id/class/font/scale/deg/family/condition/params/target_*_px/observed_*_px/
  observed_bbox/file`；主样本含 `banks.{closed_set,loo}`（每类 `binary_f1/coverage/precision/
  soft_ncc`、`top1`、`top1_soft`、`margin_f1`、`margin_soft_ncc`）；硬负样本含 `hard_flat`。
- 文件：`validation_manifest.json` 3.77 MB、`validation_summary.json` 0.66 MB、
  `validation_digest.json` 0.21 MB（明细/精简版）、`scores.jsonl` 2.65 MB、`images/` 1590 PNG、
  `loo_prototypes/` 45 PNG。`config`/条件/样本定义全部在 manifest 内，PNG 之外无需字体即可重评。

**参考评分器**（Python，`tools/font_templates.py`；**模型，不是 T02 权威内核**）：

- binary F1：模板画布先取 alpha>1/255 tight（与导出同口径），binary 为其中 alpha≥0.5；观测取
  alpha≥0.5 tight bbox；模板 binary 按最近邻重采样到观测 bbox；模板与观测各做 3×3 膨胀
  （Chebyshev 1px 容差）；`coverage = covered/template_ink`，`precision = explained/observed_ink`，
  `binary_f1 = 2·coverage·precision/(coverage+precision)`（与现有 `score_at` 定义一致）。
- soft NCC：模板 tight alpha 按面积降采样 / 双线性升采样到观测 bbox，去均值/标准差后做 NCC；
  每类取原型 max。每类 `binary_f1` 取"F1 最大原型"的 coverage/precision/score；
  `top1 = argmax binary_f1`（5 类全银行）；`margin_f1 = top1 − second`。
- 该模型用 PNG 8-bit alpha 评分；产品 `.inc` 为 4-bit nibble，**不是逐位等价**。T02 落地 C++ 内核后，
  T24 应用同一批 PNG/定义重评；本文分布只作 evidence 入口与参考量级。

## 6. 参考评分器结果（全为合成样本，非真实页）

### 6.1 全家银行 top1（5 类 argmax F1）

| family | n（主样本） | closed top1 | LOO top1 | closed soft-top1 | LOO soft-top1 |
|---|---:|---:|---:|---:|---:|
| clean | 125 | **1.0000** | **1.0000** | 1.0000 | 1.0000 |
| noise | 250 | **1.0000** | **1.0000** | 1.0000 | 1.0000 |
| blur | 250 | .9200 | .9200 | .9200 | .9200 |
| degrade | 875 | .9520 | .9543 | .9520 | .9531 |
| 全部 | 1,500 | **.9587** | **.9600** | .9587 | .9593 |

- blur 的 20/125 错分全来自 `blur_15`：closed 为 flat→bass_clef 8、natural→sharp 12；LOO 为
  flat→bass_clef 8、natural→sharp 11 + natural→bass_clef 1；`blur_08` 全对。
- degrade 错分集中在 `erode`（40/125）与 `low_contrast`（1/125，sharp→bass_clef）、
  `pixelate_x2`（1/125，natural→sharp）——thin 字形在 3×3 腐蚀/强模糊下不再是原形。

### 6.2 分条件 top1 与各类正样本 binary F1 最小值（closed / LOO 括号内）

| 条件 | family | closed top1 | LOO top1 | closed pos-min：treble/bass/sharp/flat/natural | LOO 对应 min |
|---|---|---:|---:|---|---|
| clean | clean | 1.000 | 1.000 | .957/.938/.976/.961/.995 | .930/.931/.972/.876/.984 |
| noise_005 | noise | 1.000 | 1.000 | .956/.939/.975/.961/.995 | .931/.930/.971/.877/.984 |
| noise_012 | noise | 1.000 | 1.000 | .955/.937/.976/.962/.993 | .930/.930/.972/.878/.983 |
| blur_08 | blur | 1.000 | 1.000 | .957/.939/.977/.953/.994 | .931/.930/.973/.874/.984 |
| blur_15 | blur | .840 | .840 | .902/.916/.823/.477/.607 | .872/.930/.836/.477/.607 |
| low_contrast | degrade | .992 | .992 | .954/.908/.728/.948/.959 | .923/.927/.732/.846/.956 |
| erode | degrade | .680 | .696 | .755/.811/.441/.276/.305 | .741/.794/.435/.236/.252 |
| dilate | degrade | 1.000 | 1.000 | .928/.929/.932/.949/.959 | .912/.916/.939/.937/.923 |
| pixelate_x2 | degrade | .992 | .992 | .948/.935/.871/.960/.719 | .926/.925/.865/.854/.714 |
| jpeg_q50 | degrade | 1.000 | 1.000 | .957/.939/.976/.961/.995 | .931/.930/.971/.876/.984 |
| rotate_p2 | degrade | 1.000 | 1.000 | .895/.911/.962/.948/.976 | .867/.917/.963/.909/.972 |
| rotate_m2 | degrade | 1.000 | 1.000 | .907/.951/.962/.940/.952 | .849/.940/.961/.903/.914 |

读法：`erode` / `blur_15` 是强退化压力（thin 字形尤其 flat/natural/sharp）；clean、noise、blur_08、
dilate、jpeg_q50、rotate、pixelate（对 clef/acc 多数类）保持高 F1；low_contrast .60 对 sharp 偏
严（sharp 笔画细，0.60 后核心 alpha 接近阈值）。这些是**分布观测**，不是要直接采用的门值。

### 6.3 任务相关组证据（T20 clef 只比 treble/bass；T22 acc 只比 sharp/flat/natural）

把"全银行 all-class top1"改成实际任务内竞争（clef 2 类、acc 3 类）与相应负样本后：

| 组 | 子集 | closed top1 | closed pos-min F1 / neg-max F1 / margin-min | LOO top1 | LOO pos-min F1 / neg-max F1 / margin-min |
|---|---|---:|---|---:|---|
| clef | clean | 50/50 | treble .957/.456/.595；bass .938/.404/.541 | 50/50 | treble .930/.432/.586；bass .931/.409/.563 |
| clef | mild† | 400/400 | treble .895/.537/.486；bass .911/.456/.428 | 400/400 | treble .849/.528/.480；bass .916/.461/.441 |
| clef | moderate‡ | 500/500 | treble .895/.537/.486；bass .908/.456/.430 | 500/500 | treble .849/.528/.480；bass .916/.461/.441 |
| clef | stress§ | 100/100 | treble .755/.536/.464；bass .811/.379/.302 | 100/100 | treble .741/.518/.461；bass .794/.385/.342 |
| acc | clean | 75/75 | sharp .976/.895/.112；flat .961/.747/.300；natural .995/.888/.105 | 75/75 | sharp .972/.895/.112；flat .876/.756/.290；natural .984/.888/.105 |
| acc | mild† | 600/600 | sharp .932/.939/.109；flat .940/.764/.215；natural .952/.891/.061 | 600/600 | sharp .939/.938/.103；flat .874/.764/.209；natural .914/.894/.031 |
| acc | moderate‡ | 749/750 | sharp .728/.939/.053；flat .940/.764/.215；natural .719/.891/−.049 | 749/750 | sharp .732/.938/.042；flat .846/.769/.209；natural .714/.894/−.054 |
| acc | stress§ | 94/150 | sharp .441/1.000/−.124；flat .276/.784/−.237；natural .305/1.000/−.218 | 95/150 | sharp .435/1.000/−.174；flat .236/.804/−.283；natural .252/1.000/−.286 |

† mild = 8 条件 {clean, noise_005, noise_012, blur_08, dilate, jpeg_q50, rotate_p2, rotate_m2}；
‡ moderate = mild + {low_contrast, pixelate_x2}；§ stress = {blur_15, erode}。
每格 `pos-min / neg-max / margin-min` 是该组正样本的 F1 最小值、该组错类负样本 F1 最大值、
正样本 `F1(top) − F1(second)` 最小值。

- **clef**：treble vs bass 的错类 F1 始终 ≤ .54（全条件），正样本 mild 最低 .895（closed）/.849
  （LOO），stress 仍 ≥ .741/.755；clef 的二元区分空间很大，窄门主要受低分 held-out 字体与
  stress 下 coverage 影响（stress coverage 最低 treble .603/bass .717 LOO）。
- **acc**：sharp vs natural 在小尺度（scale .70）与轻微旋转/模糊下互相接近——mild 下 sharp 对
  natural 的负样本 F1 最高 .939，而 own-class 正样本仍更高（top1 仍 600/600），但 margin 最小
  降至 closed .061 / LOO .031（natural）；stress 下 acc 组 top1 崩到 .627/.633，负样本 F1 可到
  1.0（腐蚀后的 thin 字形与另一类模板同形）。**margin 门不能按闭集干净数据定得太小，也不能在
  erode/blur15 这种极端退化上要求与 clean 相同的门**；T22/T24 应把 mild/moderate 作为门校准
  主体，把 stress 记为已知低质量退化范围。
- 交叉类型负样本（如 sharp 膨胀后分数 vs treble 银行 .867）不在 clef 实际候选中（几何/尺寸会先
  拒掉），因此报告分开"全银行"与"任务相关组"；T20/T22 的 threshold evidence 应采用后者口径。

### 6.4 hard negative：eighth_rest vs flat

硬负样本用 `flat` 银行（2 原型 max F1）评分；与同条件真实 flat 正样本比较：

| 条件 | closed flat 正样本 min | closed 硬负 F1 median/max | LOO flat 正样本 min | LOO 硬负 F1 median/max |
|---|---:|---:|---:|---:|
| clean | .961 | .455/.525 | .876 | .454/.516 |
| noise_012 | .962 | .460/.514 | .878 | .457/.505 |
| blur_08 | .953 | .470/.515 | .874 | .455/.515 |
| low_contrast | .948 | .461/.501 | .846 | .450/.507 |
| jpeg_q50 | .961 | .455/.523 | .876 | .458/.514 |
| rotate_m2 | .940 | .451/.508 | .903 | .449/.496 |

聚合（90 个硬负样本）：closed 硬负 F1 **.368–.525**（median .456），同条件 150 个 flat 正样本
**.940–1.000**（median .994）；LOO 硬负 **.377–.516**（median .454），flat 正样本 **.846–1.000**
（median .993）。flat 银行 F1 对 eighth rest 硬负的空隙约 **.415（closed）/ .330（LOO）**；
T22 可据此与现有 rest 模板复判门一起定阈值，但仍需在真实 `accidental_scan` 候选上做回归（T22）。

## 7. 给 T20 / T21 / T22 / T24 / T02 的消费方式

- **T20（谱号）**：`#include "aiaomr/common/glyph_templates/clef_acc_templates.hpp"`；用
  `ClefAccKind::kTrebleClef` / `kBassClef`，每类 2 原型：proposal = begin+0，verify 取同类
  2 原型 max（proposal 也参与）。模板渲染尺寸 = `lround(width_deg*deg) ×
  lround(height_deg*deg)`，原始 tight 画布 112px 内；几何/候选 band 由 T20 独立实现，bass 圆点
  仍按既有几何；阈值由 T24 基于合成集选择，不能直接搬旧几何门。LOO 提醒 treble/bass 有
  .856/.824 的 held-out 下限。
- **T21（调号）**：复用同一 `kSharp/kFlat/kNatural` 银行做小号 key glyph 分类（box 归一化/缩小
  后同一解码数据）；T21 自己负责 key 尺寸带/候选/换调/unknown；本资产不含 key-specific 原型。
- **T22（临时记号）**：使用 `kSharp`（1）、`kFlat`（2）、`kNatural`（2）；proposal→verify 全
  原型取 max；binary F1（coverage/precision/score）与 top-vs-second margin；flat-vs-eighth-rest
  证据见 §6.4。旧的 3 个真实裁片模板/分支由 T22 删除（`src/measure/staff/marks/**` 本任务未动）；
  T01 的 `.inc` 不含任何旧裁片。
- **T24（C4/px）**：以 `build/tmp/font_study/clef_acc_templates/manifest.json`、
  `build/tmp/font_study/clef_acc_validation/validation_summary.json`（及留档 digest）作 measured
  合成证据入口；拿到 T02 C++ 内核后应对同一批 PNG 重评分并记录 sample id/条件/银行；阈值范围
  建议明确写清 mild/moderate/stress 的条件集合与字体（LOO），不把真实页错误率称为 measured；
  不新增 px。本文**未新增/修改任何阈值常量或 C4 registry 条目**。
- **T02（内核）**：可直接使用 `clef_acc_prototypes()` + `decode_clef_acc_prototype()`；`alpha` 供
  soft/加权 ZNCC，`binary` 供 1px 容差 F1；record 带物理 deg 尺寸与 proposal/kind 元数据。
  可在验证 PNG 上复现/校正本报告参考分布。

## 8. 排除/保留/未验证项

**排除的真实裁片**：本任务模板源仅 5 个 BLSME OTF 渲染（`gClef/fClef/accidentalSharp/Flat/
Natural`）；验证集源仅同类 BLSME 渲染 + `rest8th`（仅硬负样本）；未读取 `build/tmp/font_study/
clef_acc_analysis` 的真实字形图、`archive/`、`assessment/V/`、任何页面 crop。旧
`src/measure/staff/marks/accidental_template_data.inc`（真实裁片）**未删除、未引用**，按计划留给 T22。

**未验证项（必须写进限制）**：

1. 合成集是孤立 glyph patch：无五线谱线叠加/谱线擦除 mask，无候选生成（连通域/尺寸/aspect/
   proposal 几何）、无符头关联、无 ♭ vs 八分休止的实际 rest 模板复判；这些是 T20/T22/T02 的
   真实行为，需真实页回归。
2. 参考评分器是 Python 模型，非 T02 C++ 内核；alpha 用 PNG 8-bit，而 `.inc` 为 4-bit nibble。
   两者在二值掩码上等价（nibble≥8 ⇔ alpha≥0.5），soft 值有量化差；分布只作入口/量级。
3. clean/noise/blur_08 等是"固定 0.5 二值阈值"下的合成退化；真实页的低 DPI/模糊/自适应阈值
   预处理后分布未知。`erode`/`blur_15` 是压力极端，不应单独作为门校准依据。
4. 真实页阈值性能 **未 measured**；C3/真实页只作后续回归/失败分析（T20/T22/T31），不能写成本文
   证据。BLSME 闭集 5 字体之外未做 open-set 泛化；LOO 只作下限诊断。
5. 未跑全量 C++ build/ctest/health（存在并行任务改动；避免并发构建）；只在 `build/tmp` 做独立
   g++ 解码编译；静态检查见 §4。全量验收走 T31。
6. 验证集仅固定 K 的闭集原型与 LOO 原型；没有候选级 hard-negative 分数池（除 eighth-rest 90
   样本与跨类负样本外）；T24 如要完整 TP/FP/margin 证据需扩展或复用 T22 候选级采集。

## 9. 变更清单 / 行数 / 复现入口

新增 tracked 文件：

- `include/aiaomr/common/glyph_templates/clef_acc_template_data.inc`（53 行 / 54,502 B）
- `include/aiaomr/common/glyph_templates/clef_acc_templates.hpp`（82 行 / 3,045 B）
- `docs/research/figures/blsme/clef_acc/{manifest.json, blsme_clef_acc_contact_sheet.png,
  prototypes/*.png ×9, validation_digest.json, README.md}`
- `docs/archive/reports/20261223_t01_blsme_assets.md`（本文）

修改：

- `tools/font_templates.py`：+`--suite clef-acc`（固定 K 闭集划分、LOO、contact sheet、合成验证集、
  参考评分器、digest）；原 head/rest 行为不变。
- `tools/font_template_export.py`：+`--suite clef-acc`（record 构建、`.inc` 渲染、export manifest、
  `--install-inc`/`--check`）；原 head/rest 行为不变。
- `docs/research/figures/blsme/README.md`：加 T01 clef_acc 小节。
- 删旧：移除未跟踪的旧版 `docs/research/figures/blsme/blsme_clef_acc_contact_sheet.png`（旧 ad-hoc
  不可复跑输出，由 `clef_acc/` 下新 contact sheet 取代）；`build/tmp/font_study/clef_acc_templates`
  旧原型/manifest 由生成器原地重写（数值一致，schema 升至 @2 增补字段）。

生产净行数（`src+include`，非测试）：**+135 行**（`.inc` 53 行数据 + `.hpp` 82 行 header-only
helper；无新增 `.cpp`、无 matcher/CLI/threshold 改动）。测试文件 0 行新增；开发工具 `tools/`
净增（见 `git diff --stat`）。阈值/C4/px：**0 新增、0 修改**；无 `calibration_registry` 变更。

运行产物（build，不提交）：

- `build/tmp/font_study/clef_acc_templates/{manifest.json, blsme_clef_acc_contact_sheet.png,
  prototypes/*.png, export/{clef_acc_template_data.inc, export_manifest.json}}`
- `build/tmp/font_study/clef_acc_validation/{images/**, loo_prototypes/**, scores.jsonl,
  validation_manifest.json, validation_summary.json, validation_digest.json}`
- `build/tmp/t01_compile_check.cpp` / `.exe`（独立解码检查）

复现/核验命令：

```powershell
.\.venv\Scripts\python.exe tools\font_templates.py --suite clef-acc
.\.venv\Scripts\python.exe tools\font_template_export.py --suite clef-acc
.\.venv\Scripts\python.exe tools\font_template_export.py --suite clef-acc --check
.\.venv\Scripts\python.exe tools\font_template_export.py --check
.\.venv\Scripts\ruff.exe check tools\font_templates.py tools\font_template_export.py
```

（C++ 解码编译命令见 §4。若重新留档：将 `clef_acc_templates/{manifest.json,
blsme_clef_acc_contact_sheet.png,
prototypes}` 与 `clef_acc_validation/validation_digest.json` 复制到 `docs/research/figures/blsme/clef_acc/`。）
