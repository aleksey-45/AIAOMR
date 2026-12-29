# yuushinron（P，有心論）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：有心論；license：internal-only。
- 原 GP（含内嵌音频）：`ずっと真夜中でいいのに。-有心論.gp`（sha256 `88c25e32b4ec18c875f3ffa91ffb1a79761370339050d2ff8a8465a00bc74d1f`，10295806 bytes）。
- `source/yuushinron.gp`：去音频 score-only GP 副本（源 `ずっと真夜中でいいのに。-有心論.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `b5951455f019435fe96797ba670e0c0a3b7837d19145749086136c4e338893a5`，32172 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- GP-only synthetic：无原始 PDF；输入图由 gp_score/ずっと真夜中でいいのに。-有心論.gp 经 alphaTab 渲染（5 页，4958x7016），取轨 'Electric Bass (finger)'；146 小节；tempo 143；4 弦标准调弦；渲染页含多小节休止，display_model 以 staged/layout/yuushinron.display.json 为准。

## truth 与转换

- `truth/yuushinron.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；146 小节 / 651 音 / 36 tie-in / 106 休止 beat / 33 slide / 24 hammer。
- truth JSON 转写源：`ずっと真夜中でいいのに。-有心論.gp`，sha256 `b5951455f019435fe96797ba670e0c0a3b7837d19145749086136c4e338893a5`，32172 bytes，bass 轨 `Electric Bass (finger)`，gp_bars=146。
- `truth/yuushinron.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=146、tempo=143、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_005.png（共 5 页；由 score-only GP 经 alphaTab 1.8.4（LayoutMode.Page，staff+TAB）→ Chrome printToPDF → pdftoppm 600dpi 渲染为 4958x7016 RGB PNG，非 PDF 导出；见 staged/gp_render_report.md）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=explicit`（explicit_runs=4 条），`truth_scope=full` 1..146，display_cells=102、sum_multi_rest=146、p0_marks.multi_rests=4 段；`frozen_at=2026-12-21`。
- 多小节休止段（来自 display_model.explicit_runs）：cell1(printed=1,count=23)、cell19(printed=41,count=4)、cell76(printed=101,count=8)、cell81(printed=113,count=13)。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=102、展开小节=146、scope 内音数=651；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:49`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`db79b302c5ed…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/yuushinron.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/yuushinron.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=143；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=explicit`：多小节休止 4 段，按 spec/layout 的 explicit_runs 压缩；图面依据见 spec display_model.evidence / staged/layout；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `27c2e2c8408dbb85d56fd4c2e02ae3e615351d1f1645cdfcbfba15ba1dab5375`，4193 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/yuushinron.gp`（sha256 `60017b1a2bad83c1336a6629002d38fe5d7bfacef9b7a11634892a44d6253592`，5601 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/yuushinron.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
