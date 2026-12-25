# Staff OMR 小论文研究计划

日期：2026-12-22  
状态：Draft v0.1（先定计划与论文骨架；实验前再冻结 `PREREG.md`）  
配套文档：[staff_omr_outline.md](staff_omr_outline.md)  
背景调研：[20261221_omr_classifier_survey.md](../archive/reports/20261221_omr_classifier_survey.md)

## 0. 一句话目标

做一篇 6–8 页的 staff 级小论文：在固定乐谱内容、变化获取链（acquisition/source shift）的条件下，比较模板/规则复核与 8 个候选级模型，分析 hard negatives，并给出 accuracy–cost Pareto 与可部署的设计边界。

当前工作标题：

> **Acquisition-Aware Staff Symbol Verification: Source Shift, Hard Negatives, and the Accuracy–Cost Pareto**

## 1. 范围与非目标

### 在范围内

- staff **候选级**验证：固定 AIAOMR 的模板 proposal 与 `HeadObservation` 特征，比较 verifier（接受/拒绝，及 solid/hollow 分族报告）。
- **获取链/来源偏移**：低分辨率、压缩、模糊/对比度、谱线/笔画变化；自然 P/V/synthetic 只作外部验证。
- **hard-negative** 候选结构、规则 vs 学习的拒绝边界。
- **accuracy–cost Pareto**：同一运行时内的模型对比；外部系统只作参考。
- **系统级参考**：AIAOMR（procedural / best learned）与 Audiveris、homr、oemer 在共享 staff-only 子集上的准确率；外部耗时只作 as-shipped 参考。

### 非目标（本小论文不做）

- 不做跨小节/跨系统一般化 benchmark，不做 TAB slide、跨模态 staff↔TAB、整页速度大 benchmark。
- 不把 8 个分类器都接成 8 套完整 AIAOMR；系统级只接最佳 1–2 个。
- 不重新标注 11 个 ready P 的全部 staff truth；不训练大 CNN/端到端网络。
- 不做 Java/C++/Python 的算法速度结论；不做用户研究。
- 不改 archive / truth / 原图 / 产品判定。

## 2. 与 AIAOMR 的关系与 workspace

- **本目录只放 planning docs**（本文件和 outline）。
- **实验代码、特征表、预测、图、外部系统 wrapper 放独立 workspace**（后续创建）；通过只读的 AIAOMR 快照/dump 获取输入，不在 AIAOMR 产品树里堆实验脚本与大 JSON。
- AIAOMR 侧唯一的实验性改动（若需要）：**候选导出**（只读 dump，不改判定）；可放实验分支或单独的 export patch。产品主线保持可复现。
- **基线冻结**：在开始任何 classifier 实验前，记录并保存
  - commit + exe sha256；
  - config 与全部相关阈值；
  - 全部 truth 单元与获取链的 baseline `staff.json` / dumps / 计时；
  - 调参记录与冻结日期。
- 若做“机械调优后的基线”（B1），**调优数据只能用 dev-only 数据**（已有 C3 staff fixtures / synthetic GP labels / 另行声明的 dev 子集），不能使用最终 5 个 paper-truth 单元；两者都不能在 test 上再调。若 dev 数据不足，则只报原始冻结 AIAOMR（B0）。
- **当前已知待处理项**：hollow 环模板/`kHollowNccMin=0.55`/`kWholeRingRatio=0.55` 的合理性尚未审计；在 hollow 复核稳定前不把当前代码冻结为最终 baseline（见 M-1）。B0 保留原版用于归因，B1 是处理后的冻结基线。

## 3. 研究问题与工作假设

### RQ1：获取链如何改变 staff 候选复核？

- 哪些 acquisition 条件最先造成错误？是 false negative 还是 false accept？
- solid / hollow / 不同模板族对条件的敏感度是否不同？
- 现有 mild photometric 条件在旧记录里 head recall 仍 100%；需要更强的获取因素。

