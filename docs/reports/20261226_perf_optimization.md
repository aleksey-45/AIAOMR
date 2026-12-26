# v0.5.1 性能优化（一）：measure 简单优化与 skeleton 二次分析/优化（2026-12-26）

对象：`HEAD 329287ae` 及其后的优化提交；基准 exe `aiaomr_base.exe` SHA-256
`7AF30590AC3CA9ACC8831DCB78A8DF53ADB1518530B0B92E35F85D8B414EF162`（未改前），
最终 exe `aiaomr.exe` SHA-256
`610D851035B3B8D65094B6A8D8079A44A9E5E39F46506FC8CB63A63CF2729C32`。
Windows，20 逻辑 CPU / 32 GiB，CLI 默认 8 个 cell worker。

本轮实际落地的提交：

| 提交 | 内容 |
|---|---|
| `c528bed0` | `perf(measure): parallelize cross-measure and cut full-frame copies` |
| `923cc2f9` | `perf(skeleton): reuse line-ink scans and skip geometry-only masks`（O2） |
| `aa5896f7` | `perf(skeleton): cache blank-split lines and reuse text-band CC`（O1+O3） |
| `dd50dc3b` | `chore(calibration): rebuild registry after skeleton perf line shifts`（仅源码行号引用） |

没有改阈值、判定、truth 或输出格式；所有临时 `perf_probe`／`MARKS_PERF` 插桩已还原。
所有生成物在 `build/tmp/perf_opt/`，不提交。

## 0. 结论摘要

- **measure 简单优化**（cross-measure + staff marks）：8 单元 3 reps 的 `--until staff` 中，
  staff 墙钟 **9,779 → 6,008 ms（−38.6%）**，端到端 total **43.8 → 37.9 s（−13.5%）**；
  5 单元 2 reps 的 `--until write` 端到端 total **33.8 → 29.3 s（−13.6%）**。
  16 单元 362 个 JSON dump 文件 + 16 个 GP7 全部逐字节一致；峰值最大仅 +11 MiB（噪声级）。
- **skeleton 二次分析**确认：当前 skeleton 最大成本不是 header 扫描本身，而是嵌套在
  `safe_header_cut` / `find_blank_split` / `ink_band` 下的 **line_ink 全页扫描**（估算约占
  skeleton 40%），以及 **find_blank_split 每格重复求同一系统的线带行**。
- **skeleton O2**（line_ink 核心，`923cc2f9`）：7 单元 2 reps 的 skeleton 合计
  **14,480 → 12,410 ms（−14.3%）**，until-skeleton total −9.1%。
- **skeleton O1+O3**（`aa5896f7`）：相对 O2-only exe，skeleton 再 **−9.6%**；相对原始 base，
  累计 **−19.4%** skeleton（13,605 → 10,960 ms）、until-skeleton total **−11.9%**。
- **最终集成 A/B**（base vs 最终 exe，6 单元 2 reps，`--until write`，交替顺序）：
  wall **24.9 → 21.4 s（−14.1%）**，total **24,429 → 20,947 ms（−14.3%）**，
  skeleton **11,883 → 9,764 ms（−17.8%）**，staff **4,154 → 2,853 ms（−31.3%）**；
  峰值变化 −3.6～+4.4 MiB（无实质上升）。
- 验证：final 对 base 的 16 单元 362 个 JSON 文件逐字节一致；30/30 单元 status + GP7 hash
  与基线一致（25 exit 0；5 个既有失败逐项相同）；CTest **15/15**、pytest **115 passed**、
  health **7/7**；C4 registry 仅行号引用变化并已重建，`--strict-evidence` PASS。

## 1. 基线、方法与测量说明

- 基线 exe 与 optimize exe 均为 `build/ninja/src/cli/` 下同目录构建；A/B 采用同轮交替顺序
  （rep0 base→opt，rep1 opt→base），记录 `wall_s`、`run.finished.timings_ms`、`peak_wset`。
