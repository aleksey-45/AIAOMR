# OOP 架构清理总计划（P2 + P3 + Info，2027-01-02）

状态：已实施（2027-01-02，结果见 §6）。范围：一次收口审计出的全部项（P2 1 项、P3 4 项、Info 1 项；Info 另 1 项记录不改）。原则：**只改结构，不改行为**；事件顺序、失败优先级、产物、退出码、阈值、评估口径全部逐字节不变；不引入继承/虚函数/流水线框架；不新增测试去测“结构”，只为新增的真实行为契约补最小测试。

## 0. 总览与提交顺序

| ID | 项 | 位置 | 做法 | 提交 |
|---|---|---|---|---|
| P2 | WindowPipeline 上帝类 | `src/cli/pipeline/pipeline_measure_stages.cpp`（约 960 行/24 成员/23 方法） | Phase A 方法拆分 + Phase B 状态拆到 4 个内部阶段对象 | 4 个 |
| P3-1 | RowAssembler 公开状态袋 | `src/purify/stitch/row/row_assembler.hpp:56`（47 个 public 成员/16 方法） | `struct`→`class`，数据私有，仅保留构造+ `run()` 公开 | 1 个 |
| P3-2 | 值类型内嵌 mutable 缓存 | `src/purify/stitch/system_internal.hpp:96-109`（`BandRowSample`、`FrameBands`） | 缓存移出值类型到显式 `FrameBandsCache`（system 路径） | 1 个 |
| P3-3 | `ScopedOpenCvSingleThread` 4 份逐字节相同 | `common/review/internal.hpp:24`、`measure/api/parallel_cells.hpp:25`、`measure/staff/staff_common.cpp:27`、`skeleton/api/json.cpp:25` | 提为 `include/aiaomr/common/opencv_threads.hpp` 公共头，4 处 include | 1 个 |
| P3-4 | `Result<T>` 契约偏弱 | `include/aiaomr/common/api.hpp:57-113` | `[[nodiscard]]` + `value()/take()` 失败即抛 `std::logic_error` + 新增 `result_test.cpp` | 1 个 |
| Info-1 | `SkeletonSession` moved-from 未守卫 | `src/skeleton/api/build.cpp:480-498` | 3 个返回 `Result` 的方法显式报错；`result()/take_result()` 文档为前置条件 | 1 个 |
| Info-2 | `Reader` 局部 helper（skeleton/config.cpp） | 16 行、2 引用 | **不改**：局部 helper 合理，改自由函数无收益 | — |

共 **9 个 Conventional Commit**。执行顺序：先 P2（4 个，单文件、收益最大）→ P3-1 → P3-2 → P3-3 → P3-4 → Info-1；各项互不依赖，可单独回滚。全局验证见 §4。

## 1. P2：WindowPipeline（4 个提交）

**目标**：`WindowPipeline` 只做 driver（目标约 450–550 行、约 12 字段）：`context_`、`review_`、`WindowFatal fatal_`、`consumed_systems_`、`page_system_end_`、`single_window_batch_`、`page_review_flushed_`、`next_review_page_` + 4 个阶段对象：

| 内部对象（匿名命名空间，同文件） | 拥有状态 | 主要职责 |
|---|---|---|
| `PurifyPageStage` | `next_display_page_`、`wrote_any_purify_page_`、`window_dump_ms_` | 页投影/dump/释放、`window_report`、`dump_purify_outputs` |
| `SkeletonWindowStage` | `session_`、`system_sort_printed_`、`window_`、`skeleton_ms_` | ensure/append/take_window/crop dump/finish |
| `StaffWindowStage` | `staff_cell_ms_`、`staff_stage_rows_`、`staff_ms_` | staff 读取、行数据与计时累加 |
| `MeasureWindowStage` | `cells_options_`、`rest_options_`、`measure_result_`、`measure_review_rows_`、`measure_ms_` | 选项/读 cells 与行/结果累加 |

