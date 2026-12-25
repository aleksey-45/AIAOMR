# 2026-12-14 架构/算法审计证据与工作底稿

本目录是 2026-12-14 审计的**工作底稿/证据**，不是主报告。结论与建议以三份主文档为准：

- 架构审计：[../20261214_architecture_audit.md](../20261214_architecture_audit.md)
- 算法与泛化审计：[../20261214_algorithm_audit.md](../20261214_algorithm_audit.md)
- 整理与去过拟合计划：[../../plan/20261214_architecture_algorithm_plan.md](../../plan/20261214_architecture_algorithm_plan.md)

## 文件地图

| 文件 | 内容 | 备注 |
|---|---|---|
| `evidence_ledger.md` | lead 维护的证据台账：快照、已确认事实、指标、主线 | 已按独立复核修正；与主报告冲突时以源码/复核为准 |
| `verification.md` | 独立复核（12 条 Top 风险的 confirmed/conditional/false-positive + 展开） | 推翻/降级/纠正了部分原始审计结论，主报告已吸收 |
| `report_review.md` | 三件套独立审稿与事实核查（阻断级/应修正/可选建议） | 其阻断项已由 lead 修订；保留审稿记录 |
| `layer_purify.md` | purify 层全量只读审计 | 工作底稿；部分条目未必经独立复核 |
| `layer_skeleton.md` | skeleton 层全量只读审计 | 同上 |
| `layer_measure.md` | measure 层全量只读审计 | 同上 |
| `layer_writers.md` | writers 层全量只读审计 | 同上 |
| `layer_cli_recognition_python.md` | CLI/recognition/common/Python/tools 全量只读审计 | 同上 |
| `cross_cutting.md` | 横切架构/耦合/可读性/工具审计 | 同上 |
| `metrics.md` | 算法代码规模、浮点/常量/样本引用统计及定义 | 脚本在 `build/tmp/audit/scripts/scan_metrics.py` |
| `check_results.md` | 检查脚本、CLI 探针与关键实跑的真实输出 | 探针原始产物在 `build/tmp/audit/probes/` |

## 目录约定

- **主报告**（可引用、面向维护者）：`docs/archive/review/20261214_{architecture,algorithm}_audit.md`。
- **工作底稿/证据**（本目录）：原始审计、台账、复核、指标、工具输出；允许包含未独立核实的细节，引用时回到源码/主报告。
- **计划**：`docs/archive/plan/20261214_architecture_algorithm_plan.md`。
- **探针与一次性脚本**（generated，不入文档）：`build/tmp/audit/probes/{lead,verify,cli}/`、`build/tmp/audit/scripts/`；不进入版本库。探针可保留/清理；**旧探针脚本/输出中仍有迁移前的 `build/tmp/audit/verify`、`build/tmp/audit/skel_gallery` 路径，仅作证据；复跑需按 `probes/` 当前路径或 `build/tmp/audit/probes/README.md` 的映射调整**。
- **代码/文档目录建议**：见计划文档“目录与产物整理”一章；本目录只归档本次审计产物。

## 方法与边界

- 审计对象：C++ 五层流水线 + common + CLI + Python 评估/工具链；快照 `HEAD=e8d9a1b` + 11 个未提交修改文件；行号均为当前工作区。
- 事实强度：**已确认** = 源码回读或实跑/探针可复现；**条件/待验证** = 路径成立但触发频度或归因未完全实测；**工作底稿**中的独立层审计包含未复核推断，主报告已尽量降级/限定。
- 未执行：全量构建、`ctest`、完整 `run_assessment.py` 全链路、真实 VLM/网络。性能收益除 kletka 单次基线外均为预期，需 A/B。
- 原始审计最初写在 `build/tmp/audit/`，归档时移入本目录；探针/脚本移入 `build/tmp/audit/{probes,scripts}/`。本次未改业务代码、`outline`、`survey`、`assessment/` 语料；未 commit/push。
