# 时间与内存性能分析（2026-11-28）

测量对象：`build/ninja/src/cli/aiaomr.exe` 的固定快照（2026-11-28 20:28:20 构建，
`sha256` 前 16 位 `8684494212F8D484`；工作区 HEAD `46795ed`，含未提交改动）。
测量范围：图片 → TAB 识别（`--until measure`，`--provider stub`，不调 AI）。
环境：Windows，MSVC Release（`/O2`），i7-12700H（20 逻辑核）。

> 快照取自**开发中的工作区**：HEAD 之外还有大量未提交改动（writers 层新增、`purify/stitch`
> 重构、skeleton 扩写等），所以本报告的数值描述的是"这个中间态"，不是某个已提交的版本。
> 复测前先确认二进制时间戳，不要拿不同快照的绝对值对比。

## 1. 结论

1. **内存峰值全部出现在 decode/purify 的"像素搬运"段，不在耗时最大的 staff/measure**。
   三条时间线一致：峰值之后（remaining 5–6 s 的 skeleton/staff/measure）稳态只有 **118–195 MB**。
   峰值/稳态比：`old_man_and_sea` 5.3×、`stay_with_me` 3.1×、`night_dancer` 2.1×。
2. **峰值可以用公式直接解释**：`decode_image` 同时材料化 **3 份全尺寸 RGB**
   （`imread` 的 BGR + `cvtColor` 的 RGB + `pixels.assign` 的目标）。`old_man_and_sea`
   单页 4960×14468 = 71.76 MP，3×215 MB = 645 MB，实测峰值 **632 MB**，吻合。
3. **时间大头是算法，不是搬运**：P 类 staff 占 38–42%（其中模板匹配 78–82%），
   measure 占 17–24%（11-20 只有 2.4%，新增滑音/连音弧后单次多花 1.4–1.9 s）；
   V 类是 purify 33–40%（系统带拼接 263 ms/帧）与 staff 29–33% 双头。
4. **管线确实写得费**，但性质要分清：整页级多余拷贝让**内存涨 2–5 倍**、
   每像素多跑 3–4 趟，CPU 上大约 **10%**；它不解释 8.5 s 的总时长，解释的是 632 MB 的峰值。
5. **预算**：内存 ≤1 GB 未超（最大 632 MB，占 63%）；P 类 ≤2 s/页 只有 `old_man_and_sea`
   超标 **1.84×**（3689 ms/页），`night_dancer` 2121 ms/页（1.06×）、`kletka` 1410 ms/页（0.70×）。
6. **多帧 V 有预算风险**：`PurifyOptions::max_pages = 64`，按 3.3 MP/帧算，64 帧仅原图就 634 MB，
   加拼接副本会顶穿 1 GB。当前 12 帧 587 MB，已到预算的 59%。

## 2. 方法与装置

- 二进制：**固定快照**。测量期间有另一个会话在并发重编（`build.ninja` 20:27 重生成、
  exe 20:28 重链），第一次测量因此拿到 `FileNotFoundError` / "找不到 CLI"；之后统一用
  复制到临时目录的快照，避免被重链打断。
- 时间：`run_perf.py`（复用 CLI 内 `timings_ms`，各阶段 `ScopedTimer`）。每个用例 1 次
  warmup + N 次重复取中位数。
- 内存：本报告把 `run_perf.py` 的采样口径升级为 **Windows `peak_wset`**（系统累计，
  采样间隔内的高水位不漏）+ 采样 `rss`。旧的 20 ms 采样会漏瞬时峰值：批量路径的
  `kletka`（`--until recognition`）实测 `peak_wset 236 MB` 对 `sampled rss 183 MB`，
  低估 **23%**。
- 峰值定位：新增 `tools/perf/mem_timeline.py`——跑一次 CLI，20 ms 采样并给 stdout 事件
  打时间戳，输出"事件时刻 + 前 400 ms 内 RSS 最大值"和 250 ms 轨迹。
