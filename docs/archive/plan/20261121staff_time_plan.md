# 20261121 staff 时间优化计划（审核稿）

实施状态：T0、T1、T2a、T2b、T3.1、T3.2 已实施，结果与验收数据见
`docs/archive/review/staff_time_optimization_20261121.md`；T3.3、T4 未做。

范围：`src/measure/staff/`（`head_scan.cpp`、`staff_symbols.cpp`、`staff_common.cpp`）、
`src/cli/staff_stage.cpp`、以及为观测新增的只读导出。不改判定阈值、不改模板集合、不改层间契约。

## 1. 目标与范围

### 1.1 目标

| 指标 | 目标 |
|---|---|
| `kletka` / `old_man_and_sea` 的 `staff` 阶段 | −30% |
| `night_dancer` 的 `staff` 阶段 | −15% |
| P 类 `total` | −10~20% |
| 行为 | staff 输出逐字节一致（新增 dump 对比） |
| 正确率 | P 三首 `tab_note_f1 = 1.000`、`fabrication = 0` |
| 回归 | `ctest --test-dir build -C Release` 6/6 |

### 1.2 非目标

- 不做 cell 级并行（另案；本计划的缓存/scratch 一律由调用方持有，方便将来按线程拆分）。
- 不换检测算法：不换连通域方案、不改模板尺寸、不改 NCC 阈值、不改 NMS 窗口。
- 不手写 SIMD、不用 GPU、不引新依赖。
- 不优化符干（`stem_scan.cpp`，实测只占 staff 的 0.03%）。

## 2. 现状

### 2.1 阶段占比（2 次运行平均，2026-11-21）

| 用例 | 格数 | 大空心模板 | candidates | 实心模板 | 小空心模板 |
|---|---|---|---|---|---|
| P/night_dancer | 81 | 52.5% | 21.0% | 13.0% | 12.4% |
| P/kletka | 65 | 20.1% | **70.0%** | 4.6% | 4.7% |
| P/old_man_and_sea | 58 | 19.2% | **71.3%** | 4.4% | 4.5% |
| V/hanabi | 69 | 44.1% | 34.4% | 10.1% | 10.0% |
| V/stay_with_me | 120 | 45.0% | 36.2% | 8.8% | 9.1% |

占比是稳定的横比指标；绝对耗时随 CPU 频率波动（同一用例不同时段见过 1.9×，
近测 `staff` 从 1.5 s 到 8.2 s 都有），因此本表只列占比，绝对值不作为验收基线。

两类成本画像：

- **模板检索型**（night、V）：16 个大号空心模板（4 宽 × 4 高）占 42–53%，模板族合计 63–77%。
- **候选复核型**（kletka、old_man）：`candidates`（阈值化、邻域极大、补洞、覆盖率、实心度、
  `findContours`）占 69–71%。

### 2.2 结构事实

- 每格 24 次 `cv::matchTemplate`；`response` 与 `mask` 都在模板循环内新建：
  767×247×4 B ≈ 758 KB + 189 KB ≈ **0.95 MB/模板**，24 模板 ≈ **22.7 MB/cell**。
  `night_dancer` 76 格 ⇒ 单次运行约 **1.7 GB 分配/释放**。
- 每格过 0.35 阈值的候选点约 **6100 个**（800×300 cell 代理估算；以 T2a 计数器为准）。
- `matchTemplate` 8U vs 32F 实测 **0.98–1.05×**（800×260 与 1280×400 两种 cell ×
  24×17 与 35×17 两种模板；python cv2 5.0 代理，项目自带 OpenCV 4.10）。
  换数据类型对速度没有可测收益。
- `cv::findNonZero` 求内容 bbox 实测 **0.13 ms/cell**，`prefilter` 全程 5–9 ms/首，不是热点。
- 每格耗时在 40–70 ms 区间随页面/CPU 状态变化。

### 2.3 现有观测面

- `staff.done` 已带 `timings_ms`（preprocess / prefilter / template_solid / template_hollow_small /
  template_hollow_large / candidates / postprocess / stems）与 `cells_ms`（count/mean/p50/p95/max）。
- **没有 staff 的 JSON dump**：符头/符干/♭ 的坐标无法逐字节对比，改动的等价性只能靠下游 `f1` 间接判断。
- 绝对值随 CPU 频率波动大：同一用例不同时段见过 **1.9×** 差异。所有对比必须同批次 A/B。

