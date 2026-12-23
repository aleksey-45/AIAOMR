# 骨架层性能分析（2026-12-23）

对象：HEAD `2fe1266` 的 `src/skeleton/**`。当前阶段耗时：11 单元累计 **3,596 ms / total
19,513 ms = 18.4%**，仅次于 purify（7,572 ms）。本报告只做分析，未提交生产改动；临时插桩
（`build/tmp/skeleton_prof/`）已还原，源码无残留修改。

## 1. 当前骨架耗时与测量口径

最新交替 A/B（`--until write`，3 reps，`stay` 为 `--until measure`）逐单元中位 skeleton：

| 单元 | ms | 单元 | ms |
|---|---:|---|---:|
| P/kletka | 294 | V/da_shi | 480 |
| P/night_dancer | 624 | V/hanabi | 162 |
| P/old_man_and_sea | 192 | V/stay | 451 |
| P/parade | 20 | V/tenshi | 346 |
| P/slur_tie_stress | 211 | V/yuai | 298 |
| P/staff_gallery | 519 | **合计** | **3,596** |

临时插桩在 `build_skeleton`、`collect_page_systems`、`process_system_plan` 和 page 预处理
入口加 scope，11 单元 2 reps、`--until skeleton`。插桩轮 CLI skeleton 合计 4,722 ms（与无插桩
A/B 的 3,596 ms 不同轮，机器负载更高），因此**只把比例作为结构证据，绝对值需在同轮重测**。
71 页、234 个 system、924 个 measure；2 reps 中位、嵌套 scope 可重叠。

| 桶 | 合计 ms（插桩轮） | 占插桩 skeleton |
|---|---:|---:|
| `process_system_plan` | 2,129 | 45.1% |
| `flatten_illumination` | 1,218 | 25.8% |
| `adaptive_cut` | 796 | 16.9% |
| `to_gray` | 157 | 3.3% |
| `collect_page_systems`（含 polish） | 21 | 0.4% |
| `recover_uncovered_rows` | 0.2 | ~0 |
| 其余/插桩窗口开销 | ~400 | 8.5% |

`process_system_plan` 内部（合计 2,129 ms）：

| 子项 | ms | 占 process |
|---|---:|---:|
| `detect_structure_marks` | 644 | 30.2% |
| `build_measure_cell` | 488 | 22.9% |
| `detect_printed_chain` | 475 | 22.3% |
| `find_measure_boxes` | 165 | 7.7% |
| `detect_system_header` | 164 | 7.7% |
| `detect_time_signature_events` | 137 | 6.5% |
| `detect_measure_signature_glyphs` | 53 | 2.5% |
| 其他（cut/sanitize/map 等） | ~5 | ~0.3% |

关键结论：**约一半在页级灰度/纸底/阈值预处理，约一半在逐 system 的结构/号/裁片解析**。
`collect_page_systems` 本身几乎免费（20.9 ms）——skeleton 已经直接消费 purify 的
`systems[]`，不再整页重检测系统；“重复检测”的猜测在当前代码不成立。

## 2. 可优化点（按收益/风险）

### P0：`flatten_illumination` + `adaptive_cut` 合并为一次页分析（最高优先级）

`flatten_illumination`（`src/skeleton/system/preprocess.cpp:93`）已经对整页每个像素按
64×64 tile 建 256 桶直方图求 p90；`adaptive_cut`（同文件 :149）随后又把整页像素完整扫一遍
求全局 p80。两者合计约 **43% 插桩 skeleton 时间**，且都是纯灰度统计。

改法（保持判定完全不变）：
- 第一次全页扫描同时累积 tile 直方图和全局直方图；
- 若 `paper` 极差 `< kFlattenMinSpread`（当前 8），纸底均匀、flatten no-op，直接用第一次
  全局直方图按 `max(60,min(200,p80-60))` 得 cut；当前这种情况下两遍扫描可合为一遍；
- 若需要 flatten，在已有的双线性变换第二遍扫描中顺便累积变换后的全局直方图，再算 cut；
  （当前非均匀页需要 tile 扫描 + 变换 + adaptive_cut 三遍，可降到两遍）
- 保持 `kFlattenTilePx`、p90/p80 口径、`kFlattenTargetPaper/kFlattenMinPaper`、双线性插值
  顺序不变；建议仅 `build_skeleton` 调用新内部入口，旧函数保留给单测/调用方，或由新入口复用。

