# T22 临时记号 BLSME 模板与旧真实裁片删除（2026-12-23）

- 状态：**完成**；lead 构建 `aiaomr_measure_tests` **94 cases / 12,061 assertions exit 0**
  （含本任务 2 个新 TEST_CASE 与 T02 的 5 个 kernel 测试），current staff truth **5/5**。
  T24 registry 重建/最终 freeze 留后续（本环境未跑 CMake/ctest，由 lead 执行）。
- 任务：task-16（T22）；写作用域 `src/measure/staff/marks/**`、`src/measure/tests/**`
  （另：仅删除旧模板对应的 `tools/file_size_tiers.py` 条目、新增本任务测试条目）。
- 依赖：T01 资产（[20261223_t01_blsme_assets.md](20261223_t01_blsme_assets.md)）、
  T02 共用内核（`aiaomr/common/glyph_match/**`，task-15 已完成；与 T22 合计 measure tests
  94 cases / 12,061 assertions green）。
- **未使用真实裁片/真实页面选阈值**；旧真实裁片模板已删净；未保留旧模板 fallback / A/B 分支。
- 未改 `include/aiaomr/measure/api.hpp`、`src/measure/staff/rest/**`、其它 marks 文件或 CLI。

## 1. 实际实现（marks-only）

`src/measure/staff/marks/accidental_scan.cpp`（M 档，388 行）：

- 模板改为 T01 BLSME 5 原型：`sharp` 1（`sharp_0`）、`flat` 2（`flat_0/1`）、`natural` 2
  （`natural_0/1`），通过 `common::glyph_match::clef_acc_binary_prototypes()` 懒加载；每个候选
  `bbox` 用 `resample_binary_template` 重采样到框尺寸、`score_binary_at` 做 1px 容差 binary F1。
- **proposal → verify**：每类 0 号为 proposal，先过 proposal 松门；通过后对同类全部原型取 max 作为
  verify（proposal 也参与 verify；flat/natural 各 2 原型）；跨候选 kind（sharp/flat/natural）取
  top/second，`margin = top.score - second.score`。单 kind 存活时 `second=0`。
- 几何门（width/height/area/aspect）、`remove_thin_ledger_lines`、连通域、关联/白环豁免/调号排除逻辑
  全部保留；仍读 `options` 的几何字段。
- **♭ vs 八分休止复判保留**：同一 bbox 上 BLSME rest 银行 eighth proposal（`rest::eighth_rest_glyph()`）
  用现有 `templ::resample_template/score_at` 复评；`rest_score.score >= top.score + 0.02` 视为休止。
- 旧真实裁片模板/旧分支删除（无引用残留）：
  - `src/measure/staff/marks/accidental_templates.hpp`
  - `src/measure/staff/marks/accidental_templates.cpp`
  - `src/measure/staff/marks/accidental_template_data.inc`
- `options.accidentals.{coverage_min, precision_min, score_min, margin_min}`（旧 `.82/.78/.86/.02`）
  marks 侧不再读取；字段仍在 `api.hpp`（不在 T22 作用域），待 T24/T16 统一清理。

## 2. 新阈值（marks 内具名常量；T24 登记/最终 freeze）

| 常量 | 值 | 用途 | 合成推导（T01 `clef_acc_validation`） |
|---|---:|---|---|
| `kAccidentalProposalMinCoverage` | 0.60 | proposal 初筛 | closed moderate 正样本 proposal 最低 coverage .660（flat）− .06 |
| `kAccidentalProposalMinPrecision` | 0.65 | proposal 初筛 | 最低 precision .734（natural）− .084 |
| `kAccidentalProposalMinScore` | 0.68 | proposal 初筛 | 最低 F1 .714（natural）− .034 |
| `kAccidentalVerifyMinCoverage` | 0.80 | verify 全原型 max 后 top | LOO mild 正样本最低 .811（flat）− .011 |
| `kAccidentalVerifyMinPrecision` | 0.80 | 同上 | LOO mild 最低 .858（natural）− .058 |
| `kAccidentalVerifyMinScore` | 0.85 | 同上 | LOO mild 最低 .874（flat）− .024 |
| `kAccidentalVerifyMinMargin` | 0.025 | top vs second kind | LOO mild 最低 .031（natural）− .006 |
| `kAccidentalRestOutscoreMargin` | 0.02 | ♭/八分休止复判 | 旧复判 margin 原值保留（值/行为不变）；见下 |

mild = `clean, noise_005, noise_012, blur_08, dilate, jpeg_q50, rotate_p2, rotate_m2`；
LOO = 留一字体（held-out font）银行，作未见字体下界；`erode`/`blur_15` 等 stress 不作门校准。
旧 `.82/.78/.86/.02` **未复用**；新 verify 门整体按"LOO mild 正样本最低值留余量"取，且
coverage/score 比旧门更松、precision 略高、margin 略高。

**证据要点**（来自 `build/tmp/font_study/clef_acc_validation/scores.jsonl` / `validation_digest.json`）：

- closed mild 正样本最低：coverage sharp .950 / flat .887 / natural .921；precision
  .880/.912/.922；F1 .932/.940/.952；margin .109/.215/.061。
- LOO mild 正样本最低：coverage .947/.811/.905；precision .884/.868/.858；F1 .939/.874/.914；
  margin .103/.209/.031（顺序 sharp/flat/natural）。
