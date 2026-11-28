# 流水线性能量化报告（2026-11-20）

测量对象：当前工作区 Release 构建（`build/src/cli/Release/aiaomr.exe`，2026-11-20 23:27 重编）。
测量范围：输入图片 → TAB 识别（`--until measure`，`--provider stub`，不调 AI）。
环境：Windows，MSVC Release（VS 17 2022），i7-12700H（20 逻辑核）。

## 1. 结论（先看这五条）

1. **`staff` 阶段是新瓶颈**：占 `total` 的 **59–77%**，P 类每格 **35–54 ms**、每系统 **107–205 ms**。
   它比其余阶段（decode+recognition+purify+skeleton+measure）加起来还贵 **1.5–3.3 倍**。
2. **默认的“最小 TAB 弦组块高度 = 76 px”缩放现在是必需项，不是可选项**：
   关掉后 `night_dancer` 从 4825 ms 涨到 20108 ms（**4.17×**），峰值内存 654 MB → 1433 MB（**超 1 GB 预算**）。
3. **单页 P 类 2 s 预算已被 `old_man_and_sea` 突破**：4049 ms（**2.02×** 预算）。
   `night_dancer`（1206 ms/页）与 `kletka`（1517 ms/页）仍在预算内。
4. **识别质量没有让步**：P 三首 truth 门 `tab_note_f1 = 1.000`、`fabrication = 0`、`coverage = 1.0`，全 pass。
5. **观测开销可量化且很重**：`--dump` 让 4 页多花 3450 ms（+73%）、写 267 个文件 7.3 MB；
   `--review` 多花 3612 ms（+75%）。默认不开是对的。

## 2. 指标定义（本报告用的量）

| 指标 | 定义 | 用途 |
|---|---|---|
| `T_total` | CLI 进程内 `run_command` 起止（`timings_ms.total`） | 业务耗时；不含进程启动 |
| `T_wall` | 外部测的进程墙钟 | 用户感知 |
| `T_startup` | `T_wall − T_total` | Python 启进程 + CLI11 解析 + 退出 |
| `T_stage` | 各阶段 `ScopedTimer` 累计（decode/recognition/purify/skeleton/staff/measure/dump） | 阶段归因 |
| `share` | `T_stage.median / T_total.median` | 瓶颈排序 |
| `ms/page`、`ms/system`、`ms/cell`、`ms/note` | `T_total / 对应计数` | 归一化单位成本 |
| `ms/MP`、`MP/s` | 以输入像素面积计 | 与分辨率解耦 |
| `notes/s` | `notes / (T_total/1000)` | 吞吐 |
| `RSS_peak` | 采样进程 RSS 峰值（20 ms 一次） | 内存；对照 ≤1 GB |
| `CPU util` | 进程 CPU 时间 / `T_wall` | 并行度（>100% 即多线程） |
| `CV` | 重复运行的 `pstdev/mean` | 稳定性 |
| `speedup` | 基线 `T_total` / 变体 `T_total` | 消融对比 |
| `overhead` | `(T_variant − T_plain)/T_plain` | dump/review 观测成本 |

## 3. 总量与阶段分解（7 次中位数，ms）

| 用例 | 页 | 系统 | 格 | 音符 | T_total | decode | recognition | purify | skeleton | staff | measure | T_wall | startup |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| P/night_dancer | 4 | 27 | 81 | 352 | **4825** | 821 | 144 | 317 | 534 | **2891** | 118 | 4902 | 77 |
| P/kletka | 3 | 17 | 65 | 479 | **4550** | 264 | 90 | 184 | 396 | **3484** | 102 | 4621 | 71 |
| P/old_man_and_sea | 1 | 18 | 58 | 343 | **4049** | 416 | 32 | 122 | 311 | **3097** | 79 | 4118 | 69 |
| V/hanabi | 4 | 13 | 69 | 248 | **2469** | 116 | 0.1 | 499 | 253 | **1495** | 91 | 2546 | 77 |
| V/stay_with_me | 12 | 30 | 120 | 602 | **5164** | 207 | 0.1 | 1137 | 511 | **3103** | 171 | 5236 | 72 |
| V/yuai | 7 | 16 | 83 | 395 | **2644** | 126 | 0.1 | 601 | 255 | **1555** | 100 | 2690 | 46 |