- 峰值内存：`psutil` 20 ms 采样 OS `peak_wset`；1 rep（阶段停点）或每轮 A/B 的多次采样取中位。
- 基线输出：`build/tmp/perf_opt/base_dump/`（16 单元，`--until write --no-review --dump
  --dump-level json`）；`build/tmp/perf_slide_slur_tie/runs/opt_base30/`（全部 30 单元
  `--until write`，25 exit 0）。最终输出：`build/tmp/perf_opt/final_dump/`、
  `build/tmp/perf_opt/runs/opt_final30/`。
- 机器上曾有无关的 oemer/clarinet benchmark 进程占用 CPU；skeleton 的**插桩 profile 轮**
  绝对 ms 被抬高（例如 plan_b skeleton 14.9 s，而正常轮约 3.6–5.1 s），因此只用它的
  **占比和排名**；所有正式 A/B 均靠交替 base/opt 抵消负载并看相对值。
- 本轮不跑 C3/C4/holdout，不做长时间泄漏/线程数扫描；测试是行为/门禁，不是泛化证明。

## 2. measure 简单优化（`c528bed0`）

### 2.1 改了什么

来自 2026-12-25 性能报告的结论：cross-measure 是 staff 墙钟的 39.7–42.1%，而
`connectors` 桶中 slide 49.4%、connector 44.0%、clean 4.2%、prep 2.1%、fuse 0.2–0.7%。

1. **cross_measure.cpp：去掉整份 `MeasureInput temp = left_crop` 深拷贝** 和
   `temp.image` / `temp.staff_image` 两份 combined RGB 副本；只保留局部 `staff_lines` 与
   拼接图；删掉从未读取的 `origin` 向量及参数。
2. **独立相邻对并行**：每对只写 `symbols[i+1].connectors`，读 `symbols[i]`/`symbols[i+1]`
   的只读字段；按 pair 下标存各自新增弧，join 后按原 index 顺序 move-append，
   去重对右格已有 connectors + 本对已接受弧，保持与串行一致的顺序/内容。
   worker 池在 `staff_common`（`parallel_for_pairs`），与 `api/parallel_cells.hpp` 同口径：
   `min(hardware, 8)`、`AIAOMR_THREADS` 可覆盖、1 退回串行（无法 include api 内部头的
   staff 子模块复用）。
3. **staff marks 少克隆**：`connector_source = std::move(mark_clean)`（去掉每格一次整帧
   clone）；`detect_connectors(cv::Mat arc_ink)` 按值接收可丢弃工作副本、原地抹符头框
   （去掉内部 clone；所有 3 个调用点传 `std::move`）；slide 内部 clone 保留（提前抹符头
   再 `bridge_stem_gaps` 不能保证逐字节等价）。
4. `test_connector_scan` 调用点同步 `std::move`；无新增行为测试（现有 measure 测试已覆盖
   connector 与 cross-measure；输出对拍是主回归证据）。

### 2.2 A/B 与等价

**`--until staff`，8 单元 × 3 reps（交替，中位）**

| 单元 | staff base→opt (ms) | Δ | total base→opt (ms) | Δ | peak base→opt (MiB) |
|---|---:|---:|---:|---:|---:|
| doukoukai | 1760.7 → 897.6 | −49.0% | 6118.5 → 4948.1 | −19.1% | 1127.5 → 1131.6 |
| go_go_maniac | 1907.1 → 983.2 | −48.4% | 7372.2 → 7078.1 | −4.0% | 1204.8 → 1214.8 |
| kletka | 220.6 → 139.7 | −36.7% | 1382.9 → 1246.7 | −9.8% | 301.2 → 303.7 |
| night_dancer | 812.5 → 467.6 | −42.4% | 3194.0 → 2914.7 | −8.7% | 648.0 → 653.1 |
| plan_b | 2276.2 → 1730.6 | −24.0% | 12006.0 → 9973.2 | −16.9% | 1946.4 → 1957.5 |
| slur_tie_slide_stress | 227.2 → 149.2 | −34.4% | 1223.8 → 1178.0 | −3.7% | 256.3 → 256.7 |
| staff_gallery | 627.3 → 419.1 | −33.2% | 2766.8 → 2641.0 | −4.5% | 580.9 → 581.4 |
| tenkyuu | 1947.4 → 1220.5 | −37.3% | 8908.9 → 7166.9 | −19.6% | 1487.4 → 1487.7 |
| **合计** | **9779.2 → 6007.6** | **−38.6%** | **42973.1 → 37146.9** | **−13.6%** | **max 1946.4 → 1957.5（+0.6%）** |