### RQ2：不同模型族的 accuracy–cost 前沿如何变化？

- 固定 proposal/特征/划分后，8 个 candidate-level 方法（见 §6）谁在什么获取条件下占优？
- 学习增益来自模型容量还是特征/获取链？
- 是否需要 source-aware 策略，还是固定规则已足够？

### RQ3：hard negatives 是什么结构？

- 失败/误报是否集中在少数类型（梁隙、谱线残片、符干/符尾残段、临时记号部件、符头样洞、括线/波浪线等）？
- 规则拒绝与学习拒绝是否重合？学习器是否引入新的 false reject？

### 工作假设（实验前先写死，允许被否定）

- H1：获取链的影响不均匀；某些获取因素主要破坏 hollow/小符头，而非均匀降低全部指标。
- H2：学习模型若获益，主要出现在 hard-negative/低 NCC/退化候选上，而不是干净 truth 的总体平均。
- H3：在候选级，线性/浅层模型足以接近复杂模型；更重的模型不一定移动 Pareto。
- H4（可选）：最佳配置在不同 acquisition condition 间会换位，单一全局阈值不最优。

## 4. 数据与标签

### 4.1 可用数据

| 单元 | 类型 | 匹配符头 | hollow（实测） | 用途 |
|---|---|---:|---:|---|
| `night_dancer` | P | 352 | 5 | 主 truth |
| `kletka` | P | 480 | 1 | 主 truth |
| `old_man_and_sea` | P | 111（覆盖 17/58 小节） | 0 | 主 truth，注意覆盖范围 |
| `staff_gallery` | P | 648 | 24 | 主 truth |
| `hanabi` | V | 303 | 19 | 主 truth |
| `tenshi_ni_fureta_yo` | V | 791/829（34 extra；7/9 hollow） | 7 | **stress only**，不作干净训练/调参 |
| 11 个 ready P | 混合 | 无 staff truth | — | 不用于主准确率评测；可作弱监督/后续扩标 |

- 5 个干净 truth 单元合计：**1894 个匹配符头、49 个 hollow（45 半 + 4 全）、8133 个 verified 候选**。
- `head_decision_trace.json` 目前只记录部分复核规则，**不是完整候选特征表**；需要导出所有 verified 候选。
- **印刷风格/来源覆盖有限**：详见 [style_inventory.md](style_inventory.md)。有 staff truth 的 6 个单元（5 干净 + `tenshi`）画面均为 **GP-style**；但“画面像 GP”不等于已确认 GP 软件：`da_shi`/`stay_with_me`/`yuai` 无 truth 且无 GP 源，`kletka`/`night_dancer`/`old_man_and_sea` 是 scan + GP truth，只有 `hanabi`/`tenshi` 有用户 GP truth、`staff_gallery` 是 GP8 PNG。来源/获取类型为真实扫描 3、GP8 导出 1、V 截图 2（含 `tenshi`，干净集为 V 1）。**没有**非 GP 刻印单元的 staff truth；4 个 alphaTab 渲染 P 单元只有 measure/TAB truth。设计上：RQ1 获取链在同一单元内配对比较，并按 source/acquisition 分组报告；不要写“通用印刷 OMR”或“跨刻印泛化”。若要扩到正式 venue，优先补 alphaTab/独立公共谱面的 staff truth。
- **字体矩阵口径**：**BLSME** = Bravura（含 GPBravura/GP8）、Leland、Sebastian、Finale Maestro、Finale Engraver；独立字形设计 **5 个**。其中 GP8 的记谱字体是 **GPBravura**（Bravura 的 OFL 改名/子集，v1.204），GP8 只作 GP 渲染参考，不与 Bravura 重复计数；Finale Maestro / Finale Engraver 是 Finale v27 的 OFL SMuFL 字体。PGM（Petaluma、GoldenAge、MuseJazz）、Gonville、Sibelius Opus 明确不做、不训练、不纳入实验。字体/渲染只在 `build/tmp`（不提交、不分发）；统计模板见 [BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)。

