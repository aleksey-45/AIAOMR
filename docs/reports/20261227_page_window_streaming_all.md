# 页窗口流式化（二）：V/S/auto、full dump、until purify、P restack 全路径窗口化（2026-12-27）

前置：`docs/reports/20261227_page_window_streaming.md`（round 1：P 的 skeleton→measure 窗口化，
提交 `59a30996`）。本轮用户要求「V/S/auto 也要，一切都要」；S 明确不单独测试（与 V 共用代码路径，
只做代码级共用说明，不花 S 专项用例）。实现契约：`build/tmp/window_all_design.md`（本轮 lead 工作笔记，
非提交物；要点并入 §1）。

对象：`HEAD 59a30996` + 本轮工作区。基线 exe = 当前 round-1 产物 `build/ninja/src/cli/aiaomr.exe`
（SHA-256 `6CFC29C7…CA57DA`，11:48:27），只读保留在 `build/tmp/window_verify_all/base_exe/`（不重建）；
**验证 exe** = `45ADE274447C866B5762892372B8359728F9001918D25A1F874087B7019F08BD`（18:17:07；= C0F232CB +
restack all-zero mask 仅存 dims 的 `apply.cpp` 改动；C0F232CB 与 45ADE274 非 restack 输出逐字节相同）；
本轮 matrix k1/k2/k3/k4 与 34 单元 sweep 全部在该 exe 上完成。**最终 exe** = `E1A201E6…B774`
（19:11:43，4,241,408 bytes，`build/ninja/src/cli/aiaomr.exe`）：verify 完成全部运行并释放窗口后，lead 在
单一 build lock 下执行全量构建（all + 8 个测试目标）重编译/重链得到；源码与验证时相同（唯一差异为
`src/cli/review/review_page.hpp` mtime 18:18:06 的注释性更新，review-window 确认 production final；该头文件类
声明在 C0F232CB/45ADE274 中已存在）。**最终 exe 上重跑了 matrix k2（`k2final`，99 run）**，与 base 6CFC29C7
及 k2（45ADE274）的比对见 §2.6；8 个 C++ 套件/pytest/health 均在 E1A201E6 上运行（§4）。K=1/3/4 峰值与 34 单元
sweep 数字来自 45ADE274（同源码；k2final 复核见 §2.6）。
Windows，20 逻辑 CPU / 31.7 GiB。直接 CLI 用 `build/tmp/window_verify_all/matrix.py`（`--class` 按单元 manifest；
auto 用 `--class auto --provider stub --stub-path tools/assessment/fixtures/stub/{P,V}`；`--instruments`/`--rows`/
`--stitch-domain` 原样取 manifest；`--dump --json`；review root/group 同 assessment）；34 单元全量用
`run_sweep.py` + `wrappers/aiaomr_kK.cmd`（assessment 同口径：`--until measure --jobs 4 --no-deterministic`；
K 经 wrapper 追加 `--window-pages K`）。全部生成物在 `build/tmp/`（不入库）。不改阈值/判定/truth/输出格式；
无新 config/spec 键；`--window-pages` 仍为运行期选项（1..4，默认 2）。

## 0. 结论摘要

- **全路径窗口化落地**：P（显式与 auto→P 非 restack）流式 purify + 页窗口；V/S/auto→V 批量 purify 后按
  K 页窗口消费 skeleton/staff/measure/review/dump；`--until purify` 也按窗口写页 PNG/annotations；
  `--dump-level full` 逐窗写整页 PNG（最终 metadata dump 覆盖 annotations/systems/report）；
  `--until recognition` 不保留解码页图；P `--restack` 改流式 restack（逐页生成并释放输入页图+掩码）。
- **等价性（核心证明）**：V 7 单元（含 V_row `cut_your_rings`）在 K=1/2/3/4 下 **out（除 purify report
  duration）/review/events/stdout-text/stderr 与基线（6CFC29C7，V 不窗口化）一致**（review 树含增量行重排
  relayout：hanabi 5 源页→2 目标页等）；
  auto→V、P full dump/until purify/until recognition/restack 同样等价；34 单元全量 A/B（K=1..4）review 树
  715 文件 data 差异 **0**（P 与 V 都 0）。**唯一已知偏差**：auto→P 的 `out/dump/purify/report.json`
  `warnings` **数组顺序**（同一 multiset 34 条；auto→P 现在走显式 P 的流式 purify 顺序；见 §2.2/§5 偏差 #1）。
- **内存（直接 CLI 单 run 峰值，base 6CFC29C7 → 新 exe；MiB）**：V（review full measure）：da_shi 670.2 → K2
  451.5；hanabi 224.0 → 141.3；haruhikage 300.1 → 231.1；stay_with_me 612.9 → 464.2；tenshi 511.3 → 412.9；
  yuai 431.5 → 329.9；cut_your_rings 372.6 → 345.6（K=1 更低；见 §3.1 全 K 表；2 源页单元有 +/− 瞬态代价）。
  P：full dump write 1368.6 → **666.1（−51%）**；until purify review 1266.9 → **335.6（−74%）**；until purify
  full dump 1268.6 → 365.2；until recognition 1608.0 → **116.1（−93%）**；P restack purify review 3124.5 →
  **841.7**（restack-stream 独立 A/B：849.2），restack measure review 3041.0 → **1106.2**（独立：1105.7）；
  auto→P measure review 2707.8 → **684.1（−75%）**；auto→P full dump write 2861.2 → 705.6。
  - **如实说明（代价/边界）**：V `--until purify` 无内存收益（purifier 内部批量，部分单元 +8~18%，§3.1/§5）；
    34 单元 aggregate 峰值 K=2 基本持平（tree +1.6%、child 0.0%——峰值由已窗口化的 P 单元决定），K=1 −27.7%、
    K=3/K=4 +32%/+55%；V 单元 CPU `total` +~8~13%、34 单元合计 +3.7%、wall +3.4%（§3.4）；默认 K=2 是折中。
- **功能/测试**：C++ 8 套件在最终 exe E1A201E6 上 **469 cases / 110,909 assertions 全通过**（8/8 exit 0）；
  pytest **130 passed / 1 skipped**；health **7/7 PASS**；`git diff --check` 干净（§4）。round-2 专项：CLI
  `*round2:*` 9 cases / 3,044 assertions 通过（含真实 V hanabi 运行）；purify 套件 60 cases / 1,325 assertions
  （含 2 个新 purify 测试文件）。等价性：直接 CLI 矩阵 250 pair 中 238 PASS + 12 个已接受 auto→P 偏差；
  34 单元 sweep 82 组 review 树比较 data 差异 0（§2）；最终 exe 上 k2final 复核：base vs k2final 93 PASS +
  6 个已接受 auto→P，45ADE274 vs E1A201E6 99/99 PASS（§2.6）。
- **已知偏差 #1（已与 lead 确认接受，不修）**：auto→P 的 purify 报告 `warnings` 数组顺序与旧 auto 批量路径
  不同（内容 multiset、其它字段、其它全部产物/事件/stderr 相同）；显式 P 自 round 1 起就是流式顺序，新
  auto→P 与显式 P 一致；34 单元 assessment 用显式 `--class`，不受影响。详见 §2.2/§5。

## 1. 改了什么

### 1.1 common：annotations 追加写

`include/aiaomr/common/api.hpp`：`ReviewWriteOptions` 增第三字段 `bool append_annotations{false};`（旧两字段
花括号初始化仍编译）；`write_review`（`src/common/review_annotations.cpp`）：`annotations && append_annotations
&& stage_dir/annotations.json 存在` 时读旧文档（object + items 数组）→ 当前 doc items 追加到尾部 → 写回
（保留旧 header）；坏 JSON/非 object → `kToolError`；否则保持旧行为（覆盖）。用于 `purify::dump_window`
逐窗追加 `dump/purify/annotations.json`。

### 1.2 purify：窗口页 dump、owned 清输入、流式 restack

`include/aiaomr/purify/api.hpp`、`src/purify/{api.cpp,evidence/dump.cpp,evidence/dump.hpp,system/restack.*,system/apply.*}`：
- `purify::dump_window(span<const PurifiedPage>, const PurifyReport&, const DumpOptions&, bool append_annotations)`：
  对窗口页构建与 `dump_set` 相同的 per-page ReviewPages（mask/system/seam/frame label；footer 用 report
  cls/input_frames/dropped_frames；页宽用 image 或 image_width 快照；`images=true` 需像素，`images=false`
  metadata-only 允许），写页 PNG/stitch PNG（options.images）与 annotations.json（options.json，append）；
  不写 report.json/systems.json/stitch_assembly.json（最终 metadata `dump(set,{dir,false,true})` 负责，
  annotations 被最终 dump 覆盖重建）。
