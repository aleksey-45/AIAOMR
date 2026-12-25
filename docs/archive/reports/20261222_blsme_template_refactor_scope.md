# BLSME 模板接入：重构范围分析报告（2026-12-22）

- 日期：2026-12-22
- 范围：head/rest 模板、几何、决策、校准与性能的重构边界
- 读者：AIAOMR 维护者、论文 B1 实施者

结论先说：**把当前合成椭圆/GP8 frozen bitmap 全换成 BLSME 统计原型，不是“替换 17 张图”的局部改动，而是一个中等偏大的重构。**
但可以分成“先验证、后替换”的层次，不需要一次大爆炸。

## 1. 为什么不是局部替换

### Head：模板与椭圆几何强耦合

当前 `HeadTemplate` 不只是 bitmap，还带 `width_deg/height_deg/angle_deg`，这些值是**椭圆轴/倾角**，不是真实字形的 bbox/质心。下游多处直接拿它画椭圆：

- `candidate.cpp`：`locate_measured_center`、`solid_interior_ink_ratio`、`outer_ring_white_ratio`；
- `hollow.cpp`：`ellipse_area`、`enclosed_whites_in_ellipse`、`hole_ratio`、外圈；
- `verify.cpp`：`outer_ring_white_ratio`、`solid_interior_ink_ratio`；
- `scan.cpp` / `head_scan.hpp`：`cached_ellipse_mask`、`EllipseMaskKey`、`HeadScanScratch`、`Hit` 的模板宽高/template index；
- `head_templates.cpp`：`templates_for_deg` 每次按 deg 生成合成椭圆/环；`compact` 是 16→8 的模板去重开关。

真实 mean 原型不是椭圆：Leland whole 更圆、Engraver half 更宽、mean 边缘模糊、hole 不是几何椭圆。**只替换 image 而继续用椭圆公式测 hole/ring/interior，会把“几何门”测错。**

### Rest：模板 API 还被 marks 共用

- `rest_template_data.inc` 是 2 个 frozen bitmap（char rows）；
- `rest_template.cpp` 假设 quarter/eighth 各一个模板，16/32 由 `find_multi_rests` 的 eighth + extra hooks 派生；
- `rest_template_match.cpp` 的 `RestResponse/scan_line` 与 `rescan_template` 是共享内核；
- `src/measure/internal/rest_glyph.hpp` 的 `eighth_rest_glyph()` 还被 `marks/accidental_scan.cpp` 使用（排除类似 ♭ 的休止字形）；
- `rest_decision.hpp` 的 merge/overlap/order 与 16/32 hook gate 也要一起动。

多原型会改变 `RestGlyphTemplate` 的“单一模板”契约；16/32 是否继续派生，会影响是否需要新 API、hook trace、merge 规则和 `accidental_scan`。

### 阈值、校准和证据

真实原型的 raw NCC 分布与合成环不同（旧 `kHollowNccMin=.55` 不再适用），`kHollowGeometryCheckNccMin`、hole/ring/shape 门、rest coverage/precision/score 门都要重新标定。`tools/calibration_registry.json` 有源码行引用与 measured 证据；改文件后要重新 build/strict-evidence；head/rest 单测、goldens、staff dump、B0/B1 对照也会受影响。

## 2. 两档方案

### A0. 推荐：初筛单模板/类 + 复核 2–3 原型

初筛只需要**每类一个**低成本模板（solid / half / whole 各 1；quarter / eighth 各 1；16/32 仍由 eighth + hooks 派生），用宽松门保证召回；2–3 个 BLSME 原型只在候选 patch 的复核层使用。

- head 初筛 16 → 3 个模板；rest 初筛仍是 quarter 1 + eighth 1 + hook；
- 不把 16/32 的 3+3 原型放进整线扫描；
- 初筛单模板的作用是 proposal，不是最终接受；阈值要低，单模板分数不能直接当 0.55 那种接受门；
- 单模板可能漏掉 Leland whole / Engraver half 等 outlier；先测候选召回，若某类掉召回，只给该类加第 2 个 proposal 模板，而不是全类铺 3 个；
- 如果初筛仍保留参数化椭圆/单候选框，椭圆几何门可以暂时不动；只把原型分数加进复核，重构范围明显小于全量替换。

### A. 窄接入（建议先做）

保留现有 proposal/初筛与几何门；**只在候选复核层加 prototype score**：