- closed moderate（+ low_contrast/pixelate）正样本最低：coverage .713/.887/.697；precision
  .743/.912/.742；F1 .728/.940/.719；margin .053/.215/−.049（1 个 natural→sharp 错分）。
- proposal-only（0 号原型）closed moderate 最低：coverage .660（flat）/ precision .734（natural）/
  F1 .714（natural）→ proposal 门取 .60/.65/.68。
- stress（erode+blur_15）：acc 组 top1 94/150（closed，binary F1）；组内 margin 可为负 → 不得用
  stress 定门，只记低质量退化限制。
- **flat vs eighth-rest 硬负**：flat 银行 F1 在 90 个 rest8th 硬负样本上 closed .368–.525 / LOO
  .377–.516；同条件 flat 正样本 closed .940–1.000 / LOO .846–1.000（空隙 ~.415/.330）。
  复判门保留作形状保护；T01 合成集上 proposal 门已能拒 rest8th（proposal F1 .48–.61 < .68），
  因此实际触发率可能很低，需在真实 `accidental_scan` 候选上回归观察（未 measured）。

## 3. 单测（NEW `src/measure/tests/unit/test_accidental_blsme.cpp`，S 档 86 行）

- `accidental: BLSME 5 prototypes classify sharp/flat/natural at deg=17`：用 T01 原型按
  `image_*_px_at_17` 渲染 sharp_0、flat_0、flat_1、natural_0、natural_1 的合成 staff 图，走
  `find_accidental_glyphs`（含 `remove_thin_ledger_lines`、连通域、尺寸门、proposal→verify、
  margin、rest 复判）→ 各返回 1 个 glyph，kind 正确、confidence ≥ .85。
- `accidental: eighth-rest glyph is rejected by flat-vs-rest gate`：用 BLSME rest eighth proposal
  rows 渲染 18×30 合成图（尺寸/面积/aspect 在 accidental 几何带内）→ `find_accidental_glyphs`
  返回空。
- 预期已用 Python 复刻同一 proposal/verify/margin 门核过：5 个 native 合成 glyph 分数 1.0、
  margin .176–1.0；eighth-rest proposal F1 .481–.614 未过 proposal 门。
- T22 未新增真实裁片/truth 依赖；测试只读 T01 静态原型 + BLSME rest 常量。

## 4. 验证记录（本环境）

- g++ `-std=c++20 -Wall -Wextra -fsyntax-only -DOPENCV_DISABLE_THREAD_SUPPORT -Iinclude
  -Ithird_party/include -Ithird_party/opencv/build/include`：`accidental_scan.cpp`、新测试均 exit 0
  （`OPENCV_DISABLE_THREAD_SUPPORT` 仅规避 MinGW 下 OpenCV 头的 `std::recursive_mutex` 编译问题）。
- `check_layers.py` / `check_format.py`：无 T22 文件报错（当前报错来自 writers/assemble/T16 等
  并行任务文件）；`ruff` 不涉及。
- 旧模板引用扫描：`accidental_templates|accidental_template_data|sharp_template|flat_template|
  natural_template|match_template(` 在 `src/measure/**` 无残留。
- **lead 已执行**：`aiaomr_measure_tests` 94 cases / 12,061 assertions exit 0；current staff truth
  **5/5 pass**（含 staff_gallery / hanabi 的符头白环豁免与 hollow）。旧裁片删净、新测试通过。
  未由本环境单独跑 `tenshi` stress 与完整 P/V/S 评估；`tenshi` 为既有非门 stress，若后续失败
  按同一合成证据复核门值（先看 coverage/precision/F1/margin 具体失败项，不对单页特判）。

## 5. C4 / T24 交接

- 新增 constexpr 规则（`_layer_and_module` 扫描路径）预计 rule_id：
  `cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinCoverage`、
  `...kAccidentalProposalMinPrecision`、`...kAccidentalProposalMinScore`、
  `...kAccidentalVerifyMinCoverage`、`...kAccidentalVerifyMinPrecision`、
  `...kAccidentalVerifyMinScore`、`...kAccidentalVerifyMinMargin`、
  `...kAccidentalRestOutscoreMargin`。
- T02 迁移的 `kResponseMargin` 新规则预计 `cal.ce.common.glyph_match.binary_f1.kResponseMargin`
  （值 1e-4 不变）。
- `tools/calibration_registry.py --build` → `--strict-evidence` → `--freeze` 归 T24；T22 不改
  registry/evidence/px；px 新增 0。旧 `Accidentals` 四个门字段仍在 `measure/api.hpp`，
  registry 结构字段的清理/注释同步由 T24/T16 处理。
- 真实页阈值性能 **未 measured**；合成证据范围 = T01 BLSME 5 字体 × 5 尺度 × mild/moderate/
  stress 条件 + LOO；限制同 T01 报告。

## 6. 变更清单

- 修改：`src/measure/staff/marks/accidental_scan.cpp`（M，313→388 行）。
- 删除：`src/measure/staff/marks/accidental_templates.{hpp,cpp}`、
  `src/measure/staff/marks/accidental_template_data.inc`（旧真实裁片模板）。
- 新增：`src/measure/tests/unit/test_accidental_blsme.cpp`（S，86 行）。
- `tools/file_size_tiers.py`：+`src/measure/tests/unit/test_accidental_blsme.cpp`（S）；
  −`src/measure/staff/marks/accidental_templates.cpp`（S）。其余条目未动。
- 报告：本文。未提交（由 lead 统一提交）。