- 单像素成本：`cv2` 微基准拆 `imread` / `cvtColor` / `copy` / `resize`。
- **漂移警告**：本机绝对耗时在多次会话间波动 **±30–50%**
  （`night_dancer` 观测到 6155 / 7541 / 8484 ms 三个量级，`old_man_and_sea` 2936 / 3241 / 3689 ms）。
  同一轮内 CV 1.5–6.8%。**看占比和内存绝对值，不要跨时段比总耗时**；
  内存峰值反而稳定（重复测量差异 ≤1%）。

## 3. 时间分解（`run_perf.py --repeat 3`，ms，中位数）

| 用例 | 页 | 格 | 音符 | 总 | decode | recognition | purify | skeleton | staff | measure |
|---|---|---|---|---|---|---|---|---|---|---|
| P/night_dancer | 4 | 81 | 352 | 8484 | 1492 | 298 | 647 | 784 | **3579** | 1959 |
| P/kletka | 3 | 65 | 479 | 4231 | 450 | 184 | 367 | 649 | **1602** | 1013 |
| P/old_man_and_sea | 1 | 58 | 343 | 3689 | 637 | 67 | 210 | 459 | **1473** | 834 |
| V/hanabi | 4 | 69 | 248 | 3868 | 144 | 0 | **1278** | 374 | 1290 | 768 |
| V/stay_with_me | 12 | 120 | 640 | 8608 | 296 | 1 | **3162** | 653 | 2608 | 1602 |
| V/yuai | 7 | 83 | 402 | 4201 | 181 | 0 | **1701** | 371 | 1212 | 713 |

占比（占 `total`）：

| 用例 | decode | purify | skeleton | staff | measure | CV |
|---|---|---|---|---|---|---|
| P/night_dancer | 17.6% | 7.6% | 9.2% | **42.2%** | 23.1% | 6.6% |
| P/kletka | 10.6% | 8.7% | 15.3% | **37.9%** | 23.9% | 6.8% |
| P/old_man_and_sea | 17.3% | 5.7% | 12.4% | **39.9%** | 22.6% | 5.3% |
| V/hanabi | 3.7% | **33.0%** | 9.7% | 33.3% | 19.9% | 4.1% |
| V/stay_with_me | 3.4% | **36.7%** | 7.6% | 30.3% | 18.6% | 2.6% |
| V/yuai | 4.3% | **40.5%** | 8.8% | 28.9% | 17.0% | 1.5% |

单位成本：

| 用例 | 输入 MP | ms/页 | ms/格 | ms/MP | CPU 利用率 |
|---|---|---|---|---|---|
| P/night_dancer | 139.18 | 2121 | 104.7 | 61 | 188% |
| P/kletka | 46.40 | 1410 | 65.1 | 91 | 201% |
| P/old_man_and_sea | 71.76 | 3689 | 63.6 | 51 | 185% |
| V/hanabi | 16.38 | 967 | 56.1 | 236 | 175% |
| V/stay_with_me | 39.53 | 717 | 71.7 | 218 | 175% |
| V/yuai | 23.06 | 600 | 50.6 | 182 | 202% |

读法：

- **P 的 ms/MP（51–91）不是好指标**（`kletka` 页小、缩放少），**ms/格 63–105** 更稳定；
  V 的 ms/MP（182–236）远高于 P，因为 `purify` 在 V 上平均 **80 ms/MP**，是 P（4.6 ms/MP）的约 17 倍。
- `recognition` 对 P 是 2–3.5%（`min_tab_band_px` 行投影），对 V 是 0——特性，不是漏计。
- CPU 利用率 175–202%：OpenCV 内部多线程，20 核远未饱和；**继续优化要减工作量，不是加线程**。

### 3.1 staff 内部（`staff.done.timings_ms`，单次运行，ms）

> 单次运行与 §3 的 3 次中位数不是同一轮，绝对值随机器漂移；这里只读占比。

| 用例 | staff | template_solid | template_hollow_large | template_hollow_small | candidates | preprocess | 其余 |
|---|---|---|---|---|---|---|---|
| P/night_dancer | 2475 | 770 (31%) | 767 (31%) | 496 (20%) | 179 | 119 | 144 |
| V/stay_with_me | 2817 | 815 (29%) | 820 (29%) | 552 (20%) | 232 | 146 | 152 |

