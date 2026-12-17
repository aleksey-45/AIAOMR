# CAL-1 多尺度网格（core 66 runs，2026-12-17）

> 固定协议：`tools/assessment/protocols/multiscale_grid.py`；单行摘要：
> `multiscale_grid.json`（8.5KB）；完整 records：
> `build/tmp/calibration/multiscale/multiscale_grid.results.json`（不入库）；输入派生图/dump 在
> `build/tmp/calibration/multiscale/{grid_inputs,grid_out}/`。**这是 C3 回归网格，不是 C1
> holdout 泛化证明**（C1 缺口见 `holdout_plan.md`）；未改任何默认阈值/生产代码。

## 1. 运行元数据

- exe：`build/ninja/src/cli/aiaomr.exe` sha256 `e8b39657428180a6…`，mtime 2026-12-17T13:49:28，
  `exe_stable=true`；git HEAD `c10205d1fd7d…`（工作树 dirty：仅本轮 tools/docs 改动；见结果 JSON）。
- `seed=20261214`；`thresholds`: `assessment/thresholds.toml` sha256 `661a2e0d325f…` 未变
  （tab_note_f1≥0.95、fabrication=0、measure_coverage=1.00; rest 门见文件）。
- 输入只从 `assessment/` 原图派生；每条 CLI 强制
  `--class <P|V> --provider stub --stub-path tools/assessment/fixtures/stub/<class> --until measure
  --dump --no-review`；无网络/无真实 AI；原图 sha 前后校验（`generate_grid_inputs`）。
- 覆盖：**66/66 CLI exit 0**，crashes 0，`gate_failures=8`（全部为 hanabi/kletka，明细见 §3）。

## 2. 固定矩阵

每个 cell 按 axes 顺序依次施加（非 scale 轴先，scale 最后）；`scale 0.70/1.00/1.40`、
`rotation {-2°,0,+2°}`、`noise σ{8,15}`、`contrast {0.90,1.10}`、`jpeg q{50,80}`、
`screenshot(0.70,q70)`、`dpi {150,200}`（300dpi 基准模拟重采样）。noise 种子由
`sha256(SEED|unit|page|step_name)` 派生。

| suite | scope | units | axes | cells/unit | runs |
|---|---|---|---|---|---|
| V_rotate_x_scale | core | hanabi, da_shi_sui_xiong_kou | rotation{-2,0,+2} × scale{0.70,1.00,1.40} | 9 | 18 |
| P_rotate_x_scale | core | kletka, night_dancer, old_man_and_sea, staff_gallery | rotation{-2,0,+2} × scale{0.70,1.00,1.40} | 9 | 36 |
| V_noise_x_scale | core | hanabi, da_shi_sui_xiong_kou | noise σ{8,15} × scale{0.70,1.00,1.40} | 6 | 12 |
| V_contrast_x_scale | full | hanabi, da_shi_sui_xiong_kou | contrast{0.90,1.10} × scale | 6 | 12 |
| V_jpeg_x_scale | full | hanabi, da_shi_sui_xiong_kou | jpeg{50,80} × scale | 6 | 12 |
| V_screenshot_x_scale | full | hanabi, da_shi_sui_xiong_kou | screenshot(0.70,q70) × scale | 3 | 6 |
| V_dpi_x_scale | full | hanabi, da_shi_sui_xiong_kou | dpi{150,200} × scale | 6 | 12 |
| P_jpeg_x_scale | full | kletka, night_dancer, old_man_and_sea, staff_gallery | jpeg{50,80} × scale | 6 | 24 |
| P_contrast_x_scale | full | kletka, night_dancer, old_man_and_sea, staff_gallery | contrast{0.90,1.10} × scale | 6 | 24 |

本轮只跑 `core`（66）；`full`（156）已固定在同一脚本/plan 中，未运行（见 §5）。

## 3. 结果（core 66 runs）

| suite | runs | exit≠0 | crashes | gate failures | tab F1 n / min / median / max | staff status | unexplained ink rate (min–max) |
|---|---|---|---|---|---|---|---|
| V_rotate_x_scale | 18 | 0 | 0 | **3** | 9 / 0.5155 / 1.0000 / 1.0000 | pass 1, skipped 8 | hanabi 0.2361–0.5241；da_shi 0.0925–0.1826 |
| P_rotate_x_scale | 36 | 0 | 0 | **2** | 27 / 0.9654 / 1.0000 / 1.0000 | pass 4, skipped 32 | kletka 0.0015–0.0176；night_dancer 0.0173–0.0204；old_man 0.0084–0.0201；staff_gallery 0.0381–0.0436 |
| V_noise_x_scale | 12 | 0 | 0 | **3** | 6 / 0.5673 / 0.7837 / 1.0000 | pass 1, fail 1, skipped 4 | hanabi 0.2636–0.3497；da_shi 0.0883–0.1759 |

按单元（`tab_f1` 仅 measure truth 单元有；staff_gallery 为 staff-only、da_shi 仅 audit/stitch）：

