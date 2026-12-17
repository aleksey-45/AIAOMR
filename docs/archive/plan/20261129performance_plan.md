# 性能优化计划（2026-11-29）

## 1. 实测基线

### 全量 assessment（9 units，`--until measure --dump --review`）

| unit | 模式 | duration |
|---|---|---:|
| P/kletka | staff | 22.7 s |
| P/night_dancer | staff | 19.2 s |
| P/old_man_and_sea | staff | 12.7 s |
| P/parade | measure | 0.55 s |
| P/staff_gallery | staff | 26.5 s |
| V/da_shi_sui_xiong_kou | measure | 58.2 s |
| V/hanabi | staff | 15.6 s |
| V/stay_with_me | measure | 51.1 s |
| V/yuai | measure | 31.4 s |
| **合计** | | **≈237 s（约 4 分钟）** |

### 单次 CLI：review 是最大开销

同一输入、同一阶段，仅切换 `--review`：

| 单元 | `--dump --review` | `--dump` only | review 增量 |
|---|---:|---:|---:|
| da_shi 17 图 | 57.6 s | 20.9 s | **36.7 s（64%）** |
| staff_gallery P | 27.0 s | 7.0 s | **20.0 s（74%）** |

结论：**assessment 慢的主要原因不是检测，而是 review 渲染/PNG 编码/多页多阶段输出；dump 的裁片 PNG 与 assessment 的重复运行是第二层开销。**

## 2. 目标

- 第一阶段：全量 assessment **≤120 s**（约 2 倍），不改变 verdict/metrics/review 内容；
- 第二阶段：**≤60 s**，保持 R/P 门禁全绿；
- 单次 CLI（无 review）不退化；review-only 开销下降 ≥50%；
- 内存峰值不显著增加；P/hanabi/da_shi 输出（JSON/必要 PNG）逐字节可比；
- 性能门禁：每层/每 assessment 有 p50/p95 记录，回归超过阈值告警。

## 3. P0：assessment 专用快路径（先做，收益最大、风险最低）

### 3.1 review 只在必要处生成
- assessment 目前每个 unit 都 `--review`，但多数指标只依赖 JSON；
- 为 assessment 增加 `--review-minimal` / `--review-pages`：
  - purify smoke 只需 1 页 purify review + annotations JSON；
  - staff/measure 门只依赖 staff.json/measure.json，review PNG 只用于人工审核，可默认不生成；
  - 只有 `--with-review` 或人工审核模式才渲染全部 stage 页。
- 预期：da_shi 57.6→~21 s，gallery 27→~7 s，全量 assessment ~237→~100 s。

### 3.2 deterministic 第二跑不生成 review/dump 图片
- 第二跑只验证核心 JSON hash（measure/staff/skeleton/audit），不需要 PNG/裁片；
- 增加 `--dump-minimal`（仅 JSON）或 run2 参数不传 `--review`、用 `--dump-json-only`；
- 如果当前 deterministic 逻辑在第二跑仍生成 PNG，直接省掉一次 review（约 20–36 s/unit）。

### 3.3 dump 最小化
- `--dump` 写 `measure_XXX.crop/staff/tab.png` 等裁片，assessment 不需要全部；
- 增加 `--dump-level=json|core|crops|full`：
  - assessment 默认 `core`（JSON + 必要小图）；
  - 人工审核/调试才 `full`。
- 预期：减少 IO/PNG 编码与磁盘占用。

## 4. P1：review 渲染/编码本身优化

- **按页并行**：review 的页/阶段之间独立，使用线程池（确定性顺序输出）；
- **PNG 编码参数**：`cv::imencode` 压缩级别 1–3，牺牲少量体积换速度；
- **reduce redraw**：staff/measure 页是后续阶段叠加，避免重复把已完成页面重新编码/重绘；
- **图像复用**：purify page 只解码一次；row relayout 裁行缓存；
- **只渲染变更层**：debug/review 全量时保留，assessment 只渲染最小集；
- **annotation JSON**：大数组一次性构建，避免重复 stringify。

## 5. P2：检测/Render 之外 CPU 热点

- staff/measure 当前 CLI 无 review 时 da_shi 20.9 s；用 Stage timer 拆 decode/purify/skeleton/staff/measure/dump；
- 优先优化：
  - 模板匹配候选数（ROI 限制、低分辨率预筛、积分图）；
  - 每页/每 measure 并行（页间独立；measure 间独立）；
  - 复用 cv::Mat/缓存模板，减少分配；
  - 避免在 review 前重复解码/缩放。
- 目标：无 review 路径 p50 降 30%；不改变输出。

## 6. P3：assessment 编排

- unit 级并行（process pool，限 CPU 核数）；
- 缓存：输入 sha256 + 配置 + 代码 sha -> 层输出；assessment 重跑直接复用，变更才重算；
- 基准脚本：`tools/perf/run_perf.py` 扩展或新增 `tools/assessment/benchmark.py`，记录每 unit/阶段/模式 p50/p95；
- CI/手动性能门禁：全量 assessment total、review-only 增量、单 unit 阈值。

