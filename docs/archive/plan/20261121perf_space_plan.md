# 20261121 峰值内存优化计划（审核稿）

实施状态：S0、S1、S3a、S4 已实施，结果与验收数据见
`docs/archive/review/space_optimization_20261121.md`；S2、S3b 未做。

范围：`src/cli/pipeline_stages.cpp`（解码/识别/净化编排）、`src/purify/`（流式入口与灰度输出）、
`skeleton` / `measure` 的数据消费方式。不改识别算法与阈值。

## 1. 目标与范围

### 1.1 目标

| 指标 | 目标 |
|---|---|
| `P/night_dancer` 峰值 RSS | ≤ 420 MB（现 ~645 MB） |
| `P/old_man_and_sea` 峰值 RSS | ≤ 350 MB（现 540–620 MB） |
| `P/kletka` 峰值 RSS | ≤ 250 MB（现约 310 MB） |
| P 类 `T_total` | ≤ +5%（内存优化不能换来更慢） |
| 行为 | dump 逐字节一致 |
| 正确率 | P 三首 `tab_note_f1 = 1.000` |
| 回归 | `ctest --test-dir build -C Release` 6/6 |

### 1.2 非目标

- 不优化 V 类拼接内存（12 帧 × 3.3 MP ≈ 40 MB，收益小、耦合高）。
- 不用 mmap / 压缩 / 自定义分配器 / 大页。
- 不改 skeleton / measure 的判定逻辑与阈值。
- 父页 + Rect 视图化（改 `MeasureCrop` 值语义）**单独立项**，不在本期。

## 2. 现状

### 2.1 峰值 RSS（3 次中位数，2026-11-21，Release）

| 跑到 | P/night_dancer（4 页） | P/old_man_and_sea（1 页） |
|---|---|---|
| `--until skeleton` | 645.7 MB | 566.3 MB |
| `--until staff` | 642.6 MB | 619.1 MB |
| `--until measure` | 644.9 MB | 541.8 MB |

结论：峰值与跑到哪一层基本无关，`staff` 只多约 2 MB → 峰值由“所有页同时驻留”决定。

### 2.2 night_dancer 的构成估算

| 组成 | 估算 | 说明 |
|---|---|---|
| 解码后的原图 | **418 MB** | 4 × 34.8 MP × 3 B |
| 净化后的页 | **191 MB** | 4 × 15.9 MP × 3 B（TAB 弦距下限 76 px 缩放后） |
| 小节裁片 | **58 MB** | 81 格 × ~0.7 MB（image/staff_image/tab_image/binary） |
| OpenCV/运行时 | ~50 MB | — |

### 2.3 结构事实

- `src/cli/pipeline_stages.cpp` 的 `run_recognition_purify_stage` 先 `decode` 全部页到
  `std::vector<Image> images`，再逐页识别，最后一次性 `purify::purify(span)`。
- `purify` 公共 API 只有批量 `purify(span)` 与单页 `purify(image)`，**没有流式累加入口**；
  `purify_pages` 内部本来就是逐页独立处理（无跨页状态）。
- `PurifiedPage.image` 是 RGB 8-bit；`Mask` 与页同尺寸（1 B/px，P 类可全 0）。
- `skeleton::MeasureCrop` 同时持有 `image`、`staff_image`、`tab_image`、`staff_binary`、
  `tab_binary`、`staff_box`、`tab_box`、`rows[].image`、`glyph_exclusions`。
- 灰度口径目前有三套：`skeleton::to_gray`（299/587/114 + 彩色按亮度二值化）、
  `staff::to_gray`（`(R+G+B)/3`）、`purify::to_gray`（OpenCV `RGB2GRAY`）。
- `decode_image` 与 `purify::from_*_mat` 已用 `assign`（无清零浪费）；
  `skeleton::to_gray` 用 `pixels.resize()` 后再逐像素覆盖，会白写一遍（35 MP 页 ≈ 35 MB）。

## 3. 方案总览

| 步骤 | 意图 | 预期 | 依赖 |
|---|---|---|---|
| S0 | 度量与基线 | — | — |
| S1 | P 类流式：解码→识别→净化→释放原图 | night ~400 MB、old ~330 MB | S0 |
| S2 | 无 review/dump 时净化页只留灰度（仅 P） | night −127 MB | S1 |
| S3a | 子图按需填充（不改契约） | −20~30 MB | S1 |
| S4 | 大块缓冲避免清零再写 | `T_total` −3~5% | S1 |
| S3b | 父页 + Rect 视图 | −40~50 MB | 单独立项 |

