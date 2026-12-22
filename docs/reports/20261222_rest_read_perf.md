# read_rests 性能优化：coverage 上界裁剪与精确复核（2026-12-22）

对象：HEAD `ed11eb8`（代码 `02e4661`）的 `read_rests`；冻结基线见
[20261222_perf_baseline_02e4661.md](20261222_perf_baseline_02e4661.md)。

## 结论

- 11 单元、3 reps、base/优化交替 A/B：`measure_rests_sum` 逐单元中位合计
  **16,463 → 7,447 ms（−54.8%）**；`measure` 阶段合计 **3,902 → 2,708 ms（−30.6%）**。
- 端到端 total 合计 **29,718 → 28,799 ms（−3.1%）**：低负载下 measure 只占总时长约 13%，
  且 measure 是并行阶段，worker-sum 降幅大于 wall 降幅；不把 −54.8% 外推为整机收益。
- 输出不变：10 个 write 成功单元 × 3 reps × 两种 binary **60/60 GP5 SHA-256 与冻结基线一致**；
  `stay_with_me` 的 395 个 measure dump 文件中 **394 个一致**，唯一差异是
  `purify/report.json.duration_ms`。8 个 C++ 测试套件、pytest 82、health 7/7 全过。
- 未改阈值、模板、NMS 顺序、score 公式；`kResponseMargin`（1e-4）沿用原值，仅源码行号变化，
  registry 已重建；无 px 规则变化、无新 threshold。

## Profile 依据

6 个代表单元（kletka、night_dancer、staff_gallery、da_shi、stay、tenshi）逐格临时插桩、
2 reps 中位（分析产物在 `build/tmp/rest_perf/`，未提交）：

- `read_rests` 合计 11,967 ms（占 `measure_rests_sum` 12,085 ms 的 99.0%）；
- 模板路径 9,038 ms（75.5%）：其中 **matchTemplate × 2 = 7,472 ms（62.4%）**；
  target prep 741（6.2%）、probe loop 293（2.4%）、verify 69（0.6%）、clone+erase 76（0.6%）；
- `make_ink_masks` 1,437 ms（12.0%，其中 hysteresis 972 ms）、`find_components` 768（6.4%）、
  `detect_rest_dots` 529（4.4%）、`to_gray` 136（1.1%）。
- 8.84M 个 (x,dy) probe 中仅 14,748 个通过 coverage 门、5,751 个通过原 near_gate 进入精确
  `score_at`；瓶颈是两遍全宽稠密响应，不是候选/verify 次数。
- coverage 上界可行性实验（`AIAOMR_REST_UB=1`）显示：用膨胀目标墨的积分图判定后，只有
  386,523/1,771,510 = 21.8% 的 x 列存在任一 dy 达 proposal coverage 门的可能
  （kletka 0.7%、night 6.7%、staff_gallery 5.3%、da_shi 45.7%、stay 33.5%、tenshi 26.3%）。

## 实现

`src/measure/staff/rest/rest_template_match.cpp`、`src/measure/internal/template_match.hpp`：

1. **去掉 explained 响应图**：只算 coverage；coverage 通过后由原精确 `score_at` 复算
   precision/score，再走原 gate。原 `near_gate` 多出的 precision/score 只是筛掉“coverage 过但
   最终不过”的候选；现在这些候选多做一次精确评分，判据与最终输出不变。
2. **coverage 上界裁剪**：`covered = Σ_{模板墨位置} dilated_target`，而模板框内全部膨胀目标墨
   之和 `box_sum >= covered`；若 `box_sum < (min_coverage - kResponseMargin) * template_ink`，
   该 (x,dy) 不可能通过 coverage 门（精确必要条件，非近似）。按 x 合并任一 dy 可行的列。
3. **区间响应**：只对可行 x 的连续区间调用 `matchTemplate`；相邻可行列 gap ≤ 模板宽时合并以减少
   调用次数，多算的列在探测阶段按 `possible_x` 跳过。上界积分图为 `CV_32S`。
4. **8U 0/1 相关**：`matchTemplate(TM_CCORR)` 输入由 float 0/1 改为 `CV_8U` 0/1，结果仍为
   精确整数计数（已核对与原 float 路径逐值相同）。
