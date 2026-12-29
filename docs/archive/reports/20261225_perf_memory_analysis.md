# v0.5.1 速度与内存分析：整体流水线与 slur/tie/slide 路径（2026-12-25）

对象：`HEAD e7e62a1d`（v0.5.1）、Windows、20 逻辑 CPU / 32 GiB、CLI 默认 8 个 cell worker。
被测 exe：`build/ninja/src/cli/aiaomr.exe`，SHA-256 `7AF30590AC3CA9ACC8831DCB78A8DF53ADB1518530B0B92E35F85D8B414EF162`。
本轮**只做分析，没有生产代码改动**；临时 `MARKS_PERF` 计时插桩已全部还原，exe 已恢复为原文件。

## 0. 结论摘要

1. **端到端最大头是 skeleton（约 40% total）**，不是 staff/slide。core 11 单元中位数：
   skeleton 14.95 s（40.4%）、purify 9.40 s（25.4%）、staff 5.16 s（13.9%）、measure 3.75 s（10.1%）。
2. **slur/tie/slide 的耗时主要不在融合，而在“整格扫描”和“串行跨小节补检”**：
   - per-cell `connectors` 桶 = clean + staff slide 扫描 + connector 扫描 + 融合；其中 **slide 49.4%、connector 44.0%、clean 4.2%、prep 2.1%、fuse 0.2%**（26 单元合计）。
   - **serial cross-measure** 在 `staff` 墙钟里占 **39.7%（core 11）/ 42.1%（26 单元）**；它不计入 `staff.done.timings_ms.connectors`。
   - 粗估 `marks worker/8 + cross` 约占 `staff` 墙钟 **47–50%**，占端到端 **8–11%**。
3. **没有输出也必须付扫描成本**：`moujiki_natsu` 实测 raw slides=0、raw arcs=0，仍有 marks 457 ms + cross 462 ms；`kletka` raw slides=0，marks 159 ms + cross 94 ms。优化应针对固定扫描，不是候选/融合数量。
4. **cross-measure 的大头是重新造 RGB 拼接图并重新灰度/Otsu**：10 个代表单元合计中，`gray+Otsu+ink` 42.0%、`concat` 10.4%、`connector scan` 25.1%、`clean` 7.0%、其余（deep copy/移位/dedup 等）15.5%。
5. **内存高水位在 staff 阶段建立，而非 marks 的小数组**：P 大页单元 `--until staff` 相对 `--until skeleton` 抬升 +91～+768 MiB（`plan_b` 1191→1959 MiB，`tenkyuu` 1001→1485，`parade_yorushika` 663→985）；`measure`/`write` 不再高于 staff（±约 10 MiB 噪声）。V 的 `stay`/`tenshi`/`yuai` 高水位在 skeleton 就已建立。
6. **当前最大峰值 1,946 MiB（约 1.90 GiB；`P/guitar/plan_b`，16 页 556.6 MP）**；27 单元单次运行峰值中位数 649 MiB、p90 1212 MiB，全部远低于 32 GiB。当前 V 峰值为 133–427 MiB，峰值中心已转移到大页 P 扫描。

## 1. 测量口径

- **core 11**：`kletka, night_dancer, old_man_and_sea, slur_tie_slide_stress, staff_gallery,
  da_shi_sui_xiong_kou, hanabi, stay_with_me, tenshi_ni_fureta_yo, yuai, parade_yorushika`；
  每单元 1 次 warmup + 3 次正式运行，取中位数；`run --until write --no-review --json`。
  用 `parade_yorushika` 替换旧集合里的 `P/piano/parade`（后者在 skeleton 即 `target_ambiguous`，0.16 s 结束，不能作为当前全流程样本）。
- **all 27**：全部 27 单元各 1 次 `--until write`；25 exit 0，`P/piano/parade`（E_SKELETON_FAILED）与
  `P/bass/seiza_ni_naretara`（E_WRITE：品位 79/77 越界）失败，失败样本不计入 25 单元 timing 汇总。
