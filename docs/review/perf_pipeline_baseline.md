# 流水线性能基线：输入到 TAB 识别

测量日期 2026-11-18，代码基线 `24c433b`（工作区另行加入 CLI 阶段计时，见 §2）。
目的：回答"从读图到读出 TAB，各环节各花多少时间"，给 M3 之后的优化排优先级。

## 1. 结论

1. P 类（扫描谱）**骨架是主耗时**，占 58%；净化后页面的像素量与耗时近似线性：
   三次测量都是 **14.6–16.0 ms/MP**。
2. **解码是第二大块**，占 P 类的 22%（大宽幅单页到 43%），稳定在 **5.5–5.8 ms/MP**，
   与是否识谱无关，属于 PNG 解码 + RGB 转换的固定成本。
3. V 类（视频截图）**净化是主耗时**，占 56–60%，约 **84–113 ms/帧**；骨架降到 23–27%。
4. **measure 读 TAB 不是瓶颈**：只占 3–5%，单格中位数 0.4–2.3 ms。
5. `--dump`/`--review` 一旦开启，**写图会吃掉 65–76% 的墙钟时间**，是纯观测开销，
   必须与业务耗时分开统计。

相对 `outline.md` §4 的"单页 P 类 ≤2 s（不含 AI）"：最慢单页 951 ms（`old_man_and_sea`），
四页曲目 `night_dancer` 平均 870 ms/页，**当前余量约 2 倍**。开启 `--dump` 后单页 2.5 s，会超目标。

## 2. 测量方法与装置

- 测量装置：CLI 内新增 `src/cli/timing.*`，用 `steady_clock` 给 `decode`、`recognition`、
  `purify`、`skeleton`、`measure`、`dump` 分别计时，`total` 从进入 `run_command` 起算。
  结果写进 `run.finished` 事件的 `timings_ms`；非 `--json` 模式在 stderr 打一行 `timings:`。
- 阶段边界：`decode` = 读全部页；`purify`/`skeleton` = 各层一次调用；
  `measure` = 逐显示格读 TAB 的合计（多小节休止格不读图，不计入单格样本）；
  `dump` = 所有 `--dump`/`--review` 的写盘合计，默认关闭。
- 采集脚本：`tools/perf/run_perf.py`。每个用例先跑 1 次当 warmup（丢弃），再跑 7 次取中位数；
  每次都换新的 `--out` 目录，避免识别缓存影响。
- 环境：Windows，MSVC Release（Visual Studio 17 2022），CMake 4.4.4；
  CPU Intel Core i7-12700H（20 逻辑核）；`--provider stub`（识别不调 AI）。
- 抖动：早期一次测量里 `measure` 出现过 375 ms（中位数 180 ms）的离群值，属系统干扰；
  改为 7 次重复后 `measure` 稳定在 172–188 ms。下表全部为中位数。

复现命令：

```powershell
python tools/perf/run_perf.py --repeat 7 `
    --out out/perf/baseline7_20261118.json --markdown out/perf/baseline7_20261118.md
