# staff 性能优化计划（2026-12-21）

状态：**S0 由 `43493be` 整格候选重构取代完成；S1/S3 于 2026-12-22 落地；S2 评估后 NO-GO**（结果见文末；`S1/S3` 数值为 BLSME 前快照）。范围：`src/measure/staff/**`、`src/measure/api/{cells,parallel_cells}.*`（如确有需要）。
不改公开 API、判定阈值、warning/decision trace 语义；不碰当前并行改动中的 assemble/writers。
性能证据来自当前 Release CLI 在 11 个 dev 单元的 `--until staff` / `--until write --class P|V --no-review --json`
运行；时间有并行负载波动，最终以每步复测为准。

> 下文「基线 / S0–S3」是计划时快照，行号与部分实现描述已随 `43493be` 与 BLSME（`fc8f084`）失效；
> 当前状态与数据以文末「执行结果」、[BLSME B1 结果](../reports/20261222_blsme_b1_result.md) 及
> [HEAD 02e4661 性能基线](../reports/20261222_perf_baseline_02e4661.md) 为准。

## 基线（已测）

- 11 单元 `staff.done.timings_ms` 的 worker 累计：candidates **34.0%**、connectors **26.0%**、
  模板匹配 **28.4%**、preprocess 6.5%，其余约 5%。`candidates` 不含模板匹配时间
  （[scan.cpp:461](../../../src/measure/staff/head/scan.cpp#L461) 已减去三项 template 时间）。
- `connectors` 计时包含 `detect_staff_slides` + `detect_connectors` + `fuse_staff_slide_pairs`
  （[stems_marks.cpp:113](../../../src/measure/staff/symbols/stems_marks.cpp#L113)），不只是 slur。
  11 单元累计 9,660 ms；最差 P/staff_gallery 3,814 ms，night_dancer 1,046 ms，V/da_shi 1,003 ms。
- `verified / accepted noteheads` 合计 **23,534 / 5,466 = 4.31×**；逐单元：
  kletka 2.96、night 5.76、old_man 3.94、parade 5.57、slur_stress 4.90、staff_gallery 3.49、
  da_shi 4.44、hanabi 3.52、stay 4.49、tenshi 3.79、yuai 6.28。目标：同口径尽量压到 **~2×**，
  且不损失已接受符头/truth 召回。
- P/staff 墙钟可达 4.65 s（staff_gallery）；单格耗时长尾明显：staff_gallery p50 75 ms、p95 338 ms、
  max 1,083 ms；`parallel_for_cells` 已是原子取号的动态队列，固定 8 worker 上限。

## S0（先做，紧急）connectors：先砍掉每对符头重复的重活

现状：滑线对扫描和 tie/slur 对扫描都先枚举符头对，然后对每个 ROI 做 `clone + connectedComponentsWithStats`：
- 滑线 `slide_pair_scan.cpp:257`-355（该文件已删）：没有最大跨度上限，
  每对都 `clone` 并 `fit_slide_lines`；`fit_slide_lines` 内再做 CC（同文件 `:127`）。
- tie/slur [connector_scan.cpp:272](../../../src/measure/staff/marks/connector_scan.cpp#L272)-355：
  `max_span_deg=40`（[api.hpp:530](../../../include/aiaomr/measure/api.hpp#L530)），几乎等于所有符头对；
  每对 `clean(roi).clone()`（:289）+ CC（:295）+ 每个连通块的 `profile_component`（:52）。
- 两个扫描还各自建立 clean/pair_clean，`detect_connectors` 又重建一次 clean。

实施顺序：

1. **S0a 零风险预筛**：对 `clean` / `pair_clean` 每格建一次积分图；在两个 pair 循环里先以 O(1)
   查询 ROI 墨迹像素数，为 0 直接跳过 `clone + connectedComponentsWithStats`（零墨迹 ROI 不可能
   产生候选，理论上输出不变）。先打计数器：pair 数、非空 ROI 数、CC 调用数、候选数，确认命中率。
2. **S0b 复用清理结果**：把 `glyph_ink_without_staff_lines` + 抹 stem/beam/flag 的 clean 结果只建一次，
   滑线 / tie 共用基础 clean；只在需要处做必要的小范围修改。不改变抹除顺序和参数。
3. 若 S0a/S0b 后 connectors 仍 >25%：单独评估 **按连通块枚举**（全图 CC 一次，再让组件端点去匹配
   符头）替代每对 CC。此项输出等价性风险更高，必须单独提交/单独验证，不与 S0a 混。

验收：11 单元 `staff.json`/`staff.done` 的符号字段与基线一致（仅计时变化），测试全过；
connectors 累计至少 −40%，staff_gallery 至少 −50%（实测不到就继续量，不虚报）；
若先做 S0a 有输出差异立即回退。

## S1 candidates：调研后把 verified/accepted 压到约 2×

先做只读/临时计数审计（不提交）：

1. 按模板组统计 verified、verify 通过/拒绝原因；统计每个 accepted head 对应多少 verified 候选。
2. 统计候选在 **0.5·deg 去重框**内的空间重复（尤其跨 16 个模板重复命中同一符头）；
   当前 `scan_templates` 只与已 accepted 的 `hits` 去重（[scan.cpp:289](../../../src/measure/staff/head/scan.cpp#L289)、
   :341），没有在 `verify_candidate` 前对全部待复核候选去重。
3. 拆分 `verify_candidate` 内昂贵项：`weighted_zncc_best` 25 个偏移、轮廓/凸包实心度、椭圆 mask、
   外圈白环、空心几何的累计耗时与触发次数。

候选优化方向（按风险从低到高）：

- **A. 复核前候选去重**：按几何中心聚到现有 0.5·deg 去重框，同组只保留 NCC 最高者（不同填充族
  是否可合并由审计数据决定）；先对比“保留 top1 是否仍得到同样 accepted heads”。若改变 accepted，
  不直接上线。
- **B. 观察量按需计算**：保持 decision table 与 trace 输出不变，先算便宜门，只有会进入昂贵检查
  的候选才算 25-shift WZNCC / 轮廓 / 白环；需确保被拒绝候选的 trace（若开启）仍完整。
- **C. 粗筛参数**：只有在 A/B 证明召回不受损、且有 measured 分布/owner 时才调整 NCC 阈值或
  top-k；不拍脑袋改常量（[threshold_policy.md](../../architecture/threshold_policy.md)）。

目标：11 单元合计 verified/accepted 从 4.31× 降到 **≤2.0×**（允许 1–2 个单元略高，但需逐条说明）；
staff 输出、aligned truth、现有测试不回退；candidates 累计耗时至少 −50%。若 A 只能到 3×，
继续 B，不用改阈值来凑数字。

## S2 线程：外层 cell worker 与 OpenCV 内部线程

现象：`AIAOMR_THREADS=1` 时实测 `--until staff` CPU/墙钟仍约 **4.5×**（18.16 s / 4.04 s），
说明 OpenCV 的 `matchTemplate`、`connectedComponentsWithStats` 等内部线程仍在跑；仓库没有
`cv::setNumThreads` 调用。默认外层 8 个 cell worker 会与 OpenCV 内部线程争核；实测 1/2/4/8
外层线程的 kletka staff 墙钟约 2.0/1.7/1.5/1.6 s（有并行负载，噪声较大）。

只做隔离实验，不默认改行为：临时在 `read_staff_cells` 阶段前用 `cv::setNumThreads(1)`（或
等价的 OpenCV 配置），比较外层 4/8/12 线程的墙钟、CPU、输出一致性；也检查对 measure 阶段的影响
（全局设置会传播）。有 ≥15% 稳定收益才单独提交；否则记为“不做”，保留现状。

## S3 其他（后做，按收益取舍）

- 模板匹配占 28.4%：原计划的 `compact_templates` 实验已作废——该字段/分支与 16 模板方案由 B1
  （`fc8f084`）删除，改为每类 1 个 proposal 初筛 + 2 个 verifier 复核；无 truth 证据不调。
- preprocess 6.5%、dots 2%、其余 <1%：除非前两项完成后成为热点，否则不动。
- 共享/减少 `measure_crop_input` 的整格图片拷贝（staff 与 measure 各自投影一遍）：先量峰值内存/墙钟，
  收益 <3% 不做。
- 不新增基于像素/墨占比的 worker 启发式：见下节，当前动态队列已接近最优。

## Worker 启发式分配：先分析结论（不建议做）

临时插桩 7 个单元共 **661 格**，记录每格 `cell_ms`、measure crop 像素数、staff 图 Otsu 后
黑色像素占比、accepted heads（完整数据 `build/tmp/perf_staff_cells/`，临时代码已还原）：

- pooled Spearman：`cell_ms` vs **像素数** = **0.846**（log Pearson 0.865）；vs **Otsu 黑占比** =
  **−0.125**（无稳定正相关，逐单元从 −0.21 到 +0.83 波动）。
- 复合 `px*(0.2+dark)` 的 pooled Spearman = 0.842，power 与单独像素数相同；dark 不是稳定增益。
- 离线模拟当前“按 index 顺序 + 8 worker 动态取号”：7 单元总 makespan **4,465 ms**；
  理想下界 4,241 ms（当前只差 5.3%），oracle 按真实耗时降序 4,291 ms（最多省 3.9%）。
  按像素降序 4,349 ms（省 2.6%）；按 dark 降序 4,556 ms（反而 +2.0%）；按 px*dark 4,350 ms（−2.6%）。
  4 worker 时按像素排序仅省 0.8%。

结论：**不要为 staff 增加像素/Otsu 启发式分配**；先降低单格 connectors/candidates 成本。
若以后单格耗时分布大变，再用同一离线模拟复核。

## 执行与验证

1. 每步先记基线（11 单元 staff.json/计时），改动后逐字节比较 JSON（仅忽略计时字段）；
   如输出改变，必须说明原因并另行决策，不混入性能提交。
2. 顺序：S0a → S0b → S1A → S1B →（可选 S2）→（可选 S3）；S0a 最紧急，先单独提交。
   每步跑 `cmake --build build/ninja --target aiaomr`、相关 `aiaomr_measure_tests.exe`，再跑全量
   C++ 测试（当前 AGENTS 的 8 个 `*_tests.exe` 目标）、pytest、health 7/7、layers default+strict、
   format/config_defaults/spec_counts/px strict/calibration strict-evidence、`git diff --check`。
3. 报告每步：真实墙钟/累计 timings、候选数/接受数、输出差异、生产净行数、未验证项；
   默认无阈值改动（若有，按 threshold_policy 另列 C4/px 证据）。

## 执行结果（2026-12-22，S1 候选阶段）

- 实心候选按 raw NCC 降序复核（空心头保持原序）；复核前丢弃 family gate 以下不可能接受
  的候选；`weighted_zncc_best` 延后到 `decision.accepted` 之后（仅 accepted 的 placement /
  evidence 消费）。这样不依赖 cap/gap 等新阈值，也不改 finalize/refine。
- 11 单元 verified **23,534 → 7,249（verified/accepted = 7,249/5,466 = 1.33×，accepted heads 5,466 不变）**；逐单元 noteheads/
  stems/beams/flags 与基线一致；**11/11 `staff.json` SHA-256 完全一致**。
  唯一有意的观测变化：`staff.done.counts.verified` 下降、`head_decision_trace.json` 因被跳过
  的拒绝候选而条目减少（`staff.json` 不包含这些诊断计数）。
- `candidate` 阶段 worker 累计计时约 **12,520 → 10,867 ms**（约 −13%）；真正剩下来的大头
  是 `collect_coarse_candidates` 里对每个粗峰做的 full-res 小 ROI `matchTemplate`（临时计时：
  staff_gallery refine 2019 ms vs verify 130 ms），本 S1 不做阈值/算法改动，另立后续项。
- 全 11 单元 `--until write`（10 个成功，stay_with_me 仍既有 E_WRITE）：10 个成功单元 total
  **35,031 → 29,968 ms（−14.5%）**，staff 墙钟 **6,462 → 5,447 ms（−15.7%）**；GP5 大小不变。
- 验证：C++ 250 cases / 14,237 assertions 全过、pytest 77 passed、health 7/7；`scan.cpp`
  因新增排序代码 511 行，已在 `tools/file_size_tiers.py` 由 M 改登记为 L。

### 后续 refine 预筛（同日）

- `collect_coarse_candidates` 的 full-res 小 ROI 细化是 candidate 时间的大头。细化前用整格
  `context.ink` 的积分图检查：search 内所有可能的候选 patch 若都不满足后续 `ink_fraction`
  门 `[0.30, 0.88]`，则必然被后续过滤拒绝，直接跳过 `cv::matchTemplate`。阈值不变，
  积分图边界仅留 `1e-9` 浮点余量（宁可多 refine）。未改模板匹配逻辑/分数。
- 11 单元 verified 仍为 **7,249（1.33×）**，**11/11 `staff.json` SHA-256 完全一致**。
  全 10 个成功单元 `--until write`：total **35,031 → 29,785 ms（−15.0%）**，staff 墙钟
  **6,462 → 5,039 ms（−22.0%）**，candidates 累计 **11,667 → 5,292 ms（−54.6%）**
  （含 stay 的 11 单元 candidates 12,519 → 5,873 ms，−53.1%）。
- 因 `scan.cpp` 常量行号移动，按提示用 `.venv\Scripts\python.exe tools/calibration_registry.py --build`
  重建 `tools/calibration_registry.json` / `docs/spec/calibration_registry.md`；无新增阈值。
- 重新验证：C++ 250 cases / 14,237 assertions、pytest 77 passed、health 7/7 全过。

### S3 后续：cross_measure 只造 ink_full（2026-12-22）

- `complete_cross_measure_connectors` 对每对相邻格原本重跑 `prepare_staff_ink`（float、ink_rich
  hysteresis、accidental glyphs、ring_exemption），但后续只消费 `ink_full`（且
  `temp.glyph_exclusions` 已清空）。改为 `to_gray` + `ink_mask(gray, otsu_threshold(gray))`
  直接造同一 `ink_full`，检测逻辑/阈值未改；`src/measure/staff/cross_measure.cpp` 净 0 行
  （+5/−5，271 行）。
- 11/11 `staff.json` 与 `head_decision_trace.json` SHA-256 与 f32acc1 基线一致；11 单元
  `--until staff` 的 staff 墙钟合计 5,573.3 → 3,988.2 ms（−28.4%，026605d 新基线 freeze；
  先前单次 4,148 ms 作废，不再引用）；tail_est 2,883 → 1,478 ms（−48.8%）。
  measure 83 cases/11,823 assertions、CLI 27 cases/494 assertions 通过。

### S2 结论：NO-GO，保留现状（2026-12-22）

- Phase A（零构建 screen，3 单元 × outer 1/2/4/8/12，51 runs，全部 hash 一致）：相对 default:8，
  outer=12 的 staff SUM 中位省 16.0%，但存在顺序/时段漂移、staff_gallery 仅 +3.8%，不作为结论。
  outer=1 时 CPU/wall≈2.9，OpenCV 内部线程确有实质并行；outer=8 的 cells_sum 相对 outer=1 膨胀 2.17×。
- Phase B（临时 `AIAOMR_CV_THREADS` hook，已还原）：P/kletka 校准得 k=1.013——外层=1 时
  OpenCV 20 线程对单格几乎零墙钟加速，只是多烧 CPU；1:8 相对 default:8 仅 +4.6%。
  cv=1 后 tail（串行 cross_measure 失去 OpenCV 并行）上升 19–27%。
- 最佳 cv=1 臂 1:12 全 11 单元 staff SUM 4,003.6 → 3,614.4 ms（+9.72%，2 reps），
  20/22 单元-rep 胜，但 V/da_shi 回退 −2.8%；CPU 86.06→63.91 s（−25.7%）。
  收益 <15% 且有单元回退 → 不采用：默认 outer=8、OpenCV default 保持，不提交 hook。
- 临时 hook 已从 `src/measure/api/cells.cpp` 还原并重编；全部 11 单元 staff+trace SHA 在
  default 配置下与 f32acc1 / 026605d 基线逐字节一致。Phase B 仅作为 CPU 证据留档于
  `build/tmp/staff_threads/phaseB_report.md`。