**模板匹配占 staff 的 78–82%**（`template_*` 合计 2033 / 2186 ms）。
每格成本：P 32.6 ms（p50 32.5、p95 50.5、max 56.9，76 格）；V 23.7 ms（119 格）。
这与 11-20 的结论一致，说明 staff 的优化点仍然是"模板族数量 × 每格面积"，不是内存。

## 4. 内存分解

| 用例 | 峰值 WS | 峰值 RSS 采样 | 峰值出现时刻 | 峰值后稳态 | 比值 |
|---|---|---|---|---|---|
| P/night_dancer | 407 MB | 349 MB | ~2.5 s（decode/purify 四页） | ~195 MB | 2.1× |
| P/kletka | 212 MB | 206 MB | 同上 | — | — |
| P/old_man_and_sea | **632 MB** | 554 MB | ~0.75 s（单页 71.76 MP 解码） | **118 MB** | **5.3×** |
| V/hanabi | 259 MB | 248 MB | purify 段 | — | — |
| V/stay_with_me | **587 MB** | 577 MB | ~3.5 s（12 帧 purify 收尾） | **190 MB** | 3.1× |
| V/yuai | 330 MB | 320 MB | purify 段 | — | — |

三条时间线（`mem_timeline.py`，250 ms 窗口最大 RSS）：

```
old_man_and_sea  0→60, 250→72, 500→118, 750→170, 1000→214,
                 1250→565, 1500→619, 1750→472, 2000→520, 2250→490,
                 2500→95  ← purify 完成、原图释放；之后 skeleton/staff/measure 全程 ~118 MB

night_dancer     0→86, 250→287, 500→256, 750→298, 1000→286, 1250→324, 1500→317,
                 1750→189, 2000→334, 2250→348, 2500→161, 2750 之后 →186–196 到结束

stay_with_me     0→86, 250→164, 500→201, 750→232, 1000→273, 1250→289, 1500→307,
                 1750–2000≈307, 2250→376, 2500→443, 2750→423, 3000→485,
                 3250→574, 3500→577, 3750→577,
                 4000→154 ← 12 帧原图释放；之后 →189–191 到结束
```

结构解释（静态核对，证据见 §5）：

- `decode` 单页峰值 ≈ `W·H·3 × 3`：`imread` 产出 BGR、`cvtColor` 产出 RGB、`pixels.assign`
  再拷一份；三者同时存活。
- P 走流式（`--class P` 且非 `--until recognition`），每页解完立刻净化，所以多页 P 的峰值
  只有"最大单页的 3 份" + 已净化页，而不是"全部页 × 3"。
- V 走批量：**12 帧原图全程驻留到 `purify` 返回**，再叠加拼页缓冲与按值传页的副本。
- `staff`/`measure` 不持有整页像素：它们按小节裁片工作，所以耗时最大、内存最小。

## 5. 管线实现层面的问题（按"可省的字节"排序）

> 本节 item 的量级来自静态代码 + 微基准；标"估算"的是没做隔离计时的部分。

### 5.1 decode 一次性材料化 3 份全尺寸 RGB（确认，最大项）

`src/common/image.cpp:111-124`：

```cpp
cv::Mat bgr = cv::imread(path, cv::IMREAD_COLOR);      // 1 份 W·H·3
cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);             // 2 份
image.pixels.assign(rgb.data, rgb.data + ...);         // 3 份（bgr/rgb 随即释放）
```

- 内存：`old_man_and_sea` 3×215 MB = 645 MB，占实测峰值 632 MB 的绝大部分。
- CPU：微基准同一张图 `imread` 7.25 ms/MP、`cvtColor+copy` 再加 1.12 ms/MP，
  即这两份多余拷贝约占 decode 的 **13%**（old_man 约 80 ms / 637 ms）；折算全表 decode
  在 **8.9–10.7 ms/MP**，与微基准的 `imread + 两份拷贝` 基本重合。
- `IMREAD_REDUCED_COLOR_2/4` 的实测只省 **10–16%** 时间（libpng 必须把整幅 inflate 出来），
  所以"降采样解码"主要是**省内存**的杠杆，不是省时间的杠杆——这一点与直觉相反，先记下来。

