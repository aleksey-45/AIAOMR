# C3 pilot 输出摘要（自动生成）

本文件由 `tools/assessment/protocols/report.py` 从同目录结果 JSON 渲染；解读、范围与未执行项见 `README.md`。

## 0. 环境与身份

- exe：`build/ninja/src/cli/aiaomr.exe` sha256=`5e53c68b952bd758…` mtime=2026-12-16T00:19:30 size=3122688
- git HEAD：`942954197e7b`；工作树 dirty=True（含本任务新增脚本/文档与其它 agent WIP；实测以 exe sha 为准）
- 库：{'numpy': '2.2.6', 'pil': '12.3.0', 'python': '3.10.11'}；seed=20261214
- 门槛 `assessment/thresholds.toml` sha256=`661a2e0d325ffdd3…`（只读，未修改）

## 1. Baseline（当前 exe 实测，单跑；deterministic 未跑）

| unit | split | pages | measures | exit | measure gate | TP | FP | FN | tab F1 | fabrication | coverage | rest glyph F1 | rest cell exact | staff | head | hollow | audit unexplained | audit explained |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| kletka | dev | 3 | 65 | 0 | pass | 479 | 0 | 0 | 1.000 | 0 | 1.000 | 1.000 | 1.000 | pass | 480/480 | 1/1 | 0.0015 | 0.9985 |
| night_dancer | dev | 4 | 81 | 0 | pass | 346 | 0 | 0 | 1.000 | 0 | 1.000 | 1.000 | 1.000 | pass | 352/352 | 5/5 | 0.0173 | 0.9827 |
| old_man_and_sea | dev | 1 | 58 | 0 | pass | 111 | 0 | 0 | 1.000 | 0 | 1.000 | 1.000 | 1.000 | pass | 111/111 | 0/0 | 0.0084 | 0.9916 |
| staff_gallery | dev | 3 | 88 | 0 | n/a | — | — | — | — | — | — | — | — | pass | 648/648 | 24/24 | 0.0381 | 0.9619 |
| hanabi | dev | 4 | 69 | 0 | pass | 247 | 0 | 0 | 1.000 | 0 | 1.000 | 1.000 | 1.000 | pass | 303/303 | 19/19 | 0.2843 | 0.7157 |

> baseline 单跑未启 deterministic 门（报 pending）；`content_status` 忽略 deterministic，其余 gate 与 assessment 同口径。

### 1.1 Holdout（最小 truth，单独报告；无可用 accuracy 门）

| unit | pages | exit | audit truth skipped | audit skip reason | audit unexplained | audit explained | stitch truth | stitch comparable | raw row P | raw row R | raw row F1 | unique rows act/exp |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | 17 | 0 | yes | audit_candidates_removed | 0.1084 | 0.8916 | yes | no | 1.000 | 0.067 | 0.125 | 45/45 |
| stay_with_me | 12 | 0 | yes | audit_candidates_removed | 0.0611 | 0.9389 | — | — | — | — | — | —/— |
| yuai | 7 | 0 | yes | audit_candidates_removed | 0.0739 | 0.9261 | — | — | — | — | — | —/— |

> `audit_truth` 在当前 harness 中一律 skipped（P2-8 起 candidate pipeline 删除），normalized 指标只来自当前 C++ audit.summary。`da_shi` 的 stitch truth 为旧 `V_row` 标注，当前 manifest 为 `ordered_sequence`（A1 后页序拼接），因此 raw row 指标只作原始记录、**不作准确率**；其余 holdout 无 stitch truth。

## 2. 扰动/OOD（固定种子；输入由 assessment 原图派生到 build/tmp/c3）

- 记录数：52；单元：['kletka', 'night_dancer', 'old_man_and_sea']；条件数：20
- **partial pilot**：pilot 按 lead 收尾要求停止继续扩量；仅保留已完成 record；未执行单元/条件见 `manifest.json.coverage` 与 README；未跑单元在矩阵中显示 `not_run`（≠ CRASH）。
- 崩溃/非零退出：6；门失败（非崩溃）：3
- 与 baseline.json 的 baseline 条件对拍：consistent=True；compared=['kletka', 'night_dancer', 'old_man_and_sea']；mismatches=[]
- exe 运行前后一致：True；exe sha256=`5e53c68b952bd758…`

### 2.1 崩溃/非零退出清单（单元×条件；CLI 失败、无完整 dump）

| unit | condition | reasons | stderr tail（最后一条非 hint） |
|---|---|---|---|
| kletka | rotate_p2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |
| kletka | rotate_m2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |
| night_dancer | rotate_p2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |
| night_dancer | rotate_m2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |
| old_man_and_sea | rotate_p2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |
| old_man_and_sea | rotate_m2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_PURIFY_FAILED: p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/multi-scale retry; page kept unscaled would be unsafe, aborting P page |

### 2.2 门失败（未崩溃但 measure/staff 门未过）

| unit | condition | reasons |
|---|---|---|
| kletka | scale_140 | measure_gate: rest_glyph_f1,rest_cell_exact |
| kletka | contrast_p10 | measure_gate: fabrication,measure_coverage,rest_glyph_f1,rest_cell_exact,rest_coverage |
| kletka | screenshot_070_q70 | measure_gate: fabrication,measure_coverage,rest_glyph_f1,rest_cell_exact,rest_coverage |

