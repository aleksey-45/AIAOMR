# 模型训练规范（所有离线训练任务）

状态：设计稿（2026-12-29，代码基线 `819a5362`），未改产品代码。适用于所有用数据拟合/更新识别模型的任务（印刷数字、休止符、谱号等）；具体任务的输入、特征、类别、画布/超参由 `tools/training/<task>/README.md` 或独立任务 spec 定义，本 spec 只定共同口径。

## 1. 目标与约束

- 产品运行链纯 C++：推理、特征/权重嵌入、确定性、固定累加顺序；不依赖 Python、sklearn、OpenCV ml 或运行时模型文件。
- 训练是 dev-only（`.venv`/Python 等）；原始数据、模型文件、实验产物不进产品，也不入库。
- 训练须可复现、可审计、无评估泄漏；新模型须证明优于旧路径且不破坏端到端与性能。
- 不自动训练/在线更新；不因“更复杂”换模型：先用简单可解释模型（如线性 SVM/模板统计），重模型须单独论证。

## 2. 位置

| 内容 | 位置 |
|---|---|
| 运行时公共模型（≥2 层消费） | `include/aiaomr/common/glyph_match/<model>.hpp`、`src/common/glyph_match/<model>.cpp`、同目录生成的 `<model>_weights.inc` |
| 单层专用模型 | 该层 public API + 源码目录（不强制 common） |
| 训练代码/任务 | `tools/training/common/`（切分/CV/校准/导出/`--check`/特征 parity）；`tools/training/<task>/`（`README.md`、`extract.py`、`labels/`、`split.json`、`train.py`、`export.py`、`model_manifest.json`） |
| 原始数据/特征/模型/CV/日志/图 | `build/tmp/training/<task>/`（忽略） |
| 生成权重 | 跟运行时 cpp 同目录，私有、提交、勿手改；文件头写 model/feature 版本与来源 |
| 文档 | 本 spec；任务说明/指标在 `tools/training/<task>/README.md` 与 `docs/reports/`；模块契约/架构更新 `docs/architecture/`；待办 `docs/plan/20261217_remaining_items.md` |

- 权重/推理放哪由消费者决定：多消费者→`common`；单消费者→该层。禁止层内复制同一权重或跨层 include 内部头。
- 不提交书页裁片、字体文件、V 帧、二进制训练模型；只提交脚本、标签/切分/清单、生成权重、报告。数据由 assessment 图像+truth+标签+SVG/合成脚本确定性重建；manifest 记 unit/page/cell/bbox、图像/truth 哈希、抽取/特征版本、种子、软件版本。
- 旧 `tools/font_*` 等保留原位；新训练统一进 `tools/training/`，旧工具按需迁移或引用。

## 3. 数据与切分

- 标签来自 truth 或人工复核；禁止用旧模型预测当标签；对齐歧义/破损样本不进训练；每样本带来源 id。
- 按 unit/page 分组；永久保留 holdout；assessment 语料如参与训练必须显式划出 train/val/test，不能既训练又在全量上宣称泛化。多任务共用 holdout 规则。
- V 类本地语料不入库；可作可选训练或外部测试，manifest 注明是否使用。字体/外部数据只记来源与哈希。
- 负样本/拒认类：只用真实候选分布中形状可分的样本；上下文（原尺寸/面积/宽高/位置/并块/弦线）可拒的负样本不交给分类器；不得把难正样本标为负；X/拍号等若任务排除，不进类别与训练。
- 增强仅训练折：小位移/缩放/旋转/剪切/粗细/模糊/噪声，保持标签；禁止翻转/大角度旋转等改变类别的增强；合成/辅助数据单独报告。

## 4. 特征、模型与拒认

- 任务定义固定输入（mask/灰度/上下文）与预处理，训练与运行时必须逐位一致；特征版本化并在 manifest 记录。
- 默认先简单模型（如线性 SVM/模板统计）；重模型（RBF/大支持向量/大权重）须明确体积/推理成本并经评审。权重优先量化/紧凑表示，设大小预算。
- 保留 abstain：模型输出需校准 score 与 margin（或等价）；阈值按验证集 measured 分布和目标精度定，登记 calibration registry；禁止沿用旧模型阈值或凭经验改；拒认类不是 abstain 的替代。
- 若模型/上下文不能区分某类负样本，先修候选几何或归 abstain，不硬训；位置敏感特征需增强+分组验证防对齐/风格过拟合。
- 任务范围外符号（如首个任务中的拍号/X）保持既有路径，不混入类别/指标。

## 5. 导出与验证

- `export.py` 生成权重 + `model_manifest.json`；`--check` 校验提交权重与 manifest 一致。manifest 至少：model/feature/版本、输入规格、类别顺序、超参/校准、split/数据/truth 哈希、各来源指标（accepted precision、abstain、混淆）、软件版本、权重 SHA256。
- 特征/推理单源：C++ 实现 + Python 训练镜像，用固定 mask→期望输出的 parity/golden 测试锁住；禁止 Python 重写候选分割（候选导出调用层内同一代码）。
- 测试：C++ 推理/归一化/拒认单测；`export.py --check`；改动后 8 套件 + pytest + health 7/7 + `git diff --check`；新 C++ 文件登记 `tools/file_size_tiers.py`；阈值变化重建 calibration registry。
- 验收：grouped holdout 上 accepted precision 不降、abstain 不明显增、目标指标改善/不回归；端到端对应层/评估门 + 同窗性能不回归；不偷改 truth/判定/阈值。按 unit 留出报告并记录未验证项。

## 6. 生命周期与收尾

1. 立项：写 `tools/training/<task>/README.md` 与 `split.json`，确认数据/标签/holdout 和验收指标（未定不训练）。
2. 基线：量出现有模型错误、候选分布、负样本可分性；再选特征/模型。
3. 数据抽取→人工标签/复核→分组 CV/校准→特征/模型消融（不看测试集调参）。
4. 导出权重+manifest；C++ 接入并保留旧路径做 A/B；端到端验证。
5. 通过后删除旧模型/模板副本与死路径，更新 spec/registry/架构/计划；按 `docs/archive/README.md` 归档已完成旧计划/过时报告，历史正文不改。
6. 以后其他任务按同一结构新增 `tools/training/<task>/`，共享 `tools/training/common/`；运行时位置按消费者数量决定。

首个任务（印刷数字：除拍号外的印刷数字）的输入/类别/排除项/迁移在 `tools/training/printed_digits/README.md` 与报告中定义；本 spec 约束其方法与位置。
