# 当前运行速度与内存快照（2027-01-02）

本报告对**当前 Release 构建**做一次运行速度、CPU 与内存实测，并给出瓶颈分析。测的是 OOP 清理收尾后的最终树（只保留 P3-1/P3-3/P3-4/Info-1 及其后续 `value_or` 收窄；P2/P3-2 已回退，见 [总计划](../plan/20270102_oop_cleanup_plan.md) §6）。**只测量，不改产品代码、阈值、判定、输出或 truth**；测量产物全部在 `build/tmp/perf_current/`（已忽略，不入库）。

## 0. 结论摘要

- **端到端速度（class hint + 离线 stub，无真实 AI）**：P 单页全流程 `kletka` **1.63 s**、`old_man_and_sea` **1.67 s**；P 大页 16 页 `plan_b` **11.60 s**（0.72 s/页）；V 5 页 `hanabi` **1.51 s**、4 页 `nan_hai` **1.75 s**、17 页 `tenshi_ni_fureta_yo` **4.54 s**（0.27–0.44 s/页）。单页 P ≤2 s（不含 AI）的目标满足。
- **内存**：直接全流程峰值 WSS **226–645 MB**（最大 `plan_b` 644.9 MB），`--no-review` 为 **133–371 MB**；均低于 ≤1 GB 的目标。全量评估 `jobs=4` 的进程树峰值约 **980 MB**。
- **最大杠杆是 review full 与窗口大小**：相对 `--no-review`，review full 让实际耗时 **+59%~+81%**、峰值 WSS **+93~+304 MB**；`--window-systems 1–2` 再把 P 的峰值降低 **32–43%**，代价是耗时 **+18–22%**（V 上几乎不涨时间）。不需要 review 产物时，`--no-review` 是最大且无副作用的节省。
- **线程预算**：`AIAOMR_THREADS` 从 1 提到默认 8，`kletka` 加速 **1.80×**、`hanabi` 加速 **1.49×**；T=4 已拿到大部分收益，默认 8 合理，继续加线程无意义（平均 CPU 利用率仅 1.6–3.0 核）。
- **热点**：P 主要是 decode + purify + skeleton（`kletka plain` 非 decode 阶段中 purify+skeleton 占 75%；decode 212 ms 是预取 worker 时间、与 purify 重叠）；V 由 purify 主导（`hanabi plain` 的 purify 占非 decode 阶段和的 56%）；`plan_b` 的 decode/purify/skeleton 各约 2.2–2.6 s。全量评估 36 单元（`jobs=4`）class-hint 模式 **82.4 s**；开启 stub auto 后 **112.9 s**（+30.5 s / +37%，stub recognition 阶段合计 74.5 s）。
- **与清理前的关系**：最终树没有性能相关的算法改动（P2/P3-2 已回退；P3-1/P3-3/P3-4/Info-1 均为行为等价或仅错误路径）。本报告即当前基线，未做清理前后 A/B。
- **2027-01-02 后续优化（§5.8）**：review 拷贝消除 `a7d72e20` 把 `kletka` full 508→351 MB、`plan_b` full 645→572 MB（输出逐字节不变）；§2–§5.7 的数值是优化前基线。
- **2027-01-02 后续优化（§5.10）**：V/S 批量并行解码 `60a41418` 在同树交替 A/B 下让 `tenshi` full **−7.6%**、`hanabi` full **−11.7%**、`tenshi --until purify` **−13.6%**、`hanabi` purify **−6.8%**；峰值 WSS 不变（噪声内）；P 流式、`--until recognition` 与 auto→P 不并行。

## 1. 环境与口径

- 时间：2027-01-02 12:53–13:03（Asia/Shanghai）。机器：Windows 11 专业版 10.0.26200；Intel i7-12700H（14 核 / 20 逻辑线程）；31.7 GiB RAM；`PowerOnline=True`、`Charging=True`（接电）。
- 构建：`CMAKE_BUILD_TYPE=Release`，MSVC 14.44.35207；HEAD `d9f19f64`；exe `build/ninja/src/cli/aiaomr.exe`（4,350,464 bytes，SHA-256 `a74f6080e08a267b31e4c8f6831226d10a5dadbb596fa6f26b66bf6c4e51b0cc`）。
- 环境变量：`AIAOMR_THREADS` 未设置 → 外层线程预算默认 `min(hw, 8)=8`；OpenCV 串行段默认 8、外层并行区内收 1（见 `docs/architecture/module_contracts.md`）。平台 `jobs=4` 时评估 harness 会把子进程设为 `AIAOMR_THREADS=3`。
- 负载：测量期间无并发构建/基准；但 DSH/IDE 后台存在，空闲 CPU 采样 13.3% → 7.8%；所有数据为**同一时段内串行采集**，只用中位数和同会话相对关系下结论，绝对 wall 存在机器漂移（历史 perf 报告已多次记录）。
- **直接 CLI 用例**：`--class P|V --provider stub --stub-path tools/assessment/fixtures/stub/<P|V>`（不联网、无真实 AI）；输出写 `build/tmp/perf_current/runs/`。`full` = `--until write --review --review-level full --json`（不写 `--dump`，与基线脚本一致）；`plain` = `--until write --no-review --json`；`full_dump` = `--until write --dump --dump-level eval --review --review-level full --json`。
- **重复次数**：每个 full/plain 配置先 1 次 warm-up；正式取 `kletka`/`old_man`/`hanabi`/`nan_hai` 3 次、`plan_b`/`tenshi` 2 次的中位数；窗口与线程 sweep 每次 2 次；阶段停点 `kletka`/`hanabi` 2 次、`plan_b` 1 次（只看内存高水位，不看其 wall）。所有运行 exit 0（84 次直接 CLI 运行）。
- **内存口径**：直接用例用 psutil 的 `peak_wset`（Windows 进程峰值工作集，与 2026-12 历史报告同口径）与 `peak_pagefile`（峰值 commit）；每 20 ms 采样辅助。全量评估为 4 个 CLI 子进程的**进程树 RSS 峰值（100 ms 采样，树内求和）**，不是单进程精确高水位。
- **阶段耗时口径**：取 `run.finished` 事件的 `timings_ms`。各阶段是「该阶段累计墙钟」，**不可直接相加**：`decode` 是预取 worker 的解码时间，会与 recognition/purify 重叠；`total` 是 CLI 内部一次运行的总墙钟，还含 assemble/write 与 review 投影/写出等不在阶段桶里的开销。`measure_audit_sum`/`measure_rests_sum` 是逐格求和，不是墙钟。
- **全量评估**：`python -m aiaomr_assess --until measure --jobs 4 --no-deterministic --exe ... --report ... --review-root ...`，共 36 单元；测两种模式：**stub auto**（`AIAOMR_ASSESS_STUB_DIR=tools/assessment/fixtures/stub`，CLI 走 `--class auto --provider stub` + dump eval + review full）与 **class hint**（不设该 env，无 recognition/AI）。这是快速测速模式；`--no-deterministic` 与离线 stub 下的质量门（pass/fail/pending）不作质量结论。