## 4. 详细步骤

### S0 度量与基线

- 工具：`tools/perf/run_perf.py`（psutil 每 20 ms 采样进程 RSS，同时记录 `T_total` 与各阶段）。
- 记录三个 P 用例在 `--until skeleton/staff/measure` 的 RSS 与耗时，产物写入系统临时目录。
- 验收：同机连续 3 次 RSS 偏差 ≤5%，否则先排查后台负载。

### S1 P 类流式（推荐通过 purify 流式入口实现）

**位置**：`include/aiaomr/purify/api.hpp`、`src/purify/api.cpp`、`src/cli/pipeline_stages.cpp`。

**现状**：先解码全部页，再逐页识别，最后批量净化。

**做法**：在 purify 增加流式入口，聚合逻辑留在 purify 层内：

```cpp
// 新增（向后兼容）：把一页净化结果累加进 sink，并更新 report
Result<void> purify_append(PurifiedSet& sink, const common::Image& frame,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);
```

- 内部复用单页路径，把 page 移入 `sink.pages`，并累加
  `report.input_frames / output_pages / warnings / duration_ms / dropped_frames`；
- CLI 循环：`decode_image` → `recognition::recognize` → `purify_append` → 释放原图；
  `--class auto` 不启用流式（分类未定，保持批量）；
- `--until recognition` 仍逐页识别后释放，不改变输出。

**内存模型**：`max(单页原图 ~105 MB + 已净化页 191 MB) + 裁片` ≈ 400 MB（night）。

**验收**：RSS 达标；`--dump` 输出与基线逐字节一致；5 个 `--until` 分支各跑一次；
`T_total` ≤ +5%。
**回滚**：CLI 恢复批量调用（或开关关闭）。

### S2 净化页灰度（仅 P、且无 `--review/--dump`）

**位置**：`src/purify/`（P 流程末尾）、`include/aiaomr/purify/api.hpp`、`src/common/`（灰度工具）。

**动机**：净化页 191 MB → 64 MB（night）。

**为什么只能 P**：`skeleton::to_gray` 对彩色像素有“max−min > 8 时按亮度直接压成 255/0”的
UI 叠色判据；灰度化会废掉 V 类这个判据。

**做法**：

1. `common/` 新增 `gray_from_rgb`（与 `skeleton::to_gray` 的整数公式一致，保证 skeleton 字节不变）；
2. `PurifyOptions` 新增 `bool gray_output{false}`，CLI 在“P 且无 review/dump”时置 true；
3. `PurifiedPage.image` 契约注释从“RGB 8-bit”放宽为“RGB 或 1 通道灰度”；
4. 已确认下游兼容：`skeleton::to_gray` 支持 1 通道、`measure::crop_image` 保留通道数、
   `common::write_review` 对 1 通道走 `COLOR_GRAY2BGR`、`common::encode_png` 支持 1 通道。

**验收**：无 review/dump 时 RSS −127 MB；skeleton 与 staff dump 逐字节一致；
`--review` 路径单独跑且输出与现状一致（S2 不生效）。
**回滚**：`gray_output=false`。

### S3a 子图按需填充

**位置**：`src/skeleton/measure_cells.cpp`（填充）、`src/measure/staff/staff_symbols.cpp` 与
`src/measure/api.cpp`（取图）。

**现状**：`MeasureCrop` 同时保存整带 `image` 与 `staff_image`/`tab_image` 及两份 binary，
81 格约 58 MB；子图是整带的子区域。

**做法**：

- `SkeletonOptions` 新增显式开关 `keep_crop_sub_images`（默认 true）；
  为 false 时不填 `staff_image/tab_image/binary`，只留 `image` 与 `staff_box/tab_box`；
- measure 侧在开关为 false 时按 box 从 `image` 现裁；
- **不能**直接依赖现有 `empty() ? crop.image : 子图` 回退：`staff_lines/tab_lines` 相对子图原点，
  必须严格按 box 裁才能保持线位一致；
- `rows[].image` 的多 staff 行路径、`glyph_exclusions`（band 坐标）一并换算，否则会静默改变
  符头候选。

**验收**：dump 一致（review 时子图仍填充）；f1 不变；`T_total` 退化 ≤3%。
**预期**：−20~30 MB。

### S3b 父页 + Rect 视图（单独立项，不在本期）

