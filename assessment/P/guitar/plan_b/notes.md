# plan_b（P，Plan_B）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：Plan_B；license：internal-only。
- 原 GP（含内嵌音频）：`Plan_B.gp`（sha256 `2dcb4e78dc58632c72eb9d0fd38fe4ea7a322df467264665f50858686e6a2e7a`，14051031 bytes）。
- `source/plan_b.gp`：去音频 score-only GP 副本（源 `Plan_B.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `c3cab7e08a3f2cbbdce645a59725d90e39651676241843c37e493c00ca1d741f`，83852 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- GP-only synthetic：无原始 PDF；输入图由 gp_score/Plan_B.gp 经 alphaTab 渲染（16 页，4958x7016）；源 GP 仅有 Distortion Guitar 轨（无 bass 轨），故 instrument=guitar、strings=6、meta.clef=treble；tuning 最低→最高 [40,45,50,55,59,64]；tempo 142；拍号 1/4@m1 → 4/4@m2；232 小节 / 2226 音。

## truth 与转换

- `truth/plan_b.json`：alphaTab 读取 guitar 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；232 小节 / 2226 音 / 105 tie-in / 254 休止 beat / 92 slide / 22 hammer。
- truth JSON 转写源：`Plan_B.gp`，sha256 `c3cab7e08a3f2cbbdce645a59725d90e39651676241843c37e493c00ca1d741f`，83852 bytes，guitar 轨 `Distortion Guitar`，gp_bars=232。
- `truth/plan_b.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=232、tempo=142、strings=6、tuning_midi=[64, 59, 55, 50, 45, 40]、拍号变化 m1=1/4、m2=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_016.png（共 16 页；由 score-only GP 经 alphaTab 1.8.4（LayoutMode.Page，staff+TAB）→ Chrome printToPDF → pdftoppm 600dpi 渲染为 4958x7016 RGB PNG，非 PDF 导出；见 staged/gp_render_report.md）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..232，display_cells=232、sum_multi_rest=232、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=232、展开小节=232、scope 内音数=2226；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:49`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`dd75d03ba786…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/plan_b.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/plan_b.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=treble`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=142；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `596d8620eee9d28eb85a120f9c1714a2433ea5e303c1a71043e65a71959a25de`，5828 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/plan_b.gp`（sha256 `80c8769eb1a83305e130b4cabed4fc0de75e1e9ec59cb562dc2ac54200c07864`，7178 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/plan_b.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
