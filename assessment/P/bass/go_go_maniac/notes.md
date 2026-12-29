# go_go_maniac（P，GO! GO! MANIAC）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：GO! GO! MANIAC；license：internal-only。
- 历史来源（已不在工作树）：旧版 9 轨 GP 二进制（sha256 `870d75266310d831cdece4a1d06ccad166ffb1ed29fabb0b4f9de89c1b25c559`，162481 bytes；git 历史可追溯）。
- `source/go_go_maniac.gp`：上述来源经 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转写的 9 轨 GP7 容器；sha256 `daabd8cf891c2541fd7cfcfc906a6bd209b3faf106cf2cc0e3199613c6a9fb7b`，286205 bytes；旧 source 文件已删除。alphaTab 逐轨 name/program/staff/tuning/tie/hammer/slide/legato/时值签名 9/9 与原件一致。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- GP-only synthetic：无原始 PDF；输入图由历史 9 轨来源（sha256 `870d75266310d831cdece4a1d06ccad166ffb1ed29fabb0b4f9de89c1b25c559`）经 alphaTab 渲染（10 页，4958x7016），取轨 'Bass (Akiyama Mio)'；254 小节；tempo 240；4 弦标准调弦；9 次调号变化（fifths -4→2→-4→2→-4→0→2→-4→2 @m1/33/69/92/129/178/180/191/218）。

## truth 与转换

- `truth/go_go_maniac.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；254 小节 / 1230 音 / 66 tie-in / 181 休止 beat / 106 slide / 45 hammer。
- truth JSON 转写源：历史 9 轨 GP 二进制（sha256 `870d75266310d831cdece4a1d06ccad166ffb1ed29fabb0b4f9de89c1b25c559`，162481 bytes，bass 轨 `Bass (Akiyama Mio)`，gp_bars=254）；迁移后 `source/go_go_maniac.gp`（sha256 `daabd8cf891c2541fd7cfcfc906a6bd209b3faf106cf2cc0e3199613c6a9fb7b`，286205 bytes）的 bass 轨 alphaTab 读回 254 小节 / 1230 音 / 66 tie-in / 106 slide / 45 hammer 与 JSON 一致；truth JSON `source` 更新为 `.gp` 的 sha/bytes，`original_sha256` 保留原值。
- `truth/go_go_maniac.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 `.gp` stub（sha256 `572c7de0afec7aa0c92185d3bdab3a94b6538064cfa03242a6a3d031e7ed1754`，7739 bytes）（truth_measures=254、tempo=240、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=-4 major、m33=2 major、m69=-4 major、m92=2 major、m129=-4 major、m178=0 major、m180=2 major、m191=-4 major、m218=2 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_010.png（共 10 页；由 score-only GP 经 alphaTab 1.8.4（LayoutMode.Page，staff+TAB）→ Chrome printToPDF → pdftoppm 600dpi 渲染为 4958x7016 RGB PNG，非 PDF 导出；见 staged/gp_render_report.md）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..254，display_cells=254、sum_multi_rest=254、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=254、展开小节=254、scope 内音数=1230；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:48`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`9e57f21f6c13…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/go_go_maniac.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/go_go_maniac.json))`：0 errors。
- truth JSON ↔ structure `.gp` 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure `.gp` stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（`.gp` stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=240；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧 source 文件（已删除；sha256 `870d75266310d831cdece4a1d06ccad166ffb1ed29fabb0b4f9de89c1b25c559`，162481 bytes）→ `source/go_go_maniac.gp`（sha256 `daabd8cf891c2541fd7cfcfc906a6bd209b3faf106cf2cc0e3199613c6a9fb7b`，286205 bytes）；alphaTab 逐轨 9/9 签名一致，纯 Python GPIF reader 读回 9 轨/254 小节/轨名/tuning 一致。
- 旧仅结构 truth（已删除；sha256 `4794415313983fbb095a010495c9e040a7067e2fdaa4af1435c52d5f48947b94`，6281 bytes，空结构 stub）→ `truth/go_go_maniac.gp`（sha256 `572c7de0afec7aa0c92185d3bdab3a94b6538064cfa03242a6a3d031e7ed1754`，7739 bytes）；measure truth 仍 `truth/go_go_maniac.json`（未改逐音事实，`source` 指向 `.gp` 新 sha/bytes 并保留 original_sha256）。
- truth JSON ↔ source bass 轨交叉校验：254 小节 / 1230 音 / 66 tie-in / 106 slide / 45 hammer 一致；expected 仅 `truth.path` 更新，`make_expected --check` 0 errors。