### 2.3 dev measure 单元 × 条件（TAB note F1 / 门状态）

| condition | kletka | night_dancer | old_man_and_sea | mean F1 |
|---|---|---|---|---|
| baseline | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_070 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_085 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_115 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_140 | 1.000 fail | 1.000 pass | 1.000 pass | 1.000 |
| rotate_p2deg | CRASH | CRASH | CRASH | — |
| rotate_m2deg | CRASH | CRASH | CRASH | — |
| brightness_m10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| brightness_p10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| contrast_m10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| contrast_p10 | 0.963 fail | 1.000 pass | 1.000 pass | 0.988 |
| noise_sigma8 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| noise_sigma15 | 1.000 pass | 1.000 pass | not_run | 1.000 |
| crop_in_2px | 1.000 pass | 1.000 pass | not_run | 1.000 |
| crop_out_2px | 1.000 pass | 1.000 pass | not_run | 1.000 |
| shift_x_p8 | 1.000 pass | 1.000 pass | not_run | 1.000 |
| shift_y_p8 | 1.000 pass | 1.000 pass | not_run | 1.000 |
| jpeg_q80 | 1.000 pass | 1.000 pass | not_run | 1.000 |
| jpeg_q50 | 1.000 pass | 1.000 pass | not_run | 1.000 |
| screenshot_070_q70 | 0.963 fail | 1.000 pass | not_run | 0.982 |

## 3. LOO（逐曲贡献 + 逐曲最优 vs 全局最优）

### 3.1 TAB note 微平均 LOO（`tab_note_f1`；expected 范围 ∩ 非冲突格）

| unit | TP | FP | FN | P | R | F1 | LOO F1 | contribution=global−LOO | TP share | FP share | FN share |
|---|---|---|---|---|---|---|---|---|---|---|---|
| kletka | 479 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 0.000 | 40.5% | — | — |
| night_dancer | 346 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 0.000 | 29.2% | — | — |
| old_man_and_sea | 111 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 0.000 | 9.4% | — | — |
| hanabi | 247 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 0.000 | 20.9% | — | — |

- global micro：P=1.000 R=1.000 F1=1.000；macro mean F1=1.000

### 3.2 staff truth 微平均 LOO（head/hollow/counts/accidentals）

| unit | head matched/expected | head recall | LOO recall | contribution | head extra | hollow | counts mismatch bars | accidental failed |
|---|---|---|---|---|---|---|---|---|
| kletka | 480/480 | 1.000 | 1.000 | 0.000 | 0 | 1/1 | 0 | 0 |
| night_dancer | 352/352 | 1.000 | 1.000 | 0.000 | 0 | 5/5 | 0 | 0 |
| old_man_and_sea | 111/111 | 1.000 | 1.000 | 0.000 | 0 | 0/0 | 0 | 0 |
| staff_gallery | 648/648 | 1.000 | 1.000 | 0.000 | 0 | 24/24 | 0 | 0 |
| hanabi | 303/303 | 1.000 | 1.000 | 0.000 | 0 | 19/19 | 0 | 0 |

### 3.3 baseline 门槛乘数选择（全部门槛同时 ×k）

| multiplier | pass count / units |
|---|---|
| 0.90 | 4/4 |
| 0.95 | 4/4 |
| 1.00 | 4/4 |
| 1.05 | 0/4 |
| 1.10 | 0/4 |

- global optimum：k=1.0，pass=4，passing=['hanabi', 'kletka', 'night_dancer', 'old_man_and_sea']
- 逐曲最优≠全局最优的单元：无

| held-out | LOO selected k | LOO pass | oracle k | oracle pass | global k | global pass on held-out | selection regret |
|---|---|---|---|---|---|---|---|
| hanabi | 1.0 | yes | 1.000 | yes | 1.0 | yes | 0 |
| kletka | 1.0 | yes | 1.000 | yes | 1.0 | yes | 0 |
| night_dancer | 1.0 | yes | 1.000 | yes | 1.0 | yes | 0 |
| old_man_and_sea | 1.0 | yes | 1.000 | yes | 1.0 | yes | 0 |

### 3.4 扰动稳健性 LOO（不含 baseline 条件）

| unit | conditions | measured | crash/unmeasured | gate failures | mean F1 | min F1 | mean fabrication | max fabrication | mean coverage | mean audit unexplained | max audit unexplained |
|---|---|---|---|---|---|---|---|---|---|---|---|
| kletka | 19 | 17 | 2 | 3 | 0.996 | 0.963 | 0.235 | 2 | 0.987 | 0.0041 | 0.0180 |
| night_dancer | 19 | 17 | 2 | 0 | 1.000 | 1.000 | 0.000 | 0 | 1.000 | 0.0196 | 0.0357 |
| old_man_and_sea | 11 | 9 | 2 | 0 | 1.000 | 1.000 | 0.000 | 0 | 1.000 | 0.0106 | 0.0124 |

- micro mean F1=0.998；macro mean F1=0.999；contribution=global−LOO（按记录/按单元）。

