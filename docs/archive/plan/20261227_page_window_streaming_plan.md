# 页窗口流式化计划（skeleton → measure，K=2 默认，可 1–4）

> **2026-12-28 已被系统直供取代**：T1–T4 后 purify 默认不再保留页图，skeleton 只消费
> `PurifiedSet.systems` 系统条（按整页系统组原子窗口），CLI 窗口为 `--window-systems`
> （默认 8、1–16）；页图仅 review/dump 时由 `compose_pages` 投影。下文页窗口/purify 页图
> 生命周期/`keep_page_mask` 等描述是历史实现，见
> [系统直供计划](20261228_system_direct_handoff_plan.md) 与 [报告](../../reports/20261228_system_direct_handoff.md)。

日期：2026-12-27。状态：已实现（2026-12-27，见 [报告](../reports/20261227_page_window_streaming.md)）。前置：`81832a58`（perf round 2：staff 快照/灰度拼接/临时区）。本计划只动内存生命周期与相应 API，不改阈值/判定/输出格式。

## 1. 目标 / 非目标

目标：把「整曲整批」改成「页窗口」生命周期——同一时刻只持有 K 页的页图与裁片（K 默认 2，允许 1–4）；峰值随 K 而不随 unit 页数增长。行为与现路径**逐字节一致**。

非目标：不改 stitching / V 行排序语义；不做颜色量化；不改 assemble/writers 的数据模型；不动 C3/C4/holdout。

现状（plan_b，16 页、230 小节）：`--until skeleton` 峰值 1191 MiB ≈ 页图 617 MB（`PurifiedSet.pages`，留到 review）+ 裁片 574 MB（`SkeletonResult.measures[].image` 等，留到 write）。`--until staff`（keep=false）1374 MiB；keep=true 2409 MiB。窗口化目标：`--until staff` 落到 400–600 MiB 量级。

估算（plan_b：页 38.6 MB，裁片 35.9 MB/页，临时 ≈ 8 worker×20 B/px）：K=1 ~75MB、K=2 ~150MB、K=3 ~225MB、K=4 ~300MB（+临时/杂项）。

## 2. 窗口生命周期

```
for w in 0..pages step K:
    purify: 页 [w, w+K) 页图（P 已有 stream_purify 逐页路径；V 见 §3.8）
    skeleton session.append_window(pages[w..w+K))  → 本窗口 measures（带图）+ systems 切片 + warnings
    staff:  read_staff_cells(窗口 view)   → 本窗口 StaffReadResult 切片
    measure: read_measure_cells(窗口 view) → 本窗口 MeasureResult 切片
    review/dump: 写本窗口（见 §3.5）；之后释放窗口页图 + 窗口裁片图
    accumulate: 数据并入整曲容器（index 不变）
finish: session.finish() 数据 pass（normalize_barlines / propagate_time_signatures / finalize_meta /
        apply_signature_meta_changes / propagate_effective_meta）→ assemble_layout → writers
```

跨页状态（`src/skeleton/api/build.cpp` 现有）：`expected_printed`、`headers`、`mid_measure_glyphs`、`targets`（TargetState）、`system_index`、`measure_index`、`polish_warned`、`result.warnings`、`result.meta`。全是标量/小数据，按窗口序推进即可。要求 5 个 finalize pass **前缀稳定**（窗口 i 跑完后其 measures 的值不再被 i+1 改）；先写单测确认，不成立则把 pass 拆成前向状态逐窗口推进。

## 3. API 改动

### 3.1 SkeletonSession（新）

`include/aiaomr/skeleton/api.hpp`：`class SkeletonSession`（pimpl 持跨页状态：Key/HeaderRef/SignatureGlyph/TargetState 等 detail 类型）。

- `explicit SkeletonSession(const SkeletonOptions&)`；
- `Result<void> append_window(std::span<const purify::PurifiedPage> pages, int page_index_offset)`：处理该窗口，measures 进 `result`（带图）；
- `SkeletonResult& result()` / `std::vector<MeasureCrop>& take_window_measures()`：窗口 measures（带图）交给 measure 用；之后由调用方清图；
- `SkeletonResult take_result()`：`finish()` 后移出整曲结果（数据）；
- `build_skeleton(const PurifiedSet&, options)` 保留 = session 整批便捷封装（测试不动）。

`SkeletonOptions` 增 `int window_pages{2}`（1–4 校验，非法报参数错误）；`system_sort_printed=false` 的 P/有序 V 走会话；`system_sort_printed=true`（旧 V 滚动）保持整批（window_pages 强制 0/全部）。

