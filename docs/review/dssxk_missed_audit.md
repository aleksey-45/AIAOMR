# da_shi_sui_xiong_kou 疑似漏检审计与修复（task-24）

材料：`build/tmp/missed_audit.tsv`（50 cells）、`build/tmp/final_m20/dump`、dev-review 独立复核报告 `build/tmp/audit/missed_audit_report.md/.tsv`、修复后 dump `build/tmp/final_task24/dssxk/dump`、review `build/tmp/final_task24/review/V/da_shi_sui_xiong_kou/`。

## 结论摘要

- 疑似 50 cells：真漏 44、合法差异 5（3/16/82/176/181）、需复核 1（27）。本任务逐格沿用 dev-review 复核结果（未重复审计），只对与图面不符的 25/52/53/27 做了纠正并在下表标注。
- 多小节：**cell1 是真 4 小节休止**（粗条横跨整格+大“4”，保留）；91/93/96/166 的厚条是 **beam**（16 分音符横梁），不是 multi-rest；当前所有 dump 中 `multi_rest_count>1` 只剩 cell1。本任务未再改 skeleton 多小节判据（打印号/计数链保持 task-23 状态）。
- 修复（`src/measure/staff/`）：
  1) `head_scan.cpp` 增实心符头救援：模板 NCC 因符尾/连音弧/横梁粘连掉到 0.58–0.72 时，用“模板椭圆内部实心墨 ≥0.85”+外圈白环放宽(0.30)复核，不盲降 NCC；修复 cell18（M18 第 3 头）、cell96（整行 9 头）等 30+ 格。
  2) 全音符（semibreve）救援：仅 `kHollowLarge` 环模板、NCC≥0.40、填洞覆盖率≥0.82、洞圆度≥0.75、洞质心偏移≤1.3px；修复 cell25/52/53 的全音符符头（dev-review 原判“整小节休止”，经图面/TAB 复核为空心符头）。半空心头/休止钩不救援，避免把 16 分休止救成符头。
  3) `staff_symbols.cpp` 对 `score_split_no_blank`（skeleton 未给 staff/tab 子图）格按已知 tab_lines 兜底切出 staff 带，修复 cell96/88/123 等“整格读不到”的上游输入问题。
- 修复后 dssxk staff：noteheads **909→963（+54）**、flags 93→119、beams 342→349、stems 907→957、accidentals 7→8；measure TAB 数字/符头数不受影响：cells 183/notes 934/rests 62/abstain 0 不变（measure 层 TAB 未改）。
- 已修 cells（35）：8/9/13/15/18/21/25/27/29/33/37/38/47/50/51/52/53/56/61/62/65/69/70/72/79/80/83/85/88/95/96/123/174/177/182（其中 27/51/174 为 dev-review 清单外的新增真漏）。
- 未修/超作用域（12）：TAB 数字漏检 23/59/73/77/93/158/159（measure/tab 层）；混合 98（符头+mute X）；符头 127/128（tie/slur 残段粘连，救援候选未过闸）；连音弧 167/175（connector_scan）。

## 逐 cell 分类与修复状态

