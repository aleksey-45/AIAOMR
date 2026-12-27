# 页窗口流式化：skeleton → measure（K=2 默认，K∈1..4）（2026-12-27）

计划：`docs/plan/20261227_page_window_streaming_plan.md`；实现契约：本轮 lead 工作笔记
`build/tmp/window_design.md`（非提交物，不进库；要点已并入 §1）。对象：`HEAD e4484eb5`
（含 perf round 2 `81832a58`）+ 本轮工作区（纯页窗口流式化；与前序任务无关）。基线 exe = `build/tmp/window_verify/base_exe/aiaomr.exe`
（= `build/tmp/perf_base_exe/aiaomr.exe`，SHA-256 `5AE60A72…1B31E4`，只读保留不重建）；新 exe =
`build/ninja/src/cli/aiaomr.exe`，SHA-256 `6CFC29C7B34106A4F8E3196B42FEE75BA0E4ACB56896008D3C8111A6FCCA57DA`
（11:48:27，含 timing 归属修复；34 单元 sweep、plan_b K 扫、直接 CLI 矩阵与 black_shout 复测全部跑完后
复核 sha 未变；`build --target all` 复核 no work to do）。Windows，20 逻辑 CPU / 31.7 GiB。
全量 A/B：`--until measure --jobs 4 --no-deterministic`（`build/tmp/window_verify/perf_run.py`，
psutil 50 ms 采样进程树 RSS；34 单元）；单单元/直接 CLI 用 `build/tmp/window_verify/probe_exe.py`
与 `direct_matrix.py`（直接调 exe，等价 assessment 参数：`--class P --provider deepseek --dump
--json`、review 参数按口径）。K 选择：34 单元经 `wrappers/aiaomr_kK.cmd` 追加 `--window-pages K`
（assessment harness 无 CLI 参数透传）；直接 CLI 直接传 `--window-pages K`。全部生成物在
`build/tmp/`（不入库）。不改阈值/判定/truth/输出格式；`--window-pages` 是运行期 CLI 选项，不进
config/spec 键（24 键不变）。

## 0. 结论摘要

- **内存（主收益，34 单元 jobs=4；3 个基线 rep 均值 vs 新 exe 6 个 K rep：K2 两 rep、K1/K3 一 rep、K4 两 rep）**：
  单进程峰值 RSS（peak child）**3737.3 → 697.2 MiB（K=2，−81.3%）**；进程树峰值 **7908.9 → 2391.2 MiB（−69.8%）**。
  K=1：child 666.9 / tree 1884.0 MiB；K=3：923.9 / 3084.3 MiB；K=4：1144.8 / 3693.6 MiB（−69.4% / −53.3%）。
  峰值随 K 单调增大，K=2 在“峰值×窗口数”上折中；计划目标（plan_b `--until staff` 400–600 MiB）达成。
- **时间（无回归）**：34 单元 wall 均值 **117.05 → K1 117.38 / K2 116.20 / K3 115.09 / K4 115.82 s**
  （+0.3% / −0.7% / −1.7% / −1.1%）；CPU **1217.9 → 1278.3 / 1272.9 / 1257.5 / 1262.4 s**
  （+5.0% / +4.5% / +3.2% / +3.7%，窗口切换/并行粒度的小幅开销，无 wall 退化）。
- **plan_b 直接 CLI（review full，单 rep）**：`--until staff` **2991.0 → K2 499.8 MiB（−83.3%）**、
  `--until write` 3016.1 → 742.7（−75.4%）、`--until measure` 3002.5 → 674.6、`--until skeleton`
  2376.3 → 477.2；no-review staff 1908.7 → 442.3（−76.8%，落计划 400–600 MiB 目标）；
  `--dump-level full` write 3018.3 → 1371.1（−54.6%）；`--restack` 3193.7 → 3064.1（几乎不降：非流式
  整批 purify 仍保留全部页图）；`--until purify` 1265.8 持平（不窗口化）。wall 各口径 ±0.7 s 内。详见 §3.2/§3.3。
- **行为不变（等价性）**：34 单元 review 树 715 文件（review PNG/JSON/GP/annotations/trace）：
  **15 个 clean run（3 基线 rep + 12 个 K run；其中旧 exe 的 6 个 K rep 只用于输出等价，见 §2.1）data 差异 0 文件**；
  与 `perf_ab/base{1,2}` 旧基线也 0 data 差异；K 之间互比 0 data 差异。仅 4 个已知汇总文件（`index.json`、`P/index.json`、
  `report.json`、`report.md`）因耗时/并行完成顺序不同（基线两跑本身也差这 4 个）。
  34/34 单元 status 一致（pass 17 / fail 12 / pending 5）。直接 CLI 矩阵、plan_b K 扫、
  `--restack`、go_go_maniac 混合行、black_shout K=2 复测：见 §2/§3（全部 out/review/events/stderr 等价）。
- **测试/门禁**：C++ 8 套件 **448 cases / 107,477 assertions，8/8 exit 0**（含新增 skeleton 窗口 7 例、
  measure 窗口 3 例、CLI 窗口 2 例）；pytest **130 passed / 1 skipped**；health **7/7** +
  `git diff --check`（calibration `--strict-evidence` PASS，仅既有 377/493 `selection_method=unrecorded` WARN）。