- **峰值内存**：`psutil.Process.memory_info().peak_wset` 的 20 ms 采样高水位（Windows WSS；不是 private commit）。
- **staff 子阶段**：临时在 `stems_marks.cpp`/`cells.cpp`/`cross_measure.cpp` 加 `AIAOMR_MARKS_PERF` 计时，
  `--until staff` 跑一轮；`MARKS_PERF` 是各 cell admin 求和（worker 时间），`MARKS_PERF_CROSS` 是串行
  `complete_cross_measure_connectors` 的墙钟；两组不能直接相加当作墙钟，后文分别标注。
- **阶段停点内存**：对 11 个代表单元分别 `--until skeleton/staff/measure/write` 各 1 次，只取峰值，不用它们的墙钟。
- 产物在 `build/tmp/perf_slide_slur_tie/`（ignored）：`runs/core3`、`runs/all1`、`runs/marks_probe`、
  `runs/cross_probe`、`runs/stg_*`、`bench.py`、`analyze_marks.py`。
- 机器有其他负载；绝对值受调度影响，core 用同轮 3 次中位，历史值只作方向参考。未做 C3/C4/holdout、泄漏测试或线程数扫描。

## 2. 端到端速度

### 2.1 core 11（3 次中位，ms；峰值 MiB）

| 单元 | wall | total | decode* | purify | skeleton | staff | measure | peak |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| kletka | 1638 | 1569 | 271 | 227 | 794 | 259 | 144 | 293.8 |
| night_dancer | 4696 | 4582 | 1189 | 988 | 1736 | 921 | 565 | 643.2 |
| old_man_and_sea | 1675 | 1605 | 461 | 234 | 580 | 191 | 123 | 353.1 |
| slur_tie_slide_stress | 1879 | 1812 | 261 | 196 | 997 | 311 | 148 | 245.6 |
| staff_gallery | 4375 | 4277 | 897 | 720 | 1816 | 788 | 478 | 572.9 |
| da_shi_sui_xiong_kou | 4963 | 4865 | 386 | 1394 | 1851 | 545 | 640 | 398.5 |
| hanabi | 1498 | 1412 | 153 | 460 | 512 | 155 | 111 | 133.5 |
| stay_with_me | 4412 | 4286 | 255 | 1437 | 1780 | 354 | 397 | 426.8 |
| tenshi_ni_fureta_yo | 4406 | 4308 | 663 | 1473 | 1483 | 347 | 287 | 348.5 |
| yuai | 2630 | 2541 | 145 | 925 | 998 | 254 | 167 | 317.9 |
| parade_yorushika | 5942 | 5784 | 1315 | 1344 | 2406 | 1036 | 696 | 982.7 |
| **合计** | **38110** | **37040** | **5996** | **9396** | **14951** | **5161** | **3754** | **4716.5（顺序和）** |

*decode 与 purify 有并行重叠，各阶段相加（39,326 ms）大于 total；占比按 total 作分母仅供参考：
skeleton **40.4%**、purify **25.4%**、staff **13.9%**、measure **10.1%**、decode 16.2%（重叠）。

- **skeleton 已是第一热点**；其绝对时间超过 purify+staff 之和。旧基线（`02e4661`，11 单元 3 reps）
  skeleton 仅 4,958 ms、measure 12,401 ms；当前在 10 个共同单元上 total **42,732→31,256 ms（−26.9%）**、
  peak 顺序和 **5,905→3,734 MiB（−36.8%）**。这是不同代码/旧 GP5 写层的方向性比较，不是受控 A/B。
- `all 27` 单次：25 个成功单元 total 合计 **119.1 s**（墙钟 121.7 s），峰值中位 **648.7 MiB**、
  p90 **1,212.3 MiB**、最大 **1,946.4 MiB**；阶段合计 skeleton **40.2%**、purify **22.8%**、
  staff **18.6%**、measure **11.3%**（decode 20.7%，同样重叠）。
- staff 内部（core 11 worker 求和 18,825 ms，有效并行 3.65×）：candidates 30.5%、preprocess 25.0%、
  **connectors 15.0%**、模板（solid+hollow）18.5%、dots 5.9%、其余 <2%。旧基线 connectors 占
  staff worker 16.3%，当前占比略降，但绝对值/构成已变（见 §3）。

## 3. slur / tie / slide 路径

### 3.1 时间落在哪里