## 2. 端到端结果（直接 CLI，中位数）

| 用例 | 类 | 页/小节 | full wall s（范围） | full CPU s（平均核数%） | full 峰值 WSS / commit MB | plain wall s | plain CPU s | plain 峰值 WSS MB | full 页/秒 |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|
| kletka | P | 3 / 65 | **1.629**（1.586–1.653） | 3.125（192%） | 507.6 / 495.6 | 0.899 | 1.938 | 203.5 | 1.84 |
| old_man_and_sea | P | 1 / 58 | **1.666**（1.546–1.786） | 3.281（197%） | 381.9 / 370.8 | — | — | — | 0.60 |
| plan_b | P | 16 / 230 | **11.595**（11.494–11.696） | 34.820（300%） | 644.9 / 632.3 | 7.290 | 24.742 | 371.4 | 1.38 |
| hanabi | V | 5 / 69 | **1.511**（1.479–1.545） | 2.422（160%） | 225.7 / 213.7 | 0.925 | 1.672 | 133.0 | 3.31 |
| nan_hai | V | 4 / 56 | **1.745**（1.695–1.787） | 2.828（162%） | 277.2 / 264.8 | — | — | — | 2.29 |
| tenshi_ni_fureta_yo | V | 17 / 131 | **4.538**（4.514–4.562） | 7.406（163%） | 348.1 / 372.3 | — | — | — | 3.75 |

- `–` 表示该用例未测 plain。`full` 带 review full、不写 dump；`plain` 为 `--no-review`。CPU 百分比 = 进程 user+sys 时间 / wall。
- `plan_b` 追加 `--dump --dump-level eval`（`full_dump`）：**13.119 s**（13.052–13.185），CPU 44.078 s（336%），峰值 WSS 633.3 MB / commit 621.2 MB；相对 full 多 **+1.52 s（+13%）**，峰值在噪声内（644.9→633.3 MB）。
- 单页 P（`kletka`/`old_man`）全流程 1.63–1.67 s、plain write 0.90 s；`plan_b` 16 页 11.6 s ≈ 0.72 s/页；V 17 页 `tenshi` 4.54 s ≈ 0.27 s/页。均满足 `outline.md` 的「单页 P ≤2 s（不含 AI）、内存 ≤1 GB」初值目标。

## 3. 阶段耗时与热点（中位数，ms）

| 用例 / 模式 | total | decode | purify | skeleton | staff | measure | dump | review_render |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| kletka full | 1554 | 210 | 210 | 338 | 76 | 134 | 22 | 36 |
| kletka plain | 838 | 212 | 214 | 338 | 85 | 100 | — | — |
| old_man full | 1595 | 359 | 178 | 267 | 61 | 107 | 19 | 16 |
| plan_b full | 11528 | 2571 | 2256 | 2616 | 1001 | 1506 | 86 | 271 |
| plan_b plain | 7237 | 2646 | 2218 | 2556 | 1027 | 1002 | — | — |
| plan_b full_dump | 13058 | 2851 | 2275 | 2633 | 1008 | 1470 | 1537 | 279 |
| hanabi full | 1431 | 106 | 428 | 205 | 44 | 88 | 24 | 13 |
| hanabi plain | 858 | 106 | 413 | 201 | 49 | 76 | — | — |
| nan_hai full | 1675 | 98 | 498 | 260 | 60 | 97 | 22 | 14 |
| tenshi full | 4480 | 414 | 1362 | 500 | 130 | 220 | 51 | 38 |

- 阶段值不可相加（见 §1）：例如 `kletka plain` 的 decode 212 ms 在预取 worker 上与后续阶段重叠，各阶段相加超过 `total=838`；`plan_b plain` 同理（decode 2646 ms 与 purify/skeleton 重叠）。**端到端以 `total`/wall 为准**。
- `total` 与全部阶段桶之和的差额（含 assemble/write 与 review 页投影/写出等未分桶开销；因 decode 预取重叠可为负）：`kletka` full **+562 ms** / plain **−112 ms**；`plan_b` full **+1469 ms** / plain **−2235 ms**；`hanabi` full **+534 ms** / plain **+11 ms**；`old_man` full +604 ms、`nan_hai` full +641 ms、`tenshi` full +1789 ms。
- **P 类**：`kletka plain` 非 decode 阶段中 skeleton 46%、purify 29%、measure 14%、staff 11%；`old_man`/`plan_b` 的 decode（359/2571 ms）与 purify、skeleton 同量级。P 的骨架 + 解码/净化是大页主要成本。
- **V 类**：`hanabi plain` 非 decode 阶段中 purify 56%、skeleton 27%、measure 10%、staff 7%；`nan_hai` purify 498 ms 对 skeleton 260 ms；`tenshi` purify 1362 ms 对 skeleton 500 ms。V 的 purify 是首要瓶颈。
- **review 额外开销**主要是 measure audit（`measure_audit_sum`：kletka 252 ms、plan_b 3033 ms 的逐格和，不是墙钟）与 review 页投影/写出；`review_render` 本身仅 13–271 ms，不是主要成本。

## 4. review / dump 的代价

| 用例 | plain wall s | full wall s | Δwall | plain 峰值 MB | full 峰值 MB | Δ峰值 |
|---|---:|---:|---:|---:|---:|---:|
| kletka | 0.899 | 1.629 | **+0.73 s（+81%）** | 203.5 | 507.6 | **+304.1 MB** |
| hanabi | 0.925 | 1.511 | **+0.59 s（+63%）** | 133.0 | 225.7 | **+92.7 MB** |
| plan_b | 7.290 | 11.595 | **+4.31 s（+59%）** | 371.4 | 644.9 | **+273.5 MB** |

- review full 把 `kletka` 峰值从 204 MB 推到 508 MB（约 2.5×），`plan_b` 从 371 MB 推到 645 MB（约 1.7×）；`hanabi` 从 133 MB 推到 226 MB。内存不是 review 文件本身（`kletka` review 只有 16 个文件 / 2.8 MB），而是页投影/像素缓冲。
- `--dump --dump-level eval`（`plan_b`）只增加约 1.5 s，峰值不高于 review full；**review 的页投影/写出比 eval dump 更贵**。
- 不需要 review 产物时直接 `--no-review`；需要 review 时，降低窗口数可显著降低内存（下一节），或后续评估 `--review-level minimal`（本轮未测）。