### 4.2 标签定义

- positive：候选框与 truth 符头匹配（位置/线间/空心属性；沿用 assessment 对齐规则）。
- negative：truth 覆盖范围内、未匹配 truth 的候选。
- uncertain：truth 未覆盖的小节/无法对齐的候选，**排除出二分类指标**，单独报告数量。
- hard-negative：按几何/来源预先定义的负例类型；**禁止用模型拒绝结果反推标签**（避免循环论证）。
- 先人工复核 150–300 个 hard negatives；记录抽样规则与一致率；AI 可预标注，人负责核验。

### 4.3 划分

- 外层：**leave-one-unit-out（5 折）**；每个单元轮做一次 test。
- 内层：在 4 个训练单元上再做 LOO 或 3–4 折，选超参数/阈值。
- test 只在所有选择完成后跑一次；若必须看 test，记录并标为 exploratory。
- 外层 test 单元的所有 acquisition 版本都只出现在 test；训练/增强只用训练单元生成。
- 可选 lockbox：若时间允许，预先锁定一个单元（不参与任何探索），最终打开一次；打开后不再改协议。

## 5. Acquisition / Source 条件

### 5.1 受控条件（主实验；先做 4 条，pilot 后冻结参数）

| 代号 | 获取因素 | 保持坐标 | 说明 |
|---|---|---|---|
| C0 | clean | 是 | 原始图；参照 |
| C1 | low-res | 是 | 降采样再放大 / 低 DPI；truth 框按比例缩放 |
| C2 | compression | 是 | JPEG 低质量 / 屏幕截图重压缩（可叠加重采样） |
| C3 | blur + contrast/noise | 是 | 拍摄/视频/低质量扫描 |
| C4 | staff-line / stroke thickness | 是 | 谱线加粗/变细、膨胀/腐蚀；模拟印刷/渲染差异 |

> 暂不做旋转/透视等几何改变条件；若之后加入，必须先把 truth 框用 homography 映射并验证。  
> 现有 `transform.py` 的 mild photometric 条件不足以制造 headroom（旧记录 head recall 100%）；pilot 需验证更强条件确实产生错误。

### 5.2 自然来源

- 现有 P（PDF/印刷）、V（视频截图）、synthetic（GP-only 渲染）作为外部有效性验证；
- `tenshi` 作为自然 V 压力集；
- natural 来源不与受控条件合并成一个平均分。

### 5.3 预注册要求

- 条件参数、强度、每单元页数、truth 映射规则在 `PREREG.md` 中先写死；
- 若 pilot 后修改参数，记录原值/新值/原因，并把修改后的主实验标为 exploratory（或说明是 pre-registration 前 pilot）。

## 6. 基线与比较对象

### 6.1 Candidate-level：保留 8 个（全部报告）

| 序号 | 方法 | 角色 | 监督方式 |
|---:|---|---|---|
| 1 | B0：AIAOMR procedural（冻结） | 0-label 手工/规则基线 | 无 |
| 2 | LR | 线性概率基线 | 监督 |
| 3 | Linear SVM | 线性 margin | 监督 |
| 4 | RBF SVM | 非线性核 | 监督 |
| 5 | kNN | 非参数实例 | 监督 |
| 6 | RF | bagging 树 | 监督 |
| 7 | HistGBDT | boosting 树 | 监督 |
| 8 | MLP（1 hidden layer） | 浅层神经网络 | 监督 |

**审计分层**：

- Core（人重点 sign-off）：B0、LR、RBF SVM、HistGBDT、MLP；
- AI-owned（同一 harness 自动跑 + 抽检）：Linear SVM、kNN、RF；
- 全部 8 个在同一统计口径下报告；不因结果好坏删模型。

