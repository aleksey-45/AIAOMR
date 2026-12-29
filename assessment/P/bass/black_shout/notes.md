# black_shout（P，BLACK SHOUT (Live ver.)）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：BLACK SHOUT (Live ver.)；license：internal-only。
- 原 PDF：`[BASS TAB] Roselia_BLACK SHOUT_Live ver.pdf`（sha256 `1911508fd069cd27a208143455bbd92f3609b24452a2a723a60c3be441bb2827`，328748 bytes）。
- 原 GP（含内嵌音频）：`[BASS TAB] Roselia_BLACK SHOUT_Live ver.gp`（sha256 `0f22b5c64d2e13fa60d109515bc93c4d99a9791a6129aaed6d5e480a5a7323bc`，47226599 bytes）。
- `source/black_shout.pdf`：原文件 `[BASS TAB] Roselia_BLACK SHOUT_Live ver.pdf` 的同内容副本；sha256 `1911508fd069cd27a208143455bbd92f3609b24452a2a723a60c3be441bb2827`，328748 bytes。
- `source/black_shout.gp`：去音频 score-only GP 副本（源 `[BASS TAB] Roselia_BLACK SHOUT_Live ver.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `b8dd56f8ecab5825e16d3341c04db02d6220a724e4e52cf2150f0bc7be83c798`，28812 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 打印 1..189；GP 190 master bars，bar1 为 anacrusis/pickup；truth 转写按 bar_offset=1 丢弃原 bar1，得到 189 小节（与印刷 1..189 对齐）；bass 轨 'Electric Bass'，tempo 185。

## truth 与转换

- `truth/black_shout.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；189 小节 / 832 音 / 42 tie-in / 106 休止 beat / 13 slide / 3 hammer。
- truth JSON 转写源：`[BASS TAB] Roselia_BLACK SHOUT_Live ver.gp`，sha256 `b8dd56f8ecab5825e16d3341c04db02d6220a724e4e52cf2150f0bc7be83c798`，28812 bytes，bass 轨 `Electric Bass`，gp_bars=190，bar_offset=1，dropped_anacrusis_bars=[1]。
- `truth/black_shout.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=189、tempo=185、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_005.png（共 5 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=explicit`（explicit_runs=4 条），`truth_scope=full` 1..189，display_cells=162、sum_multi_rest=189、p0_marks.multi_rests=4 段；`frozen_at=2026-12-21`。
- 多小节休止段（来自 display_model.explicit_runs）：cell1(printed=1,count=22)、cell8(printed=29,count=2)、cell113(printed=135,count=3)、cell131(printed=155,count=4)。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=162、展开小节=189、scope 内音数=832；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:48`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`d2746a392488…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/black_shout.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/black_shout.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=185；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=explicit`：多小节休止 4 段，按 spec/layout 的 explicit_runs 压缩；图面依据见 spec display_model.evidence / staged/layout；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `34a7e84f23d81830c63ef2c588d993bc85a66efc12631b71a763c6ab573197c7`，5018 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/black_shout.gp`（sha256 `95d58f6642b22c60086dbac401a597f1ad8b8569c33f35c8cd917579ea2090df`，6390 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/black_shout.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