## 5. 内存分析

### 5.1 阶段停点（`--no-review`，峰值 WSS MB）

| 用例 | purify | skeleton | staff | measure | write | 峰值阶段 |
|---|---:|---:|---:|---:|---:|---|
| kletka | 158.8 | 203.5 | 203.4 | 203.7 | 203.5 | skeleton 后持平 |
| hanabi | 133.5 | 133.0 | 133.5 | 133.2 | 133.5 | 全程持平 |
| plan_b | 305.2 | 357.6 | **381.4** | 371.6 | 370.4 | **staff** |

- 对应 wall 中位数：kletka 0.36/0.70/0.77/0.88/0.89 s；hanabi 0.58/0.79/0.83/0.90/0.91 s；plan_b 2.55/5.29/6.61/7.19/7.29 s。
- `plan_b` 在 staff 阶段达到 381 MB（与 round 5 的「峰值在 staff + 下一帧解码重叠」结论一致）；review full 再把整页投影推高到 645 MB。V 用例在 purify 后基本不增长。

### 5.2 窗口大小与内存/时间取舍（full，`--window-systems` 默认 8）

| 用例 | 窗口 | wall s（相对默认） | 峰值 WSS MB（相对默认） |
|---|---:|---:|---:|
| kletka | 8（默认） | 1.629 | 507.6 |
| kletka | 1 | 1.930（+18%） | **291.5（−43%）** |
| kletka | 2 | 1.930（+18%） | 293.5（−42%） |
| kletka | 4 | 1.937（+19%） | 292.8（−42%） |
| nan_hai | 8（默认） | 1.745 | 277.2 |
| nan_hai | 2 | 1.756（+1%） | **175.7（−37%）** |
| plan_b | 8（默认） | 11.595 | 644.9 |
| plan_b | 1 | 14.173（+22%） | **435.9（−32%）** |
| plan_b | 2 | 14.012（+21%） | 439.3（−32%） |

- 默认窗口 8 以速度优先，保留更多页/系统缓冲；`--window-systems 1–2` 对 P 省 32–43% 峰值、代价 18–22% wall；V（`nan_hai`）w2 省 37% 峰值而 wall 只 +1%（噪声内）。
- 并发评估（`jobs=4`）峰值约 980 MB；若提高并发或内存吃紧，优先降窗口/`--no-review`，而不是改线程。

### 5.3 线程预算与并行效率（`--until measure --no-review`，中位数）

| 用例 | T=1 wall / CPU s | T=2 | T=4 | T=8（默认） | T8/T1 加速 |
|---|---:|---:|---:|---:|---:|
| kletka | 1.601 / 1.688 | 1.137 / 1.781 | 0.962 / 2.351 | **0.890 / 2.218** | **1.80×** |
| hanabi | 1.355 / 1.273 | 1.057 / 1.438 | 0.936 / 1.586 | **0.907 / 1.609** | **1.49×** |

- 峰值 WSS 基本不变（kletka 约 203 MB，hanabi 约 133 MB）。T=8 与默认 stage-measure 结果一致（0.877/0.898 s）。
- 平均 CPU 利用率：直接 full 为 1.6–3.0 核（kletka 192%、old_man 197%、hanabi 160%、tenshi 163%、plan_b 300%）；T=8 measure 也只有 2.49/1.77 核。并行只在 staff/measure 与 review/dump 输出；decode/purify/skeleton 的串行（含预取）部分决定上限，因此继续加线程收益有限。

### 5.4 全量评估 sweep（36 单元，`--jobs 4 --no-deterministic`）

| 模式 | 单元 | wall s | CPU s（平均核） | 进程树峰值 WSS | 单元时长和 | 单元 p50/p90/max | recognition 阶段和 |
|---|---:|---:|---:|---:|---:|---:|---:|
| stub auto（`--class auto --provider stub` + dump eval + review full） | 36 | **112.9** | 712.8（6.3） | 979 MB | 352.1 s | 8.5 / 19.0 / 29.6 s | 74.5 s（21.3%） |
| class hint（无 recognition/AI，无 stub env） | 36 | **82.4** | 612.8（7.4） | 980 MB | 264.7 s | 7.0 / 14.1 / 20.6 s | 0 s |

- 并行效率：`单元时长和 / (4 × wall)` ≈ 78–80%；平均 CPU 6.3–7.4 核（上限 4×3=12 核）。峰值树 WSS 两种模式都约 980 MB。
- **stub auto 相对 class hint**：wall **+30.5 s（+37%）**、CPU +100.0 s；recognition 共 74.5 s（占 stub sweep 阶段和 21.3%）。离线评估若需要 auto-stub 的 class 校验，这是真实成本；仅做速度/CI 计时可用 class hint。
- 最慢单元（class hint）：`plan_b` 20.6 s、`tenkyuu` 17.8 s、`schubert_symphony_no3` 14.2 s、`go_go_maniac` 14.1 s、`doukoukai` 12.0 s；stub auto 为 29.6 / 25.6 / 19.0 / 19.6 / 18.5 s。大页 P 单元是长尾。
- class hint 阶段和占比：purify 44.5 s（16.9%）、skeleton 41.1 s（15.6%）、measure 35.4 s（13.5%）、dump 27.9 s（10.6%）、decode 27.1 s（10.3%）、staff 26.4 s（10.0%）、total 263.1 s。
- **不是质量结论**：快速模式（`--no-deterministic`、离线 stub/class hint）下 36 单元为 17 pass / 15 fail / 4 pending，pass 全部是 dev-smoke 单元；truth 单元质量门在该模式下不通过。本轮只读 wall/CPU/RSS；质量以正式评估/`docs/architecture/assessment.md` 为准。

### 5.5 与峰值内存正相关的因素（实测对照）

先给结论：**峰值内存 ≈ 同一时刻存活的像素缓冲总量 = 单页像素面积 × 窗口内同时保留的页/系统数 × 副本层数，再加上 review full 的页投影/像素缓冲**。它**不随输入压缩文件大小、总页数、线程数或耗时单调增长**。按本报告口径：

