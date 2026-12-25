# V 系统带拼接：页图原地追加与无用页 mask 跳过（2026-12-22）

对象：HEAD `14f0255` 后的 V 拼接页渲染（`src/purify/stitch/system/**`）。前序 V 清理优化见
[20261222_purify_v_clean_perf.md](20261222_purify_v_clean_perf.md)。

## 结论

- 11 单元、3 reps、base/优化交替、`--until purify` A/B：V 单元 purify 合计
  **5,888.6 → 5,602.8 ms（−4.9%）**；全部 11 单元 **7,661.4 → 7,370.8 ms（−3.8%）**。
  P 单元不走该路径，变化在噪声内；本次只改 V 系统带拼接页渲染。
- 5 个 V 单元 `--until purify --dump --dump-level full`：base/优化全部文件（含 page PNG）
  除 `purify/report.json.duration_ms` 外逐字节一致；10 个 write 成功单元 GP5 SHA-256 全部
  等于冻结基线。未改阈值/默认值/判定。
- 收益来源：默认 `keep_page_mask=false` 时，页 mask 在 `finalize_page` 会立即丢弃；本次让
  拼接页不再为它逐带分配、合并、拷贝，也不在 `compose_band` 裁/拼 band mask。页图由“每条带
  新建整页 + 拷贝旧页 + 拷贝新带”改为在页尾 `resize` 追加（仅 `keep_page_mask=true` 仍保留
  原 mask 路径；宽度变化时保留旧拷贝 fallback）。

## Stitch 子阶段 profile（5 个 V 单元，1 rep，临时插桩，未提交）

`--until purify`；`stitch_video_frames` 内：

| 子项 | 合计 ms | 备注 |
|---|---:|---|
| `match_row_bands` | 944.7 | 含在 build_sequence/dedupe_sequence；n=415 |
| `build_sequence` | 825.7 | 内含 match_row_bands |
| `render_pages` | 532.7 | 内含 place/compose |
| `place_band` | 359.6 | 逐带页图/页 mask 拼接 |
| `extract_bands` | 314.9 | 每帧系统带检测 |
| `compose_band` | 172.6 | 裁带/合并带/带 mask |
| `dedupe_sequence` | 183.9 | 含号行/内容 NCC |
| `align_band_shift` | 33.0 | 3 次（tenshi） |
| `plan_frame_merge` | 15.4 | 仅 stay/yuai 触发 |

`place_band` + `compose_band` 约 532 ms（5 单元合计），是本次可无行为变化削减的项；更大的
剩余项是 `match_row_bands`（约 945 ms，内容/号行 NCC），留待后续单独评估。

## 实现

`src/purify/stitch/system.cpp`、`src/purify/stitch/system/pages.cpp`、
`src/purify/stitch/system/band.cpp`：

1. `stitch_systems_ordered` 初始化与 `flush_stitch_page`：只有 `options.keep_page_mask` 为真时
   才创建/补齐页 mask；默认 false 时页 mask 保持空，后续 `split_by_seams`/`finalize_page`
   本就支持空 mask。
2. `compose_band`：`keep_page_mask=false` 时跳过 `crop_band_mask`、`prefix_mask` 与合并 mask
   的构造；图像裁带/合并逻辑不变。
3. `place_band_on_page`：`keep_page_mask=false` 时跳过逐带 `make_mask` 与旧 mask 行拷贝；
   页图在 `old_height==0 || width==band_width` 时直接 `pixels.resize(new_bytes, 255)` 在尾部
   追加，随后只拷贝新带行；`gap` 由 `resize` 填充 255（与旧实现新建整页填 255 相同）。
   宽度变化等异常路径仍走原来的整页 `Image` 重建，行为不变。
4. 生产净行数：`git diff --numstat`：`system.cpp +3/−1`、`band.cpp +69/−44`、
   `pages.cpp +2/−2`，合计 **+74/−47（净 +27 行）**；无新文件、无阈值改动。
5. `calibration_registry` 重建仅更新被移动的 sample 行号（79→81）。

## A/B 结果（11 单元，3 reps，交替顺序，`--until purify`）

| 单元 | base → opt (ms) | 比例 |
|---|---:|---:|
| P/kletka | 236.3 → 235.1 | 0.995 |
| P/night_dancer | 681.5 → 686.1 | 1.007 |
| P/old_man_and_sea | 159.6 → 151.6 | 0.950 |
| P/parade | 24.2 → 24.4 | 1.006 |
| P/slur_tie_slide_stress | 159.8 → 160.3 | 1.003 |
| P/staff_gallery | 511.4 → 510.4 | 0.998 |
| V/da_shi_sui_xiong_kou | 1559.3 → 1474.6 | 0.946 |
| V/hanabi | 447.4 → 427.4 | 0.955 |
| V/tenshi_ni_fureta_yo | 1388.7 → 1349.0 | 0.971 |
| V/yuai | 1029.2 → 967.2 | 0.940 |
| V/stay_with_me | 1463.9 → 1384.5 | 0.946 |
| **合计** | **7661.4 → 7370.8** | **0.962** |
| **V 合计** | **5888.6 → 5602.8** | **0.951** |

- base binary：`5f24c94b…`（含前序 tint/ink 优化）；优化 binary：`93af32e9…`。
- 该 A/B 为 `--until purify` 的 purify 阶段内耗时；不与其他轮次的完整流水线 total 直接相加。
  按当前 purify 占比，整机收益约 1–2%。

## 验证

- 5 个 V 单元 `--until purify --dump --dump-level full`：da_shi 37/37、hanabi 13/13、
  tenshi 37/37、yuai 16/16、stay 27/27 文件数相同；除 `purify/report.json` 的
  `duration_ms` 外全部相同（含 page PNG 与 annotations/systems）。
- 10 个 write 成功单元 GP5 SHA-256 全部等于
  `build/tmp/perf_baseline_02e4661/gp5_hashes.json`。
- 8 个 C++ 套件全过；pytest 82 passed；health 7/7；`check_format`、`git diff --check` 通过。
- 未重跑 C3/C4 assessment；未在 holdout/新数据上测；未改 public API/阈值/默认值。

## 下一步

- V `match_row_bands`：约 945 ms（5 V 单元合计），需决定是否做行统计缓存/内容 NCC
  的精确加速；先验证重复 pair 比例与行统计预计算可行性。
- `detect_ui_mask` 582 ms、`find_content_box` 921 ms 与 P geometry/deskew 约 1.2 s 仍在清单上。
- staff `preprocess` 临时 profile（6 单元）：accidental `prep+CC` 是最大块
  （例如 night 76 格：prep 78 + CC 127 ms，而 3 模板 loop 仅约 17 ms；masks 131、float 90、gray 24 ms），
  后续优先去掉 `glyph_ink_without_staff_lines` 内部与显式 thickness 的重复测量并优化 CC 输入。
