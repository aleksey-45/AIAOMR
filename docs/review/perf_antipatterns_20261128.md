# 性能反模式清单（2026-11-28）

本文件汇总"代码写蠢了"的地方：不是算法选型问题，而是**实现层面白干的活**——
重复计算、多余深拷、过大 ROI、热循环低效访问、把一次能算完的事拆成多趟。
算法级方向（模板粗搜、跨页并行、换检测器）只在末尾单独一节，不混进清单。

## 0. 阅读约定

**量级档**（单位：单次运行；P 类指 night_dancer 4 页、V 类指 stay_with_me 12 帧）：

| 档 | 定义 |
|---|---|
| 大 | >200 ms/次，或 >50 MB 常驻/搬运 |
| 中 | 50–200 ms，或 10–50 MB |
| 小 | <50 ms，或 <10 MB |

**证据等级**（每条都必须标）：

- `实测`：本次或仓库已有报告里的计时/内存数据；
- `推算`：用像素量 × 单价（1–2 ns/px 标量循环、0.19–0.30 ms/MP `cvtColor`、~10 GB/s memcpy）折算；
- `推断`：只有代码路径证据，没有量化。

**验证口径**（任何一条改完都要能过）：

1. `--dump` 产物逐字节对比（PNG 用 SHA256，JSON 允许 `duration_ms`/时间戳差异）；
2. `assessment --set assessment/P` 硬门：`tab_note_f1 = 1.0`、`fabrication = 0`、`coverage = 1.0`；
3. `tools/perf/run_perf.py --repeat 3` 看**占比**（本机绝对耗时漂移 ±30–50%，跨时段不可比）；
4. 内存用 `tools/perf/mem_timeline.py` 看峰值与稳态。

**基线数据**（2026-11-28，快照二进制 `build/ninja/src/cli/aiaomr.exe`，
`--provider stub`，详见 [perf_time_memory_20261128.md](docs/review/perf_time_memory_20261128.md)）：

| 用例 | 总 ms | decode | purify | skeleton | staff | measure | 峰值 WS |
|---|---|---|---|---|---|---|---|
| P/night_dancer | 8484 | 1492 | 647 | 784 | **3579 (42%)** | 1959 (23%) | 407 MB |
| P/old_man_and_sea | 3689 | 637 | 210 | 459 | **1473 (40%)** | 834 (23%) | 632 MB |
| V/stay_with_me | 8608 | 296 | **3162 (37%)** | 653 | 2608 (30%) | 1602 (19%) | 587 MB |

**微基准**（同机，2045×305 真实裁片，34×26 模板，`cv2`）：

```text
float32 TM_CCOEFF_NORMED   10.7–11.3 ms   ← 现状
float32 TM_CCORR_NORMED     6.3–6.7 ms    ← 快 ~40%
uint8   TM_CCOEFF_NORMED   10.3–10.6 ms   ← 只快 5%，不值得改
threads=1 vs 8             11.3 vs 10.7   ← 单算子开多线程无收益
imread(PNG)  7.25–8.37 ms/MP；cvtColor+copy +1.12–1.24 ms/MP；
RGB2GRAY 0.19–0.30 ms/MP；resize 1.06 ms/MP
HoughLinesP(509×285 二值)  3.22 ms；裁到 1/3 带 2.37 ms（只省 26%）
```

## 1. 一页看懂：Top 12