- 新增 `WindowFatal { optional<Error> error; FatalStage stage; fail() }`（保留 `fatal_rank` 最早阶段优先）+ 命名谓词（`stop_windows()`/`continue_after_skeleton()`/`blocks_measure()`）。
- `flush_review()`/`collect_page_data()`/`finish_review_stage()` 留在 driver（跨 skeleton/measure/staff 取数）；`WindowReviewCoordinator` 语义不变。`window_` 归 `SkeletonWindowStage`，`process_window` 用 scope-exit guard 清空（替代 8 处手写）。
- **提交 1** `refactor(cli): split window pipeline finish and window phases`：成员不动。`finish()`→ `finish_skeleton_stage()/finish_staff_stage()` 返回 `std::optional<int>`（`nullopt`=继续；非空=已结束退出码）+ `finish_measure_stage()`；`process_window()`→ `process_skeleton_window()/process_staff_window()/process_measure_window()`（返回 bool=是否继续），入口 fatal 判定、阶段编排、共享 `window_symbols` 留在 `process_window`；抽 `needs_write_all_rows(run)` 供 `collect_page_data` 共用，`window_symbols` 只算一次；失败谓词对照原条件逐条核对。
- **提交 2** `refactor(cli): extract skeleton window stage`：引入 `WindowFatal` 与 `SkeletonWindowStage`，搬 `ensure_session`/append/take/dump/finish。
- **提交 3** `refactor(cli): extract staff and measure window stages`：引入 `StaffWindowStage`、`MeasureWindowStage`；`context_.staff_symbols` 仍归 context；`finish_*`/`collect_page_data` 走访问器。
- **提交 4** `refactor(cli): extract purify page stage`：引入 `PurifyPageStage`；`page_review_flushed_`/`next_review_page_` 留 driver（与 `flush_review` 强相关），必要时传引用/只读参数。
- **必须保持（逐条对原码）**：① `fail_window` 最早阶段优先；purify/skeleton/staff/measure（含 `kMeasureOptions`）各失败点的后续窗口/补发事件/退出码；② `finish` 事件顺序与 `until` 分支：`--until purify` 不发 skeleton 事件、`--until skeleton/staff` 早退位置、`--until write` 仍走 `run_write_stage`；③ staff 失败后 `flush_failures("staff"/"measure")`、measure 失败时 `measure.started` 仅 `kMeasure` 补发；④ review 只写从 `next_review_page_` 起连续闭合页；失败仍推进 flushed/next；minimal 只写第 0 页；flush 后 `release_pixels(false)`；写失败只缓冲；⑤ 像素释放时机：`consume` 的 `release_pixels(false)`、逐页 `release_frames_through`、每出口清 `window_`、`--dump` mask 保留到收尾、`--until purify` 的 `release_pixels(true)`；⑥ `system_sort_printed_`/`single_window_batch_`/`window_report` P 流式口径、`ensure_session`/`ensure_measure_options` 的 options 细节、JSON/human 输出不变。
- **不做**：文件拆分（`src/cli/CMakeLists.txt` 测试目标显式列 pipeline 源文件；文件已是 tier X），除非完成后 >1300 行再另案。

## 2. P3 / Info 各项

### P3-1 RowAssembler 私有化（`refactor(purify): encapsulate RowAssembler state`）
- `src/purify/stitch/row/row_assembler.hpp:56`：`struct RowAssembler`→`class RowAssembler`，`public:` 仅构造与 `StitchOutput run();`，其余 16 个成员函数与 47 个数据成员私有（定义在 `system_rows.cpp`/`row_*.cpp`，成员函数仍可访问私有）；`int* row_count` 等保持原样。已确认外部仅 `system_rows.cpp:278` 构造并调用 `run()`。
- 验收：`aiaomr_purify_tests` + 基线 P/V 产物逐字节一致；无行为/输出/签名变化；不新增测试。