| 用例 | 页数 | 系统数 | 输入文件 MB | 每页 MP | 输入 RGB 合计 MB | full 峰值 MB | plain 峰值 MB | full 峰值/输入RGB | plain 峰值/输入RGB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| kletka | 3 | 17 | 0.9 | 15.5 | 132.8 | 507.6 | 203.5 | 3.82× | 1.53× |
| old_man_and_sea | 1 | 18 | 1.3 | 71.8 | 205.3 | 381.9 | — | 1.86× | — |
| plan_b | 16 | 100 | 9.6 | 34.8 | 1592.3 | 644.9 | 371.4 | 0.40× | 0.23× |
| hanabi | 5 | 13 | 3.1 | 4.1 | 58.5 | 225.7 | 133.0 | 3.86× | 2.27× |
| nan_hai | 4 | — | 3.0 | 3.7 | 42.9 | 277.2 | — | 6.47× | — |
| tenshi_ni_fureta_yo | 17 | 33 | 13.6 | 3.8 | 184.8 | 348.1 | — | 1.88× | — |

输入 RGB 按 `宽×高×3` 估算（未计缩放/中间副本）；`系统数` 来自评估报告或历史记录，`nan_hai` 未记系统数。

**正相关且本轮有证据的因素（按影响从大到小）**：

1. **窗口内同时保留的页/系统像素缓冲（最强、且是因果）**——只改 `--window-systems`、其它条件不变时：`kletka` w1/w2/w4 峰值 291–294 MB vs 默认 w8 508 MB（**−42~−43%**）；`plan_b` w1/w2 436–439 MB vs 645 MB（**−32%**）；`nan_hai` w2 176 MB vs 277 MB（**−37%**）。窗口按整页系统组原子收窗，`kletka` 虽然只有 3 页但有 17 个系统，默认 8 的窗口会保留多页，所以看「窗口覆盖的系统/页」比只看总页数更准。该效应主要在 review full 路径；no-review 时 `plan_b` w1 峰值 366 MB vs w8 371 MB、wall +75%，窗口不再有用（§5.7）。
2. **单页像素面积（MP / RGB 字节）**——`old_man_and_sea` 1 页 71.8 MP（205 MB RGB）full 峰值 381.9 MB；`plan_b` 每页 34.8 MP（99.5 MB）峰值 644.9 MB；V 每页 3.7–4.1 MP（11–12 MB）full 峰值 225.7–348.1 MB。页越大、同时解码/裁切/投影的基准缓冲越大。
3. **review full（页投影/像素缓冲；并开启 measure audit）**——plain→full 峰值增加：`kletka` +304.1 MB、`plan_b` +273.5 MB、`hanabi` +92.7 MB（full/plain ≈ 1.7–2.5×）。而 `--dump --dump-level eval` 在 `plan_b` 上只多 1.5 s、峰值 645→633 MB（不显著抬高）→ 抬峰的是 **review 的整页投影/渲染/审计路径**，不是 dump 文件大小。
4. **单页系统/小节数与 staff 阶段副本**——`plan_b` 100 系统，plain 阶段停点 305→358→**381 MB**（purify→skeleton→staff），峰值落在 staff；`kletka` 17 系统、plain 159→203 MB 后持平；`hanabi` 13 系统、全程 133 MB。系统越多，裁片/行/staff 图副本越多；但会被页像素面积和窗口一起放大。
5. **并发 job 数**——36 单元评估 `jobs=4` 的进程树峰值约 980 MB，大于单进程最大 645 MB；并发会叠加（只测了 jobs=4，未扫描其它并发度，此项方向性）。

**不正相关 / 反例（实测）**：

- **线程数**：`kletka` T=1/2/4/8 峰值 201.8/203.1/203.4/203.4 MB，`hanabi` 131.8/133.0/133.4/133.4 MB，几乎不变；线程只改变 wall/CPU（T8/T1 1.80× / 1.49×）。
- **总页数**：`kletka` 3 页 full 508 MB > `tenshi` 17 页 348 MB；`hanabi` 5 页 226 MB；页多但每页小、窗口/流式释放时峰值反而低。
- **压缩文件大小**：`kletka` 0.9 MB → 508 MB、`old_man` 1.3 MB → 382 MB、`hanabi` 3.1 MB → 226 MB、`plan_b` 9.6 MB → 645 MB；文件 MB 不预测内存（压缩比与像素面积差异大）。
- **总输入 RGB / 总像素**：`kletka` 输入 133 MB → 峰值 508 MB（3.8×），`plan_b` 输入 1592 MB → 峰值 645 MB（0.40×）；不是「总输入越大峰值越大」，而是「同一时刻驻留多少 + 副本层数」。
- **耗时**：`kletka` 1.63 s/508 MB vs `hanabi` 1.51 s/226 MB；`old_man` 1.67 s/382 MB vs `hanabi` 1.51 s/226 MB；`plan_b` 11.6 s/645 MB；wall 与峰值没有单调关系。
- **小节总数**：`kletka` 65 小节 508 MB vs `hanabi` 69 小节 226 MB；measure 小节数本身不决定峰值。

**因此降内存的优先顺序**：① 不需要 review 产物时 `--no-review`（峰值 −41~−60%，同时省 37–45% wall）；② 需要 review 时降 `--window-systems` 到 1–2（P 峰值 −32~−43%，wall +18~22%；V 峰值 −37%、wall 基本不变）；③ 关注大页（每页 MP 大的，如 `old_man` 72 MP、`plan_b` 35 MP/页）——单页基准缓冲就是几百 MB，必要时再配小窗口；④ 线程数不是内存旋钮；提高并发 jobs 前先降窗口/去 review（jobs=4 树峰值已约 1 GB）。

以上为 n=6 用例的对照（混合 full/plain 两种模式），没有单独算一个相关系数（样本少且模式不同会混淆）；因果证据来自控制变量的窗口 sweep（同一用例、只改窗口）与同用例 plain/full 对照。

### 5.6 图片编码/压缩机制（现状与实测）

**结论**：压缩只发生在边界——输入解码、VLM 缩略图、PNG 写出；**运行内存里没有压缩图像**。输出默认无损 PNG；唯一的 lossy 路径是送 VLM 的 JPEG 缩略图（有尺寸上限、确定性、参数进缓存键）。整体机制自洽：review 页图 PNG 用 level 6（字节稳定契约），dump/裁片/训练导出 PNG 用 level 3（速度优先）。