| # | 位置 | 一句话 | 量级 | 影响面 |
|---|---|---|---|---|
| 1 | `common/review_draw.cpp:56,63` | 每个标注 item 都 `canvas.clone()` + 整页 `addWeighted` | 大（5–10 s/曲，推算） | 仅 `--review` |
| 2 | `purify/stitch/system.cpp:786-821` | 判定"输入有序"后仍把两条拼页流水线**都跑一遍**，只为比行数 | 大（0.4–0.9 s，推算） | V/S |
| 3 | `measure/staff/head_templates.cpp:188-221` | 16 个近重复模板 × 全格 NCC（占 staff 78–82%） | 大（约 2.0 s/曲，实测占比） | P/V |
| 4 | `purify/video_flow.cpp:182-252` | 每帧 3–4 次整帧深拷 + ≥5 趟全尺寸扫描 | 大（0.5–0.9 s，推算） | V |
| 5 | `measure/staff/rests.cpp`（计时归属） | `read_rests` 挂在 measure 计时里，却占其 83–89% | 大（实测差额） | P/V |
| 6 | `purify/stitch/system.cpp:509-536` | 每落一条带就整页 `assign(255)` + 全页拷贝（O(带数²)） | 大（0.3–0.5 s，推算） | V |
| 7 | `common/image.cpp:111-124` | decode 同时材料化 3 份全尺寸 RGB | 大（峰值 3×，实测） | P/V |
| 8 | `skeleton/system/preprocess.cpp:16-46` | 标量逐像素重算灰度（purify 已持有同一页像素） | 中（80–160 ms，推算） | P/V |
| 9 | `measure/tab/tab_digits.cpp:253-275` + `tab_slides.cpp:301-332` | 同一张 TAB 图各算一遍 min/max + 二值化 | 中（30–80 ms，推算） | P/V |
| 10 | `measure/staff/staff_common.cpp:126-154` | `pure_staff_line_mask` 每列重复走 run + 全程 `at<>`，同格算两次 | 中（50–150 ms，推算） | P/V |
| 11 | `common/review_annotations.cpp:39` | review PNG 用 `IMWRITE_PNG_COMPRESSION=6` | 中（1–3 s/曲，推算） | 仅 `--review` |
| 12 | 全仓 | 没有任何跨页/跨格并行；无 `/arch:AVX2`、无 LTCG | 大（上限 2–4×，实测 CPU 175–202%） | 全部 |

## 2. 两处需要先纠正的既有结论

**2.1 "measure 24 ms/格" 不是 TAB 的钱。** `measure` 计时包住了整个
`read_measure` + `read_rests` 循环（`cli/pipeline_measure_stages.cpp:195-246`），但
`cell_ms` 只包 `read_measure`（:213-215）。用 assessment review 报告里两组数据反推：

| 运行 | measure 总 | `read_measure` 合计 | 差额（= `read_rests`） | rests 占比 |
|---|---|---|---|---|
| 202611281600 | 956.5 ms | 124 ms（76 格 × 1.63） | ≈832 ms | **87%** |
| 202611282150 | 3699 ms | ≈400 ms | ≈3300 ms | **89%** |

结论：TAB 侧约 2.4 ms/格，rests 侧约 21 ms/格。**优化 measure 要先看 `read_rests`**，
Hough 滑音和数字块扫描的优先级都要往后排。

**2.2 `--review` 从 8.5 s 涨到 24.4 s，钱在画图不在识别。** 16 张整页 PNG（每页 4 阶段）
× 每张 8 MP 的编码，再加每个标注 item 的整页 clone（第 1 条），两项就解释了 15.9 s 增量的大头。