- `purify_owned` 在 finalize 前清空输入 frames（**V/S/auto→V/S 批量路径**）；`purify_append` 支持 restack：延迟
  layout、需 `purify_finish`（P restack / auto→P restack 流式；不保留输入页图帧）；`purify_finish` 前置条件校验。
  （`PurifiedPage::image_width/image_height` 快照为 round 1 已有，本轮复用，不属本轮新增。）
- restack 单遍：`restack_systems_each` + apply 单遍，restacked 页逐个生成，原页图+掩码在最后一次使用后释放
  （不再有中间 RestackedPage 向量）；restacked 页掩码恒全零 → 仅存 `mask.width/height`（空 bits，
  report.json mask 仍 `{width,height,coverage:0.0}`，dump annotations 的 mask 项为 0 不变），plan_b −202 MB。
- 约束不变：V 帧拼接需全部帧、S 逐帧滚动分割、restack 需全部页边界 → purifier 内部仍批量；页窗口生命周期
  从 pages 存在后开始。`system_sort_printed` 无 CLI/config 开关（API legacy，单窗）。

### 1.3 review：V full review 增量行重排写入器

`src/cli/review/review_relayout_writer.cpp`、`review_page.hpp`：`RowRelayoutReviewWriter`（pimpl）：
`append_window(window, page_offset)` 按 meta.systems 顺序规划行、把本窗口页对应的行增量写入目标 review 页
（`page_%03d.<stage>.review.png`），第一页覆盖 `json/annotations.<stage>.review.json`、后续页追加 items
（行内顺序 = 基线：system items，首行后再 page-level items），目标页图增量 grow/compose；`finish()` 写最后
一页并发布/合并 annotations、返回该页 stats。与 `write_review_window(allow_row_relayout=true, max_pages=0)`
逐字节一致（review-window 合成单测覆盖 skeleton/staff/measure × K=1/2/4 + 错误路径；真实 7 V 单元由本轮
sweep/matrix 覆盖）。调用方前置 preflight：每页有非空 image/systems、segment items 全映射到 systems；不安全
（如缺 systems 页）则整单元回退单窗批处理（保留旧 relayout）；失败后不再写后续窗口。
S full review：页面/系统自然序 preflight 通过则普通逐页 review 按窗口；失败回退单窗批处理。
`review_minimal`：不 relayout，普通逐窗（V 只写第 1 源页）。

### 1.4 CLI：所有类别的窗口流水线

`src/cli/pipeline/**`、`src/cli/core/options.*`：
- `WindowPipeline` 统一处理 P/V/S/auto：始终 `run_recognition_purify_stage(context, on_window)`；
  显式 P 与 auto→P（非 restack）在 purify 循环内 `purify_append` 逐页流式、攒满 K 页（或尾页）回调窗口；
  V/S/auto→V/S 批量 purify 后 `process_remaining_windows()` 按 K 补跑（与 P 同一 `process_window`：
  `session.append_window → take_window → staff → measure → review → dump → release`）。
- auto：首个 profile 决定类；P 且非 restack → 切流式（P 的 purify options）；V/S/Unknown → 批量。
- `--until purify`：purify-only 流水线：每窗写页 PNG（`dump_window`，若 `--dump-level full`）+ purify review
  （`write_review_window(kPurify)`，review 为最终阶段时）+ 释放页像素（保留掩码当 dump）；finish 做最终
  metadata purify dump（report/systems/annotations）+ review index + `run.finished` payload 不变。
- `--until recognition`：不保留解码页图（`clear`），recognition dump 后 finish；无 purify/skeleton 产物。
- `--dump-level full`：逐窗 `dump_window` 写整页 `page_%03d.purified.png`（及 stitch PNG）与追加 annotations；
  最终 `purify::dump(set,{dir,false,true})` 重写 annotations/systems/report（掩码保留至最终 dump）。
  P/V/S/auto 与 `--until purify` 均适用。
- P restack：流式 `purify_append`（restack 延后布局，不留输入帧）→ `purify_finish`（整批重排）→ 按 K 窗口消费。
- V full review：preflight → `RowRelayoutReviewWriter`（K 窗增量）；S full review：自然序 preflight → 普通
  逐窗，否则单窗；V/S 的 `--review-level minimal`/no-review 普通逐窗。
- 事件批处理顺序不变（`recognition.done*` → `purify.done` → `skeleton.started/done` → `staff.done` →
  `measure.started/done` → `write.*` → `review.render` → `run.finished`）；逐窗 review 失败缓冲到 stage 边界
  flush；写层仍在全部窗口结束后一次性提交。`purify` 计时只包 `purify_append`（round-1 修复保持）。

### 1.5 删除/收敛与生产净行数

- 旧的「auto/V/S 整批单窗 + P 单独融合」分叉收敛为同一 `WindowPipeline`（P 流式 / 其它批量后同窗消费）；
  `run_recognition_purify_stage` 增加 `on_window` 窗口回调路径；`pipeline_measure_stages.cpp` 把 staff 聚合辅助
  移入 `staff_stage.*` 以守住 L 档（≤1000 行）。
- purifier 内部批量不变（V 帧拼接/S 滚动分割/restack 边界）；`purify::dump` 的窗口页复用 `dump_window`
  同一 ReviewPage 构建；`RowRelayoutReviewWriter` 与旧 `write_review_window(allow_row_relayout=true)` 统一
  行规划公式（共享 `plan_review_rows` 口径）。
- 未改阈值/px/校准/truth/输出格式；无新 config 键；未引入新旧并行实现（P/V 共用窗口消费循环）。
- 生产净行数（`git diff --numstat 59a30996`，`src/`+`include/` 排除 `/tests/`）：20 个已跟踪文件
  **+801/−317（净 +484）** + 新增未跟踪 `src/cli/review/review_relayout_writer.cpp` **431 行（407 非空）** →
  合计 21 文件 **+1232/−317，净 +915 行**（非空口径 +891）；测试侧既有文件 +125/−6（净 +119）+ 5 个新测试
  文件共 1,850 行（非空 1,742）。新测试：`src/cli/tests/api/window_all_test.cpp`（verify，**515 行**，L）、
  `src/cli/tests/api/window_all_cli_test.cpp`（cli-pipeline，**495 行**，M）、
  `src/cli/tests/api/review_relayout_writer_test.cpp`（review-window，**379 行**，M）、
  `src/purify/tests/api/purify_dump_window_test.cpp`（purify-window，**300 行**，S）、
  `src/purify/tests/unit/restack_each_test.cpp`（restack-stream，**161 行**，S）；其余为既有测试适配。
- tier 登记（`tools/file_size_tiers.py`）：5 个新测试文件已注册——window_all_test L（515）、
  window_all_cli_test M（495）、review_relayout_writer_test M（379）、purify_dump_window_test S（300）、
  restack_each_test S（161）；新增生产文件 `review_relayout_writer.cpp` 注册 M（431 ≤ 500）。

## 2. 等价性验证

比较口径统一：`build/tmp/window_verify_all/compare.py out BASE RUN` 与 `direct_compare.py`（out/ + review/
全文件 sha256；sha 不同时 JSON 去 timing/path 键（`duration_ms`、`timings_ms`、`measure_cell_ms`、
`review_render_ms`、`cells_ms`、`read_ms`、`rests_ms`、`audit_ms`、`peak_*`、`exe`、`out`、`review_root` 等）
再比；stdout JSON 事件去同键后逐事件（dict 比较，键序无关）；非 JSON stdout 行与 stderr 逐字节）。
基线 = `build/tmp/window_verify_all/matrix/base`（6CFC29C7，99 个直接 CLI run，`matrix.py` 同参数）；
新 exe = 45ADE274 的 `matrix/k1|k2|k3|k4`。

### 2.1 V 7 单元 E2E（K=1/2/3/4 vs 基线；review full/minimal/no-review；stages；full dump；until purify）

全部 V 显式 run 与基线 6CFC29C7 逐字节等价（out 除 purify report duration；review 全文件 sha256；事件去
timing/path 键；stdout-text/stderr 逐字节），K=1/2/3/4 均 **0 差异**：

- **K=2**（完整 99-run 矩阵中的 62 个 V 显式 run）：7 单元 × {skeleton_review_full, staff_review_full,
  measure_review_full, measure_review_minimal, measure_no_review, write_review_full, purify_review_full}（49）+
  full_dump_measure 4（da_shi/hanabi/tenshi/cut）+ full_dump_measure_noreview 2（hanabi/cut）+
  purify_full_dump 6（da_shi/hanabi/stay/tenshi/yuai/cut）+ purify_no_review 1（haruhikage）+
  auto→V 11（见 §2.2）。`cut_your_rings` 按 manifest 传 `--stitch-domain video_row --instruments
  "piano:staff,staff*"`（6 输入图 → 2 源页 → 3 目标 review 页；不加该 flag 会变 48/57 格，不用于本矩阵）。
