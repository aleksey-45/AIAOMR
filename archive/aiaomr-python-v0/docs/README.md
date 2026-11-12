# 文档索引

仓库文档按用途分四类。**规范只有一份**：`docs/spec-v3.md`；与它冲突时以规范为准。

## 规范与现状（先读这两份）

| 文档 | 用途 |
|---|---|
| [`spec-v3.md`](spec-v3.md) | 唯一权威规范：四层结构、错误码、参数表、事件流、验收口径 |
| [`current-state.md`](current-state.md) | 现状与缺口（人工审核入口）：能力、已知问题、实测数字、更新日志 |

## 方案、计划与审计

| 文档 | 用途 |
|---|---|
| [`plan-v3.md`](plan-v3.md) | 方案与取舍（为什么这么设计、放弃了什么） |
| [`superpowers/plans/2026-11-08-aiaomr-v3-machine-first.md`](superpowers/plans/2026-11-08-aiaomr-v3-machine-first.md) | **当前轮次计划**：机器主判（路由/最终化/骨架/符号族）+ AI 决策层（整合/纠错/路由），T0–T8 |
| [`plan-measure-score.md`](plan-measure-score.md) | 设计稿：小节从"通过/不通过"改成分档打分（未实现） |
| [`superpowers/plans/`](superpowers/plans/) | 实施计划（状态表见 [plans/README.md](superpowers/plans/README.md)） |
| [`structure-review.md`](structure-review.md) | 代码结构审计：该拆/该并/命名/二级目录（2026-10-28，报告非规范） |
| [`code-review-2026-11-10.md`](code-review-2026-11-10.md) | 代码审查：冗余代码/结构/错误注释（2026-11-10，报告非规范；含修复顺序） |
| [`quality-audit-2026-11-10.md`](quality-audit-2026-11-10.md) | 测试与语法质量审计：冗余测试/测试坏味道/非地道语法/规范对照（2026-11-10，只读报告） |
| [`detectors.md`](detectors.md) | **检测器判据与调参值明细**（spec §5.2 的唯一明细表）：判据/值/出处/来源/回归样本 |
| [`threshold-audit.md`](threshold-audit.md) | 阈值与像素常量审计（R-03 口径；调参明细已迁入 detectors.md） |

## 设计与实测专题

| 文档 | 用途 |
|---|---|
| [`staff-pitch.md`](staff-pitch.md) | 五线谱音高层实测（R-12/R-13、SP-01..SP-08） |
| [`staff-rhythm.md`](staff-rhythm.md) | 五线谱小节内节奏实测（R-15..R-21、SP-09..SP-13） |
| [`stem-flag-matching.md`](stem-flag-matching.md) | 符干/符尾匹配调研 |
| [`template-matching.md`](template-matching.md) | 符头模板匹配调研与实测（一次性实验，脚本在 `scripts/template_spike.py`） |
| [`jianpu-tab.md`](jianpu-tab.md) | 简谱 / TAB 输入形态的调研笔记 |

## 历史与复现

| 文档 | 用途 |
|---|---|
| [`p0-results.md`](p0-results.md) | P0 实测（1.6 MP、thinking 关、单系统整图） |
| [`p1-report.md`](p1-report.md) | P1 交付与实测报告 |
| [`legacy/README.md`](../legacy/README.md) | 已废弃的几何读谱层：为什么废弃、如何复活 |

> 结构/性能审计的原始报告在 `out/analysis/`（`out/` 不入库，属本地审计产物）。