`staff.done.timings_ms.connectors` 并不是“只测弧”：它包含 `clean_staff_marks`、`detect_staff_slides`、
滑线中心带擦除/符干桥接、`detect_connectors`、`fuse_staff_slide_pairs`。**不包含**：
`complete_cross_measure_connectors`（串行，计入 `staff` 墙钟）、TAB `detect_block_slides`（在 measure 内，无子计时）、
多行/all-tracks 的 `read_measure_rows`（在 measure 计时之外）。核心 11 个成功单元：

| 指标 | core 11 | 26 单元（全部有 staff 的单元） |
|---|---:|---:|
| marks worker 合计（含 clean/slide/prep/conn/fuse） | 2,754 ms | 13,873 ms |
| ↳ slide | 1,359 ms（49.3%） | 6,854 ms（49.4%） |
| ↳ connector | 1,123 ms（40.8%） | 6,110 ms（44.0%） |
| ↳ clean | 135 ms（4.9%） | 581 ms（4.2%） |
| ↳ prep | 120 ms（4.4%） | 298 ms（2.1%） |
| ↳ fuse | 18 ms（0.7%） | 31 ms（0.2%） |
| serial cross-measure 墙钟 | 1,796 ms | 9,598 ms |
| staff 墙钟 | 4,528 ms | 22,791 ms |
| `connectors` 桶 / staff worker | 17.0% | 16.7% |
| cross / staff 墙钟 | **39.7%** | **42.1%** |
| （marks worker/8 + cross）/ staff 墙钟 | 47.3% | 49.7% |

**结论**：

- **融合本身不是热点**（fuse 0.2–0.7%）。热点是两次整格连通域/扫描（slide、connector）和
  **串行的跨小节补检**。
- 单看 marks，slide 检测略大于 connector 检测；但把 wall 算上，**cross-measure 比 per-cell marks 更大**。
  以 `doukoukai` 为例：marks worker 947 ms、cross 墙钟 551 ms、staff 墙钟 1317 ms；
  `tenkyuu`：marks 1352、cross 947、staff wall 2049；`go_go_maniac`：marks 959、cross 896、staff wall 1930。
- **零输出也付费**：`moujiki_natsu` raw slides=0、raw arcs=0，marks 457 ms（slide 200、conn 236）
  + cross 462 ms；`kletka` raw slides=0，marks 159 + cross 94。对每格都跑 full-cell 扫描是结构性成本。
- 候选极少的 `stay_with_me` marks 120 ms（cross 88）；候选密集的 v4 marks 130 ms（fuse 16）。
  说明融合/候选迭代不是整体瓶颈；`v4` 的小图上是唯一 fuse 达到 16 ms 的样本（仍仅 0.7% 量级）。

代表单元（`--until staff` 一轮；marks 为 worker 求和，cross/staff 为墙钟）：

| 单元 | marks | slide | conn | fuse | cross | staff wall | raw slides / arcs / pairs |
|---|---:|---:|---:|---:|---:|---:|---:|
| kletka | 159 | 55 | 57 | 0 | 94 | 249 | 0 / 1 / 0 |
| night_dancer | 517 | 240 | 248 | 0 | 343 | 724 | 10 / 0 / 2 |
| slur_tie_slide_stress | 130 | 49 | 42 | 16 | 121 | 280 | 93 / 119 / 79 |
| staff_gallery | 403 | 250 | 139 | 0 | 265 | 647 | 1 / 8 / 0 |
| da_shi | 269 | 179 | 84 | 0 | 207 | 498 | 19 / 75 / 1 |
| stay_with_me | 120 | 62 | 53 | 0 | 88 | 326 | 13 / 29 / 0 |
| yuai | 162 | 55 | 46 | 0 | 76 | 225 | 21 / 72 / 2 |
| parade_yorushika | 656 | 311 | 284 | 0 | 381 | 987 | 20 / 0 / 0 |
| plan_b | 1485 | 724 | 661 | 2 | 556 | 2115 | 107 / 84 / 12 |
| tenkyuu | 1352 | 645 | 624 | 1 | 947 | 2049 | 20 / 6 / 3 |
| go_go_maniac | 959 | 473 | 439 | 1 | 896 | 1930 | 106 / 60 / 2 |
| doukoukai | 947 | 464 | 427 | 1 | 551 | 1317 | 89 / 65 / 4 |