## 3. 方案总览

| 步骤 | 意图 | 预期效果 | 依赖 |
|---|---|---|---|
| T0 | 补 staff dump + 基线 | 可逐字节回归 | — |
| T1 | 模板循环 scratch 复用 | `template_*`+`candidates` −5~15% | T0 |
| T2a | 加候选计数器 | 用数据决定 T2b 是否必要 | T0 |
| T2b | 等价预筛（仅在计数证明必要时） | `candidates` −15~30% | T2a |
| T3.1 | 椭圆 mask 缓存（调用方持有） | `candidates` −10~20% | T2a |
| T3.2 | 去掉候选级 clone | `candidates` −5~15% | T3.1 |
| T3.3 | `findContours` 每 cell 一次（可选） | `candidates` −20~35% | T3.2 |
| T4 | 8U 墨迹（默认不做） | ~1.07× | T1–T3 |

## 4. 详细步骤

### T0 staff dump 与基线

**位置**：`include/aiaomr/measure/api.hpp`（新增只读导出）、`src/measure/evidence/`（实现）、
`src/cli/pipeline_measure_stages.cpp`（`--dump` 时调用）。

**做法**：

1. 新增 `void dump_staff(const StaffSymbols& symbols, const common::DumpOptions& options)`
   （与 recognition/purify/skeleton 的 dump 命名一致），输出 `staff_<idx>.json`：
   `index`、`noteheads[]`（box/cx/cy/position/fill/line_index/space_index/confidence）、
   `stems[]`、`flats[]`、`evidence[]`、`timings`。
2. 字段按 key 排序、不依赖容器迭代序；不写图片，避免放大 I/O。
3. 采基线：`run_perf.py --repeat 5 --until staff` + 改前 dump 哈希。

**验收**：同一输入两次运行 dump 哈希一致；`ctest` 不变绿；`staff.done` 字段不变。
**回滚**：删除导出与调用点。

### T1 模板循环 scratch 复用

**位置**：`src/measure/staff/head_scan.cpp`。

**现状**：

```cpp
for (const HeadTemplate& t : templates) {           // 24 次
    cv::Mat response;                               // 新建 ~758 KB
    cv::matchTemplate(ink_roi, t.image, response, TM_CCOEFF_NORMED);
    cv::Mat mask;                                   // 新建 + 写入 ~189 KB
    cv::threshold(response, mask, kNccMin, 255, THRESH_BINARY);
    std::vector<cv::Point> points;                  // 新建，容量随命中增长
    cv::findNonZero(mask, points);
```

**改法**：

```cpp
// 每 cell 计算一次最大尺寸（对应最小模板），之后所有模板共用
cv::Mat response_buf(max_h, max_w, CV_32F);
cv::Mat mask_buf(max_h, max_w, CV_8U);
std::vector<cv::Point> points;
points.reserve(4096);
for (const HeadTemplate& t : templates) {
    const cv::Rect roi(0, 0, ink_roi.cols - t.image.cols + 1,
                       ink_roi.rows - t.image.rows + 1);
    cv::Mat response = response_buf(roi);
    cv::matchTemplate(ink_roi, t.image, response, TM_CCOEFF_NORMED);
    cv::Mat mask = mask_buf(roi);
    cv::threshold(response, mask, kNccMin, 255, THRESH_BINARY);
    points.clear();
    cv::findNonZero(mask, points);
```

**要点**：

- OpenCV `Mat::create` 对“尺寸/类型一致”的输出不重新分配，ROI 视图因此复用缓冲；
  若实测发现 `matchTemplate` 对 ROI 输出触发隐式拷贝，退回“最大 buffer + 每模板 `copyTo`”。
- buffer 生命周期限定在单 cell；结构体随参数传递，不做文件级 static（见 §5 硬约束）。

**验收**：staff dump 逐字节一致；`staff.done` 子项下降；无 RSS 上涨（< 1 MB/cell）。
**预期**：`template_*` + `candidates` −5~15%（待 A/B）。
**回滚**：单文件回退。

### T2a 候选计数器

**位置**：`src/measure/staff/head_scan.cpp`（`HeadScanStats`）、`src/cli/pipeline_measure_stages.cpp`（汇总）。