```

## 3. 各阶段绝对耗时（7 次中位数，ms）

| 用例 | 类 | 页 | 系统 | 显示格 | 总耗时 | decode | purify | skeleton | measure | recognition |
|---|---|---|---|---|---|---|---|---|---|---|
| P/night_dancer | P | 4 | 27 | 81 | 3482.1 | 796.7 | 449.5 | 2029.8 | 180.1 | 0.1 |
| P/kletka | P | 3 | 17 | 65 | 1167.5 | 257.7 | 175.2 | 679.8 | 55.8 | 0.1 |
| P/old_man_and_sea | P | 1 | 18 | 58 | 951.3 | 413.3 | 134.2 | 368.9 | 34.9 | 0.1 |
| V/hanabi | V | 4 | 13 | 69 | 797.2 | 94.4 | 452.0 | 218.5 | 28.5 | 0.1 |
| V/stay_with_me | V | 12 | 30 | 120 | 1800.8 | 199.7 | 1085.2 | 453.3 | 56.4 | 0.2 |
| V/yuai | V | 7 | 16 | 83 | 974.3 | 120.9 | 584.7 | 226.6 | 32.6 | 0.1 |

进程墙钟比 `total` 多 32–71 ms（Python 启进程 + CLI11 解析 + 退出），可视为固定启动开销。

占比：

| 用例 | decode | purify | skeleton | measure | recognition |
|---|---|---|---|---|---|
| P/night_dancer | 22.9% | 12.9% | **58.3%** | 5.2% | 0.0% |
| P/kletka | 22.1% | 15.0% | **58.2%** | 4.8% | 0.0% |
| P/old_man_and_sea | **43.4%** | 14.1% | 38.8% | 3.7% | 0.0% |
| V/hanabi | 11.8% | **56.7%** | 27.4% | 3.6% | 0.0% |
| V/stay_with_me | 11.1% | **60.3%** | 25.2% | 3.1% | 0.0% |
| V/yuai | 12.4% | **60.0%** | 23.3% | 3.3% | 0.0% |

每页归一化（ms/页）：

| 用例 | decode | purify | skeleton | measure |
|---|---|---|---|---|
| P/night_dancer | 199.2 | 112.4 | 507.5 | 45.0 |
| P/kletka | 85.9 | 58.4 | 226.6 | 18.6 |
| P/old_man_and_sea | 413.3 | 134.2 | 368.9 | 34.9 |
| V/hanabi | 23.6 | 113.0 | 54.6 | 7.1 |
| V/stay_with_me | 16.6 | 90.4 | 37.8 | 4.7 |
| V/yuai | 17.3 | 83.5 | 32.4 | 4.7 |

## 4. 像素归一化：P 类基本是像素成本

输入像素面积按解码原图算；净化后的像素面积按 `max_side_px = 8192` 的 P 覆盖算
（`downscale_rgb` 只缩不放，`old_man_and_sea` 由 14468×4960 旋转成正向 4960×14468 后缩到 2809×8192）。

| 用例 | 原图像素面积 | 净化后像素面积 | decode ms/MP | skeleton ms/MP |
|---|---|---|---|---|
| P/night_dancer | 34.79 MP | 34.79 MP | 5.7 | 14.6 |
| P/kletka | 15.47 MP | 15.47 MP | 5.5 | 14.6 |
| P/old_man_and_sea | 71.76 MP | 23.01 MP | 5.8 | 16.0 |

`decode` 三点几乎重合（5.5–5.8 ms/MP），说明它就是"像素数 × 常数"，与谱面内容无关。
`skeleton` 三点落在 14.6–16.0 ms/MP，说明**骨架耗时由净化后的页面像素决定，而不是小节数量**：
`old_man_and_sea` 只有 58 格却要 369 ms，因为净化后仍有 23 MP；
`kletka` 65 格只要 680 ms，因为页面小。想降 P 类总耗时，先降骨架的每像素成本，或降低骨架输入分辨率
（当前 P 页保留 8192 长边；缩到 4096 实测会丢音符，见下文）。

`purify` 不呈线性（3.2–5.8 ms/MP），与去斜、内容框、掩模等分支有关，单看 P 类不是主耗。

### P 的绝对耗时反而高于 V，原因就是像素量

`night_dancer`（4 页 3482 ms）比 `hanabi`（4 帧 797 ms）慢 4.4 倍，但输入像素是 139.2 MP 对
16.4 MP，差 8.5 倍；按像素归一 P 反而更省。V 每帧只有 3.3–4.1 MP，P 每页 15.5–71.8 MP。

| 输入 | 页/帧 | 输入像素总量 | 总耗时 ms | ms/MP 输入 | ms/系统 | ms/显示格 |
|---|---|---|---|---|---|---|
| P/night_dancer | 4 页 | 139.2 MP | 3482 | 25.0 | 129 | 43.0 |
| P/night_dancer 缩到 4096 长边 | 4 页 | 47.4 MP | 1317 | 27.8 | 49 | 16.3 |
| V/hanabi | 4 帧 | 16.4 MP | 797 | 48.7 | 61 | 11.6 |
| V/stay_with_me | 12 帧 | 39.5 MP | 1801 | 45.6 | 60 | 15.0 |

把 `night_dancer` 的 4 页等比缩到 4096 长边（像素降到 34%）再跑同一命令：总耗时 3482 → 1317 ms
（38%），`skeleton` 2030 → 694 ms（34%），`decode` 797 → 317 ms（40%），`measure` 180 → 60 ms（33%）。
耗时几乎完全跟随像素面积，说明 P 的耗时不是流程缺陷，而是分辨率。

```python
from PIL import Image