### 3.2 图像归属：`MeasureCrop` 去图像

- 整曲 `SkeletonResult.measures` 只留几何/数据（index/printed/page/system/box/rows/staff_lines/tab_lines/staff_local_box/tab_local_box/deg/time_*/multi_rest_count/glyph_exclusions…）。
- 窗口 `MeasureCrops` 提供像素（`image/staff_image/tab_image/slide_margin_*/rows[].image`）。
- 新增 `measure` 侧 `crop_from_page(page, crop)` / `staff_crop_from_page`，替代 `measure_crop_input` 的 5 图拷贝与上一轮 `staff_crop_input` 的拷贝投影：按 box/local_box 从当前窗口页图现裁（或只裁需要的子图）。
- 整曲 `SkeletonResult` 的 `image` 字段删除/清空（`dump`/review 不再依赖 `MeasureCrop.image`；单格 review 走 `write_single_measure_review` 的 crop 参数改传裁片）。
- 键盘：skeleton 内 `ui_barline`/`to_gray` 仍用页图（窗口内有效），不受影响。

### 3.3 measure 窗口接口

- `measure::read_staff_cells(skeleton)` → 增窗口重载：`read_staff_cells(const SkeletonResult& meta_source, std::span<const MeasureCrop> window)`；`read_measure_rows` 同理。
- `measure::read_measure_cells(skeleton, inputs, options, symbols)` → 窗口重载（span + 全局 index 偏移）。`validate_target_rows`/`measure_cell_inputs`/`measure_neighbor` 按窗口索引算，结果按全局 `index` 合并。
- `complete_cross_measure_connectors` 只在 `same_system`（同页同 system）内 → 窗口内安全；窗口把同页相邻格切开也没关系（`MeasureNeighbor` 只查 `same_system`）。
- 结果容器（`StaffReadResult.symbols`、`MeasureResult.cells`、`StaffRowsReadResult.rows`）改为按全局 index 合并（先例：已有按 index 的 map）。

### 3.4 CLI 编排

`src/cli/pipeline/*`：`run_skeleton_stage` / `run_staff_stage` / measure 阶段改成窗口循环；`PipelineContext` 的 `skeleton.measures` 攒几何、窗口图在窗口结束时清；`staff_symbols` / `measure_result` 整曲数据累加。新增 CLI 选项 `--window-pages N`（默认 2，校验 1–4；不进 config 表，避免 spec/registry 门禁变动）。

### 3.5 review / dump

- `write_page_review(purified, skeleton, measure_result, symbols, staff_rows, stage, dir, max_pages)` 改为**每窗口**调用：传窗口页图 + 窗口 skeleton 切片 + 窗口 measure/symbols 切片（页 `.index` 保持全局 → 文件名/编号不变）；索引/汇总最后合并。V 的 `review_needs_row_relayout` 与 V 内容页仍整批（见 §3.8）。
- `dump_layer_both`：skeleton/measure 的 JSON 改成窗口追加/合并（或窗口写临时片段最后拼）；crop PNG 在窗口内出（有图时）。
- 前后 `skeleton.done`/`measure.done` 事件字段不变（整曲聚合计数最后发）。

### 3.6 purify

`stream_purify` 已逐页；改成「攒满 K 页 → 交窗口」。`PurifiedPage` 元数据（index/source_id/source_frames/seams/systems）与 `PurifyReport` 仍整曲；`pages[].image` 窗口内有效，窗口结束置空（review/dump 已按窗口写）。

### 3.7 V 特例

- 帧拼接 `purify_owned`（ordered_sequence / video_row）需整段帧：purify 不变（整批出页），之后**按页窗口消费**即可（页图可窗口释放）。
- `system_sort_printed=true`（旧滚动 V）要全量 plan 排序 + `review_relayout`：走整批（`window_pages` 忽略），不在本轮优化范围。
- V 行模式（`video_row`，如 cut_your_rings）review 需 `review_needs_row_relayout` 全量 systems：窗口化后 review 仍整批（保留页图/数据），skeleton/measure 窗口化可选；先用 P 验证再放开。

## 4. 任务表（每步可独立验收）