- **V_rotate_x_scale / hanabi（dev GP5 truth）**：`rot -2°` 三个 scale 的 tab F1 =
  0.5385 / 0.5155 / 0.5185 → **3 格 gate fail**（tab_note_f1、fabrication、
  rest_glyph_f1/rest_cell_exact/rest_fabrication；1.00/1.40 还含 measure_coverage/crop_ok）；
  `rot 0°` 三格 F1=1.0 pass；`rot +2°` F1=0.9980/1.0/1.0 pass（0.70 的 unexplained 0.5241，异常高）。
  → **−2° 方向残余明显；+2° 基本保住**（方向不对称，C3 既有 V rotate 残差未修）。
- **V_rotate_x_scale / da_shi_sui_xiong_kou（holdout 仅 audit+stitch truth）**：全部 exit 0；
  unexplained_ink_rate 0.0925–0.1826（identity 0.1086）；**无准确率可报**，只作观测。
- **P_rotate_x_scale**：kletka `±2°@0.70` 两格 tab F1=0.9654（仍过 0.95）但 gate fail
  （measure_coverage/crop_ok/rest_glyph_f1/rest_cell_exact/rest_coverage；+2° 另 rest_fabrication）；
  其余 kletka 格 F1=1.0。night_dancer、old_man_and_sea 全 9 格 F1=1.0、gate 全过；
  staff_gallery 无 measure expected，仅 identity 格 staff truth `pass`，其余几何变换 `skipped`
  （像素坐标级 truth 不适用）。4 个 P identity 格 staff 均 pass（kletka/night/old_man/staff_gallery）。
- **V_noise_x_scale / hanabi**：σ8 三格 F1=1.0 pass；**σ15 三格 F1=0.5673 全 gate fail**
  （tab_note_f1、fabrication、measure_coverage、crop_ok、rest_*；1.40 另 rest_abstain_rate），
  σ15/scale1.00 的 staff truth 也 `fail`（σ8/scale1.00 staff pass）。→ σ15 噪声是 V 主要退化源，
  且 F1 对 scale 不敏感（0.5673 三格相同）。
- **V_noise_x_scale / da_shi**：全部 exit 0；unexplained 0.0883–0.1759；无准确率 truth。

## 4. 失败清单（8 gate failures，全部列出）

| suite | unit | cell | gate_failures |
|---|---|---|---|
| V_rotate_x_scale | hanabi | rot-m2_scale-0.70 | tab_note_f1, fabrication, rest_glyph_f1, rest_cell_exact, rest_fabrication |
| V_rotate_x_scale | hanabi | rot-m2_scale-1.00 | tab_note_f1, fabrication, measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_fabrication |
| V_rotate_x_scale | hanabi | rot-m2_scale-1.40 | 同上 |
| P_rotate_x_scale | kletka | rot-m2_scale-0.70 | measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_coverage |
| P_rotate_x_scale | kletka | rot-p2_scale-0.70 | measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_fabrication, rest_coverage |
| V_noise_x_scale | hanabi | noise-sigma15_scale-0.70 | tab_note_f1, fabrication, measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_fabrication |
| V_noise_x_scale | hanabi | noise-sigma15_scale-1.00 | 同上 + staff_truth |
| V_noise_x_scale | hanabi | noise-sigma15_scale-1.40 | 同上 + rest_coverage, rest_abstain_rate |

（`tab_failures` 在 `multiscale_grid.json` 中逐条带 F1/gate/staff；`gate_failures` 为权威失败清单。）

## 5. 解读、边界与未做

- **只作 C3 回归**：C1 真 holdout 仍 P 0/2、V 0/1、S 0/1（见 `holdout_plan.md`）；上述 hanabi
  是 dev、da_shi 仅 audit/stitch truth，不能声称泛化。所有 66 次 exit 0 只说明流程不崩，
  不代表准确率；8 个 gate failure 是真实残余，**未调阈值/未修生产**。
- C3 full（旧 exe `d0f91591…`，HEAD 88e512e）曾报 hanabi rotate exit 1；本轮 exe
  `e8b39657…` 下 V rotate 全部 exit 0，但 hanabi −2° F1≈0.52 仍失败。exe/HEAD 不同，
  不作回归对比，只记录当前固定 exe 的网格状态。
- **未跑** `full`（156 runs：contrast/JPEG/screenshot/DPI/P 光度）——协议/plan/脚本已固定
  （`--suite full`）；本轮只跑 core。未重跑 C3 109 全量；未改 `assessment/`/`thresholds.toml`。
- `staff truth` 仅对几何保持 cell 评估（rotation 0、scale1.0、noise/contrast 等），几何变换
  报 `skipped`；`da_shi` 无 note/staff truth，仅 audit/stitch 观测。
- DPI 是 300dpi 基准的模拟重采样（PNG 无真实 DPI 元数据）；截图条件为 0.70×+q70+还原后再
  scale；轴顺序固定，不可与 C3 条件逐字节等同（独立协议）。

## 6. 复现与自测

```powershell
# 固定计划（不跑 CLI）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --plan-only
# core 66 runs（本次实际命令；全量摘要/records 在 build/tmp；单行摘要入库）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --suite core `
    --out-root build/tmp/calibration/multiscale `
    --results build/tmp/calibration/multiscale/multiscale_grid.results.json `
    --summary-json docs/review/20261214_audit_evidence/calibration/multiscale_grid.json
# 自测
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q
```

自测新增 5 项（固定 plan 计数/轴、identity/geometry 标记、确定性/原图不改、摘要聚合、
`--plan-only`）；本轮 `tools/tests + protocols/tests` 共 178 passed。