- 把 `MeasureCrop` 改为“引用净化页 + Rect”，省掉子图与整带两份拷贝，预期 −40~50 MB。
- 改动会触及 `MeasureCrop` 的值语义、skeleton→measure 契约、引用生命周期与并行安全。
- 需先列清所有消费方（measure、review、dump、tests），再单独评审。

### S4 大块缓冲避免“清零再写”

**位置**：`src/skeleton/system/preprocess.cpp`（`to_gray` 的 `pixels.resize`），
以及同类“先 resize 再全量覆盖”的路径。

**做法**：改为一次性 `assign`/按尺寸构造后写入；页级缓冲配合 S1 释放与复用。
（`decode_image`、`purify::from_*_mat` 已经是 `assign`，无需改。）

**验收**：输出逐字节一致；`T_total` 不退化。
**预期**：`T_total` −3~5%。

## 5. 架构与正确率影响

评级维度：

| 维度 | 含义 |
|---|---|
| 分层依赖 | 是否新增跨层 include、反向依赖、`cli` 里塞业务逻辑 |
| 公共 API | 是否新增/修改各层 `api.hpp` 的公开符号 |
| 数据契约 | 字段含义/单位/必填性、通道数等隐式约定 |
| 模块职责 | 职责是否搬家、是否出现第二套真相 |
| 状态与线程 | 全局/静态可变状态、并行安全 |
| 可测试性 | 既有测试是否失效、是否需要新 golden |

| 步骤 | 分层依赖 | 公共 API | 数据契约 | 模块职责 | 状态/线程 | 可测试性 | 总评 |
|---|---|---|---|---|---|---|---|
| S0 | 无 | 无 | 无 | 无 | 无 | 无 | **无** |
| S1 | 无（聚合留在 purify） | +1 公开函数 | 无 | 无 | 无 | 需等价测试 | **低–中** |
| S2 | 无 | 无（新增选项） | 通道契约放宽 | 灰度公式下沉 common | 无 | 需 1 通道用例 | **中** |
| S3a | 无 | 无 | 子图“必有”→“可选” | measure 增加现裁分支 | 无 | 需空子图路径测试 | **中** |
| S4 | 无 | 无 | 无 | 无 | 无 | 无 | **无** |
| S3b | 无 | 改 `MeasureCrop` | 大改 | 数据所有权搬家 | 引用生命周期风险 | 大 | **高** |

**硬约束**：

1. 不新增跨层 include；`cli` 只做编排，不复制 `purify` 的报告聚合语义 → 走 S1 的
   `purify_append`，而不是在 CLI 里手工合并。
2. 若做 S2，灰度换算必须放在 `common/`，purify/skeleton/staff 共用；不允许在 purify 里再抄一份公式。
3. S3a 的“可选”必须用显式开关，不能靠 `staff_image.empty()` 这种隐式契约。
4. S3b 违反“值语义 / 不跨调用保存引用”，单独立项。

**正确率影响**：S1 逐页等价、S3/S4 数据等价 → **无**；S2 仅 P 类且需 dump 证明 → **低**。
整体正确率破坏性：**低**。

## 6. 验收流程

```powershell
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 5 --until measure `
    --cases P/night_dancer P/kletka P/old_man_and_sea `
    --out $env:TEMP\aiaomr_perf\space_ab.json
ctest --test-dir build -C Release
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure `
    --report $env:TEMP\aiaomr_perf\assess_space_ab.json
```

判定顺序：① RSS 达标 → ② dump 一致 → ③ `T_total` ≤ +5% → ④ f1 不变 → ⑤ review 路径单测。

## 7. 风险

1. **S1 事件顺序**：`recognition.done` 与净化交错，`purify.done` 最后发一次；
   `report.duration_ms` 语义变为各页之和，需要同步文档与消费方。
2. **S2 灰度**：V 类必须禁用；P 类需 dump 证明；`--review` 时禁用，避免审核图失去彩色。
3. **S3a 坐标换算**：`glyph_exclusions` 与 `rows[].image` 处理不当会改变符头候选。
4. **测量偏差**：RSS 受后台负载影响，同批次 ≥3 次、偏差 ≤5%。
5. **性能回退**：S2/S3a 引入拷贝成本，用 `T_total` ≤ +5% 兜底。

## 8. 待确认

1. S1 采用新增 `purify_append`（推荐），还是接受 CLI 手工合并报告（架构成本更高）？
2. S1 只对显式 `--class P` 启用流式（auto 走批量），可以吗？
3. S2 是否做（做则同意把灰度公式下沉 `common/`、放宽 `PurifiedPage` 契约）？
4. S3a 是否本期做；S3b 确认单独立项？