| # | 任务 | 产出 | 验收 |
|---|---|---|---|
| T1 | 前缀稳定性验证：对 5 个 finalize pass 做「整批 vs 逐窗口」单测 | test | 结果逐字节相同 |
| T2 | `SkeletonSession` + `window_pages` 参数 + `build_skeleton` 封装 | skeleton api/build.cpp | 现有 skeleton 测试全过；整批等价 |
| T3 | `MeasureCrop` 去图像 + `crop_from_page` 现裁 | skeleton/measure api | 全量 715 文件 sha 相同；measure 测试过 |
| T4 | measure 窗口重载 + `validate_target_rows` 等适配 | measure/api | 同上 |
| T5 | CLI 窗口循环（`--no-review` 先跑通）+ `--window-pages` | cli | plan_b `--until staff` 数字；输出 sha 同 |
| T6 | review/dump 按窗口 | cli review/dump | 34 单元 review 文件 sha 同 |
| T7 | 全量 A/B：K=1,2,3,4 分别测峰值/墙钟/CPU | 数据+报告 | §5 |
| T8 | 文档 + 提交（含 registry 重建） | docs | 门禁 7/7 |

## 5. 验证 / 测量

- 等价：K=2、K=4 各跑全量 `--until measure --jobs 4 --no-deterministic`，与基线 `perf_ab/base*` 比 **715 文件 sha**；K 之间互比；输出含 review PNG/JSON/GP。
- 测试：skeleton/measure/cli 全套 + 新增窗口边界用例（K=1 跨页 `expected_printed`/key/clef/time 传播；跨页相邻对不连接；window_pages 越界报错）。
- 测量：`build/tmp/perf_run.py`（jobs=4 采样）跑 K=1/2/3/4；`perf_probe.py` 单测 plan_b `--until staff`/`--until measure` 峰值；记 wall/cpu/peak child/peak tree。
- 门禁：health 7/7 + format/layers/calibration `--strict-evidence`（registry 重建）+ px/spec/config/units + diff-check；`check_units`。
- 预期：K=2/4 峰值接近（K=2 更低），时间差不明显（>5% 视为回归要查）；日志/评测事件字段不变。

## 6. 风险与回滚

- finalize 前缀不稳定 → T1 先证；不成立则 pass 改前向状态（逐窗口推进）。
- `index` 全局 vs 窗口错位 → 静默错位；用全量 sha 对拍守，单测覆盖第一/最后页、窗口边界。
- review/dump 遗漏窗口 → 逐文件 sha 对拍兜底；先 `--no-review` 跑通再开 review。
- `parallel_for_cells` 每次建池：窗口循环里复用一个池（或接受开销并测）。
- 回滚：`window_pages=0`（或大值）走原整批路径；保留整批测试。
- 不做的：slide/connector content-bbox CC、灰度存储、assemble 增量等，另开。

## 7. 交付

提交拆分建议：① `feat(skeleton): page-window SkeletonSession + window_pages` ② `refactor(measure): windowed measure inputs without MeasureCrop images` ③ `perf(cli): page-window pipeline loop + per-window review/dump` ④ 文档/registry。报告：`docs/reports/20261227_page_window_streaming.md`（K=1..4 数据、等价性、未验证项）。

## 8. 实现结果（2026-12-27）

- 已按本计划实现 `SkeletonSession`、`MeasureCrop` 去像素（`MeasureCropImages`/`MeasureCropWindow`）、
  measure 窗口 API、CLI `--window-pages`（默认 2，1–4）融合循环、逐窗 review（annotations 合并）、
  逐窗 `dump_crops`、页图/行裁剪片释放与 metadata-only purify dump；`build_skeleton` 保留为会话封装。
- 结果：34 单元全量（jobs=4）单进程峰值 **3737.3 → 697.2 MiB（K=2，−81.3%）**、进程树
  **7908.9 → 2391.2 MiB（−69.8%）**；plan_b `--until staff` review full **3017.8 → 522.0 MiB**
  （K1 393.0 / K4 785.2）；wall 无回归（K2 116.20 vs 基线 117.05s），K1/K3/K4 亦测。
  34 单元 review 树 data 差异 0；C++ 448 cases/107,477 assertions、pytest 130 pass/1 skip、health 7/7。
- 偏差：V/S/auto 仍单窗整批（不窗口化）；P `--restack` 整批 purify 后按窗补跑；review 逐窗失败
  缓冲到 stage 边界；错误路径可能留下更早窗口已写 review 文件；详见报告 §5。

## 9. Round 2：全类 / 全路径（2026-12-27 后续）

