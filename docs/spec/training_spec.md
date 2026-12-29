# 模型训练规范（已迁移至研究仓）

所有离线训练规范、研究计划/论文 outline、训练代码与文献已迁至同级研究/训练仓库：

- 本地路径：同级目录 `AIAOMR-research`
- 仓库：`AIAOMR-research`（产品仓 `AIAOMR` 的同期配套仓；当前尚未配置远端）
- 训练规范：`AIAOMR-research/docs/spec/training_spec.md`
- 产品 ↔ 研究最小契约：`AIAOMR-research/docs/contracts/product-research.md`

本文件仅保留产品仓的迁移指针，避免旧链接失效。

产品仓只保留：

- C++ 六层运行链与测试；
- 显式 glyph/evidence 导出契约（待实现；不是隐藏 env 钩子）；
- 最终选中模型的 C++ 推理与嵌入权重（待接入）；
- 产品侧评估/基准证据（`docs/research/omr_benchmark`、`omr_case_studies`、`figures/blsme` 等）。

训练代码、数据、标签、split、负样本挖掘、实验与论文不在产品仓；产品运行时仍为纯 C++，不依赖 Python/sklearn。