- **异常记录**：一次 34 单元 K=2 rep（`k2a`，旧 exe 596070A1）在 assessment harness 侧
  `_clean(review_dir)` 抛 `UnsafeCleanError`（`Path.resolve()` 瞬时给出 `\\?\` 前缀；该单元 duration 0、
  无事件、CLI 未启动），非 CLI/窗口差异；已排除并按 lead 要求用新 exe 重跑 K=2 两个 clean rep
  （k2d/k2e），另单独重跑 black_shout K=2 直接 CLI 确认（见 §2.6）。

## 1. 改了什么

### 1.1 像素/数据归属（skeleton API）

`include/aiaomr/skeleton/api.hpp`：
- `MeasureCrop` / `MeasureRow` 变为纯数据：删除 `MeasureCrop.{image,staff_image,tab_image,slide_margin_left,
  slide_margin_right}` 与 `MeasureRow.image`；整曲 `SkeletonResult.measures` 不再携带像素。
- 新增 `MeasureCropImages`（`image/staff_image/tab_image/slide_margin_left/right` + `rows`，`rows` 与
  `MeasureCrop.rows` 同下标）与 `MeasureCropWindow{measures, images}`（同长，`images[i]` 属于 `measures[i]`）。
- `MeasureInput` 增 `row_images`（与 `rows` 同下标；空 = 按 `row.local_box` 从 `image` 现裁）；
  `measure_crop_input(MeasureCrop, MeasureCropImages)` 显式投影。
- 新增 `SkeletonOptions.window_pages{2}`（0=整批；1..4；越界 `E_SKELETON_FAILED`；运行期选项，不进 config）。
- `dump(SkeletonResult, DumpOptions)` 只写 skeleton.json；新增 `dump_crops(MeasureCropWindow, dir)`
  按全局 `measure.index` 写 `measure_N.crop/staff/tab.png`（与旧整批 PNG 字节一致）。

### 1.2 `SkeletonSession`（pimpl 跨页会话）

`src/skeleton/api/build.cpp` + `finalize.cpp`：
- `append_window(pages, page_index_offset)`：按页处理、追加数据、像素留 pending；末尾执行**静默**
  派生 meta 刷新（`refresh_derived_meta` = `propagate_time_signatures` / `finalize_meta` /
  `apply_signature_meta_changes` / `capture_system_evidence` / `restore_system_evidence` /
  `propagate_effective_meta`，warnings 关），使窗口内 staff/measure 读到的 `time_*`/rows clef/key 与整批一致。
- `take_window()` 移出 pending `MeasureCropImages` 并复制本窗口 `MeasureCrop`（全局 index）；
  再次调用返回空窗口。`finish()` 做非空校验后按 canonical 顺序带 warning 跑 5 个 pass 一次
  （`restore_system_evidence` 恢复原始 header 证据，二次 pass 不重复/不改写数据）；`take_result()`
  移出整曲数据。
- `system_sort_printed=true`（V 旧滚动）只允许一次整批 append，二次 append 报错。
- `build_skeleton` 改为 session 便捷封装：按 `window_pages` 分窗（0=全部），不保留像素。

### 1.3 measure 窗口 API

`include/aiaomr/measure/api.hpp`、`src/measure/api/{cells,row_cells,crop_input}.cpp`、
`src/measure/internal/row_frame.hpp`：
- `read_staff_cells(meta, window, inputs, staff_options)`、`read_measure_cells(meta, window, inputs,
  options, staff_symbols)`、`read_measure_rows(meta, window, inputs, staff_options, rest_options)`：
  入参由 `SkeletonResult` 改为 `ScoreMeta + MeasureCropWindow`；结果按窗口序、全局 `index`；
  `inputs` 为空 = 全部单小节/time=0，非空须与 `window.measures` 同长（否则 `E_MEASURE_FAILED`
  `inputs size ... != measures size ...`）。
- 恢复旧 perf round 语义：staff 路径仍按格/按对现建轻量投影（不常驻 5 图快照）；行图优先
  `row_images[row]`，空则 `crop_region(image, row.local_box)`；跨小节 tie/slur 补检只在
  `same_system` 相邻对（窗口按页切分，system 不跨页，故不跨窗丢失）。
- `read_measure_rows` 的 per-row 休止/符号仍走 `Image` 帧；legacy 单 staff+TAB（crop.rows 空）
  `read_staff_cells.rows` 由 meta 合成目标行、`read_measure_rows.rows` 保持空。

### 1.4 review / dump 按窗口

`src/cli/review/**`：新增 `ReviewWindow`（pages/report/meta/窗口 measures/cells/symbols/staff_rows/
`allow_row_relayout`）与 `write_review_window(...)`（`append_annotations=false` 覆盖、`true` 追加
合并 `json/annotations.<stage>.review.json`；页 `.index` 全局 → 文件名/编号不变）；`write_single_measure_review`
改收 `MeasureCropImages`；旧 `write_page_review` 保留为 V/S 单窗（`allow_row_relayout=true`）包装。
`src/purify/evidence/dump.cpp`：`purify::dump` 支持 metadata-only 页（页图已释放，JSON-only 用
`image_width/height` 快照产出 annotations/systems/report；`images=true` 缺页图显式报错）。

### 1.5 CLI 融合 P 窗口循环

`src/cli/pipeline/**`、`src/cli/core/options.{hpp,cpp}`：
- `--window-pages N`（`CLI::Range(1,4)`，默认 2；越界解析错误 exit 3；运行期选项）。P（`--class P`）
  且 until∈skeleton/staff/measure/write 时，recognition+purify 逐页（`purify_append`）并在攒满 K 页
  （或尾页）时回调 `WindowPipeline::process_window`：`session.append_window` → `take_window` →
  staff → measure → 本窗口 review/dump → 释放窗口裁片与页图（`--dump-level full` 需整页 PNG 时保留页图）。
- V/S/auto 仍走既有单窗整批（`process_single_window`，`allow_row_relayout=true`）；P `--restack` 等
  非流式净化在整批 purify 后由 `process_remaining_windows()` 按 K 补跑。
- 事件批处理顺序不变：`skeleton.started/done`、`staff.done`、`measure.started/done`、`write.*` 延迟到
  所有 `recognition.done*` + `purify.done` 之后按序发出；每窗 review 写/索引失败先缓冲
  （`buffer_review_failure`）到 stage 边界 `flush_review_failures` 再按批序发事件，`review.render`/
  `run.finished` 收尾一次；`minimal` review 首窗失败后停后续窗口；错误路径可能留下更早窗口已写的
  review 文件（基线无）。
- 写层（assemble/GP7/MusicXML/审查 GP copy/index）仍在全部窗口结束后一次性提交（`run_write_stage`，
  从 `pipeline_stages.cpp` 移到 `write_stage.cpp`），不在窗口内写 GP。
- timing 归属修复：`purify` 计时器只包 `purify_append`，`on_window` 回调在其后（此前窗口处理落在
  purify 桶里 → 34 单元 purify 36s→330s 且窗口工作双计）；修复后 purify 36.7→36.0s，`total` 稳定
  （+0.2~+2%）；`dump` 桶 152→67s 是**归属变化**（逐窗 crop dump/review 不再计入旧的一次性 dump
  计时器，非 I/O 变快），wall 才是权威口径。
- 其它：`write_stage.cpp` 承接 `run_write_stage`；`write_stage` 的 `--musicxml`/`--write-tracks`/
  review GP copy/index 行为保持（A/B 输出逐字节一致）。

### 1.6 删除/收敛

- 删除 `MeasureCrop`/`MeasureRow` 的 6 个像素字段（数据与像素彻底分离；整曲结果不再留图）。
- 删除 skeleton 旧 `dump` 内联 crop PNG 分支（拆到 `dump_crops`）；`dump` 只 JSON。
- 删除旧 measure 阶段接口（`read_staff_cells/read_measure_cells/read_measure_rows(SkeletonResult,…)`、
  `measure_crop_input(SkeletonResult,…)`）。
- 删除 `pipeline_stages.cpp` 旧 `run_skeleton_stage` / 分离的 staff/measure 阶段编排，统一进
  `WindowPipeline`（`pipeline_measure_stages.cpp`）；`run_write_stage` 移入 `write_stage.cpp`。
- 删除 review 里对 `MeasureCrop.image` 的直接读取（改 `MeasureCropImages`/`ReviewWindow`）。
- 5 个 assemble 测试的 dummy `crop.image.*` 初始化（生产 assemble 从不读 crop 图像；`track_assembly_test`
  的 `crop.image.width=400` 是 `tab_page_frame` 旧回退口径，改为 `crop.box = {0,0,400,200}` 保持断言）。
- 未引入新旧两套并行路径（P 融合 / V 单窗共用同一 `WindowPipeline`）；`build_skeleton` 仅封装会话。
- 未改阈值/px/校准/truth/输出格式；无新 config 键（config/spec 24 键不变）。

### 1.7 生产净行数

`git diff --numstat HEAD`（生产 = `src/`+`include/`，排除 `/tests/`；不含 `build/tmp` 验证脚本）：
**43 文件，+1952 / −1056，净 +896 行**（本轮 diff 为纯页窗口流式化 + registry/spec/docs 同步；
页面窗口的增删集中在 `src/cli/pipeline/pipeline_measure_stages.cpp`(+310)、
`src/skeleton/api/build.cpp`(+160)、`src/cli/pipeline/write_stage.cpp`(+109)、`src/cli/review/review_page.cpp`(+68)、
`src/skeleton/api/finalize.cpp`(+55)、`include/aiaomr/skeleton/api.hpp`(+54) 等）。
测试：tracked +802/−421 + 3 个新窗口测试文件（500+425+239=1164 行）= 净 +1545。
文档：既有 spec/架构 docs +412/−383（tracked numstat）+ 新增本报告 485 行（随本次提交入库；行数按最终文件计）。

## 2. 等价性验证

### 2.1 34 单元 A/B（review 树全文件 sha256）

命令：`build/tmp/window_verify/run_sweep.py`（内部 `perf_run.py <exe|wrapper> <out> 4`）；基线 rep
= base exe（`base1/base2/base3`），K rep = `wrappers/aiaomr_kK.cmd`。比较：`analyze_sweep.py`
（对每棵树全部文件 sha256；known-noise = 非 `json/` 下的 `index.json`/`report.json`/`report.md`；
结果 `build/tmp/window_verify/sweep/analysis_final.txt`、`analysis.json`）。

- 715 文件/树（34 单元）。共 15 个 clean run：3 基线 rep（base1/base2/base3，基线 exe 5AE60A72）+
  12 个 K run（k1,k1b,k2b,k2c,k2d,k2e,k3,k3b,k4a,k4b,k4c,k4d；其中 k1/k2b/k2c/k3/k4a/k4b 为旧 exe
  596070A1，仅用于输出等价——其 wall/峰值同样一致，但 stage 分桶受 timing 归属 bug 影响；
  新 exe 6CFC29C7 的 rep 为 k1b/k2d,k2e/k3b/k4c,k4d，用于 §3 性能统计）。
  所有 clean run 相对 `perf_ab/base1`、`perf_ab/base2`、fresh base rep 以及 K 两两互比：**data 差异 0、missing 0、
  extra 0**；每对仅 3–4 个噪声汇总文件不同（`P/index.json`、`index.json`、`report.json`、`report.md`
  中按运行不同者；`V/index.json` 两跑相同）。
- 34/34 单元 status 一致：pass 17 / fail 12 / pending 5（全部 clean run 相同）。
- 旧 exe（596070A1）的 clean reps 与新 exe（6CFC29C7）的 reps 互比也 0 data 差异 → timing 修复只改
  `timings_ms` 值，不改产物。
- 排除：`k2a`（旧 exe）——`UnsafeCleanError`（harness `_clean` 在 CLI 调用前拒绝
  `…/sweep/k2a/review/P/black_shout`，0 事件；该单元 20 个文件缺失仅因未运行），不计入统计；
  见 §2.6 复测。

### 2.2 K 互比

除排除的 k2a 外：12 个 K run 两两（含跨 build）均 data=0；汇总噪声仅 index/report 顺序/耗时。
→ K=1..4 产物互等且与基线等价。

### 2.3 直接 CLI 矩阵（`direct_matrix.py` + `direct_compare.py`）

比较口径：`out/` 与 `review/` 全文件 sha256；sha 不同时对 JSON 去 timing/path 键（`duration_ms`、
`timings_ms`、`timings`、`peak_*`、`exe`、`out`、`review_root` 等）再比；stdout JSON 事件去同键后
逐事件比；非 JSON stdout 行与 stderr 逐字节；结果 `build/tmp/window_verify/direct/direct_compare.json`。

- 矩阵（base 54 run）：plan_b 18 run = `review_full` at purify/skeleton/staff/measure/write；
  `no_review` at skeleton/staff/measure/write；`full_dump` at skeleton/staff/measure/write；
  `full_dump_noreview` at write；`review_default` at staff/measure/write；`measure_restack_review_full`
  （`--restack`）。12 个 core 单元（parade_yorushika、go_go_maniac、night_dancer、ishizue_no_kakan、
  black_shout、parade、tempruyuan、viii_get_together、da_shi_sui_xiong_kou、hanabi、tenshi_ni_fureta_yo、
  cut_your_rings）× {measure review_full, measure no_review}；12 个 extras：full_dump/full_dump_noreview
  （viii staff/measure/write + write noreview；cut_your_rings staff/write + write noreview；go_go_maniac
  staff + staff noreview；night_dancer measure；ishizue measure；parade write noreview）。
- K=2：全部 54 run；K=1：plan_b 18 + core 14（6 单元 measure review_full/no_review + viii/night_dancer/
  go_go_maniac 的 measure_full_dump）= 32；K=4：plan_b 8（review_full 5 + restack + measure_no_review +
  staff_full_dump）。
- **94/94 对 OK**（k2 54 + k1 32 + k4 8）：共 39,487 个文件比较 exact、94 个 timing-only（每对恰 1 个 =
  `out/dump/purify/report.json` 的 `duration_ms`）、**diff=0、missing/extra=0**；stdout 事件（去
  timing/path 后逐事件）、非 JSON stdout、stderr 全部相等。结果 `direct/direct_compare.json`、
  `direct/direct_compare.txt`。
- 覆盖：`--until purify/skeleton/staff/measure/write`；`--no-review`（keep=false）；`--dump-level full`
  （整页 PNG + crop/staff/tab 子图 + 全部 dump）；`--review` 默认级别（`review_default`，不带
  `--review-level full`）；`--restack`；V 视频单元（da_shi_sui_xiong_kou/hanabi/tenshi_ni_fureta_yo）
  与 V_row cut_your_rings 单窗 batch；piano 多行（parade/tempruyuan）、clarinet 多小节休止（viii）、跨小节
  black_shout/night_dancer/ishizue、混合行 go_go_maniac。

### 2.4 plan_b 直接 CLI K 扫（`planb_sweep.py`）

`planb_sweep.py` 的 40 个目录（until × {review,no-review} × {base,K1,K2,K3,K4}）直接用
`planb_compare.py` 比较（base vs K1..4，共 32 对；`compare_run`：out/review 全文件 sha256、
JSON 去 timing/path、stdout 事件、非 JSON stdout、stderr）：
**32/32 对 OK，diff=0、missing=0、extra=0、events/stdout-text/stderr 全等**。每对唯一 timing-only
文件是 `dump/purify/report.json`（`duration_ms`）。逐对文件数（exact + timing）：

| until | review（exact+timing） | no-review（exact+timing） |
|---|---|---|
| skeleton | 744+1 | 249+1 |
| staff | 748+1 | 251+1 |
| measure | 757+1 | 256+1 |
| write | 761+1 | 259+1 |

即 `--until write --review full --dump-level eval` 的 plan_b 输出 762 文件里 761 个 sha 完全相同、
1 个仅 `duration_ms`；events（含 write.started/done、review.render 顺序）与 stderr 逐字节相同。
`--no-review`（keep=false）与 review full、`--until skeleton/staff/measure` 同样等价。
与 cli-pipeline 独立探针（`build/tmp/cli_probe/real/plan_b`）结论一致。

### 2.5 `--restack`（P 非流式净化 → `process_remaining_windows`）与 go_go_maniac（混合行）

- `--restack`：plan_b `--restack --until measure --dump --dump-level eval --review --review-level full`
  （`measure_restack_review_full`；base 与 K=2 在 54-run 矩阵、K=1 在 plan_b 18、K=4 在 plan_b 子集）：
  out/review 文件、events、stderr 全等（timing-only 仅 `dump/purify/report.json`）。峰值：base 3193.7 →
  K=2 3064.1 / K=1 3114.8 / K=4 3094.7 MiB；wall 27.97 → 27.94 / 28.39 / 28.04 s。restack 走整批
  purify（需全部页边界），全部页图在 purify 后仍常驻，窗口只减少裁片常驻 → 峰值仍 ~3 GB；这是已知
  非流式路径，未做 restack 全量 34 单元 A/B。
- go_go_maniac（246 legacy 单行 + 2 个 rows=1 多行）：`measure_review_full`/`measure_no_review`
  在 base、K=2、以及 K=1 的 measure 子集：out/review 逐文件相等（timing-only 仅 purify report）、
  stdout 事件与非 JSON stdout、stderr（含逐行失败/lossy 行）逐字节相同；峰值 base 1857.9 → K=2
  500.1 MiB（review full）、no-review 1184.8 → 372.4；wall 14.36 → 14.05 s（review full）、
  8.56 → 8.50 s（no-review）。未发现混合行 stderr 排序差异。

### 2.6 black_shout K=2 复测（k2a harness flake 后）

`PYTHONPATH=python .venv\Scripts\python.exe -m aiaomr_assess --case black_shout --until measure --jobs 1
--no-deterministic --exe <exe> --report build/tmp/window_verify/black_shout_recheck/<base|k2>/report.json
--review-root …/review`（base exe vs 新 exe 默认 K=2）：`compare.py trees` → **tree base=24 new=24
data=0 noise_diff=3 missing=0 extra=0 → PASS**（噪声 = index.json/report.json/report.md）；两次 exit=1
（该单元评估 verdict 为 fail，非工具错误）。确认 k2a 的 20 文件缺失仅因 harness `_clean` 在 CLI 启动前
拒绝路径（`Path.resolve()` 瞬时 `\\?\` 前缀），该单元未运行；非窗口/CLI 差异。

### 2.7 单元测试（新增窗口用例）

- `src/skeleton/tests/unit/window_session_test.cpp`（500 行，M）：合成 5 页（2/5/4/2/4 格 = 17 格、7 系统；
  K=1..4 切成 5/3/2/2 窗）+ 4 个真实 P 单元（night_dancer 4 页、ishizue_no_kakan 5 页、swan_lake_waltz 4 页、
  parade 1 页多行）：
  - `build_skeleton`（K=0 整批 / K=1..4 / 默认 K=2）与 `SkeletonSession`（K=1..4）`to_json` 逐字节相同
    （含 meta/measures/systems/warnings）；**K=1 vs K=0 在 night_dancer/ishizue/swan_lake/parade 上无差异**
    （T1 前缀稳定性证明）。
  - 每次 `append_window` 后（finish 前）`meta.key_changes/clef_changes/time_signatures/time_sig_events`
    == 整批 meta 在已追加小节上的前缀（不重复、不越界）；finish 前后 meta/measures 相等（二次 pass 不改数据）；
    finish 后 warnings 与整批一致。
  - 跨窗口证据：night_dancer printed 链 39→40/64/90 与 multi-rest（p30×8、p86×3）；ishizue 拍号页 0–3
    变化 + 页边界 warning `printed 44 != expected 43`（K=1 时只靠 `expected_printed` 跨窗携带）；
    swan_lake key 变化 m131(p2)/m220,m229(p3) 与 clef 变化 m220,m229(p3)（rows=1）；parade rows=2。
  - `take_window` 像素：每窗 `images[i].image`/legacy staff/tab 子图与页面裁区逐像素相等（3 采样点），
    `images.rows` 与 rows 同长、行图尺寸等于 row.box、staff/tab 兼容图等于目标/首 TAB 行图；二次 take 为空。
  - `window_pages` -1/5/99：build_skeleton 与 append_window 均 `E_SKELETON_FAILED`；0=整批单窗；
    `system_sort_printed` 只许一次整批 append、二次报错。
  - 真实 fixture 走 CLI 同口径净化（`purify_append` 逐页；native batch `purify(span)` 的 P 尺度归一化
    口径不同，不是 skeleton 差异）。
- `src/measure/tests/unit/test_window_api.cpp`（425 行，M）：
  - night_dancer（4 页）：整批单窗 vs K=1/K=2 页窗口 → `StaffReadResult`（symbols/rows/failures/
    row_failures/read_cells）、`MeasureResult`（measures/rests/audits/failures/read_attempted/audit_state）、
    `StaffRowsReadResult` 数据全等；multi-rest 在窗口首/尾（index 1×5、81×2）跳过读图、单位置保留、
    `read_cells=76`；legacy crop.rows 空 → `read_staff_cells.rows` 81（合成目标行）、`read_measure_rows.rows` 空。
  - tempruyuan（5 页 piano rows=2）：整批 vs K=1/K=2 全等；`images.rows` 与 rows 同下标且非空；
    `StaffReadResult.rows=160`、`read_measure_rows.rows=160`（多行 owned 行图）；清空 images.rows 后走
    `row.local_box` 现裁仍保持 160 行/全局 index/target 对齐（owned 行图是 purify 切行后的权威像素，
    与整格现裁不逐字节等价，未断言数据相等）。
  - inputs 长度不匹配（1 vs 2）三个入口均 `E_MEASURE_FAILED` + `inputs size`；空 inputs 合法。
- `src/cli/tests/api/window_streaming_test.cpp`（239 行，S）：3 页合成 P 探针；`--until write` + eval dump +
  review full：K=1/2/3/默认 事件序列一致且保持批序（14 事件，recognition.done×3），stderr 相等，
  review 树逐字节相等，out 树除 `dump/purify/report.json` 外逐字节相等；`--no-review --until staff`
  K=1 vs 默认 out 相等且无 review 目录；`--dump-level full --until measure` K=1 vs 默认 out/review 相等。
- 已有测试更新：skeleton 3 个窗口图像用例改用 `SkeletonSession`/`images[i]`（保持原断言语义）；
  measure 5 个测试文件适配 `ScoreMeta + MeasureCropWindow`；review 2 个测试文件适配
  `MeasureCropImages`；cli `config_cli_test` 增 `--window-pages` 校验、`measure_stage_test` 增 K=1 vs K=2
  端到端；assemble 5 个测试移除 dummy `crop.image`。
- 合计：8 套件 **448 cases / 107,477 assertions**（common 4/32、purify 53/1142、recognition 29/360、
  skeleton 79/88182、measure 129/14848、assemble 73/1251、writers 32/458、cli 49/1204），全部 exit 0。

## 3. 内存/性能

### 3.1 34 单元全量（jobs=4，--no-deterministic）

单 rep（`build/tmp/window_verify/sweep/<label>/summary.json`）：

| run | exe | wall_s | cpu_s | 进程树峰值 MiB | 单进程峰值 MiB |
|---|---|---|---|---|---|
| base1 | 5AE60A72 | 115.91 | 1187.12 | 7934.8 | 3737.5 |
| base2 | 5AE60A72 | 115.08 | 1222.39 | 7909.9 | 3736.6 |
| base3 | 5AE60A72 | 120.17 | 1244.11 | 7882.1 | 3737.7 |
| k1b | 6CFC29C7 | 117.38 | 1278.25 | 1884.0 | 666.9 |
| k2d | 6CFC29C7 | 116.24 | 1269.06 | 2396.3 | 696.9 |
| k2e | 6CFC29C7 | 116.16 | 1276.67 | 2386.1 | 697.4 |
| k3b | 6CFC29C7 | 115.09 | 1257.47 | 3084.3 | 923.9 |
| k4c | 6CFC29C7 | 115.42 | 1257.09 | 3771.4 | 1145.2 |
| k4d | 6CFC29C7 | 116.22 | 1267.75 | 3615.8 | 1144.3 |

均值/相对基线（基线 = base1/2/3 均值：wall 117.05 s、cpu 1217.87 s、tree 7908.9 MiB、child 3737.3 MiB）：

| K | wall_s | Δwall | cpu_s | Δcpu | tree MiB | Δtree | child MiB | Δchild |
|---|---|---|---|---|---|---|---|---|
| 1 | 117.38 | +0.3% | 1278.25 | +5.0% | 1884.0 | −76.2% | 666.9 | −82.2% |
| 2 | 116.20 | −0.7% | 1272.87 | +4.5% | 2391.2 | −69.8% | 697.2 | −81.3% |
| 3 | 115.09 | −1.7% | 1257.47 | +3.2% | 3084.3 | −61.0% | 923.9 | −75.3% |
| 4 | 115.82 | −1.1% | 1262.42 | +3.7% | 3693.6 | −53.3% | 1144.8 | −69.4% |

- 峰值随 K 近似线性（tree=1884/2391/3084/3694；child=667/697/924/1145），K=2 默认是折中：
  相对 K=4 child −39%、tree −35%；相对 K=1 tree +27%（4 并行单元各持 2 页）。
- wall 无回归（|Δ|≤1.7%）；K=1 旧 exe 一次 121.04s（+4.8%）属会话噪声，新 exe rep 117.38s（+0.3%）。
- CPU +3~5%：窗口切换的小幅代价，与 measure/skeleton 分桶 +4~7%/+3%、staff −4~5% 同向（见分桶）。
- 分桶（新 exe 均值 vs base；`timings_ms` 是逐单元累计的 CPU 口径，非同墙钟）：purify 36.7→36.1s（−1.6%）；
  decode 28.8→28.7s；skeleton 66.7→68.5s（+2.8%）；staff 42.0→40.0s（−4.8%）；measure 62.2→65.6s（+5.4%）；
  `total` 377.1→382.4s（+1.4%）；dump 152.4→67.8s（−55.5%，**归属变化**：逐窗 crop dump/review 不在旧
  dump 计时器内，非 I/O 收益）。
- 与旧 `perf_ab/base{1,2}`（另一时段：base 131.52/122.98s、child 3737.1/3731.9）一致：基线 child 峰值
  稳定在 3732–3738 MiB。

### 3.2 plan_b 直接 CLI K 扫（peak RSS / wall）

命令：`python build/tmp/window_verify/planb_sweep.py`（默认 `--untils skeleton,staff,measure,write
--modes review,no-review --ks 1,2,3,4`；40 次单 rep，直接调 exe：manifest images、`--class P
--provider deepseek --dump --json`、K 用 `--window-pages K`）；结果 `planb/results.json`、
`planb/analyze.txt`。峰值 = aiaomr.exe 进程树 RSS（直接 exe 无子进程，tree==proc，单位 MiB）；wall 为
含进程启动/退出总墙钟。K 口径：`review` = `--dump-level eval --review --review-level full`；
`no-review` = `--dump-level eval --no-review`（keep=false，页图/裁片随窗口释放）。

peak RSS（MiB；括号 = K=2 相对 base）：

| until | 口径 | base | K=1 | K=2 | K=3 | K=4 |
|---|---|---|---|---|---|---|
| skeleton | review | 2376.3 | 331.3 | 477.2（−79.9%） | 625.8 | 760.4 |
| staff | review | 2991.0 | 403.4 | **499.8（−83.3%）** | 669.3 | 787.8 |
| measure | review | 3002.5 | 544.3 | 674.6（−77.5%） | 829.0 | 846.9 |
| write | review | 3016.1 | 583.4 | **742.7（−75.4%）** | 788.7 | 859.8 |
| skeleton | no-review | 1194.7 | 345.4 | 357.7（−70.1%） | 410.6 | 451.4 |
| staff | no-review | 1908.7 | 358.9 | **442.3（−76.8%）** | 513.9 | 591.9 |
| measure | no-review | 1923.1 | 521.5 | 547.3（−71.5%） | 660.6 | 670.6 |
| write | no-review | 1934.4 | 446.1 | 625.8（−67.6%） | 717.5 | 667.5 |

wall（s；K=1..4 相对 base 均在 ±0.7 s 内，多数略降）：

| 口径 | base | K=1 | K=2 | K=3 | K=4 |
|---|---|---|---|---|---|
| skeleton review | 18.37 | 17.87 | 18.08 | 17.99 | 17.99 |
| staff review | 19.41 | 18.97 | 19.11 | 19.15 | 19.15 |
| measure review | 21.84 | 22.09 | 21.60 | 21.43 | 21.33 |
| write review | 21.59 | 21.73 | 21.56 | 21.49 | 21.35 |
| skeleton no-review | 9.88 | 9.19 | 9.49 | 9.60 | 9.68 |
| staff no-review | 10.95 | 10.45 | 10.64 | 10.69 | 10.71 |
| measure no-review | 12.90 | 12.73 | 12.66 | 12.73 | 12.60 |
| write no-review | 12.88 | 12.70 | 12.76 | 12.74 | 12.67 |

- 计划目标（plan_b `--until staff` keep=false 400–600 MiB）：K=2 实测 **442.3 MiB**（review 口径 499.8 MiB），
  达标；K=1 358.9 / K=3 513.9 / K=4 591.9（no-review）显示峰值随 K 近似线性。
- 与 cli-pipeline 独立采样交叉核对（`build/tmp/cli_probe/peak2/results.json`，其 tree 含 python
  ~+25MiB）：staff review base 3017.8 / K2 522.0；write review base 2992.0 / K2 696.0；staff no-review
  base 1931.7 / K2 477.0；K1/K4 亦同量级。两组采样 wall 一致（±0.7s 内），峰值差 ~±30 MiB（采样器口径/
  时点噪声）。

### 3.3 其它直接 CLI 观察

单 run 峰值（`probe_exe.py`，aiaomr.exe 进程树，MiB；base → K=2）：

- plan_b（review full + eval dump）：purify-only（`--until purify`，**不窗口化**）1265.8 → 1265.8（持平；
  见 §5）；skeleton 2376.8 → 477.4；staff 3010.5 → 501.9（−83.3%）；measure 2984.1 → 665.0（−77.7%）；
  write 2987.0 → 720.0（−75.9%）。`--until purify` 的 1.27 GB 是整批保留页图/掩码的既有水位；融合
  窗口路径从 skeleton 起释放窗口页图，故反而更低。
- plan_b no-review（eval dump，keep=false）：skeleton 1196.9 → 354.7；staff 1898.3 → 475.8；
  measure 1896.5 → 563.9；write 1908.9 → 488.2。
- plan_b `--dump-level full`（保留整页 PNG，review full）：skeleton 2375.4 → 1274.5；staff 2975.3 →
  1289.6；write 3018.3 → 1371.1（−54.6%）；full dump 须保留整页图 → 降幅小于 eval dump，但仍比基线低一半。
- plan_b `--restack`：3193.7 → 3064.1（见 §2.5）。
- 其它单元 measure review_full（base → K=2）：P/bass/parade_yorushika 1489.7 → 631.2；go_go_maniac
  1857.9 → 500.1；night_dancer 928.6 → 608.6；ishizue_no_kakan 1253.8 → 640.9；black_shout 1346.6 →
  648.0；P/piano/tempruyuan 1340.6 → 626.6；P/clarinet/viii_get_together 454.7 → 347.7；P/piano/parade
  47.9 → 48.5（噪声）。V 单元（**单窗 batch，不窗口化**）：da_shi_sui_xiong_kou 676.4 → 660.5；
  hanabi 223.7 → 220.3；tenshi_ni_fureta_yo 502.5 → 502.8；cut_your_rings 432.5 → 447.8（采样噪声，
  预期不变）。
- wall：plan_b review full write 21.64 → 21.65 s、staff 19.61 → 19.16 s、measure 21.67 → 21.46 s；
  no-review write 12.91 → 12.79 s；其余 core/extras 同样在 ±0.5 s 内（见 `direct/<label>/…/probe.json`）。

## 4. 测试/门禁

命令与结果（2026-12-27，exe 6CFC29C7 / 测试 exe 相应重建）：

- C++（顺序跑，`AIAOMR_STAFF_FIXTURE_DIR=build\tmp\staff_fixtures`、`TMP/TEMP=build\tmp\temp`、
  `PATH` 含 `build\ninja\src\cli`）：见 §2.7 合计 448/107,477，8/8 exit 0。单套耗时：skeleton 29.5s、
  measure 31.3s（含新增窗口用例），其余 <2s（cli 1.5s）。
- pytest：`$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`
  → **130 passed, 1 skipped**（exit 0）。
- health 7/7（全部 exit 0）：
  - `tools/check_layers.py`、`tools/check_layers.py --strict-submodules`
  - `tools/check_format.py`
  - `tools/check_config_defaults.py`（PASS；exemptions surfaces=7 fields=242）
  - `tools/check_spec_counts.py`（PASS；config 24 vs spec 24）
  - `tools/assessment/check_units.py --strict`（ready=19、dev-only=15）
  - `tools/check_px_thresholds.py --strict`（PASS；candidates=73 entries=73 legacy=58/58）
  - `tools/check_calibration_registry.py --strict-evidence`（PASS；WARN 377/493
    `selection_method=unrecorded` 为既有；registry 由 lead 重建，无阈值/证据语义变化）
  - `git diff --check` 干净。
- tier 登记（`tools/file_size_tiers.py`）：verify 仅新增 3 条 ——
  `src/skeleton/tests/unit/window_session_test.cpp`（M，500 行）、`src/measure/tests/unit/test_window_api.cpp`
  （M，425 行）、`src/cli/tests/api/window_streaming_test.cpp`（S，239 行）；其余 tier 调整由 lead/各任务完成。
- timing 归属修复（`pipeline_stages.cpp`，仅计时范围）后复跑：`cmake --build build/ninja --target all`
  （no work to do，exit 0）、`aiaomr_cli_tests.exe`（1204 assertions / 49 cases，exit 0）、
  `check_layers.py --strict-submodules`、`check_format.py`、`git diff --check` 全过；其余门禁/测试不受
  该 timing-only 改动影响（改动前已全过，见上）。

## 5. 偏差 / 风险 / 未验证

实现偏差（与计划/契约）：
- **V/S/auto 不窗口化**：CLI 只融合 `--class P`；V/S/auto 仍单窗整批（`allow_row_relayout=true` 保留旧
  V 行重排口径）；V 的 `system_sort_printed` 整批忽略 `--window-pages`。`auto→P` 不融合（先分类后走单窗）。
- **P `--restack`** 属非流式净化（需整页重排），整批 purify 后用 `process_remaining_windows` 按 K 补跑；
  见 §2.5 直接 CLI 验证（`--restack --until measure --review full`）结果。
- **review 失败缓冲**：逐窗 review 写/索引失败先缓冲，到 stage 边界按批序 flush；`minimal` review 首窗
  失败后停后续窗口；错误路径可能留下更早窗口已写的 review 文件（基线在失败前不写任何窗口）。
- **`--window-pages`** 为运行期 CLI/`RunOptions` 选项（1..4，默认 2，越界 exit 3），不进 config/spec；
  `SkeletonOptions.window_pages` 运行期选项（0=整批）。
- **写层单次提交**：GP7/MusicXML/assemble/审查 GP copy/index 在全部窗口结束后一次性执行；窗口内只
  skeleton/staff/measure/review/dump。
- **timing 归属**：修复后 `purify` 只含 `purify_append`；`dump` 桶不再含逐窗 crop dump/review（归属变化，
  非 I/O 收益）；`measure_rests_sum`/`measure_audit_sum` 是 measure 并行桶内逐格求和（可超过 measure
  桶，基线即如此）。比较性能以 wall/CPU/峰值与 `total` 为准。
- `read_staff_cells` 对 legacy crop.rows 空仍合成 rows（每格目标行）；owned 行图（piano purify T14 cut）
  是权威像素，与整格现裁不逐字节等价；`keep_crop_sub_images=false` 时非 owned 行回退 `row.local_box`。

未验证 / 已知风险：
- **auto→P 不融合**（auto 分类后仍单窗）；**V/S 未窗口化**（其峰值未改善，预计 V 大页仍高）。
- **`--until purify` / `--until recognition` 不窗口化**：plan_b review full 下 `--until purify` 峰值
  1265.8 MiB 与基线持平（页图/掩码整批保留到 purify dump/review 结束）；只有 skeleton 起的融合路径
  按窗释放。`--review-level minimal` 口径由 cli-pipeline 的 kletka 直接探针覆盖（byte-identical），
  我的直接矩阵用 review full / review default；minimal 首窗失败停窗与缓冲失败的故障注入未做。
- `--restack` P 仅做 1 个直接 CLI 对比（plan_b，见 §2.5），无 34 单元 restack 全量 A/B。
- 混合单行/多行单元（go_go_maniac）窗口内 `has_multiple_staff_rows` / 行失败 stderr 排序只有直接
  CLI 对比（§2.5），无专项单元测试覆盖“失败行 stderr 顺序与基线逐条一致”。
- 错误路径（窗口内 fatal、review minimal 后停窗、缓冲失败 flush）行为与基线有上述差异；未做故障注入
  专项测试（仅既有失败/事件契约测试与 cli 测试）。
- 未跑 C3/C4（本轮不改阈值/判定，按计划非目标）；未跑长时/多单元 soak（内存释放只由 34 单元
  peak 与窗口后 check 覆盖，未做泄漏曲线）；未测 `AIAOMR_THREADS=1` 专项与 V 大页窗口化。
- plan_b 之外的直接 CLI 仅抽 12 单元 + extras（见 §2.3 列出的运行矩阵）；其余 34 单元由 review 树
  全量 A/B 覆盖（`--until write` + review full + eval dump），但 `--no-review`/full dump 仅抽样。
- k2a harness `UnsafeCleanError` 为 assessment harness 既有 `_clean`/`Path.resolve()` 问题（非窗口代码），
  1/8 run 出现一次；本报告已排除并用新 exe 重跑 2 个 K=2 clean rep；建议另开 harness 修复（resolve
  结果归一化 `\\?\` 前缀）。

**后续（round 2，2026-12-27）**：本报告记录的「V/S/auto 不窗口化、auto→P 不融合、`--until purify` /
`--until recognition` / full dump / P `--restack` 未窗口化」等限制已由
`docs/reports/20261227_page_window_streaming_all.md`（round 2：V/S/auto、full dump、until purify、P restack
全路径窗口化）处理：V/S/auto→V 批量 purify 后按页窗口消费（V full review 增量行重排）、auto→P 切流式、
`--until purify`/`--until recognition`/`--dump-level full` 逐窗写、P `--restack` 流式 restack。
该报告的等价性/内存/测试证据与新的已知偏差（auto→P `out/dump/purify/report.json` `warnings` 数组顺序，
已接受不修）见其 §2–§5；本轮（round 1）行为/数字仍以本报告为准。

## 6. 复现命令与证据位置

（全部脚本/产物在 `build/tmp/window_verify/`，不入库。）

- 基线保留：`build/tmp/window_verify/base_exe/aiaomr.exe`（sha 5AE60A72…1B31E4）。
- 34 单元 sweep：`python build/tmp/window_verify/run_sweep.py [--only base1,k2a,...]`；
  比较：`python build/tmp/window_verify/analyze_sweep.py --exclude k2a --perf-labels
  base1,base2,base3,k1b,k2d,k2e,k3b,k4c,k4d`；结果 `sweep/analysis_final.txt`、`sweep/analysis.json`；
  逐文件：`python build/tmp/window_verify/compare.py trees <base>/review <k>/review`。
- plan_b 直接 CLI：`python build/tmp/window_verify/planb_sweep.py`（results.json）；
  `python build/tmp/window_verify/analyze_planb.py`。
- 直接 CLI 矩阵：`python build/tmp/window_verify/direct_matrix.py run --exe <base_exe> --label base
  --out-root build/tmp/window_verify/direct`；K=2：`--exe build/ninja/src/cli/aiaomr.exe --label k2
  --window-pages 2`；K=1/K=4 用 `--cases`/`--only` 子集；比较：`python
  build/tmp/window_verify/direct_compare.py --base base --labels k2,k1,k4`。
- 单单元探针：`python build/tmp/window_verify/probe_exe.py --exe <exe> --out <dir> --unit
  assessment/P/guitar/plan_b --until staff|measure|write|skeleton [--no-review] [--dump-level full]
  [--window-pages K]`（peak tree + single-proc MiB、wall、cmd、sha）。
- 构建辅助：`build/tmp/window_verify/build_target.bat <target> [jobs]`（vcvars + cmake --build
  build/ninja，需在 `build/tmp/build_lock` 互斥下使用；本轮所有 `all`/测试构建均经此）。
- 测试/门禁命令见 §4；exe sha 复核 `Get-FileHash build/ninja/src/cli/aiaomr.exe`。

## 7. 交付/提交

- 交付方式：**单个原子提交** `perf(pipeline): page-window streaming for skeleton→measure`，包含
  生产代码（skeleton/measure/review/purify/cli 的窗口化 API 与编排）+ 测试（3 个新窗口测试文件、
  适配后的既有测试、assemble 测试的 dummy `crop.image` 清理）+ spec/架构文档（skeleton/measure/
  module_contracts/coding_style/calibration_registry 引用）+ `tools/calibration_registry.json` +
  `tools/file_size_tiers.py` + 本报告。任务表 T8 曾建议拆 ①skeleton ②measure ③cli ④docs/test 四个提交，
  但四者共享同一套新 API 契约（`MeasureCrop` 去图像 / `MeasureCropImages` / `MeasureCropWindow` /
  `SkeletonSession` / `measure` 窗口重载），任何中间拆分都会编译不过；因此合并为一个提交，保证每个
  提交态可构建、可测试。由 lead 执行提交；本报告随该提交入库。
- 未改阈值/校准/px/truth/config spec；`tools/calibration_registry.json` 仅 lead 重建（行号引用变化）。
- 未入库：`build/tmp/window_verify/**`、`build/tmp/sweep/**`、`build/tmp/cli_probe/**`。
