# OMR 分类算法技术调研报告：优劣、适用边界与 AIAOMR 选型

- 日期：2026-12-21
- 范围：光学乐谱识别（OMR）中的音乐符号分类、候选复核，以及与之相关的模板/浅层分类器/深度模型/端到端路线
- 读者：AIAOMR 维护者与后续算法实现者

## 摘要

1. **没有“版本答案”式的分类器。** OMR 的公开结果高度依赖数据集（印刷/手写、合成/真实扫描、单声部/钢琴谱）、输入表示、标签数量与评价指标；不同论文的 95%、98% 不能直接排成一张排行榜。
2. **经典 OMR 的常用分类器是模板匹配、kNN、SVM、浅层神经网络和 HMM。** 其中模板/kNN/SVM 长期是强基线；Audiveris 用“ART 矩 + 单隐层网络”做字形分类并长期产品化，Gamera 则用 kNN + 遗传算法做特征加权。HMM 更多承担序列/结构约束，不是单符号分类的主流。
3. **现代 OMR 的重心转向 CNN、目标检测、CRNN/CTC 与全页端到端 Transformer。** 在 HOMUS 等手写符号集上，CNN 报告了约 96–97% 的符号准确率；但真实扫描、复杂钢琴谱、手写谱仍明显更难，且缺少统一评价。
4. **随机森林/GBDT 在 OMR 中主要是研究对照与集成成员，不是经典 OMR 的主分类器。** 它们在通用表格/混合特征上很强，但本项目的候选级标签量（尤其 4 个全音符 truth）不足以支撑复杂树集成。
5. **先决定“要不要分类器”。** 固定字形（符头、临时记号、符尾、休止、谱号/拍号/调号、印刷号）适合判别式分类或候选复核；符干、横梁、附点、slur/tie、slide 是几何/拓扑测量，不应交给分类器。
6. **对 AIAOMR 的建议是“模板 proposal + 浅层 verifier”的混合路线。** 先用 LR/线性 SVM/kNN 做候选级基线，RF 作为 challenger，GBDT/浅层 MLP 在标签增长后再试；CNN/自监督特征在候选级标签足够后才值得引入。HollowSmall（二分）与 HollowLarge（全音符）必须分族评估，不能合成一个 hollow 类。

## 1. 问题与范围

OMR 通常包含以下环节：

```text
图像预处理 → 谱线/谱表处理 → 符号定位与分割 → 符号分类 → 记谱重建（时值/声部/小节）
```

“符号分类”可以指三件不同的事：

- **固定字形分类**：给定已切出的 glyph，判断它是实心符头、空心头、升号、休止、谱号、拍号等；
- **候选复核**：在候选框中判断是不是符头、是实心还是空心、是二分还是全音符、是不是梁隙/休止钩等假阳性；
- **序列/结构判定**：结合上下文决定时值、声部、连线归属、拍号等，通常需要 HMM、CRNN/CTC、检测+规则或端到端模型。

本报告讨论前两类，并把第三类作为对照。之所以要区分，是因为**分类器不能解决 proposal 阶段已经漏掉的符号**：如果候选生成没有把真符头/真休止送进来，后面的分类器再强也无济于事。

本项目当前不训练分类器：符头走模板 NCC + 几何门，临时记号/休止部分走模板，符干/横梁/附点/slur/slide 走几何与拓扑规则。这与“固定字形交给形状模型、结构符号交给几何”的方向一致。

## 2. 调研方法与证据口径

**资料类型**：

- OMR 综述与分类器比较：Shatri & Fazekas [R1]、Rebelo 等 [R2]、Rebelo/Capela/Cardoso [R3]；
- 经典系统与开源实现：Gamera [R4]、Audiveris 文档与原型说明 [R5][R6][R7]；
- kNN / few-shot：Rios-Vila 等 [R8][R9]；
- 符号数据集与深度分类：HOMUS [R10]、HOMUS CNN 结果 [R11]；
- RF/GBDT/集成在 OMR 中的使用：Lesiński & Jastrzębska [R14]、Barbosa & Santos [R15]、Ferano [R16]；
- 深度/端到端 OMR：Calvo-Zaragoza 等 [R12][R13]、2025 综述 [R17]、全页端到端 [R18]、目标检测 [R19]、Transcoda [R21]；
- 任务定义与评价：Calvo-Zaragoza 等 [R20]、Shatri & Fazekas [R1]。

**证据分级**（本报告使用）：

- **A**：同行评议论文，给出了 OMR 数据集与指标；
- **B**：项目文档、开源实现说明或相邻任务证据；
- **C**：一般机器学习经验或本报告推断，会明确标注“推断/待验证”。