**特征**：

- `HeadObservation`：template scores（raw/WZNCC）、interior ink、coverage、hole stats、ring white、solidity、measured size、template group、off-staff flag 等；
- `MLP-Audiveris-style` 特征版本：加入 ART/几何矩、投影/轮廓等形状特征；作为同一个 MLP 的特征消融，不增加模型计数；
- 所有经典模型共享同一标准化/特征表；标准化只在训练折 fit；CNN 暂不做（若做则单列 raw-pixel 类别，不算在 8 个内）。

**调参公平性**：

- 同一外层/内层折、同一搜索预算（如每族 20–40 个配置或固定小网格）、同样 3 seeds；
- 每个模型都调（不能 LR 调好、RF/MLP 用默认）；
- class weight / 阈值同样只在训练内层选；
- 记录搜索空间、选中配置、验证/测试指标、耗时；
- `B0` 是冻结过程式基线，不在 test 上调阈值。

### 6.2 外部系统（系统级参考；不进 candidate-level Pareto）

| 系统 | 类型 | 输入/输出 | 许可证 | 角色 |
|---|---|---|---|---|
| AIAOMR（procedural / best learned） | in-house procedural / hybrid | staff+TAB → GP7（`.gp`） | 本项目 | 系统级参考 |
| Audiveris | classical hybrid（几何/规则 + shallow MLP glyph classifier） | staff 页 → MusicXML/OMR | AGPLv3 | external accuracy reference |
| homr | neural multi-stage（UNet + transformer） | 拍照/PDF → MusicXML | 代码 AGPL-3.0（附加许可）；权重 CC BY-SA 4.0 | external neural reference |
| oemer | neural multi-stage（U-Net×2 + reconstruction） | 钢琴/五线谱 → MusicXML | MIT | external neural reference（可选） |

- 只在 **shared staff-only 子集**上比准确率；不读 bass TAB 的系统明确说明。
- 固定版本/默认配置/权重 hash；不在 test 调它们；失败页/崩溃/不支持格式照实报告。
- 速度：**as-shipped** 表；分列 CPU/GPU、冷/热启动、p50/p95、内存；不进入算法速度排名。
- 若 Audiveris/homr/oemer 在 bass staff 上不可运行，缩小到可运行子集并写明原因，不为了凑数强行比较。
- **Timing scope（重要）**：内部 perf 报告中的 purify-only 数字（如 P1→P2–P4 的 `P/kletka 389→246ms`、`V/tenshi 3858→1616ms`）是**单个层/阶段**的耗时，不是整页端到端时间，不能和 homr/oemer/Audiveris 的整页耗时放进同一张表。系统级表必须重测 **page→GP7（`.gp`）**（含 decode/purify/skeleton/staff/measure/write）的同硬件、同页数、冷/热启动、p50/p95；阶段耗时放附录/分解图，用来解释加速来源。

### 6.3 指标与主端点

- **Primary endpoint（候选级）**：固定 candidate false-positive rate（先定 1%；在 PREREG 冻结）下的 recall；按 5 个 LOO 单元汇总并给 unit 级方差。
- Secondary：PR-AUC、per-family recall（solid / hollow-small / hollow-large）、head recall/extra head、hollow recall、候选复核量、延迟、标签预算。
- 不把 accuracy 当主指标（正负样本不平衡）。
- 所有结果报均值与 unit 级分布/CI；n=5 单元，不做过度显著性宣称。

### 6.4 Accuracy–cost Pareto

- **主成本轴**：`labels`（训练标签数）或同一 harness 的候选级推理延迟；pilot 后二选一作为主图，另一个放副图。
- **禁止**跨 runtime 混算：Python/sklearn/ONNX 的模型彼此比；B0 C++ 的延迟单独作 system reference，或把 B0 放到同一 harness 复算后再入图。
- Pareto = 不被支配点的集合：成本不高于且精度不低于，至少一项严格更好。
- 获取链是 slide/条件；可以在每个 condition 下各画一条 Pareto，或用 worst-case 汇总。

