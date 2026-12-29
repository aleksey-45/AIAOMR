# 系统直供 skeleton：移除 page 识别中间层报告（2026-12-28）

状态：**已完成**（T0–T4；T5 文档同步已完成）。计划：[20261228_system_direct_handoff_plan.md](../archive/plan/20261228_system_direct_handoff_plan.md)。

## 0. 结果摘要

- purify 默认识别路径不再生成/保留整页 RGB/mask；`PurifiedSet.systems` 是唯一识别交付物。
- skeleton 只消费 `PurifiedSystem` 系统条，不再接受 `PurifiedPage` 像素输入；同页完整系统条在 skeleton 内重建临时页级灰度，维持页级 `flatten_and_adaptive_cut` 与基线一致。
- `compose_pages` 是唯一展示页投影入口；review/dump 按需从系统条重建整页（零系统页 fallback）。
- 默认 no-review 的 10 单元 / `old_man_and_sea` / `P/kletka --restack` 与 T0 基线逐文件一致（仅 `purify/report.json` 的 `duration_ms` 不同）。
- 唯一已知行为差异：`P/piano/parade --restack`（multi-staff；页尺寸/部分裁片变化，systems/measures 数不变），见 §5。
- **性能结论**：本次重构在已测默认 no-dump 路径上**没有速度/内存收益**，三单元相对 T0 略慢、峰值内存略高；见 §6。

## 1. 实现提交（按主题）

- T1：`073e2aa5` 系统条交付；`f0ffab82` `compose_pages`；`49194d18` strip 上下文定型。
- T2：`f11e679e` skeleton 消费系统；`d92182ee` 用同页系统条重建页级 flatten/cut。
- T3：`05521dd1` CLI 系统窗口（`--window-systems`，默认 8、1–16）；`0dbd97b8` review/dump 按需页投影；`2c7e51f2` 窗口按整页系统组原子切分。
- T4：`38e04fee` purify 直接产系统条；`0313dc08` 移除识别页的 `page_max_side` 缩放/切页；`2ea71759` skeleton 删除页像素入口/recover；`fa1c3aca` 清理过期 px registry 条目；`9ed581e1` 注释同步。

## 2. 当前契约

- `PurifiedSet{systems, pages, report}`；`PurifiedSystem{system, frame, source_frames}`；`SystemImage{image,mask,page_rect,page_width,page_height,neighbor_top,neighbor_bottom}`。
- 默认 `keep_page_images=false`：有系统页不保留 page.image/mask；需要页证据时 CLI 设置 `keep_page_images`（零系统页 fallback）。`keep_page_mask=run.dump` 仍保留 mask 证据。
- skeleton 系统输入要求按虚拟页升序、每页系统组完整；不完整/乱序显式 `E_SKELETON_FAILED`。
- CLI 窗口为系统切片，整页系统组原子；`--window-pages` 已移除；`--until purify` 仍按页流式，不消费 window-systems。
- `page_max_side_px` 仅保 stitch/restack 虚拟页分组预算，不再缩放/切识别页；P 的 page 物理 cap 删除。

## 3. 验证

- 构建：8 套件与 CLI 全部构建通过。T4 最终测试：
  - common 7 cases/73 assertions；recognition 29/360；purify 66/1451；skeleton 82/91996；
  - measure 130/15255；assemble 73/1251；writers 32/458；cli 62/4432。
  - pytest 131 passed / 1 skipped；health 7/7（layers/format/config/spec/units/calibration/px；px entries=70、legacy=55/55）。
- 对拍：T0 基线 `build/tmp/system_direct_baseline/`（10 单元，P 3 + V 7）：
  - T3 最终：10/10 仅 `out/dump/purify/report.json` `duration_ms` 差异；其余 page PNG、stitch、review、annotations、skeleton/measure/staff/rests/audit、score_doc、GP/MusicXML、systems 全对齐。
  - T4 最终：10/10 结果保持；`P/bass/old_man_and_sea` 191 文件全同；`P/kletka --restack` 全同。
- T4 额外合成/真实覆盖：`page_max_side` 不再缩放、零系统页 fallback、`compose_pages` 零系统页 mask 语义；skeleton 真 V `hanabi` 系统路径==旧页路径；系统条输入不完整页拒绝。

## 4. 已删除/迁移内容

- 删除 `page_finalize` 的整页 `page_max_side` 缩放、按 seam 切页路径与 `page_scaled`/`page_scale_degraded`/`page_split` 生成；删除 P 物理 cap。
- restack 改为原页检测/ownership 后的系统条/虚拟页投影，不再拼整页、不在重排页重跑 Otsu。
- skeleton 删除 `PageRuntime`、页 `append_window`、`recover_uncovered_rows`/`recover.cpp`、旧页排序路径；`row_detect.cpp` 只保留行排序/印刷号过滤。
- 清理 3 个因删除代码而不再存在的 px 常量登记（legacy budget 58→55）；无新增阈值/C4 判定规则。
- 同步文档：purify/skeleton/system contract/purify 参数、模块契约、outline、manual_review、旧页窗口计划标注 superseded；本报告与计划。