**可比性警告**：OMR 论文常用不同数据划分和指标——符号准确率、宏/微 F1、SER、目标检测 mAP、MusicXML 有效率、人工修正后的页面结果。HOMUS 是孤立手写符号，PrIMuS/Camera-PrIMuS 是合成/退化的单声部谱，MUSCIMA++ 是手写谱；它们不能互相当作同一测试集。**本报告不把不同来源的数值强行排名**，只在同文/同数据集内引用数字。

## 3. 评价与数据问题

选择分类器前，应先固定评价口径：

1. **符号级**：accuracy、每类 precision/recall/F1、宏平均、混淆矩阵；类别不平衡时 accuracy 会掩盖稀有类。
2. **检测级**：AP/mAP、定位误差；候选召回率是分类器性能的上界。
3. **序列/语义级**：符号错误率 SER、音符级 F1、序列准确率、MusicXML 有效率。一个符号级 98% 的分类器，在长序列上可能因为误差累积而页面准确率很低。
4. **工程级**：推理延迟、模型/权重体积、是否需要 GPU、训练与标注成本、确定性与可解释性。

**类别不平衡**是 OMR 的常态：实心符头远多于全音符/二分音符，普通休止远多于特殊时值；错误地只看 accuracy 会得到“都判成实心/普通类”的高分。应报告 per-class recall、PR-AUC、固定误报预算下的召回率，并做类别加权。

**数据泄漏**也必须避免：同一页/同一小节/同一书写者的候选如果同时进入训练和测试，指标会虚高。应尽量按单元/书写者/页面划分；HOMUS 的 100 位书写者本身就是重要分组变量 [R10]。

## 4. 主要算法族

每类按“原理 → 假设与数据 → 优势 → 局限 → OMR 证据与应用”展开。先给结论：**对当前 AIAOMR，线性模型/kNN 作为第一层学习 verifier，RF/浅层 MLP 作为挑战者，CNN 只在标签足够时考虑。**

### 4.1 模板匹配 / 最近原型

**原理**：用预存模板（图像 patch、椭圆环、归一化字形）与输入候选做相似度（NCC、ZNCC、加权 ZNCC 等），取最大响应或阈值。它本质上是一种**人工原型 + 相似度的 1-NN**。

**假设与数据**：模板能代表字形变化；候选尺度、角度、线宽已归一化。不需要训练数据，但需要设计模板和阈值。

**优势**：

- 零训练、推理快、实现简单、可解释；
- 对干净印刷谱、少数固定字体非常有效；
- 容易加入领域先验（只匹配某个位置、某个角度、某个环宽）；
- 可作为候选生成与强约束的预处理。

**局限**：

- 对字体、缩放、旋转、抗锯齿、模糊、断笔、粘连敏感；
- 阈值/模板通常是在小规模 dev 上调出来的，换域容易失效；
- 单分数难以表达“形状对但上下文不对”的情况；
- 模板数量增长后维护成本高。

**OMR 证据**：早期 OMR 大量使用模板匹配与投影轮廓；Shatri & Fazekas 的综述把 Gocke 的模板匹配、Fujinaga 的投影轮廓列为常见方法 [R1]。AIAOMR 当前的实心/空心模板、休止模板都属于这一类。

**适用结论**：作为**候选生成**和**强领域先验**保留；不要指望通过增加模板/微调阈值解决所有空心或字体变化问题。

### 4.2 kNN（k-近邻）

**原理**：把样本表示成特征向量；对新样本找特征空间最近的 k 个训练样本，按距离加权投票。没有显式训练（lazy learning），但需要保存原型和定义距离。

**假设与数据**：特征空间的距离能反映类别差异；有少量带标签原型。对特征缩放、距离度量和原型选择非常敏感。

**优势**：

- 天然多分类、可增量加样本、无需反向传播；
- 少样本时是合理起点；
- 与模板匹配同源：模板匹配可视为使用人工原型的 1-NN；
- 可解释到“最近的几个样本”。

**局限**：

- raw pixel 上的 kNN 对缩放、旋转、抗锯齿不稳定；
- 类别极不平衡时，多数类邻居会淹没少数类；
- 高维/大量原型时推理退化；通常需要 PCA/特征选择/ANN 索引；
- 没有概率校准；4 个全音符原型不足以代表全音符分布。

**OMR 证据**：

- Gamera（2002）的主分类器是 **kNN + 遗传算法**：kNN 负责分类，遗传算法学特征权重 [R4]；
- 经典 OMR 比较研究中 kNN 常与 SVM 一起作为强基线 [R2][R3]；
- Rios-Vila 等（2022/2023）的 few-shot 工作用**自监督特征 + kNN**：先用无标签语料学表示，再用少量样本做最近邻分类，报告了少标注场景下优于同数据量监督基线 [R8][R9]。

**适用结论**：值得做“**特征空间中的 kNN / exemplar verifier**”，但**不应直接做 raw-pixel kNN**；必须先有归一化特征（几何、洞形、低维 HOG/自监督 embedding）。现代 kNN 的成败主要取决于特征，不是 k。