- **输入**：支持 `.png/.jpg/.jpeg/.bmp/.tif/.tiff/.webp`；`decode_image` 直接解成 RGB；PNG/JPEG（头部 ≤256MP）走单缓冲快路径，EXIF/其它格式回退 `imread`；**不重编码输入**。超过 `--input-max-side-px`（默认 P 8192 / V/S 5120）的页在运行中缩放，是像素搬运而不是压缩编码。
- **内存**：`Image` 是未压缩 RGB/灰度 `uint8` 数组；review 画布/页投影也是原生像素缓冲。因此压缩机制**不降低峰值内存**——内存由窗口/页/系统驻留量与副本层数决定（§5.5）。
- **输出**：`.gp`/MusicXML 不含图片；图片只有 PNG（RGB 8-bit、无 alpha、无时间戳）与 JSON。
  - `common::write_review`（`src/common/review_annotations.cpp`）写 review 页图等文档，`IMWRITE_PNG_COMPRESSION=6`；`docs/spec/manual_review_spec.md` §0.1/§8 固定「重复运行 PNG 逐字节一致（固定字体、固定压缩、无时间戳）」与「full 模式压缩级别 6」。`docs/reports/20261228_perf_time_round4.md` 已评估 6→1：会改 PNG 字节，与逐字节等价冲突，**不做**。
  - `common::encode_png` 用 level 3：skeleton 裁片 dump、purify 无 JSON 的 raw 页 PNG（`write_raw_pngs`）、restack 原页、训练导出等；代码注释记录实测 4677×3307 单页 339→223 ms、体积约 +50%（相对 level 6）。`purify::dump` 带 JSON 标注时走 `write_review`（level 6），只出 raw 图时走 `encode_png`（level 3）。
  - 实测体积（本次 `full-r1`）：`kletka` review 3 页 PNG 共 1.0 MB（page_001：3167×4338、原始像素约 39.3 MB → 404 KB ≈ **1%**）；`plan_b` 16 页 PNG 共 14.5 MB（page_001：3128×4110、36.8 MB → 934 KB ≈ **2.5%**）；`hanabi` 2 页 PNG 共 1.7 MB（page_001：2479×3506、24.9 MB → 1,539 KB ≈ **6%**）；`tenshi` 4 页 PNG 共 6.1 MB。V 的 review 页数由目标页决定（`hanabi` 2、`tenshi` 4），不是输入页数。review 总大小分别为 2.8 / 30.9 / 3.9 / 12.3 MB（kletka/plan_b/hanabi/tenshi），其中 JSON 在 `plan_b` 15.0 MB、`tenshi` 5.6 MB，已与 PNG 同量级甚至更大；只优化 PNG 对 review 总包收益有限。
  - `plan_b` 的 `full_dump`：690 张 skeleton 裁片 PNG（level 3）共 24 MB、JSON 8.4 MB；裁片都很小（如 `measure_1.crop.png` 239×731，13 KB），体积主要来自文件数。
  - PNG 级别代价（venv **cv2 5.0.0** 对实际产物复算，仅近似；repo OpenCV 4.14 的实测见上面代码注释）：13.7 MP review 页 level 6 = 404 KB / 320 ms vs level 3 = 561 KB / 235 ms（体积 −28% / 编码 CPU +36%）；8.7 MP 页 1,539 KB / 361 ms vs 1,689 KB / 217 ms（−9% / +66%）。level 6 是「用 CPU 换体积 + 保持字节稳定」，不是速度最优；`write_review` 按页并行编码，`run.finished.review_render_ms`（13–271 ms）**只统计 draw、不含 PNG 编码**，所以不能把它当成 review 总编码成本。编码是 review 额外开销的一部分（每页约 0.2–0.35 s CPU），`plan_b` 的 4.31 s review 增量还含页投影/audit/JSON 等。
- **VLM 缩略图（唯一 lossy 路径）**：
  - 长边 ≤1600 px、总像素 ≤1.2 MP、不放大；固定 `INTER_AREA`、JPEG quality 88（编码前 `std::clamp(1,100)`）、base64 `data:image/jpeg`；只发一张缩略图 + 文本，不发整页/整曲原图；同一原图输出确定（`docs/architecture/recognition.md` §4.1、`docs/spec/recognition_spec.md`）。
  - 缓存键 = 原始像素 `image_fingerprint`（宽高/通道+原始像素 sha256，与输入文件编码无关）+ prompt/模型/字符串提示 + `thumbnail_version`（max_side/max_pixels/jpeg_quality）+ suffix 模板 hash；改缩略图参数会让旧缓存失效；缓存只存 profile JSON，不存 JPEG。
  - 本地近似（venv cv2 5.0.0 复现同算法、各用例首图）：目标 0.88–1.20 MP；JPEG 约 122–195 KB，base64 约 162–260 KB，缩略图编码约 2–3 ms（不含解码/网络）。6 个用例都在同一量级。**实际 `--provider stub`/class hint 不走 VLM**，所以这不是本次 perf 的运行路径；真实 DeepSeek 请求/网络成本未测。
- **评估**：
  - 合理/自洽：输出无损且确定；review 字节稳定；AI 端有界（≤1.2 MP、q88、约 0.2 MB 级 base64），不会把整页/整曲原图送出；无时间戳元数据；压缩参数变化会被缓存键覆盖。
  - 可调但不建议顺手改：review PNG level 6→3/1 每页约省 25–40% 编码 CPU，但会改 review PNG 字节，违反 `manual_review_spec` 的字节稳定约束与 round 4 决策；且 `plan_b` 的 4.31 s review 增量里页投影/audit/JSON 仍是大头，预计收益有限。若未来允许 review 字节版本化，可再评估。dump/裁片 level 3 已是速度优先，体积主要是文件多。
  - **内存**：不要指望图片压缩降内存；当前峰值已满足 ≤1 GB，降内存请用 `--window-systems`/`--no-review`（§5.5）。
  - 未改代码；未做真实 VLM 请求/网络、JPEG 质量消融或输入格式回归。

### 5.7 还能做的内存优化（增量实测与候选）

当前直接用例最大 645 MB、`jobs=4` 评估树峰值约 980 MB，均低于 ≤1 GB 目标；以下是本轮补测的“还能降”空间，按“现成开关 / 需要改代码”分开。

**现成开关（实测，均相对各自 full 默认值）**

