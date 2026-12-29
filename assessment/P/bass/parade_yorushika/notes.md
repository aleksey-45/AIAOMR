# parade_yorushika（P，パレード）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：パレード；license：internal-only。
- 原 PDF：`パレード.pdf`（sha256 `8e60cd9265f7c5abdf49d60958e6d849addc24cf9f963da4e31a05529dae90e6`，102803 bytes）。
- 原 GP（含内嵌音频）：`パレード.gp`（sha256 `6feaf5ad4e830396d5982dd9dda4fd6d3d044d435e78100968bcb2df80f5eee0`，22561 bytes）。
- `source/parade_yorushika.pdf`：原文件 `パレード.pdf` 的同内容副本；sha256 `8e60cd9265f7c5abdf49d60958e6d849addc24cf9f963da4e31a05529dae90e6`，102803 bytes。
- `source/parade_yorushika.gp`：去音频 score-only GP 副本（源 `パレード.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `61eac93ee1897c705736af5b4372902f7560326d6354aaf906c0d752b6ba1ebd`，22430 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 打印 1..138；GP 138 小节；bass 轨 'Electric Bass'；调号 2 sharps（D major，fifths=2）；tempo 110。与既有 assessment/P/piano/parade（钢琴 dev-only）不是同一单元。

## truth 与转换

- `truth/parade_yorushika.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；138 小节 / 551 音 / 2 tie-in / 68 休止 beat / 24 slide / 2 hammer。
- truth JSON 转写源：`パレード.gp`，sha256 `61eac93ee1897c705736af5b4372902f7560326d6354aaf906c0d752b6ba1ebd`，22430 bytes，bass 轨 `Electric Bass`，gp_bars=138。
- `truth/parade_yorushika.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=138、tempo=110、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=2 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_006.png（共 6 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..138，display_cells=138、sum_multi_rest=138、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=138、展开小节=138、scope 内音数=551；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:49`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`9183abf87e62…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/parade_yorushika.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/parade_yorushika.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo：truth JSON 仅记录初始 tempo=110；逐小节 tempo 变化若原谱存在则未进入 expected 硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `4338e7498f24668ffc1279514e0b345c08f978c2dfe98a62a2771aaba8c969af`，4047 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/parade_yorushika.gp`（sha256 `7bb0b8cfcff4d4d0fc6393e849cbfea9b9476104ffeeaed222b15a497a760d38`，5445 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/parade_yorushika.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
