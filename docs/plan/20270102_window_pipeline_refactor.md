# WindowPipeline 拆分计划（2027-01-02）

状态：待实施。目标：把 `src/cli/pipeline/pipeline_measure_stages.cpp` 中约 960 行、24 个数据成员、23 个成员函数的 `WindowPipeline` 从上帝类拆成“阶段驱动 + 4 个内部阶段状态”，消掉 `finish()`（约 243 行）与 `process_window()`（约 202 行）两个巨型方法；**行为、事件顺序、失败优先级、产物与退出码逐字节不变**。

范围：只动 `src/cli/pipeline/pipeline_measure_stages.cpp`。不改公共头/API、不改 `WindowReviewCoordinator` 对外语义、不改阈值/输出/配置；不做文件拆分（理由见 §6）。`docs/architecture/module_contracts.md` 仍以 `WindowPipeline` 为窗口入口，无需改。

## 1. 现状与耦合

- 唯一使用者：`run_window_stages()` 构造一个 `WindowPipeline`，以 `PurifyProgressCallback` 多次调用 `consume(final_page)`，最后 `finish()`；类在匿名命名空间，不对外暴露。
- 真实问题不是继承/虚函数（此仓 0 继承），而是**状态与顺序集中**：

| 方法 | 约行数 | 职责 |
|---|---:|---|
| `finish()` | 243 | purify 收尾 → skeleton → staff → measure/write；全部阶段事件、`until` 早退、失败补发 |
| `process_window()` | 202 | 单窗口 skeleton → staff → measure；逐页释放、失败短路 |
| `consume()` | 67 | 页边界切窗、purify 页输出/释放 |
| `process_purify_pages()` | 64 | 按页投影/dump/purify review |
| `flush_review()` / `collect_page_data()` | 54 / 51 | 页闭合 review 数据组装与写出 |

- 24 个成员按用途分簇：
  - 窗口切分：`consumed_systems_`、`page_system_end_`、`single_window_batch_`、`system_sort_printed_`
  - 失败：`fatal_`、`fatal_stage_`（`FatalStage` + `fatal_rank` 最早阶段优先）
  - purify 页输出：`next_display_page_`、`page_review_flushed_`、`next_review_page_`、`wrote_any_purify_page_`、`window_dump_ms_`
  - skeleton：`session_`、`window_`、`skeleton_ms_`
  - staff：`staff_cell_ms_`、`staff_stage_rows_`、`staff_ms_`
  - measure：`cells_options_`、`rest_options_`、`measure_result_`、`measure_review_rows_`、`measure_ms_`
  - review：`review_`（`WindowReviewCoordinator`）；共享：`context_`
- 三处强耦合，重构时不得改变：
  1. **失败优先级**：`fail_window()` 按 `fatal_rank` 保留最早阶段错误；`process_window` 入口/各阶段后的继续规则（staff 失败后后续窗口只补 skeleton；measure 失败后补 skeleton+staff；purify/skeleton 失败停止）与 `finish` 的补发位置都是 baseline 口径；
  2. **事件顺序**：`skeleton.started` → `skeleton.done` → `staff.done` → `measure.started` → `measure.done` → `run.finished`，与 `--until purify|skeleton|staff|measure|write` 及失败阶段绑定；
  3. **跨阶段数据**：`window_`（skeleton→staff→measure 当前窗口裁片）、`context_.staff_symbols`、`session_->result().meta`、`page_review_flushed_`/`next_review_page_`、`context_.purified` 像素释放时机。

## 2. 目标结构（完成后）

`WindowPipeline` 只做**驱动**（目标约 450–550 行、约 12 个字段）：`context_`、`review_`、`WindowFatal fatal_`、`consumed_systems_`、`page_system_end_`、`single_window_batch_`、`page_review_flushed_`、`next_review_page_`，持有 4 个阶段对象：

| 内部类型（匿名命名空间，同文件） | 拥有的状态 | 主要方法 |
|---|---|---|
| `PurifyPageStage` | `next_display_page_`、`wrote_any_purify_page_`、`window_dump_ms_` | `process_display_pages`、`project_page(s)`、`release_pixels`、`release_frames_through`、`page_needs_review_frames`、`keep_zero_system_image`、`window_report`、`dump_purify_outputs` |
| `SkeletonWindowStage` | `session_`、`system_sort_printed_`、`window_`、`skeleton_ms_` | `ensure`、`append_and_take`、`dump_crops`、`finish_and_take_result`、`window()`/`meta()` |
| `StaffWindowStage` | `staff_cell_ms_`、`staff_stage_rows_`、`staff_ms_` | `read_window`（符号仍累加到 `context_.staff_symbols`）、行数据访问 |
| `MeasureWindowStage` | `cells_options_`、`rest_options_`、`measure_result_`、`measure_review_rows_`、`measure_ms_` | `ensure_options`、`read_window`、`result()`/`review_rows()` |