| 手段 | kletka full 508 MB / 1.63 s → | plan_b full 645 MB / 11.60 s → | 结论 |
|---|---|---|---|
| `--no-review` | 204 MB（−60%）/ 0.90 s（−45%） | 371 MB（−42%）/ 7.29 s（−37%） | 不需要 review 产物时最优；同时关闭 audit |
| `--review-level minimal` | 291 MB（−43%）/ 1.43 s（−12%） | 422 MB（−35%）/ 8.59 s（−26%） | **需要部分 review 时性价比最好**（只出首屏/首页 review；audit 仍开） |
| `--review-level minimal --window-systems 1` | **259 MB（−49%）**/ 1.41 s（−13%） | 372 MB（−42%）/ 15.2 s（**+31%**） | kletka 兼得；plan_b 换内存但明显变慢 |
| `--window-systems 1`（full） | 291 MB（−43%）/ 1.93 s（+18%） | 436 MB（−32%）/ 14.17 s（+22%） | review full 下有效；`nan_hai` w2 277→176 MB（−37%）、wall +1% |
| `--no-review --window-systems 1` | — | 367 MB（−43%）/ 12.8 s（**+75%**） | 相对 plain w8（371 MB / 7.29 s）**没有内存收益**且变慢；no-review 时不要调窗口 |
| `--dump --dump-level eval` | — | 633 MB / 13.1 s | 相对 full 645 MB 无实质内存收益（+13% wall） |

- **线程不是内存旋钮**（full 路径补测，`AIAOMR_THREADS`）：`kletka` T=1/2/4/8 → 463/503/508/507 MB、3.15/2.19/1.91/1.78 s；`plan_b` → 570/617/628/647 MB、27.6/16.5/13.3/12.1 s。T=8→T=1 只省 8–12% 峰值，却慢 +77~+128%；T=4 对 plan_b 只省约 19 MB / +10% wall。除非极端内存受限，不建议靠降线程。
- **峰值发生在流式窗口处理中，不是歌曲收尾**：`plan_b` full 的 20 ms RSS 时间线（T=8）在流式处理期间于 300–620 MB 间周期波动，采样峰值约 623 MB（t≈7.2 s）；到 `purify.done`/`review.render`/`run.finished` 时已回落到约 105 MB；T=4 峰值约 625 MB（t≈8.0 s）。所以降峰值靠减少“窗口内同时驻留 + 下一帧预取 + review 处理”的叠加，而不是清理收尾状态。

**需要改代码的候选（按预计收益/风险排序；① 已实施见 §5.8，② 已测上限见 §5.9、未实施）**

1. **review 页整页拷贝（已实施，见 §5.8）**：`build_source_pages` 里 `review.image = page.image` 会把投影后的整页再复制一份（`src/cli/review/review_page_build.cpp`）；`render_review_page` 又做一次 RGB→BGR 的新画布（`src/common/review_draw.cpp`）；而 `flush_review` 的 projected pages 还在。`kletka` 每页约 39 MB、`plan_b` 每页约 37 MB；kletka full−minimal 的 217 MB 差与 2 页 × 2–3 份拷贝量级吻合。把投影页 move 进 `ReviewPage`、或渲染时复用/原地转 BGR，估计可省 **每在飞页 1–2 份整页 RGB**（kletka 约 40–120 MB、plan_b 约 40–110 MB，取决于每窗页数），输出像素不变；需改所有权/`write_review` API 并跑输出逐字节对拍。
2. **staff 阶段 per-cell 深拷贝（已测上限约 10–24 MB，未实施，见 §5.9；风险中）**：`staff_crop_input`（`src/measure/internal/row_frame.hpp`）每格复制 `staff_image`/行图，加上 `parallel_for_cells` worker 的 OpenCV 缓冲；round 5 已指出这是 `plan_b` plain 峰值（381 MB，staff 阶段）的直接位置。把只读帧改为借用/视图（需让 measure reader 接受外部拥有/借用图像）可降低所有模式的 base 峰值，预计数十 MB；改动在 measure 内部契约，需完整回归。
3. **预取与窗口重叠（风险中高）**：P 流式在 worker 预解码下一页（`plan_b` 一页 RGB ≈ 99.5 MB），时间线显示峰值正是窗口处理与后续页预取叠加。限制/延后预取可降峰值约一页量级，但会牺牲 wall；需单独 A/B，不建议默认改。
4. **audit 缓冲（待量化）**：review/dump 会打开 `run_audit`（`measure_audit_sum`：kletka 252 ms、plan_b 3033 ms 的逐格和，不是墙钟）；它与 review 同开，当前无法从本轮数据拆出单独内存贡献。若要做，先加时间线/内存打点确认，再考虑流式化；优先级低于 1/2。
5. **历史残余（高风险/当前基准不覆盖）**：系统条重叠 12.3%（round 5 估 `plan_b` 累计 RGB +74 MB）、多 staff 页 `pages[].systems` 镜像持有 `RowCrop` 像素、restack 旧条未边用边释放、整页灰度/Otsu 两次。当前 P/V 基准多单 staff，未测；不建议在没有对应基准前动。
6. **不要用降低分辨率换内存**：`--input-max-side-px`/`--page-max-side-px` 会改输出像素/质量，不属于行为等价的纯内存优化。

**建议**：当前 ≤1 GB 目标已满足；若只是给 CI/并发留余量，先用开关——不需要 review 用 `--no-review`，需要部分 review 用 `--review-level minimal`（plan_b 就是 422 MB/8.6 s），review full 必要时 `--window-systems 1–2`（V w2 几乎免费）。若要继续做代码优化，先做 ① review 拷贝消除（收益最直接、不改输出），再做 ② staff 拷贝；每步须跑 8 套件 + 基线字节对拍 + 性能/内存前后测。

### 5.8 已落地：review 拷贝消除（2027-01-02，`a7d72e20`）

- **改动**（`perf(review): cut full-page copies in review output`）：
  1. 新增 `common::write_review_moving(ReviewDoc&, ...)`：3 通道页图**原地 RGB→BGR** 并直接作画布（`render_review_page_in_place`），PNG 写完立即释放页图像素（保留 width/height 供 annotations）；1 通道仍走 `GRAY2BGR` 新画布；原 `write_review(const ReviewDoc&)` 行为不变。CLI review 页/单小节 review、V 行重排 writer、purify dump 改用 moving 版本。
  2. `ReviewWindow` 增加可选 `mutable_pages`；`flush_review` 把投影页以可移动切片传入 `write_review_window`；`build_source_pages` 在非行重排路径把页图 move 进 `ReviewPage`（行重排/旧入口仍复制，保证 V relayout 与测试语义不变）。
- **等价性**：基线 `after_review_opt` 83 文件逐字节一致；8 套件 **510 cases / 116,476 assertions** 全过（新增 `write_review_moving` 与 `write_review` 逐字节一致 + 消费页图测试，common 21/256）；health 7/7、layers（默认+strict）、format、config/spec/px/calibration 全过。
- **实测（优化前 → 后，中位数）**：

