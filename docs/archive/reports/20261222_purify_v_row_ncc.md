# V 行匹配 NCC：逐行统计预计算（2026-12-22）

对象：HEAD `9c22c68` 后的 V 系统带去重/匹配（`src/purify/stitch/system/seam_dedupe.cpp`）。
前序 V 清理/拼接优化见 [20261222_purify_v_clean_perf.md](20261222_purify_v_clean_perf.md)、
[20261222_purify_v_stitch_pages.md](20261222_purify_v_stitch_pages.md)。

## 结论

- 11 单元、3 reps、base/优化交替、`--until purify` A/B：V 单元 purify 合计
  **5,945.1 → 5,681.8 ms（−4.4%）**；全部 11 单元 **7,796.7 → 7,533.7 ms（−3.4%）**。
- 5 个 V 单元 `--until purify --dump --dump-level full`：base/优化全部文件（含 page PNG）
  除 `purify/report.json.duration_ms` 外逐字节一致；10 个 write 成功单元 GP5 SHA-256 全部
  等于冻结基线。未改阈值、行偏移、tie-break 或 NCC 公式。
- 依据：V stitch 临时 profile 中 `match_row_bands` 合计 **944.7 ms / 415 次调用**（5 V 单元），
  是 stitch 内最大子项；`row_content_ncc_impl` / `row_number_ncc_impl` 对同一对样本的
  13 个 shift × 多段重复扫描相同行；本次把“逐行统计”从 shift/segment 循环中提出来，只算一次。

## 实现

`src/purify/stitch/system/seam_dedupe.cpp`：

1. 新增文件内 `RowStats` + `build_row_stats(line_source, value, edge_cols, cols)`：
   - 每个样本行只扫描一次列窗口 `[edge_cols, edge_cols+cols)`；
   - 记录谱线行判据（`dark*100 >= cols*35`，复用原 `dark_in_row` 的 `image.at(x,y)<200`
     字面量，不新增 px 规则）、号行墨量计数，以及行内 `sum`/`sq`（整数）。
2. `row_content_ncc_impl`：对 upper/lower 各建一次行统计；每个 shift/segment 只用整数
   累加器汇总有效行的 `sum/sq`，只保留 cross 的逐像素点积循环；再调用 `ncc_from_sums`
   复现原 `mean/variance/ncc` 公式（整数和在 double 中精确可表示，结果与逐像素 double
   累加一致）。
3. `row_number_ncc_impl`：复用每行 `sum/sq/dark`，号行墨量检查与 13 个 shift 的窗口 NCC
   均改为行统计 + cross 点积；保留原有 `min_segments`、`kMaxRowShift`、tie-break 和返回负值
   语义。
4. 未改 `row_ncc_window_values` / 公共 `row_ncc_window`（`row_coverage` 等其它调用方保持原路径）。
5. 生产净行数：`+112 / −32 = +80` 行（`seam_dedupe.cpp` 515→595 行，L 档内）。

## A/B 结果（11 单元，3 reps，交替顺序，`--until purify`）

| 单元 | base → opt (ms) | 比例 |
|---|---:|---:|
| P/kletka | 250.8 → 251.6 | 1.003 |
| P/night_dancer | 713.6 → 717.8 | 1.006 |
| P/old_man_and_sea | 158.9 → 157.3 | 0.990 |
| P/parade | 23.8 → 25.6 | 1.073 |
| P/slur_tie_slide_stress | 169.9 → 169.1 | 0.996 |
| P/staff_gallery | 534.6 → 530.5 | 0.992 |
| V/da_shi_sui_xiong_kou | 1544.7 → 1465.7 | 0.949 |
| V/hanabi | 455.0 → 429.0 | 0.943 |
| V/tenshi_ni_fureta_yo | 1412.2 → 1356.0 | 0.960 |
| V/yuai | 1071.2 → 1038.8 | 0.970 |
| V/stay_with_me | 1461.9 → 1392.4 | 0.952 |
| **合计** | **7796.7 → 7533.7** | **0.966** |
| **V 合计** | **5945.1 → 5681.8** | **0.956** |

- base binary（含前序 V clean + stitch page 优化）：`93af32e9…`；A/B 优化 binary：
  `461c5905…`；随后 `dark_in_row` 等价整理后的最终 binary `648caba9…`，输出再次核对一致。
- `--until purify` 阶段内耗时；不与其他轮完整流水线 total 直接相加。按当前 purify 占比，
  整机收益约 1–2%。

## 验证

- 5 个 V 单元 `--until purify --dump --dump-level full`：da_shi 37/37、hanabi 13/13、
  tenshi 37/37、yuai 16/16、stay 27/27 文件数相同；除 `purify/report.json.duration_ms`
  外全部相同（含 page PNG 与 annotations/systems）。
- 10 个 write 成功单元 GP5 SHA-256 全部等于
  `build/tmp/perf_baseline_02e4661/gp5_hashes.json`。
- 8 个 C++ 套件全过；pytest 82 passed；health 7/7（含 px 门禁）；`check_format`、
  `git diff --check` 通过。`calibration_registry` 重建仅行号变化；px manifest 无新增条目
  （`dark_in_row` 复用既有 `image.at(x,y)<200` 规则）。
- 未重跑 C3/C4 assessment；未在 holdout/新数据上测；未改 public API/阈值/默认值。

## 下一步

- V stitch 中 `match_row_bands` 仍有一段收益空间，但本次后已不是整机最大头；
  下一轮优先看 `find_content_box`（约 921 ms，5 V 单元 + P）与 `detect_ui_mask`（约 582 ms），
  或 staff `preprocess` 的 accidental `prep+CC`（night：prep 78 + CC 127 ms/76 格）。
- P `deskew_estimate`/`geometry`/`resize` 约 1.2 s，收益大但语义风险较高，放后。