### 3.2 跨小节补检的细分

`complete_cross_measure_connectors` 串行处理每条相邻格；每对都重造 RGB 拼接图、灰度、Otsu、ink mask、
clean+bridge、connector scan，即使最终没有跨格弧。代表单元（10 单元、一次运行）：

| 单元 | cross ms | 接受/相邻对 | concat | gray+Otsu+ink | clean | connector | 其它* |
|---|---:|---:|---:|---:|---:|---:|---:|
| go_go_maniac | 935 | 159/247 | 12% | 45% | 5% | 26% | 11% |
| tenkyuu | 923 | 121/212 | 11% | 43% | 6% | 22% | 17% |
| plan_b | 570 | 62/229 | 10% | 42% | 8% | 25% | 16% |
| doukoukai | 539 | 74/134 | 9% | 37% | 9% | 27% | 17% |
| parade_yorushika | 368 | 43/137 | 10% | 41% | 8% | 24% | 18% |
| night_dancer | 348 | 42/80 | 10% | 40% | 8% | 22% | 19% |
| staff_gallery | 259 | 43/87 | 10% | 41% | 8% | 24% | 17% |
| slur_tie_slide_stress | 122 | 33/46 | 11% | 42% | 7% | 29% | 12% |
| kletka | 94 | 36/64 | 9% | 45% | 6% | 31% | 9% |
| yuai | 75 | 42/82 | 7% | 41% | 8% | 35% | 9% |
| **合计** | **4233** | — | **10.4%** | **42.0%** | **7.0%** | **25.1%** | **15.5%** |

*其它 = 总 cross 减去四项：`MeasureInput temp = left_crop` 深拷贝、`staff_input`/拼接、heads/stems/beams/flags
复制、相邻判断、只保留跨界弧与去重等；未再拆。  
**只有 25–65% 的相邻对被接受**，但当前每对都支付完整扫描成本。`gray+Otsu+ink` 与 `concat` 合计约
52%，是最明确的重复像素工作。

## 4. 内存

### 4.1 阶段停点（每个 `--until` 各 1 次；峰值 MiB）

| 单元 | skeleton | staff | measure | write | staff−skeleton | 高水位 |
|---|---:|---:|---:|---:|---:|---|
| plan_b | 1191.1 | 1959.0 | 1961.0 | 1942.5 | **+767.9** | staff/measure |
| tenkyuu | 1000.5 | 1485.0 | 1493.8 | 1490.7 | **+484.5** | staff/measure |
| go_go_maniac | 765.0 | 1205.2 | 1202.5 | 1210.2 | **+440.2** | staff |
| doukoukai | 751.3 | 1135.8 | 1128.8 | 1125.6 | **+384.5** | staff |
| parade_yorushika | 662.7 | 985.0 | 990.1 | 989.9 | **+322.3** | staff |
| night_dancer | 509.1 | 646.1 | 644.5 | 650.6 | **+137.0** | staff |
| staff_gallery | 452.5 | 583.0 | 576.4 | 577.5 | **+130.5** | staff |
| kletka | 211.4 | 302.7 | 297.1 | 297.0 | **+91.3** | staff |
| stay_with_me | 426.6 | 428.0 | 427.3 | 427.7 | +1.4 | skeleton/staff（噪声内） |
| tenshi_ni_fureta_yo | 349.5 | 349.4 | 348.7 | 348.4 | −0.1 | skeleton（噪声内） |
| yuai | 319.3 | 319.3 | 318.6 | 318.7 | 0.0 | skeleton（噪声内） |

- **P 大页单元：staff 阶段是内存高水位**；`measure`/`write` 不再抬升（波动 ±约 10 MiB）。
  `--until staff` 的 staff 峰值与 `all1 --until write` 峰值对齐：plan_b 1959 vs 1946；tenkyuu 1485 vs 1478；
  go_go 1205 vs 1212；doukoukai 1136 vs 1120；parade 985 vs 982。