5. 删除已不再使用的内部 `RestResponse` / `build_rest_response`（仅原 `scan_line` 使用）；
   `PreparedTemplate` / `PreparedTarget` 为文件内 helper。

生产净行数（`src` 非测试）：`+107 / −108 = −1` 行（header −17，cpp +16 净）。

## A/B 结果

命令：`tools` 外临时脚本 `build/tmp/rest_opt/ab_units.ps1`；11 个 dev 单元；每个单元每次
`--until write --no-review --json`（`stay_with_me` 沿用 `--until measure`），共 3 reps，
base/优化交替顺序；中位数：

| 单元 | measure base→opt (ms) | 比例 | rests base→opt (ms) | 比例 |
|---|---:|---:|---:|---:|
| P/kletka | 274.9 → 135.5 | 0.493 | 1108.1 → 258.4 | 0.233 |
| P/night_dancer | 729.8 → 477.6 | 0.654 | 3277.2 → 1363.3 | 0.416 |
| P/old_man_and_sea | 149.0 → 100.5 | 0.674 | 540.2 → 182.1 | 0.337 |
| P/parade | 9.2 → 6.4 | 0.696 | 31.1 → 22.5 | 0.723 |
| P/slur_tie_slide_stress | 208.0 → 122.4 | 0.588 | 850.8 → 260.7 | 0.306 |
| P/staff_gallery | 669.4 → 413.5 | 0.618 | 2955.7 → 1036.8 | 0.351 |
| V/da_shi_sui_xiong_kou | 764.1 → 601.2 | 0.787 | 2639.4 → 1401.5 | 0.531 |
| V/hanabi | 147.2 → 110.7 | 0.752 | 658.6 → 357.7 | 0.543 |
| V/tenshi_ni_fureta_yo | 320.0 → 230.6 | 0.721 | 1565.3 → 743.9 | 0.475 |
| V/yuai | 211.2 → 164.9 | 0.781 | 966.4 → 551.7 | 0.571 |
| V/stay_with_me | 419.0 → 345.0 | 0.823 | 1870.1 → 1268.2 | 0.678 |
| **合计** | **3901.8 → 2708.3** | **0.694** | **16462.9 → 7446.8** | **0.452** |

- baseline binary 由同一 `02e4661` 源码重建：`f013f9d2…`；优化 binary（A/B 用）：
  `20dcfe9d…`；清理死字段后的最终 binary：`55a87788…`（逻辑相同，10/10 GP5 再核对一致）。
- 端到端 total 中位合计 29,718 → 28,799 ms（−3.1%）；低负载下其余阶段占主导，见结论。
- 说明：冻结基线报告在更高争用下测得；本次 A/B 使用交替顺序与同窗口重建的 base binary，
  只比较同轮 base/优化比值与中位 ms，不把不同轮绝对值直接对比。

## 正确性 / 验证

- 10 个 write 成功单元 × 3 reps × base/opt：60/60 GP5 SHA-256 等于
  `build/tmp/perf_baseline_02e4661/gp5_hashes.json`。
- `stay_with_me` 的 `--until measure --dump --dump-level json` base/opt：
  395 个文件，394 个逐字节一致；仅 `purify/report.json` 的 `duration_ms` 不同。
- 8 个 C++ 套件：common 4/25、cli 28/500、measure 85/11879、skeleton 21/259、
  assemble 44/442、writers 21/212、purify 32/683、recognition 17/131，全部通过。
- pytest：82 passed；health：7/7；`check_format` 通过；`git diff --check` 通过。
- 未重跑 C3/C4 assessment（本轮是 perf + 11 dev 单元等价性验证）；未在 holdout/新数据上测；
  未改 public API、阈值、默认值或 writer。

## 下一步

- 本轮只动了 `read_rests`；低负载端到端收益 3.1%，继续看 purify（26.0%）与 staff（21.4%）。
- 下一步先做 purify 当前子阶段 profile（`prepare_frames`/stitch、input scale、P geometry/deskew、
  finalize/layout），再决定零语义优化；staff 优先拆 `preprocess` 中的 accidental glyph 成本。