预期：节省约 **0.5–0.8 s**（约 14–22% skeleton）；零阈值改动、输出可逐字节验证（11 单元
skeleton dump SHA）。风险：合并直方图时累计顺序/像素值必须与原来完全一致，尤其 flatten
之后再求 cut 的顺序不能反；先加等价自检，再跑全量。

### P1：system 级 ink 投影/竖线 run 复用

当前 `process_system_plan` 内对同一 system 重复扫描竖线/墨迹：
- `find_measure_boxes` → `measure_split.cpp:186,215,260` 的 `scan_bar_runs` 多种 spec；
- `detect_barlines` → `barlines.cpp:133` 再次 `scan_bar_runs`；
- `detect_barlines` 对每个 cluster 左右各调用一次 `count_repeat_dots`
  （`barline_evidence.cpp:73`：构造小 ROI + `connectedComponentsWithStats`）；
- `build_measure_cell` 内 `expand_box_to_ink`/`snap_vertical_crop_to_blank` 反复调用
  `row_ink_count`（`measure_cell.cpp:19`）。

方向：为每个 system 建一次 **列向竖线投影/竖线 run 候选**（覆盖 staff/TAB 两个带及共用
列区间），让 measure split 与 barline 分类复用同一批 run；为每页建一次行/列墨迹前缀或积分图，
让 cell 的上下扩展/空白行对齐成为 O(1) 查询；`count_repeat_dots` 可评估用小窗口行投影/连通块
直接统计替代每 cluster 的 cv::Mat+CC（先验证 dot 计数逐项一致）。

预期：`marks` 644 + `plan_boxes` 165 + `build_cell` 部分，约可省 **0.3–0.6 s**。
风险：小节边界、反复记号分类属于结构正确性关键，必须按 system 对齐 skeleton.json 与
barline/repeat 输出；先对 marks 内子项（barline scan / repeat dots / text band）做细插桩。

### P2：`detect_printed_chain`（475 ms）

印刷号链是 `process` 第二大子项，每个 system 对号行做字形/模板匹配与链校验。可先细插桩看
时间在号行投影/连通块、逐位模板匹配还是链校验；可能方向：复用已检出的 glyph 模板/重采样缓存、
对明显无号区先做低分辨率/行投影预筛、或与 header/count 字号模板库共享。属于 OCR 判定，**不建议
先动阈值或跳号**，必须保持 printed 链与 warning 一致。

### P3：`build_measure_cell`（488 ms）

924 个 measure，平均 ~0.53 ms；`crop_cell_image` 会为每格裁一份 RGB `common::Image`（下游
measure 需要），加上边界装饰裁切、签名左切、纵向扩展/对齐的多次行墨迹扫描。优先做：
- 行墨迹计数前缀/积分图复用（与 P1 同一份数据）；
- 只在确有签名/越界条件时进入 `resolve_signature_cuts`/`expand_box_to_ledger`；
- 不改 `MeasureCrop` 公开字段、不把裁片改成共享视图（除非明确评估 API 影响）。

### P4：`detect_system_header`（164 ms）+ `time_events`（137 ms）

两者都读 staff 行的谱号/调号/拍号字形，可能有同一 header 区域的重复扫描/模板匹配；可共享
header 区域的 ink band、glyph 候选与重采样模板。预期 0.1–0.2 s；需要先确认两者的输入窗口与
判定顺序，避免 header 结果与时间签名事件不一致。

### 不作为首选

- **并行**：skeleton 逐页处理、结果/warning 顺序强；除非算法优化后仍不够，才评估按页并行，
  并单独测内存峰值与 warning 顺序。
- **改 flatten tile 64 / spread 8 / target 250 / p80-60 / bar coverage 等常量**：没有分布证据
  前不动；它们会直接改变纸底/线检测，属于语义变更。
- **跳过 marks/printed/header 检测**：结构正确性必需，不因性能省判定。

## 3. 建议顺序

1. 同轮无插桩基线 + 细化 profile：`flatten` 内 tile 扫描/变换/早停比例、`marks` 内
   barline scan/repeat dots/text band、`printed` 内投影/匹配/链、`build_cell` 内 crop/扫描占比。
2. **先做 P0 flatten+cut 融合**：目标 skeleton −15–20%，零语义，验收 11 单元 skeleton dump
   SHA 与全部 C++/health 门禁；若未达到 0.4 s 收益就回退，不硬留。
3. 再做 P1（先 marks/plan_boxes 的 run 复用），每步单独提交。
4. P2–P4 根据细插桩再排；优先级低于 P0/P1。