### 5.2 purify 对已是 RGB 的页做整页深拷贝，再拷贝一次缩放结果（确认）

- `src/purify/p_flow.cpp:27` `auto normalized = detail::orient(frame);` →
  `src/purify/normalize/color.cpp:69-76` 的 3 通道分支就是 `rgb.pixels = image.pixels`（整页拷贝）。
  该副本 `normalized` 一直活到函数结束（`p_flow.cpp:44` 只用它缩放，:119 才析构），
  于是"原图 + 副本 + 缩放页 + mask"同时在场。
- `downscale_rgb`（`color.cpp:108-118`）在不缩放时还会再走一次 `to_rgb`（又一份整页拷贝）；
  缩放路径的 `resize` 结果再经 `from_rgb_mat`（`color.cpp:21-28`）`assign` 一次。
- 量级：old_man 常驻 +215 MB；时间约 0.8–1.1 ms/MP/趟。

### 5.3 `Mask` 每页 1 B/px，P 路径恒为 0，且没有下游读者（确认；已在 §10 修复）

`Mask` 是"页面可信度掩模"：与净化页同尺寸、每像素 1 B，`0` = 可用像素，
`255` = 无证据（被视频 UI/遮挡盖住）。定义见 `include/aiaomr/purify/api.hpp:23-30`。

对 V 它有真实语义：`detect_ui_mask`（`src/purify/mask/ui.cpp:237,244`）把标题栏/播放器这类整带
填 255，`whiten_masked`（`src/purify/video_flow.cpp:25-32,213`）把 255 的像素涂白，
拼页重叠区对齐（`stitch_sequence`/`stitch_systems`）跳过 255，`scroll_content_rect`
（`src/purify/crop/scroll_region.cpp:22`）用它切滚动区。

但 **P 路径**只 `make_mask`（`src/purify/mask/overlay.cpp:14-24`，全 0）→ `rotate`/`resize`
跟着变换，从不填 255；而 `skeleton`/`measure` 都不读 `PurifiedPage::mask`
（它们各自的 `mask` 字段是字形/连通域局部掩模，同名不同物）。dump 里这个信息就是
`"mask": {"coverage": 0.0}`（见 `build/tmp/.../purify/report.json`）。

量级：P 页按 1 B/px，old_man 净化后 16.4 MP → **+16 MB 全零**；V 三页 30.5 MP → +30 MB 常驻，
换来的信息是"全 0"（P）或只给 dump 看（V）。

### 5.4 V 的帧与拼页复制（确认 + 估算）

- 12 帧原图驻留到 purify 返回（`src/cli/pipeline_stages.cpp:128-131,172,220`）：39.53 MP × 3 B ≈ 119 MB。
- `finalize_page(common::Image image, Mask mask, ...)` 按值收参（`src/purify/page_finalize.cpp:55`），
  调用处传的是 `const StitchedPage&` 的成员（:120、:135）→ 拼接页 + mask 各复制一份，约 +122 MB。
- 每帧还有 `normalize_color` 拷贝 + `clean = frame` 拷贝（`src/purify/video_flow.cpp:203`）。
- 净效果：V 峰值 587 MB 里，约 240 MB 是可以不出现的副本（估算）。

### 5.5 skeleton 用标量逐像素循环重算灰度（确认，成本未隔离）

`src/skeleton/system/preprocess.cpp:16-46`：3 通道输入走手写 `for y / for x` 循环
（带色度判断，不能用裸 `cvtColor`），对 16–23 MP 的净化页逐像素算亮度。
purify 阶段本来已经持有同一页像素，却没有把灰度/墨迹表示传下去。
微基准里 SIMD 的 `cvtColor(RGB2GRAY)` 是 0.19–0.30 ms/MP；标量循环按 1–2 ns/px 估算，
每页 20–40 ms，`night_dancer` 4 页约 **80–160 ms**（占 skeleton 663 ms 的 12–24%，估算）。

### 5.6 同一格被重复二值化（确认，成本未隔离）