| held-out | LOO micro mean F1 | micro contribution | LOO macro mean F1 | macro contribution |
|---|---|---|---|---|
| kletka | 1.000 | -0.002 | 1.000 | -0.001 |
| night_dancer | 0.997 | 0.001 | 0.998 | 0.001 |
| old_man_and_sea | 0.998 | 0.000 | 0.998 | 0.001 |

### 3.5 扰动条件下的门槛乘数选择（含 baseline 条件；崩溃/缺 dump=不通过）

| multiplier | passed/records | pass rate (all) | pass rate (measured) |
|---|---|---|---|
| 0.90 | 43/52 | 82.7% | 93.5% |
| 0.95 | 43/52 | 82.7% | 93.5% |
| 1.00 | 43/52 | 82.7% | 93.5% |
| 1.05 | 0/52 | 0.0% | 0.0% |
| 1.10 | 0/52 | 0.0% | 0.0% |

- global optimum：k=1.0，pass_rate_all=82.7%
- 逐曲最优≠全局最优的单元：无

| unit | records | measured | crash/unmeasured | rate@0.90 | rate@0.95 | rate@1.00 | rate@1.05 | rate@1.10 | oracle k | oracle rate |
|---|---|---|---|---|---|---|---|---|---|---|
| kletka | 20 | 18 | 2 | 75.0% | 75.0% | 75.0% | 0.0% | 0.0% | 1.0 | 75.0% |
| night_dancer | 20 | 18 | 2 | 90.0% | 90.0% | 90.0% | 0.0% | 0.0% | 1.0 | 90.0% |
| old_man_and_sea | 12 | 10 | 2 | 83.3% | 83.3% | 83.3% | 0.0% | 0.0% | 1.0 | 83.3% |

| held-out | LOO selected k | LOO pass rate | oracle k | oracle rate | global k | global rate on held-out | regret |
|---|---|---|---|---|---|---|---|
| kletka | 1.0 | 75.0% | 1.0 | 75.0% | 1.0 | 75.0% | 0.000 |
| night_dancer | 1.0 | 90.0% | 1.0 | 90.0% | 1.0 | 90.0% | 0.000 |
| old_man_and_sea | 1.0 | 83.3% | 1.0 | 83.3% | 1.0 | 83.3% | 0.000 |

## 4. 敏感性（门槛 ±5%/±10%；只读，不改 thresholds.toml）

- 乘数 1.00 自检（合成门 vs content_status）：True；mismatches=[]

| gate | threshold | dir | zero | t@0.90 | t@0.95 | t@1.00 | t@1.05 | t@1.10 | baseline pass count | perturb passed/measured |
|---|---|---|---|---|---|---|---|---|---|---|
| fabrication | 0 | le | yes | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:44/46 / 0.95:44/46 / 1.00:44/46 / 1.05:44/46 / 1.10:44/46 |
| measure_coverage | 1.0000 | ge | no | 0.9000 | 0.9500 | 1.0000 | 1.0500 | 1.1000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:0 / 1.10:0 | 0.90:44/46 / 0.95:44/46 / 1.00:44/46 / 1.05:0/46 / 1.10:0/46 |
| rest_abstain_rate | 0.0500 | le | no | 0.0450 | 0.0475 | 0.0500 | 0.0525 | 0.0550 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:46/46 / 0.95:46/46 / 1.00:46/46 / 1.05:46/46 / 1.10:46/46 |
| rest_cell_exact | 0.9000 | ge | no | 0.8100 | 0.8550 | 0.9000 | 0.9450 | 0.9900 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:43/46 / 0.95:43/46 / 1.00:43/46 / 1.05:43/46 / 1.10:43/46 |
| rest_coverage | 1.0000 | ge | no | 0.9000 | 0.9500 | 1.0000 | 1.0500 | 1.1000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:0 / 1.10:0 | 0.90:44/46 / 0.95:44/46 / 1.00:44/46 / 1.05:0/46 / 1.10:0/46 |
| rest_fabrication | 0 | le | yes | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:46/46 / 0.95:46/46 / 1.00:46/46 / 1.05:46/46 / 1.10:46/46 |
| rest_glyph_f1 | 0.9500 | ge | no | 0.8550 | 0.9025 | 0.9500 | 0.9975 | 1.0450 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:0 | 0.90:43/46 / 0.95:43/46 / 1.00:43/46 / 1.05:43/46 / 1.10:0/46 |
| rest_tab_clear | 0 | le | yes | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:46/46 / 0.95:46/46 / 1.00:46/46 / 1.05:46/46 / 1.10:46/46 |
| tab_note_f1 | 0.9500 | ge | no | 0.8550 | 0.9025 | 0.9500 | 0.9975 | 1.0450 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:0 | 0.90:46/46 / 0.95:46/46 / 1.00:46/46 / 1.05:44/46 / 1.10:0/46 |
| whole_half_confusion | 0 | le | yes | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.0000 | 0.90:4 / 0.95:4 / 1.00:4 / 1.05:4 / 1.10:4 | 0.90:46/46 / 0.95:46/46 / 1.00:46/46 / 1.05:46/46 / 1.10:46/46 |

> zero 门乘任何 k 仍为 0（零容差），曲面平直属于定义而非过拟合信号；`—` 表示无该门测量值（如 staff_gallery 无 measure truth、崩溃记录）。