- 新增极小 `WindowFatal`：`std::optional<common::Error> error; FatalStage stage;` + `fail(error, stage)`（保留现有 `fatal_rank` 规则）+ 谓词（`stop_windows()`、`continue_after_skeleton()`、`blocks_measure()`）。`WindowPipeline` 与各阶段只通过它记录失败，不新增异常路径。
- `flush_review()`、`collect_page_data()`、`finish_review_stage()` **留在 driver**：它们跨阶段取数（pages + skeleton meta + measure + staff rows），放在任一阶段都会反向依赖其余阶段；`WindowReviewCoordinator` 继续只负责 review 写出/行重排/失败缓冲。
- `WindowFatal`/阶段对象都是内部实现细节，无继承、无虚函数、无公共头改动。`window_` 归 `SkeletonWindowStage`，`process_window` 用 scope-exit guard 确保每个出口都释放（替代当前 8 处手写清空）。

## 3. 实施步骤（4 个提交）

### 提交 1：`refactor(cli): split window pipeline finish and window phases`

只做方法级拆分，成员布局不动：

- `finish()` 变 10 行顺序表，拆出：
  - `std::optional<int> finish_skeleton_stage()`：purify dump 失败→`skeleton.started`→session finish/take_result→skeleton dump/review→`skeleton.done`→staff fatal；`until=="skeleton"` 时完成退出并返回码；
  - `std::optional<int> finish_staff_stage()`：staff 计时/dump/review→`staff.done`→measure 前 fatal；`until=="staff"` 时完成退出；
  - `int finish_measure_stage()`：measure 汇总/cells==0 失败/dump/review/`measure.done`/`until=="write"`/最终事件与 human 行。
  - `nullopt` = 继续下一阶段；`finish_purify_only()` 保持原样。可选抽纯构建函数 `staff_done_json`、`measure_finish_json`。
- `process_window()` 拆出：
  - `bool process_skeleton_window(span systems, size_t systems_begin)`（append 逐页/整批、take_window、crop dump、skeleton review flush、skeleton 后短路）；
  - `bool process_staff_window(bool allow_row_relayout)`；
  - `bool process_measure_window(span<const StaffSymbols> window_symbols, bool allow_row_relayout)`；
  - 返回 `false` 表示调用方应停止本窗口；`process_window` 只保留入口 fatal 判定、阶段编排、共享 `window_symbols` 计算与 RAII 释放。
- 去重：`needs_write_all_rows(const RunOptions&)` 同时用于 `process_window` 与 `collect_page_data`；`window_symbols` 只算一次。
- 失败谓词命名（`stop_windows()` 等）对照原条件逐条核对；**不合并/不重排**任何事件。
- 验收：基线对比 + `aiaomr_cli_tests` 全过。

### 提交 2：`refactor(cli): extract skeleton window stage`

- 引入 `WindowFatal`（`fatal_`/`fatal_stage_` 合并，`fail_window` 变薄封装）。
- 新增 `SkeletonWindowStage`，搬入 `session_`、`system_sort_printed_`、`window_`、`skeleton_ms_` 及 `ensure_session`/skeleton append/take/dump/finish 逻辑；driver 访问 `skeleton_.window()/meta()`。
- `process_skeleton_window` 与 `finish_skeleton_stage` 改为调用阶段对象；行为不变。
- 验收：基线对比 + `aiaomr_cli_tests`。

### 提交 3：`refactor(cli): extract staff and measure window stages`

- 新增 `StaffWindowStage`（`staff_cell_ms_`、`staff_stage_rows_`、`staff_ms_`）与 `MeasureWindowStage`（`cells_options_`、`rest_options_`、`measure_result_`、`measure_review_rows_`、`measure_ms_`）。
- `process_staff_window`/`process_measure_window` 的逻辑下沉到阶段对象；driver 的 `finish_staff_stage`/`finish_measure_stage`/`collect_page_data` 通过访问器取数据；`context_.staff_symbols` 仍由 context 持有（不要搬）。
- 验收：基线对比 + `aiaomr_cli_tests`。

### 提交 4：`refactor(cli): extract purify page stage`

- 新增 `PurifyPageStage`（`next_display_page_`、`wrote_any_purify_page_`、`window_dump_ms_` + 页投影/dump/释放逻辑）；`page_review_flushed_`、`next_review_page_` 仍归 driver（与 `flush_review` 强相关），必要时作为只读/引用参数传入。
- `consume` 中的 `process_purify_pages`、`release_pixels`、`release_frames_through` 委托给 `pages_`；`window_report`/`dump_purify_outputs` 同理。
- 验收：基线对比 + `aiaomr_cli_tests` + 门禁。

## 4. 必须保持的行为（逐条对照原码）