占比：

| 用例 | decode | recognition | purify | skeleton | staff | measure |
|---|---|---|---|---|---|---|
| P/night_dancer | 17.0% | 3.0% | 6.6% | 11.1% | **59.9%** | 2.4% |
| P/kletka | 5.8% | 2.0% | 4.0% | 8.7% | **76.6%** | 2.2% |
| P/old_man_and_sea | 10.3% | 0.8% | 3.0% | 7.7% | **76.5%** | 1.9% |
| V/hanabi | 4.7% | 0.0% | 20.2% | 10.3% | **60.5%** | 3.7% |
| V/stay_with_me | 4.0% | 0.0% | 22.0% | 9.9% | **60.1%** | 3.3% |
| V/yuai | 4.8% | 0.0% | 22.7% | 9.6% | **58.8%** | 3.8% |

`recognition` 只有 P 类有 ~30–36 ms/页（`min_tab_band_px` 行投影）；V 类为 0 是特性，不是漏计。

## 4. 单位成本与吞吐

| 用例 | ms/页 | ms/系统 | ms/格 | ms/音符 | notes/s | ms/MP | MP/s | 峰值 RSS | RSS/MP | CPU 利用率 | CV |
|---|---|---|---|---|---|---|---|---|---|---|---|
| P/night_dancer | 1206 | 179 | 59.6 | 13.7 | 72.9 | 34.7 | 28.8 | 654 MB | 4.7 MB/MP | 180% | 2.9% |
| P/kletka | 1517 | 268 | 70.0 | 9.5 | 105.3 | 98.1 | 10.2 | 310 MB | 6.7 MB/MP | 148% | 2.0% |
| P/old_man_and_sea | 4049 | 225 | 69.8 | 11.8 | 84.7 | 56.4 | 17.7 | 589 MB | 8.2 MB/MP | 148% | 7.0% |
| V/hanabi | 617 | 190 | 35.8 | 10.0 | 100.4 | 150.7 | 6.6 | 223 MB | 13.6 MB/MP | 180% | 3.2% |
| V/stay_with_me | 430 | 172 | 43.0 | 8.6 | 116.6 | 130.6 | 7.7 | 510 MB | 12.9 MB/MP | 157% | 3.0% |
| V/yuai | 378 | 165 | 31.9 | 6.7 | 149.4 | 114.7 | 8.7 | 288 MB | 12.5 MB/MP | 161% | 1.3% |

读法：

- P 类 ~60–70 ms/格、~9–14 ms/音符；V 类 ~32–43 ms/格、~6.7–10 ms/音符。
- `ms/MP` 对 P 不是好指标（`kletka` 98 ms/MP 是因为它被缩得少、页小），**格/音符成本**更稳定。
- 内存峰值 654 MB，**低于 1 GB 预算**；`RSS/MP` 3.4–13.6 MB/MP。
- CPU 利用率 148–180%：OpenCV 多线程在跑，单核已不是瓶颈；继续优化要减少工作量，不是加线程。

阶段单位成本（P 类，ms/格）：

| 阶段 | night_dancer（ms/格） | kletka（ms/格） | old_man_and_sea（ms/格） | V 类（ms/格） |
|---|---|---|---|---|
| decode | — | — | — | — |
| purify | 3.9 | 2.8 | 2.1 | 7.2–9.5 |
| skeleton | 6.6 | 6.1 | 5.4 | 3.1–4.3 |
| staff | **35.7** | **53.6** | **53.4** | 18.7–25.9 |
| measure | 1.5 | 1.6 | 1.4 | 1.1–1.4 |
| decode | 5.9 ms/MP | 5.7 ms/MP | 5.8 ms/MP | 5.2–7.1 ms/MP |

`decode` 仍稳定在 **5.2–7.1 ms/MP**（与分辨率线性，与内容无关）；这是第二个可优化项，但对 P 只占 5.8–17%。

## 5. 预算对照