- head：`HeadObservation` 增加 `prototype_score`（或同类字段）；decision table 逐步加门；不先改 `templates_for_deg` 和椭圆几何；
- rest：quarter/eighth/16/32 候选仍由现有 `scan_line`/hook 产生；只在候选 patch 上算原型分数；
- 优点：改动集中在 observation/decision/score，风险小；能先拿到“原型是否比 ring/bitmap 更能分 hard negative”的证据；
- 代价：旧合成模板与旧代码仍在；速度基本不变（proposal 仍按旧模板扫）；代码量不会减少，可能增加。

### B. 全量替换（大重构）

用 BLSME 原型替代合成模板与 frozen bitmap，可能删掉部分椭圆生成/hook 代码。需要：

1. 模板数据格式（C++ 可加载/嵌入，不依赖 Python；保存 canonical bitmap、scale/aspect/angle、group/kind、weight）；
2. Head：`HeadTemplate` 几何语义拆分（matching image vs 测量 frame）；所有椭圆依赖改成 mask/包围盒/拟合参数；`compact`/缓存/scan 逻辑调整；
3. Rest：多原型 API；`find_multi_rests` 与 `accidental_scan` 的兼容；
4. 决策表/校准/registry/证据/tests/dumps；
5. B0 冻结与 B1 对照。

**预计涉及 head/rest/template 相关约 14 个文件、约 3k 行范围；真正需要改的集中部分可能是几百行，但不是单个 PR。** 建议按 2–4 个可验证 PR 做，而不是一次性重构。

## 3. 速度与代码量（不含未测的承诺）

| 部分 | 现状 | BLSME 接入后的现实判断 |
|---|---|---|
| head 初筛 | 16 模板（compact 8），每个模板整格 matchTemplate | 若替换为 head 6 原型（solid2+half2+whole2）：模板 passes 6/16 或 6/8，**可能更快**；若只加在复核层，初筛不变，速度基本不变 |
| rest 初筛 | quarter 1 + eighth 1；16/32 hook 派生 | 保留 hook：quarter2+eighth3 = 5 模板，响应图比现在多，**可能略慢**；直接 16/32 各 3 模板全扫更慢；只在 ROI/复核用原型则接近不变 |
| 代码量 | 合成椭圆/hook 有大量手写逻辑 | 删椭圆生成可能省一些；loader/多原型/权重/校准/测试会增加；**不保证净减少** |
| 总体 |  | 不是“代码更少 + 更快”；更可能是 head 略快、rest 持平或略慢，代码量持平/略增，换来统计模板与更强区分力 |

“有初筛”不等于模板免费：head 的初筛就是每个模板的整格 matchTemplate；rest 的 `scan_line` 也按模板建响应图。**模板数只有在复核层才便宜；进入初筛就会线性涨。**  
16/32 当前派生路径（1 次额外 eighth 扫描 + 稀疏 hook 搜索）通常比 6 次整线模板扫描便宜；不要为了“统一模板”把 16/32 全图扫模板。

## 4. 建议顺序

1. **冻结 B0**（当前 commit/输出/证据），B0 上不改；
2. **影子 prototype scorer**：只加测量字段，不改变接受/拒绝；在 5 个 truth + hard negatives + C1–C4 上比较；
3. **head 先接入**：6 原型，先替换/补充复核，再评估是否替换初筛；测 `HeadScanStats`、召回、FP、延迟；
4. **rest 后接入**：保留 hook 派生 + 原型 ROI 复核；不要先全量 16/32 模板扫描；
5. 验证 parity 后，再删旧合成 ring/hook 代码，重标阈值、registry、测试，写 B0→B1。

## 5. 对论文的含义

对 6–8 页小论文，最划算的是**窄接入**：用 BLSME 原型验证“学习/统计模板是否改善 hollow/hard-negative”，而不是把整个 staff 模板引擎重写。  
只有论文要主张“部署速度更快/代码更小”时，才值得做全量重构，并必须给出同机、同输入、冷/热延迟与代码净行数。

## 6. 相关文件

- 模板生成：[`tools/font_templates.py`](../../../tools/font_templates.py)
- 模板报告：[BLSME 模板生成报告](20261222_blsme_template_generation.md)
- 材料留档：[figures/blsme/](../../research/figures/blsme/README.md)
- 当前 head 模板/几何：`src/measure/staff/head/{head_templates,scan,candidate,hollow,verify,decision}.cpp`
- 当前 rest 模板：`src/measure/staff/rest/{rest_template,rest_template_match,rest_template_data.inc}`
- 共享模板 API：`src/measure/internal/template_match.hpp`、`src/measure/internal/rest_glyph.hpp`
- 共享给 marks：`src/measure/staff/marks/accidental_scan.cpp`
