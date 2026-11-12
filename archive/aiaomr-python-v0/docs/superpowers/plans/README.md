# 实施计划索引

计划文件保留原始内容（勾选框是当时状态，**进度以 git log 与 `docs/current-state.md` 为准**）。
新计划按日期命名放本目录；已完成的计划不删，只在这里标状态。

| 计划 | 日期 | 状态 |
|---|---|---|
| [console](2026-10-18-aiaomr-v3-console.md) | 2026-10-18 | 已执行（P0+P1 主体；任务 0–15） |
| [p2](2026-10-18-aiaomr-v3-p2.md) | 2026-10-18 | 部分执行（P2 剩余项见 current-state §11） |
| [p2-heads](2026-10-18-aiaomr-v3-p2-heads.md) | 2026-10-18 | 已执行（符头几何候选 R-12） |
| [staff-rhythm](2026-10-23-aiaomr-v3-staff-rhythm.md) | 2026-10-23 | 已执行（R-15..R-21、SP-09..SP-13） |
| [rhythm-review](2026-10-23-aiaomr-v3-rhythm-review.md) | 2026-10-23 | 已执行（AD-06..AD-08 实验线） |
| [p0-perf](2026-10-27-aiaomr-v3-p0-perf.md) | 2026-10-27 | 已执行（第一批性能） |
| [p0b-perf](2026-10-27-aiaomr-v3-p0b-perf.md) | 2026-10-27 | 已执行（第二批性能） |
| [p0c-perf](2026-10-27-aiaomr-v3-p0c-perf.md) | 2026-10-27 | 已执行（第三批；B1 未达串行目标，偏差见计划末尾） |
| [simplify](2026-11-07-aiaomr-v3-simplify.md) | 2026-11-07 | 部分执行（T1/T3/T4 完成；T2 因 2/3 钩样本缺失回退未接线） |
| [machine-first](2026-11-08-aiaomr-v3-machine-first.md) | 2026-11-08 | 已执行（T0–T8；真实 key 的 correction 端到端与 pre-locate 路由/deskew 为后续项） |
| [interfaces](2026-11-08-aiaomr-v3-interfaces.md) | 2026-11-08 | 已执行（回放 fixture / correction-2 / pre-locate 路由 / delivery 阈值） |
| [measure-numbers](2026-11-08-aiaomr-v3-measure-numbers.md) | 2026-11-08 | 已执行（M1–M5；四曲 16 sha 全等、打上花火页1 IR 36→51、真实 key 验收；m26/m28 节奏问题与 class-5 视频为后续） |
| [hanabi-page1-rhythm](2026-11-08-aiaomr-v3-hanabi-page1-rhythm.md) | 2026-11-08 | 已执行（短第二梁回收修复；花火页1 离线/真实 key 全绿：alignment 51/51、string_fret 88/88、audit bar=0；四曲 16 sha 全等） |
| [class5-page1](2026-11-08-aiaomr-v3-class5-page1.md) | 2026-11-09 | 已执行（C1–C5；class-5 第1页 alignment 51/51、string_fret 88/88、audit bar=0；整曲未做） |
| [class5-hanabi-full](2026-11-10-aiaomr-v3-class5-hanabi-full.md) | 2026-11-10 | 已执行（F1–F5；4 帧整曲拼页 107 小节草稿、页1 alignment 51/51 + string_fret 88/88、audit pitch=0/bar=4；truth 待用户手写） |
| [class5-accuracy](2026-11-10-aiaomr-v3-class5-accuracy.md) | 2026-11-10 | 已执行（调号 class-5 视频尺度 + m31 整页二次读；truth 只评分、不调参；剩余模型兜底/truth 疑点记录） |
| [class5-ink-model](2026-11-11-aiaomr-v3-class5-ink-model.md) | 2026-11-11 | 已执行（P0/P0b cut 贯穿+双 cut 共识、P1a/P1b 灰度观测模型+二次读、P2 多帧一致性拼页但真实覆盖不足默认关闭；class-3 四曲基准不变、truth 只评分） |
| [structural-rhythm](2026-11-11-aiaomr-v3-structural-rhythm.md) | 2026-11-11 | 部分执行（P0/P1/P2 + P3a/P3a-2 + P4：雨爱 audit barErrors 37→0、notes 380、coverage 0.8434、GT 28/28/0；花火 page1/full/audit 不回归、beatLevel 106/107（m55 回归消失）；class-3 16 sha 不变；class-5 拼页修复（Stay With Me 120 框含 112–114）；SWM complete 32→54（45%，含拍号修正）、语义/结构裁决层、符号互相举证 pilot、形态宽分布自校准；P5 待做：SWM 剩余/head-anchored 检出/missing_head recall wiring/扩 GT） |
| [structural-scoring-spec](../../spec-structural-scoring.md) | 2026-11-11 | 草案 v2 已评审（裁决 tie 节点/边、status/decision 分层、节点匹配协议与 artifact schema；待并入 spec-v3） |

> 结构/性能审计报告在 `out/analysis/`（不入库），结构审查另有 `docs/structure-review.md`。