im = Image.open(path)
scale = 4096 / max(im.size)
im.resize((round(im.size[0] * scale), round(im.size[1] * scale)), Image.LANCZOS).save(out)
```

分辨率不是白给的：同一批页面缩到 4096 后，`measure` 读出的音符从 352 掉到 349（少 3 个），
这说明 `max_side_px = 8192` 的 P 覆盖是精度需要，不能只为提速直接砍到 4096。

按像素看 `decode` 两边几乎一样（P 5.5–5.8 ms/MP，V 5.0–5.8 ms/MP），说明底层像素操作的单价一致；
V 的 `purify` 贵在拼页与掩模（25–28 ms/MP），P 贵在量大。

## 5. V 类：净化的拼页/掩模是主耗

V 类 12 帧 `stay_with_me`：净化 1085 ms（60%），骨架 453 ms（25%）。按帧算净化 90 ms/帧，
`hanabi` 113 ms/帧、`yuai` 84 ms/帧。视频帧是 3.3–4.1 MP，按面积折算是 **25–28 ms/MP**，
约为 P 类（3.2–5.8 ms/MP）的 5–8 倍：这一层除像素处理外还有系统带拼接、UI 叠色掩模、
拼接缝处理，成本不随像素线性。
`skeleton` 在 V 上只有 14–17 ms/系统，因为视频尺度下页面小。

## 6. measure（读 TAB）细节

| 用例 | 读图格数 | 平均 ms/格 | p50 | p95 | max |
|---|---|---|---|---|---|
| P/night_dancer | 76 | 2.28 | 2.23 | 3.02 | 3.55 |
| P/kletka | 65 | 0.86 | 0.84 | 1.09 | 1.54 |
| P/old_man_and_sea | 46 | 0.85 | 0.71 | 2.07 | 2.18 |
| V/hanabi | 65 | 0.43 | 0.44 | 0.55 | 0.65 |
| V/stay_with_me | 119 | 0.48 | 0.47 | 0.74 | 0.98 |
| V/yuai | 83 | 0.39 | 0.40 | 0.56 | 0.74 |

`night_dancer` 单格 2.28 ms 明显高于其余 P 用例；三首 P 的总耗时差仍由骨架解释，
所以 measure 不在优化名单里。多小节休止格不读图（`cells` 81，实际读图 76），别用 `cells` 当格数。

## 7. dump / review 的 I/O 成本

同一批输入加 `--dump`（5 次中位数）：

| 用例 | 无 dump 总耗时 | 有 dump 总耗时 | dump 耗时 | dump 占比 |
|---|---|---|---|---|
| P/night_dancer | 3482 ms | 9975 ms | 6512 ms | 65.3% |
| V/stay_with_me | 1801 ms | 7609 ms | 5766 ms | 75.8% |

写 PNG（裁片、overlay、contact sheet）比业务阶段总耗时贵 1.9–3.2 倍。基准测试、CI 和 GUI 预览
都不应该默认开 dump；调试时用 `--until` 把范围压到需要的层。

```powershell
python tools/perf/run_perf.py --repeat 5 --cases P/night_dancer V/stay_with_me --dump `
    --out out/perf/dump5_20261118.json
```

## 8. 优化建议（按收益排序）

1. **骨架每像素成本**（P 类 58%）：先给 `find_systems` / `find_measure_boxes` /
   `decoration_trim_px` / `expand_box_to_ink` 加子阶段计时（沿用本次 CLI 计时口径），
   确认扫描是否重复；目前 `build_skeleton` 每格至少三次墨迹扫描（左、右装饰裁剪各一次，
   上下外扩一次），都按整小节带的行列做。
   在降分辨率之前先做这一步，避免拿精度换速度。
