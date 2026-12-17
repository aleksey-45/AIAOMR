# P/V 归一化几何 parity（M1）摘要

> 工具：`tools/assessment/parity_report.py`（只读 fixed dump，不改检测/配置）。
> 完整数据：`build/tmp/parity_geometry/parity_geometry.{json,md}`；
> 证据副本：`assessment/review/20261129parity/evidence/`；
> 规格与优先改造点：`docs/archive/plan/20261129unified_geometry_plan.md` §8。
> 复现：
> ```powershell
> .venv/Scripts/python.exe tools/assessment/parity_report.py `
>   --out build/tmp/parity_geometry `
>   --evidence-root assessment/review/20261129parity/evidence --json
> ```

## 样本
P_scan = kletka（65 cells/17 systems/3 pages）；V_video = hanabi（69/13/2）；
V_row = da_shi_sui_xiong_kou 新 17 图（188/45/6；skeleton warnings 109）。

## 关键分布（p10/p50/p90）

| 指标 | P_scan | V_video | V_row |
|---|---|---|---|
| deg（px） | 17/17/17 | 17/17/17 | 20/21/21 |
| staff_spacing/deg | 1.0/1.0/1.0 | 1.0/1.0/1.0 | 0.976/0.976/1.0 |
| tab_spacing/deg | 1.47/1.47/1.53 | 1.47/1.53/1.53 | 1.38/1.43/1.50 |
| line_thickness_deg | 0.059/0.059/0.059 | 0.059/0.059/0.059 | 0.095/0.143/0.150 |
| notehead_height_deg | 0.82/0.94/1.12 | 0.82/1.06/1.18 | 0.85/1.00/1.10 |
| stem_width/deg | 0.118/0.118/0.176 | 0.118/0.176/0.235 | 0.095/0.143/0.150 |
| tab_line_coverage | 0.76/1.0/1.0 | 0.83/1.0/1.0 | 0.86/1.0/1.0 |
| contrast | 0.84/0.93/0.97 | 0.84/0.90/0.93 | 0.88/0.93/0.95 |

## 同一绝对阈值的 P/V 含义不一致项（spread ≥0.20）
- 印刷号 P 搜索带 `[0.35,2.60]deg`：通过率 0.924 / 0.885 / 0.600（V_row 明显低）。
- 印刷号 V 字号带 `[0.80,1.70]deg`：0.788 / 0.455 / 0.160（若把 V 带套到 P，P 数字会被大量预滤掉）。
- 符干宽 `≤2px`：0.758 / 0.261 / 0.393（V 符干量化到 2–4px，px 门在 V 上几乎失效）。

## parity 断言
- 通过：staff_spacing/deg、tab_spacing/deg、line_thickness_deg 绝对差。
- 未通过：notehead_height_deg P↔V_video 中位比 1.125（V 偏大 12.5%，bbox 受线厚影响）；
  printed_digit_height_deg P↔V_row 0.486（代理量 + V_row 印刷号链覆盖不足，188 cells 仅 25 个样本）。

## 优先改造点（详见 plan §8.5）
1. `printed_number.cpp:128-132` + `configs/skeleton.toml:169-170`：删除 V 字号预滤，改统一“数字高/deg + 面积/长宽比”。
2. `printed_count.cpp:225-228`：粗条厚 P 0.20/V 0.35deg 两套门合并为“≥3×实测线厚”。
3. `beam_scan.cpp:208,227-231`：符干宽/梁厚 ratio 的 px 基准改 `stem_width/deg`（0.08–0.15deg 挡位）。
4. `head_templates.*` + `head_scan.cpp:36-59`：模板尺度/WZNCC 门改按符头几何比；notehead 高度 P/V_video 差 12.5% 需统一。
5. `skeleton/api.cpp:591-782`：UI 伪小节合并的 video_scale 分支改由 purify UI mask + `ui_ratio` 驱动（本 dump P 的 ui mask 反而高于 V，说明类标签不是可靠判据）。

## 限制
- 每组仅 1 首曲子；用于组间中位对比，不代表全语料分布。
- 印刷号字号为代理量；blur_proxy 对 V_row 失效（线行检测不足），需换定义。
- 工具只读 dump；未改生产代码/配置，未 git commit。