### 4.3 逻辑回归（Logistic Regression）

**原理**：对特征做线性组合 `z = w·x + b`，用 sigmoid 得到 `P(y=1|x)`；最小化二元交叉熵，加 L1/L2 正则。

**假设与数据**：线性可分（或经特征工程后近似线性）；需要标准化特征；对样本量要求低，适合作为可解释基线。

**优势**：

- 简单、稳定、训练快；小样本下不容易过拟合；
- 直接给概率，可按误报预算选阈值，便于校准；
- 权重正负/大小可解释；
- 推理只是一个点积 + sigmoid，C++ 部署成本极低。

**局限**：

- 只能学线性边界，非线性交互需要人工特征；
- 对特征尺度、共线性、异常值敏感；
- 没有自动特征学习；高维 HOG 需要强正则/降维；
- 类别不平衡需要 class weight。

**OMR 证据**：逻辑回归不是经典 OMR 符号分类的主流，但在现代“固定特征 + 浅层头”的 ensemble 中常作为元分类器/基线；Ferano 的 stacking 研究中 LR 元分类器表现最好 [R16]。

**适用结论**：**当前 AIAOMR 最短路径的第一基线**。用它验证“哪些特征有用”，再决定是否需要非线性模型。

### 4.4 线性 SVM

**原理**：最大化分类间隔；软间隔目标为 `min 1/2||w||² + C Σ ξ_i`，等价于 L2 正则 + hinge loss；只有支持向量决定边界。决策函数 `w·x+b` 不是概率。

**假设与数据**：特征尺度要标准化；`C` 控制间隔宽度与训练错误；适合小样本、较高维特征。

**优势**：

- 最大间隔通常带来较好的小样本泛化；HOG+SVM 是经典视觉检测组合；
- 对远离边界的正确样本不敏感，抗轻微噪声；
- 只存支持向量/权重，推理是点积；适合 C++。

**局限**：

- 不输出概率；需要 Platt scaling/验证集校准，或直接当 score 选阈值；
- 线性边界；非线性需要核或人工特征；
- 对 `C` 和特征尺度敏感；
- 标签噪声若落在间隔内，会影响边界。

**OMR 证据**：Rebelo 等的比较研究把 SVM 与 kNN、NN、HMM 放在同一数据上比较；后续综述将其概括为 SVM/kNN 表现较强，而 HMM/单隐层 NN 依符号类型波动 [R2][R3]。HOG+SVM 也在通用符号/文档识别中广泛使用。

**适用结论**：与 LR 并列的第一梯队；如果数据量小、特征维度较高（如低维 HOG），线性 SVM 可能比 LR 更稳。需要单独做阈值/概率校准。

### 4.5 随机森林（Random Forest）

**原理**：对训练集做 bootstrap 采样、每次分裂随机选特征子集，训练多棵决策树；分类时投票/平均。它是 bagging 集成，不是 boosting。

**假设与数据**：不需要特征缩放；能处理非线性、混合尺度、特征交互；需要比线性模型更多的标签才能稳定。

**优势**：

- 非线性、混合特征（连续几何 + 模板分 + 类别特征）友好；
- 比单棵树稳定，不易被单棵异常树带偏；
- 特征重要性、OOB 误差可做诊断；
- 并行训练，调参相对 GBDT 少；
- 对离群特征值较稳健。

**局限**：

- 49 个 hollow / 4 个 whole 这种规模很容易记住样本；
- 概率是树投票比例，通常需要校准；
- 模型树多时体积/推理成本高于线性模型；
- 高维稠密 HOG 上通常不如线性 SVM；轴对齐切分对旋转/平滑边界不友好；
- 解释性弱于 LR（不过特征重要性直观）。

**OMR 证据**：

- Lesiński & Jastrzębska（2015）在 OMR 类别不平衡问题上比较了随机森林、标准 SVM、代价敏感 SVM，并用 RF 做特征重要性筛选和 PCA [R14]；
- Barbosa & Santos（2022）比较 CNN 与 Random Forest/XGBoost 等集成方法识别音乐符号，CNN 在 HOMUS 上更强，RF/XGBoost 是传统集成对照 [R15]；
- Ferano（2023）的 stacking OMR 中 RF 是元分类器候选之一，最终最佳元分类器为 LR [R16]。

**适用结论**：可作为**挑战者**，不适合作为唯一模型；如果特征主要是 10–30 维几何/洞形/模板分，RF 是一个合理的非线性基线；但当前数据量下应强正则、浅树、类别加权、按单元留出验证。

### 4.6 小型 GBDT

**原理**：多棵浅决策树顺序拟合当前损失的负梯度（分类常用 log loss），加法模型 `F_m = F_{m-1} + η f_m`。分类时输出 sigmoid。

**优势**：

