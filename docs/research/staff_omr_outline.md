# Paper Outline

日期：2026-12-22  
状态：Draft v0.1（结构与 claim 先定；结果处用 `[TBD]`，不预填数字）  
配套计划：[staff_omr_plan.md](staff_omr_plan.md)

## Title

**Acquisition-Aware Staff Symbol Verification: Source Shift, Hard Negatives, and the Accuracy–Cost Pareto**

中文：**获取链感知的 staff 符号复核：来源偏移、硬负样本与精度–成本帕累托**

目标长度：6–8 页（workshop / short paper / 学生期刊）；如投更正式 venue，再扩数据与外部验证。

## Abstract（150–200 词）

1. OMR 的符号识别在干净基准上已很强，但实际输入来自不同获取链（PDF 渲染、截图、视频、扫描、拍照、合成渲染）。
2. 现有 OMR 工作多报 symbol accuracy，缺少固定内容下系统变化获取链、同时看 candidates / false accepts / cost 的 staff-level 研究。
3. 我们构建 acquisition-aware staff candidate verification benchmark：5 个 staff truth 单元（1894 matched heads、49 hollow、8133 candidates）及受控获取链；比较 procedural 规则/模板、LR、Linear SVM、RBF SVM、kNN、RF、HistGBDT、MLP，并分析 hard negatives。
4. `[TBD]`：哪些获取链最先破坏；哪个模型族在固定预算/成本下支配；规则与学习分别处理哪些 hard negatives。
5. 结论：给出 acquisition-aware staff OMR 的 design implications；外部完整系统（Audiveris / homr / oemer）作为系统级准确率参考，速度只作 as-shipped 参考。

**Keywords**：Optical Music Recognition; Staff Symbol Recognition; Candidate Verification; Hard Negatives; Acquisition Shift; Accuracy–Cost Pareto

## 1. Introduction（约 0.75–1 页）

- 开场：同一页乐谱经不同获取链后不是同一张图；OMR 读到的是“翻译后的痕迹”。
- staff 符号是 OMR 的基础；现有系统把结构交给几何/规则，把固定字形交给模板或分类器（Audiveris 等）。干净集上已很强，为何还要研究？
- 两个现实缺口：
  - acquisition/source shift 下错误结构不清；
  - 候选级 verifier 的成本/标签/模型族比较不足。
- 本文问题（RQ1–RQ3，见下）。
- 贡献 1–4：
  1. 固定内容、变化获取链的 staff candidate benchmark/protocol；
  2. 8 个候选级模型 + 2 个系统级 AIAOMR 变体 + 3 个外部系统的分层评测；
  3. hard-negative taxonomy 与来源归因；
  4. accuracy–cost Pareto 与可执行的设计建议。

### RQ

- **RQ1**：获取链如何影响 staff candidate 的 recall/precision、hollow 分类与误报结构？
- **RQ2**：在同一候选/特征/划分下，8 个模型族的 accuracy–cost Pareto 如何随获取条件变化？学习收益来自模型还是特征？
- **RQ3**：错误是否集中在少数 hard-negative 类型？规则与学习 verifier 的拒绝边界在哪里？

## 2. Related Work（约 0.75 页）

- **Classical/ hybrid OMR systems**：Gamera、Audiveris；规则/几何 + shallow MLP glyph classifier；模板和结构规则长期产品化。
- **Staff symbol classification**：模板匹配、kNN、SVM、浅层 NN、HMM；HOMUS 等孤立符号数据集与 CNN 结果；与整页 OMR 的差距。
- **Robustness / acquisition shift**：噪声、模糊、退化、合成到真实、跨数据集；多为整页 SER/mAP 或单符号，缺少 staff candidate-level + cost 视角。
- **Candidate verification / hard negatives**：proposal–verification 分解；模板/检测器产生近失负例；结构化 hard negatives 研究不足。
- **Efficiency / Pareto**：标签–精度、延迟–精度；OMR 中缺少同一 runtime 的模型族 Pareto 对照。
- **Gap**：没有固定内容、控制获取链的 staff candidate-level 评测；hard-negative 结构与成本轴未连接。

## 3. Acquisition-Aware Staff Verification Benchmark（约 1.25 页）