## 3. purify

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| P1 | `stitch/system.cpp:786-821` | 有序输入下先跑 `stitch_systems_ordered`，再跑 `stitch_systems_rows`，只比较行数决定返回哪条 | 同一批帧被完整拼两遍；`check_input_order` 自己还带一次逐帧 band 检测 | 大（0.4–0.9 s，推算） | 行数比较改成"只数行不打包"，或仅在旧路径疑似留重复行时才算第二条 | 中：V 输出必须逐字节不变 |
| P2 | `stitch/system.cpp:509-536`、`system_rows.cpp:1230-1256` | 每落一条带：`merged.pixels.assign(new_height*W*3, 255)` 全页预填 + 拷旧页 + 拷带；mask 再走一遍 | O(带数²)：1 页 ~14 带 × 半页面积 × 2 条路径 | 大（0.3–0.5 s，推算） | 按页高上限一次预分配，按累计行偏移直接写带 | 低–中：像素内容不变，PNG 逐字节回归 |
| P3 | `video_flow.cpp:182-252` | 每帧：`normalize_color` 拷 → `downscale_rgb` 无缩放时再拷 → `clean = frame`（随后被覆盖）→ `whiten_masked` 内再拷 | 12 帧 × 30–40 MB 无效搬运 | 大（0.5–0.9 s，推算） | 无缩放返回引用/move；删掉 `clean = frame`；抹白原地做 | 低 |
| P4 | `video_flow.cpp:25-42`、`47-72`、`217` | `whiten_masked` 无条件整帧深拷 + 全帧逐像素判 mask（多数帧 mask 全 0）；`wipe_tint_overlays` 每帧全量扫 max/min | 检测本身不需要全分辨率 | 中（0.08–0.17 s，推算） | 先看 mask 覆盖率/tint 直方图早退；只处理命中行带 | 低–中 |
| P5 | `crop/content_box.cpp:46-47,59,83,102,114` | 整帧 `to_gray` 后再降到 2048；随后对同一缩略图 4 次 `count_ink` 全扫（ROI 层层包含） | 全分辨率灰度只为缩小用；4 趟投影可 1 趟 | 大（0.3–0.4 s，推算） | 先在 RGB 上 resize 再灰度；一次投影同时出 rows/cols | 低：边界可能差 1 px，用 content 断言 |
| P6 | `stitch/system.cpp:348,524-536` | 拼接全程维护页面级 `Mask`（每带 `make_mask` + 整页 mask 拷贝），而 `keep_page_mask` 默认 false，`finalize_page` 立刻丢弃 | plain 运行 100% 白造 | 中（0.05–0.15 s；+30 MB 常驻，实测） | plain 路径跳过 mask 组装 | 低 |
| P7 | `mask/ui.cpp:171-200` | 列统计外层 x、内层 y，两次 strided `at(x,y)`；`mask_coverage` 全扫整幅 mask | 列主序访问 + 派生量重算 | 中（0.10–0.20 s，推算） | 一次 row-major 遍历同时累加 rows/cols | 低 |
| P8 | `system_rows.cpp:121-188` | 行去重 O(行数²)，每对都重算 `column_sample`；40 行 ≈ 1k 对 × 4 次重采样 | 同一 band 采样重复算 | 中（0.08–0.16 s，推算） | 采样结果预存进 band 结构 | 低：NCC 数值不变 |
| P9 | `system_rows.cpp:758-825` | 有 partial 时对 12 帧做 n²=144 对帧序估计，每对候选枚举 + 2D NCC | 只需相邻帧上下配对 | 中（0.1–0.2 s，推算） | 只比较 fragment 所属帧 | 低–中 |
| P10 | `stitch/stitch.cpp:28,54,65-66`、`match.cpp:124-131` | 整帧拼接回退路径按值拷页，每轮对变高的整页重算 `to_gray` + 缩到 384；refine 在全分辨率枚举 ~41 个候选 | O(n²) 灰度化 + 全分辨率 NCC | 中–大（仅在回退路径命中，推断） | 灰度增量更新；refine 用粗搜±3 行 + 列抽样 | 中：接缝结果会变 |

## 4. measure/staff

