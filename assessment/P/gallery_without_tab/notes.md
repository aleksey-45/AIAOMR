# gallery_without_tab

- 定位：`staff_gallery` 的**纯 staff（无 TAB）全页 P 测试单元**；`rows=["staff"]`，`strings=4`。
- 来源：`assessment/P/staff_gallery` 的 3 页原图（4960×7015，600dpi，GP8 导出）。
- 生成方式：把每个 system 的 TAB 弦线带整行白掉（原分辨率；只擦 TAB 区域，staff/title/小节线/音符像素不动）。
  - 白掉的矩形记录在 `whiteout.json`（页面坐标，[x0,y0,x1,y1]）。
  - 生成脚本/证据：`build/tmp/omr_benchmark/build_full_whiteout.py`，中间产物 `build/tmp/staff_gallery_whiteout/pages/`。
  - 原始 gallery 的 TAB 坐标来自其 skeleton；映射到原图用的 purification 变换见 `build/tmp/omr_benchmark/build_clean_strips.py`（page1 0.857142857 / page2,3 0.833333333；偏移 71,276 / 135,237 / 135,232）。
- 真值：与 `staff_gallery` 完全相同（原样复制，不改 truth）：`truth/staff_gallery.gp5`（88 小节，bass TAB）、`truth/staff_symbols_truth.json`（648 notes / 78 rests / 88 bars）。
- 用途：让 AIAOMR（`--rows staff --strings 4`）和 homr / Audiveris / SMT / oemer 在同一批**整页、无 TAB** 图上运行；不得用于 TAB 路径回归（TAB 路径仍用 `staff_gallery`）。
- 注意：这是派生单元；truth 仍是 GP8 源派生，不是独立人工标注。首 3 页标题/Standard tuning 文本保留（不影响 staff-only 任务）。
- 检查：`tools/assessment/check_units.py` 报 ready。评测结果（2026-12-24，同一批整页纯 staff 图）见
  `build/tmp/omr_benchmark/gallery_without_tab_*.md` 与 `build/tmp/omr_benchmark/final/report.html`：
  AIAOMR 整页（`--rows staff --strings 4`，bench/pure-staff）23 systems / 88 cells / 648 heads；
  homr、Audiveris、SMT-fp、oemer 均在同一 unit 原图上运行，结果表与限制见报告。