### 4.1 算法阈值静态清单（未测决策影响）

- status=listed_not_measured；当前 dump 不含可重判的候选级 score/decision（B6 decision trace 未进入本次 exe）；task-46 禁止改生产阈值/重建，因此只给 ±5%/±10% 数值清单，决策影响未测量，不能据此声称尖峰/平台

| rule_id | const | source | value | ×0.95 | ×0.90 | ×1.05 | ×1.10 | decision impact |
|---|---|---|---|---|---|---|---|---|
| head.solid_ncc_min | kSolidNccMin | src/measure/staff/head/internal.hpp | 0.7200 | 0.6840 | 0.6480 | 0.7560 | 0.7920 | not_measured |
| head.hollow_ncc_min | kHollowNccMin | src/measure/staff/head/internal.hpp | 0.5500 | 0.5225 | 0.4950 | 0.5775 | 0.6050 | not_measured |
| head.solid_wz_min | kSolidHeadWzMin | src/measure/staff/head/internal.hpp | 0.6800 | 0.6460 | 0.6120 | 0.7140 | 0.7480 | not_measured |
| head.whole_note_wz_min | kWholeNoteWzMin | src/measure/staff/head/internal.hpp | 0.5200 | 0.4940 | 0.4680 | 0.5460 | 0.5720 | not_measured |
| head.solid_rescue_ncc_min | kSolidRescueNccMin | src/measure/staff/head/internal.hpp | 0.5800 | 0.5510 | 0.5220 | 0.6090 | 0.6380 | not_measured |
| head.solid_interior_ink_min | kSolidInteriorInkMin | src/measure/staff/head/internal.hpp | 0.8500 | 0.8075 | 0.7650 | 0.8925 | 0.9350 | not_measured |
| head.hollow_geometry_rescue_ncc_min | kHollowGeometryRescueNccMin | src/measure/staff/head/internal.hpp | 0.4000 | 0.3800 | 0.3600 | 0.4200 | 0.4400 | not_measured |
| head.off_staff_interior_ink_min | kOffStaffInteriorInkMin | src/measure/staff/head/internal.hpp | 0.8600 | 0.8170 | 0.7740 | 0.9030 | 0.9460 | not_measured |
| head.solid_rescue_ring_white_min | kSolidRescueRingWhiteMin | src/measure/staff/head/internal.hpp | 0.3000 | 0.2850 | 0.2700 | 0.3150 | 0.3300 | not_measured |
| head.solid_rescue_ring_horizontal_white_min | kSolidRescueRingHorizontalWhiteMin | src/measure/staff/head/internal.hpp | 0.7000 | 0.6650 | 0.6300 | 0.7350 | 0.7700 | not_measured |
| rest.rescue_wz_min | kRestRescueWzMin | src/measure/staff/rest/rest_template_match.cpp | 0.8200 | 0.7790 | 0.7380 | 0.8610 | 0.9020 | not_measured |

## 5. 消融（rescue/规则；不编造）

- status=unavailable；executed=False；trace present=False
- trace files=[]；trace keys=[]
- 原因：本次 exe 的 dump 未出现 decision_trace/rule_id/rescue_kind；B6 task-48 的 trace 尚未进入构建（exe 为 HEAD 9429541 构建，工作树 WIP 未编入）。无可归属到规则的 accept→reject/TP/FP/FN 与每页预算，未编造；仅记录 dump 中真实存在的 da_shi notehead_score rescue 标记（38 个，无 staff truth）与 rest_ablation 字符串。

### 5.1 现有 dump 中可观测的 rescue 标记（仅 da_shi）

| unit | notehead_score evidence | cells | pages | has staff truth | note |
|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | 38 | 30 | 0,1,2,3,4,5,6,7,8,12 | no | heads.cpp 只对 candidate.rescued 写 notehead_score(raw/wz)；无逐规则 rule_id，不能据此拆 solid/hollow/WZ 各条 rescue |

- rest_ablation：{'reason': 'C++ 只跑单一 rest 版本；rests.json 无 annotation variant（A0/A1 对照不存在）', 'status': 'unavailable', 'values': {'hanabi': 'unavailable (template matcher is no-op)', 'kletka': 'unavailable (template matcher is no-op)', 'night_dancer': 'unavailable (template matcher is no-op)', 'old_man_and_sea': 'unavailable (template matcher is no-op)'}}
- accept→reject TP/FP/FN：trace 条目缺少 truth∈{tp,fp,fn} 与 accepted:bool，无法计算 accept→reject 的 TP/FP/FN；不编造
- future trace 合同：{'accepted_trace_shapes': ['list[dict] / {entries|decisions|events:[dict]} 条目含 rule_id、page、cell、passed|accepted|hit|rescue、score、threshold、reason、budget_per_page；', '{rules:[{rule_id, target, attempts, hits, pages, cells, budget_per_page}]} 可直接作为规则命中表；', '若条目含 truth∈{tp,fp,fn} 且 accepted:bool（rescue 布尔），才计算 accept→reject 的 TP/FP/FN 前后变化。'], 'usage': '.\\.venv\\Scripts\\python.exe tools/assessment/protocols/ablation.py --baseline <baseline.json> --out-root build/tmp/c3/pilot --trace <decision_trace.json> --result ablation.json'}