- `connectors` worker sum 5,887→4,757 ms（−19.2%）；写轮 `connectors` worker sum 因 2 rep
  外部负载波动 +7.1%，不可靠，以 3-rep staff 轮为准（尤其 night 写轮 rep0 811.7 vs rep1 366.6 ms）。
- **`--until write`，5 单元 × 2 reps**：wall **33.8 → 29.3 s（−13.6%）**、total
  **33,117 → 28,713 ms（−13.3%）**、staff **5,706.7 → 4,254.9 ms（−25.4%）**；
  peak max 1946.8→1946.2 MiB（−0.0%）。
- 输出等价：16 单元 base vs final **362 个 JSON 文件全等**（`compare_outputs.py`：
  compared=362, differing=0），16 个 GP7 SHA 全等；`AIAOMR_THREADS=1` 下同样 362/0、
  16/16 GP 全等（证明并行 helper 在串行路径上与 base 顺序/内容一致）。
- 测试：`aiaomr_measure_tests` 120 cases / 12,541 assertions 全过；health 7/7；
  `git diff --check` 0。`build/tmp/perf_opt/measure/REPORT.md` 有完整原始日志与产物。

**结论**：simple 优化的主要收益是把原本串行的、每对重造的 cross-measure 做并行并消掉
深拷贝/重复副本；staff 级墙钟约降三分之一到一半，端到端约 −14%。并行让 cross 瞬态图
最高多约 11 MiB（plan_b），可接受；没有证据支持再设独立并配额。

## 3. skeleton 二次分析（当前 HEAD）

### 3.1 方法

临时 env-gated `perf_probe`（`AIAOMR_SKELETON_PERF=1`）覆盖 19 个文件约 70 个 scope；
7 单元（kletka、night_dancer、staff_gallery、plan_b、tenshi、go_go_maniac、
parade_yorushika）`--until skeleton --no-review`；插桩已全部还原。插桩轮受外部 CPU 进程
影响，下表为**占比/排名**口径；`line_ink.*` 是嵌套调用，不能与顶层相加。
（产物：`build/tmp/perf_opt/skeleton/profile/`、`profile_analysis.txt`。）

### 3.2 结果（7 单元合计，插桩轮 build.total 30,833 ms）

| 层/桶 | ms（嵌套） | 占 build.total | 说明 |
|---|---:|---:|---|
| sys.process | 28,364 | 92.0% | 逐 system |
| ↳ sys.header_cut | 7,195 | 23.3% | 其中 crop.safe_header_cut 6,749（358 calls）、masked_scan 555 |
| ↳ cells.build | 5,605 | 18.2% | cells.fill_rows 4,194；rows.find_blank_split 实际约 4,070（插桩双计） |
| ↳ sys.printed | 4,546 | 14.7% | read_numbers 4,400 = number_tokens 2,493 + printed.light 1,900（159/325 systems） |
| ↳ sys.timesig | 4,207 | 13.6% | 1,263 个 4deg window × (ink_band+CC+template)，约 3.3 ms/window |
| ↳ sys.header | 3,489 | 11.3% | high_clef soft NCC 1,419（377 calls）、fallback_right 558、header_items 752 |
| ↳ sys.marks | 2,274 | 7.4% | text_glyphs CC 900 + ending_components 重复 CC 872 + barlines 284 + text_band 178 |
| ↳ sys.signatures / boxes / UI | 1,039 | 3.4% | |
| page.flatten_cut | 1,919 | 6.2% | |
| page.to_gray | 454 | 1.5% | |
| line_ink family | 嵌套 | — | spans 10,861（8,974 calls）、mask 9,903（7,016 calls）、dark_core 4,175（98,760 calls）、gray_span 5,013（42,345 calls）、ink_band 1,657（4,188 calls）；估算 exclusive 约 12.3 s ≈ 40% of build.total |