- staff `preprocess`（灰度 + Otsu，`staff.done.timings_ms.preprocess` 119–146 ms 全程）；
- `tab_slides.cpp:241` 又为每格造一份 `cv::Mat ink`；
- `connector_scan.cpp:192-195` 再为每格造一份 `binary` 并去谱线。
同一块像素至少有 2–3 次阈值化，且都是"每格新建 Mat"。合计估算 100–200 ms。

### 5.7 生命周期收得过宽（确认）

- `context.purified` 常驻到 run 结束，但 plain 模式下 skeleton 之后唯一消费者是 dump/review；
  measure 只用 `skeleton.measures` 的裁片（`src/cli/pipeline_measure_stages.cpp:196,267`）。
  P 省约 65 MB（old_man：RGB 49 + mask 16）、V 省约 122 MB（稳态，不影响峰值）。
- V 的 `page_runtime` 在 skeleton 期间常驻整页灰度（30.5 MP ≈ 30 MB）。

## 6. 与 11-20 基线对比（只比占比，不比绝对值）

| 项 | 11-20 | 11-28 | 判断 |
|---|---|---|---|
| P staff 占比 | 59–77% | 38–42% | 下降（staff 本身没变快多少，是 measure 变大了分母） |
| P measure 占比 | 2.2–2.4% | 22–24% | **涨约 10 倍**：commit `7996bdb`（TAB 滑音 + 五线谱连音弧/延音线） |
| V purify 占比 | 20–23% | 33–41% | 涨：V 系统带拼接重做（`808d075` 等），12 帧从 1137 → 3162 ms |
| staff 内部模板占比 | 63–77% | 78–82% | 一致；仍是 staff 的主要成本 |
| 峰值内存 | 654 MB（night） | 407 MB（night） | 改善：P 已走流式，不再整批驻留 |

`measure` 的 11 倍与 V `purify` 的 2.4–2.8 倍都远超本机 ±30–50% 的漂移，属真实变化；
但**没有做 bisect 验证**，归因到具体 commit 属推断。

## 7. 优化建议（按收益/风险排序）

| 优先级 | 动作 | 预期收益 | 风险 / 验证 |
|---|---|---|---|
| P0 | `decode_image` 原地转换（BGR→RGB 在 Mat 内做，或让 `Image` 直接接管 Mat 缓冲），去掉第 2、3 份全尺寸拷贝 | old_man 峰值 632 → ~300 MB；decode −10–13% | 低；`--dump` PNG 逐字节相等 + assessment 硬门 |
| P0 | purify 3 通道输入不与 `orient`/`to_rgb` 拷贝，直接对源像素 `resize` | old_man purify 段 −215 MB、−50 ms | 低；同上 |
| P1 | V：`finalize_page` 收 `&&`/`std::move`，`clean` 复用帧缓冲 | stay 峰值 587 → ~440 MB | 低–中；需确认 `StitchedPage` 无人复用 |
| P1 | plain 模式 skeleton 成功后释放 `context.purified.pages`；P 类不分配 `mask` | 稳态 −65（P）/−122 MB（V） | mask 部分已实现（§10）；purified 释放仍待做 |
| P2 | skeleton 灰度化用 SIMD/查表，或让 purify 顺带产出灰度页 | skeleton −10–20% | 低；图像对比 golden |
| P2 | 每格二值化结果在 staff/slides/connectors 间共享 | staff+measure −100–200 ms | 中；需要把二值化提到 cell 入口，改调用链 |
| P3 | staff 模板：粗搜降采样 + 全分辨率复核；减少大号空心模板变体 | staff 2033 → 800–1000 ms（night） | 已有 11-20 的量化目标，属算法改动，需单独计划 |

补充：**`max_pages = 64` 的 V 输入会撞 1 GB 预算**（估算 64 × 3.3 MP × 3 B ≈ 634 MB 仅原图），
建议在 purify 里按"帧数 × 帧面积"做预算守卫或分批拼接。

## 8. 复现

