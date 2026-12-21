# aitsura_zenin_dousoukai（P，あいつら全員同窓会）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：あいつら全員同窓会；license：internal-only。
- 原 GP（含内嵌音频）：`あいつら全員同窓会.gp`（sha256 `7587a69916b5ac4febda86b8582757e82b7b600e2f5f16d1100aee344e308b49`，124718 bytes）。
- `source/aitsura_zenin_dousoukai.gp`：去音频 score-only GP 副本（源 `あいつら全員同窓会.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `464966a6a02b162eeeefc0ed0c94fc2fa495668d5ab470a1acd5c23841b228a6`，123582 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- GP-only synthetic：无原始 PDF；输入图由 gp_score/あいつら全員同窓会.gp 经 alphaTab 渲染（7 页，4958x7016；源 staff 仅 TAB，渲染时强制 staff+TAB），取轨 'Bass'（track 2）；136 小节；tempo 131；4 弦标准调弦。与 P/doukoukai（同好会.gp，Acoustic Bass）是不同编配（73/136 小节逐音一致），未混用。

## truth 与转换

- `truth/aitsura_zenin_dousoukai.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；136 小节 / 874 音 / 3 tie-in / 113 休止 beat / 87 slide / 42 hammer。
- truth JSON 转写源：`あいつら全員同窓会.gp`，sha256 `464966a6a02b162eeeefc0ed0c94fc2fa495668d5ab470a1acd5c23841b228a6`，123582 bytes，bass 轨 `Bass`，gp_bars=136。
- `truth/aitsura_zenin_dousoukai.gp5`：PyGuitarPro 生成的仅结构 stub（gp5_measures=136、tempo=131、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_007.png（共 7 页；由 score-only GP 经 alphaTab 1.8.4（LayoutMode.Page，staff+TAB）→ Chrome printToPDF → pdftoppm 600dpi 渲染为 4958x7016 RGB PNG，非 PDF 导出；见 staged/gp_render_report.md）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..136，display_cells=136、sum_multi_rest=136、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=136、展开小节=136、scope 内音数=874；gated=True、record_only=False；`frozen_at` 字段沿用该函数的 `2026-11-17`（文件内容中的固定值，不是生成日期）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_gp5(truth/aitsura_zenin_dousoukai.gp5))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/aitsura_zenin_dousoukai.json))`：0 errors。
- truth JSON ↔ structure GP5 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure GP5 stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（GP5 stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=131；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。