- 自动学非线性和特征交互，表格型数据常很强；
- 对特征尺度不敏感，可处理混合特征；
- 用浅树、小学习率、子采样/列采样可控制复杂度；
- 特征重要性/部分依赖可解释到一定程度。

**局限**：

- 小样本最容易过拟合；树数/深度/学习率/叶节点数都需调；
- 轴对齐阶梯边界，外推差；概率需校准；
- 推理要遍历多棵树；C++ 需导出树结构；
- OMR 中更多是 CNN 的对照/ensemble 成员，不是经典主分类器。

**OMR 证据**：Barbosa & Santos 将 XGBoost 与 RF 作为 ensemble 对照，CNN 在 HOMUS 上更优 [R15]；Ferano 把 RF/GBDT 类模型用作 stacking 元分类器候选 [R16]。目前没有充分证据表明小型 GBDT 在“少量孤立符号分类”上能稳定胜出线性 SVM。

**适用结论**：等候选级标签有数百个正例、跨单元验证稳定后再试；当前优先 LR/线性 SVM/kNN，GBDT 作为后期 challenger。

### 4.7 浅层神经网络 / MLP

**原理**：固定人工特征（矩、投影、HOG 等）→ 一个/少数隐藏层 → 类别输出。与 CNN 的差别是特征不是学出来的，而是人工设计的。

**OMR 证据（重要）**：Audiveris 5.x 的 glyph classifier 使用约 **110 维**特征（几何矩 + ART 矩，早期用 Hu 矩），映射到约 **120 个音乐符号形状**，网络只有**一个隐藏层**；5.11 加入 L2/Ridge 正则 [R5][R6]。这是“手工特征 + 浅层网络”的成熟生产例证。

**优势**：

- 比端到端 CNN 轻；训练数据/算力要求低；
- 能学特征间的非线性组合，强于纯线性模型；
- 可保留可解释的输入特征，模型文件相对小；
- 与现有 C++/OpenCV 管线集成成本中等。

**局限**：

- 特征设计仍是上限；对未见字体/退化的鲁棒性不如学特征的 CNN；
- 需要训练框架和超参；小样本仍可能过拟合；
- 概率需校准；神经网络权重不如 LR 系数直观。

**适用结论**：若 LR/SVM 在特征层面不够，可做“工程特征 + 浅层 MLP”的中间态；这是一个比 CNN 更贴近当前数据规模的升级，但必须先有候选级标签。

### 4.8 CNN / 深度视觉分类器

**原理**：卷积/池化/归一化堆叠，从图像像素直接学习局部特征与层次表示；全连接/全局池化输出类别。

**优势**：

- 学到的特征对字体、模糊、轻微位移/旋转更鲁棒；
- 在足够数据下，手写符号分类明显强于传统手工特征；
- 可直接做候选 patch 分类或端到端检测/序列。

**局限**：

- 数据 hunger；49 个 hollow、4 个 whole 远不足以从零训练；
- 域移（合成→真实扫描、印刷→手写、不同字体）会显著掉点；
- GPU/模型资产/ONNX 运行时/许可/可解释性/确定性成本；
- “分类器”只能处理 proposal 已送来的候选，不能修复 proposal 漏检；
- 训练/调参/复现的成本高于线性/树模型。

**OMR 证据**：

- HOMUS 的 15,200 个手写符号、32 类、100 位书写者 [R10]；Kheng 等（2024）报告 CNN 在 HOMUS 上 **96.95%** 测试准确率，并称相比早先约 86% 的基线有明显提升 [R11]；
- Audiveris 6.0 原型的 **Patch Classifier** 用 40×160 子图直接输出符号概率，模型约 90MB；但它**尚未集成进 OMR 引擎**，目前主要交互展示 [R7]；
- 2025 年 OMR 深度学习综述认为，约束场景下深度模型进步明显，但真实数据、一致评估仍是主要缺口 [R17]；
- 全页/钢琴谱的端到端 Transformer 仍处研究前沿 [R18][R21]。

**适用结论**：**不是当前 AIAOMR 的第一步**。如果中期有数千级候选标签、并且 LR/SVM/浅层 MLP 明显欠拟合，再考虑从头训练小 CNN；更现实的中间路线是冻结预训练特征 + 浅层头（下一节）。

### 4.9 自监督 / 预训练表征 + 浅层头

**原理**：先在大规模无标签/合成数据上学图像表示（自监督、预训练 CNN/Transformer），冻结或微调后接 kNN/逻辑回归/小 MLP。

**优势**：

- 大幅降低标注需求；few-shot 场景可接近监督训练；
- 可用 kNN/linear probe，训练阶段不需要大规模反向传播；
- 现代 OMR 的 few-shot kNN 实际上就是“自监督表示 + kNN” [R8][R9]。

**局限**：

- 表示学习/预训练仍有算力与数据成本；
- 预训练域与乐谱域可能不匹配；
- 模型资产/推理成本；依赖 ONNX/PyTorch；
- “冻结”并不等于完全无训练：仍需线性头/原型选择与校准。

