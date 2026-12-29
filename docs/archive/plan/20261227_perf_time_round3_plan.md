# 时间性能优化计划（Round 3，2026-12-27）

状态：已实现；22:16–22:50 干净窗口复测完成，harness `jobs=4` 线程默认 T=2→T=3（结果见
[时间性能 round 3 报告](../reports/20261227_perf_time_round3.md)）。前置：`35c0beb1`
（页窗口全路径化，round 2）。本计划只动线程/并行、重复工作与等价快路径；不改阈值/判定/truth/
输出格式，不改 config/spec 键；所有产物逐字节等价。

## 1. 目标与非目标

- 目标：降低 34 单元评估（`--until measure --jobs 4 --no-deterministic`，实际执行 `--until write` + review
  full + eval dump）与关键直接 CLI 路径的 wall/CPU 时间；保持输出、事件（计时字段除外）、stderr/stdout-text
  等价，PNG/JSON/annotations 字节不变。
- 非目标：不改阈值/校准/px/truth/原图；不改识别/判定算法；不做灰度化/颜色量化；不改输出格式；
  不改 `measure/api.hpp` 公共契约（需要 API 的 `rows.symbols` 复用本轮不做，留残余）。

## 2. 基线热点（HEAD 35c0beb1，34 单元 34+ 次单 run 累计）

- 单 run 计时桶（base 均值，秒）：decode 29.7、purify 38.7、skeleton 71.9、staff 41.9、measure 69.8
  （rests_sum 40.5 / audit_sum 52.2）、dump 73.9、review.render 2.4；写层（assemble+GP7+copy）实测 ≈0，
  未计时大头是 review PNG encode/write/annotations 与 dump 重复 JSON。
- 关键发现：
  1. OpenCV 内部线程池默认按硬件线程建池（进程峰值线程 36–42）；评估 jobs=4（`AIAOMR_THREADS=2`）时
     4 进程并发 ~120+ 线程 → CPU 翻倍而 wall 无收益（sweep 110.4 s / CPU 1202 s；cv 线程上限 4 →
     99.7 s / 637 s）。
  2. review 写出：plan_b `--until measure` review full vs `--no-review` 墙钟差 8.8 s，其中 render 仅
     0.16 s → PNG encode/write/annotations ≈5.2 s、dump 桶 +3.6 s（同层 JSON 双写）。
  3. skeleton 单线程 71.9 s：旧 profile 热点（line_ink、find_blank_split、printed、timesig、header_cut）。
  4. staff candidates 21.3 s CPU、preprocess 14.0 s、templates 14.1 s、connectors 6.7 s。
  5. measure：`detect_block_slides`（TAB slides）占 read 75–83%（~26–30 s CPU）、audit 47.6 s CPU
     （metrics 位运算 + masks merge/UI）、rests 37.3 s CPU（模板 scan_line、ink、dots）。
  6. multi-row 单元 `read_measure_rows` 重读 staff 行（tempruyuan rows.symbols ~2.8 s；需 API 复用，本轮未做）。
- 机器时段漂移：同一 base_exe 在不同时段 110–129 s（±10%）；最终结论一律用同窗口交替 base/new reps。

## 3. 工作流与写作用域（并行团队，任务板 task-14..18）

- **lead**：OpenCV 线程预算（`src/common/image.cpp`）、`parallel_for_cells`/`parallel_for_pairs` 主线程参与、
  集成/清理/最终构建/门禁/registry/提交；基线 exe 保存在 `build/tmp/perf_r3/base_exe/`。
- **verify**：基线/A-B 采样与等价性/报告（`build/tmp/perf_r3/verify/**`，报告新文件）。
- **skeleton-opt**：`src/skeleton/**`（除 `api/json.cpp`）——原地 close、line_ink 直方图/快路径、缓存等。
- **staff-opt**：`src/measure/staff/**`（除 `rest/**`）——WZNCC 延后、观察/retry 剪枝（保计数）、Mat 复用。
- **measure-rest-audit**：`src/measure/{staff/rest,audit,api,tab}/**`——audit 整数公式/flood fill/融合 pass、
  rest/audit 共享 ink、rest dots 共享候选、row_cells 并行；TAB slides Hough 优化未证明等价 → 回退。
- **dump-review-opt**：`src/common/review/**`、`src/skeleton/api/json.cpp`、`src/cli/review/**`、
  `src/cli/pipeline/pipeline_stages.hpp`——并行 crop PNG/ review 页 encode、dump JSON 单写复制、
  annotations splice 快路径。
- 禁止：阈值/px/校准/truth/config/archive/outline；跨 owner 文件；未证明等价的优化合入。

## 4. 验收

1. 每个 owner 自测：层测试 + 关键单元直接 A/B（out/review/events/stdout/stderr 与基线逐字节等价）。
2. 冻结前：全量构建 + 8 个 C++ 套件 + pytest + health 7/7 + `git diff --check` + registry 重建且语义差异
   仅行号引用（`--strict-evidence` PASS）。
3. 最终 exe 上：交替 base/new 34 单元 sweep（≥2 reps 各）、direct CLI 成对 A/B、线程预算变体（T=3/T=4 / base T=4）、
   输出等价性（review 树 34 单元 + out 文件 + events + stderr）。干净窗口已补：T=2/T=3/T=4 各 2 reps + baseT4
   1 rep、clean direct 16 配置 48 run、default-env 3 对；据此 harness `jobs=4` → T=3。
4. 报告：真实命令/数字（wall/CPU/peak/分桶/逐单元）、等价性、偏差/风险/未验证、生产净行数。

## 5. 结果摘要

见 [时间性能 round 3 报告](../reports/20261227_perf_time_round3.md)：OpenCV 线程预算 + dump/review 并行 +
skeleton/staff/audit/rests 热点优化；干净窗口（§3.7）34 单元 base 125.16 s/CPU 1300.26 s → new T=3
72.63 s/712.78 s（wall −42.0%、CPU −45.2%）；T=2 83.70/636.18（−33.1%/−51.1%）；T=4 72.84/812.67（wall 与
T=3 持平、CPU +14.0%）；clean direct 16 配置均值 wall −27.4%/CPU −46.3%；逐字节等价性、测试/门禁、未验证项
（TAB slides Hough、`rows.symbols` 复用、rest `scan_line`、V/S 回退、jobs≠4 映射等）。