### 3.1 Task definition

- 输入：整页 staff 图 → AIAOMR 模板 proposal 的候选集；候选有 `HeadObservation` 特征。
- 输出：candidate accept/reject（及 solid/hollow 分族报告）。
- 标签：truth 匹配 = positive；truth 覆盖内未匹配 = negative；未覆盖/无法对齐 = uncertain（排除并报告数量）。
- 指标：candidate PR-AUC、recall@固定 FP budget；head recall/extra head；hollow recall；per-family recall。
- **Primary endpoint**：`[TBD after pilot: e.g. recall at candidate FPR ≤ 1%]`；其余 secondary。

### 3.2 Acquisition conditions

**Table 1：条件矩阵**（最终参数在 PREREG 固定）

| 条件 | 获取因素 | 坐标保持 | 真实来源类比 |
|---|---|---|---|
| C0 clean | 原图/基准 | 是 | 干净 PDF/扫描 |
| C1 low-res | 降采样再放大/低 DPI | 是（truth 框缩放） | 低分辨率 PDF、缩略图 |
| C2 compression | JPEG/截图重压缩 | 是 | 视频帧、社交平台 |
| C3 blur+contrast | 模糊、低对比、噪声 | 是 | 拍摄/视频/低质量扫描 |
| C4 line/stroke | 谱线/笔画粗细变化 | 是 | 印刷/扫描/渲染差异 |
| Natural | 现有 P / V / synthetic | 原图 | 外部验证；`tenshi` stress |

- 说明：几何改变（旋转/透视/裁切）暂不作为主条件；若加入需 homography 映射 truth。
- 说明：现有 mild photometric 条件不足以制造 headroom（旧记录 head recall 100%）；条件强度由 pilot 决定。

### 3.3 Data

**Table 2：数据统计**

| Unit | Type | Matched heads | Hollow | Candidates | Notes |
|---|---|---:|---:|---:|---|
| night_dancer | P | 352 | 5 | `[TBD]` | |
| kletka | P | 480 | 1 | `[TBD]` | |
| old_man_and_sea | P | 111 | 0 | `[TBD]` | truth 17/58 bars |
| staff_gallery | P | 648 | 24 | `[TBD]` | |
| hanabi | V | 303 | 19 | `[TBD]` | |
| tenshi_ni_fureta_yo | V | 791/829 (34 extra) | 7/9 | `[TBD]` | stress only |
| 5 clean units total | — | **1894** | **49** (45 half+4 whole) | **8133 verified** | |

- Candidate export 与 truth 对齐；hard-negative 抽样 150–300 个；先定义类型再标注。
- Splits：leave-one-unit-out；内层调参；同一页的获取版本不跨 train/test；可选 lockbox。

## 4. Methods（约 1 页）

### 4.1 Baselines and candidate-level models

**Table 3：8 个 candidate-level 方法**

| # | Method | Family / role | Audit tier |
|---:|---|---|---|
| 1 | B0: AIAOMR procedural | 0-label 规则/模板基线 | Core |
| 2 | LR | 线性概率 | Core |
| 3 | Linear SVM | 线性 margin | AI-owned |
| 4 | RBF SVM | 非线性核 | Core |
| 5 | kNN | 非参数实例 | AI-owned |
| 6 | RF | bagging tree | AI-owned |
| 7 | HistGBDT | boosting tree | Core |
| 8 | MLP (1 hidden layer) | 浅层神经网络；Audiveris-style feature ablation | Core |

- 特征组：template scores / hole geometry / ring-solidity / context / template family；MLP 可加 ART/几何矩特征。
- 所有模型同 candidate set、同 truth、同 splits、同标准化策略、同调参预算、同阈值规则、3 seeds。
- 每个模型均调参；不把 RF/MLP 当 default 稻草人。
- Hollow 基线需在方法与附录中交代清楚：环模板的 inner/outer ratio（半 0.58 / 全 0.55）是模板形状参数，`kHollowNccMin=0.55` 是松的家族门而非最终接受阈值；报告其 dev 分布依据、B0→B1 变更及敏感度（若 B1 保留该设计）。

### 4.2 Accuracy–cost Pareto

