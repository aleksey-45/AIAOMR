# CAL-1 多尺度网格（V-M2 后重跑 core 66 runs，2026-12-17）

> 固定协议：`tools/assessment/protocols/multiscale_grid.py`；单行摘要：
> `multiscale_grid.json`（7.4KB）；完整 records：
> `build/tmp/calibration/multiscale/multiscale_grid.results.json`（不入库）；输入派生图/dump 在
> `build/tmp/calibration/multiscale/{grid_inputs,grid_out}/`。**这是 C3 回归网格，不是 C1
> holdout 泛化证明**（C1 缺口见 `holdout_plan.md`）；未改任何默认阈值/生产代码。

## 1. 运行元数据

- 本轮 **after**：`build/ninja/src/cli/aiaomr.exe` sha256
  `fea5e92f3b7816de921d512afe17aa8d1947a684752c74b3f00092643efaa56d`，mtime
  2026-12-17T16:38:22，size 3252736；`exe_stable=true`；git HEAD
  `ecaa77924161ab3f342a817470498acf2758885f`（V-M2 `144c036` 之后）。
- 运行期工作树 dirty 仅为他任务**测试文件** WIP（`src/*/tests/**`、`tools/tests/**`、
  `python/aiaomr_assess/tests/**` 与未跟踪 `src/purify/tests/support.hpp`；无生产 src/include
  改动；逐项见结果 JSON `git.dirty_paths`）。实测身份以 exe sha 为准，不以报告时工作树为准。
- 对比 **before**：上一版摘要（exe `e8b39657…`，HEAD `c10205d1`）的
  `multiscale_grid.{json,md}`；存档 `build/tmp/grid2/before_multiscale_grid.{json,md}`。
  before→after 之间生产差异为 V-M2（`144c036` raw-deskew-before-clean）与 DE-RESCUE 改名/去开关；
  本轮只重跑网格，不改生产/阈值/门。
- `seed=20261214`；`thresholds`: `assessment/thresholds.toml` sha256 `661a2e0d325f…` 未变
  （tab_note_f1≥0.95、fabrication=0、measure_coverage=1.00；rest 门见文件）。
- 输入只从 `assessment/` 原图派生；每条 CLI 强制
  `--class <P|V> --provider stub --stub-path tools/assessment/fixtures/stub/<class> --until measure
  --dump --no-review`；无网络/无真实 AI；原图 sha 前后校验（`generate_grid_inputs`）。
- 进度：16:50:55→17:11:42（`generated_at=2026-12-17T09:11:42Z`），CLI 累计耗时 704.9s；
  **66/66 CLI exit 0**，无 timeout，crashes 0，`gate_failures=6`（before 8）。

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

本轮只跑 `core`（66）；`full`（156）未运行（见 §6）。

## 3. 结果（core 66 runs，after）

| suite | runs | exit≠0 | crashes | gate failures | tab F1 n / min / median / max | staff status | unexplained ink rate (min–max) |
|---|---|---|---|---|---|---|---|
| V_rotate_x_scale | 18 | 0 | 0 | **1** | 9 / 0.9939 / 1.0000 / 1.0000 | pass 1, skipped 8 | hanabi 0.2825–0.5439；da_shi 0.1028–0.1829 |
| P_rotate_x_scale | 36 | 0 | 0 | **2** | 27 / 0.9654 / 1.0000 / 1.0000 | pass 4, skipped 32 | kletka 0.0015–0.0176；night_dancer 0.0173–0.0204；old_man 0.0084–0.0201；staff_gallery 0.0381–0.0436 |
| V_noise_x_scale | 12 | 0 | 0 | **3** | 6 / 0.5673 / 0.7837 / 1.0000 | pass 1, fail 1, skipped 4 | hanabi 0.2636–0.3497；da_shi 0.0883–0.1759 |

按单元（`tab_f1` 仅 measure truth 单元有；staff_gallery 为 staff-only、da_shi 仅 audit/stitch）：

- **V_rotate_x_scale / hanabi（dev GP5 truth）**：`rot -2°` 三 scale F1 =
  **0.9939 / 0.9980 / 1.0000**（before 0.5385 / 0.5155 / 0.5185）；仅 0.70 仍 fail（见 §4）；
  1.00/1.40 已 pass 且 measures=69/69、crop 69/69、fabrication=0。`rot 0°` 三格 F1=1.0 pass；
  `rot +2°` F1=0.9980/1.0/1.0 pass（0.70 的 unexplained 0.5439，audit 观测异常高）。
