# staff 时间优化实施记录（T1–T3.2，2026-11-21）

对应计划：`docs/archive/plan/20261121staff_time_plan.md` 的 T1、T2a、T2b、T3.1、T3.2。
T0（staff dump）、T3.3（`findContours` 整格一次）、T4（8U 墨迹）不在本轮范围内。

测量环境：Windows，MSVC Release（VS 17 2022），项目自带 OpenCV 4.10。
所有对比都是**同批次交替运行**（A/B 交替，不是先后跑），因为绝对值随时段漂移极大：
本轮就见到同一用例 `staff` 从 2.9 s 变到 6.2 s（2.1×），隔一个批次的中位数不可比。

## 1. 结论

| 用例 | `staff` 改前 | `staff` 改后 | 比值 | `candidates` 比值 |
|---|---|---|---|---|
| P/kletka | 6576.6 ms | 2808.8 ms | **0.427** | 0.324 |
| P/old_man_and_sea | 5517.0 ms | 2134.3 ms | **0.387** | 0.287 |
| P/night_dancer | 2981.1 ms | 2972.2 ms | 0.997 | 0.744 |
| P/night_dancer（9 次复测批次） | 6577.3 ms | 6021.2 ms | 0.915 | 0.628 |

- **候选复核型页面（kletka、old_man）达标并远超计划目标**（计划 −30%，实测 −57%/−61%）。
  收益几乎全部来自 T3.1 + T3.2：每格 `candidates` 从 70 ms 降到 21~23 ms。
- **`night_dancer` 未达标**（计划 −15%，实测 0%~−8.5%）。它是模板检索型：16 个大号空心模板的
  NCC 匹配占 52%，而 T1–T3 不动匹配算术。`candidates` 本身降了 26~37%，但它只占该用例 staff 的 22%。
- **等价性成立**：252 个真实格子上，staff 全部输出字段（符头/符干/♭/证据的坐标、角度、
  置信度、填充类型，按 IEEE-754 位）在改前与改后哈希一致。
- **正确率不变**：P 三首 `tab_note_f1 = 1.000`、`fabrication = 0`、`coverage = 1.0`，全 pass。
- **峰值 RSS 不变**：`night_dancer` 645.2 MB（改前记录 642.6 MB @`--until staff`）。

`staff` 现在占 `total` 的 57.6%（night）/ 67.9%（kletka）/ 65.3%（old_man）；
按 `1 − share × (1 − 比值)` 推算 `total`：kletka −39%、old_man −40%、night −5%。
这是推算值，本轮没有对 `total` 做直接的 A/B（见 §8）。

## 2. 改了什么

| 步骤 | 文件 | 做法 |
|---|---|---|
| T1 | `src/measure/staff/head_scan.cpp` | `response`/`mask` 按“最小模板→最大输出”一次分配，模板循环内只取 `cv::Rect` 子视图复用；`points` 预分配 4096。 |
| T2a | `head_scan.hpp`、`staff_symbols.cpp`、`include/aiaomr/measure/api.hpp`、`src/cli/pipeline_measure_stages.cpp` | 新增 `StaffSymbolCounts`（thresholded/local_max/verified/hollow_checked）与 `HeadScanStats` 同名计数；汇总进 `staff.done.counts`，只读、不参与判定。 |
| T2b | `head_scan.cpp` | 两条 0.68 分数门前移到 clone / 补洞 / 覆盖率之前（被拒绝的点不产生任何输出，等价变换）。 |
| T3.1 | `head_scan.hpp`、`head_scan.cpp`、`staff_symbols.cpp` | 新增 `HeadScanScratch`（由 `read_staff_symbols` 按格持有），按 `(画布, 圆心, 长短轴, 角度)` 缓存椭圆 mask；同格 24 模板 × 2 尺度最多几十条，常驻 < 1 MB。 |
| T3.2 | `head_scan.cpp` | `patch_bin`/`exp_bin` 改为只读视图（`findContours` 不改输入）；补洞图、白区、椭圆内墨迹改用 4 块按最大 1.25 倍画布预分配的 ROI 缓冲，逐候选只 `copyTo`。 |

同时改的文档与测试：