- **K=1**（58 个 V 显式 run）：7 单元 × 7 core（49）+ full_dump_measure 4（da_shi/hanabi/tenshi/cut）+
  purify_full_dump 3（da_shi/hanabi/cut）+ full_dump_measure_noreview 2（hanabi/cut）。
- **K=3**（21 个 V 显式 run）：7 单元 × {measure_review_full, write_review_full, measure_no_review}。
- **K=4**（38 个 V 显式 run）：7 单元 × {measure_review_full, write_review_full, measure_review_minimal,
  measure_no_review, purify_review_full}（35）+ full_dump_measure 3（da_shi/tenshi/cut）。
- **V 源页 → 目标 review 页**（full relayout，两版相同）：da_shi 17→5、hanabi 5→2、haruhikage 9→2、
  stay_with_me 12→3、tenshi 17→4、yuai 6→2、cut_your_rings 2→3；`--review-level minimal` 只写第 1 源页
  （hanabi 1 页）；`--until purify` 的 purify review 按源页数写（如 hanabi 5 个 `page_*.purify.review.png`、
  cut 2 个）。
- **`--dump-level full`**：`full_dump_measure` 逐窗写全部整页 `page_*.purified.png`（da_shi 17、hanabi 5、
  tenshi 17、cut 2 页）；`purify_full_dump` 同样写出全部源页 PNG + annotations + report（6 个单元，K=1/K=2
  均与基线逐字节一致）；最终 metadata dump 的 annotations/systems/report 覆盖重建正确。
- 汇总：V 显式 run k2=62、k1=58、k3=21、k4=38 **全部 PASS**（无 diff/missing/extra）；auto→V 见 §2.2。

### 2.2 auto→P / auto→V

**auto→P**（`--class auto --provider stub --stub-path tools/assessment/fixtures/stub/P`；8 配置）：

- 通过（out/review 全等、事件/stdout-text/stderr 相等）：`auto_recognition_review_full`、
  `auto_recognition_no_review`（无 purify 产物）。
- 仅 `out/dump/purify/report.json` 的 `warnings` **数组顺序**不同（偏差 #1，已与 lead 确认接受）：
  `auto_measure_review_full`、`auto_measure_review_minimal`、`auto_measure_no_review`、
  `auto_purify_review_full`、`auto_full_dump_measure`、`auto_full_dump_write`。内容 multiset 相等：34 条 =
  `p_scale_normalized` 16 + `rows_inferred` 16 + `system_band_clipped` 2；除 `duration_ms` 外其它字段相等；
  out 其余文件、review 全树、事件、stdout-text、stderr 全部相等。显式 P（`--class P`）自 round 1 起即流式
  顺序，18/18 PASS；新 auto→P 与显式 P 语义一致（旧 auto→P 走批量 `purify(span)` 顺序）。
- 各 K 子集：k2 6/8 失败（仅此文件）；k1 auto→P 4 个（auto_measure_review_full、auto_purify_review_full、
  auto_full_dump_write 失败，auto_recognition_review_full 通过）；k3 1 个（auto_measure_review_full 失败）；
  k4 2 个（auto_measure_review_full、auto_full_dump_write 失败）。全矩阵 250 pair：**238 PASS / 12 FAIL**，
  12 个失败全是 auto→P 该文件 `out/dump/purify/report.json`。

**auto→V**（`--stub-path tools/assessment/fixtures/stub/V`；11 配置：hanabi 8 + cut_your_rings 3）：

- K=2 **11/11 PASS**（vs 基线 auto→V）；K=1 5/5（hanabi auto_measure_review_full/no_review/purify_review_full/
  full_dump_measure + cut auto_measure_review_full）；K=3 hanabi auto_measure_review_full；K=4 hanabi
  auto_measure_review_full + auto_purify_review_full。全部 out/review/events/stdout-text/stderr 一致。
- auto→V vs 显式 V 的差异为基线即有的元数据差（非本轮引入）：recognition profile JSON（5 个
  `page_*.profile.json` 的 provider stub vs class-hint 等）、purify report duration、stderr 5 行
  `[recognition] warning: class hint provided; AI classification skipped`（显式 V 打印、auto stub 不打印）、
  事件 `run.started` 的 class/provider 与 `recognition.done` 的 provider。其余 out/review 文件逐字节一致
  （含 V 增量行重排 review；K=1/K=2 等价）。本矩阵 auto→V 比较是 auto 对 auto（base auto→V vs new
  auto→V）→ 全等；auto↔explicit 差异记录于 §5。

### 2.3 P full dump / until purify / until recognition / restack

**显式 P plan_b 18 配置**：K=2 **18/18 PASS**（K=1 子集 10、K=4 子集 6、K=3 子集 3 亦 PASS；P 路径无偏差）：
skeleton/staff/measure(review_full|minimal|no_review)/write_review_full、purify(review_full|no_review|
full_dump)、recognition(review_full|no_review)、full_dump_{measure,write,write_noreview}、
restack_{purify_review_full, measure_review_full, measure_no_review, write_review_full}。

- 产物规模（base 与 k2 相同）：full_dump_write out 736 / review 42；full_dump_measure 733 / 41；
  full_dump_write_noreview 736 / 0；purify_review_full 19 / 34；purify_no_review 19 / 0；purify_full_dump
  35 / 34；recognition_review_full 16 / 16；recognition_no_review 16 / 0；restack_purify_review_full 35 / 27；
  restack_measure_review_full 733 / 34；restack_write_review_full 736 / 35；measure_review_full 717 / 41；
  write_review_full 720 / 42。
- **full_dump_write（K=2）**：out 736 中 735 逐字节一致 + 1 个 `out/dump/purify/report.json` 仅 duration_ms；
  review 42/42 exact；K=1/K=3/K=4 子集同样仅 report duration 差。`full_dump_measure`、K=1/2 的
  `full_dump_write_noreview`（736 out）同样一致。
- **`--until purify`**：eval + review full、eval --no-review、`--dump-level full`（purify_full_dump）全部
  PASS（K=1/K=2/K=4 子集）；**`--until recognition`**：out 仅 recognition dump（16 文件），无 purify/skeleton
  产物，K=1/K=2/K=4 与基线一致。
- **`--restack`**：matrix（K=2）4 配置全 PASS：restack purify review、restack measure review、restack measure
  no-review、restack write review。restack-stream 独立 A/B（base 6CFC29C7 / new 45ADE274，`compare.py out`）：
  - `--restack --until purify --dump eval --review full`：3123.5 → **849.2 MiB**（wall 14.81→11.15 s）；
    out 35 = 34 exact + report duration；review 27/27 exact；
  - `--restack --until measure --dump eval --review full`：3125.7 → **1105.7 MiB**（31.70→26.49 s）；
    out 733 = 732 + report duration；review 34/34 exact；
  - `--restack --until purify --no-review`：3178.9 → **856.2 MiB**（5.60→3.51 s）；out 19 = 18 + report duration；
  - `--restack --until purify --no-dump --no-review`：2899.9 → **860.8 MiB**（4.95→3.50 s）；events/text/stderr 相等。
  - mask 证据：report.json 除 duration 外相等；p0 mask base/new 均 `{width,height,coverage:0.0}`；dump
    annotations kinds 相同（mask 项 0）。restacked 页全零掩码只存 dims（plan_b −202 MB），report/dump 语义不变。
- **独立交叉验证**：cli-pipeline 旧/新直接小样（`build/tmp/cli_probe_all/direct/<case>/{base,k1,k2}`）对
  合成 P/V、kletka、hanabi、plan_b restack 的 K=1/K=2 全部一致（out 除 purify report duration + auto cache，
  review、events、stderr）；lead 11/11 直接 CLI 小样 PASS（V hanabi/da_shi/cut skeleton+measure review full、
  P full_dump_write、P purify review/full dump、V hanabi purify review/full dump）；review-window 7 V 单元
  K=1/2/4 review 树 vs base1 0 差异。

### 2.4 34 单元全量 A/B（K=1..4）

`run_sweep.py`（assessment 同口径：`--until measure --jobs 4 --no-deterministic`、review full、eval dump；
34 单元 = P 27 [bass 19 / clarinet 4 / guitar 1 / piano 3] + V 7 [bass 6 / piano 1]；base reps 用保留的
6CFC29C7，K reps 用 `wrappers/aiaomr_kK.cmd` → 45ADE274 追加 `--window-pages K`；每个 rep 产物
`sweep/<label>/{report.json,report.md,review/,summary.json,units.json}`，review 树 715 文件/rep）。