- **V_rotate_x_scale / da_shi_sui_xiong_kou（holdout 仅 audit+stitch truth）**：全部 exit 0；
  unexplained_ink_rate 0.1028–0.1829（identity 0.1086）；**无准确率可报**，只作观测。
- **P_rotate_x_scale**：kletka `±2°@0.70` 两格 tab F1=0.9654（仍过 0.95）但 gate fail
  （measures 61/65、rest 2/4；明细 §4）；其余 kletka 格 F1=1.0。night_dancer、
  old_man_and_sea 全 9 格 F1=1.0、gate 全过；staff_gallery 无 measure expected，仅 identity
  格 staff truth `pass`，其余几何变换 `skipped`（像素坐标级 truth 不适用）。4 个 P identity
  格 staff 均 pass。与 before 完全一致（V-M2 只改 V 路径）。
- **V_noise_x_scale / hanabi**：σ8 三格 F1=1.0 pass；**σ15 三格 F1=0.5673 全 gate fail**
  （TP139/FP104/FN108，fabrication=104，measures 68/69；rest 侧亦失败；1.40 另
  rest_coverage/rest_abstain_rate）；σ15/scale1.00 的 staff truth `fail`（head matched
  0/303、extra 4、bars present 68/69、counts mismatch 1）；σ8/scale1.00 staff pass。
  → σ15 噪声仍是 V 主要退化源；与 before 各项 F1/门完全一致（本轮未修）。
- **V_noise_x_scale / da_shi**：全部 exit 0；unexplained 0.0883–0.1759；无准确率 truth。

## 4. 失败清单（6 gate failures，全部列出）

| suite | unit | cell | gate_failures | 关键实测 |
|---|---|---|---|---|
| V_rotate_x_scale | hanabi | rot-m2_scale-0.70 | rest_glyph_f1, rest_fabrication | F1 .9939（244/0/3）；rest_glyph_f1 .9091（tp10 fp1 fn1）、rest_fabrication 1、rest_cell_exact .90 |
| P_rotate_x_scale | kletka | rot-m2_scale-0.70 | measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_coverage | F1 .9654（447/0/32）；measures 61/65；rest 2/4（rest_glyph_f1 .6667） |
| P_rotate_x_scale | kletka | rot-p2_scale-0.70 | 同上 + rest_fabrication | F1 .9654（447/0/32）；measures 61/65；rest 2/4（rest_glyph_f1 .5714）、rest_fabrication 1 |
| V_noise_x_scale | hanabi | noise-sigma15_scale-0.70 | tab_note_f1, fabrication, measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_fabrication | F1 .5673（139/104/108）；fab 104；measures 68/69；rest_glyph_f1 .7273 |
| V_noise_x_scale | hanabi | noise-sigma15_scale-1.00 | 同上 + staff_truth | 同上；staff truth fail（head 0/303、extra 4、bars 68/69） |
| V_noise_x_scale | hanabi | noise-sigma15_scale-1.40 | 同上 + rest_coverage, rest_abstain_rate | 同上；rest_glyph_f1 .6667、rest_abstain_rate .1014 |

（`tab_failures` 在 `multiscale_grid.json` 中逐条带 F1/gate/staff；`gate_failures` 为权威失败
清单。6 条均核对过实测指标：是**产品/识别残余**（rest 类型/虚构、0.70+±2° 丢 4 小节、
σ15 大噪声误读 104/漏 108），不是脚本/输入/抽样或真值缺失导致；`rest_*` 用 (cell, rest type)
标签，不依赖像素坐标。）

## 5. before → after 对比（旧摘要 exe `e8b39657` → 本 exe `fea5e92f`）

- 总量：`exit 0` 66→66、crashes 0→0、**gate failures 8→6**；阈值/门/输入矩阵/seed 不变。
- **hanabi rotate −2°（V-M2 目标，3 格全部转好）**：
  - `rot-m2_scale-0.70`：F1 **.5385→.9939**；gate fail 5 项（tab_note_f1、fabrication、
    rest_glyph_f1/rest_cell_exact/rest_fabrication）→ 仅 rest 2 项（rest_glyph_f1、
    rest_fabrication）；TAB 内容门已过。
  - `rot-m2_scale-1.00`：F1 **.5155→.9980**（TP246/FP0/FN1）；gate fail 7 项→**0**
    （pass，measures 69/69）。
  - `rot-m2_scale-1.40`：F1 **.5185→1.0000**（TP247/FP0/FN0）；gate fail 7 项→**0**（pass）。
  - V_rotate suite tab F1 min .5155→**.9939**；hanabi m2 三格 measures 71/67/67→**69/69/69**
    （与 truth 69 对齐；before 逐格 measures 见 task-82 探针记录，旧摘要未含逐格 measures）。
  - 其余 rotate 格（0°、+2°）的 measures 保持 69/69。