- 成本轴：主图 `[TBD: labels 或 inference latency]`；副图另一项。
- 精度：primary endpoint；另报 PR-AUC / per-family。
- 只在同一 runtime 内比较 learned models；B0 C++ 作为单独 system reference（或同一 harness 复算）。
- 定义：A dominates B if cost_A ≤ cost_B 且 accuracy_A ≥ accuracy_B（至少一项严格）；frontier = 非支配点。
- 每个 condition 可各画一条 frontier；knee 点报告。

### 4.3 External system-level references

- AIAOMR-procedural / AIAOMR-best learned（最多 2 个）vs **Audiveris**（hybrid，AGPLv3）、**homr**（neural multi-stage，AGPL/CC BY-SA）、**oemer**（neural multi-stage，MIT）。
- 仅 shared staff-only 子集；固定版本/默认配置；输出对齐到共同 staff 指标；失败/不支持 TAB 如实报告。
- 准确率：作为 strong external reference；速度：as-shipped 表（CPU/GPU、冷/热启动、p50/p95、内存），不进入 candidate-level Pareto，不做语言归因。

### 4.4 Hard-negative taxonomy

- 类别（先验定义，再据数据补充；不按模型输出定义）：
  - 梁间隙 / 梁端残片
  - 谱线/加线残片
  - 符干/符尾残段
  - 临时记号部件
  - 符头样洞/休止钩/其他字形碎片
  - 连音弧/括线/波浪线残片
  - 其他 `[TBD]`
- 每类统计：数量、来源 condition、规则是否拒绝、各模型拒绝率、是否新增 false reject。

## 5. Experiments and Results（约 2 页）

### 5.1 RQ1：acquisition sensitivity

- 图/热力图：unit × condition × metrics；报告 head recall、hollow recall、candidate recall@FP、extra head。
- 主要观察 `[TBD]`：哪条链先坏？false negative 还是 false accept？哪类符号/模板族最敏感？
- 对 `[specific condition]` 给一个典型失败案例。

### 5.2 RQ2：model families and Pareto

- 主表：8 个方法 × conditions，报 primary metric + PR-AUC；附 unit 级方差。
- 图：Accuracy–Cost Pareto（主图）；副图 label-budget 或 latency。
- 特征消融：HeadObservation vs +Audiveris-style features；clean-only training vs acquisition augmentation。
- 可选：source-aware routing / per-condition threshold。
- 主要观察 `[TBD]`：线性/浅层是否已经够用；哪类获取链下学习才进入前沿；是否有模型族排序翻转。

### 5.3 RQ3：hard negatives

- 表：hard-negative 类型 × 数量 × source condition × rule rejection × model rejection。
- 图：真实/假阳 patch 对照（按预先抽样规则选例）。
- 主要观察 `[TBD]`：规则解决哪些；学习解决哪些；代价是什么。

### 5.4 System-level external reference

- 表：AIAOMR / Audiveris / homr / oemer 的 staff accuracy、失败率、as-shipped p50/p95、内存、版本/许可证。
- 明确：不同任务/输入域/语言；仅作准确性参考与部署成本参考，不做“算法速度”结论。
- 计时口径：必须用 **page→GP7（`.gp`）的整页端到端 wall-clock**（同硬件、同页数、冷/热启动、p50/p95）；内部 purify-only / staff-only 的优化数字只放附录分解，不能与外部整页耗时直接同表。
- 主要观察 `[TBD]`：外部强系统的准确率水平、在 bass staff 上的可用性、成本差距。

### 5.5 Ablations / qualitative cases

- 阈值/FP budget 敏感性；
- feature group 消融；
- 3–4 个失败案例的细读（获取链 → 图像变化 → 候选/规则/模型 → truth）。

## 6. Discussion（约 0.5–0.75 页）

- 哪些符号族/条件下，几何/模板是最优；哪些 hard-negative 值得学习 verifier。
- 对 Audiveris 式“几何 + 浅层分类器”的分工：在 acquisition shift 与低资源约束下是否仍成立。
- 对候选级 verifier 的选型建议：0-label 规则、线性模型、树、MLP 的 Pareto 位置。
- 外部完整系统的位置：准确率参考强；速度 as-shipped 参考；不把语言/架构当算法结论。
- 不写“神经网络无用”或“规则最好”；按条件、符号族、成本给出边界。