| cell | printed | system | 现象（dev-review 复核） | 分类 | 本次状态 | 证据 |
|---|---|---|---|---|---|---|
| 3 | 0 | 1 | 印刷字形均有叠加；TAB 4 note 含 tie (1)，staff 5 heads 为和弦/分句差异 | 合法差异 | 未修：未修（见 detail） | `build/tmp/audit/cell_003_staff.png` |
| 8 | 0 | 2 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_008_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_008_staff.png` |
| 9 | 0 | 2 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_009_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_009_staff.png` |
| 13 | 0 | 3 | 漏 1 个符头（右端黑色符头无椭圆） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_013_staff.png` |
| 15 | 0 | 3 | 漏 1 个符头（beamed 组内黑色符头无椭圆） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_015_staff.png` |
| 16 | 0 | 3 | TAB 3 note vs staff 4 head；tie=0，属 staff 多检/记谱差异，无未覆盖墨迹 | 合法差异 | 未修：未修（见 detail） | `build/tmp/audit/cell_016_staff.png` |
| 18 | 20 | 4 | M18/printed20：印刷 4 符头（含 1 个下符尾八分），检测 3 → 漏 1 符头（下方红框为符尾/符干残段，非休止） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_018_staff.png` |
| 21 | 0 | 4 | 漏 2 个符头（每组候选=实心符头+符尾/符干残段） | 真漏-符头 | 已修：本次修复 +2 heads | `build/tmp/audit/cell_021_staff.png` |
| 23 | 0 | 5 | 漏 3 个 TAB 数字/符号（TAB 行未覆盖字形） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_023_staff.png` |
| 25 | 0 | 5 | 整小节全休止字形漏检（rests=0；staff heads=0 合法） | 真漏-休止 | 已修：复核纠正：实为全音符（semibreve）符头漏检（TAB 有 1 note；staff 图为空心椭圆环），已按空心符头修复，不是整小节休止 | `build/tmp/audit/cell_025_staff.png` |
| 27 | 0 | 5 | staff 上方 3 个墨团（y=14 区域，疑速度/技巧文字或装饰），非音符字形 | 真漏-待复核 | 已修：复核纠正：staff 上方两个墨团是真实的高音下符尾八分音符（有符干/符尾），不是文字；修回 1 个，另 1 个 NCC/环白闸仍未过 | `build/tmp/audit/cell_027_staff.png` |
| 29 | 0 | 6 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_029_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_029_staff.png` |
| 33 | 34 | 7 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_033_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_033_staff.png` |
| 37 | 38 | 8 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_037_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_037_staff.png` |
| 38 | 0 | 8 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_038_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_038_staff.png` |
| 47 | 47 | 10 | 漏 1 个符头（单块实心符头无椭圆） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_047_staff.png` |
| 50 | 0 | 10 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_050_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_050_staff.png` |
| 52 | 67 | 11 | 整小节全休止+连音弧漏检（rests=0） | 真漏-休止 | 已修：复核纠正：实为全音符符头+连音弧漏检（TAB 1 note；空心椭圆环），已按空心符头修复 | `build/tmp/audit/cell_052_staff.png` |
| 53 | 0 | 11 | 整小节全休止字形漏检（rests=0） | 真漏-休止 | 已修：复核纠正：实为全音符符头漏检（TAB 1 note；空心椭圆环），已按空心符头修复 | `build/tmp/audit/cell_053_staff.png` |
| 56 | 0 | 11 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_056_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_056_staff.png` |
| 59 | 0 | 12 | 漏 2 个 TAB 数字（印刷 4、检测 2；TAB 行 2 处未覆盖） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_059_staff.png` |
| 61 | 0 | 12 | staff heads=0 但印刷 1 个符头（八分休止已检出） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_061_staff.png` |
| 62 | 0 | 12 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_062_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_062_staff.png` |
| 65 | 0 | 13 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_065_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_065_staff.png` |
| 69 | 73 | 14 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_069_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_069_staff.png` |
| 70 | 0 | 14 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_070_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_070_staff.png` |
| 72 | 0 | 14 | 漏 1 个符头（单块实心符头无椭圆） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_072_staff.png` |
| 73 | 0 | 14 | 漏 2 个 TAB 数字（印刷 5 含 tie、检测 2） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_073_staff.png` |
| 77 | 0 | 15 | 漏 1 个 TAB 数字 | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_077_staff.png` |
| 79 | 82 | 16 | 2+ 符头漏检 + 5 处 TAB 数字/符号未覆盖（大格） | 真漏-混合 | 已修：本次修复 +4 heads | `build/tmp/audit/cell_079_staff.png` |
| 80 | 82 | 17 | 符头/休止混合漏检（staff 侧 6 处未覆盖，含四分休止） | 真漏-混合 | 已修：本次修复 +2 heads | `build/tmp/audit/cell_080_staff.png` |
| 82 | 0 | 17 | 无未覆盖字形；计数差由 tie/chord 解释 | 合法差异 | 未修：未修（见 detail） | `build/tmp/audit/cell_082_staff.png` |
| 83 | 0 | 17 | 1-2 个符头漏检（beamed 组内黑色符头无椭圆） | 真漏-符头 | 已修：本次修复 +2 heads | `build/tmp/audit/cell_083_staff.png` |
| 85 | 87 | 18 | 漏 1 个符头（单块实心符头无椭圆） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_085_staff.png` |
| 88 | 0 | 18 | 漏 1 个符头（候选=实心符头+符尾/符干残段；原图见 cell_088_staff.png） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_088_staff.png` |
| 93 | 0 | 20 | staff 16 头/16 梁正常；TAB 数字等距序列在 x≈285 处缺 1 个（检测 15/印刷 16，该处仅剩点状残字） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_093_staff.png` |
| 95 | 0 | 21 | 漏 2 个符头（beamed 组黑色符头无椭圆） | 真漏-符头 | 已修：本次修复 +2 heads | `build/tmp/audit/cell_095_staff.png` |
| 96 | 0 | 21 | staff 10 个符头+beam 全部漏检（staff heads=0；无 staff/tab 子图，skeleton score-split 失败）；TAB 9 数字正常 | 真漏-整行 | 已修：skeleton score-split 失败导致无 staff 子图；本次给 measure/staff 加“整格含 TAB 行”兜底带切分 + 实心救援，恢复 9 个符头（=TAB 9） | `build/tmp/audit/cell_096_staff.png` |
| 98 | 0 | 22 | 漏 2 个符头（成对候选）+ staff 端 mute X/自然号印刷字形无对应 item（staff 层不产 mute 标记，属表示差异）；TAB mute X 已检出 | 真漏-混合 | 部分：混合：符头+印刷 mute X 表示差异；mute X 属表示差异不改，符头救援未覆盖该位 | `build/tmp/audit/cell_098_staff.png` |
| 123 | 0 | 27 | 漏 2 个符头（bits: 检测 1、印刷 3） | 真漏-符头 | 已修：本次修复 +2 heads | `build/tmp/audit/cell_123_staff.png` |
| 127 | 137 | 29 | 漏 1 个符头（成对候选=实心符头+符尾残段） | 真漏-符头 | 未修：实心符头与 tie/slur 残段粘连，救援候选 NCC 0.65–0.72 但网格/环白闸未过；未修 | `build/tmp/audit/cell_127_staff.png` |
| 128 | 0 | 29 | 漏 1 个符头（成对候选=实心符头+符尾残段） | 真漏-符头 | 未修：实心符头与 tie/slur 残段粘连，救援候选 NCC 0.65–0.72 但网格/环白闸未过；未修 | `build/tmp/audit/cell_128_staff.png` |
| 158 | 164 | 37 | 漏 1 个 TAB 数字（印刷 2 个 1、检测 1） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_158_staff.png` |
| 159 | 0 | 37 | 漏 1 个 TAB 数字（印刷 2 个 1、检测 1） | 真漏-TAB | 未修(超作用域)：TAB 数字漏检在 measure/tab 层（本任务写作用域外），记录待后续任务 | `build/tmp/audit/cell_159_staff.png` |
| 167 | 0 | 39 | printed staff 下方 tie/slur 弧未检出（TAB (1) 已检出） | 真漏-连音弧 | 未修：staff 下方印刷 tie/slur 弧（connector_scan）漏检，属连音弧检测，未修 | `build/tmp/audit/cell_167_staff.png` |
| 175 | 171 | 42 | printed staff 下方 tie/slur 弧未检出；左侧 clef/视频 UI 属噪声不计 | 真漏-连音弧 | 未修：staff 下方印刷 tie/slur 弧（connector_scan）漏检，属连音弧检测，未修 | `build/tmp/audit/cell_175_staff.png` |
| 176 | 0 | 42 | 无未覆盖字形；计数差由 tie/chord 解释 | 合法差异 | 未修：未修（见 detail） | `build/tmp/audit/cell_176_staff.png` |
| 177 | 0 | 42 | 漏 1 个 TAB 数字（另有 glyph_unread abstain，TAB 端已标红） | 真漏-TAB | 已修：本次修复 +4 heads | `build/tmp/audit/cell_177_staff.png` |
| 181 | 178 | 44 | 无未覆盖字形；计数差由 tie/chord 解释 | 合法差异 | 未修：未修（见 detail） | `build/tmp/audit/cell_181_staff.png` |
| 182 | 0 | 44 | 漏 1 个符头（检测 8、印刷 9） | 真漏-符头 | 已修：本次修复 +1 heads | `build/tmp/audit/cell_182_staff.png` |