**适用结论**：如果我们要利用“少量标签 + 大量无标签谱图”，这是比从零 CNN 更合理的方向；但它应排在 LR/SVM/kNN 手工特征之后，作为中期探索。

### 4.10 序列/结构化/端到端路线

它们不是“把单个符号分对”的分类器，而是替代部分或全部多阶段管线：

- **HMM**：在符号序列/语法上做约束；早期 OMR 常用，但比较研究中不如 SVM/kNN 稳定 [R2]；
- **CRNN + CTC**：输入灰度/彩色谱图，直接输出符号序列；Calvo-Zaragoza 等 2017/2018 的端到端神经 OMR 不再依赖显式二值化/分割 [R12][R13]；
- **目标检测**：Faster R-CNN、R-FCN、SSD、Deep Watershed 等检测符号/符头；手写符号上可到 mAP 80% 以上 [R19]；
- **全页 Transformer / 序列模型**：直接图到 MusicXML/ABC/`**kern`，例如 2025 全页钢琴谱工作、LEGATO、Transcoda 等 [R18][R21]。

**优势**：减少手工特征/多阶段误差传播；在数据充足时可超过传统管线。
**局限**：需要大量成对标注、GPU/存储；输出格式/评价不统一；黑盒、不可审计；对本项目这种“窄域 + 贝斯 TAB + 需要证据”的 C++ 管线，直接替换风险高；印刷/手写/真实扫描的域移依然存在。
**适用结论**：用于长期方向或“如果是全新、数据充足的产品”；不是当前 AIAOMR staff 子问题的第一选择。

### 4.11 其他/集成

- **决策树**：可解释、非线性，但方差高；通常作为 RF/GBDT 的基学习器。
- **k-means / 最小 Mahalanobis 距离 / RVM**：在 OMR 早期比较中出现过；适合无监督/距离型原型，但对尺度与分布假设敏感 [R14]。
- **AdaBoost/stacking/ensemble**：可提升弱分类器；代价是训练/推理复杂、解释性差，且小数据上容易过拟合；Ferano 的 stacking 研究中 LR 元分类器优于 RF 等候选 [R16]。

## 5. 横向对比

### 5.1 算法维度

下表的“数据需求/可解释性”为定性比较；“典型 OMR 用途”指文献/工程中出现的位置。

| 算法 | 数据需求 | 非线性/交互 | 概率输出 | 可解释性 | 特征/部署 | 典型 OMR 角色 |
|---|---|---|---|---|---|---|
| 模板匹配 | 无训练，需模板 | 无（相似度） | 相似度分数 | 高 | 图像 patch，快 | 候选生成/固定字形基线 |
| kNN | 少量原型 | 由距离决定 | 投票比例 | 中-高 | 需特征/原型，可增量 | Gamera、few-shot 分类 |
| 逻辑回归 | 少-中 | 仅人工特征 | 是 | 高 | 权重，极轻 | 可解释基线/概率校准 |
| 线性 SVM | 少-中 | 仅人工特征 | 否（需校准） | 中-高 | 权重，轻 | 小样本/high-dim 强基线 |
| 随机森林 | 中 | 是 | 投票，需校准 | 中 | 多树，较大 | 不平衡/O混合特征对照 |
| 小型 GBDT | 中-较多 | 是 | 可校准 | 中 | 多树，较复杂 | 集成/表格 challenger |
| 浅层 MLP | 中 | 是 | 是（需校准） | 中 | 权重，轻量 | Audiveris glyph classifier |
| CNN | 多 | 是（自动特征） | 是（需校准） | 低-中 | 模型/GPU | HOMUS、端到端/检测 |
| 自监督+头部 | 少标签+无标签预训练 | 是 | 取决于头 | 低-中 | 预训练模型/ONNX | few-shot kNN/linear probe |
| HMM/CRNN/Transformer | 多（序列标注） | 是 | 序列概率 | 低 | 框架/GPU | 序列重建/端到端 |

### 5.2 场景 × 算法

| 场景 | 推荐 | 备选 | 不建议 |
|---|---|---|---|
| 干净印刷谱、固定字体、少量标签 | 模板；LR/线性 SVM；kNN | 浅层 MLP | 从零 CNN |
| 退化/手机/视频帧 | 强特征+线性 SVM；自监督+头；CNN（数据足够） | RF | raw-pixel kNN/单一阈值 |
| 手写符号、有 HOMUS 级数据 | CNN；自监督+线性/kNN | SVM/HOG；RF/GBDT | 纯模板 |
| 只有几十个正例（如当前 hollow） | LR；线性 SVM；kNN（低维特征） | RF（强正则） | 复杂 GBDT/大 CNN |
| 类别极不平衡、稀有全音符 | 分族训练；类别加权；原型/阈值 | 代价敏感 SVM/RF | 合并 hollow 类、只看 accuracy |
| 符干/横梁/附点/slur/slide | 几何/拓扑算法 | 几何+上下文 | 强行上分类器 |
| 页面级序列/复杂钢琴谱、数据充足 | 检测器/CRNN/Transformer | 分割+分类+规则 | 单符号分类器硬拼 |
| 需要审计/确定性/纯 CPU | 模板+LR/SVM/浅层 MLP | RF/小型树导出 | 不可追踪的大模型 |

