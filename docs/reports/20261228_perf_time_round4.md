# 时间性能 Round 4：被否决/搁置方案复审——phase-aware OpenCV 线程预算（2026-12-28）

前置：`docs/archive/reports/20261227_perf_time_round3.md`（round 3，提交 `bc50cf71` + `8eae34ed`；最终 exe
`5EE083CB`）。本轮用户要求「再看看过去有没有被否决的方案，分析，换个角度再做一遍看看」。
环境：Windows 20 逻辑 CPU / 31.7 GiB；不改变阈值/判定/truth/输出格式；无新 config/spec 键；输出逐字节等价。
代码起点 `8eae34ed`（工作树干净）。

提交：harness `\\?\` 清理修复 `892651ef`；本轮 E2 + 本报告/文档提交（消息
`perf: single-thread OpenCV inside outer-parallel phases`，见 `git log`）。最终 exe =
`build/ninja/src/cli/aiaomr.exe` SHA-256 `AF73C574516F4AA5465BABE8F21B1DDC5B1D7806ACAA6D8F33FFC1994A0C4DC7`
（4,281,344 bytes，00:32:36；前版 `5EE083CB` 只读备份 `build/tmp/perf_r4/aiaomr_5EE083CB.exe`）。

## 0. 结论摘要

- **E2（保留）：并行区内 OpenCV 池收 1（phase-aware），串行段保持 `min(hw,8,2n)`。**
  - 34 单元 sweep（T=3，`--until measure --jobs 4 --no-deterministic`）vs 上一版 `5EE083CB`：
    **CPU −12.6%（两对相邻 −12.7% / −12.5%，稳定）**；**wall 中性/不确定**（一个窗口均值 −8.7% 但含
    prev 离群 83.63 s；另一窗口均值 +4.4% 但全程存在强烈时间漂移，连未改动的 decode/skeleton 也
    +3~+11%）。不把 wall 当收益声明。峰值 tree/child 约 −0.9%/−1.3%（噪声内）。
  - 分阶段（sweep3，E2 vs TAB-only 同源）：measure **−9.9%**、audit −11.5%、rests −6.7%、dump
    **−6.4%**、staff −0.6%；skeleton/purify/decode 的 ±3~5% 为噪声（E2 不改其线程数）。
  - direct plan_b（T=3，harness 同命令，3 对交替）：rep2/3 **wall −0.6%、CPU −15.1%**；rep1
    冷启动两者都慢（prev 27.28→cand 18.98 s），CPU 三对全部下降。
  - 串行 cv 预算扫描（probe env `AIAOMR_CV_THREADS`，T=3）：cv6 94.28 s/673.3 CPU → cv8
    95.23/702.4（+1.0%/+4.3%）→ cv12 98.72/717.5（+4.7%/+6.6%）→ **保持 cv=2n（T=3→6）**。
  - 等价性：sweep3、sweep4 的 34 单元 review 树对 prev **data 差异 0**（仅 review 根 noise），
    statuses 逐单元一致（17 pass/12 fail/5 pending/0 error）；direct plan_b rep2/3 的
    out/review/events/stdout-text/stderr **PASS**；8 个 C++ 套件 470/110,919、pytest 131/1、health 7/7。
  - 含义：E2 把 12-21 S2 发现的「单格 OpenCV 多线程只烧 CPU、几无墙钟收益」从**全局 cv=1（伤串行
    tail，已 NO-GO）**改成**只在外部已并行的区域收 1、串行 tail/purify/skeleton 保留预算**。收益是
    **CPU/能耗**，wall 由串行阶段主导，基本不变；没有把它包装成 wall 提速。
- **E1（回退）：TAB slide 扩展视图安全去重**（12-25 建议 #4 / round 3 只做了一半）。保持 Hough
  输入逐像素不变，只去掉扩展 RGB 拷贝与扩展图整幅 min/max、空块/无邻域早退。34 单元 review 树
  等价 PASS；ABBA：prev 74.86 s/720.7 CPU → cand 74.58/728.0（**wall −0.37%、CPU +1.0%**；measure
  桶 38.07→37.81 s = −0.69%，逐单元 ±6% 噪声）。无实测收益 → **回退**（证据保留）。
- **E3（不重开）：staff T4 8U ink**（11-21 的 NO-GO，重开条件：template_* 仍 >40% staff 且
  OpenCV 4.10 C++ 微基准 ≥1.3×）。现 staff 子计时 newH：template_solid 5.21 + hollow_small 4.83
  + hollow_large 4.76 = 14.80 s / staff 子项合计 61.20 s = **24.2%**（baseF 22.7%），未达 40%；
  candidates 24.5%、preprocess 23.9% 仍更高。条件不满足，维持不做。
- **其余被否决/搁置项**（§5）：skeleton/purify 页级并行、灰度/颜色量化、review PNG 压缩 6→1、
  rest_dots 共享/ROI、rest scan_line、rows.symbols、head coarse buffers、AVX2/LTCG 等：本轮只做
  分析与结论（不改代码）；11-28 §13「被否掉的候选」复核后维持否定。
- **附带修复：assessment harness `\\?\` 清理路径**（`892651ef`）：`Path.resolve()` 偶发返回
  `\\?\E:\...`，`_clean` 用带前缀路径对无前缀受控根比较 → 有效 unit 目录被误报
  `UnsafeCleanError`（baseD/newT3 及本轮 baseA 的 doukoukai/eternal_flame）。比较前剥离扩展前缀，
  删除仍用原 resolve 路径（保留长路径支持）；新增带前缀单测；pytest 131 passed / 1 skipped。修复后
  sweep2/3/4 共 12 个 34 单元 rep 均无该错误。
- **过程/环境**：本轮 23:43–00:11 机器为**安静模式**且 23:48:19–23:53:24 系统**休眠**（事件日志
  Kernel-Power 42/107、Power-Troubleshooter 1）；期间 `perf_r4/sweep/{baseA,candA,candB}`、
  `sweep2/prevA` 的计时全部作废（休眠被计入计时：candA 的 schubert 309.7 s、staff 292.6 s；安静模式
  prevA 304.5 s / CPU 1164 s）。00:11 用户插电并切回**野兽模式**后，本报告所有 A/B 均在 AC+野兽、
  无游戏、keep-awake 下采集；绝对 wall 仍漂移 ~72→90 s，故只用同窗相邻对与 CPU 作判断。

## 1. 复审清单（历史否决/搁置 → 本轮角度 → 结论）

| # | 历史方案/否决 | 当时条件 | 本轮角度 | 结论 |
| --- | --- | --- | --- | --- |
| 1 | OpenCV 线程 S2（12-21/22）：cv=1 伤串行 tail +19–27%，最好 +9.7% 且有 V 回退 → NO-GO；保持外层 8 + OpenCV 默认 | 单进程 staff、外层 8；未测 jobs=4 多进程 | round 3 `min(hw,8,2n)` + harness T=3；本轮 **phase-aware**：仅外层并行区内 cv=1，串行段保留预算（旧 11-28 X1「worker 内 cv=1」的可行化） | **E2 保留**：CPU −12.6~−17.4%，wall 中性；等价/测试全过 |
| 2 | TAB slide 两视图重复 min/max + band + Hough（12-25 建议 #4；round 3 只落地 base band-ink 复用，`tab_slides.cpp` 试验回退） | 未证明等价；base/extended 采样不同 | 保留 Hough/输入不变，只去扩展 RGB、整幅 min/max；空块/无邻域早退 | **E1 回退**：等价但 wall −0.37%/measure −0.69%，无收益 |
| 3 | staff T4 8U ink（11-21，默认不做） | 8U≈1.0×；条件 template_* >40% + C++ ≥1.3× | 现 staff 子计时量级核对 | **不重开**：templates 24.2% <40% |
| 4 | rest_dots 每格重算纯谱线 mask + 整帧 clone + 全格 CC（perf round2 §4；round 3 ROI 试验回退） | 小项；ROI 不保等价 | 可复用 `ink_full`/line mask、减少 clone；先量级 | 分析：≤~1 s 量级，低优先；不改 |
| 5 | staff `head/scan` coarse `response_buf/mask_buf` 未复用；未用 centroids；`make_row_subcrop` 深拷 | perf round2 §4；自写 CC 风险 | 先量级 | 不改（残余） |
| 6 | staff preprocess accidental glyph / 同格多次 Otsu（12-22 下一步；11-28 X4） | 未做；跨层共享需 API | preprocess 23.9%、candidates 24.5% | 留待后续（非“被否决”） |
| 7 | skeleton 按页平行（12-23「不作为首选，除非算法优化后仍不够」） | warning/顺序强；单页 P 为主 | 现 skeleton 37.4 s（T=3，单线程） | 不在本轮（大改，另立项） |
| 8 | purify P5 跨页/帧并行（12-22 条件项；P2–P4 后 −54%，未实现） | 无 ≥15% 收益不做 | purify 40.7 s（T=3，cv 限流 +6.8%） | 不在本轮（另立项） |
| 9 | 颜色量化/灰度（perf round2 §4；11-21 S2 P 页灰度） | 颜色证据被 ui_barline/audit 消费；改 Image 语义 | 内存非时间 | 不做 |
| 10 | review PNG 压缩 6→1（11-29 P1） | 改 PNG 字节 | 字节等价硬约束 | 不做 |
| 11 | `measure_crop_input` 每格 5 图（perf round2 §4） | round 3 已用 `measure_read_input` 投影部分解决 | — | 已部分解决 |
| 12 | `rows_by_cell[target].symbols` 镜像；`rest scan_line`；`rows.symbols` 重读（需 API） | 小 / 未做 / API | — | 不改（残余） |
| 13 | AVX2/LTCG（11-28 X2）；ImageView 统一（X3） | 未评估 / 大改 | — | 另立项，不做 |
| 14 | 11-28 §13「被否掉的候选」 | 逐条非问题（static 模板缓存、map 派发、crop 拷贝…） | 复核无新证据 | 维持否定 |

## 2. E1：TAB slide 扩展视图去重（试做 → 回退）

- 改动（均已在最终树回退）：`TabBand`/`TabScan` 记 `band_min/band_max`（`build_tab_band` 已扫过整图）；
  `merge_margin_slides` 不再 `extended_slide_image` 拼整张 RGB、不再对扩展图整幅重扫 min/max，而是
  base min/max + 只补扫左右邻域条（缺行按旧图 255 白填充）、带内逐像素按同一 cut 生成 ink，再交同一
  `detect_slides_in_ink`（Hough 输入逐像素相同）；无块/无邻域/线数<2/spacing 非法早退。手工构造的
  TabScan 回退旧路径。
- 等价：`perf_r4/sweep/candA`（TAB 候选）vs `sweep_clean/newH`（5EE083CB）review 树 34 单元 **PASS**
  （data 0、missing/extra 0）；`perf_r4/candA_vs_newH_tree.txt`。
- ABBA（`perf_r4/sweep2`，prev=5EE083CB / cand=C4F907EF，野兽+空闲 00:11–00:17）：

| rep | wall_s | cpu_s | tree MiB | child MiB | thr |
| --- | ---: | ---: | ---: | ---: | ---: |
| prevA | 74.93 | 709.58 | 2529.2 | 731.3 | 17 |
| prevB | 74.78 | 731.81 | 2509.0 | 728.3 | 16 |
| candA | 74.65 | 729.91 | 2441.6 | 730.6 | 16 |
| candB | 74.50 | 726.16 | 2468.0 | 728.1 | 16 |

- 均值：wall 74.855→74.575（**−0.37%**）、CPU 720.70→728.04（+1.0%）；measure 桶 38.07→37.81 s
  （−0.69%），per-unit 从 plan_b −6.2%/tenkyuu −6.7% 到 +4~+8% 不等，属噪声。tree 下降 ~65 MiB
  但落在前版 2470–2542 区间，不单独归因。
- 结论：**回退**。剩余成本在 Hough 与带/墨迹追踪本身；只去扩展图拷贝/min-max 只值 ~0.3 s（0.4%），
  不值得 100+ 行代码与新字段。证据：`build/tmp/perf_r4/sweep2/**`、`aiaomr_C4F907EF.exe`。

## 3. E2：phase-aware OpenCV 线程预算（保留）

### 3.1 改动

- 新增 4 个本地 RAII `ScopedOpenCvSingleThread`（保存 `cv::getNumThreads()`，>1 时 `cv::setNumThreads(1)`，
  函数退出/join 后恢复）：
  - `src/measure/api/parallel_cells.hpp`：`parallel_for_cells` 并行区（measure 读、staff 读、相邻对、
    row_cells 首循环）；
  - `src/measure/staff/staff_common.cpp`：`parallel_for_pairs`（相邻对 staff 补检）；
  - `src/common/review/internal.hpp`：`parallel_for_outputs`（`write_review` 页 render+encode）；
  - `src/skeleton/api/json.cpp`：`parallel_for_outputs`（`dump_crops` 裁片 PNG encode）。
  - staff_common 用本地副本（`staff/shared → api` 的 include 被层门禁止）；`staff_common.cpp` 301 行，
    档位 S→M（`tools/file_size_tiers.py`）。
- 串行段（decode、purify、skeleton、cross-measure/跨小节 tail、非并行输出）仍用 `common/image.cpp`
  的预算：默认 `min(hw,8)`；`AIAOMR_THREADS=n` 时 n≤1→1、否则 `min(hw,8,2n)`（T=3→cv6）。
- 没有新增 env/config/API；没有持久池；调用线程参与取任务、按 index 归并/错误顺序/PNG 参数均不变。
  `cv::setNumThreads` 是进程全局；仅在调用线程进入并行 helper 时切换、join 后恢复；helper 不嵌套调用
  （嵌套时 previous=1 也安全）。
- 层的检查：`check_layers --strict-submodules` 0、`check_format` 0（E2 最终）。

### 3.2 等价性

- `sweep3/candB`（E2+TAB 9DA60A83）vs `sweep3/prevA`（C4F907EF）：review 树 **PASS**。
- `sweep4/candA`（E2 最终 AF73C574）vs `sweep4/prevA`（5EE083CB）：review 树 **PASS**；4 个 rep
  statuses 均 17 pass/12 fail/5 pending/0 error。
- direct plan_b rep2/3：out/review/events/stdout-text/stderr **PASS**（`planb_direct/prev/repN` vs
  `cand/repN`，`compare.py out`）。rep1（冷启动）未单独比。
- 8 个 C++ 套件在最终 exe AF73C574 上：common 73/7、purify 1325/60、recognition 360/29、skeleton
  88,182/79、measure 14,848/129、assemble 1,251/73、writers 458/32、cli 4,422/61 → **470 cases /
  110,919 assertions** 全过；pytest **131 passed / 1 skipped**（新增 harness 前缀测试）；health 7/7。

### 3.3 34 单元 sweep A/B

**窗口 1（`perf_r4/sweep3`，TAB-only C4F907EF vs TAB+E2 9DA60A83；野兽+空闲 00:17–00:23）：**

| rep | exe | wall_s | cpu_s | tree MiB | child MiB | thr |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| prevA | C4F907EF | 75.15 | 726.08 | 2462.4 | 731.9 | 16 |
| prevB | C4F907EF | 83.63 | 733.22 | 2523.8 | 726.0 | 16 |
| candA | 9DA60A83 | 73.40 | 612.53 | 2516.1 | 719.8 | 17 |
| candB | 9DA60A83 | 71.53 | 593.19 | 2504.2 | 722.0 | 16 |

- CPU 729.65→602.86（**−17.4%**）；wall 79.39→72.47（−8.7%，但 prevB 83.63 为离群；相邻
  prevA→candA −2.3%）。分阶段（两 rep 均值，s）：measure 39.05→35.20（**−9.86%**）、audit
  35.06→31.04（**−11.48%**）、rests 40.67→37.94（−6.71%）、dump 30.00→28.07（**−6.42%**）、
  staff 28.26→28.10（−0.57%）、skeleton 39.30→37.37（−4.90%，E2 不改 skeleton 线程，噪声）、
  purify 41.31→40.07（−3.01%）、decode 28.09→26.76（−4.72%）；单元 dur 和 250.6→237.6 s（−5.2%）。
- 与 12-21 S2 的“单格 OpenCV 多线程只烧 CPU”一致：去掉并行区内的 OpenCV 线程后，measure/audit/
  rests/dump 的累计 CPU 明显下降；wall 变化落在噪声/离群范围内。

**窗口 2（`perf_r4/sweep4`，最终 AF73C574 vs 5EE083CB；野兽 00:34–00:40，存在强时间漂移）：**

| rep | exe | wall_s | cpu_s | tree MiB | child MiB | thr |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| prevA | 5EE083CB | 88.42 | 756.81 | 2522.5 | 726.2 | 16 |
| prevB | 5EE083CB | 72.72 | 709.33 | 2513.5 | 730.8 | 16 |
| candA | AF73C574 | 90.53 | 660.50 | 2493.5 | 718.2 | 19 |
| candB | AF73C574 | 77.65 | 620.30 | 2496.4 | 719.8 | 16 |

- CPU：733.07→640.40（**−12.6%**；两对相邻 −12.7% / −12.5%）；**wall：80.57→84.09（+4.4%）**，但
  该窗口存在明显时间趋势（88.4→90.5→77.7→72.7 s，后段整体更快；分阶段里 E2 不改的 decode
  +10.6%、skeleton +3.1%、staff +11.2% 也同向上升），**不能归因于 E2**；按“wall 中性/不确定”处理，
  不声明 wall 收益。tree/child 2495/719 vs 2518/728.5（−0.9%/−1.3%，噪声）。
- 说明：两个窗口的 CPU 方向一致、幅度 −12.6%~−17.4%；wall 的符号随环境漂移（−8.7% / +4.4%），
  因此把 E2 记为 **CPU 优化**。若只关心 wall，E2 可留可去；保留它的理由是 CPU/能耗/并发余量，
  且与 round 3 的 CPU −45% 路线一致（叠加后相对 base 的 CPU 降幅约 −50%）。

### 3.4 direct plan_b（T=3，harness 同命令；`build/tmp/perf_r4/planb_direct`）

| rep | prev 5EE083CB wall/cpu | cand AF73C574 wall/cpu |
| --- | --- | --- |
| 1（冷启动） | 27.28 s / 64.89 s | 18.98 s / 44.52 s |
| 2 | 15.12 / 43.23 | 14.68 / 34.56 |
| 3 | 14.21 / 39.12 | 14.47 / 35.34 |
| 2–3 均值 | **14.665 / 41.18** | **14.575 / 34.95**（wall −0.6%、CPU −15.1%） |

- 每对 CPU 都下降（−31%/−20%/−10%）；wall 在 rep2/3 基本持平，rep1 冷启动差异不用于结论。
- 分阶段 rep2/3：measure 2477.9→2461.3 ms（−0.7%）、staff 1482.5→1629.2（+9.9%，噪声/顺序）；
  rep1 cold 的 measure 4269.8→3164.8、dump 5301→3698 不作收益。
- 等价：rep2/3 `compare.py out` PASS（out 16 exact + 1 timing、review exact、events/stdout-text/
  stderr 相等）。

### 3.5 串行 cv 预算扫描（probe，`AIAOMR_CV_THREADS` 仅临时 build）

| 串行 cv（T=3） | reps | wall_s | CPU_s |
| --- | --- | ---: | ---: |
| cv6（现公式 2n） | 2 | 90.54 / 98.02（均值 94.28） | 663.27 / 683.33（673.30） |
| cv8 | 2 | 94.58 / 95.87（95.23；+1.0%） | 705.42 / 699.38（702.40；+4.3%） |
| cv12 | 1 | 98.72（+4.7%） | 717.53（+6.6%） |

- 顺序 cv6a→cv8a→cv12a→cv8b→cv6b，含时间漂移，但 cv6 两 rep 均最低/接近最低；**保持 `2n` 公式**。
  该 probe hook 已在最终树移除（`image.cpp` 无改动）。

## 4. E3：staff T4 8U ink 重开条件（不重开）

- 11-21 条件：template_* 仍占 staff >40% 且项目 OpenCV 4.10 C++ 微基准 ≥1.3×；或 cell 并行/内存
  带宽成为瓶颈。旧 python cv2 5.0 微基准 8U≈1.0×。
- 当前 staff 子计时（`staff.done.timings_ms` 34 单元累计）：
  - baseF：candidates 23.43 s、preprocess 15.44、templates 15.54（solid 5.54 + small 5.02 + large
    4.98）、connectors 7.41、dots 2.94；template 占比 22.7%。
  - newH（5EE083CB，T=3）：candidates 14.98（24.5%）、preprocess 14.61（23.9%）、templates 14.80
    （solid 5.21 + small 4.83 + large 4.76，**24.2%**）、connectors 7.99、dots 3.09、postprocess 3.13。
- template_* 24.2% <40%，第一条件不成立；8U 量化还有翻转阈值附近候选的正确率风险 → **维持不做**。
  若未来 staff 再成瓶颈，先看 preprocess（23.9%）与 candidates（24.5%）。

## 5. 其余被否决/搁置项（本轮只分析，不改）

见 §1 表。要点：

- **skeleton 按页并行**（12-23「不作为首选」）：现 skeleton 37.4 s（T=3，单线程）是最大剩余项之一；
  warning/measure 顺序与单页 P 的结构使其不适合本轮小改；若做需单独设计（页/systems 级顺序合并、
  峰值与 warning 顺序验证）。
- **purify 跨页/帧并行**（12-22 P5 条件项）：现 purify 40.7 s（T=3）；V 帧拼接/滚动分段与 P 页顺序
  约束、review/dump 保序使其复杂度高；E2 的 CPU 余量可作后续基础，但本轮不做。
- **灰度/颜色量化**：P 页面 chroma 像素少但仍被 ui_barline/audit 颜色证据消费，改 `common::Image`
  语义风险大；且是内存非时间项 → 不做。
- **review PNG 压缩 6→1**：改变 PNG 字节，与逐字节等价冲突 → 不做。
- **rest_dots / rest scan_line / head coarse / rows.symbols / AVX2**：量级小或需 API/构建改动 →
  记录为残余；11-28 §13 的“被否掉候选”复核后维持否定。

## 6. harness `\\?\` 清理路径修复（`892651ef`）

- 症状：`UnsafeCleanError: refuse to clean uncontrolled path: \\?\E:\...\review\P\<unit>`；baseD（12-27）、
  clean 首次 newT3、本轮 baseA 的 doukoukai/eternal_flame。`_clean` 的 `Path(path).resolve()` 偶发返回
  extended-length 前缀，与无前缀的 `_REVIEW_ROOTS`/受控根比较失败；路径确实在受控单元布局内。
- 修复（`python/aiaomr_assess/cli/cli_run.py`）：新增 `_strip_win_extended_prefix`（处理 `\\?\` 与
  `\\?\UNC\`）；`_base_root`/`controlled_roots`/`review_root_allowed`/`register_review_root`/
  `allow_clean_root`/`_reject_protected_path` 的 cwd/home/`_clean`/`_clean_review_root` 比较前剥离前缀；
  删除仍用 resolve 原路径（长路径保留扩展前缀）。测试：`test_cli.py` 新增
  `test_clean_accepts_windows_extended_prefix`（带 `\\?\` 前缀的合法单元目录能清理）。
- pytest 131 passed / 1 skipped；修复后 sweep2/3/4 共 12 个 34 单元 rep 无 UnsafeCleanError。

## 7. 测试 / 门禁（最终 exe AF73C574）

- C++ 8 套件全过：common 7/73、purify 60/1,325、recognition 29/360、skeleton 79/88,182、measure
  129/14,848、assemble 73/1,251、writers 32/458、cli 61/4,422 → **470 cases / 110,919 assertions**。
- pytest **131 passed / 1 skipped**（2.0 s；新增 1 个 harness 测试）。
- health **7/7 PASS**（format、layers --strict-submodules、config、spec、px --strict、units --strict、
  calibration --strict-evidence）；`git diff --check` 干净；ruff check 通过（cli_run/test_cli）。
- 本轮不改阈值/判定/truth/格式；无新 config/spec 键；`calibration_registry` 不需重建（gate PASS）。
- 文件档位：`src/measure/staff/staff_common.cpp` S→M（301 行；`tools/file_size_tiers.py`）。

## 8. 偏差 / 风险 / 未验证

- **E2 wall 无稳定收益**：两个窗口 −8.7% / +4.4%，环境漂移 > 效果；只能确认 CPU −12.6~−17.4%。
  若评审只接受 wall 改进，可单独回退 4 个 C++ 文件的 Scoped 改动（harness 修复/report 不动）。
- **E2 的机制风险**：`cv::setNumThreads` 进程全局，靠调用顺序（进入 helper→1、join→恢复）保证；
  若未来有嵌套/异步并行调用，需要重新审计（当前 helper 不嵌套；previous=1 幂等）。`parallel_for_outputs`
  的 RAII 在 worker 创建前生效、join 后析构；异常路径恢复靠 RAII。
- **峰值线程**：sweep4 candA 一次 19（其余 16） vs prev 16–17；未观察到内存/正确性影响；E2 名义上应
  减少并行区线程，19 可能是 OpenCV 池重建瞬间或采样；未做线程级追踪。
- **未测**：E2 下 T=2/T=4、default-env direct、jobs≠4、T=1；并行区内 cv=2/3 的折中；rest/head/scan_line
  等残余项；无 soak、无故障注入、无 C3/C4。
- **环境**：绝对 wall 在 72–90 s 间漂移（野兽模式、无游戏，仍受机器/后台影响）；报告只用同窗相邻对与
  CPU；23:43–00:11 安静模式/休眠数据全部作废（见 §0/§9）。
- 未改阈值/判定/truth/输出格式；`8eae34ed` 之后 base 仍为 `060401EC`（只读保留）；E2 前的 round-3 最终
  `5EE083CB` 保留在 `build/tmp/perf_r4/`。

## 9. 复现命令与证据（全部在 `build/tmp/`，不入库）

- `perf_r4/rejected_audit.md`：复审底稿（含 T4 数字、清单）；`perf_r4/design` 无独立文件。
- **E1**：`perf_r4/run_r4_ab.ps1`（作废/休眠）、`run_r4_ab2.ps1`（prev 5EE083CB vs TAB C4F907EF，`sweep2`）、
  `ab2.log`、`candA_vs_newH_tree.txt`；候选 exe `aiaomr_C4F907EF.exe`；回退后的 TAB 改动见 git 历史外的
  `tab_slide_binding_prefmt.cpp` 等临时备份（`perf_r4/`）。
- **E2**：`perf_r4/run_r4_e2.ps1`（C4F907EF vs 9DA60A83，`sweep3`、`ab3.log`）、`run_r4_final.ps1`
  （5EE083CB vs AF73C574，`sweep4`、`ab4.log`）、`run_r4_cv.ps1`（probe cv 扫描，`sweep_cv`、`cv.log`）；
  `planb_direct.py`（direct plan_b，`planb_direct/`）；exe 备份 `aiaomr_5EE083CB.exe`、
  `aiaomr_C4F907EF.exe`、`aiaomr_E2_9DA60A83.exe`、`aiaomr_E2probe.exe`、`aiaomr_E2final_AF73C574.exe`。
- 分析脚本：`perf_r4/{q_ab2,q_e2,q_final,q_st4,q_cells,q_staff_sub,planb_direct}.py`；比较
  `perf_r3/verify/compare.py trees|out`。
- 作废数据：`perf_r4/sweep/{baseA,candA,candB}`（23:43–23:53 安静模式+休眠）、`perf_r4/sweep2/prevA`
  （00:00–00:05 安静模式，prevA 304.5 s）。
- exe SHA 在每次 run 的 `summary.json`/`probe.json` 中记录。

## 10. 交付 / 提交

- 前置：`8eae34ed`（round 3 follow-up；工作树干净）。
- `892651ef`：`fix(assess): normalize Windows extended paths before clean checks`（cli_run.py + test_cli.py）。
- 本轮性能提交：`perf: single-thread OpenCV inside outer-parallel phases`（4 个 C++ 文件 + tier +
  本报告 + plan/文档同步）；C++ 生产改动 **4 文件 +98/−1（净 +97 行）**；staff_common.cpp 301 行 S→M；
  无新文件、无新 API/env/config。
- 文档同步：新建本报告与 `docs/archive/plan/20261228_perf_time_round4_plan.md`；`docs/plan/20261217_remaining_items.md`
  P2-1 追加 E2/T4 条件/harness 修复；`docs/architecture/module_contracts.md` 线程预算段更新
  phase-aware cv1。未入库：`build/tmp/perf_r4/**`。