用户要求「V/S/auto 也要，一切都要」，随后明确「S 不测试了」。因此第二轮把同一套页窗口生命周期
扩展到 V/S/auto 与所有用户路径；S 走同一份窗口代码但不做 S 专项测试。结果见
[全类全路径报告](../reports/20261227_page_window_streaming_all.md)（完整命令/数字/未验证项）；本轮
未改阈值/判定/输出格式，仍为「只动内存生命周期 + 相应 API」。

范围与实现：

- **auto → P 融合**：首屏 profile 判为 P 后装配 P 类净化选项并切流式（首屏即走 `purify_append`）；
  auto→V/S 保持批量（`purify_owned`）后按 K 页窗口消费；`--until recognition` 不保留解码页图、不净化。
- **V/S/auto 窗口**：`--until purify|skeleton|staff|measure|write` 统一走 `WindowPipeline`（每窗
  `dump_window`（仅 full 页 PNG/stitch，annotations 追加）→ skeleton/staff/measure/review；窗口结束
  释放页图与行裁片；`run.dump` 时保留 mask 供收尾 metadata dump 重建 annotations）。
- **V full review**：新增增量 `RowRelayoutReviewWriter`（逐窗规划行、增量拼目标页并写盘），与整批
  `write_review_window(allow_row_relayout=true)` 逐字节一致；预检（每页有图且有 systems）失败时
  整曲回退单窗整批。S 自然顺序逐窗（预检失败回退单窗）；minimal 仍只写首窗 1 页。
- **`--until purify` / 全量 dump**：`--until purify` 走 purify-only 窗口流水线（逐窗 purify 审核 +
  收尾 metadata dump/report/index）；`--dump-level full` 的页 PNG/stitch 逐窗写出
  （`purify::dump_window` + `ReviewWriteOptions.append_annotations`）。
- **P restack 流式化**：`purify_append` 对 `restack=true` 延后布局，`purify_finish` 整批做一次
  `apply_system_layout`；restack 逐张产出重排页，源页在其最后一条 band 搬完后即释放像素/掩码；
  重排页恒全 0 的掩码只保留最终尺寸与 `coverage=0`（不分配 W×H 零位图）。`purify_owned` 在
  finalize 前释放输入帧。

结果摘要（最终 exe `45ADE274`，基线 `6CFC29C7`；单次/清理窗口测量，详见报告 §3）：

- plan_b `--restack --until purify --review full` 峰值 **3124.5 → 841.7 MiB（−73.1%）**；
  `--until measure --review full` **3041.0 → 1106.2 MiB（−63.6%）**；`--until write` **3170.6 → 1103.2**；
  `measure --no-review` **3093.6 → 885.3**。输出/事件/stderr 除 purify `report.json` 的 `duration_ms`
  外逐字节相同。
- plan_b `auto→P`（stub P）`measure --review full` **2707.8 → 684.1 MiB（−74.7%）**，与显式 P K=2
  （633.8）同量级；`auto→P --until purify` **2859.0 → 542.2**。
- plan_b `--dump-level full --until write` **1368.6 → 666.1 MiB（−51.3%）**；`--until purify --review full`
  **1266.9 → 335.6（−73.5%）**。
- V 7 单元 `--until measure --review full` 峰值均下降或持平：da_shi 670.2→451.5（−32.6%）、hanabi
  224.0→141.3、haruhikage 300.1→231.1、stay_with_me 612.9→464.2、tenshi 511.3→412.9、yuai
  431.5→329.9、cut_your_rings 372.6→345.6；`write`/`full_dump_measure` 同向。purify-only 与
  minimal 在 2–6 页小 V 单元上有 +2–17% 的小幅回退（逐窗 review/dump 固定开销），见报告 §5。
- 34 单元 K=1..4 全量 sweep、V/auto/full-dump/until-purify/restack 的 K=1..4 直接 CLI 矩阵、
  等价性与测试/门禁结果见报告。

偏差：V/S 的 purify 内部帧拼接/滚动分段仍批量（页窗口从页产出后开始）；S 未做专项测试（按用户要求，
代码路径与 V/auto 共享）；V/S/P 的 `run.dump` 路径仍保留 mask 到收尾；review 失败缓冲/错误路径可能
留下更早窗口已写文件；非 `--json` 的 `timings:` 行桶顺序/数值为诊断信息（随流水线首插序变化）。
`auto→P` 现与显式 P 同走流式：`dump/purify/report.json` 的 `warnings` 数组顺序由旧 auto 批量
（先全部 `p_scale_normalized` 再逐页布局告警）变为流式逐页交错（与显式 P 基线一致）；warning
多重集/内容相同，其余产物、事件、stdout/stderr 逐字节相同。