确认的热点排序：

1. **line_ink 核心**：`line_has_dark_core` 逐行 `nth_element` 求中位（4.2 s）+
   `gray_line_span` 逐行 `nth_element`（5.0 s）；同一线带被
   `line_ink_spans` / `line_ink_mask` / 各消费者重复调用；`dark_core` 在 mask 中又算了
   一遍。这是最大成本，不是 header 切割算法本身。
2. **find_blank_split 每格重算同一系统的全宽 `line_ink_spans`**（实际约 4.1 s）：
   同一个 system 中所有 box 的 `(gray, cut, 0..width, staff_lines, tab_lines)` 完全相同。
3. `crop.safe_header_cut`（6.7 s，其中大部分即 #1）只为取几何 spans，却构造整张逐像素
   `erased` mask；`header_cut.masked_scan` 0.55 s。
4. `marks.ending_components` 重复 `glyph_components(text_band)`：0.87 s。
5. 下一档：`printed.light` 1.9 s（只部分单元）、`meta.high_clef` 1.4 s、`sys.timesig`
   窗口 4.2 s、`page.flatten_cut` 1.9 s。
6. **证伪的旧假设**：`crop.expand_ink`/`expand_ledger` 合计仅 0.13 s，`printed.multirest`
   0.14 s，`page.polish` 0.05 s；这些不值得先动。

## 4. skeleton 优化落地

### 4.1 O2：line_ink 核心复用与 geometry-only spans（`923cc2f9`）

6 文件 +113/−69：`system/line_ink.cpp`、`system/common.hpp`、`crop.cpp`、
`api/measure_cell.cpp`、`api/measure_cell_rows.cpp`、`meta/meta_shared.cpp`。

- `analyze_line_ink` 一次扫描同时产出 spans + 每线 `dark_core`。`dark_core` 改由
  该线带逐行 `gray<cut` 计数 `> width/2` 判定：与原 `nth_element` 行中位 `< cut`
  数学等价；删除 `line_has_dark_core` 与 `line_ink_mask` 里的重复 dark-core 计算。
- `gray_line_span` 的行中位改用 256 桶直方图 k 阶统计量（与 `nth_element` 同值）。
- 新增 `line_ink_geometry_spans`，返回与 `line_ink_mask().spans` 相同的 spans（实际
  上下沿 + 横向覆盖 ≥80% 的相邻深墨行扩展），供 4 个只需要几何 spans 的消费者：
  `crop.cpp safe_header_cut`、`measure_cell.cpp next_blank_column`、
  `measure_cell_rows.cpp tab_clef_cut_x`、`meta_shared.cpp score_clef_candidate`；
  它们不再构建无用的逐像素 `erased` mask。`ink_band`/`glyph.cpp` 仍走
  `line_ink_mask` 以保留字形笔画。
- 删除了 `line_ink_mask` 中一个空循环（无行为影响）。

**A/B**（7 单元 × 2 reps，`--until skeleton`，交替）：skeleton 合计
**14,480 → 12,410 ms（−14.29%）**，until-skeleton total **22,753 → 20,684 ms（−9.09%）**；
逐单元 skeleton：kletka −6.95%、night −16.92%、staff_gallery −8.22%、plan_b −17.38%、
tenshi −26.52%、go_go −10.91%、parade −11.64%。`aiaomr_skeleton_tests` 62 cases/901
assertions 全过；16 单元 skeleton.json 精确 SHA == base；5 单元 GP7 SHA == base。