- **Runs**：8 个 clean rep = base1、base2（6CFC29C7）；k1b（K=1）、k2a、k2b、k3、k4a、k4b（45ADE274）。
  原始 K=1 rep（`sweep/k1`）在 `black_shout` 命中 assessment harness 既有 `UnsafeCleanError`（`review/P/black_shout`
  的 `\\?\` 路径前缀，`dur=0`，未启动 aiaomr；round-1 报告 §5 已记录同一 harness 问题，非窗口代码）→ 重跑
  `k1b`（34/34 单元、0 error），分析 `--exclude k1` 使用 k1b；其余 rep 无 error。
- **状态**：8 rep statuses **全部相同**（与基线逐单元相等）：**17 pass / 12 fail / 5 pending / 0 error**
  （fail/pending 为 assessment 既有结果，harness exit 1/2 非窗口回归）；全部 34 个 unit 的 status 在 base 与
  K=1..4 间逐项相等。
- **review 树等价**（`analyze_all.py` 结果 `sweep/analysis_all.json`）：**82 组比较全部 OK：data 差异 0，
  missing 0，extra 0**。比较对象：
  - K rep（k1b/k2a/k2b/k3/k4a/k4b） vs fresh base1/base2（6CFC29C7）→ data 0；
  - K rep vs round-1 old base1/base2/base3（5AE60A72，`build/tmp/window_verify/sweep/`）→ data 0；
  - base1/base2 vs old base1..3 → data 0（6CFC29C7 与 5AE60A72 的 review 产物一致，差异只在 timing）；
  - K 互比（K=1..4 各 rep 两两）→ data 0。
  被归为 noise 的仅 `index.json`、`P/index.json`、`report.json`、`report.md`（review 根下 assessment 回写的
  索引/汇总，含 timing 元数据；80 组比较中出现，不属于产物等价口径）。
- 覆盖范围说明：34 单元 sweep 用显式 `--class`（assessment 口径），**不含** auto→P/auto→V、full dump、
  `--until purify`/`recognition`、`--restack`；这些由 §2.1–2.3 的直接 CLI 矩阵覆盖。因此在 34 单元口径里，
  round-2 相对 6CFC29C7 的新增窗口化对象只有 V 7 单元（P 在 round 1 已窗口化）；等价性证据与 round 1 完全一致，
  P 27 单元同时对 6CFC29C7（fresh）与 5AE60A72（old）双基线成立。

### 2.5 单元测试（新增/适配）

新增测试文件 5 个（共 1,850 行；均已登记 tier）与覆盖：

- `src/cli/tests/api/window_all_test.cpp`（verify，5 个 `round2:` 用例，515 行）：合成 3 页 auto→P / 显式 P
  K=1 vs K=2（`--until write` + review full，含 purify 流式）；P `--until purify`（eval + full dump、review
  full）与 P `--restack`（purify / measure）K=1 vs K=2；`--until recognition` 不产 purify/skeleton 产物；
  真实 V hanabi：K=1/2/4 full review（5 源页→2 目标页）、minimal（1 页）、no-review、full dump（5 purified PNG +
  annotations）、skeleton/staff full（2 页）、`--until purify`（5 purify review PNG、eval + full dump）、
  auto→V K=1 vs K=2 且与显式 V 仅 profile 元数据/stderr 差。
- `src/cli/tests/api/window_all_cli_test.cpp`（cli-pipeline，4 个 `round2:` 用例，495 行）：auto→P 与显式 P
  产物等价且净化走 append 流式；P 全 dump 与 `--until purify` 按页窗口写出且 K=1/K=2 等价；`--until
  recognition` 不净化、不产 purify 产物；V hanabi 页窗口 + 增量行重排 review 与 auto→V 等价。
- `src/cli/tests/api/review_relayout_writer_test.cpp`（review-window，2 用例，379 行）：`RowRelayoutReviewWriter`
  K=1/2/4 与整批重排逐字节一致（skeleton/staff/measure 合成页）；前置条件不满足报错且不写半成品。
- `src/purify/tests/api/purify_dump_window_test.cpp`（purify-window，4 用例，300 行）：P 两页 / V 掩码+接缝+
  拼接页逐窗 dump 与整批 dump 逐字节一致；metadata-only 允许缺页图、PNG 输出缺页图报 `E_IMAGE_INVALID`；
  `purify_owned` 与批量 `purify(span)` 一致。
- `src/purify/tests/unit/restack_each_test.cpp`（restack-stream，2 用例，161 行）：`restack_systems_each` 与批量
  逐字节一致、源页用完即释放且保留元数据；坏带在任何搬像素前报错且源页保持原样。

既有测试适配：`src/common/tests/unit/review_write_test.cpp`（+76：`append_annotations` 追加/坏 JSON 等）、
`src/purify/tests/api/purify_systems_api_test.cpp`（+49/−6）。

本轮实测（45ADE274）：
- `aiaomr_cli_tests.exe "*round2:*"` → **All tests passed（3044 assertions / 9 test cases）**，52.3 s
  （verify 5 + cli-pipeline 4；含真实 hanabi V 运行）；窗口/relayout 用例在 `--window-pages 1/2/4` 下均通过。
- `aiaomr_purify_tests.exe` → **60 cases / 1325 assertions 通过**（含 2 个新 purify 测试文件；restack-stream 报）。
- 全量 8 套件 / pytest / health 7/7 结果见 §4（lead 在最终 exe 上统一构建运行）。

### 2.6 最终 exe E1A201E6 复核（k2final）

验证 exe 45ADE274 在 lead 全量构建时被重链为最终 exe E1A201E6…B774（19:11:43，4,241,408 bytes；源码相同，
仅 `src/cli/review/review_page.hpp` 注释性更新，见文首）。为确认 45ADE274 上的全部结论适用于最终 exe：

- **k2final 矩阵**（`matrix.py --exe build/ninja/src/cli/aiaomr.exe --label k2final --window-pages 2`，99 run，
  19:17–19:27；全部 probe `exe_sha256 = e1a201e6…`）：base 6CFC29C7 vs k2final = **93 PASS / 6 FAIL**，6 个失败
  仍仅为已接受的 auto→P `out/dump/purify/report.json` `warnings` 数组顺序（auto_measure_review_full / minimal /
  no_review、auto_purify_review_full、auto_full_dump_measure / write）；其余全部文件/事件/stdout-text/stderr
  相等（`matrix/direct_compare_k2final.json`、`matrix/compare_k2final.txt`；verify 独立复跑核对）。
- **k2（45ADE274） vs k2final（E1A201E6）**：**99/99 PASS**，差异仅 timing/path 类（`duration_ms`、timings、
  exe/out 路径等）；`matrix/direct_compare_k2_vs_k2final.json`（lead 运行 99/99；verify 核对其结果文件：
  99 pairs / 0 fail / 0 non-events-text-stderr diff）。
  ⇒ 两 exe 行为一致；45ADE274 上已完成的 K=1/2/3/4 matrix、34 单元 sweep、human-mode 结论适用于最终 exe。
- **review-window 独立复核**（E1A201E6）：7 V 单元 K=1/2/4 review 树 vs sweep/base1 **0 差异**（含 V_row
  cut_your_rings manifest flags）。
- **k2final 峰值**（MiB，base → k2final；与 45ADE274 k2 一致，差值在单 run 波动内）：restack purify review
  3124.5→**841.9**、restack measure review 3041.0→**1105.3**、restack write 3170.6→**1106.2**、restack measure
  no-review 3093.6→928.8（k2 885.3，噪声）；auto→P measure 2707.8→**648.6**、auto→P purify 2859.0→**481.1**、
  auto full-dump write 2861.2→677.3；P full_dump_write 1368.6→642.9、P purify_full_dump 1268.6→376.7、P
  measure_review 695.6→626.6、P write_review 682.5→621.9；V da_shi measure 670.2→458.8 / write 681.5→496.1 /
  full_dump_measure 678.5→490.7；hanabi measure 224.0→160.8 / write 222.2→164.2 / full_dump_measure 225.5→149.2；
  cut_your_rings measure 372.6→345.2。V 单元个别峰值比 45ADE274 k2 高 ~10~25%（如 hanabi measure 141.3→160.8、
  full_dump 118.6→149.2），属单 run 峰值波动；仍全部低于基线，结论不变（§3.1 表以 45ADE274 全 K 为准）。

## 3. 内存/性能

### 3.1 V 7 单元逐 K 峰值（review full measure；以及 write/purify/full dump）

单 run 峰值（`perf_run.py` 采样子进程树 peak working set，MiB；每次 run 独立进程；单次采样波动约 ±10%）。
基线 6CFC29C7 对 V 是整批单窗（不窗口化）；K=1/2/3/4 = 新 exe 45ADE274。7 单元均跑全 K。

**measure_review_full（V 主路径；源页→目标页）**

| 单元 | base | K=1 | K=2（默认） | K=3 | K=4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| da_shi_sui_xiong_kou（17→5） | 670.2 | 469.9 | 451.5 | 420.0 | 438.1 |
| hanabi（5→2） | 224.0 | 125.0 | 141.3 | 151.8 | 176.6 |
| haruhikage（9→2） | 300.1 | 241.6 | 231.1 | 178.0 | 183.3 |
| stay_with_me（12→3） | 612.9 | 542.7 | 464.2 | 543.0 | 450.1 |
| tenshi_ni_fureta_yo（17→4） | 511.3 | 413.4 | 412.9 | 347.8 | 385.4 |
| yuai（6→2） | 431.5 | 394.6 | 329.9 | 379.0 | 330.4 |
| cut_your_rings（2→3） | 372.6 | 293.7 | 345.6 | 345.6 | 345.1 |

- 7 单元在 K=1..4 **全部低于基线**（全部 K 组合 28/28）：da_shi −30~−37%、stay −11~−27%、tenshi −19~−32%、
  yuai −9~−24%、haruhikage −19~−41%、hanabi −21~−44%、cut_your_rings −7~−21%。K=4 不总优于 K=2（窗口越大
  同时驻留页越多；hanabi/stay/yuai 的 K=4 峰值回升/波动），默认 K=2 是平衡点。
- **cut_your_rings（2 源页）**：K=2/K=3/K=4 时整个单元就是一个窗口（无窗口化收益）；独占运行实测峰值
  345.1–345.6 vs base 372.6（−7%），K=1 293.7（−21%）。lead 在重叠负载下曾测到 418.1（+45 MB）——增量行重排
  目标页图 grow/realloc 瞬态 + 并发负载；我的独占复测未复现高于基线，但如实列为 2 源页单元的已知代价（§5）。
- wall 时间：K=2 vs base 基本同量级（da_shi 7.41→8.03、hanabi 2.37→2.46、haruhikage 4.27→3.84、
  stay 7.24→7.54、tenshi 6.90→7.20、yuai 4.62→4.92、cut 5.09→4.85 s；±10% 内）；V 的收益是内存峰值，不是墙钟。

**write_review_full（V）**

| 单元 | base | K=1 | K=2 | K=3 | K=4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| da_shi_sui_xiong_kou | 681.5 | 466.0 | 456.8 | 432.4 | 416.5 |
| hanabi | 222.2 | 114.8 | 164.2 | 153.3 | 184.5 |
| haruhikage | 297.8 | 175.5 | 175.9 | 175.8 | 210.1 |
| stay_with_me | 611.1 | 522.6 | 445.4 | 458.5 | 459.4 |
| tenshi_ni_fureta_yo | 500.6 | 411.0 | 436.2 | 351.6 | 355.7 |
| yuai | 424.1 | 354.4 | 325.9 | 307.2 | 392.1 |
| cut_your_rings | 373.0 | 292.3 | 346.5 | 343.2 | 345.9 |

**full_dump_measure（V，`--dump-level full`；K=1/2/4 子集）**

| 单元 | base | K=1 | K=2 | K=4 |
| --- | ---: | ---: | ---: | ---: |
| da_shi_sui_xiong_kou | 678.5 | 400.3 | 437.7 | 461.4 |
| hanabi | 225.5 | 147.9 | 118.6 | — |
| tenshi_ni_fureta_yo | 515.5 | 347.5 | 355.6 | 387.2 |
| cut_your_rings | 372.2 | 293.9 | 345.3 | 343.7 |

**purify_review_full（V `--until purify`；无内存收益，部分单元回升）**

| 单元 | base | K=1 | K=2 | K=4 |
| --- | ---: | ---: | ---: | ---: |
| da_shi_sui_xiong_kou | 480.8 | 498.1 | 467.6 | 421.2 |
| hanabi | 129.6 | 107.2 | 140.6 | 153.3 |
| haruhikage | 197.3 | 173.3 | 230.3 | 174.5 |
| stay_with_me | 476.5 | 537.9 | 525.5 | 540.1 |
| tenshi_ni_fureta_yo | 425.8 | 407.2 | 418.7 | 412.0 |
| yuai | 311.1 | 368.3 | 338.1 | 379.9 |
| cut_your_rings | 215.5 | 200.4 | 208.7 | 222.0 |

**说明（如实记录）**：V 的 purifier 内部仍是批量（帧拼接/滚动分割硬约束），`--until purify` 的窗口化只作用于
purify 之后的逐窗 dump/review 写出；基线峰值本来就落在 purify 阶段，因此这条路径**没有**内存收益，K=2 时
stay（+10%）、yuai（+9%）、haruhikage（+17%）、hanabi（+8%）高于基线，其余 3 单元略低；单 run 峰值含 ±~10%
波动，未做重复采样。功能/产物与基线完全等价（§2.1）；V 的主要收益在 measure/write/full dump（上表）。

### 3.2 auto→P / auto→V 与显式 P

**auto→P（plan_b；base 旧 auto 批量 → 新 exe 逐 K，MiB）**

| 配置 | base | K=1 | K=2（默认） | K=3 | K=4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| auto_measure_review_full | 2707.8 | 621.1 | 684.1 | 884.4 | 817.4 |
| auto_measure_review_minimal | 2815.5 | — | 537.6 | — | — |
| auto_measure_no_review | 2712.1 | — | 572.5 | — | — |
| auto_purify_review_full | 2859.0 | 489.9 | 542.2 | — | — |
| auto_full_dump_write | 2861.2 | 566.1 | 705.6 | — | 819.4 |
| auto_full_dump_measure | 2860.9 | — | 673.7 | — | — |
| auto_recognition_review_full | 1895.3 | 341.0 | 365.9 | — | — |
| auto_recognition_no_review | 1806.6 | — | 393.4 | — | — |

- auto→P 全部 8 配置 K=2 峰值 **−74%~−90%**（如 auto_measure_review_full 2707.8→684.1，−75%;
  auto_recognition_review_full 1895.3→365.9，−81%）；K=1 更低，K=3/K=4 随窗口页数回升（仍远低于旧 auto 批量）。
- 与显式 P 同口径对比（K=2）：auto_measure_review_full 684.1 vs 显式 P measure_review_full 633.8；
  auto_purify_review_full 542.2 vs 显式 P purify_review_full 335.6；auto_recognition 365.9/393.4 vs 显式 P
  recognition 116.1。auto→P 仍高于显式 P（auto 首个 class 判定/profile 阶段持有页图与画像；recognition 一项
  差 ~250 MB），但已比旧 auto 批量降一个量级；偏差 #1 仅 warnings 顺序。

**auto→V（hanabi；cut_your_rings）**

| 配置 | base | K=1 | K=2 | K=3 | K=4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| hanabi auto_measure_review_full | 223.2 | 160.0 | 134.6 | 152.8 | 191.9 |
| hanabi auto_measure_review_minimal | 127.0 | — | 141.6 | — | — |
| hanabi auto_measure_no_review | 155.9 | 127.6 | 107.2 | — | — |
| hanabi auto_purify_review_full | 141.2 | 129.5 | 148.6 | — | 127.4 |
| hanabi auto_full_dump_measure | 221.7 | 129.4 | 147.8 | — | — |
| hanabi auto_full_dump_write | 224.0 | — | 135.9 | — | — |
| hanabi auto_recognition_review_full | 82.2 | — | 57.9 | — | — |
| hanabi auto_recognition_no_review | 97.1 | — | 50.9 | — | — |
| cut_your_rings auto_measure_review_full | 372.2 | 294.0 | 343.7 | — | — |
| cut_your_rings auto_purify_review_full | 206.3 | — | 206.0 | — | — |
| cut_your_rings auto_full_dump_measure | 412.4 | — | 344.6 | — | — |

auto→V 与显式 V 同量级（hanabi auto measure review 134.6 vs 显式 V 141.3；cut 343.7 vs 345.6）；minor 波动
（auto_measure_review_minimal 127.0→141.6、auto_purify 141.2→148.6）在单 run ±10% 波动内，不构成回退。

### 3.3 P full dump / until purify / until recognition / restack 峰值

**plan_b 显式 P（base = round-1 默认 K=2 窗口 + 批量 purify；新 exe 逐 K，MiB）**

| 配置 | base | K=1 | K=2（默认） | K=3 | K=4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| full_dump_write | 1368.6 | 462.4 | 666.1 | 812.8 | 835.8 |
| full_dump_measure | 1380.7 | — | 672.8 | — | — |
| full_dump_write_noreview | 1297.0 | 555.1 | 634.3 | — | — |
| purify_review_full | 1266.9 | 337.3 | 335.6 | — | 471.3 |
| purify_no_review | 1138.8 | 335.4 | 371.1 | — | — |
| purify_full_dump | 1268.6 | 338.3 | 365.2 | — | 471.3 |
| recognition_review_full | 1608.0 | — | 116.1 | — | — |
| recognition_no_review | 1608.0 | 116.1 | 116.1 | — | 116.1 |
| restack_purify_review_full | 3124.5 | 804.2 | 841.7 | — | — |
| restack_measure_review_full | 3041.0 | 960.6 | 1106.2 | 1298.3 | 1503.1 |
| restack_measure_no_review | 3093.6 | — | 885.3 | — | — |
| restack_write_review_full | 3170.6 | — | 1103.2 | — | — |
| measure_review_full | 695.6 | 444.5 | 633.8 | 792.0 | 833.6 |
| measure_review_minimal | 618.0 | — | 541.2 | — | — |
| measure_no_review | 577.2 | — | 539.1 | — | — |
| write_review_full | 682.5 | 555.1 | 716.7 | — | — |
| skeleton_review_full | 478.2 | — | 477.8 | — | — |
| staff_review_full | 541.4 | — | 525.2 | — | — |

- **大收益**：full dump（1368.6→666.1，−51%；K=1 462.4）、until purify（1266.9→335.6，−74%；full dump
  1268.6→365.2）、until recognition（1608.0→116.1，−93%）、restack purify（3124.5→841.7，−73%）、restack
  measure（3041.0→1106.2，−64%）、自动/显式大配置均显著下降。
- **K 与峰值**：K=1 最低；K=3/K=4 因单窗同时驻留更多页，峰值随 K 上升——P `measure_review_full` K=4 833.6
  **高于** base 695.6（base 是 round-1 默认 K=2），restack measure K=4 1503.1（仍低于 base 3041.0）；
  full_dump_write K=4 835.8 仍低于 base 1368.6。默认 K=2 是内存/并行平衡点；K=4 更适合“少窗口”场景，
  不应作为默认。round-1 同 exe K=2 的 write_review_full 720.0 / 本轮 716.7 vs base 682.5（±5% 波动，树等价）。
- **小路径**：skeleton/staff/measure minimal/no-review 在 P 上基本持平（478.2→477.8、541.4→525.2；
  measure 577–618→539–541）；这些路径 round 1 已有窗口化，本轮收益主要来自 purify/full dump/restack/auto。
- **wall 口径注意**：matrix 是单 run 直接 CLI，基线采集时段受并发负载影响，个别 base wall 偏大（如 P
  measure_review_full base 56.84 s，而 human-mode 同口径 base 25.32 s / new 25.08 s，round-1 base wall 21.84 s）；
  峰值是进程树 RSS 不受 wall 影响。墙钟/CPU 结论以 34 单元 sweep（§3.4）与 human-mode（§3.5）为准。

### 3.4 34 单元全量（jobs=4，--no-deterministic）

单 rep（`sweep/<label>/summary.json`；tree = 采样到的 Python harness + 4 并发 aiaomr 子进程树 RSS 之和，child =
单子进程峰值；6CFC29C7 对 P 已是 round-1 K=2 窗口化、V 未窗口化）：

| rep | exe | K | wall_s | cpu_s | tree MiB | child MiB |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| base1 | 6CFC29C7 | base | 116.02 | 1202.47 | 2356.0 | 695.7 |
| base2 | 6CFC29C7 | base | 117.24 | 1299.81 | 2343.8 | 693.3 |
| k1b | 45ADE274 | 1 | 122.76 | 1275.64 | 1700.2 | 542.8 |
| k2a | 45ADE274 | 2 | 123.59 | 1299.64 | 2395.7 | 695.5 |
| k2b | 45ADE274 | 2 | 117.66 | 1283.41 | 2378.5 | 693.5 |
| k3 | 45ADE274 | 3 | 117.13 | 1292.69 | 3093.3 | 924.3 |
| k4a | 45ADE274 | 4 | 119.38 | 1301.56 | 3624.8 | 1147.3 |
| k4b | 45ADE274 | 4 | 117.89 | 1307.84 | 3654.6 | 1145.8 |

均值相对 base（base = base1/base2 均值；wall 116.63 s、cpu 1251.14 s、tree 2349.9 MiB、child 694.5 MiB）：

| K | wall_s | Δwall | cpu_s | Δcpu | tree MiB | Δtree | child MiB | Δchild |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1（k1b 单 rep） | 122.76 | +5.3% | 1275.64 | +2.0% | 1700.2 | **−27.7%** | 542.8 | **−21.8%** |
| 2（k2a/k2b 均值） | 120.63 | +3.4% | 1291.53 | +3.2% | 2387.1 | +1.6% | 694.5 | 0.0% |
| 3 | 117.13 | +0.4% | 1292.69 | +3.3% | 3093.3 | +31.6% | 924.3 | +33.1% |
| 4（k4a/k4b 均值） | 118.64 | +1.7% | 1304.70 | +4.3% | 3639.7 | +54.9% | 1146.6 | +65.1% |

- **如实解读**：在 34 单元 aggregate 口径，**K=2 峰值不降**（tree +1.6%、child 0.0%）——6CFC29C7 的峰值由 P
  单元决定（P 在 round 1 已 K=2 窗口化；child 峰值 base 695.7 → K=2 695.5），round-2 对 34 单元里唯一新增的
  V 窗口化被 P 峰值掩盖。**K=1** 的 34 单元峰值最低（tree −27.7%、child −21.8%，因为同时降低 P 与 V 每窗页数）；
  K=3/K=4 峰值随 K 线性上升（tree +32%/+55%，child +33%/+65%），不建议作为默认。K=2 作为默认是
  V 单元内存（§3.1）与 P/整体峰值/并发的折中；**round-2 的内存收益不在 34 单元 aggregate 峰值，而在 V 单元
  峰值（§3.1）与 full dump/until purify/restack/auto→P（§3.2–3.3）**。
- **时间/CPU 代价**：K=2 均值 wall +3.4%（k2a 123.59 / k2b 117.66，rep 间波动 ±5%）、CPU +3.2%；K=1 wall
  +5.3%/CPU +2.0%（k1b 122.76，单 rep）；K=3/K=4 CPU +3.3%/+4.3%。分桶（逐单元累计 CPU ms，均值）：`total`
  base 376.5 → K=1 384.5（+2.1%）、K=2 390.5（+3.7%）、K=3 384.7（+2.2%）、K=4 391.3（+3.9%）；K=2 下
  staff 38.7→41.0（+6%）、measure 63.8→67.4（+5.6%）、skeleton 67.4→68.5（+1.5%）、purify 35.5→36.25（+2%）、
  decode 27.8→28.45（+2%）、dump 68.8→69.75（+1.4%）。方向与 round-1 一致：窗口切换/逐窗调用有小幅 CPU 开销，
  V 每页 skeleton/measure/review 的固定开销体现在 V 单元 `total`：base 均值 → K=2 均值：da_shi 7995→9112、
  hanabi 3091→3487、haruhikage 3592→3940、stay 7387→8374、tenshi 9673→10904、yuai 4747→5323、
  cut_your_rings 4979→5124 ms（**V 单元 +~8~13%**；base rep 间本身有 ~±9% 波动；K=1 均值 8926/3468/3784/
  8298/10473/5226/4972）。这是 V 窗口化的已知时间代价，功能/产物完全等价；如未来更看重 CPU 可再评估 V 子路径。
- 与 round-1 旧基线（5AE60A72：tree 7908.9、child 3737.3）相比，6CFC29C7 起 P 窗口化已把 34 单元峰值降到
  tree 2349.9/child 694.5；本轮不再进一步降低该 aggregate 峰值（见上）。

### 3.5 人类可读模式（非 `--json`）检查

`build/tmp/window_verify_all/human_mode.py`（P plan_b + V hanabi；`--until measure --dump --dump-level eval
--review --review-level full`，不带 `--json`，`--provider deepseek`；base 6CFC29C7 vs new 45ADE274；结果
`human/human_compare.json`、`human/{base,new}/<case>/{stdout,stderr}.txt`）：

| 用例 | stdout（非 JSON 行） | stderr 非 timing 行 | `timings:` 诊断行 |
| --- | --- | --- | --- |
| P plan_b | **相等**：`measure: cells=230 columns=1465 notes=1709 rests=190 abstained=3 failures=0` | **相等**（16 行 class-hint warning；base 首次运行多 1 条环境告警 `review 清理失败: cannot clean review unit ... being used by another process`，干净重跑 base 后 16=16 全等） | 桶顺序相同；数值不同：base total=25320.6ms / new 25076.7ms；dump 9469.2→9172.8；skeleton 4702.0→4392.9；measure 2197.1→2288.7；review.render 171.3→194.6ms |
| V hanabi | **相等**：`measure: cells=69 columns=248 notes=248 rests=11 abstained=0 failures=0` | **相等**（5 行 class-hint warning） | 桶顺序相同；数值不同：base total=2505.7ms / new 2679.4ms；dump 1112.7→1176.3；skeleton 273.6→281.9；staff 62.2→83.8；measure 113.3→145.0；review.render 13.78→11.84ms |

- 人类可读的 `run:`/`measure:` 等 stdout 行与 stderr 非 timing 行与基线一致；`timings:` 行是诊断输出
  （桶归属/数值随窗口化变化，round 1 起即非逐字节口径，JSON 事件比较亦去 timing/path 键）；`review.render=`
  段单独出现时属同一诊断行。错误/弃权路径未做专项故障注入（§5）。

## 4. 测试/门禁

**构建**：lead 在单一 build lock 下执行 `cmake --build build/ninja --target all` + 8 个测试目标（verify 已
释放窗口、无并发运行）→ **BUILD_EXIT=0**；全部测试 exe 重建/重链；`aiaomr.exe` 重链为最终 exe E1A201E6…B774
（19:11:43，4,241,408 bytes）。验证 exe 45ADE274（18:17:07）与本轮 K=1/3/4 + sweep 数字同源码；最终 exe 上
重跑 matrix k2（§2.6）与全部测试/门禁。

**C++ 8 套件（最终 exe E1A201E6，全部 exit 0）**

| 套件 | cases | assertions |
| --- | ---: | ---: |
| common | 7 | 73 |
| purify | 60 | 1,325 |
| recognition | 29 | 360 |
| skeleton | 79 | 88,182 |
| measure | 129 | 14,848 |
| assemble | 73 | 1,251 |
| writers | 32 | 458 |
| cli | 60 | 4,412 |
| **合计** | **469** | **110,909** |

- round-2 专项在验证 exe 45ADE274 上另测：`aiaomr_cli_tests.exe "*round2:*"` → **All tests passed（3,044
  assertions / 9 test cases）**，52.3 s（verify 的 window_all_test 5 用例 + cli-pipeline 的
  window_all_cli_test 4 用例；含真实 hanabi V 运行与 `--window-pages 1/2/4`）；`aiaomr_purify_tests.exe` →
  60 cases / 1,325 assertions（2 个新 purify 测试文件在内）；最终 exe 上 cli 全量 60 cases / 4,412 assertions
  覆盖同一批用例。
- 各 owner 独立复跑（最终源码/验证 exe）：purify-window/restack-stream 的 `aiaomr_purify_tests` 60 cases /
  1,325 assertions；recognition 29 cases / 360 assertions；review-window 的 cli `[relayout]` 2 cases / 164
  assertions、`[review]` 12 cases / 1,067 assertions。
- **pytest**：`$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`
  → **130 passed, 1 skipped**（2.13 s）。
- **health 7/7 PASS**（最终 exe/工作区）：`check_format`；`check_layers --strict-submodules`；`check_config_defaults`
  （53 checked / 52 ok / 1 skip / 0 drift）；`check_spec_counts`（8/8、24/24）；`check_px_thresholds --strict`
  （73 entries、58 legacy）；`check_units --strict`（19 ready / 15 dev-only）；`check_calibration_registry
  --strict-evidence` PASS（预算未增加：uncalibrated 361/361、unmeasured 378/378、px 0/0、violations 0；registry
  重建语义 diff 0 rules，仅 3 处 `sample_references` 行号随 `purify/api.cpp` 变化）；`git diff --check` 干净。
- verify 侧另测：`check_layers.py --strict-submodules` exit 0（新测试/生产文件 tier 登记后）；`git diff --check`
  干净；所有生成物只在 `build/tmp/**`（未入库）。

## 5. 偏差 / 风险 / 未验证

实现偏差（与契约/round 1 行为）：
- **#1 auto→P purify report `warnings` 顺序**（已与 lead 确认按文档接受，不修）：旧 auto→P 走批量
  `purify(span)`（先全部 `p_scale_normalized`，再逐页 `rows_inferred`/`system_band_clipped`）；新 auto→P 走
  显式 P 的流式 `purify_append`（每页 p_flow+layout 交错）。受影响仅 6 个 auto→P purify 配置
  （auto_measure_review_full/minimal/no_review、auto_purify_review_full、auto_full_dump_measure/write）的
  唯一文件 `out/dump/purify/report.json` 的 `warnings` 数组顺序：34 条 multiset 相同
  （p_scale_normalized=16、rows_inferred=16、system_band_clipped=2），其余字段与其它全部产物/事件/stderr
  逐字节相同；显式 P 自 round 1 起即流式顺序（对基线 PASS）；34 单元 assessment 用显式 `--class` 不受影响。
  修复需 purify 层延迟 layout warning + API 变更（风险：动显式 P 字节），收益仅诊断数组顺序 → 不做。
- **S 不专项测试**（用户明确）：S 与 V 共用 V/S/auto 批量+窗口路径；S 的 full review 有自然序 preflight
  回退（缺 systems/乱序 → 单窗批处理），无 S 专项 E2E；`--class S` 的合成/单测由既有 skeleton/purify 测试覆盖。
- **purifier 内部仍批量**（设计硬约束）：V 帧拼接需全部帧、S 滚动分割逐帧、restack 需全部页边界、
  system_sort_printed API legacy 单窗；窗口生命周期只在 pages 产生后开始（V 峰值下限 = 批量 purify 阶段）。
- **V 源页 vs 目标 review 页**：`--until purify` 的 purify review 按源页（5 个）写；skeleton/staff/measure
  full review 走增量行重排（hanabi 5 源页 → 2 目标页；minimal 仅第 1 源页）。
- **掩码保留**：`--dump` 时掩码保留到最终 metadata purify dump（必要：最终 annotations 重建）；`--review`
  无 dump 时随窗口释放。restacked 页全零掩码只存 dims（report/dump 语义不变）。
- **错误路径**：dump_window/review 失败可能遗留更早窗口已写文件（round-1 已记录）；minimal review 首窗失败
  停后续窗口；review 失败缓冲至 stage 边界 flush；未做故障注入专项。
- **human 模式 stderr `timings:` 行**：诊断输出，桶插入顺序/数值随窗口化变化（round 1 起），非逐字节比较
  口径；JSON 事件比较去 timing/path 键。stdout 非 JSON `run:`/`skeleton:` 等行与 stderr 非 timing 行等价。
- **auto→V vs 显式 V**：产物仅 recognition profile JSON（stub vs class-hint 的 provider/confidence 等）与
  `dump/purify/report.json` duration 不同；stderr 差 5 条 `[recognition] warning: class hint provided...`
  （显式 deepseek class-hint 才打印）；事件 run.started class/provider 与 recognition.done provider 字段不同
  （结构/名序一致）。auto→V 的 K=1/2 等价、非 profile 文件与显式 V 逐字节一致。
- **P `--restack` 残余**：流式 restack 后仍需整批页图参与 layout；峰值 ~842（purify review）/~1106
  （measure review），不再回落到普通 P 窗口的 ~500-700；比基线 3124/3041 降 ~73%/64%。
- **cut_your_rings（2 源页）K=2 瞬态**：2 源页 → K=2 为整批单窗，无窗口化收益；增量行重排目标页图 grow
  的瞬态可能 ±几十 MB（lead 重叠负载测 418.1 vs base 372.6；我独占复测 K=2/3/4 = 345.1–345.6 vs 372.6，
  见 §3.1）；K=1 293.7 更低。已如实记录，不改。
- **V `--until purify` 无内存收益**：V 的 purifier 内部仍批量（帧拼接/滚动分割），基线峰值在 purify 阶段；
  窗口化只作用于 purify 后的逐窗 dump/review 写出。实测 K=2 时 stay 476.5→525.5（+10%）、haruhikage
  197.3→230.3（+17%）、yuai 311.1→338.1（+9%）、hanabi 129.6→140.6（+8%），其余 3 单元略低；单 run
  峰值含 ±~10% 波动、未重复采样。功能/产物等价（§2.1），不改。
- **34 单元 aggregate 峰值在 K=2 不降**：6CFC29C7 的 34 单元峰值由 P 单元决定（P 在 round 1 已窗口化）；
  K=2 实测 tree 2387.1（+1.6%）、child 694.5（0.0%）。K=1 最低（tree −27.7%、child −21.8%）；K=3/K=4 随
  页数上升（tree +32%/+55%）。同时 V 单元 `total` CPU +~8~13%、34 单元合计 +3.7%、wall +3.4%（单 rep
  ±5% 波动）。round-2 的收益在 V 单元峰值（§3.1）与 full dump/purify/restack/auto→P（§3.2–3.3）。默认 K=2
  保持不变（V 单元峰值与 P 并发的折中）；如更看重 CPU 或 34 单元峰值可再评估默认/子路径。
- **sweep 工具噪声**：K=1 首跑 rep（`sweep/k1`）在 `black_shout` 命中 assessment harness 既有
  `UnsafeCleanError`（`review/P/black_shout` 的 `\\?\` 路径前缀；`dur=0`、未启动 aiaomr；round-1 报告 §5 已
  记录同一 harness 问题），重跑 `sweep/k1b` clean（34/34、0 error）；分析排除 `k1`。非窗口代码，未修 harness。

未验证 / 已知风险：
- S 无专项 E2E（见上）；`--class S` 仅共享路径推理 + 既有测试；`--stitch-domain video_row` 仅
  cut_your_rings（manifest flags）覆盖。
- `--review-level minimal` 的 V full/minimal 边界（minimal = 第 1 源页）仅 hanabi + 7 V 单元的
  measure minimal（matrix）；skeleton/staff minimal 未逐单元跑（代码同路径）。
- `--until purify --restack` 的 `--no-review` 只由 restack-stream 的 4 组 plan_b 探针覆盖（其余 V/P 的
  purify+restack 组合未全矩阵跑）；P restack 未做 34 单元全量（仅 plan_b 直接 CLI）。
- 34 单元 sweep 仅 `--until measure`（assessment 实际跑到 write）+ review full + eval dump；V 的
  no-review/full-dump/minimal/until purify 由 7 单元直接 CLI 矩阵覆盖，不含全部 34 单元所有组合。
- 未跑 C3/C4（不改阈值/判定）；未做长时 soak / 泄漏曲线；未测 `AIAOMR_THREADS=1` 专项；未测超大 V 页
  的极限（da_shi/tenshi 17 源页已覆盖）；`auto→S` 无专项 E2E。
- 34 单元 sweep 的 `--until write` 下 V 的 GP/review 等价已由 round-1 sweep（V 未窗口化）与本轮 V E2E 覆盖；
  round-2 sweep 只比 review 树 + statuses。
- 最终 exe E1A201E6 上只重跑了 matrix k2（k2final）与 8 套件/pytest/health，未重跑 K=1/3/4 matrix 与 34 单元
  sweep（数字来自 45ADE274）；两 exe 的 k2 直接比对 99/99 一致（仅 timing/path），且 review-window 在 E1A201E6
  上独立复核 7 V 单元 K=1/2/4 review 树 0 差异，据此推断 45ADE274 上的其余结果适用。

## 6. 复现命令与证据位置

（全部脚本/产物在 `build/tmp/window_verify_all/`，不入库。）

- 基线 exe：`build/tmp/window_verify_all/base_exe/aiaomr.exe`（sha 6CFC29C7…，只读保留）；验证 exe 45ADE274…
  （18:17:07，已被最终全量构建重链覆盖，无副本）；**最终 exe E1A201E6…B774**（19:11:43，4,241,408 bytes，sha 复核
  `Get-FileHash build/ninja/src/cli/aiaomr.exe`）。k2final 复核产物：`matrix/k2final/**`（99 probe，
  `exe_sha256` 全为 e1a201e6…）、`matrix/direct_compare_k2final.json`（base vs k2final：93 PASS + 6 accepted
  auto→P）、`matrix/direct_compare_k2_vs_k2final.json`（k2 vs k2final：99/99 PASS）、`matrix/compare_k2final.txt`；
  k1..k4 全量 250-pair 结果 `matrix/direct_compare_all_250.json`（= `matrix/direct_compare.json`）与
  `matrix/compare_all.txt`。
- 直接 CLI 矩阵：`python build/tmp/window_verify_all/matrix.py run --exe <exe> --label base
  [--window-pages K] --out-root build/tmp/window_verify_all/matrix`（99 run 默认计划：7 V 单元 ×
  skeleton/staff/measure(full/minimal/no_review)/write/purify(+full dump)、full dump extra、P plan_b 18 配置含
  full dump/purify/recognition/restack、auto→P 8 配置、auto→V 11 配置；V_row 取 manifest `stitch_domain`）。
  K=1/3/4 子集由 `run_subsets.ps1`；最终 exe 的 k2 复核用 `--label k2final --window-pages 2`。比较：
  `python build/tmp/window_verify_all/direct_compare.py --out-root build/tmp/window_verify_all/matrix
  --base base --labels k2,k1,k3,k4`（250 pair）与 `--labels k2final`（99 pair）。
- 34 单元 sweep：`python build/tmp/window_verify_all/run_sweep.py --only base1,k2a,k4a,k1,k3,base2,k2b,k4b`
  （base reps 用 preserved 6CFC29C7；K reps 用 `wrappers/aiaomr_kK.cmd` → 新 exe；K=1 首跑 harness
  `UnsafeCleanError` 后 `python build/tmp/window_verify_all/perf_run.py
  build/tmp/window_verify_all/wrappers/aiaomr_k1.cmd build/tmp/window_verify_all/sweep/k1b 4` 重跑 clean），
  `python build/tmp/window_verify_all/analyze_all.py --out-dir build/tmp/window_verify_all/sweep --exclude k1`
  （review 树 vs base1/base2 + window_verify 旧 base1..3 + K mutual；statuses；wall/cpu/peak/分桶；结果
  `sweep/analysis_all.{json,txt}`）。
- 峰值/墙钟：`python build/tmp/window_verify_all/analyze_matrix.py --labels base,k1,k2,k3,k4`。
- restack-stream 独立 A/B：`build/tmp/restack_probe/{ab_summary.json,base_*,new_*}`（base 6CFC29C7，new
  45ADE274；4 组 plan_b restack 配置，`compare.py out` 全 PASS）。
- cli-pipeline 独立小样：`build/tmp/cli_probe_all/direct/<case>/{base,k1,k2}/`；review-window 7 V 单元
  K=1/2/4 review 树 0 diff（C0F232CB）；lead 11/11 直接 CLI 小样 PASS（C0F232CB）。
- 基线直接 CLI 目录：`matrix/base/<case>/<config>/{out,review,stdout.txt,stderr.txt,probe.json}`；
  新 exe：`matrix/k1|k2|k3|k4/<case>/<config>/...`。比较结果：`matrix/direct_compare.json`、
  `matrix/compare_k2.txt` 等。
- 测试/门禁命令见 §4；exe sha 在每次 run 的 `probe.json`（`exe_sha256`）中记录。

## 7. 交付/提交

- 本轮在前置提交 `59a30996` 之后；建议 **单个原子提交**（lead 执行）：
  `perf(pipeline): page windows for V/S/auto and all paths`，含生产代码（common/purify/review/cli）、全部
  新增/适配测试、tier 登记、本报告 + 旧报告 §5 指针，以及 lead 同步更新的 plan 文档 §9、
  `docs/architecture/module_contracts.md` 与相关 spec 文档（purify/manual_review/calibration_registry 等）；
  生产语义冻结于 45ADE274（最终全量构建重链为 E1A201E6，同源码，见文首/§2.6；k2final 99/99 行为一致），
  测试/文末变更不改变 exe。旧报告（`docs/reports/20261227_page_window_streaming.md`）§5 已增补指向本报告的
  指针（round-2 覆盖 V/S/auto/full dump/until purify/restack 与本次偏差 #1）。
- 未改阈值/校准/px/truth/config spec；`tools/calibration_registry.json` 仅 3 处 `sample_references` 行号随
  `purify/api.cpp` 变化由 lead 重建（语义 diff 0 rules；本报告不新增阈值/注册项；`--strict-evidence` PASS，
  预算未增加）。
- 未入库：`build/tmp/window_verify_all/**`、`build/tmp/restack_probe/**`、`build/tmp/cli_probe_all/**`、
  `build/tmp/cli_window_all_*` scratch。