- **V（stay/tenshi/yuai）在 skeleton 后不再增长**；它们的高水位已经由更早阶段决定。
- 峰值测试各 1 rep；stop 运行受机器负载影响，墙钟不作为速度数据（部分 V 的 `--until skeleton` 在输出
  `run.finished` 后还有进程退出等待，不能把其 wall 当 skeleton 成本）。

### 4.2 全 27 单元峰值

- 27 单元单次：峰值中位 **648.7 MiB**、p90 **1,212.3 MiB**、最大 **1,946.4 MiB（plan_b，约 1.90 GiB）**；
  顺序峰值和 18,697 MiB（18.3 GiB）不是同时占用。输入 RGB 总量约 12.3 GB（11.4 GiB），峰值顺序和/输入 = 1.60×。
- 峰值 top：plan_b 1946、tenkyuu 1478、go_go 1212、doukoukai 1120、parade_yorushika 982、
  eternal_flame 978、black_shout 878、sore 863、aitsura 851、fire_bird 850 MiB。
  V 全部在 133–427 MiB。
- 旧 11 单元报告（`02e4661`/内存生命周期）的 V 峰值曾为 226–893 MiB（生命周期后 193–742 MiB），
  当前同组 V 为 133–427 MiB；同时新加入的大页 P（plan_b 16 页、tenkyuu 9 页等）成为新的峰值来源。
  两次报告单元集合/代码不同，按方向参考。

### 4.3 内存构成（代码量级 + 测量推断）

- **slide/tie/slur 专用瞬态不大，但并非为零**：每个活跃 cell 在 marks 阶段约
  `18–19 B/px`（`ink` 基础另计；含 slide/connector 两次 8-bit clone 与两次 `CV_32S labels` 4 B/px，
  两次 CC 不并行）；slide 标签 4 B/px 与 connector 标签 4 B/px 串行释放。per 1 MP cell 多约
  6–7 MB；8 个 worker 同时在跑时是数百 MB 量级。
- **更大的可避免内存来自编排层拷贝**（按代码检查，未做单分配 A/B）：
  - `read_staff_cells` 在 worker 前把全部 cell 的 `MeasureCrop` 投影成 `MeasureInput` 并深拷贝
    `image/staff_image/tab_image/slide_margin_*`（`measure_crop_input`），整段 staff 阶段持有，
    同时 `SkeletonResult` 的原始 crop 仍在。P 大页 + 多 cell 时这最可能是 +384～+768 MiB 的主要来源。
  - cross-measure 每个相邻对还有 `MeasureInput temp = left_crop` 全量深拷贝、`combined` 3 通道图，
    以及 `temp.image`/`temp.staff_image` 两份 combined 副本；`concat`+`other` 中一部分即此。
  - `StaffInk` 中 `ink_float`（4 B/px）、`ink_rich`、`dot_glyph_ink`、`ring_exemption` 在 marks 前
    已不再使用，却持有到函数返回。
- marks 说明：`--until staff` 峰值比 `--until skeleton` 高出的量包含“snapshot 拷贝 + 8 worker
  瞬态 + cross 临时图”，本报告**未拆分**；代码量级上 snapshot 更持久、更大，slide 专用数组较小。
  因此不要把 staff−skeleton 全算成 slide/slur 内存。

## 5. 建议（按收益/风险排序）

### 速度

1. **先处理 cross-measure（串行尾部）**：core 11 占 staff 墙钟 39.7%，26 单元 42.1%，
   端到端粗估 6–9%。四项低成本动作：
   - 删 `MeasureInput temp = left_crop` 深拷贝与 `combined` 的重复副本，只保留需要的
     staff_lines + 拼图；同改 `cross_measure.cpp` 的 `staff_input`/temp 构造；这是纯拷贝缩减。
   - 相邻对各自只写 `symbols[i+1].connectors`，读 `symbols[i]`/`symbols[i+1]` 的只读字段；
     可在 join 后按原顺序合并，**并行化独立相邻对**（保留输出顺序和 dedup 语义），可用现有
     `AIAOMR_THREADS`/硬件上限；目标把串行 tail 降 2–4×。注意 OpenCV 线程竞争。
   - 复用每格已得到的 binary ink 或在拼接后的 binary 上做 Otsu/清理，替代“拼接 RGB→gray→Otsu→ink”，
     可拿掉 cross 中合计约 52% 的 concat+gray；需先验证像素/边界与现有输出逐字节一致。
   - 记录已被接受/跳过的相邻对（当前接受率仅 25–65%）；在证明不漏弧的前提下，加轻量早退/开销削减。
   预期：这是当前最确定的速度收益点（cross 可降低约一半即端到端约 −4～−5%；并行另算）。