## 6. OMR 证据回顾：能说什么、不能说什么

### 6.1 可说的

- **经典 OMR 的固定字形分类长期是“模板/kNN/SVM/浅层 NN”并存的**；不同符号类型的最佳方法不同 [R2][R3]。
- **kNN 有真实历史与工程先例**：Gamera 的 kNN+GA 是完整系统的主分类器 [R4]；现代 few-shot 则用自监督特征 + kNN [R8][R9]。
- **浅层固定特征网络可产品化**：Audiveris 的 ART 矩 + 单隐层结构已经长期用于生产 [R5][R6]；“介于模板和神经网络之间”不是空想。
- **深度模型在手写符号分类上很强**：HOMUS 上 CNN 报告约 96.95% [R11]；但这是孤立符号、离线图像、特定数据划分，不等于整页 OMR 准确率。
- **端到端/序列模型正在替代部分多阶段管线**：CRNN/CTC、目标检测、全页 Transformer 都有研究；但它们需要更多数据和评估基础设施 [R12][R13][R17][R18]。
- **RF/GBDT 在 OMR 中确有研究**：尤其是不平衡分类与 ensemble 对比 [R14][R15][R16]；但目前它们更多是 baseline/challenger，不是经典 OMR 默认。

### 6.2 不能直接说的

- “CNN 比 RF 好，所以 CNN 一定比 RF 好”不成立：数据规模、特征、任务、指标不同；
- “HOMUS 96.95% = OMR 96.95%”：HOMUS 是孤立手写符号，不含整页布局、谱线、声部、时值重建；
- “SVM 一定比 LR 强”：线性模型差距主要来自特征和正则；在概率、解释性上 LR 有独立价值；
- “kNN 是很弱的老方法”：现代 kNN + 好特征是 few-shot 的强基线；但 raw-pixel kNN 很弱；
- “随机森林/GBDT 能自动解决一切”：OMR 的样本规模、类别不平衡与域移使树集成很容易过拟合；
- “AIAOMR 当前 1894/1894 就说明 staff 识别已泛化”：truth 只覆盖 5/10 单元、部分小节，匹配口径只按 y；详见 §7。

### 6.3 公开结果的不可比性

- 经典研究常用自制/实拍/合成乐谱；HOMUS 是手写孤立符号；PrIMuS/Camera-PrIMuS 是单声部合成谱；MUSCIMA++ 是手写整页；DeepScores 是大规模印刷符号检测。数据集、类别集、预切分程度都不同。
- 指标各不相同：符号 accuracy、F1、SER、mAP、MusicXML 有效率；是否允许人工修正、是否只评符号级、是否统计拒识/弃权，都会改变结果。
- Shatri & Fazekas 指出 OMR 各阶段缺少标准输入输出和统一评价 [R1]；2025 年深度学习综述也把一致评估、真实扫描数据列为开放问题 [R17]。

## 7. 对 AIAOMR 的分析与建议

### 7.1 当前基线

本仓库当前的事实（撰写报告时的本地测量，不是公开基准）：

- 没有独立训练的分类器；符头是模板 NCC + 几何门，临时记号/休止部分模板，符干/横梁/附点/slur/slide 走几何；
- 5 个有 staff truth 的单元：符头 **1894/1894**、hollow **49/49**、truth 小节内 extra head 0；但 truth 只覆盖 5/10 单元，只覆盖 **1894/5090（约 37%）** 的检出符头；`old_man_and_sea` truth 只覆盖 17/58 小节；
- 当前检出 **131 个 hollow**，其中 49 个在 truth 覆盖内；其余 **82 个没有 truth**；truth hollow 中 **45 个是二分（HollowSmall）、4 个是全音符（HollowLarge）**；
- 之前的阈值 sweep 显示 `kHollowNccMin=0.55` 是一个悬崖：0.60 丢 2 个 gallery 二分，0.65 丢 13 个二分 + 1 个全音符；0.50 多 2 个假 hollow；
- 当前 staff 阶段约 0.115s/页（到 measure 约 0.62s/页，不含 dump），纯 CPU；这给轻量 verifier 留下了充足的计算预算。

### 7.2 分类器预算应放在哪里