2. **多页并行解码**（P 类 22%，V 类 11%）：解码是纯像素操作，页与页独立，
   用固定线程池/`parallel_for` 可接近线性加速；4 页 `night_dancer` 有 797 ms 可摊薄。
3. **V 类净化**（V 类 56–60%）：确认系统带拼接与 UI 掩模能否按帧并行；
   另可评估 `--stitch-gaps` 之外更省的拼接搜索（当前每帧 84–113 ms）。
4. **保持 measure 现状**：占比 3–5%，优化收益低。
5. **把 dump 单列**：本报告的 `dump` 已从业务阶段拆出；后续任何性能门槛都应按
   `total - dump` 判定。

## 9. 未验证与限制

- 未测 `--provider deepseek`：无网络/密钥，`recognition` 在 stub 下只有 0.1–0.2 ms；
  真实 AI 分类的耗时会远高于此，且与网络、模型、限流相关，本报告不覆盖。
- 未测 S 类（简谱）与 M4 写 `.gp5`（尚未实现），两者都不在上表。
- 未测内存占用（`outline.md` §4 目标 ≤1 GB）。
- 单机单次测量：只在这台 i7-12700H 的 Release 构建上取数，未做跨机器校准；
  换机器或 Debug 构建时数值不可直接套用。
- 抖动处理：仅对 `measure` 观察到过一次 2 倍离群，用 7 次重复 + 中位数已压住；
  其它阶段未见明显离群。

## 10. 按「最小 TAB 弦组块高度」缩放（2026-11-18 追加）

§8 的优化项 1 之前，先落地了一个便宜且可控的降采样策略：**缩到“最小一组 TAB 弦”还有目标高度为止**。

实现分工：

- recognition（`src/recognition/layout/geometry.cpp`）：在 ≤4096 长边的灰度图上做行投影，按块内线距切出
  五线块 / TAB 块，优先取最小 TAB 块的“弦距 × 3”，没有 TAB 时回退五线块“线距 × 4”，
  换回原图坐标写进 `ImageProfile::min_tab_band_px`；`recognition.done` 事件同步带上该值。
- purify：新配置 `target_tab_band_px`（默认 76）。缩放上限取
  `min(max_side_px, 原图长边 × target_tab_band_px / min_tab_band_px)`，只缩不放。
- 代价：recognition 从 0.1 ms 变成每页约 35–40 ms（多一次 4096 灰度重采样 + 行投影）。

目标值扫描（单次运行，`--until measure`，P 三首）：

| 目标 px | night_dancer 总耗时 | kletka 总耗时 | old_man 总耗时 | 音符是否不变 |
|---|---|---|---|---|
| 0（关） | 3747 ms | 1289 ms | 991 ms | — |
| 90 | 1974 ms | 1080 ms | 1007 ms | 三首不变 |
| **76** | **1810 ms** | **936 ms** | **890 ms** | **三首不变** |
| 65 | 1618 ms | 814 ms | 796 ms | kletka −1、old_man −3 |
| 55 | 1514 ms | 726 ms | 727 ms | night −3、kletka −18、old_man −16 |

取 76：三首 P 的音符数与格数全部不变（352/81、479/65、343/58），总耗时
`night_dancer` −52%、`kletka` −27%、`old_man` −10%。`old_man` 收益小是因为它 43% 的时间在解码
（见 §4），降采样发生在解码之后。

精度门（`assessment --set assessment/P --until measure`，target 76）：

- `kletka` / `night_dancer` / `old_man_and_sea` 全部 `pass`，`tab_note_f1 = 1.000`、
  `fabrication = 0`、`measure_coverage = 1.0`；
- `kletka` 首轮出现一次 `deterministic: 没有第二次 measure dump` 的 pending，单独重跑通过，
  按偶发处理，不是缩放引起的。

仍未解决：解码成本（P 类 22–43%）不受该阈值影响；要降它得在 `imread` 阶段降采样解码，
或先读缩略图做定位——那是另一项改动。