| 预算项 | 目标 | night_dancer | kletka | old_man_and_sea |
|---|---|---|---|---|
| 单页 P 总耗时（outline §4） | ≤ 2000 ms/页 | 1206（0.60× 预算） | 1517（0.76×） | **4049（2.02× 超标）** |
| 峰值内存（outline §4） | ≤ 1 GB | 654 MB（0.64×） | 310 MB | 589 MB |

结论：多页曲目仍在预算内，**单页大图（old_man_and_sea，71.8 MP）已超标 2 倍**，主要来自 staff（3097 ms）。

## 6. 观测开销：dump / review

| 用例 | plain | `--dump` | 增量 | `--review` | 增量 | 磁盘（dump / review） |
|---|---|---|---|---|---|---|
| P/night_dancer | 4825 ms | 8372 ms | +3547 ms（+73%） | 8437 ms | +3612 ms（+75%） | 267 文件 / 7.3 MB；29 文件 / 6.3 MB |
| V/stay_with_me | 5164 ms | 11665 ms | +6501 ms（+126%） | 10501 ms | +5337 ms（+103%） | — |

注意两个口径问题：

- `--review` 时 **staff 计时里包含 staff 阶段审核图渲染**（CLI 把 `write_page_review` 放在 staff timer 作用域内），
  所以 review 模式下 staff 从 2891 → 3878 ms、3103 → 4248 ms，多出来的 ~1 s 其实是写图，不是识别。
- `dump` 计时是纯写盘：night 3450 ms / 267 文件、V 6516 ms。

## 7. 缩放阈值消融（`target_tab_band_px = 0` vs `76`）

3 次重复；同一二进制、同一语料：

| 用例 | 0（关） | 76（默认） | 加速 | staff 阶段 | 峰值 RSS |
|---|---|---|---|---|---|
| P/night_dancer | 20108 ms | 4825 ms | **4.17×** | 15819 → 2891 ms | 1433 → 654 MB |
| P/kletka | 8844 ms | 4550 ms | **1.94×** | 7214 → 3484 ms | 457 → 310 MB |
| P/old_man_and_sea | 5722 ms | 4049 ms | **1.41×** | 4605 → 3097 ms | 539 → 589 MB |

精度：两种设置下 P 三首 truth 门均 pass（`f1 = 1.000`）。**关掉阈值会把内存顶到 1.43 GB，超预算 43%。**

## 8. 与 2026-11-18 基线的差异（为什么 P 变慢了）

| 用例 | 2026-11-18 | 2026-11-20 | 变化 | 原因 |
|---|---|---|---|---|
| P/night_dancer | 1810 ms | 4825 ms | 2.67× | 新增 `staff` 阶段 2891 ms |
| P/kletka | 936 ms | 4550 ms | 4.86× | 新增 `staff` 阶段 3484 ms |
| P/old_man_and_sea | 890 ms | 4049 ms | 4.55× | 新增 `staff` 阶段 3097 ms |

把 staff 拿掉后，现有阶段合计 4825−2891 = 1934 ms、4550−3484 = 1066 ms、4049−3097 = 952 ms，
与 11-18 基线（1810/936/890 ms）同量级（差异来自该日测量噪声与后续 measure 改动）。
**结论：不是既有阶段回归，而是新阶段本身的成本。**

## 9. 优化优先级（带量化目标）

| 优先级 | 对象 | 现状 | 量化目标 | 预计收益（P 类） |
|---|---|---|---|---|
| P0 | staff 每格成本 | 35.7 / 53.6 / 53.4 ms/格 | 降到 10 ms/格 | night −2081 ms（−43%）、kletka −2834 ms（−62%）、old_man −2517 ms（−62%，回到预算内） |
| P1 | V 类 purify | 84–125 ms/帧（占 V 类 20–23%） | 按帧并行 / 减少拼接搜索 | V 类 −15–20% |
| P2 | decode | 5.2–7.1 ms/MP（P 占 5.8–17%） | 降采样解码（`IMREAD_REDUCED_*`）或先读缩略图 | night/old_man −300–400 ms |
| P3 | skeleton | 5.4–6.6 ms/格（占 8–11%） | 子阶段计时后再定 | ≤ −300 ms |
| 保持 | measure | 0.8–1.6 ms/格（≤3.8%） | 不动 | — |