**做法**：`HeadScanStats` 增加 `candidate_points`（过阈值点总数）、`verified`（进入复核的点数）、
`hollow_checked`（进入空心判定的点数），汇总进 `staff.done.timings_ms`（或新增 `counts`）。

**决策门**：

- `verified` 大（> 500/cell）→ 做 T2b；
- `candidates_ms / verified` 高（单次复核贵）→ 直接做 T3。

**验收**：计数与 `candidates` 时间同向；两次运行偏差 ≤5%。
**回滚**：删字段。

### T2b 等价预筛（条件执行）

**做法**（按性价比，均要求不改变最终接受集合）：

1. `ink_fraction`（`cv::mean`）判断前移到任何 clone 之前；
2. 空心路径前做廉价“中心区是否有白”抽样，明显无洞的候选不进 `findContours`；
3. 同模板内先按 response 分数排序并按 NMS 距离去重，再进复核。

**明确不做**：提高 `kNccMin`、缩小模板、放大 NMS 窗口——这些会改变接受集合。

**验收**：staff dump 逐字节一致；`candidates` 下降；否则回退。
**预期**：−15~30%（取决于 T2a 计数）。

### T3.1 椭圆 mask 缓存

**位置**：`src/measure/staff/head_scan.cpp`。

**现状**：每个候选 `ellipse_mask_at()` 调用两次（`Mat::zeros + ellipse`，自带清零）。

**改法**：按 `(deg_key, exp_w, exp_h, a_px, b_px, angle)` 缓存到由 `read_staff_symbols` 持有的
scratch 结构里（`deg_key = round(deg*1000)`）；同 deg 下 mask 数有限，常驻 < 1 MB。

**验收**：dump 一致；`candidates` −10~20%。

### T3.2 去掉候选级 clone

**位置**：`head_scan.cpp`（候选循环、`enclosed_whites_in_ellipse`）。

**现状**：`binary(patch_rect).clone()`、`exp_bin.clone()`、`*filled_patch = patch_bin.clone()`。

**改法**：每 cell 准备固定尺寸 scratch（`patch_buf`/`exp_buf`/`filled_buf`），用 `copyTo` 写入 ROI；
`enclosed_whites_in_ellipse` 改为写调用方缓冲，不再内部 clone。

**验收**：dump 一致；`candidates` −5~15%。

### T3.3 `findContours` 每 cell 一次（可选项）

**位置**：`head_scan.cpp`。

**现状**：每个候选在自己的 patch 上 `findContours(RETR_CCOMP)` 找洞。

**改法**：整格 binary 跑一次 `findContours(RETR_CCOMP)`，候选只查“洞轮廓质心是否落在椭圆内”。

**风险**：洞跨出 patch 边界时与局部 hierarchy **不等价**。
**验收**：以 dump 逐字节一致为门；不一致则只保留 T3.1/T3.2。
**预期**：−20~35%（若 `verified` 大）。

### T4 8U 墨迹（默认不做）

**含义**：现在每格有 4 份全尺寸缓冲——`gray`(8U, 1 B/px)、`gray_float`(32F, 4 B/px)、
`ink_float = 1-gray/255`(32F, 4 B/px)、`ink_full`(8U, 1 B/px)。T4 是去掉两份 float，
直接拿 8U 墨迹做 `TM_CCOEFF_NORMED`（OpenCV 支持 8U 输入）。

**实测（python cv2 5.0，代理测项目自带的 OpenCV 4.10）**：

| cell | 模板 | 8U | 32F | 比值 |
|---|---|---|---|---|
| 800×260 | 24×17 | 3.00 ms | 2.93 ms | 0.98× |
| 800×260 | 35×17 | 3.02 ms | 3.11 ms | 1.03× |
| 1280×400 | 24×17 | 6.74 ms | 7.08 ms | 1.05× |
| 1280×400 | 35×17 | 6.79 ms | 6.74 ms | 0.99× |

**为什么没有收益**：`TM_CCOEFF_NORMED` 在 OpenCV 内部本来就走浮点/积分图路径，
8U 输入省下的只是读带宽，而 cell 是 2 MB 级、本来就在 L2/L3；计算量不变。

**内存收益**：cell 级缓冲从 ~10 B/px 降到 ~2 B/px（800×260 约 −1.7 MB/cell），但 cell 缓冲是
瞬时分配、可复用，且峰值 RSS 由整页驻留决定（见空间计划 §2），对 645 MB 没有影响。