| 符号 | 当前方法 | 建议 |
|---|---|---|
| 符头（实心/HollowSmall/HollowLarge） | 模板 + 几何门 | **优先学习 verifier**；按模板族分别建模；输出 group；分族指标 |
| 临时记号 | 模板+上下文 | 可做轻量 verifier；类别少，模板可能已够 |
| 休止（quarter/8th/16th/32nd） | 模板 | 可复用候选复核；whole/half 仍是线位矩形，不要分类器化 |
| 符尾 | 连通块+ bay 数+钩切分 | 当前几何；换字体后再考虑模板/小 verifier，不急 |
| 谱号/拍号/调号/印刷号（skeleton） | 模板/规则 | 属于固定字形；如需，可纳入同一 verifier 框架 |
| 符干/横梁/附点/slur/tie/slide | 几何/拓扑 | **保持几何**；不要加分类器；当前横梁刚重写为约 743 行，比旧实现少 39% |

### 7.3 推荐路线（按顺序）

1. **先补数据，不先选模型。** 导出候选级样本：正/负、solid/hollow_small/hollow_large、来源单元、特征；在 `staff.json`/trace 里写入模板族；按单元/页留出；人工确认 82 个无 truth 的 hollow 及难负样本。没有候选级标签，任何学习器都无法可靠评估。
2. **第一层：LR / 线性 SVM / kNN（低维特征）**。特征建议：raw NCC、WZNCC、coverage、hole ratio、最大洞 aspect/circularity、ring white、solidity、ink_fraction、angle、width/height、模板族/`is_whole`、上下文（距谱线、重叠符干/梁）。先用 LR 看权重和概率，再用线性 SVM 看间隔，再试 kNN（原型）。
3. **第二层：RF / 小 GBDT / 浅层 MLP 作为 challenger**。只在第一层明显欠拟合时上；要求浅树/强正则/类别加权；GBDT 需要更多数据；MLP 可模仿 Audiveris 的“固定矩/几何特征 + 单隐层”。
4. **第三层：自监督或预训练特征 + 线性/kNN**。如果有大量无标签谱图，这比从零训练 CNN 更符合数据规模；需要模型资产/推理栈评估。
5. **最后才考虑 CNN/端到端**。至少要有数千级候选标签、独立域验证；否则很可能只记住 49 个 hollow 或 4 个 whole。

### 7.4 具体约束

- **分族**：hollow 不能用单一 0.55/单一二分类器笼统处理；HollowSmall（二分）和 HollowLarge（全音符）形状/回退路径不同，应分别评估 recall、假阳性与阈值；全音符只有 4 个 truth，先共享特征 + `is_whole`，不要单独训复杂模型。
- **不平衡**：hollow 远少于候选负样本；必须 class weight、按族采样、报告 PR-AUC 与固定误报预算的 recall；不要只看 accuracy。
- **评价**：同时看分族 hollow recall、false hollow 数、head recall/extra、下游时值/符干/符梁计数、C3 扰动；符号级准确率不等于 OMR 页面级结果。
- **部署**：当前产品链是 C++20 + OpenCV、无 Python 运行时；LR/线性 SVM 只存权重；RF/GBDT 导出树；CNN 需要 ONNX/模型文件/可能的 GPU。优先保持纯 CPU、确定性、可审计。
- **不做什么**：
  - 不用 raw-pixel kNN 替代特征设计；
  - 不为符干/横梁/附点/slur/slide 加分类器；
  - 不用 49 个 hollow 训练大 CNN；
  - 不把 HOMUS 的 96.95% 直接当成本项目预期；
  - 不把 RF/GBDT 当作“自动处理不平衡”的银弹。

## 8. 结论

OMR 分类算法的主线并不是“某个模型一统天下”，而是四层分工：

1. **固定字形**：模板/kNN/SVM/浅层 MLP/CNN 都有位置，选择取决于标签量与域；
2. **候选复核**：轻量学习器（LR/SVM/kNN）通常比复杂模型更适合当前数据；
3. **结构几何**：符干、横梁、附点、slur/tie、slide 应走数学模型；
4. **序列/语义**：HMM、CRNN/CTC、检测器和端到端 Transformer 处理的是重建，不是单符号分类。

对 AIAOMR，现有模板+几何体系是正确的骨干；下一步应把“学习器的预算”集中在**符头（尤其二分/全音符分族）与候选复核**，先补候选级标签，再按 LR → 线性 SVM/kNN → RF/MLP → 自监督/CNN 的阶梯走。**没有数据时不要先选模型；没有分族时不要先谈 hollow 准确率。**

---

## 参考文献