- `docs/architecture/outline.md`：`staff.done` 的字段清单补 `counts`。
- `src/measure/tests/unit/test_staff_timing.cpp`：增加计数漏斗单调性断言
  `thresholded >= local_max >= verified >= hollow_checked`。

没有新增跨层 include、没有文件级 `static`、没有改阈值/模板集合/NMS 窗口。

## 3. 等价性验证

改动期间（T0 还没落地时）用一个**临时**校验程序当硬门：
`tools/assessment/build_staff_fixtures.py` 生成 4 个单元的真实骨架裁片（不提交），
校验程序对每格调 `read_staff_symbols`，把全部字段按 IEEE-754 位规范化成 FNV-1a 哈希。

| 单元 | 格子 | 哈希 |
|---|---|---|
| P/kletka | 65 | `680521bdef4a0b25` |
| P/night_dancer | 76 | `52864285e132f398` |
| P/old_man_and_sea | 46 | `71a999181927c6b4` |
| V/hanabi | 65 | `ed8e682df9c64577` |
| 合计 | 252 | **`181c318a1f1372cd`** |

该合计哈希在 T1、T2a、T2b、T3.1、T3.2 **每一步之后都完全一致**（252 格、1481 符头、
1474 符干、0 个 ♭）。校验程序与 fixture 都不入库；fixture 可用
`.venv\Scripts\python.exe tools\assessment\build_staff_fixtures.py` 重建。

**T0 已补齐**：现在有了正式的 `staff.json`（`measure::dump_staff`，`--dump`/`--review` 都会写）。
四个用例的 `staff.json` 与上面这份哈希口径一致（合计 1481 符头 / 1474 符干 / 0 ♭），
`cells` 比校验程序多，因为 dump 也包含多小节休止格（它们符号为空）。同输入两跑逐字节一致。
后续 staff 改动直接比对 `staff.json`，不再需要一次性程序。

## 4. T2a 计数（改前口径，逐格）

| 用例 | 格 | thresholded | local_max | verified | hollow_checked |
|---|---|---|---|---|---|
| P/kletka | 65 | 36 061 | 2 460 | 2 376 | 1 866 |
| P/old_man_and_sea | 58 | 29 866 | 2 314 | 2 288 | 1 829 |
| P/night_dancer | 81 | 17 016 | 1 059 | 283 | 222 |

（每格 = 事件里的总数 ÷ `cells`，按 24 个模板累加。）

读法：

- 计划里的“`verified` > 500/cell 就做 T2b”门被**远距离触发**（2 288~2 376/cell）。
- 但 `ink_fraction` 几乎不筛（kletka 2 460 → 2 376），说明候选密度高不是噪声而是
  阈值 0.35 本身过低；提高阈值会改接受集合，不在本计划内。
- 每格真正进入复核的点里 79% 走空心路径，因此 T3.1/T3.2 打的是正确目标。

## 5. 为什么 T2b 几乎没用、收益全在 T3

`hollow_checked` 在 T2b 前后只从 121 293 降到 119 377（−1.6%），即**只有 1.6% 的空心候选
落在 `score >= 0.68`**，前移分数门省不到东西。真实成本是“每个候选的固定开销”：
两次 `ellipse_mask_at`（`Mat::zeros` + 抗锯齿 `ellipse`）、4~5 次小 Mat 分配、
一次 `findContours`——单次约 16 µs，乘 1 800~2 400 个候选就是 30~38 ms/格。

T3.1 把两次画 mask 变成查表（同格 48 次画取代 3 700 次），T3.2 把 4~5 次分配变成 `copyTo`，
两者合计把 `candidates` 打到 1/3 以下。T2b 保留（等价、正收益），但它不是主要贡献。

另一个**间接**效果：`candidates` 的分配churn 降下来之后，同格前面的
`preprocess`/`prefilter`/`postprocess` 也变快了（kletka：0.74/0.63/0.71），
因为堆不再被每格上千次小分配搅碎，后面的大块分配少踩新页。这属于分配器效应，
不要当成模板代码变快了——T1 本身在 night 上对 `template_*` 是无差的（见下表 t2b 列）。

## 6. A/B 明细（同批次交替，5 次中位数，ms）

`base` = 改动前的二进制；`t2b` = T1+T2a+T2b；`t3` = 再加 T3.1+T3.2。