```powershell
# 时间 + 峰值内存（6 用例，3 次重复）
.venv\Scripts\python.exe tools/perf/run_perf.py --repeat 3 --out $env:TEMP\aiaomr_perf\final_main_r3.json

# 峰值定位（单用例时间线）
.venv\Scripts\python.exe tools/perf/mem_timeline.py `
    --input assessment/P/bass/old_man_and_sea/images --class P --until measure

# 观测开销
.venv\Scripts\python.exe tools/perf/run_perf.py --repeat 2 --mode review --cases P/night_dancer V/stay_with_me
.venv\Scripts\python.exe tools/perf/run_perf.py --repeat 2 --mode dump --cases P/night_dancer
```

观测开销实测（同机同一轮）：`--review` 让 `night_dancer` 24.4 s（plain 8.5 s，×2.9）、
`stay_with_me` 47.8 s（plain 8.6 s，×5.5）；其中审核图渲染记在 staff 计时内
（staff 3579 → 9881 ms），dump 单独计时 9.9 s / 21.4 s。`--dump` 增量约 2.4 s。
与 11-20 的 +73%/+75% 同方向，但本轮更重（V 行模式/重排写图更多）。

## 9. 未验证与限制

- **未做 bisect**：`measure` ×11、V `purify` ×2.4–2.8 的归因到 commit 是推断。
- 报告里"估算"的量级（skeleton 标量灰度化 80–160 ms、重复二值化 100–200 ms、
  V 可省 240 MB）没有隔离计时，需在对应层加子阶段计时后复核。
- 绝对耗时受本机漂移与并发会话影响很大（±30–50%），同轮 CV 1.5–6.8%；
  跨时段比较只看占比与内存。
- 未测 `--provider deepseek`（无网络/密钥）：`recognition` 在 stub 下 0.1–300 ms 不等，
  真实 AI 分类延迟不在本表。
- 未测 S 类、未测 `--until write`。
- 内存为**进程**指标：不含子进程、显存；`peak_wset` 含共享映射页，比私有提交略大。

## 10. 已落地：页面级 mask 不再常驻（2026-11-28）

按 §5.3 / §7 的 P1 项实施，改动范围：

| 文件 | 改动 |
|---|---|
| `include/aiaomr/purify/api.hpp` | 新增 `PurifyOptions::keep_page_mask`（默认 false） |
| `src/purify/p_flow.cpp` | P 类不再 `make_mask`/`rotate_mask_nearest`/`resize_mask`，`page.mask` 恒空 |
| `src/purify/page_finalize.cpp` | 未开启时直接丢弃 mask，不再为"全 0 的 W*H"补分配 |
| `src/purify/system/apply.cpp` | restack 新页只在开启时造 mask |
| `src/cli/pipeline_stages.cpp` | `keep_page_mask = --dump || --review` |
| `docs/spec/purify_spec.md`、`docs/architecture/purify.md` | 契约改为"默认不产；开启时与图同尺寸" |

实测（同机、同一输入、before/after 二进制各跑一次）：

| 用例 | 峰值 WS | 稳态（post-purify） | 结论 |
|---|---|---|---|
| P/old_man_and_sea | 631 → 631 MB | **118 → 101 MB** | 峰值由 decode 决定，mask 只影响稳态（−17 MB ≈ 1 B/px × 16.4 MP） |
| V/stay_with_me | 587 → 587 MB | **190 → 163 MB** | −27 MB ≈ 三页 30.5 MP 的 mask |

正确性验证（before/after 二进制、`--dump`、old_man_and_sea）：

- 175 张 dump PNG **逐字节一致**；
- 9 个 dump JSON 中 7 个逐字节一致，`purify/report.json` 只差 `mask`（2371×6916 → 0×0）
  与 `duration_ms`（计时字段，按契约允许变化）；
- `cells=58`、`notes=343` 不变；
- 新增 3 个单测（`src/purify/tests/unit/page_mask_test.cpp`）+ 更新 2 个 API 契约断言，
  `aiaomr_purify_tests` 40 个 test case / 576 assertions 全绿。

副作用：`--dump` 的 `purify/report.json` 里 P 类 `mask.width/height` 从页面尺寸变成 0
（`coverage` 本来就是 0.0）；V 类在 `--dump`/`--review` 下行为不变。