### 5.2 B6 trace 消融复跑（新 exe；旧 pilot 的 `ablation.json` 保留）

- status=executed；executed=True；exe sha256=`f5e5b3832d459901…`；baseline=`docs/archive/review/20261214_audit_evidence/calibration/baseline_b6.json` sha256=`1f0ab8de7d34be4c…`
- 单元：hanabi, kletka, night_dancer, staff_gallery；trace files=8；rule_ids=8；trace entries=7346
- 口径：`hits = passed 且 accepted`（与 `measure_trace` 同口径）；`passed` 但未保留的候选见 JSON `passed_not_accepted`。

| unit | split | staff truth | trace entries | hits | rules | pages | rescue att/hit | override att/hit | gate att/hit |
|---|---|---|---|---|---|---|---|---|---|
| hanabi | dev | yes | 1743 | 14 | 5 | 4 | 1729/0 | 14/14 | 0/0 |
| kletka | dev | yes | 241 | 0 | 3 | 3 | 241/0 | 0/0 | 0/0 |
| night_dancer | dev | yes | 2981 | 36 | 5 | 4 | 2945/0 | 36/36 | 0/0 |
| staff_gallery | dev | yes | 2381 | 108 | 8 | 3 | 2251/0 | 70/70 | 60/38 |

| rule_id | scope | target | kind | attempts | passed | accepted | hits | hit rate | pages | hit pages | budget | score range | threshold | top reason |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| head.override.offstaff_tolerance | head | notehead.filled | override | 120 | 120 | 120 | 120 | 1.000 | 4 | 4 | not_declared | 0.780–0.886 | 0.7800 | offstaff_tolerance_expanded |
| head.rescue.hollow_aspect | head | notehead.hollow_small | rescue | 5 | 0 | 0 | 0 | 0.000 | 1 | 0 | not_declared | 1.057–1.151 | 1.2000 | measured_aspect_out_of_range |
| head.rescue.hollow_gate | head | notehead.hollow_small | rescue | 5 | 5 | 0 | 0 | 0.000 | 1 | 0 | not_declared | 0.501–0.543 | 0.4000 | hollow_geometry_rescue_candidate;candidate_not_retained |
| head.rescue.solid_interior | head | notehead.filled | rescue | 2310 | 38 | 0 | 0 | 0.000 | 4 | 0 | not_declared | 0.548–1.000 | 0.8500 | raw_below_interior_rescue_floor |
| head.rescue.solid_offstaff | head | notehead.filled | rescue | 656 | 9 | 0 | 0 | 0.000 | 4 | 0 | not_declared | 0.555–1.000 | 0.8600 | interior_ink_below_threshold |
| head.rescue.solid_wzncc | head | notehead.filled | rescue | 2310 | 0 | 0 | 0 | 0.000 | 4 | 0 | not_declared | 0.179–0.656 | 0.5000–0.6800 (61 values) | wzncc_below_threshold |
| rest.rescue.template_wzncc | rest | rest.8th | rescue | 1880 | 0 | 0 | 0 | 0.000 | 4 | 0 | not_declared | -0.074–0.662 | 0.8200 | wzncc_below_threshold |
| rest.template.extra_hook_gate | rest | rest.multi_hook | gate | 60 | 38 | 38 | 38 | 0.633 | 2 | 2 | not_declared | 0.349–0.860 | 0.8000 | extra_hook_gate_passed |

逐页 attempts/hits（page 由 `skeleton.measures[].page` 回填；B6 无显式每页预算）：

| unit | page | attempts | hits | rescue att/hit | override att/hit | gate att/hit |
|---|---|---|---|---|---|---|
| hanabi | 0 | 247 | 5 | 242/0 | 5/5 | 0/0 |
| hanabi | 1 | 1110 | 2 | 1108/0 | 2/2 | 0/0 |
| hanabi | 2 | 364 | 7 | 357/0 | 7/7 | 0/0 |
| hanabi | 3 | 22 | 0 | 22/0 | 0/0 | 0/0 |
| kletka | 0 | 83 | 0 | 83/0 | 0/0 | 0/0 |
| kletka | 1 | 138 | 0 | 138/0 | 0/0 | 0/0 |
| kletka | 2 | 20 | 0 | 20/0 | 0/0 | 0/0 |
| night_dancer | 0 | 553 | 3 | 550/0 | 3/3 | 0/0 |
| night_dancer | 1 | 838 | 12 | 826/0 | 12/12 | 0/0 |
| night_dancer | 2 | 392 | 11 | 381/0 | 11/11 | 0/0 |
| night_dancer | 3 | 1198 | 10 | 1188/0 | 10/10 | 0/0 |
| staff_gallery | 0 | 730 | 31 | 687/0 | 5/5 | 38/26 |
| staff_gallery | 1 | 992 | 43 | 939/0 | 31/31 | 22/12 |
| staff_gallery | 2 | 659 | 34 | 625/0 | 34/34 | 0/0 |