> staff 分项计时里 `template_*` 只统计 `matchTemplate` 本身（约 78–82%），
> `pure_staff_line_mask` 在计时点之外 —— 这是**计时盲区**，下面 4.1 的收益不会体现在现有占比里。

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| S1 | `head_templates.cpp:188-221` | 实心 3×2、二分空心 2×2、全音符 3×2 = 16 个模板，相邻只差 ±6% 半轴 / ±4% 扁率 | 同一形状扫 6 遍取最好 | 大（约 2.0 s/曲，实测占比） | 网格剪到 6 个；先跑 gallery + assessment 验证召回 | 中：可能掉召回 |
| S2 | `staff_common.cpp:126-154` | `pure_staff_line_mask`：对每个谱线行的每个暗像素重新向上/下走 run；`is_dark()` → `at<>` | 同列重复走 O(h²)；同格被 head_scan + connector 各算一次 | 中（50–150 ms，推算） | 每列一次算 run 段；指针访问；每格算一次共享 | 低 |
| S3 | `head_scan.cpp:191-197` | 每个模板：`threshold` 全响应图 + `findNonZero` 收上万个点（`reserve(4096)` 会 realloc） | 全图扫描 + 大 vector，每个模板一次 | 中（candidates 179 ms 的一半，推算） | 行扫描找局部极大，或按 score 取 top-K | 低 |
| S4 | `head_scan.cpp:98-103` | 为一个 bbox 调 `findNonZero(binary)` 建整幅点向量 | 几十万点 = 数百 KB | 小–中（10–30 ms，推算） | `cv::reduce` 投影或二值化时顺手记 bbox | 低 |
| S5 | `staff_symbols.cpp:300-319` | `to_gray`（标量均值）→ `convertTo` 浮点 → `1.0 - gray_float` → `binary_ink`（Otsu）→ `binary_ink_hysteresis`（又一次 Otsu + flood fill） | 4–5 趟全格 + 两次 Otsu | 中（40–80 ms，推算） | `convertTo(dst, CV_32F, -1/255, 1.0)` 一趟；hysteresis 按需 | 低 |
| S6 | `staff_common.cpp:84-88` | flood fill 8 邻域用 `binary.at<>`/`gray.at<>` | 每邻居 2 次边界检查 | 小（20–50 ms，推算） | 行指针 + 索引 | 低 |
| S7 | `head_scan.cpp:348-366` | 每个通过 NCC 的实心候选都 `findContours` + `convexHull` 求 solidity | 轮廓/凸包是全图里最贵的几何算子 | 小–中（20–60 ms，推算） | 先用填充率/矩筛，只对少量候选做凸包 | 低 |
| S8 | `head_scan.cpp:404-412` | `hits` 去重 O(n²) 双循环 | 候选多时平方增长 | 小（<20 ms） | 按 x 排序后邻域比较 | 低 |
| S9 | `flag_scan.cpp`(22 处)、`staff_symbols_extra.cpp`(11 处)、`rest_candidates.cpp`(6 处) | 热循环大量 `at<>` | 每像素重算指针 + 边界检查 | 小（合计 ~55 ms 的一半） | 指针化 | 低 |
| S10 | `rest_candidates.cpp:20-52,266-268` | 自带 `otsu_threshold_band`（256 桶手写）+ 又对 band `cv::threshold` | 与 staff 的 Otsu 重复（第 9 节） | 中（见第 2.1 节，rests 占 measure 83–89%） | 先给 `read_rests` 加计时再定 | 待测 |

## 5. measure/tab 与 rests

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| T1 | `tab_digits.cpp:253-275`、`tab_slides.cpp:301-332` | 同一张 TAB 图各做一遍全图 `gray_of` 求 min/max，再各二值化一遍 | 同一口径重复 4 趟 94 k px 标量循环 | 中（30–80 ms，推算；占 `read_measure` 25–60%） | 在 `read_measure` 里算一次灰度 + 带 mask，两个函数共用 | 低–中：必须逐位等价，用 measure.json 对比 |
| T2 | `tab_slides.cpp:246-253` | `HoughLinesP` 在整条 TAB 带上跑（x 不裁到数字块范围），`segments` 无 reserve | 低阈值下候选多，绝大多数随后被丢弃 | 中（0.3–2 ms/格，推断） | x 裁到 `[首块-max_gap, 末块+max_gap]`，reserve | 低 |
| T3 | `tab_digits.cpp:385-386` + `tab_glyphs.cpp:233-300` | 每格构造一次 `GlyphClassifier`，decode + l2norm 93 张模板 + 10 次 dilate | 与格内容无关，纯重复 | 小（2–12 ms/曲，推算） | 按 (canvas_w, canvas_h, video_scale) 惰性单例 | 低 |
| T4 | `tab_digits.cpp:73,118-138,318` | `components_of` 每格 `labels.assign(w*h, -1)`（≈376 KB）+ BFS 后再整幅扫一遍求 bbox | 多一趟全图扫描 + 每格 376 KB | 小（8–23 ms/曲，推算） | BFS 同步更新 bbox；labels 用 `int16_t` | 低 |
| T5 | `tab_slides.cpp:241-242,256` | 每格 `cv::Mat(h,w)` + `memcpy` 整带；`std::map<pair,int>` 对每条 Hough 线段插入 | 94 KB 拷贝 + map 逐条 log n | 小（2–5 ms/曲，推算） | `cv::Mat` 直接包 `ink_mask.data()`；map 换数组索引 | 低 |
| T6 | `rests.cpp` + `rest_candidates.cpp` | 每格独立 Otsu（256 桶手写直方图）+ 连通域 + 模板匹配 | 第 2.1 节显示它是 measure 的大头 | 大（≈21 ms/格，实测差额） | **先加子阶段计时**，再决定是合并灰度还是降 ROI | 待测 |