| 用例 | 指标 | base | t2b | t3 | t3/base |
|---|---|---|---|---|---|
| night（81 格） | template_solid | 375.4 | 374.9 | 402.4 | 1.072 |
| | template_hollow_small | 372.4 | 373.6 | 382.3 | 1.027 |
| | template_hollow_large | 1562.7 | 1543.9 | 1661.6 | 1.063 |
| | candidates | 656.7 | 618.8 | 488.9 | 0.744 |
| | staff 合计 | 2981.1 | 2944.6 | 2972.2 | 0.997 |
| kletka（65 格） | template_solid | 301.4 | 289.9 | 223.2 | 0.741 |
| | template_hollow_large | 1337.3 | 1289.1 | 898.8 | 0.672 |
| | candidates | 4555.1 | 4284.6 | 1474.2 | 0.324 |
| | staff 合计 | 6576.6 | 6174.3 | 2808.8 | 0.427 |
| old_man（58 格） | template_solid | 226.7 | 210.4 | 142.7 | 0.629 |
| | template_hollow_large | 984.7 | 953.0 | 644.0 | 0.654 |
| | candidates | 4052.4 | 3753.0 | 1163.2 | 0.287 |
| | staff 合计 | 5517.0 | 5189.7 | 2134.3 | 0.387 |

night 单用例 9 次复测：`staff` 6577.3 → 6021.2（0.915），`candidates` 1474.8 → 926.4（0.628）。

噪声：该批次 `staff` 与 `candidates` 的 CV 分别 17.2% / 20.0%（9 次复测），5 次批次同量级。
所以 night 的 0.997 与 0.915 都只能读成“小幅下降，被噪声包住”；
kletka/old_man 的 0.39~0.43 远超噪声，是确定收益。
night 的 `template_*` 在 t3 列偏高 6%，而 t2b 列与 base 持平、两者模板代码完全相同，
故判为噪声，不作为回归。

## 7. 正确率、内存、测试

```powershell
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure
```

| 单元 | 结果 | tab_note_f1 | fabrication | tp/fp/fn |
|---|---|---|---|---|
| P/night_dancer | pass | 1.000 | 0 | 479/0/0 |
| P/kletka | pass | 1.000 | 0 | 346/0/0 |
| P/old_man_and_sea | pass | 1.000 | 0 | 111/0/0 |
| P/parade（dev-only smoke） | pass | — | — | — |

报告：`assessment/review/202611211809/report.json`。

```powershell
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 3 --until staff --cases P/night_dancer P/kletka
```

`night_dancer` 峰值 RSS **645.2 MB**（改前同口径记录 642.6 MB @`--until staff`、645.7 MB @`--until skeleton`），
`kletka` 294.0 MB。
T1 的额外常驻是每格约 1.1 MB 的响应/掩码缓冲加 4 块 1.25 倍画布小缓冲，
在格结束时释放，对整曲峰值没有可见影响。

```powershell
ctest --test-dir build -C Release          # 6/6 通过
.\build\src\measure\Release\aiaomr_measure_tests.exe   # 19 个用例 / 109 断言，全过
```

## 8. 未做与遗留

1. **T3.3（整格一次 `findContours`）**：候选量已经降到 1/3，再做的边际收益变小，
   且它是唯一的近似项（洞跨 patch 边界时与局部 hierarchy 不等价）。T0 已经落地，
   可以用 `staff.json` 逐字节门来评估，是否做留给下一轮。
2. **night 的 −15% 目标未达成**：剩下的是 16 个大号空心模板的 NCC 算术。可行的方向只有
   “减少模板变体”（需要正确率实验支撑）或并行化；T4（8U）实测 0.98~1.05×，已排除。
   本计划明确不做这两件事，因此 night 的缺口留给后续计划。
3. **`total` 的 A/B 没有做**：`staff` 占比与比值都在，`total` 只有推算值。
   环境在实施末尾换过一次（临时目录与用户变了，改前的二进制快照丢失），
   重新做 `total` 的 A/B 需要按当前源码回退重建基线，本轮没有做。
4. **`staff.done.counts` 的语义**：`hollow_checked` 统计“分数门之后真正进入空心判定的点数”，
   T2b 之前是“进入空心块的候选数”。跨版本比较这个字段时要注意口径变化。