| 场景 | 峰值 WSS | wall |
|---|---:|---:|
| `kletka` full | 508 → **351 MB（−31%）** | 1.63 → 1.64 s |
| `kletka` minimal | 291 → **223 MB（−23%）** | 1.43 → 1.32 s |
| `kletka` full w1 | 292 → **216 MB（−26%）** | 1.93 → 1.97 s |
| `plan_b` full | 645 → **572 MB（−11%）** | 11.60 → 11.25 s |
| `plan_b` full_dump | 633 → **610 MB（−4%）** | 13.12 → 12.59 s |
| `plan_b` minimal | 422 → ~404 MB（波动 383–424） | 8.59 → ~8.0 s |
| `kletka` plain（对照） | 204 → 203 MB | 0.90 → 0.94 s（噪声） |
| `plan_b` plain（对照） | 371 → 373 MB | 7.29 → 7.35 s（噪声） |
| `old_man` full | 382 → 353 MB（−8%） | 1.67 → 1.72 s |
| `hanabi` full / `tenshi` full | 226 → 225 / 348 → 348 MB | 持平 |

- 结论：kletka 这类“一次 flush 多页 + review full”收益最大（每页 3 份整页缓冲 → 1 份）；`plan_b` full 中等收益；`hanabi`/`tenshi` 峰值由 V purify/预取主导、old_man 峰值由大页基础缓冲主导，review 拷贝不是峰值来源，故不变。wall 在噪声内（对照 plain 也 ±1–4%）；纯内存优化，未改输出/阈值/事件。
- **仍未做**：② staff per-cell 深拷贝（需 measure 借用/视图契约改造）、③ 预取与窗口重叠（需 A/B）、audit 缓冲量化，以及 V row-relayout 路径的页图拷贝（当前仍复制，但 V 峰值不在这里）；见 §5.7。

### 5.9 后续内存优化排查（2027-01-02，未保留代码）

保留标准：**内存实降且 wall 不明显变差、输出逐字节一致**；两条候选都因达不到标准未改动默认路径。

- **② staff per-cell 深拷贝（未实施）**：
  - 阶段停点：`plan_b` plain `--until skeleton` 358 MB → `--until staff` 381 MB，staff 自身把峰值抬高约 **24 MB**；`kletka`/`hanabi` 的 staff 停点相对 skeleton 基本持平（203→203 / 133→133 MB）。
  - 线程 sweep（`plan_b` plain）：T=1/2/4/8 → 峰值 **359.8/363.2/367.7/372.5 MB**、wall **16.58/9.99/8.03/7.12 s**；`--until staff` T1/T8 = 358.0/368.4 MB。即并发放大只有约 13 MB，T1 还慢 2.3×。`kletka` plain T1/T4/T8 峰值 201.8/203.7/203.9 MB，几乎不变。
  - 结论：去掉 `staff_crop_input` 深拷贝的理论收益只有 **~10–24 MB（plan_b）**，却要把 measure reader 的 `MeasureInput` 从拥有图像改成借用/视图契约（跨层、风险中高）；收益/风险不成立，**不改**。round 5 记录的“staff 深拷贝→大峰值”在当前 T4 之后已不是主要项（base 管线占了 358 MB）。
- **逐页 review 写出原型（试做后回退）**：
  - 先确认 flush 批量：临时打点（已还原）显示 `flush_review` 一次拿 `kletka` 2 页（2、1）、`plan_b` 每次 2 页、`tenshi` 4/4/4/4/1 页（V 行重排路径不受影响）。
  - 在 `WindowReviewCoordinator::render_review` 对非行重排窗口把多页拆成逐页 `write_review_window`（`--window-systems`/输出不变）；基线 83 文件仍逐字节一致、cli 70/4549 通过。
  - 实测（原型 vs 保留版中位数）：`kletka` full **348–349 vs 350.7 MB**（无收益）、wall **2.02–2.13 vs 1.64 s（+25%）**；`plan_b` full **581–625 vs 572 MB**（无收益/波动更差）、wall **14.8–15.2 vs 11.25 s（+33%）**；`plan_b` full_dump 620 vs 610 MB、16.1 vs 12.6 s。
  - 原因：当前峰值不在“多页 review 同驻”上，而在流式窗口处理 + 后续页预取 + review 工作集的叠加；逐页反而丢掉页间并行渲染。**已回退，不保留**，代码状态仍为 `a7d72e20`（报告 `6f827ffd`）。
- **当前结论**：① 已拿到主要可做收益（`kletka` full −31%、`plan_b` full −11%，wall 不回退）；② 上限 ~10–24 MB 且需改契约；逐页 review 无内存收益且 wall 明显变差。剩余大头（`old_man` 353 MB、`hanabi` 225 MB、`tenshi` 348 MB、`plan_b` base 373 MB、`plan_b` full 的 review 叠加）来自 base 管线（大页缓冲、V 帧/purify、预取与窗口重叠）或需要可选低内存模式；在 ≤1 GB 目标已满足时，不建议默认继续改。

### 5.10 已落地：V/S 批量并行解码（2027-01-02，`60a41418`）

- **类别**：B 类（行为等价优化）。只改 `src/cli/pipeline/pipeline_stages.cpp`（+74/−3，净 +71 行，402/500 M 档）；不改输出/事件/阈值/px，唯一可见差异是 `timings_ms.decode` 的数值（逐页解码耗时之和，并行后可能变大，不是契约字段）。
- **改动**：V/S 批量识别原来逐页顺序解码（只有 1 页预取，仅与很短的 recognition 重叠），全部解码完再 `purify_owned`。现在用有界 worker 池并行解码：`min(hw, 8)`，`AIAOMR_THREADS` 给定时 `min(n, hw)`，且不超过页数；窗口不超过 worker 数，按页序 `get()`，首个解码错误仍按最早页报；帧 move 进原本就保留的 `images`，不复制帧。
- **保护条件**：仅当 `retain_images && !streaming`——显式 `--class V/S`，或 `--class auto` 首屏判定为 V/S 后的剩余页。P 流式保持原单页预取（auto→P 首屏后切流式并补第 2 页预取）；`--until recognition`（不保留帧）不并行，`tenshi` 峰值仍 **27.1 MB**（0.49–0.51 s）。auto→V/P 冒烟与显式 class 的 PNG/measure 产物一致（差异仅 `provider`/`prompt_version` 元数据与耗时文本）。
- **内存（同树交替 A/B，峰值 WSS 中位数）**：`tenshi` full 348.2→348.6 MB、`hanabi` full 225.8→227.3 MB、`nan_hai` full 277.0→279.1 MB、`tenshi` purify 348.1→348.4 MB、`hanabi` purify 133.4→133.8 MB——均在 ±2 MB 噪声内，不增加。批量路径本来就要保留全部帧（`tenshi` 输入帧 RGB 合计 184.8 MB，purify 停点 348 MB），并行只改变解码完成时刻。
- **wall（同树交替 A/B：强制顺序 vs 并行构建，各 2 次 × 2 轮合计 4 次，中位数；期间后台研究进程占约 4 核，绝对 wall 偏高，只看相对）**：`tenshi` full 5.75→5.31 s（**−7.6%**）、`hanabi` full 1.874→1.655 s（**−11.7%**）、`tenshi --until purify` 2.285→1.975 s（**−13.6%**）、`hanabi --until purify` 0.723→0.674 s（**−6.8%**）；`nan_hai` full 2.098→2.096 s（基本持平，其 decode 仅约 0.1 s）；`kletka` P 对照 2.082→2.043 s（−1.9%，噪声，P 未走并行）。此前空闲时段未交替的数据同向：`hanabi` full 1.51→1.33–1.37 s、`tenshi` purify 1.95→1.49 s、`hanabi` purify 0.59→0.52–0.56 s。
- **验证**：8 套件 510 cases / 116,476 assertions 全过；基线 `after_parallel` 与 `after_parallel2` 均 83 文件逐字节一致（`baseline_compare ok=True`）；health 7/7 与 `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_units --strict`、`git diff --check` 全过。
- **未验证/局限**：评估集无 S 单元，S 路径只做代码路径审查（与 V 同一守卫）；无真实 AI 参与；A/B 在后台负载下进行，绝对 wall 不可与 §2 直接比较。