## 6. skeleton

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| K1 | `system/preprocess.cpp:16-46` | `to_gray` 标量逐像素三通道求均值（带色度判断） | 每页 16–23 MP 全页标量；purify 手上有同一页像素 | 中（80–160 ms/曲，推算） | SIMD/OpenCV 灰度 + 色度修正两段式；或 purify 顺带产出灰度 | 低–中：色度规则必须一致 |
| K2 | `api.cpp:1133,1184` | V 排序路径把所有页的 `PageRuntime`（含整页 `Gray`）常驻到全部页处理完 | 12 帧 ≈ 30 MB 常驻，处理完即无用 | 中（30 MB，实测内存） | 按页惰性生成、切页释放 | 中：要保住确定性 |
| K3 | `system/preprocess.cpp:184-204` + `lines.cpp:426` | `line_runs` 已算每行 first/last，紧接着 `ink_extents` 又整页重算 | 每页多一整套 W×H 扫描 | 小（16–33 ms/页，推算） | `line_runs` 一并返回 extents | 低 |
| K4 | `api.cpp:248` | `ink_extents(gray, cut)` 放在候选三重循环最内层 | 每轮重扫整页（纯循环不变量） | 小（通常 1 次；最坏 O(候选)） | 提到函数入口算一次 | 低 |
| K5 | `meta/measure_signatures.cpp:311`、`meta/timesig_events.cpp:202` | 每格左缘同一小窗，签名与拍号两套检测各建一次 `InkBand`（阈值+擦线+投影+连通域） | 58 格/页 = 116 次 band 构建 | 小（20–40 ms/页，推算） | 每格建一次 band，喂两套检测 | 中：跨模块签名 |
| K6 | `meta/meta.cpp:56,64,97,135` | `detect_band_header` 先无条件建 fallback band，再建主 band，超宽字形/点窗再各建一次 | 同一 header 窗口 2–3 次阈值化 + 连通域 | 小（5–15 ms/页，推算） | 一次大 band + 一次组件表 | 中：截断语义要保住 |
| K7 | `measure_split/measure_split.cpp:229-231` | 对每个 base run 在循环内重算每行 `column_runs` | \|runs\|×rows 次重复投影 | 小（2–8 ms/系统，推断） | 每行预算一次 | 低 |
| K8 | `system/printed_glyph.cpp:198`、`system/marks_templates.cpp:161-175` | 每次 `cosine()` 重算输入画布 L2 范数（marks 版连模板范数也重算） | 同画布比 10–30 个模板 → 30× 冗余 | 小（1–3 ms/页，推算） | 范数调用方算一次传入 | 低 |
| K9 | `system/marks_common.cpp:86-91` | `glyph_components` 把 `InkBand::bits` 逐像素 `at<>` 拷进新 `cv::Mat` | 每 band 多一次全量分配+拷贝 | 小（3–10 ms/页，推算） | `cv::Mat` 直接包 `bits.data()` | 低 |