staff 降到 10 ms/格时 `old_man_and_sea` 单页 ≈ 1532 ms，**回到 2 s 预算内**。

## 10. 复现

```powershell
cmake --build build --config Release --target aiaomr
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 7 --out $env:TEMP\aiaomr_perf\perf_plain.json
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 5 --mode dump  --cases P/night_dancer V/stay_with_me --out $env:TEMP\aiaomr_perf\perf_dump.json
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 5 --mode review --cases P/night_dancer V/stay_with_me --out $env:TEMP\aiaomr_perf\perf_review.json
.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 3 --target-band 0 --cases P/night_dancer P/kletka P/old_man_and_sea --out $env:TEMP\aiaomr_perf\perf_band0.json
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure --report $env:TEMP\aiaomr_perf\assess_p2.json
```

## 11. 未验证与限制

- 未测 `--provider deepseek`：没有网络/密钥，`recognition` 在 stub 下是 0.1–0.2 ms；真实 AI 分类的延迟不在此表。
- 未测 S 类；`parade` 只做 dev smoke（无 truth，不进准确率门）。
- `--until write`（M4 写 `.gp5`）未实现，未计时。
- 单机单次测量；CV 1.3–7.0%，`old_man_and_sea` 的 7.0% 最高，跨机器数值不可直接套用。
- `--review` 模式下 staff 计时含审核图渲染（见 §6），不要把它当纯识别成本。
- 内存为 RSS 采样峰值（20 ms 间隔），可能低估瞬时峰值。

## 12. staff 子阶段拆分（2026-11-20 追加）

给 `measure::read_staff_symbols` 加了子步骤计时，CLI 汇总进 `staff.done`：

| 字段 | 含义 |
|---|---|
| `preprocess` | 灰度化 + Otsu 二值化 |
| `prefilter` | 内容 bbox（`findNonZero` 全格扫描） |
| `template_solid` | 4 个实心符头模板的 `matchTemplate` |
| `template_hollow_small` | 4 个小号空心（全/二分）模板 |
| `template_hollow_large` | 16 个大号空心（全音符）模板 |
| `candidates` | 命中点复核：补洞、覆盖率、实心度、局部极大、patch 克隆 |
| `postprocess` | 网格吸附、♭、高度/形状门、去重 |
| `stems` | 符干搜索 |

两次运行平均，占 staff 总耗时：

| 用例 | staff ms | hollow_large | candidates | solid | hollow_small | 其余 |
|---|---|---|---|---|---|---|
| P/night_dancer | 3422 | 52.6% | 21.5% | 12.5% | 12.3% | 1.1% |
| P/kletka | 3981 | 21.2% | **68.8%** | 4.7% | 4.8% | 0.5% |
| P/old_man_and_sea | 3265 | 19.6% | **71.1%** | 4.3% | 4.4% | 0.5% |
| V/hanabi | 1594 | 43.4% | 35.6% | 10.0% | 9.8% | 1.2% |
| V/stay_with_me | 3731 | 41.9% | 36.8% | 10.1% | 10.1% | 1.1% |

两个不同的成本画像：

- **模板检索型**（night_dancer、V 类）：16 个大号空心模板吃掉 42–53%；模板族合计 63–77%。
  优化方向是减少模板变体 / 降分辨率粗搜 + 全分辨率复核。
- **候选复核型**（kletka、old_man_and_sea）：`candidates` 占 69–71%。命中点复核里
  `ellipse_mask_at` 每个候选重画两次椭圆 mask、`patch_bin/exp_bin` 每候选 clone、
  每候选跑一次 `findContours` —— 优化方向是缓存椭圆 mask、避免 clone、先用便宜判据筛掉候选。

工具与产物：`staff.done` 事件可直接读；每格耗时分布 `cells_ms`（p50/p95/max）。
注意绝对值在这台机器上随 CPU 频率波动可达 ±50%（同一用例两次 3015/3828 ms），
**看占比，不要跨时段比绝对值**。