### 4.2 O1+O3：缓存 blank-split 线带行 + 复用 text-band CC（`aa5896f7`）

9 文件 +72/−21：`api/header_cut.cpp`、`api/internal.hpp`、`api/measure_cell_rows.cpp`、
`api/system_plan.cpp`、`system/common.{cpp,hpp}`、`system/marks/{ending,marks}.{cpp,hpp}`。

- **O1**：`blank_split_line_rows(gray,cut,upper,lower)` 把上/下谱带的实际线带行并集抽出；
  `find_blank_split` 新增可选 `precomputed` 参数（默认 null → 旧路径，老调用者/测试不变）。
  `process_system_plan` 对 legacy staff+TAB 系统每系统算一次，经新 `CellContext` 成员
  传给 `fill_legacy_pair_rows`；同 `(gray,cut,0..width,staff/tab_lines)`，行集合逐位相同。
- **O3**：`glyph_components(text_band)` 原来被 `text_glyphs` 与 `detect_endings` 各算一次。
  新增 `filter_text_glyphs(components,...)`；`marks.cpp` 只做一次 CC，未筛选的
  `band_components` 供 ending 括号形状（旧口径），筛过的 `glyphs` 供 pass 数字/token；
  `detect_endings` 签名更新。没有把未筛选与筛选后的集合混用。
- 兼容：`text_glyphs` 保留为 `filter_text_glyphs(glyph_components(band),...)` 包装；
  `find_blank_split` 其余调用者走旧路径。多行走原逻辑（未改）。

**A/B**（7 单元 × 2 reps，`--until skeleton`，交替；O2-only exe → O2+O1+O3）：

| 单元 | skeleton O2→O2+O1+O3 (ms) | Δ | until-skeleton total Δ |
|---|---:|---:|---:|
| kletka | 623.1 → 549.0 | −11.90% | −8.40% |
| night_dancer | 1042.5 → 960.6 | −7.85% | −4.03% |
| staff_gallery | 1227.0 → 1100.1 | −10.34% | −6.40% |
| plan_b | 3861.0 → 3604.9 | −6.63% | −3.61% |
| tenshi | 744.3 → 645.9 | −13.22% | −5.05% |
| go_go_maniac | 3004.1 → 2634.4 | −12.31% | −8.51% |
| parade_yorushika | 1682.8 → 1516.2 | −9.90% | −6.51% |
| **合计** | **12,185 → 11,011** | **−9.63%** | **−5.75%** |

**累计 base → O2+O1+O3**（同 7 单元 × 2 reps）：skeleton **13,605 → 10,960 ms（−19.44%）**，
until-skeleton total **21,663 → 19,090 ms（−11.88%）**；逐单元 skeleton：
kletka −17.22%、night −20.09%、staff_gallery −20.85%、plan_b −15.58%、tenshi −36.54%、
go_go −19.46%、parade −18.48%。
16 单元 skeleton.json 精确 SHA == base；5 单元 `--until write` GP7 SHA == base；
`aiaomr_skeleton_tests` 62/901 全过；check_layers/format/config/spec/units/px 全 exit 0。

## 5. 最终集成验证

### 5.1 最终 A/B（base vs final，6 单元 × 2 reps，`--until write`，交替）