## 7. recognition

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| R1 | `layout/geometry.cpp:73-92` | 先在全分辨率 RGB 上 `cvtColor` 出整页灰度，再 `INTER_AREA` 缩到 4096；注释自己写"2048 足够" | 71.76 MP 页：读 215 MB / 写 72 MB；随后 Otsu+投影再各扫一遍 | 中（实测 recognition 61–75 ms/页几乎是它） | 先 resize 3 通道再灰度；分析图 4096→2048 | 中：会改 Otsu/线行样本，需 P 门 + dump |
| R2 | `classify/thumbnail.cpp:32-41`（resize 在 :86） | 先整页 `cvtColor(RGB2BGR)` 生成全尺寸 Mat，再缩到 ≤1600 | 为缩略图先重排 72 MP，峰值多一份全尺寸图（仅 deepseek 路径） | 中（50–90 ms/页 + 215 MB，推算；未实测） | 先缩再转 BGR | 低 |
| R3 | `classify/cache.cpp:34-40,47` | `image_fingerprint` 把整页 `pixels` `insert` 进 vector 再 SHA-256 | 105–215 MB 白拷 + 朴素哈希（对哈希结果零贡献） | 大（0.3–1 s/页，推算；未实测） | 直接对 `pixels` span 哈希；尺寸/通道拼进 key | 中：cache key 会变 |
| R4 | `pipeline_stages.cpp:128-131,172` | 非流式路径把全部原图留在 `images` 里直到 purify 返回 | V 12 帧 ≈ 119 MB 常驻 | 中（内存，实测） | V 也可流式（需要改接口） | 中 |

## 8. cli / common

| # | 位置 | 代码事实 | 为什么费 | 量级 | 修法 | 风险 |
|---|---|---|---|---|---|---|
| C1 | `review_draw.cpp:56-58,63-65` | `draw_filled_poly`/`draw_filled_ellipse` 每 item `canvas.clone()` + 整页 `addWeighted`（`draw_filled_rect:45-48` 却是对的，只 clone bbox） | night_dancer 每阶段 452 item、两阶段 904 次 × 22.75 MB ≈ 80 GB 内存流量 | 大（5–10 s/曲，推算；与 +15.9 s 增量同量级） | ROI = 旋转椭圆外接框，只 clone/addWeighted ROI | 低–中：ROI 必须盖住椭圆全轴 |
| C2 | `review_annotations.cpp:39` | 16 张整页 review PNG 用 `IMWRITE_PNG_COMPRESSION, 6` | level 6 对 8 MP 图编码很慢 | 中（1.6–4 s/曲，推算） | level 1（体积 +30–60%，只给人看） | 低 |
| C3 | `cli/review_page.cpp:654` | `review.image = page.image`（整页深拷），4 个阶段各自再 `cvtColor` 整页 | 16 × 22.75 MB ≈ 364 MB 拷贝 + 16 次整页转换 | 中（80–150 ms/曲，推算） | 持 `const Image*`；4 阶段共用一次 BGR 底图 | 中：动公共结构，生命周期要保证 |
| C4 | `review_annotations.cpp:47` | 每条 annotation：`Json::parse(rect_to_json_string(bbox))`，先拼字符串再解析 | 2680 条 × (string 分配 + parser) | 小（5–20 ms/曲，推算） | 直接构造 `Json::array({x,y,x1,y1})` | 无 |
| C5 | `review_draw.cpp:13-27,238,464-465` | 每 item 都 `parse_hex_color`（3 次 `stoi(substr)`）；`scaled_item` 整份深拷（含 points vector），scale 常为 1.0 | 2680 条 × 3 次分配；scale=1 时缩放白做 | 小（3–10 ms/曲，推算） | 颜色存 `cv::Scalar`/查表；`scale==1` 直接引用 | 低 |
| C6 | `cli/pipeline_measure_stages.cpp:255-266`、`:90-101` | `--dump` 与 `--review` 同时给时，`dump`/`dump_rests`/`dump_staff` 各被调用两次，每次重新 `to_json` 整树 | 每曲重复序列化 + 写 ~1 MB | 小（40–80 ms/曲，推算） | 序列化一次，两处复用字符串 | 低 |
| C7 | `common/image.cpp:128-149` | `encode_png` 单通道分支多一次整页 `clone()`（3 通道分支是必要的 BGR 转换） | 当前调用方都走 3 通道，属潜伏 | 小（潜伏） | 单通道直接包 `cv::Mat` | 无 |
| C8 | `common/review_draw.cpp` 整体 | 每个 item 各自 `addWeighted` 一遍 | 与 C1 同源 | 并入 C1 | 批量合并 mask 后一次混合 | 低 |

