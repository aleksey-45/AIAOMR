# seiza_ni_naretara（P，星座になれたら）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：星座になれたら；license：internal-only。
- 原 PDF：`星座になれたら.pdf`（sha256 `17888bbd754d6bb6bc1c72c98c1ed4ffee0aa89d56af911f8c46bf5966124684`，816139 bytes）。
- 原 GP（含内嵌音频）：`星座になれたら.gp`（sha256 `cb9e497be40afed67db154526ca133e37787b533fc882bde91580d0b29bd6604`，32284 bytes）。
- `source/seiza_ni_naretara.pdf`：原文件 `星座になれたら.pdf` 的同内容副本；sha256 `17888bbd754d6bb6bc1c72c98c1ed4ffee0aa89d56af911f8c46bf5966124684`，816139 bytes。
- `source/seiza_ni_naretara.gp`：去音频 score-only GP 副本（源 `星座になれたら.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `5a0a95c2bf1cebc85e34d45f042f35fc02d6068d6c0d3de3222be0f9915e2688`，32158 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 打印 1..131；GP 131 小节；bass 轨 'Electric Bass'；Tune down 1/2 step：open strings 42/37/32/27（truth tuning 最低→最高 [27,32,37,42]）；拍号 4/4 → 2/4@m108 → 4/4@m109。

## truth 与转换

- `truth/seiza_ni_naretara.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；131 小节 / 953 音 / 12 tie-in / 132 休止 beat / 58 slide / 34 hammer。
- truth JSON 转写源：`星座になれたら.gp`，sha256 `5a0a95c2bf1cebc85e34d45f042f35fc02d6068d6c0d3de3222be0f9915e2688`，32158 bytes，bass 轨 `Electric Bass`，gp_bars=131。
- `truth/seiza_ni_naretara.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=131、tempo=123、strings=4、tuning_midi=[42, 37, 32, 27]、拍号变化 m1=4/4、m108=2/4、m109=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_005.png（共 5 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..131，display_cells=131、sum_multi_rest=131、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=131、展开小节=131、scope 内音数=953；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:49`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`eaa4e831c2e3…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/seiza_ni_naretara.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/seiza_ni_naretara.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=123；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `bd30781d4b57895787fb22c5a585e1b5f3dc4cb757cbdf122990c0b89b7af66d`，3925 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/seiza_ni_naretara.gp`（sha256 `a2a1297c176cdf998afb1fa1ae726b0ccc0f91989cdbebf3ee9a8fe7b7084dcc`，5332 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/seiza_ni_naretara.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