## 5. 已知差异 / 未验证

1. `P/piano/parade --restack`（旧 exe vs 新 exe）：20 个文件 sha 不同，重排页尺寸 `2060×423 → 2068×455`，systems/measures 数量不变。原因：multi-staff ownership/Otsu 时点从重排页前移到原页，以及不再对重排页做 post-restack content crop。本次接受为 T4 restack 投影的已知行为差异；若要求旧页图/坐标逐字节兼容，需另立任务（将 ownership 放回重排页或补 content crop）。
2. S 无 assessment 语料，只覆盖合成 purify/CLI 用例；零系统页真实语料组合未跑。
3. 未运行 assessment 正式评分门、`--strict` writer 全量；T0 10 单元 + old_man/restack 之外的 page 预算影响未全语料扫描。
4. page 预算移除后，除上述对拍外其他超大页的输出尺寸可能变化（有意原生尺寸），需后续全量观察。
5. review 性能未采集（T0 也没有）；T3 独立 exe 性能未采集。

## 6. 速度 / 内存复测

### 6.1 默认 no-review、无 dump（clean 2 次中位数）

命令（T0 与最终各跑一次同一脚本，只换 exe；脚本不写 `--dump/--json`，即默认无页证据）：
`build/tmp/system_direct_baseline/perf_nodump_baseline/run_perf.py` / `perf_nodump_final/run_perf.py`，
`--exe <exe> --no-review-runs 2 --review-runs 0 --modes measure,write --only kletka hanabi plan_b`。

| unit/mode | wall T0→final (ms) | peak WS T0→final (MB) | CPU T0→final (ms) |
|---|---:|---:|---:|
| V/hanabi measure | 913.6 → 940.1 | 133.3 → 133.7 | 1570.3 → 1820.3 |
| V/hanabi write | 926.6 → 986.4 | 133.6 → 133.4 | 1726.6 → 1640.6 |
| P/kletka measure | 843.6 → 975.6 | 237.8 → 251.5 | 2101.6 → 2539.1 |
| P/kletka write | 868.7 → 949.2 | 236.9 → 251.7 | 2000.0 → 2054.7 |
| P/plan_b measure | 10611.2 → 12102.0 | 484.9 → 492.2 | 33460.9 → 37023.4 |
| P/plan_b write | 10841.1 → 12027.2 | 481.1 → 490.3 | 35007.8 → 36679.7 |

结论：最终 exe 在此默认路径上壁钟 +2.9%~+15.6%、峰值 WS +0.3%~+6.2%（hanabi write 略降），**没有性能收益**。原因方向：系统条为 skeleton 上下文保留重叠像素，且 T2 需在同页系统条上重建临时页级灰度/flatten；T4 去掉持久页画布抵消不了这部分开销。若性能是目标，后续可优化页级灰度重建/条重叠与不同时保留整页+条。

### 6.2 T0 完整 perf 与 T4 `--dump --json` 抽样

- T0 10 单元 `--no-review --dump --json` 的 112 次运行结果在 `build/tmp/system_direct_baseline/perf/`（median wall/CPU/peak WS；见 `perf_summary.md`）。
- T4 同样带 `--dump --json` 的 3 单元 2 次样本在 `build/tmp/t4_compare/perf/perf_summary.md`：plan_b measure 壁钟约 30.2 s / peak 618.8 MB（T0 19.6 s / 559.9 MB），kletka/hanabi 差异较小；该路径需要 `compose_pages` 为 dump 重建页图，且包含 T1/T2/T3 全部变化，不能归因于 T4 单步。
- 因此默认无 dump 的 6.1 更能代表识别主链；结论仍是当前没有性能提升；所有原始样本/脚本在 build/tmp 对应目录，未入库。

## 7. 复核入口

- 计划：`docs/archive/plan/20261228_system_direct_handoff_plan.md`。
- T0 基线：`build/tmp/system_direct_baseline/README.md`、`recover_summary.md`、`perf/README.md`。
- T2 设计：`build/tmp/system_direct_skeleton_design/skeleton_design.md`；T3 设计：`build/tmp/system_direct_cli_design/cli_design.md`；T4 设计：`build/tmp/system_direct_t4_design/t4_design.md`。
- 实现验证：`build/tmp/t3_compare/report.md`、`build/tmp/t4_compare/report.md`。