### P3-2 FrameBands / BandRowSample 去 mutable（`refactor(purify): move frame match caches out of value types`）
- 现状：`FrameBands` 的 `row_match_inputs`/`completeness_cache` 与 `BandRowSample` 的 `content_stats`/`number_stats` 为 `mutable` 惰性缓存；使用点仅 system 路径：`band_metrics.cpp:110`（`band_completeness_cached`）、`seam_dedupe.cpp:103-116,298-303`（`row_match_input`/`row_stats_cached`）、`sequence.cpp:95-97,313`；row 路径只读 `FrameBands` 数据、不用缓存。
- 做法：`FrameBands`/`BandRowSample` 变为纯不可变值数据；在 `system_internal.hpp` 新增 `FrameBandsCache`（按 [frame][band] 存 `optional<BandCompleteness>`、`optional<BandRowSample>`、`optional<RowStats>[2]`），由 `OrderedStitchContext`（`system/internal.hpp`）持有；三个 cached helper 改为显式接收 cache（+ frame/band 下标），按调用链调整 `seam_dedupe.cpp` 内部 helper 参数、`band_metrics.cpp`、`sequence.cpp`；`FrameBands` 的拷贝不再携带缓存。保持缓存“同一带只算一次/键为 (edge_cols, cols)”语义。
- 验收：`aiaomr_purify_tests` + 基线（含 V 行模式/系统路径）逐字节一致；grep `system_internal.hpp` 无 `mutable`；输出/阈值不变。风险中等，放 P3 最后。

### P3-3 合并 ScopedOpenCvSingleThread（`refactor(common): share OpenCV single-thread guard`）
- 4 份实现逐字节相同（hash 一致），RAII 语义正确：构造保存 `cv::getNumThreads()` 并设 1，析构恢复；禁拷贝。
- 新增 `include/aiaomr/common/opencv_threads.hpp`，`namespace aiaomr::common { class ScopedOpenCvSingleThread {...}; }`（仅 include `<opencv2/core.hpp>`，不改 `api.hpp`，不占 `api.hpp` 公共头预算）；4 处删除本地类并 include 新头：`common/review/internal.hpp`、`measure/api/parallel_cells.hpp`、`measure/staff/staff_common.cpp`、`skeleton/api/json.cpp`。公共头规则：`common` 公共头可被 measure/skeleton 引用；不新增 `.cpp`，无需改 CMake 源列表；`file_size_tiers` 只登记 `src/**`，无需登记新头。
- 验收：4 处 local 定义清零；构建 common/measure/skeleton/cli；`check_layers` 默认+strict；相关测试 + 基线；无行为变化。

### P3-4 Result 契约收紧（`refactor(common): fail loud on Result misuse`）
- `include/aiaomr/common/api.hpp`：`class [[nodiscard]] Result` 与 `Result<void>`（丢弃 `Result` 即告警）；`value() const`/`value()`/`take()` 在 `!ok_` 时 `throw std::logic_error("Result: value() on error")`（加 `<stdexcept>`；现有调用点抽查均先判 `ok`/`!r`，失败路径改为 fail-loud）；`value_or`、隐式构造、`error()` 不变；注释说明契约。
- 开启 `[[nodiscard]]` 后全量编译（8 套件 + CLI），逐条审查新告警：真实应检查的补处理；确认无用的清理调用才可 `(void)` 并注释理由（不要一刀切）。
- 新增 `src/common/tests/unit/result_test.cpp`（tier S 登记 + 重配）：成功 `value/take/value_or`；错误时 `ok()==false`、`value()/take()` 抛 `std::logic_error`、`value_or` 返回 fallback；`Result<void>` 错误状态。
- 验收：8 套件全过 + 新测试 + 基线；`check_format`/health。

### Info-1 SkeletonSession moved-from（`fix(skeleton): reject moved-from SkeletonSession use`）
- `src/skeleton/api/build.cpp`：`append_window/take_window/finish` 开头 `if (!impl_) return make_error(ErrorCode::kSkeletonFailed, "skeleton: moved-from session");`，与 `RowRelayoutReviewWriter` 的 moved-from 报错一致；`result()/take_result()` 签名不能返回错误，保持前置条件并在 `api.hpp` 注释写明。
- 测试：在既有 `src/skeleton/tests/unit/window_session_test.cpp` 增一个 moved-from 用例（move 后 append/take_window/finish 返回错误；不另建文件）。
- 验收：`aiaomr_skeleton_tests` + `aiaomr_cli_tests` + 基线。

