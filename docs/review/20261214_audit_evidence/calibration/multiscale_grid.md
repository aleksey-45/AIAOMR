# 多尺度网格（最终 exe 全量 full 156，2026-12-17/18）

> 固定协议：`tools/assessment/protocols/multiscale_grid.py`；单行摘要 `multiscale_grid.json`（10.2KB）；
> 完整 records/输入/dump：`build/tmp/grid_final/`（不入库）；基线（旧 exe `fea5e92f…`）保留在
> `build/tmp/grid_full_baseline/`。**这是 C3 回归网格，不是 C1/泛化证明**（C1 现口径＝扩充测试集，不设准入）；
> 未改默认阈值/assessment 门/输入矩阵。

## 1. 运行元数据

- 最终 exe：`build/tmp/grid_final/exe/aiaomr.exe`（与 `build/ninja/src/cli/aiaomr.exe` 同字节），sha256
  `6e0b32b59bd06a8c0b66351fe9ea4fa28dcac8ed8d3fb7a0bb7cc13a44bd8964`，size 3,267,072，mtime
  2026-12-17T22:34:14；运行前后 sha 一致（`exe_stable=true`）。
- 代码：`HEAD=02efcf6`（`fix: clear multiscale residuals in skeleton, purify, and measure`）；运行收尾时工作树
  dirty 仅有文档/registry 元数据（`docs/spec/skeleton_parameters.md`、`tools/calibration_registry.json`，
  非运行链）。身份以 exe sha 为准。
- 固定条件：seed 20261214；`assessment/thresholds.toml` sha256 `661a2e0d…` 未变；CLI 全部显式
  `--class <P|V> --provider stub --stub-path tools/assessment/fixtures/stub/<class> --until measure --dump --no-review`；
  无网络/真实 AI；输入只从 `assessment/` 原图派生并校验原图未改。
- 结果：**156/156 records**（9 suites）、`exit≠0=0`、crashes 0、timeout 0、`gate_failures=2` cells / 14 gates。
  一次主跑 22:35–22:59 被会话暂停打断（94 records），随后同 exe 以 `--resume` 补完（94→156；未改 exe/
  协议/输入）；最终 records 来自同一 exe（sha 记录见 summary）。
- 复现（仓库根）：
  ```powershell
  .\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --suite full `
      --out-root build/tmp/grid_final/run `
      --results build/tmp/grid_final/run/multiscale_grid.results.json `
      --summary-json build/tmp/grid_final/summary.json `
      --exe build/tmp/grid_final/exe/aiaomr.exe --timeout 300
  ```

## 2. 固定矩阵与最终结果

core（66 runs）：`V_rotate_x_scale` 18、`P_rotate_x_scale` 36、`V_noise_x_scale` 12。
full（156 runs）追加：`V_contrast_x_scale` 12、`V_jpeg_x_scale` 12、`V_screenshot_x_scale` 6、
`V_dpi_x_scale` 12、`P_jpeg_x_scale` 24、`P_contrast_x_scale` 24。

| suite | runs | exit0 | gate-failing cells | tab F1 min (n) | staff |
|---|---:|---:|---:|---|---|
| V_rotate_x_scale | 18 | 18 | 0 | 1.0 (9) | pass 1 / skipped 8 |
| P_rotate_x_scale | 36 | 36 | 0 | 1.0 (27) | pass 4 / skipped 32 |
| V_noise_x_scale | 12 | 12 | 0 | 1.0 (6) | pass 2 / skipped 4 |
| V_contrast_x_scale | 12 | 12 | 0 | 1.0 (6) | pass 2 / skipped 4 |
| V_jpeg_x_scale | 12 | 12 | 0 | 1.0 (6) | pass 2 / skipped 4 |
| V_screenshot_x_scale | 6 | 6 | 0 | 1.0 (3) | skipped 3 |
| V_dpi_x_scale | 12 | 12 | **2** | 0.2111 (5) | skipped 6 |
| P_jpeg_x_scale | 24 | 24 | 0 | 1.0 (18) | pass 8 / skipped 16 |
| P_contrast_x_scale | 24 | 24 | 0 | 1.0 (18) | pass 8 / skipped 16 |
| **total** | **156** | **156** | **2** | — | pass 26 / fail 0 / skipped 93 / none 36 |