**正确率风险**：8U 量化会改变 NCC 分值的小数尾数，可能翻转 0.35 / 0.68 阈值附近的候选。
风险低但非零，必须靠 staff dump 逐字节验证。

**结论**：本期不做。若将来出现以下条件之一再单独评估：
1. T1–T3 完成后 `template_*` 仍占 staff > 40%，且用**项目自带 OpenCV 4.10** 的 C++ 微基准
   重测 ≥1.3×；
2. 要做 cell 级并行、内存带宽成为瓶颈（8U 省 4 倍读带宽）。

## 5. 架构与正确率影响

评级维度：

| 维度 | 含义 |
|---|---|
| 分层依赖 | 是否新增跨层 include、反向依赖、`cli` 里塞业务判断 |
| 公共 API | 是否新增/修改 `include/aiaomr/<layer>/api.hpp` 的公开符号 |
| 数据契约 | 结构体字段含义/单位/必填性、通道数等隐式约定 |
| 模块职责 | 职责是否搬家、是否出现第二套真相 |
| 状态与线程 | 全局/静态可变状态、并行安全 |
| 可测试性 | 既有测试是否失效、是否需要新 golden |

| 步骤 | 分层依赖 | 公共 API | 数据契约 | 模块职责 | 状态/线程 | 可测试性 | 总评 |
|---|---|---|---|---|---|---|---|
| T0 | 无 | +1 只读导出 | 无（新增字段） | 无 | 无 | 改善（有 golden） | **低** |
| T1 | 无 | 无 | 无 | 无 | 无 | 无 | **无** |
| T2a | 无 | 无（事件只读字段） | 无 | 无 | 无 | 无 | **低** |
| T2b | 无 | 无 | 无 | 无 | 无 | 无 | **无** |
| T3.1 | 无 | 无 | 无 | 无 | 无（不 static） | 无 | **低** |
| T3.2 | 无 | 无 | 无 | 无 | 无 | 无 | **无** |
| T3.3 | 无 | 无 | 无 | 无 | 无 | 需新 golden | **无** |

**硬约束**：

1. 不新增 `measure` 之外的公共头，不新增跨层 include。
2. 缓存/scratch 只能由调用方（`read_staff_symbols`）持有并向下传递，**禁止**文件级 `static`
   （违反“不全局可变状态”，也挡住并行化）。
3. 诊断字段只读、可序列化、默认 0，不参与任何判定分支。
4. 不改 `StaffSymbols` 既有字段语义；dump 是新增导出，不改变既有调用方。

**正确率影响**：T1/T2b/T3.1/T3.2 是等价变换；T3.3 是唯一近似项，以 dump 逐字节一致为门。
整体正确率破坏性：**低**。

## 6. 验收流程

```powershell
cmake --build build --config Release --target aiaomr aiaomr_measure_tests
.\build\src\measure\Release\aiaomr_measure_tests.exe
ctest --test-dir build -C Release

# 同批次 A/B：改前一次、改后一次，间隔尽量短
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 5 --until staff `
    --cases P/night_dancer P/kletka P/old_man_and_sea V/hanabi V/stay_with_me `
    --out $env:TEMP\aiaomr_perf\staff_ab.json

.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure `
    --report $env:TEMP\aiaomr_perf\assess_ab.json
```

判定顺序：① staff dump 一致 → ② 单测/ctest → ③ 目标子项下降 → ④ f1 不变 → ⑤ 总时间下降。
任一硬门失败即回退该步，不进入下一步；每步单独提交。

## 7. 风险

1. **T1 ROI 隐式拷贝**：若 `matchTemplate` 不接受 ROI 复用，收益打折 → A/B 判定，必要时改 copyTo。
2. **T3.3 近似**：dump 不一致就砍掉该子项。
3. **测量噪声**：绝对值跨时段可差 1.9×；只比同批次中位数，CV > 5% 重跑。
4. **并行化预留**：缓存/scratch 现在必须“调用方持有”，否则并行改造要返工。
5. **测试安全网变薄**：当前 measure/skeleton 测试数量少于早期版本，dump 硬门是主要保障。

## 8. 待确认

1. 是否允许新增 staff dump（只读导出）？
2. 是否接受“dump 逐字节一致”作为硬门（会限制 T2b/T3.3 的激进程度）？
3. T4（8U）确认不做？
