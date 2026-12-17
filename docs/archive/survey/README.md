# 旧版框架审计索引（Python v0）

详细调研与架构提案见 [`../survey.md`](survey.md)；简版架构纲要见 [`../outline.md`](../../architecture/outline.md)。

审计对象：`archive/aiaomr-python-v0/`（git `2d9dfb0`，2026-11-12 归档）。该目录只保留在本地、
不入库（`.gitignore` 已排除 `archive/`），报告里的 archive 路径与链接仅作历史记录。
方法：只读代码 + 文档 + 测试清单；未修改旧代码，未跑全量 pytest。

| 编号 | 报告 | 覆盖范围 | 主要产出 |
|---|---|---|---|
| 01 | [01-runtime-core-cli.md](01-runtime-core-cli.md) | `kernel/`、`events/`、`cli/`、`eval/`、配置、错误码、事件、缓存/幂等、成本账本 | C-01…C-14；事件契约漂移 14 条；C++ 门禁等价方案 |
| 02 | [02-locate-cv.md](02-locate-cv.md) | `score/locate/**`、`score/class5/**`、`preprofile`、几何证据链 | L-01…L-20；坐标/隐式 hints 契约；OpenCV 移植陷阱；6 个移植里程碑 |
| 03 | [03-music-structure.md](03-music-structure.md) | `score/staff|structure|verify|assemble`、finalize/integrate、装配 | M-01…M-16；A1–A12 实现矩阵；音符三重真相；结构打分接线真相 |
| 04 | [04-ai-measure-write.md](04-ai-measure-write.md) | `providers/`、`measure/`、`writers/`、route/correction、GP5 | A-01…A-16；provider 契约；缓存/漏账/提示词双源；GP5 sidecar 协议 |
| 05 | [05-quality-corpus.md](05-quality-corpus.md) | `tests/`、`corpus/`、`tools/`、CI、质量门禁、文档漂移 | Q-01…Q-14；876 用例实测分布；语料半自包含；C++ 测试策略 |

## 使用方式

- 详细调研 [`../survey.md`](survey.md) 的问题编号直接引用本目录报告（如 `L-01`、`C-02`、`A-01`）。
- 每个报告的"旧文档与代码不一致"一节是重写时的**事实校正表**；引用旧规范前先查该表。
- 报告中的准确率/耗时除标注"实测"外，均为旧版文档口径，未在本次审计中复算；不得直接当作新仓库回归门。

## 审计共同结论

1. 旧版**对外契约**（IR v3、NDJSON 事件、CLI/退出码、成本口径）是可继承资产，**内部结构**不可照搬。
2. 最大的技术债不是 Python，而是**隐式契约**：`hints: dict`、`RunContext` 动态属性、三套缓存键、手写 prompt 与 schema 双源。
3. 最大的工程风险是**验证资产不完整**：class-3 四曲只有 truth 没有图片，端到端 golden 缺失，语料门无执行者。
4. 最大的移植风险是**确定性**：OpenCV 版本差异、浮点舍入、容器顺序、对象身份当键。