- accept→reject TP/FP/FN：executed=False；trace 条目缺少逐候选 truth∈{tp,fp,fn} 标签（B6 trace 只有 rule_id/passed/accepted/score/threshold/reason，不携带 correctness label，C6 calibration 同为 N/A）；无法计算 accept→reject 的 TP/FP/FN；不编造。已实测的 accepted 数见 rules/passed_not_accepted，仅表示规则命中量。
- 每页预算：budget_status=not_declared；B6 trace 无 budget_per_page/budget/budget_total 字段：B6 第一阶段只观测、无显式每页预算（与 C6 budget_status=not_declared 同口径）；按页 attempts/hits 已实测，见 per_page
- rest_ablation（rests.json A0/A1 变体）：status=unavailable；C++ 只跑单一 rest 版本；rests.json 无 annotation variant（A0/A1 对照不存在）
- B6 波次仅重跑 4 个 dev 单元的 baseline+ablation；扰动/holdout 的全量续跑见 §7。原 pilot 的 baseline/perturbation/loo/sensitivity/ablation 作为 before 证据保留，未覆盖。

## 6. 复现与产物位置

- 原始 dump、扰动输入、stdout/stderr：`build/tmp/c3/pilot/`（生成物，不入库）。
- B6 续跑 dump：`build/tmp/c3/b6/`；结果 `baseline_b6.json` / `ablation_b6.json`（旧 pilot 证据未覆盖）。
- 全量扰动续跑 dump/输入：`build/tmp/c3/full/`；结果 `perturbation_full.json`（before 未覆盖）。
- 复跑单个阶段：见 `tools/assessment/protocols/README.md` 与 `README.md`。
- 所有结果均为当前 exe 单次实测；未估算、未跑真实网络、未改生产阈值/代码。

## 7. 全量扰动续跑（after rotation/A6；当前 exe；before §2 未覆盖）

> 本节由 `report.py` 从 `perturbation_full.json` 渲染；§2 的 52-record pilot 是旧 exe 的 before 证据，保留不改。

### 7.1 身份、范围与离线回放

- exe：`build/ninja/src/cli/aiaomr.exe` sha256=`d0f915917436d71d…` mtime=2026-12-16T02:09:27 size=3214848；exe_stable=True
- git HEAD：`88e512eae9ba`；dirty=True（含其它 agent WIP，实测以 exe sha 为准）
- 库：{'numpy': '2.2.6', 'pil': '12.3.0', 'python': '3.10.11'}；seed=20261214；thresholds `assessment/thresholds.toml` sha256=`661a2e0d325ffdd3…`（只读）
- 离线：每条 CLI 命令显式 `--class <P|V|S> --provider stub --stub-path tools/assessment/fixtures/stub/<class>`（class hint 跳过 AI；无 deepseek/网络）。
- 记录数：109；单元：['da_shi_sui_xiong_kou', 'hanabi', 'kletka', 'night_dancer', 'old_man_and_sea', 'staff_gallery']；条件数：20；partial=False
- 崩溃/非零退出：4；门失败（含 staff truth，非崩溃）：13
- 与 `baseline.json` 的 baseline 条件对拍：consistent=True；compared=['hanabi', 'kletka', 'night_dancer', 'old_man_and_sea', 'staff_gallery']；mismatches=[]
- 输入仅由 `assessment/` 原图经 `transform.py`（固定 seed）派生到 `build/tmp/c3/full/`；原图 sha 前后核对未变；输出/原始 dump 为生成物不入库。

### 7.2 覆盖（计划 vs 实测；未跑 ≠ CRASH）

| unit | role | conditions executed/expected | not_run conditions |
|---|---|---|---|
| old_man_and_sea | dev_measure | 20/20 | 无 |
| hanabi | dev_measure | 20/20 | 无 |
| kletka | dev_measure | 20/20 | 无 |
| night_dancer | dev_measure | 20/20 | 无 |
| staff_gallery | dev_staff | 9/9 | 无 |
| da_shi_sui_xiong_kou | holdout | 20/20 | 无 |

- 未执行单元：无。

### 7.3 dev measure 单元 × 条件（TAB note F1 / measure 门状态）

| condition | old_man_and_sea | hanabi | kletka | night_dancer | mean F1 (measured) |
|---|---|---|---|---|---|
| baseline | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_070 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_085 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_115 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| scale_140 | 1.000 pass | 1.000 pass | 1.000 fail | 1.000 pass | 1.000 |
| rotate_p2deg | 1.000 pass | CRASH | 1.000 pass | 1.000 pass | 1.000 |
| rotate_m2deg | 1.000 pass | CRASH | 1.000 pass | 1.000 pass | 1.000 |
| brightness_m10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| brightness_p10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| contrast_m10 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| contrast_p10 | 1.000 pass | 0.996 fail | 0.963 fail | 1.000 pass | 0.990 |
| noise_sigma8 | 1.000 pass | 0.892 fail | 1.000 pass | 1.000 pass | 0.973 |
| noise_sigma15 | 1.000 pass | 0.938 fail | 1.000 pass | 1.000 pass | 0.985 |
| crop_in_2px | 1.000 pass | 0.672 fail | 1.000 pass | 1.000 pass | 0.918 |
| crop_out_2px | 1.000 pass | 0.672 fail | 1.000 pass | 1.000 pass | 0.918 |
| shift_x_p8 | 1.000 pass | 0.672 fail | 1.000 pass | 1.000 pass | 0.918 |
| shift_y_p8 | 0.995 fail | 1.000 pass | 1.000 pass | 1.000 pass | 0.999 |
| jpeg_q80 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| jpeg_q50 | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 pass | 1.000 |
| screenshot_070_q70 | 1.000 fail | 0.996 pass | 0.963 fail | 1.000 pass | 0.990 |