| 单元 | wall base→opt (s) | Δ | total base→opt (ms) | skeleton base→opt (ms) | staff base→opt (ms) | peak (MiB) |
|---|---:|---:|---:|---:|---:|---:|
| kletka | 1.31 → 1.11 | −15.3% | 1229 → 1045 | 666 → 544 | 183 → 119 | 300.8 → 302.1 |
| night_dancer | 2.99 → 2.52 | −15.7% | 2915 → 2455 | 1197 → 959 | 562 → 372 | 648.0 → 652.4 |
| slur_tie_slide_stress | 1.31 → 1.15 | −12.2% | 1254 → 1085 | 725 → 628 | 203 → 132 | 255.2 → 256.0 |
| staff_gallery | 2.87 → 2.43 | −15.3% | 2799 → 2374 | 1376 → 1091 | 465 → 312 | 580.9 → 577.3 |
| plan_b | 9.32 → 8.25 | −11.5% | 9218 → 8147 | 4346 → 3612 | 1359 → 1049 | 1961.5 → 1963.2 |
| tenkyuu | 7.09 → 5.93 | −16.4% | 7014 → 5841 | 3572 → 2930 | 1383 → 869 | 1490.5 → 1490.8 |
| **合计** | **24.9 → 21.4** | **−14.1%** | **24,429 → 20,947（−14.3%）** | **11,883 → 9,764（−17.8%）** | **4,154 → 2,853（−31.3%）** | max +4.4 MiB |

这是 measure + skeleton 改动**组合后的真实收益**（同一轮交替 base/opt）；skeleton/staff
都有明显下降，peak 变化在采样噪声内（最大 +4.4 MiB）。

### 5.2 输出等价、测试与门禁

- `compare_outputs.py build/tmp/perf_opt/base_dump build/tmp/perf_opt/final_dump`：
  **compared=362, differing=0, extra_after=0**（16 单元全 JSON）。
- `opt_base30` vs `opt_final30`：**30/30 单元 status + GP7 SHA-256 完全一致**；25 个成功
  单元 GP7 全等；5 个失败（`parade` target_ambiguous、`seiza` E_WRITE 79/77、piano/
  clarinet 新单元 generic-args 的 `target_ambiguous`/`tracks invalid`）逐项相同，不是回归。
- `aiaomr_measure_tests`：120 cases / 12,541 assertions 全过（measure-opt 轮）；
  `aiaomr_skeleton_tests`：62 cases / 901 assertions 全过；
  CTest（CMake ctest，15 tests）**15/15 passed**（含 health 7/7）；
  pytest **115 passed**；`git diff --check` 0；C4 `--strict-evidence` PASS。
- C4 registry 更新：`tools/calibration_registry.py --build` 后 15 处变化全部为
  `source` / `sample_references.line` 行号（`constexpr_exemptions` 3、`constexpr_rules` 6、
  `sample_references` 6），**无阈值/证据/owner/selection 变化**；`calibration_evidence
  --freeze` 未改 manifest；`docs/spec/calibration_registry.md` + registry JSON 已提交。
- 未验证：`check_tidy` 的 clang-tidy 仍因工具 `analysis_failed` 整体退出 1、无任何诊断
  （非代码 finding）；未跑 C3/C4 评测、holdout、全 30 单元 A/B（仅 6 单元集成 A/B +
  30 单元一次输出/状态）；A/B 为 2–3 reps，外部负载存在；无长时间泄漏测试。

## 6. 下一步建议

1. **skeleton 下一档热点**（O2 后需重 profile）：`sys.timesig` 的 1,263 个 4deg window
   （ink_band+CC+template，profile 4.2 s）、`sys.printed`（number_tokens + printed.light
   4.5 s）、`meta.high_clef` soft NCC（1.4 s）；`page.flatten_cut` 1.9 s 也值得一次采样。
   不建议在未重新 profile 前按旧比例直接动手。
2. **measure 后续**：cross 还可用 per-cell binary 直接拼接替代“RGB 拼接→重新 Otsu”
   （profile 中 concat+gray 约 52% cross）；`connector_scan`/`slide_lines` 的未使用
   centroids 可去掉；`staff` 阶段 `MeasureInput` 全 cell 投影拷贝（前一份报告：P 大页
   staff−skeleton 最大 +768 MiB）仍是内存下一优先，属于 skeleton/api 生命周期改动。
3. 保持每步同轮交替 A/B、输出 hash 与门禁；不要用记录型指标替代真实行为验证。