## 7. 实验执行顺序与里程碑

### M-1（第 1 周，前置）：机械基线稳定化 / hollow 审计

- 首轮测量已完成：[hollow_analysis.md](hollow_analysis.md)（clean truth 49 hollow：half 45 / whole 4；0.55 落在负例最大 0.543 与 TP 最小 0.571 之间）。下一步仍须在 acquisition 条件下复测并补 calibration evidence；结论见该报告。
- **先诊断再改**：导出 hollow 候选的 raw NCC、weighted NCC、coverage、hole ratio、hole aspect/circularity、ring white、template group 与标签；看 0.55 是“松的家族门”还是实际决定误差；检查不同 P/V/获取条件下分布。
- **重点核对**：ring template 的 `inner_ratio`（half 0.58 / whole 0.55）只是模板形状参数，不是接受阈值；`kHollowNccMin=0.55` 是家族 NCC 下限（实测真值 p25≈0.73、med≈0.76），后面还有 coverage/hole/shape/ring 多道门。若实测分布/错误不支持 0.55，应以 dev 证据重定或改为几何/孔洞判据，不保留无依据的 magic number。
- **候选改进**（取最小、可解释，不整锅重写）：多厚度/真实字形环模板或孔洞拓扑特征；去掉只在个别样本成立的 fallback/窄带；阈值按 dev 分布 + owner/selection_method 记录。
- **停止条件**：dev 上 hollow 的 recall/precision 稳定、没有明显 ad-hoc 配对；最多两轮修改；做不到就冻结 B1 并把 hollow 作为已知弱族/hard-negative 来源，不无限拖延。
- **冻结门槛**：全部 truth 结构门通过；当前版本输出/计数可复算；B0/B1 差异与参数记录完成。之后进入 M0，不再在 test 上改 mechanical 判定。

### M0（第 1 周）：冻结与导出

- 冻结 AIAOMR 基线（B1）：commit/exe/config/输出；B0 原始版保留用于归因；机械调优只用 dev-only 数据并记录。
- 导出 5 个 truth 单元的候选特征、标签、accepted/rejected、truth 对齐；核查 1894/49/8133 等总数。
- 写 `PREREG.md`（主指标、条件、模型、搜索预算、停止规则）。
- **门槛**：候选导出与 truth 对齐可复算；没有 test 泄漏。

### M1（第 1–2 周）：获取链 pilot

- 选 3 个单元、4 条条件先跑 B0；确认错误量/headroom；
- 如果误差很小，增强条件（低 DPI、更强压缩/模糊/线粗）或改用 `tenshi`/hard-negative 主轴；
- 冻结条件参数。

### M2（第 2–4 周）：候选级 8 模型

- 实现统一 harness：nested LOO、标准化、调参、阈值、指标、预测保存、负控制；
- 8 个模型全跑；Core 5 人工审、AI-owned 3 自动审计；
- 输出主表 + PR-AUC + 阈值曲线 + Pareto + 方差。

### M3（第 3–5 周）：hard-negative 与系统级参考

- 抽 150–300 hard negatives 做 taxonomy；统计来源条件与规则/模型行为；
- pilot 外部系统（Audiveris/homr/oemer）能否读 bass staff / 输出可对齐；能跑的在 clean staff-only 子集上做系统级表；不能跑的记录原因。
- 系统级只接最佳 learned/hybrid（最多 2 个）。

### M4（第 5–8 周）：写作与复现

- 按 [staff_omr_outline.md](staff_omr_outline.md) 写 6–8 页稿；
- 做图表、失败案例、审计页、附录；
- 复跑关键结果，检查 hash/版本/提交。

## 8. 结果判读与停止规则