- [R1] Shatri, E., & Fazekas, G. (2020). *Optical Music Recognition: State of the Art and Major Challenges*. arXiv:2006.07885. https://arxiv.org/html/2006.07885
- [R2] Rebelo, A., Fujinaga, I., Paszkiewicz, F., Marçal, A. R. S., Guedes, C., & Cardoso, J. S. (2012). *Optical music recognition: state-of-the-art and open issues*. International Journal of Multimedia Information Retrieval. https://dblp.org/rec/journals/ijmir/RebeloFPMGC12.html
- [R3] Rebelo, A., Capela, G., & Cardoso, J. S. (2010). *Optical recognition of music symbols: A comparative study*. IJDAR. https://dl.acm.org/doi/10.1007/s10032-009-0100-1
- [R4] Droettboom, M., Fujinaga, I., & MacMillan, K. (2002). *Gamera: Optical music recognition in a new shell*. ICMC. http://www.music.mcgill.ca/~ich/research/icmc02/icmc2002.gamera.pdf
- [R5] Audiveris. *6x Presentation: Glyph classifier / Patch Classifier*. https://github.com/Audiveris/audiveris/wiki/6x-Presentation/1060f6fa62777ec6f3349669ca24837f0f7a0263
- [R6] Audiveris. *Updates (5.11): L2 regularization in glyph classifier*. https://audiveris.github.io/audiveris/_pages/reference/updates/
- [R7] Audiveris. *6x Running: Patch classifier not yet integrated in OMR engine*. https://github.com/Audiveris/audiveris/wiki/6x-Running
- [R8] Rios-Vila, A., Alfaro-Contreras, M., Valero-Mas, J. J., & Calvo-Zaragoza, J. (2022). *Few-Shot Music Symbol Classification via Self-Supervised Learning and Nearest Neighbor*. ICPR 2022. https://dl.acm.org/doi/abs/10.1007/978-3-031-37731-0_8
- [R9] Rios-Vila, A., et al. (2023). *Few-shot symbol classification via self-supervised learning and nearest neighbor*. Pattern Recognition Letters. https://www.sciencedirect.com/science/article/pii/S016786552300020X
- [R10] Calvo-Zaragoza, J., & Oncina, J. (2014). *Recognition of Pen-Based Music Notation: The HOMUS Dataset*. ICPR 2014. https://dl.acm.org/doi/10.1109/ICPR.2014.524
- [R11] Kheng, E. H., Liew, C. P., Lan, T., & Tan, K. G. (2024). *Advancing Handwritten Musical Notation Recognition Using Deep Learning: A CNN-Based Approach with Improved Accuracy*. IJRAI. https://doi.org/10.1142/S0218001424520074
- [R12] Calvo-Zaragoza, J., & Rizo, D. (2018). *End-to-End Neural Optical Music Recognition of Monophonic Scores*. Applied Sciences 8(4), 606. https://www.mdpi.com/2076-3417/8/4/606
- [R13] Calvo-Zaragoza, J., Valero-Mas, J. J., & Pertusa, A. (2017). *End-to-End Optical Music Recognition Using Neural Networks*. ISMIR. https://zenodo.org/records/1418333
- [R14] Lesiński, W., & Jastrzębska, A. (2015). *Optical Music Recognition: Standard and Cost-Sensitive Learning with Imbalanced Data*. CISIM. https://link.springer.com/chapter/10.1007/978-3-319-24369-6_51
- [R15] Barbosa, J. A., & dos Santos, E. B. (2022). *Convolutional Neural Networks and Ensemble Methods to Identify Musical Elements in Optical Music Recognition*. REIC. https://journals-sol.sbc.org.br/index.php/reic/article/download/2761/2160
- [R16] Ferano, F. C. A. (2023). *Stacking ensemble learning for optical music recognition*. https://zenodo.org/records/8142569
- [R17] Castellanos, F. J., Gallego, A. J., & Fujinaga, I. (2025). *Deep Learning for Optical Music Recognition: A Review*. TechRxiv. https://www.techrxiv.org/doi/full/10.36227/techrxiv.174077177.78767136/v1
- [R18] *End-to-End Full-Page Optical Music Recognition for Pianoform Sheet Music* (2025). IJCV. https://link.springer.com/article/10.1007/s11263-025-02654-6 ; arXiv:2405.12105
- [R19] Pacha, A. (2019). *Self-learning optical music recognition*. PhD thesis, TU Wien. https://repositum.tuwien.at/bitstream/20.500.12708/8627/2/Pacha%20Alexander%20-%202019%20-%20Self-learning%20optical%20music%20recognition.pdf
- [R20] Calvo-Zaragoza, J., Hajič, J., & Pacha, A. (2020). *Understanding Optical Music Recognition*. ACM Computing Surveys. https://dl.acm.org/doi/fullHtml/10.1145/3397499
- [R21] Dratschuk, D., & Swoboda, P. (2026). *Transcoda: End-to-End Zero-Shot Optical Music Recognition via Data-Centric Synthetic Training*. https://github.com/btrkeks/transcoda ; https://ar5iv.labs.arxiv.org/html/2605.10835

> 说明：本报告的“AIAOMR 当前数据”来自本仓库的本地 dev 测量，不是公开评测；引用论文中的准确率仅用于说明方法趋势，不能直接外推为本项目预期。