## 7. 产物索引

- `build/tmp/perf_opt/base_dump/`、`final_dump/`：16 单元 JSON dump（对比用）
- `build/tmp/perf_opt/runs/opt_base30/`、`opt_final30/`：30 单元基线与最终输出
- `build/tmp/perf_opt/measure/`：measure A/B、REPORT.md、原始日志
- `build/tmp/perf_opt/skeleton/`：profile/、ab_o2/、ab_o1o3/、ab_o1o3_inc/、eq_*/、apply_*.py
- `build/tmp/perf_slide_slur_tie/`：前一份 2026-12-25 速度/内存报告的原产物

## 8. 追加尝试（2026-12-26 上午）：StackedDigitBand

按“代码更优雅，或复杂但引入低耦合算法模块”的标准，在 O2/O1/O3 之后做了一轮
post-optimization 复测与一次模块级尝试。最终保留，提交：
`2980c9de perf(skeleton): extract stacked digit reader with exact split pruning`、
`75d7dcc1 chore(calibration): rebuild registry after stacked digit module`。

### 8.1 复测：O2 后当前热点（7 单元，临时 probe，已还原）

7 单元 `--until skeleton`（profiled 轮负载有波动，以下用占比/排名）：

- `line_ink` 仍分散在 header-cut / printed number-band / ink_band：`line_ink.analyze`
  29.3%、`gray_fallback` 20.6%、`geom_spans` 18.9%、`mask` 16.4%；
  `gray_span.median` 17.7%。
- **`sys.timesig` 17.6%**：fallback 占 81%；`timesig.fallback_reads` 14.1%、
  `timesig.match_half` 13.5%（60,474 次调用）、`read_glyph` 14.8%（37,285 次）。
- `sys.printed` 18.1%：`number_tokens` 11.1% + `light` 6.1%；`glyph.components`
  15.8%，其中 `line_mask_call` 66%（printed 的数字带仍走 `line_ink_mask`）。
- `sys.header_cut` 18.9%（`safe_header_cut` 278 次，主要是全宽 line_ink geometry spans）；
  `sys.header` 12.9%；`page.flatten_cut` 9.6%（`tile_hist` 占 92%）。
- 证伪：`high_clef` 无单一主导子项；`timesig.half_*` 几何仅 178 ms；
  `printed.tokens_match` 113 ms；`printed.multirest` 约 0.7%。

### 8.2 落地：StackedDigitBand（`2980c9de`）

把“从一条窄墨迹带读取上下叠放拍号数字”从 `timesig_events.cpp` 的 ~120 行 fallback
lambda 中抽出，成为 `src/skeleton/meta/stacked_digits.{hpp,cpp}`（新建，内聚模块）：

- `BandInkProfile`：每条候选带构造一次“每列行位图 + row_mask”，提供
  `ink_bbox` / `column_runs` / `row_has_ink` / `ink_count_in_rows`；取代每个候选
  分割行重复的半区宽度、run、数字 bbox 面积扫描。
- `read_timesig_glyph` 保持原 header/signature API；新增 `read_stacked_timesig`
  负责 fallback 候选分割行搜索。
- **精确剪枝**：split s 的上/下半区是 `[glyph_top,s-1]` / `[s+1,glyph_bottom]`
  （s 自身不在任一区）。因此 `s` 与 `s-1` 结果相同当且仅当 row `s-1` 与 row `s`
  在 `item.run` 列区间都无墨（top 多/少 row s-1，bottom 少/多 row s）；按升序
  保留等价类第一个代表，严格 `>` 置信度 tie-break 不变，结果逐位一致。
- `DigitTemplates` 缓存三套模板的 L2 范数（`template_norm` 与旧 `canvas_cosine`
  内 norm_b 同序 double 累加）；新增 `cosine_with_template_norm`（dot/values_norm
  仍原顺序累加）；删除旧 `canvas_cosine`。模板余弦的 score 逐位相同。