## 7. 实施顺序与验收

### Task P0-a（dev-assess）
- 加 `--review-minimal`/`--dump-level`/deterministic 第二跑降级；
- 全量 assessment 前后对比，verdict/metrics/review 必需文件不变；
- 验收：9/9 pass、pytest 全过、duration ≤120 s。

### Task P0-b（dev-review）
- review 渲染并行/编码参数/页面复用；
- 验收：review PNG 与现有输出逐字节一致（或明确接受体积差异）、da_shi review 增量 ≤15 s。

### Task P1（dev-core）
- stage timer/并行/模板优化；不改变输出；
- 验收：无 review CLI da_shi ≤15 s、P gallery ≤5 s；measure tests 全过。

### Task P2（dev-assess）
- benchmark + 性能门禁文档；
- 验收：报告 p50/p95、回归阈值、CI/手动运行说明。

## 7b. 与既有性能反模式清单的关系（2026-11-28）

`docs/archive/review/perf_antipatterns_20261128.md` 是另一会话的代码级反模式清单，
证据分实测/推算/推断三级，与本次实测结论一致：review 是最大增量，
staff 模板与 rests 是检测热点。纳入本计划时按以下原则使用：

- 只把**有真实基线 + 可字节级验证**的项放进 P0/P1；
- 行号/文件可能随 M2/M3 变更漂移，改动前必须重新核对当前代码；
- 估算收益不等于实测，必须在固定 exe/输入上做前后 benchmark；
- 任何优化不得改变 measure/staff/skeleton JSON 和 review 语义；PNG 字节
  变更（如压缩级别）只能在显式快路径/评估模式接受，人工审核 full 模式保留原参数。

### 新增 P0（review，无检测语义风险）
1. `review_draw.cpp` 填充多边形/椭圆：每个 item `canvas.clone()` + 整页
   `addWeighted` 改成 ROI 外接框 clone + ROI 混合（目标 review 渲染 −5–10 s/曲）；
2. review PNG 压缩级别 6→1（仅 assessment/minimal 快路径；full 模式默认保持 6）；
3. annotation JSON 直接构造数组，避免 `parse(rect_to_json_string)`；
4. 颜色解析/scale==1 深拷改为查表/引用；
5. 验收：full 模式 review PNG/annotations 与现状一致；minimal 模式仅体积变化。

### 新增 P1（staff/measure/purify，需质量门）
6. `read_rests` 先补子阶段计时，再决定优化（当前它占 measure 83–89%）；
7. staff 16→6 模板网格 + CCORR 粗排/CCOEFF top-K 复核（跑 gallery + assessment）；
8. `pure_staff_line_mask` 指针化/每格共享（S2）、`convertTo` 一趟出浮点墨图（S5）、
   bbox 投影替 `findNonZero`（S4）；
9. purify 有序/行模式双跑合并（P1）、每带整页重建改预分配（P2）、
   每帧深拷合并（P3）、page mask 白造（P6）；
10. TAB 两份 min/max+二值化合并（T1）；
11. 验收：P/hanabi/da_shi 真图硬门、measure tests、dump JSON 字节一致；
    不达标回退。

### P2（结构性）
12. 跨页/跨格并行（worker 内 `cv::setNumThreads(1)`，按 index 收集保证确定性）；
13. `/arch:AVX2`（先评估老 CPU）/ LTCG；
14. 计时盲区补齐：`staff.line_mask`、`measure.rests`、`review.render`；
15. 每项的收益以 `tools/perf/run_perf.py` 占比 + 固定 assessment 总时长为准，
    不以单次绝对 ms 作为结论。

## 8. 风险与回滚

- review 最小化不能影响 assessment 必需的 `page_*.purify.review.png`/annotations；先 A/B 验证。
- 并行必须确定性：输出按页/阶段固定顺序；避免 unordered 容器影响。
- dump 降级不能影响 staff/measure 门读取的 JSON。
- 每项优化独立 commit，可单独回滚；性能优化不得改变检测阈值/输出。
- review 压缩级别变更可能改变 PNG 字节；assessment 如比 review 字节需保留旧模式。

## 9. 实测：assessment 快路径（task-49）

### 9.1 方法（可复现）

- CLI 首次运行按门需要定 --dump-level：staff/measure 门用 core（JSON + assessment 必需裁片，
  保证 measure crop_ok 读取裁片）、纯 JSON/smoke 用 json；--review-level minimal
  （只写 1 页 purify review + annotations），不再生成页级 measure/staff review PNG。
- deterministic 第二跑只 --dump-level json 且不带 --review（只比 measure.json hash）。
- A/B：同一 exe、同一工作树，用 	ools/assessment/benchmark.py 跑两份全量 assessment：
  --full（设 AIAOMR_ASSESS_FULL=1 强制 full dump/review，旧行为） vs 快路径（默认）。