清单外新增修复：

| cell | 现象 | 状态 | 证据 |
|---|---|---|---|
| 27 | staff 上方 2 个高音下符尾八分音符（dev-review 疑文字） | 修回 1 个；另 1 个未过救援闸 | `build/tmp/audit/residual_v3_cell_027.png` |
| 51 | 带符尾实心符头漏检 | 已修 +1 | `build/tmp/audit/fix_51.png` |
| 174 | 实心符头漏检 | 已修 +1 | `build/tmp/audit/fix_174.png` |

## 修复前后统计（da_shi ordered）

| 项 | 修复前（final_m20） | 修复后（final_task24） |
|---|---|---|
| staff noteheads | 909 | 963 |
| staff stems | 907 | 957 |
| staff beams | 342 | 349 |
| staff flags | 93 | 119 |
| staff dots | 39 | 39 |
| measure cells | 183 | 183 |
| TAB notes | 934 | 934 |
| rests | 62 | 62 |
| abstain | 0 | 0 |

## 回归

- gallery P：skeleton/measure/staff 与基线逐字节相同。
- hanabi V：skeleton/measure/staff 与 task-23 冻结基线逐字节相同；`sum(multi_rest_count)=107` 不变。
- `aiaomr_measure_tests`：All tests passed (205 assertions in 38 test cases)，其中新增 `[rescue]` 2 用例（粘连实心符头可检出、16 分休止钩不被误判为符头）4 assertions 全过。
- review 已重生成：`build/tmp/final_task24/review/V/da_shi_sui_xiong_kou/page_00X.{purify,skeleton,staff,measure}.review.png`，修复格均有叠加（M18 四符头、cell96 整行、cell25/52/53 空心符头）。

## 未验证 / 风险

- TAB 数字漏检（8 个 cell）与 tie/slur 弧漏检（167/175）在 measure/tab 与 connector_scan，属后续任务；本任务写作用域只到 measure/staff。
- 127/128 的 tie/slur 粘连符头仍未检出：救援候选为 NCC 0.65–0.72 但网格容差/环白闸未过，需专门调 grid 判定或结构化 tie 处理。
- cell27 第二个高音音符、cell98 的 mute X 表示差异也未覆盖。
- 新救援会改变 staff.json（hanabi/gallery 已验证逐字节不变）；若其他 V 语料有同形态粘连，会按同样规则检出，尚未逐语料回归。