1. `fail_window` 最早阶段优先；purify/skeleton/staff/measure（含 `kMeasureOptions`）各失败点的后续窗口行为、补发事件、退出码不变。
2. `finish` 中 `until` 分支与事件顺序不变；`--until purify` 走 `finish_purify_only` 且不发 skeleton 事件；`--until skeleton/staff` 的早退位置不变；`--until write` 仍走 `run_write_stage`。
3. `staff` 失败后 `finish_skeleton_stage` 的 `review_.flush_failures("staff"/"measure")`；measure 失败时 `measure.started` 的补发条件（仅 `kMeasure`、不含 `kMeasureOptions`）不变。
4. review：`flush_review` 只写从 `next_review_page_` 起连续的闭合页；失败仍推进 `page_review_flushed_`/`next_review_page_`；`minimal` 只写第 0 页；flush 后 `release_pixels(false)`；写失败只缓冲，不阻断主产物。
5. 像素生命周期：`consume` 中 `release_pixels(false)` 的顺序；`process_window` 逐页 `release_frames_through`；每个窗口出口都清空 `window_`；`--dump` 时 mask 保留到收尾；`--until purify` 的 `release_pixels(true)`。
6. `system_sort_printed_` 整批 append、`single_window_batch_` 单窗回退、`window_report` 的 P 流式口径不变。
7. `ensure_session` 的 options 细节（`keep_crop_sub_images`、`training_dump_dir`、`layout_rows`、`string_count_hint`）和 `ensure_measure_options` 的 audit/training 字段不变。
8. 输出字段/顺序/文案、`stdout`/human 行、JSON 事件与退出码不变。

## 5. 验证与验收

**基线（提交 1 之前）**：用当前 HEAD 构建，跑代表性命令并保存到 `build/tmp/window_refactor/before/`，覆盖：
- P 流式（`--window-systems` 1/2/8）、V 行重排（如 hanabi）、`--until purify|skeleton|staff|measure|write`、`--review full|minimal`、`--dump` 级别、`--no-review`；
- 每个用例保存退出码、stdout/stderr、事件 JSON、`score_doc.json`/层 JSON、review PNG/JSON 的 sha256。使用离线 stub（`--provider stub --stub-path tools/assessment/fixtures/stub/{P,V}`），不连真实网络。

**每个提交后**：同一命令重跑，与 before 逐字节比较；任何差异先定位，不调整 golden/输出。再跑 `aiaomr_cli_tests`（当前 70 cases / 4549 assertions；含 `window_streaming_test`、`window_all_test`、`window_all_cli_test`、`event_contract_test`、`write_stage_test`）；必要时补跑 `aiaomr_skeleton_tests`、`aiaomr_measure_tests`。最终：`check_format`、health 7/7、`check_layers`（默认+strict-submodules）、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check`。不新增阈值/不重建 registry。

**构建**：`ninja -C build/ninja -j 20 aiaomr aiaomr_cli_tests`（或 `cmake --build --preset dev-cli -j 20`）；新增源文件才需重配，本计划不新增。

## 6. 非目标与不做的事

- 不改行为：不“顺手”修 review 顺序、不合并失败分支、不改事件字段/错误文案/退出码、不改阈值与评估。
- 不做 P3：`RowAssembler` 私有化、`ScopedOpenCvSingleThread` 合并、`mutable` 缓存、`Result` API 收紧均另案。
- 不引入继承/虚函数/统一 Stage 接口/流水线框架；不做文件拆分：`src/cli/CMakeLists.txt` 的测试目标显式列出 pipeline 源文件，新增 `.cpp` 要同步 CMake + `tools/file_size_tiers.py` + 重配，而 `pipeline_measure_stages.cpp` 已是 tier X、无行数压力；本计划目标是把类变薄，不是换文件。若完成后单文件仍 >1300 行或多人并行冲突，再另开“拆 TU”任务（新增内部头 + 阶段 cpp、登记 tier、改 CMake 测试源列表）。

## 7. 风险、回滚与工作量

- 风险最高处：失败/事件顺序与像素释放；用“提交 1 纯搬移、提交 2–4 每次只搬一个阶段 + before/after 逐字节对比”控制。若某一步出现差异，回滚该提交再定位；四个提交彼此独立可回滚。
- 不预设新测试：这些路径已有窗口等价/事件契约测试与基线对比；不为重构新增“结构测试”。
- 工作量：提交 1 约半天；提交 2–4 各约 0.5–0.75 天；含基线与门禁约 2–2.5 天。完成后 `WindowPipeline` 约 450–550 行/约 12 字段，两个 200+ 行方法消失；全部产物与事件与 HEAD 一致。

## 8. 交付

- 4 个 Conventional Commits（§3），每个提交信息只做一事。
- 最终报告：`finish/process_window` 拆分前后行数、`WindowPipeline` 成员数、基线用例数与 sha 对比结果、`aiaomr_cli_tests` 实际数字、health/门禁命令与结果、未验证项（不做全量 assessment，除非另行要求）。