## 9. 系统性（跨层）

| # | 事实 | 为什么费 | 量级 | 建议 |
|---|---|---|---|---|
| X1 | 全仓 `std::thread`/`parallel_for` 为 0；CPU 利用率 175–202% 全来自 OpenCV 单算子内部线程 | 页/格级天然独立却串行；实测单算子开 8 线程没收益（10.7 vs 11.3 ms） | 大（P 类上限 2–4×） | 跨页/跨格线程池，worker 内 `cv::setNumThreads(1)`；结果按 index 收集保确定性 |
| X2 | Release 只有 `/O2 /Ob2 /DNDEBUG`，无 `/arch:AVX2`、无 LTCG | 所有像素循环停留在 SSE2 路径 | 中（像素热点 1.1–1.5×，经验值） | 加 `/arch:AVX2`（需评估老 CPU）+ `/GL /LTCG`；先测 AVX2 |
| X3 | `common::Image` 只有 `std::vector<uint8_t> pixels`，没有 ROI/视图类型 | 每次裁剪/缩放都是整块新拷贝；层间 `Image ↔ cv::Mat` 往返产生隐式拷贝 | 中（每页 2–4 份，实测内存图） | 加 `ImageView{const Image*, Rect}`，或统一内部用 `cv::Mat` 并在边界转换 |
| X4 | 同一格被 3–4 套独立二值化：staff Otsu、rests Otsu(band)、tab_digits min/max、tab_slides min/max | 每格多 2–3 趟全格扫描 + 两次 Otsu | 中（60–150 ms/曲，推算） | 在 `read_measure`/staff 入口算一次灰度+二值化，向下传 |
| X5 | 计时盲区：`pure_staff_line_mask` 在 `prefilter` 计时点之前；review 渲染记在 staff 计时内；`read_rests` 记在 measure 内 | 分项和≠总时间，优化会打在空处 | — | 补齐三个计时点（`staff.line_mask`、`measure.rests`、`review.render`） |
| X6 | 模板库/椭圆 mask 已经是 static 缓存（`head_templates.cpp:174`、`cached_ellipse_mask`） | —（这是好的，列出以防误改） | — | 保持 |
| X7 | 日志/事件按阶段发射，无 `std::endl`、无逐格 JSON | —（这是好的） | — | 保持 |

## 10. 修复批次

**P0：零语义风险，先做（预计 P 类 −10–15%，`--review` −8–12 s）**

1. `review_draw` 的 poly/ellipse 改 ROI clone + ROI 混合（C1）；
2. review PNG `IMWRITE_PNG_COMPRESSION` 6→1（C2）；
3. tab 的两份 min/max 与二值化合并（T1）；
4. `pure_staff_line_mask` 指针化 + 每格算一次共享（S2）；
5. `convertTo` 一趟出浮点墨图、去掉 `1.0 -`（S5）；
6. `findNonZero` 求 bbox 改投影（S4）；
7. `encode_png` 单通道分支去掉 clone（C7）。

**P1：需要精度门，改动局部（预计 P 类再 −25–40%，V 再 −20–30%）**

8. staff 模板网格 16→6（S1，跑 gallery + assessment）；
9. `CCORR_NORMED` 粗排 + `CCOEFF` 复核 top-K（需验证区分度）；
10. V 双流水线合并（P1）、每带整页重建改预分配（P2）；
11. 每帧预处理合并成一遍（P3/P4/P5）；
12. `read_rests` 加计时后针对性优化（T6）。

**P2：结构性，单独立项**

13. 跨页/跨格并行（X1）；
14. `/arch:AVX2` + LTCG（X2）；
15. `ImageView` / 统一 `cv::Mat` 边界（X3）；
16. 同一格灰度+二值化一次、向下传（X4）；
17. recognition 分析图先缩后灰度（R1）、cache 指纹去拷贝（R3）。

