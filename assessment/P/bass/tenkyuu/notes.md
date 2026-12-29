# tenkyuu（P，天球のMúsica）

本单元由 `build/tmp/bass_import/tools/build_assess_units.py` 从 staging 输入生成；`check_units` 静态检查通过，expected 已按 truth 冻结。

## 来源

- origin_name：天球 (そら) のMúsica；license：internal-only。
- 原 PDF：`天球 总 无伴奏 Final.pdf`（sha256 `d3b6e3726cc09a8ee1145c2fc0ab1f3c1b8883b5a951931ae24f4f39a27cbcc7`，408772 bytes）。
- 原 GP（含内嵌音频）：`天球 总 无伴奏 Final.gp`（sha256 `16e6c50d37bf664d07573ca73ca119989b231666fdbef144ea2b6d420fc3f34c`，59263 bytes）。
- `source/tenkyuu.pdf`：原文件 `天球 总 无伴奏 Final.pdf` 的同内容副本；sha256 `d3b6e3726cc09a8ee1145c2fc0ab1f3c1b8883b5a951931ae24f4f39a27cbcc7`，408772 bytes。
- `source/tenkyuu.gp`：去音频 score-only GP 副本（源 `天球 总 无伴奏 Final.gp`，与原始 sha256 不同，去音频/规范化版本）；sha256 `caab5fd6958588a082fe12f3007b1974aca6b56713c77d8334cbc169840224a6`，59147 bytes。
- 原 GP 的内嵌音频（如有）已剥离，不进入 truth/expected。
- PDF 打印 1..215，页面 tempo 标注 92 / 98 / 196 / 190 / 196；GP 215 小节，bass 轨 'Electric Bass'；tempo 变化 92@m1 → 98@m8 → 196@m9 → 190@m85 → 196@m137。

## truth 与转换

- `truth/tenkyuu.json`：alphaTab 读取 bass 轨转写（tuning 最低弦在前；`beats[].ticks` 为 960/quarter，measure loader 归一为 480/quarter）；215 小节 / 1158 音 / 75 tie-in / 27 休止 beat / 15 slide / 0 hammer。
- truth JSON 转写源：`天球 总 无伴奏 Final.gp`，sha256 `caab5fd6958588a082fe12f3007b1974aca6b56713c77d8334cbc169840224a6`，59147 bytes，bass 轨 `Electric Bass`，gp_bars=215。
- `truth/tenkyuu.gp`：旧版仅结构 truth 经 alphaTab 1.9.0 迁移的仅结构 .gp stub（truth_measures=215、tempo=92、strings=4、tuning_midi=[43, 38, 33, 28]、拍号变化 m1=4/4、调号变化 m1=0 major、empty_runs=1 段；无音符），只用于 skeleton/显示格结构。
- `images/`：page_001.png … page_009.png（共 9 页；PDF 经 pdftoppm -r 600 渲染为 4959x7017 RGB PNG（A4 595x842pt），未裁剪/未去页）。
- 无 `staff_truth`：staff 符号/符干/符梁/滑音弧评分不在本次归档范围。

## expected

- `expected/skeleton.json`：`layout_pending=true`，`pages/systems=null`，`display_model=none`（explicit_runs=0 条），`truth_scope=full` 1..215，display_cells=215、sum_multi_rest=215、p0_marks.multi_rests=0 段；`frozen_at=2026-12-21`。
- `expected/measure.json`：由 `build_measure_expected` 生成；cells=215、展开小节=215、scope 内音数=1158；gated=True、record_only=False；`frozen_at=2026-12-29T20:18:49`（v0.5.2 溯源回填的真实冻结时间）、expected_version=2、change_reason=`v0.5.2 traceability backfill`、truth_sha256=`037ccff11d54…`（truth 文件 sha256）。
- `expected/manifest.json`：`skeleton.json` 与 `measure.json` 的 sha256。

## 校验

- `expected.validate_expected(skeleton, truth.load_truth(truth/tenkyuu.gp))`：0 errors。
- `measure_expected.validate_measure_expected(measure, measure_truth_load.load_measure_truth(truth/tenkyuu.json))`：0 errors。
- truth JSON ↔ structure .gp 交叉校验（小节数 / 拍号 / 调号 fifths / tuning 集合 / 初始 tempo）：无差异。
- bar_mismatches：0（所有小节 sum(duration_ticks) == 拍号 bar_ticks）。
- 根目录 `tools/assessment/make_expected.py --check` 只扫描 `assessment/`；本单元放入 `assessment/P/` 后由 lead 复核。

## 已知限制

- truth 逐音事实来自 alphaTab JSON；结构事实来自 structure .gp stub；两者由同一 GP 转写，builder 已交叉校验上述结构字段。
- 无 `staff_truth`；`meta.clef=bass`、`clef_changes=[]`、`p0_marks` 的 barlines/repeat_counts/endings/navigations 均为 null（.gp stub 不编码导航/反复/结尾的视觉事实）。
- tempo 变化：truth JSON 记录 m8=98，m9=196，m85=190，m137=196；expected 只冻结初始 tempo=92，逐小节 tempo 变化不进入硬门。
- `display_model=none`：不做多小节休止压缩；pages/systems 图面布局待人工冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧仅结构 truth 二进制（sha256 `2091d7c36b7901fcd017f91b414784481eb91a794714d7276ee2e09b604a69e5`，5698 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/tenkyuu.gp`（sha256 `8772c1a2445530657649a6519f9b9d8967af250388776871f133989425b3c1f1`，6892 bytes）。
- 结构字段（小节数、空小节段、拍号/调号变化、tempo/tuning/轨）与旧 truth 完全一致；measure truth 仍 `truth/tenkyuu.json`（本次未改）；纯 Python GPIF reader 读回并过 `validate_expected` 0 errors。