2. **per-cell marks 的下一步是减少整格 clone/重复 CC，而不是优化融合**：slide 49.4%、connector 44.0%、
   fuse 仅 0.2–0.7%。mark_clean/connector_source/detect_connectors 的三次 full-frame clone +
   slide/connector 两次 full-cell CC 是主结构成本；可通过 move/就地抹符头、复用 `HeadIndex`、
   去掉未使用 centroids 等小步降低，但预期只是 marks 的个位数到低两位数百分比（端到端 ~1%）。
3. **端到端若追大收益，应优先 skeleton（40%）与 purify（25%）**：本报告未拆当前 skeleton 子阶段；
   旧报告（archive）指向 flatten/adaptive cut 等，但 12-24/25 的 line-ink/逐像素擦除与头模板已改动，
   需先重新做只 read 子阶段 profile 再优化，不能直接沿用旧百分比。
4. **TAB 滑线**：`detect_block_slides` 在 measure 内无单独计时；static review 发现 base 与 extended
   视图重复做全图 min/max + band + Hough，空 blocks 也会构造 extended 图。当前 measure 合计仅
   10.1%，不是首优；若动，先复用 `build_tab_band` 的同一 band/ink、空块早退，保持输出逐字节相同。

### 内存

1. **staff 阶段投影拷贝是最大可避免项**：P 大页峰值由 skeleton→staff 抬升 +384～+768 MiB。
   方向是给 staff 阶段一个 **lean `MeasureInput` 投影/只读视图**（不复制 `tab_image`、
   `slide_margin_*` 等 staff 不用的字段；或按 system 分批，仅保留在处理区间内的 cell）；
   `skeleton.measures` 的原始 crop 与投影副本并存也需要所有权方案。属于 API/生命周期改动，
   先做小范围 A/B 与输出 hash 验证。
2. **cross 临时副本**：去掉 `temp` 深拷贝/重复 combined 可稳定削减每个 pair 的峰值，且与速度第 1 项重叠；
   在 staff 高水位时它未必是峰值本身，但可减少大页 P 的余量压力。
3. **marks 瞬态**：减少 full-frame clone（slide/arc 各一次）和 CC labels（4 B/px）可减 6–7 B/px 级；
   若还要压，考虑只对内容 bbox 建 CC、`CV_16U` labels（需 component 数上限检查），但优先级低于 1/2。
4. **余量判断**：当前最大 1.95 GiB / 32 GiB（<6%），中位 649 MiB；无 OOM/swap 证据。
   若目标设备内存更小，优先做 1（staff projection）；如果只运行小页 P/V，marks 微优化不会改变峰值。

## 6. 验证覆盖与未验证

- 测量覆盖：27 单元 one-pass、core 11 三次中位、11 单元四阶段 stop、26 单元 marks 子阶段、
  10 单元 cross 细分；exe 与 HEAD 记录如上。
- 未做：pre-feature 同机 A/B（历史 02e4661 仅方向）；生产改动后的 A/B；C3/C4/多尺度/holdout；
  内存分配级归属（仅 stage-stop + 代码量级）；长时/并发泄漏；线程数（1/4/8）扫描；
  TAB 滑线单独计时；全量 27 的 3 reps（all1 仅 1 次，绝对值受负载影响）。
- 正确性边界：本轮只统计 `run` 退出码和事件，不评 accuracy gates；25/27 exit 0 里的失败为
  `parade` 的既有 `target_ambiguous` 与 `seiza` 的 `E_WRITE`（品位 79/77），与 perf 无关但影响全量 timing 汇总。
- 没有修改阈值、判定、truth 或输出格式。报表产物只在 `build/tmp/`，不提交。