## 11. 附录：复测

```powershell
# 时间/内存（占比看这里，绝对值跨时段漂移 ±30–50%）
.venv\Scripts\python.exe tools/perf/run_perf.py --repeat 3 --out $env:TEMP\aiaomr_perf\after.json
# 峰值定位
.venv\Scripts\python.exe tools/perf/mem_timeline.py --input assessment/P/old_man_and_sea/images --class P
# 逐字节对照（改前后各跑一次 --dump，比对 PNG 哈希）
# assessment 硬门
.venv\Scripts\python.exe tools/assessment/run_assessment.py --set assessment/P --until measure
```

## 12. 附录：怎么判断新代码是不是反模式

改/加代码时过一遍这 10 问，任一项为"是"就该停下来量一下：

1. 这个循环里的量，是不是**循环不变量**？（`ink_extents` 在三重循环内层、`GlyphClassifier` 每格重建）
2. 同一块像素/同一张图，本次运行里**第几次**被转成灰度/二值化/浮点？
3. 这个 `clone()`/`copyTo`/按值传参，是**要改**还是**只读**？只读就别拷贝。
4. 这个 ROI 是"整页"还是"真正需要的范围"？全页 `addWeighted`/全格 Hough 都是这个问题。
5. 这次分配的大小，是不是**由输入图像尺寸决定**？是的话能不能复用 scratch？
6. `at<>(y,x)` 在内层循环里吗？能换行指针吗？
7. 有没有一次遍历能同时算出两个量，却被写成两趟？（rows+cols 投影、bbox+面积）
8. 这个模板/常量表是**每次重建**还是 `static` 缓存？
9. 这段代码在 `--dump`/`--review` 路径上吗？如果是，它的耗时会记进哪个计时器？
10. 加进去的量级，能用一个**已有反例**（本文档某条）类比出来吗？不能就说明缺实测。

## 13. 附录：被否掉的候选（避免清单注水）

| 看着像 | 实际 | 为什么不是问题 |
|---|---|---|
| skeleton 的 `Gray::at`/`InkBand::at` | 索引直算、无边界检查 | 不是 `cv::Mat::at<>`，慢访问只在 `glyph_components` 那一处 |
| 模板库"每次都重算" | `printed_glyph/marks_templates/printed_count` 都是函数内 `static` 一次构建 | 已是缓存 |
| `std::map` 派发（`api_meta.cpp`、`review_page.cpp`） | 键是小节数/系统数（≤几百），每小节一次 | O(log n) 差 <1 µs |
| `load_prompt_assets` 每页读 3 个 prompt | KB 级文件 + OS cache；V 12 页 recognition 合计 1 ms | 不值得缓存 |
| 滑音 Hough "在整格跑" | 输入已是 TAB 行裁片，y 又收到带内 | 只剩 x 方向收紧这一个小优化 |
| `review` 每页重复读 JSON | 只用内存对象，没有 `parse_json_file` | `review_index` 每曲 4 次读写 17.8 KB，毫秒级 |
| `crop_image`/`crop_region` | 逐行 `std::copy`，无整图 clone | 裁片本身是交付物 |
| `median_int` 等按值收 `vector` | 元素 ≤6，调用几千次 | 总价 <1 ms，改签名低于噪声 |
| `parse_hex_color` 的 `stoi` | 已并入 C5（2680 条 × 3 次） | 量级小，但顺手可改 |
| AI 重试循环 | 缩略图/body 在循环外只算一次 | 已是对的 |
| V 的 `median_denoise` | `system_stitch` 下直接跳过 | 已避免 |
| 非 V 的 `PageRuntime` | 每页用完即释放 | 常驻只在 V（K2） |
| `encode_png` 两个分支 | 3 通道分支是必要的 RGB→BGR | 只有单通道分支潜伏浪费（C7） |

> 本清单由三段只读代码审计 + 本轮实测合成；标"推算/推断"的条目没有做隔离计时，
> 落地前应先补对应计时点（X5）再决定排期。