- 如果获取链产生明显误差，且模型族/特征有分层：按 acquisition-aware 主论文写。
- 如果干净 truth 与获取链下规则都很强、学习模型无收益：**如实报告负结果**（“在低资源 staff 候选复核中，规则/模板已接近 Pareto 前沿”）；不修改假设去凑正面结果。
- 如果只有 `tenshi` 有错误、受控条件没有：把 `tenshi` 作为自然压力集，不把它当普遍泛化证据。
- 机械基线调优：clean truth 已 1894/1894、49/49，停止在验证集收益饱和处；不为某模型结果反向调 baseline。
- 外部系统：不以“它跑不起来”作为准确率结论；记录为 domain/format limitation。

## 9. 防操纵与审计协议

- 实验前写 `PREREG.md`：数据、split、条件、模型、搜索空间、主端点、排除规则、停止规则、失败判据。
- 所有 test 只看一次；任何 test 后的改动都记为 exploratory。
- 保存候选 ID、fold 划分、特征矩阵 hash、模型配置、预测、指标、环境/seed；一键复算。
- 负控制：随机标签/打乱特征/仅 source 特征；若仍高，查泄漏/指标 bug。
- 全量报告：所有 8 个模型、所有条件、所有 unit；不删失败 condition；图注说明抽样规则。
- AI 负责实现/运行/图表；人负责标签/协议/最终判别/论文 claim；AI 输出“一页审计”供签收。

## 10. 风险与应对

| 风险 | 应对 |
|---|---|
| 获取条件太轻，headroom 不足 | 加强条件；用 `tenshi`/hard-negative 作为压力集；必要时改写主轴为 hard-negative 研究 |
| 5 个 truth 单元太小/方差大 | LOO + unit 级分布 + 简单模型 + 不夸大结论；可加 synthetic 训练集但分开报 |
| 印刷风格几乎只有 GP 一种 | 按 source/acquisition 分组报；RQ1 同单元配对设计控制 GP 风格混淆；限制 claim 到本 GP-style bass 语料；alphaTab/其他刻印无 staff truth，作为未来工作；不写跨字体泛化 |
| 机械基线调优泄漏 test | 只用 dev-only 数据；冻结 B0/B1；PREREG 记录 |
| 外部系统在 bass/TAB 失败 | 先 pilot；缩小到 shared staff-only 子集；失败如实报告；不强行同表 |
| Java/C++/Python 速度混淆 | 候选级同一 runtime；外部 as-shipped 单列；不做语言归因 |
| 8 个模型监督疲劳 | Core 5 + AI-owned 3；统一 harness + 一页审计；模型代码不手写 |
| 许可/数据不能公开 | 原图 internal-only；优先发布脚本/特征表/标注协议/synthetic；引用并遵守 AGPL/CC |
| 范围膨胀 | 守住 §1 非目标；系统级只放 1–2 个 AIAOMR 代表 + 外部参考 |

## 11. 交付物

1. 冻结的 baseline snapshot + 记录；
2. 候选级特征/标签数据集（至少内部可复算）；
3. acquisition 条件生成脚本与元数据；
4. 8 模型 harness + predictions + audit 页；
5. hard-negative taxonomy 与统计；
6. 系统级外部参考表；
7. 6–8 页论文草稿（按 outline）+ 图表/附录。

## 12. 还需在实验前决定的小项

- [ ] 主成本轴选 `labels` 还是 `candidate latency`（pilot 后定；另一条放副图）。
- [ ] primary endpoint 的 FP budget 具体值（暂定 1%；需看候选数与每页含义）。
- [ ] C1–C4 的具体参数与每单元页数（pilot 后冻结）。
- [ ] 是否设置 lockbox（哪个单元）；如果设，何时打开。
- [ ] Audiveris/homr/oemer 的可用性（先试 1 页；不预设三个都能跑）。
- [ ] 是否做 tiny CNN（默认不做；除非主实验提前完成）。