> 矩阵中 CRASH 不计入 mean；未跑显示 not_run（≠ CRASH）。

### 7.4 dev measure F1 汇总（平均/最差；perturb 不含 baseline）

| unit | records | measured | crashes | gate failures | mean F1 (all) | min F1 (all) | mean F1 (perturb) | min F1 (perturb) | baseline F1 |
|---|---|---|---|---|---|---|---|---|---|
| ALL dev measure | 80 | 78 | 2 | 11 | 0.984 | 0.672 | 0.983 | 0.672 | 1.000 |
| old_man_and_sea | 20 | 20 | 0 | 2 | 1.000 | 0.995 | 1.000 | 0.995 | 1.000 |
| hanabi | 20 | 18 | 2 | 6 | 0.935 | 0.672 | 0.932 | 0.672 | 1.000 |
| kletka | 20 | 20 | 0 | 3 | 0.996 | 0.963 | 0.996 | 0.963 | 1.000 |
| night_dancer | 20 | 20 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 1.000 |

> `measured` = exit 0 且 measure dump 可评、TAB F1 非空；崩溃/缺 dump 不计入 F1 均值，单列 crashes 与 gate failures。

### 7.5 dev measure 单元的 staff truth（仅几何保持条件；其余 skipped）

| unit | staff evaluated | pass | fail | head matched/expected | hollow matched/expected | failed conditions |
|---|---|---|---|---|---|---|
| old_man_and_sea | 9 | 9 | 0 | 999/999 | 0/0 | 无 |
| hanabi | 9 | 6 | 3 | 2436/2727 | 135/145 | contrast_p10, noise_sigma8, noise_sigma15 |
| kletka | 9 | 9 | 0 | 4320/4320 | 9/9 | 无 |
| night_dancer | 9 | 9 | 0 | 3168/3168 | 45/45 | 无 |

### 7.6 staff_gallery（无 measure truth；仅几何保持条件的 staff truth）

| condition | exit | staff | head | head extra | hollow | counts mismatch bars | accidental failed | audit unexplained |
|---|---|---|---|---|---|---|---|---|
| baseline | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0381 |
| brightness_m10 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0391 |
| brightness_p10 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0384 |
| contrast_m10 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0381 |
| contrast_p10 | 0 | fail | 641/648 | 0 | 24/24 | 1 | 1 | 0.0451 |
| noise_sigma8 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0385 |
| noise_sigma15 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0384 |
| jpeg_q80 | 0 | pass | 648/648 | 0 | 24/24 | 0 | 0 | 0.0411 |
| jpeg_q50 | 0 | fail | 645/648 | 0 | 24/24 | 1 | 0 | 0.0435 |

### 7.7 holdout 扰动观测（da_shi；audit 残差 + 陈旧 stitch raw）

| condition | exit | audit unexplained | audit explained | raw row P | raw row R | raw row F1 | measures |
|---|---|---|---|---|---|---|---|
| baseline | 0 | 0.1084 | 0.8916 | 1.000 | 0.067 | 0.125 | 181 |
| scale_070 | 0 | 0.1783 | 0.8217 | 1.000 | 0.067 | 0.125 | 174 |
| scale_085 | 0 | 0.0530 | 0.9470 | 1.000 | 0.067 | 0.125 | 169 |
| scale_115 | 0 | 0.1681 | 0.8319 | 1.000 | 0.067 | 0.125 | 174 |
| scale_140 | 0 | 0.1754 | 0.8246 | 1.000 | 0.067 | 0.125 | 179 |
| rotate_p2deg | 1 | — | — | — | — | — | — |
| rotate_m2deg | 1 | — | — | — | — | — | — |
| brightness_m10 | 0 | 0.1297 | 0.8703 | 1.000 | 0.067 | 0.125 | 180 |
| brightness_p10 | 0 | 0.0495 | 0.9505 | 1.000 | 0.067 | 0.125 | 175 |
| contrast_m10 | 0 | 0.1100 | 0.8900 | 1.000 | 0.067 | 0.125 | 172 |
| contrast_p10 | 0 | 0.1121 | 0.8879 | 1.000 | 0.067 | 0.125 | 181 |
| noise_sigma8 | 0 | 0.0874 | 0.9126 | 1.000 | 0.067 | 0.125 | 181 |
| noise_sigma15 | 0 | 0.0520 | 0.9480 | 1.000 | 0.067 | 0.125 | 177 |
| crop_in_2px | 0 | 0.1083 | 0.8917 | 1.000 | 0.067 | 0.125 | 181 |
| crop_out_2px | 0 | 0.1084 | 0.8916 | 1.000 | 0.067 | 0.125 | 181 |
| shift_x_p8 | 0 | 0.1474 | 0.8526 | 0.500 | 0.067 | 0.118 | 189 |
| shift_y_p8 | 0 | 0.1084 | 0.8916 | 1.000 | 0.067 | 0.125 | 181 |
| jpeg_q80 | 0 | 0.1251 | 0.8749 | 1.000 | 0.067 | 0.125 | 181 |
| jpeg_q50 | 0 | 0.1246 | 0.8754 | 1.000 | 0.067 | 0.125 | 178 |
| screenshot_070_q70 | 0 | 0.1657 | 0.8343 | 1.000 | 0.067 | 0.125 | 176 |