- benchmark 逐 unit/逐 stage 记录 wall/CPU/RSS（psutil 100ms 采样进程树），输出
  enchmark.json + enchmark.md（p50/p95）与 compare.md；生成物只写 build/tmp。
- 不改变 verdict/metrics：baseline/optimized 的 report 逐 unit status 与 measure metrics 完全一致
  （9/9 pass）。
### 9.2 实测结果（同一 exe、同一工作树，2 runs each）

命令：

`ash
.venv/Scripts/python.exe tools/assessment/benchmark.py --label baseline     --out-dir build/tmp/perf_baseline --runs 2 --full
.venv/Scripts/python.exe tools/assessment/benchmark.py --label optimized     --out-dir build/tmp/perf_optimized --runs 2     --compare build/tmp/perf_baseline/benchmark.json
`

总览（build/tmp/perf_{baseline,optimized}/benchmark.json）：

| 指标 | baseline（full） | optimized（快路径） | 变化 |
|---|---:|---:|---:|
| 全量 wall p50 / p95 | **130.5 s / 155.5 s** | **92.5 s / 118.2 s** | -29.1%（p50）/ -24.0%（p95） |
| 两次采样 wall | 155.5 / 130.5 s | 92.5 / 118.2 s | — |
| CPU p50 | 217.8 s | 154.2 s | -29.2% |
| 峰值 RSS | 1079.5 MB | 1082.2 MB | 基本不变（+0.3%） |
| 9/9 pass | 2/2 runs | 2/2 runs | 不变 |
| unit 耗时合计 p50 | 100.4 s | 72.3 s | -28.0% |

注：表内是**同一 exe** 的 A/B（task-48 的 C++ review/dump 优化已在该 exe 里），因此 -29% 是
assessment 快路径的净收益；相对计划 §1 的旧构建 237 s 基线，当前全量绝对值已降到 p50 ≈92.5 s
（C++ review/dump 优化 + assessment 快路径叠加）。采样波动（92–155 s）来自同时段其他
agent 的 CLI 压测/CPU 争用；两次 A/B 条件相同、均 9/9 pass。

每 unit（p50，s；来自 uild/tmp/perf_optimized/compare.md）：

| unit | baseline | optimized | 变化 | 第二跑 baseline→optimized |
|---|---:|---:|---:|---:|
| P/kletka | 11.74 | 6.87 | -41.5% | 7.18 → 5.07 |
| P/night_dancer | 10.88 | 8.24 | -24.3% | 10.74 → 6.15 |
| P/old_man_and_sea | 5.92 | 5.65 | -4.4% | 4.90 → 4.25 |
| P/parade | 0.44 | 0.41 | -7.3% | — |
| P/staff_gallery | 9.96 | 7.29 | -26.8% | — |
| V/da_shi（17 图） | 27.33 | 20.92 | -23.4% | — |
| V/hanabi | 6.83 | 6.13 | -10.3% | 4.86 → 3.49 |
| V/stay_with_me | 16.03 | 9.85 | -38.5% | — |
| V/yuai | 7.90 | 5.99 | -24.1% | — |

stage 分布（跨 unit 采样 p50，ms）与 review/dump 占比：

| stage | baseline p50 | optimized p50 |
|---|---:|---:|
| dump（含 review PNG/JSON 写出） | 4080 | **2327** |
| staff | 3280 | 2391 |
| measure | 1515 | 1042 |
| skeleton | 370 | 370 |
| purify | 301 | 311 |
| decode | 274 | 311 |

- dump/review 每 unit share：da_shi 0.322→0.141、stay_with_me 0.526→0.296、yuai 0.534→0.39、
  kletka 0.37→0.306、staff_gallery 0.366→0.206；review 产物：PNG 96→36 张（-63%），
  review 目录体积 94.9→44.0 MB（-54%）。
- 判定一致性：baseline/optimized 的 report 逐 unit status、staff/measure status、tab_note_f1、
  coverage、tab_slide、audit counts 完全一致（9/9 pass）。

### 9.3 结论与性能门禁

- P0-b 验收：全量 assessment p50 **92.5 s**、p95 **118.2 s**，达到 ≤120 s 目标（9/9 pass）；
- 快路径默认不再生成页级 measure/staff review PNG（第一次每 stage 仅 1 页 + deterministic 第二跑
  无 review）；人工审核需要全量 review 时用 AIAOMR_ASSESS_FULL=1（或手工 CLI --review）；
- 性能门禁（手动/CI 记录）：	ools/assessment/benchmark.py --runs 2 的 wall p50/p95、
  dump share、第二跑耗时；全量 p50 回归 >120 s 或较本 baseline +15% 需告警；
- 下一阶段 ≤60 s 主要瓶颈在 C++ stage（staff 2.4 s/unit、measure 1.0 s、dump 2.3 s 的 p50 池），
  需 P1（stage timer/页间并行/模板优化，dev-core）+ 后续 unit 级并行/缓存，不在本任务范围。