## 7. Threats to Validity

- 受控获取链是模拟，不等于真实拍摄；需 natural P/V/synthetic 外部验证。
- 5 个 truth 单元小、`tenshi` 结构失败只作 stress；unit 级方差大。
- **刻印风格覆盖单一（画面均为 GP-style）**：详见 [style_inventory.md](style_inventory.md)。有 staff truth 的 6 个单元（5 干净 + `tenshi`）画面均为 GP-style；尤其 `da_shi`/`stay_with_me`/`yuai` 无 truth 且无 GP 源，`kletka`/`night_dancer`/`old_man_and_sea` 是 scan + GP truth；只有 `hanabi`/`tenshi` 有用户 GP truth，`staff_gallery` 为 GP8 PNG。来源/获取类型为真实扫描 3、GP8 导出 1、V 截图 2（干净集 V 1）。4 个 alphaTab 渲染 P 单元无 staff truth。RQ1 的获取链差异在同一单元内配对比较，因此可控制画面风格混淆；但跨刻印/字体泛化不能声称。结果按 source/acquisition 分组；claim 限定在本 GP-style bass 语料，不写“通用 OMR”。
- **字体矩阵范围**：**BLSME**（Bravura 含 GPBravura/GP8、Leland、Sebastian、Finale Maestro、Finale Engraver，5 个独立设计）；GPBravura 属 Bravura 家族，GP8 只作渲染参考；M/E 是 Finale v27 的 OFL SMuFL 字体；PGM/Gonville/Opus 明确不做/不训练/不评测；字体矩阵是 glyph-level font stress，不是整页准确率，模板生成见 [BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)。
- truth 覆盖不全（old_man 仅 17/58 小节；hollow/whole 少）；hard-negative 标注有主观性。
- 同一单元多 condition 共享内容；LOO 测的是跨单元泛化，不能外推任意新域。
- 内部数据 license；公开需 synthetic/许可数据或只发脚本/特征/协议。
- 单系统/单 pipeline 局限；外部系统输出对齐误差。
- 单次/有限 seed；报告均值/variance，避免过度显著。

## 8. Conclusion

- 回答 RQ1–3（`[TBD]`）。
- 一句话设计建议：在 acquisition shift 下，staff verifier 的瓶颈是什么、应当把学习放在哪里。
- 未来工作：更多真实获取链、跨记谱、端到端成本预算、主动标注。

## Figures and Tables（先定清单）

- **Fig. 1**：获取链 taxonomy / 条件示意图。
- **Fig. 2**：候选与 hard-negative 示例 patch。
- **Table 1**：Acquisition conditions 与参数。
- **Table 2**：数据集与 truth 覆盖统计。
- **Table 3**：8 个 candidate-level 方法与特征/审计层级。
- **Fig. 3**：各获取链下指标（折线/热力图）。
- **Fig. 4**：Accuracy–cost Pareto（主图）。
- **Table 4**：模型主结果（含 unit 级方差）。
- **Table 5**：hard-negative 类型 × 规则/模型拒绝率。
- **Table 6**：外部系统系统级参考（accuracy + as-shipped cost）。
- **Fig. 5 / Appendix**：失败案例、消融、全量结果。

## Claim / 结果边界

- 可写：
  - 固定内容、控制获取链下的 staff candidate error map；
  - 8 个模型族在同一候选集上的 Pareto 与 hard-negative 拒绝边界；
  - external systems 作为 accuracy references，as-shipped cost 作为部署参考。
- 不写：
  - “我们的分类器比 Audiveris/homr/oemer 的算法更准/更快”（不同系统/输入/输出）；
  - “C++ 比 Java/Python 快”；
  - “所有 neural OMR 都不实用”；
  - 没有数据支持的泛化结论。
- 预期结局（任一均可成文）：
  - 学习只在某些获取链/hard-negative 上移动 Pareto；
  - 规则/模板在低成本端仍强，学习模型无显著收益（诚实的负结果）；
  - 外部系统准确率参考与 as-shipped 成本揭示 practical gap。