> 与 §2.5 同口径：da_shi 无可用 accuracy truth（audit truth skipped；stitch truth 为旧 V_row，当前 ordered_sequence），只作残差/行数观测。

### 7.8 旋转 ±2° 修复核对（dev measure + holdout；before §2.1 崩溃 → after）

| unit | condition | before (旧 exe) | after | exit | TAB F1 | measure gate |
|---|---|---|---|---|---|---|
| old_man_and_sea | rotate_p2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| old_man_and_sea | rotate_m2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| hanabi | rotate_p2deg | not_run | CRASH | 1 | — | — |
| hanabi | rotate_m2deg | not_run | CRASH | 1 | — | — |
| kletka | rotate_p2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| kletka | rotate_m2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| night_dancer | rotate_p2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| night_dancer | rotate_m2deg | exit=1 CRASH | pass | 0 | 1.000 | pass |
| da_shi_sui_xiong_kou | rotate_p2deg | not_run | CRASH | 1 | — | — |
| da_shi_sui_xiong_kou | rotate_m2deg | not_run | CRASH | 1 | — | — |

- after 旋转：**6/10** 条 exit=0、measure gate pass、TAB F1=1.000；按类别：P 单元 6/6；V 单元 0/4。P 单元 6/6 为 rotation 修复验收；其余类别/条件的旋转失败如实保留，见上表与 §7.9。

### 7.9 崩溃 / 门失败清单（after；未崩溃但门未过）

- 崩溃/非零退出/缺 dump：4；门失败（measure 或 staff truth）：13

| unit | condition | reasons | stderr tail（最后一条非 hint） |
|---|---|---|---|
| hanabi | rotate_p2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_SKELETON_FAILED: skeleton: no system found on any page; skeleton_systems_missing: page 0 has no purify systems; page skipped; skeleton_systems_missing: page 1 has no purify systems; page skipped |
| hanabi | rotate_m2deg | exit_code=1, missing skeleton.json, missing measure.json | aiaomr: E_SKELETON_FAILED: skeleton: no system found on any page; skeleton_systems_missing: page 0 has no purify systems; page skipped; skeleton_systems_missing: page 1 has no purify systems; page skipped |
| da_shi_sui_xiong_kou | rotate_p2deg | exit_code=1, missing skeleton.json | aiaomr: E_SKELETON_FAILED: skeleton: no system found on any page; skeleton_systems_missing: page 0 has no purify systems; page skipped; skeleton_systems_missing: page 1 has no purify systems; page skipped; skeleton_syste |
| da_shi_sui_xiong_kou | rotate_m2deg | exit_code=1, missing skeleton.json | aiaomr: E_SKELETON_FAILED: skeleton: no measure crop produced; skeleton_systems_missing: page 0 has no purify systems; page skipped; skeleton_systems_missing: page 1 has no purify systems; page skipped; skeleton_systems_ |

| unit | condition | role | reasons |
|---|---|---|---|
| old_man_and_sea | shift_y_p8 | dev_measure | measure_gate: tab_slide_notes |
| old_man_and_sea | screenshot_070_q70 | dev_measure | measure_gate: tab_slide_notes |
| hanabi | contrast_p10 | dev_measure | measure_gate: rest_coverage,rest_abstain_rate, staff_truth |
| hanabi | noise_sigma8 | dev_measure | measure_gate: tab_note_f1,fabrication,rest_fabrication, staff_truth |
| hanabi | noise_sigma15 | dev_measure | measure_gate: tab_note_f1,fabrication,rest_glyph_f1,rest_fabrication, staff_truth |
| hanabi | crop_in_2px | dev_measure | measure_gate: tab_note_f1,fabrication,measure_coverage,crop_ok,rest_glyph_f1,rest_fabrication |
| hanabi | crop_out_2px | dev_measure | measure_gate: tab_note_f1,fabrication,measure_coverage,crop_ok,rest_glyph_f1,rest_fabrication |
| hanabi | shift_x_p8 | dev_measure | measure_gate: tab_note_f1,fabrication,measure_coverage,crop_ok,rest_glyph_f1,rest_fabrication |
| kletka | scale_140 | dev_measure | measure_gate: rest_glyph_f1,rest_cell_exact |
| kletka | contrast_p10 | dev_measure | measure_gate: fabrication,measure_coverage,rest_glyph_f1,rest_cell_exact,rest_coverage |
| kletka | screenshot_070_q70 | dev_measure | measure_gate: fabrication,measure_coverage,rest_glyph_f1,rest_cell_exact,rest_coverage |
| staff_gallery | contrast_p10 | dev_staff | staff_truth |
| staff_gallery | jpeg_q50 | dev_staff | staff_truth |