- `timesig_events.cpp` 478→330 行；`meta_shared.cpp` 去掉 `digit_canvas`；新增模块
  cpp 373 行、hpp 78 行；测试 cpp 304 行。新模块依赖仅 `InkBand`/`GlyphCanvas`/
  `HeaderItem`/模板与阈值；无公共 API、无线程/全局状态。

**A/B**（同轮交替，reference exe = HEAD `3f693a17`，`--until skeleton`，7 单元 × 2 reps）：

| 轮次 | 内容 | skeleton base→opt | Δ | until-skeleton total Δ |
|---|---|---:|---:|---:|
| inc | 模块 + 投影 + 剪枝（无 norm 缓存） | 12,287 → 11,677 ms | −4.97% | −3.15% |
| inc2 | + norm 缓存 | 13,587 → 12,846 ms | −5.45% | −2.32% |
| inc3 | + norm 缓存（清理后） | 13,664 → 12,670 ms | **−7.27%** | **−3.84%** |

三轮平均 skeleton **−5.90%**；带 norm 缓存后两轮平均 **−6.36%**；每个单元平均都为正收益：
kletka −13.70%、night_dancer −6.69%、staff_gallery −8.64%、plan_b −4.82%、
tenshi −8.66%、go_go_maniac −4.12%、parade_yorushika −5.14%。
绝对 base 和在各轮 12.3–13.7 s 间波动（机器负载）；不在同一轮间比较绝对值。

### 8.3 等价、测试与门禁

- 16/16 base_dump 单元：exit 0，`skeleton.json` SHA-256 完全相等；5/5 `--until write`：
  GP7 SHA 完全相等（`eq_stacked_final2/`、`eq_write_stacked_final2/`）。
- 新测试 `stacked_digits_test.cpp`（304 行）：`BandInkProfile` vs 逐像素 naive 扫描
  （200 随机带 × 6 随机范围）；4/4 synthetic 堆叠带（gap 1–12）剪枝 vs 全枚举；
  60 个随机行扰动模式 bit-exact；line_spans 行视空与 split_abs_y/middle 读一致。
- `aiaomr_skeleton_tests`：66 cases / 6,090 assertions 全过；CTest **15/15**；
  pytest **115 passed**；`check_layers`/`check_format`/`check_config_defaults`/
  `check_spec_counts`/`check_units --strict`/`check_px_thresholds --strict` 全 exit 0。
- C4：`calibration_registry --build` 后 12 处变化全部为行号引用
  （constexpr 1、sample_references 11），无阈值/证据变化；`--strict-evidence` PASS。
- 未验证/风险：A/B 2 reps × 3 轮且有负载波动；`BandInkProfile` 的 bbox 查询仍每次
  分配小 word 向量（可留待后续）；没有对整个 30 单元重跑集成 A/B（本模块只影响
  skeleton/deterministic outputs；16 单元 skeleton + 5 单元 GP 对拍已全等）。

### 8.4 未试但已评估的下一步

- `concat_staff_gray`（cross_measure）：把小单元转灰后拼 `CV_8UC1` 画布再走同一
  Otsu/ink_mask；161/161 对 gray 逐像素相等，去 RGB concat 分配/memset，E2E <1%，
  更干净；低风险，待试。
- **seam-ink early-out**：跨 seam 的 CC 必有 seam 两侧相邻墨对；16 单元 1,013 个处理对
  仅 32 个有跨格 connector（96.8% 无输出）。需先 probe 实际 seam-ink 跳过率；约 10 行
  纯函数，若跳过率高可再省 cross 的 CC 成本。
- **TabBand 单一所有方**：把 `build_tab_band` 与 `detect_tab_slides` 重复的
  min/max+band ink 收成一个 `TabBandInk` 模块，`TabScan` 携带该 band，删重复
  `gray_of`、空 blocks 早退；职责/复用清楚，速度收益小。
