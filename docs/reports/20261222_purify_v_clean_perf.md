# V 清理热路径：tint 首遍与 ink_bounds 扫描优化（2026-12-22）

对象：HEAD `a7d804a` 的 purify V 清理（`src/purify/video/**`）。基线见
[20261222_perf_baseline_02e4661.md](20261222_perf_baseline_02e4661.md)。

## 结论

- 11 单元、3 reps、base/优化交替、`--until purify` A/B：purify 合计
  **9,123.4 → 8,310.7 ms（−8.9%）**；5 个 V 单元合计 **7,240.4 → 6,411.8 ms（−11.4%）**；
  P 单元不走该路径，变化在噪声内（−1.3% ~ +5.3%）。
- 主要收益在 `wipe_tint_overlays`：V 合计 **1,324 → 781 ms（−41.0%）**；
  `ink_bounds`：**376 → 243 ms（−35.4%）**。V `v.prepare` 合计 3,061 → 2,387 ms（−22.0%）。
- 输出逐字节不变：5 个 V 单元 `--until purify --dump --dump-level full` 全部文件
  （含 page PNG）除 `purify/report.json.duration_ms` 外全部一致；10 个 write 成功单元
  GP5 SHA-256 与冻结基线一致。未改阈值/默认值/判定。

## Purify profile（11 单元，2 reps 中位，临时插桩，未提交）

`--until purify --no-review --json`，CLI `purify` 合计 **9,361 ms**：

- **V（7,192 ms）**：
  - `prepare_frames` 3,063 ms（`clean_frame_ui` 2,331，其中 **tint 1,324**、content_box 419、
    ink_bounds 376、whiten 116；`detect_ui_mask` 582；copy/downscale 150）
  - `stitch_video_frames` 2,244 ms；`append_stitched_pages` 770 ms；flow 其他约 54 ms
- **P（2,168 ms）**：`process_clean_page` 1,598（finalize 466，其中 content_box 466；
  deskew estimate 308、geometry 308、resize 290、orient 202），`apply_system_layout_to_page` 289。
- 另外共用 `finalize.content_box`（P+V）921 ms。
- tint 细分（V 合计）：pass1 1,262 ms、wipe 69 ms；无 blur/smoothed-hist（5 个 V 单元均非
  noisy 路径）。pass1 是单字节逐像素 max/min + 直方图 + candidate push_back。

## 实现

`src/purify/video/frame_cleanup.cpp`、新增 `src/purify/video/ink_bounds.cpp`：

1. **tint 首遍矢量化**：`cv::split` 三通道 → `cv::max`/`cv::min` → `cv::subtract` 得 chroma
   （与逐像素 max-min 完全相同的 8-bit 值）；`cv::calcHist` 得 chroma 直方图；噪声底 p25 与
   `noisy` 判定沿用原公式。非噪声页仍按行主序扫描 chroma 收集 `chroma>=kMinChroma` 的偏移，
   第二遍 wipe 逻辑不变。噪声页仍走原 5×5 blur + smoothed 判色路径（语义不变）。
2. **ink_bounds 去掉逐像素除法**：3 通道下
   `luma_rgb(p,3) < 210` 等价于 `299*R + 587*G + 114*B < 210000`；改用整数加权和判定，
   阈值与判定结果逐像素一致。1 通道/其他通道回退原实现。
3. **文件拆分**：`ink_bounds` 移至 `src/purify/video/ink_bounds.cpp`（69 行，登记 S 档）；
   `frame_cleanup.cpp` 494 → 459 行（不超过 500 行 M 档）。`tools/file_size_tiers.py` 已登记。
4. **px 清单随文件拆分迁移**：`frame_cleanup.cpp` 的两条 inline legacy（210 luma、row ink >2）
   迁到 `ink_bounds.cpp` 对应条目；值、owner、derivation、expiry 不变，legacy 计数仍 **58/58**；
   `calibration_registry` 重建仅行号变化。无新增/修改阈值。
5. 生产行数：`frame_cleanup.cpp` +35/−70；新增 `ink_bounds.cpp` 69 行；生产净变化约 +34 行
   （主要是拆文件后的 include/namespace 样板；实际逻辑未加复杂度）。

## A/B（11 单元，3 reps，交替顺序，`--until purify`）

| 单元 | base → opt (ms) | 比例 |
|---|---:|---:|
| P/kletka | 248.7 → 254.3 | 1.023 |
| P/night_dancer | 731.8 → 744.5 | 1.017 |
| P/old_man_and_sea | 160.0 → 159.8 | 0.999 |
| P/parade | 24.2 → 25.5 | 1.053 |
| P/slur_tie_slide_stress | 165.9 → 169.3 | 1.021 |
| P/staff_gallery | 552.4 → 545.5 | 0.987 |
| V/da_shi_sui_xiong_kou | 1859.8 → 1672.6 | 0.899 |
| V/hanabi | 531.8 → 489.2 | 0.920 |
| V/tenshi_ni_fureta_yo | 1674.6 → 1502.7 | 0.897 |
| V/yuai | 1380.2 → 1165.8 | 0.845 |
| V/stay_with_me | 1794.0 → 1581.5 | 0.882 |
| **合计** | **9123.4 → 8310.7** | **0.911** |
| **V 合计** | **7240.4 → 6411.8** | **0.886** |

- A/B binary：base `6ce8a2fe…`（由当前源码重建），优化 `91fb90c5…`（拆分/清单整理前；
  最终 `build/ninja/src/cli/aiaomr.exe` 逻辑相同，10/10 GP5 再核对一致）。
- 同一轮窗口内测得；`--until purify` 只跑 purify 路径，绝对 ms 与完整流水线不可直接相加。
  未单独重测完整 `--until write` 端到端收益；按 purify 在低负载窗口中约 30–39% 估算，整机
  收益约 1–3%，下一目标仍是 V stitch / content_box 与 P geometry/deskew。

## 验证

- 5 个 V 单元 `--until purify --dump --dump-level full`：base/优化全部文件数相同；
  da_shi 37/37、hanabi 13/13、tenshi 37/37、yuai 16/16、stay 27/27 中仅
  `purify/report.json` 不同，JSON 对比唯一差异字段为 `duration_ms`。
- 10 个 write 成功单元最终 binary 的 GP5 SHA-256 全部等于
  `build/tmp/perf_baseline_02e4661/gp5_hashes.json`。
- 8 个 C++ 套件全过：common 4/25、cli 28/500、measure 85/11879、skeleton 21/259、
  assemble 44/442、writers 21/212、purify 32/683、recognition 17/131；pytest 82 passed；
  health 7/7；`check_format`、`git diff --check` 通过。
- 未重跑 C3/C4 assessment；未在 holdout/新数据上测；未改 public API、阈值或默认值。

## 下一步

- V `stitch_video_frames` 2,244 ms（最大单项）、`finalize/content_box` 共用 921 ms、
  `detect_ui_mask` 582 ms；P `deskew_estimate`/`geometry`/`resize`/`layout` 合计约 1.2 s。
- 优先给 stitch 做子阶段拆分（match content/number、merge、page render）再选零语义优化；
  之后处理内容框重复 `to_gray`/投影和 staff `preprocess`（accidental）。
