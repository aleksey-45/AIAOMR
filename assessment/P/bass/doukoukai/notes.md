# doukoukai（P，同好会）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：同好会；license：internal-only。
- 原 PDF：`同好会.pdf`（sha256 `5d8868ffd1c7a2598acf38b9fdd1a77a7ac7d21afd600a64c1f313d571089e67`，625009 bytes）。
- 原 GP（含内嵌音频）：`同好会.gp`（sha256 `42b48e1846f7138f1e0f414f560d6f51a6a54d73830a4f1b9ab6b2de1594281b`，4125368 bytes）。
- `source/doukoukai.pdf`：原文件 `同好会.pdf` 的同内容副本；sha256 `5d8868ffd1c7a2598acf38b9fdd1a77a7ac7d21afd600a64c1f313d571089e67`，625009 bytes。
- `source/doukoukai.gp`：去音频 score-only GP 副本（源 `同好会.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `759f1de48ecf2a5d4e6f2265428fa8c215891364d1ca837a6f507ed6a7b2d4a5`，69722 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 无标题/artist；Acoustic Bass、Standard tuning、tempo 131、打印 1..136；采用 同好会.gp（Acoustic Bass 轨，136 小节）。あいつら全員同窓会.gp（7 轨全乐队、有标题、136 小节/tempo 131）是另一首/另一版，未采用。

## truth 与转换

- `truth/doukoukai.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；136 小节 / 906 音 / 18 tie-in / 96 休止 beat / 93 slide / 43 hammer。
- truth JSON 转写源：`同好会.gp`，sha256 `759f1de48ecf2a5d4e6f2265428fa8c215891364d1ca837a6f507ed6a7b2d4a5`，69722 bytes，bass 轨 `Acoustic Bass`，gp_bars=136。
- `truth/doukoukai.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=136、tempo=131、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_007.png（共 7 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..136，display_cells=136、sum_multi_rest=136、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=136、展开小节=136、scope 内音数=906；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:48`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`0c9ab9235fff…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/doukoukai.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/doukoukai.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=131；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `4e7202372f3d935a536f49396220e3729258c7717395bb59606ab0473acc58ad`，4002 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/doukoukai.gp`（sha256 `27a4879bfb3126eb48a7bb3bdb38cd9029a5beb129b387012b5800579af51ee6`，5398 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/doukoukai.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