- **core 66：0 gate failures**（基线旧 exe：6）。**full：154/156 通过**（基线旧 exe：143/156）。
- 基线 13 个 gate-failing cells → 最终 2 个：**11 个转 pass、0 个新增失败**（剩余 2 个均为基线已有）。
- 基线 71 条 gate → 最终 14 条。
- V_jpeg 12/12、V_screenshot 6/6、P_jpeg/P_contrast 除基线 kletka 假滑音外全过。

## 3. 基线 → 最终：修复映射

基线 exe `fea5e92f…`（`build/tmp/grid_full_baseline/`，13 cells / 71 gates）→ 最终 exe：

| cells | 机制/修复 |
|---|---|
| `V_noise/hanabi/σ15×0.70/1.00/1.40` | skeleton 右缘改用系统自身竖线右端（不再用整页内容右端）；另修 purify 内部离群 staff 线修剪（1.40 的 7→5 行） |
| `P_rotate/kletka/±2°×0.70` | purify 线距按相对容差并组选 base（不再让 TAB 弦距 3 连相同抢走 base）；rest 1px 残条光栅底 |
| `V_contrast/hanabi/contrast-0.90×0.70`、`V_dpi/hanabi/dpi-200×1.40` | skeleton 保留“coverage+core 过、仅 2px 窄”的 staff run 作为右缘补线候选（1px UI 线仍排除） |
| `V_dpi/hanabi/dpi-200×1.00` | purify 线距并组修正拼接页 staff 行识别 |
| `P_jpeg/kletka/jpeg-q80×1.40`、`P_contrast/kletka/contrast-1.10×0.70` | Hough 段沿线每列墨迹连续性门（段覆盖列数 == 有墨列数）清除反复记号假滑音；旧 42 条 gated 真滑音/old_man/V 全部保持 |
| `V_rotate/hanabi/rot-m2×0.70` rest 2 门、V-M2 1 FN（m2×1.00/p2×0.70） | rest 模板候选按 confidence 降序合并；6/8 字形判别复用 5/6 的归一化覆盖率口径（不改 accept_min/margin_min）；kletka 另有 1px 残条光栅底 |

> 这些改动均为通用几何/排序/连续性/判别规则，无单元/曲名特判、无门放宽、无 truth 改动。
> **但均来自 dev/C3/full 失败观察；与 C4 相关风险见 `docs/plan/20261217_remaining_items.md`
> “dev 拟合/校准风险”：2px 细线候选、内部 staff 修剪、1px 光栅底、6/8 新分支尚非独立验证/已校准。**

## 4. 剩余失败（2 cells）

| unit/cell | F1 | coverage | gates | 首退化/机制（诊断 `build/tmp/diag/full-v/report.md`） |
|---|---:|---:|---|---|
| `V_dpi/hanabi/dpi-150×0.70` | 0.0 | 0.0145 | tab_note_f1, measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_coverage | purify `estimate_staff_spacing_px` 在低分辨率下把 27/18 等倍数选成众数（应约 9）→ 各帧尺度不一致、stitch fallback → 单页 1 系统/1 小节 |
| `V_dpi/hanabi/dpi-200×0.70` | 0.2111 | 0.5652 | tab_note_f1, fabrication, measure_coverage, crop_ok, rest_glyph_f1, rest_cell_exact, rest_fabrication, rest_coverage | 低分辨率+`max_input_upscale=2.0` 截断（有效 deg 16）使 purify 线心碎裂，仅 8/13 系统；线距估计与系统带完整度受影响 |

这两格是真实产品残余（不是 truth/门/脚本错误）；未修、未调阈值掩盖。后续方向：fundamental/约数+跨帧一致性重估线距；
低分辨率线行覆盖率按音区列跨度/相对阈值，并评估上采样上限；先补独立测试覆盖再改默认。

## 5. 解读边界

- **只作 C3/dev 回归**：full 156 通过不代表未见来源/字体/真实 S 泛化；C1 仍只是“扩充测试集”，不设准入门，
  也不是任何事项的前置。
- 几何变换 cell 的 staff truth 报 `skipped`；da_shi 仅 audit/stitch 观测（20 格 exit0，无 accuracy truth）；
  staff_gallery 仅 staff truth。不能把 exit 0 或 audit 残差当准确率。
- 单次确定网格（`deterministic` 未做双跑门）；噪声每条件固定 seed；未重跑 C3 109 之外的新条件。
- 原始 records/输入/dump 只在 `build/tmp/grid_final/`；基线旧结果在 `build/tmp/grid_full_baseline/`；
  本目录只保留单行摘要（JSON）与本说明。