## 6. 解读与建议（不改代码，仅基于本轮实测）

1. **速度目标**：单页 P 全流程 1.6–1.7 s（≤2 s），V 0.27–0.44 s/页；瓶颈在串行的 decode/purify/skeleton（V 是 purify），而不是线程数。继续提速应针对这些阶段及其预取重叠，或减少 review 页投影/audit 成本，而不是提高 `AIAOMR_THREADS`。
2. **内存目标**：直接最大 645 MB、全量评估并发峰值 980 MB，均在 ≤1 GB 内。真正推高峰值的是 review full + 默认窗口 8 的整页/多页缓冲；需要 review 时 `--window-systems 1–2` 可把 P 峰值降 32–43%；不需要 review 时直接 `--no-review`（峰值 −41~−60%、wall −37~−45%，此时再降窗口无明显内存收益）。
3. **并行预算**：默认 8 合适；T=4→8 收益已很小（kletka 1.66×→1.80×、hanabi 1.45×→1.49×），无需再调大。`jobs=4` 评估用 T=3 是合理的（峰值树约 1 GB）。
4. **离线评估计费**：stub auto 让 36 单元 sweep 从 82.4 s 变 112.9 s（+37%）；CI 只测性能时用 class hint，需 class 校验时再开 stub auto。
5. **如需继续优化（另立题）**：本轮数据支持优先看 ① P review 页投影/写出（`plan_b` +4.31 s、+274 MB；`kletka` +0.73 s、+304 MB）；② V purify（`tenshi` 1362 ms、`nan_hai` 498 ms）；③ P 大页 decode/purify/skeleton（`plan_b` 各 2.2–2.6 s）。这些是既有结构成本，不在本轮 OOP 清理范围内。

## 7. 与历史报告的对照（仅参考，不作提速结论）

- 2026-12-28 [round 5](20261228_perf_system_direct_round5.md) 报告：`kletka plain measure` 0.96 s / 242 MB；`plan_b full eval+review` 24.9 s / 643 MB；`plan_b plain write` 13.5 s / 431–464 MB。本轮：`kletka plain write` 0.90 s / 204 MB；`plan_b full_dump` 13.1 s / 633 MB；`plan_b plain write` 7.29 s / 371 MB。
- 绝对值不可直接比较：round 4/5 明确记录了机器负载波动（0–68）与时间漂移，且命令/版本/负载/并发不同。**可比的只有量级和内存峰值**：`plan_b` 全流程峰值 645 MB vs round 5 643 MB 基本一致；当前依旧远低于 2026-11-21/12-25 的旧高水位（`plan_b` 曾 1.9 GB，T4 前）。本报告不声明相对历史有任何提速；最终树也没有性能相关代码改动。

## 8. 局限

- 单机单次会话；后台 DSH/IDE 空闲占用 8–13%；未锁定电源模式/CPU 频率；绝对 wall 会漂移，小差异（<5%）视为噪声；部分配置只有 1–2 次（阶段停点、plan_b/tenshi、窗口/线程 sweep），仅用于量级与内存结论。
- 无真实 AI（未连网）；无 S 类评估单元（评估集暂无 S）；无火焰图/采样 profiler（只有 CLI 阶段计时与既有 perf 报告）；阶段计时不可相加（decode 预取重叠、review 未分桶），内存与时间分开测量。
- 全量评估的 pass/fail/pending 是快速测速模式的结果，不是质量评估；未跑 `--deterministic`、完整质量门或 C4。
- 未对 `--window-systems 1–2` 或线程变化做输出等价性对拍（本轮只测速；这些是既有 CLI 参数，未改代码）。

## 9. 复现

测量脚本与原始数据都在 `build/tmp/perf_current/`（已忽略，不入库）：

```powershell
# 直接 CLI 矩阵（full/plain/full_dump、阶段停点、窗口、线程；84 次运行，约 5 分钟）
.venv/Scripts/python.exe build/tmp/perf_current/run_perf.py direct
# plan_b 小窗口补测
.venv/Scripts/python.exe build/tmp/perf_current/run_perf.py planb_windows
# 全量评估 sweep（stub auto / class hint）
.venv/Scripts/python.exe build/tmp/perf_current/run_perf.py assessment sweep
.venv/Scripts/python.exe build/tmp/perf_current/run_perf.py assessment-hint
# 汇总
.venv/Scripts/python.exe build/tmp/perf_current/summary_numbers.py
```

原始文件：`runs.jsonl`（逐次 wall/CPU/peak_wset/peak_pagefile/timings）、`runs/<case>/<label>/stdout.jsonl`、`assessment/{sweep,hint}/report.json`、`direct.log`/`assessment.log`/`assessment_hint.log`。单次 CLI 命令形如：

```powershell
build/ninja/src/cli/aiaomr.exe run --input assessment/P/bass/kletka/images --out build/tmp/perf_current/runs/kletka/full-r1/out --class P --provider stub --stub-path tools/assessment/fixtures/stub/P --review-root build/tmp/perf_current/runs/kletka/full-r1/review --json --until write --review --review-level full
```

产品代码、阈值、truth、`archive/`、`assessment/V/` 均未改动；本轮只新增本报告文件。