- **hanabi rotate 0° / +2°**：`rot 0°` F1 1.0/1.0/1.0、`rot +2°` F1 .9980/1.0/1.0，均与 before
  相同、全 pass；未被 V-M2 回归。
  注意 audit 观测：hanabi rotate unexplained 范围 .2361–.5241 → .2825–.5439、median
  .2781→.3016；m2 三格现为 .2825/.2836/.3016（与 identity .2843 同量级），p2×0.70 仍是
  高残差格（.5241→.5439）——非门、无 truth，仅记录，不据此下准确率结论。
- **hanabi p2×2.00**：不在 core 矩阵（core 仅 scale 0.70/1.00/1.40）；task-82 的单独探针
  记录 .8916→1.0（见 `docs/architecture/assessment.md` §7.4），本轮 grid 不复核。
- **kletka ±2°@0.70**：F1 .9654、61/65 measures、gate 集合与 before 相同（未改善，未回归）。
- **hanabi noise σ15**：三格 F1 .5673、gate 集合、staff fail 与 before 相同；
  σ8 三格 F1 1.0 pass 不变；da_shi noise 观测值不变。
- **da_shi rotate**：unexplained .0925–.1826 → .1028–.1829（median .1438→.1311；identity
  保持 .1086）；无 accuracy truth，只作观测。
- **P 其余单元**（night_dancer、old_man_and_sea、staff_gallery）：F1/门/staff/audit 与 before
  一致；P rotate 36 格无新增失败。

## 6. 残余、解读边界与未做

- 残余优先级：① hanabi σ15 噪声 3 格（TAB F1 .5673、fab 104、staff fail；未修）；
  ② kletka ±2°@0.70 2 格（丢 4 小节、rest 2/4；未修）；③ hanabi m2×0.70 rest-only 1 格
  （TAB F1 .9939 通过，rest_glyph_f1 .9091 + rest_fabrication 1）；④ hanabi m2×1.00 1 FN
  （F1 .9980，pass）、p2×0.70 1 FN；⑤ audit 高残差 p2×0.70（.5439，非门）。
- **未跑 full（156）**：core 已用约 21 分钟；full 余 90 格（contrast/JPEG/screenshot/模拟 DPI/
  P 光度，含 da_shi 17 页与 old_man 大图）未执行。`--suite full` 计划/脚本保持可用；
  摘要只含 core 3 个 suite，不代表 full 结果。
- **只作 C3 回归**：C1 真 holdout 仍 P 0/2、V 0/1、S 0/1（`holdout_plan.md`）；hanabi 是 dev、
  da_shi 仅 audit/stitch truth。66 次 exit 0 不代表准确率；6 个 gate failure 是真实残余，
  **未调阈值/未放宽门/未修生产**。
- `staff truth` 仅对几何保持 cell 评估（rotation 0 且 scale1.0、noise σ8/σ15 × scale1.0），
  几何变换报 `skipped`；`da_shi` 无 note/staff truth。
- 观测到 `old_man_and_sea` ±2°×1.40 输入 140.65M 像素触发 PIL `DecompressionBombWarning`
  （仅生成期告警，非 CLI 失败；exit 0、结果与其他格同流程），为固定协议既有输入尺寸。
- 单次跑（`deterministic` 门未跑）；噪声每条件固定一个 seed；未重跑 C3 109 全量；
  未改 `assessment/`/`thresholds.toml`/生产代码/门。

## 7. 复现与自测

```powershell
# 固定计划（不跑 CLI）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --plan-only
# core 66 runs（本次实际命令；full 摘要/records 在 build/tmp；单行摘要入库）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --suite core `
    --out-root build/tmp/calibration/multiscale `
    --results build/tmp/calibration/multiscale/multiscale_grid.results.json `
    --summary-json docs/review/20261214_audit_evidence/calibration/multiscale_grid.json
# 自测
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q
```

自测项（固定 plan 计数/轴、identity/geometry 标记、输入确定性/原图不改、摘要聚合、
`--plan-only`）本轮未改脚本；结果 JSON 中 `parameters.note` 仍声明 C3 回归定位。