### Info-2 不改项
- `Reader`（skeleton/config.cpp 16 行局部 helper）：保留；改自由函数无收益。`WindowReviewCoordinator`、`GlyphClassifier`、`HeadIndex`、`BandInkProfile`、pimpl 会话均维持；不引入继承。

## 3. 统一验证与门禁

**基线（动手前一次）**：用当前 HEAD 构建，跑代表性离线用例并存 `build/tmp/oop_cleanup/before/`：P 流式（`--window-systems` 1/2/8）、V 行重排（hanabi）、`--until purify|skeleton|staff|measure|write`、`--review full|minimal`、`--dump`、`--no-review`；每个用例存退出码、stdout/stderr、事件 JSON、层 JSON、review PNG/JSON 的 sha256（stub：`--provider stub --stub-path tools/assessment/fixtures/stub/{P,V}`；不连网）。每提交后重跑并逐字节比较；差异先定位，不调 golden/输出。
**受影响测试**：P2/P3-1/P3-2 → `aiaomr_cli_tests`、`aiaomr_purify_tests`（P3-2 另含 measure 窗口用例）；P3-3 → common/measure/skeleton/cli 测试；P3-4 → 全 8 套 C++ 套件（当前合计 505 cases / 116,428 assertions）+ 新 result 测试；Info-1 → skeleton+cli。新增测试后需 `cmake --preset dev-ninja` 重配。
**最终门禁**：`check_format`、health 7/7、`check_layers`（默认+strict-submodules）、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check`；不新增阈值/不重建 registry。不做全量 assessment（除非另开）。

## 4. 风险、回滚与工作量

- 最高风险：P2 的失败/事件/像素顺序与 P3-2 system 路径缓存；靠“提交 1 纯搬移、之后每提交只搬一项 + 前后基线逐字节对比”控制。任何一步差异：回滚该提交再定位；9 个提交彼此独立。
- 不引入结构测试：只补 P3-4（Result 错误契约）与 Info-1（moved-from 错误路径）两个真实行为测试。
- 工作量：P2 约 2–2.5 天；P3-1 约 0.5；P3-2 约 1–1.5；P3-3 约 0.5；P3-4 约 0.5–1；Info-1 约 0.25；合计约 **5–6 天**。
- 最终报告：各提交实际行数/成员数（P2 前后 WindowPipeline 行数与字段、P3-1 私有化成员数）、基线用例数与 sha 对比结论、受影响测试实际数字、门禁命令与结果、生产净行数、未验证项（未跑全量 assessment/C4）。

## 5. 交付

- 9 个 Conventional Commits（见 §0 表），每提交一事；P2 的 4 个提交信息见 §1，P3/Info 见 §2。
- 本计划随实施更新状态与结果；旧的 P2 单文件计划（`docs/plan/20270102_window_pipeline_refactor.md`）由本计划取代并删除。

## 6. 实施结果（2027-01-02，含 P2/P3-2 回退）

**最终保留**：P3-1 `db118f03`（RowAssembler 封装）、P3-3 `56f6fbe5`（共享 OpenCV guard）、Info-1 `fc75169c`（moved-from 守卫）、P3-4 `e6ce8f1b`（Result 契约）及后续 `48b10a57`（`value_or` 收窄）；校准 registry 行号刷新 `a4e08201`；本结果文档提交。Info-2 按计划不改。

**已实现后回退**：P2 的 4 个提交 `d94d4f25`/`7bd8ba70`/`883491f0`/`46651129` 由 `6b30687d revert(cli): drop window pipeline stage split` 回退；P3-2 `ac83e7d6` 由 `cb2339bf revert(purify): drop explicit frame cache` 回退。原因：复核生产净增 +241 的构成时，P2 占 +188、P3-2 占 +81；两者都不是缺陷修复或防御代码，但收益不匹配成本，用户选择方案 D（回退这两项、保留去重与契约项），历史提交保留在 log 中、未改写历史。

- **P2（已回退）**：实现后 `pipeline_measure_stages.cpp` 1128→1316 行（+188）；`WindowPipeline` 960 行 / 24 字段 → 680 行 / 12 字段（driver -280）；4 个阶段类合计 +436（其中约 18 个 3 行式 getter/转发 ≈54 行），helper +32；driver 680 行未达 450–550 目标。回退后文件恢复 1128 行、`WindowPipeline` 960 行 / 24 字段，与 `c46b266b` 逐字节一致。
- **P3-2（已回退）**：实现时新增显式 `FrameBandsCache` 并沿调用链传参（+81），且 row 模式每次匹配重算 160 列样本；`mutable` 缓存并非正确性缺陷。回退后 6 个 purify 文件与 `c46b266b` 逐字节一致，`system_internal.hpp` 恢复 `mutable`。
- **P3-1（保留）**：`RowAssembler` struct→class；除公开构造与 `run()` 外，47 个数据成员 + 15 个成员函数私有；文件 134 行；净 +2。
- **P3-3（保留）**：新增 30 行 `include/aiaomr/common/opencv_threads.hpp`，4 处本地类清零（净 -46）。
- **P3-4（保留）**：`Result`/`Result<void>` 加 `[[nodiscard]]`；`value() const`/`value()`/`take()` 失败抛 `std::logic_error("Result: value() on error")`；`value_or`/`error()`/隐式构造语义不变（为守住公共头 270 行预算，`value_or` 改写为等价三元表达式）；`api.hpp` 269 非空行；新增 `result_test.cpp`（50 行，3 cases / +22 assertions）；4 处 dump 调用（3 个测试文件）补 `REQUIRE(dump.ok())`；净 +2。复核后（同日后续提交 `48b10a57`）：`value_or` 由 `template <typename U> U value_or(U fallback)` 收窄为 `T value_or(T fallback) const`（`return ok_ ? value_ : std::move(fallback);`）；此前 `U` 与 `T` 解耦允许跨类型/窄化，且生产无调用点（全仓 21 处 `.value_or(` 均来自 `std::optional`/toml，只有 `result_test` 3 处用 `Result::value_or`）。公共头仍 269 非空行，`result_test` 未改。
- **Info-1（保留）**：`append_window`/`take_window`/`finish` moved-from 返回 `kSkeletonFailed`；`result()/take_result()` 文档为前置条件；`window_session_test.cpp` +1 case / +6 assertions；净 +14。
- **最终验证（回退 + `value_or` 收窄后全套重跑）**：8 套件 **509 cases / 116,460 assertions** 全过（common 20/240、recognition 29/361、purify 65/1,391、skeleton 88/92,362、measure 132/15,830、assemble 71/1,234、writers 34/493、cli 70/4,549）；基线 `after_value_or` 83 文件、8 用例、退出码与事件序列与 `before_a` 一致；health 7/7；`check_layers`（默认+strict）、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_format`、`git diff --check` 通过。
- **校准 registry**：回退后相对原始基线仅剩 P3-3 引起的 2 处行号变化（`kReviewLowConfidenceThreshold` 的 source `internal.hpp:76→56`、样本引用 `line 74→54`），阈值/证据/owner 等字段 0 变化；`--strict-evidence` 通过。
- **生产净行数**：`src+include` 非测试 **+77 / -105（净 -28）**（P3-1 +2、P3-3 -46、P3-4 +2、Info-1 +14）；测试 +75 / -4（`result_test.cpp` +50、Info-1 +17、4 处 dump 断言 +8）。
- **格式备注**：回退提交恢复的旧代码行不是当前 clang-format 眼中的“干净行”，提交前 `check_format`（对比当时 HEAD）会报这些旧行；未对回退文件做批量格式化。工作区干净时默认 `check_format` 通过，`check_format --base c46b266b` 通过（相对基线的最终改动行全部干净）。
- **未验证项**：未跑全量 assessment/C3/C4 与 pytest（计划范围外）；P2/P3-2 已不在最终树中。
