# moujiki_natsu（P，もうじき夏が終わるから）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：もうじき夏が終わるから；license：internal-only。
- 原 PDF：`もうじき夏が終わるから_n-buna.pdf`（sha256 `09a45d3170aaa8baf5c6b32ce533a2defac7e116a48948d2d23706e4e625b06b`，390978 bytes）。
- 原 GP（含内嵌音频）：`もうじき夏が終わるから_n-buna.gp`（sha256 `b2c4ad690ea3d6a04e65a887e67e60fee112e3476548c448d891bf9efeeebe59`，171957605 bytes）。
- `source/moujiki_natsu.pdf`：原文件 `もうじき夏が終わるから_n-buna.pdf` 的同内容副本；sha256 `09a45d3170aaa8baf5c6b32ce533a2defac7e116a48948d2d23706e4e625b06b`，390978 bytes。
- `source/moujiki_natsu.gp`：去音频 score-only GP 副本（源 `もうじき夏が終わるから_n-buna.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `28484e8ba3be6557bc122b9efe6320eba6d2f21e42d353b65237a8f55d3033ca`，24779 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 标题/artist 为 もうじき夏が終わるから / n-buna，Dropped D，tempo 120，打印 1..156；采用 もうじき夏が終わるから_n-buna.gp 的转写（truth_moujiki_natsu.json / structure_moujiki_natsu.gp；574 notes，fret 0..6，A minor，与 PDF bar8=0 0 0 0 0 3 0、bar11=0 0 0 5 3 的 TAB 一致）。因为夏日将终.gp（truth_moujiki_natsu_alt.json / structure_moujiki_natsu_alt.gp）是另一份转写（579 notes、C major、bar49 1:-1 与 bar128 1:-2 共 4 个负 fret），与 PDF 不符，未采用。 【PDF 校正 2026-12-21】bars 132–135 的 GP truth 与 PDF 印刷 TAB 不一致（主 GP 每个音高 1 品；因为夏日将终.gp 在 132–134 与 PDF 逐音一致，bar135 为最低弦 7 7 7 5 5 9 7 ≠ PDF A 弦 0 0 0 0 0 3 0）。已按 PDF（输入）修正 truth bars 132–135：132=3 3 3 0 3、133=5 5 5 5 5 0 5、134=2 2 0 1 0、135=A 弦 0 0 0 0 0 3 0；仅改 note.string/fret，ticks/duration/rest 不变，总音数仍 574；详见 truth JSON 的 pdf_corrections 与 eval 诊断。

## truth 与转换

- `truth/moujiki_natsu.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；156 小节 / 574 音 / 0 tie-in / 124 休止 beat / 0 slide / 0 hammer。
- truth JSON 转写源：`もうじき夏が終わるから_n-buna.gp`，sha256 `28484e8ba3be6557bc122b9efe6320eba6d2f21e42d353b65237a8f55d3033ca`，24779 bytes，bass 轨 `Bass guitar`，gp_bars=156。
- `truth/moujiki_natsu.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=156、tempo=120、strings=4、tuning_midi=[43, 38, 33, 26]、拍号变化 m1=4/4、调号变化 m1=0 minor、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_005.png（共 5 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..156，display_cells=156、sum_multi_rest=156、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=156、展开小节=156、scope 内音数=574；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:48`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`83b9ddb70a08…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/moujiki_natsu.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/moujiki_natsu.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=120；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `cb1abc8a19eed844cd150626246779ff0380a85b02bd156613e6fcc35eac9c9e`，4392 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/moujiki_natsu.gp`（sha256 `62d8b56b924b8623a3d98700c6b471747713798e35f7c465ce00a2fd77f10b47`，5812 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/moujiki_natsu.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
