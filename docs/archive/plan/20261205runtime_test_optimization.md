# 运行 / 测试速度优化分析（2026-12-05）

对象：当前工作区（HEAD `8d63b32` + 已落地 PCH）的 `--until measure --provider stub` 运行链
和 `aiaomr_measure_tests`。本文只做优化分析：给出瓶颈、算法/缓存/数据结构改法、
预估收益、风险与验收；不改业务代码。

**原则**：优先减少工作量和重复计算，最后才考虑加并行。下文的 P0/P1 都是算法、缓存或
数据结构改动；并行只作为 P2 的兜底，且必须先证明单线程工作量已经降下来。

测量环境：Windows / MSVC 14.43 / Release `/O2` / 20 逻辑核；PCH 默认开启。
同一轮内重复测量 CV < 1%；绝对值受后台负载影响，**结论以占比、单格成本和 worker·秒为主**。

## 0. 结论

1. **运行第一瓶颈：measure 的休止模板扫描**。P/night_dancer 单线程 30.0 s 里 measure 20.6 s，
   其中 `measure_rests_sum` 20.1 s（97.5%），约 248 ms/格。`scan_line` 对每个 x 做标量
   全模板 3×3 邻域评分，失败后试 4 个 y 偏移，再跑 WZNCC；每格至少 3 次扫描。
   这一段的判据（coverage/precision）可以**精确地**改写成 OpenCV 响应图 + 积分图，
   真实裁片代理测量显示单次相关约 3.6 ms，每格 3 次扫描约 22 ms，**有约 10× 空间**，
   而且是纯算法改动，不需要加线程。
2. **第二瓶颈：staff 模板**。t1 下 staff 6.56 s，模板族 4.73 s（72%），单格 p50 79.7 ms。
   现在 7 个模板各在整条 staff 带上做全图 `matchTemplate`；用 1/2 分辨率粗筛 +
   候选点局部复核（候选列表本来就有）可减 2–3×，同样是算法/数据结构改动。
3. **第三块：重复预处理和重复扫描**。staff 做一次灰度/Otsu，rest 又做一次 `to_gray` +
   hysteresis，TAB 再自己来一遍；rest 的 `find_components` 已经产出连通域，模板扫描却仍
   全宽重扫。把每格灰度/二值、模板 mask、连通域索引缓存起来，能再省 10–20%。
4. **测试 66.2 s，97% 在 5 个 fixture 用例**：同一批 273 格被 5 个 `TEST_CASE` 各解码一遍，
   staff 识别被 3 个用例各跑一遍，全部串行。**只做缓存（不并行）** 预计 66 → 25 s 左右；
   rest 优化会顺带把 P TAB 用例从 30.7 s 压到 ~5 s，两者叠加可到 18–20 s。
5. 顺序：**rest 响应图 → 测试 fixture 缓存 → staff 粗筛 → 每格预处理/模板缓存 →
   skeleton/decode 算法 → 最后才评估并行**。
   前两项做完，P/night_dancer 预计从 9.8 s 到 5–6 s，测试到 ~20 s。

## 1. 当前基线

### 1.1 运行（P/night_dancer，4 页 81 格）

| 场景 | 总 ms | decode | purify | skeleton | staff | measure | rests 和 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 8 线程（默认） | 9805 | 730 | 659 | 1466 | 2072 | **4854 (49.5%)** | 36919 |
| 1 线程 | 30012 | 724 | 654 | 1461 | 6557 | **20602 (68.6%)** | 20063 |

其他用例（8 线程）：

| 用例 | 总 ms | 最大头 |
|---|---:|---|
| P/old_man_and_sea | 2757 | measure 733 (26.6%)、purify 685 (24.8%) |
| V/hanabi | 1904 | purify 563 (29.5%)、measure 449 (23.6%)、staff 441 (23.2%) |

单线程分解（night，`staff.done`）：

| 阶段 | 总 ms | 单格 p50 / p95 / max |
|---|---:|---|
| staff | 6557 | 79.7 / 117.0 / 145.2 ms |
| └ template_solid | 1758 | |
| └ template_hollow_large | 1788 | |
| └ template_hollow_small | 1182 | |
| └ candidates | 651 | |
| └ preprocess | 240 | |
| measure | 20602 | — |
| └ rests | 20063 | ≈ 248 ms/格 |

8 线程相对 1 线程只有 3.06×：7.3 s 的可并行段 + 2.84 s 串行地板。
rests 逐格耗时和从 20.1 s 涨到 36.9 s（+64%），说明并行不是免费的；
这也正是“先把单线程工作量降下来”的理由。

### 1.2 测试

`aiaomr_measure_tests`：62 cases / 10792 assertions，全绿，**66.2 s**。

| 用例 | 耗时 s | 占 suite |
|---|---:|---:|
| staff fixture: P TAB 列/音数与 rest 类型 | **30.70** | 46.4% |
| staff fixture: 横梁层数与跨 stem 贡献 | 11.21 | 16.9% |
| staff fixture: 临时记号与附点 | 10.86 | 16.4% |
| staff fixture: 符头数和空心/实心 | 10.63 | 16.1% |
| audit: P 单元 unexplained 低 | 1.57 | 2.4% |
| staff fixture: skeleton truth 格数 | 1.04 | 1.6% |
| 其余 56 个 | ~0.2 | 0.3% |

fixture 只有 4 个单元 / 273 格 / 831 张 PNG。5 个 fixture `TEST_CASE` 各自
`load_crops()`（`src/measure/tests/unit/test_staff_fixture.cpp:28-94`），三个 staff 用例
各对 273 格调用 `read_staff_symbols`（819 次），P TAB 用例对 204 格逐个
`read_measure` + `read_rests`。

## 2. 运行优化

### 2.1 P0：休止模板匹配改成响应图（算法）

现状（`src/measure/staff/rest/rest_template_match.cpp`）：

- `scan_line` 对每个 x 调 `score_at`（`:259-260`）；
- `score_at` 遍历模板每个像素，做 `any_dark_near` / `any_template_near` 的 3×3 邻域检查
  （`:185-202`），每个位置约 2×9×模板面积次判断；
- 门不过时对同一 x 再试 4 个 y 偏移（`:262-275`），最坏 5×；
- 仍不过则跑两遍 `rest_weighted_zncc`（`:281`）；
- 每格至少 3 次 `scan_line`（`rest_template.cpp:191,206,212`），mask 每次重建（`:255`）。

改法：把门禁用的 coverage/precision 做成 **2D 响应图**，只把昂贵的 WZNCC 留给候选。
判据和阈值完全不变：

1. 每个模板预计算 `templ`（0/1）、`templ_dilated`（3×3，0 边界）、`ink_count`，
   以 `(deg 量化, 模板族)` 为键缓存。
2. 每个格子预计算 `binary_f`、`binary_dilated`、`integral(binary)`。
3. `covered(x,y)` = `matchTemplate(binary_dilated_f, templ_f, TM_CCORR)`；
   `explained(x,y)` = `matchTemplate(binary_f, templ_dilated_f, TM_CCORR)`；
   `target_ink(x,y)` 用积分图 O(1)。
   `coverage/precision/score` 的公式与 `score_at` 逐位一致，只是标量循环换成 SIMD 相关。
4. 一次算出整张响应图后，`scan_line` 的 y 偏移只是读不同行，不再重复评分。
5. 只对 `coverage>=0.80 && precision>=0.55` 的位置计算 WZNCC（当前 rescue 的前置条件），
   保持 `kRestRescueWzMin` 等阈值不变。
6. 同一格内 quarter/eighth/multi 复用 binary、积分图和 eighth 模板 mask。

实测代理（真实裁片 1375×488，`cv2.matchTemplate` 单次中位）：

| 操作 | 时间 |
|---|---:|
| coverage `matchTemplate` | 3.6 ms |
| precision `matchTemplate` | 3.6 ms |
| `integral` | 0.6 ms |
| `dilate 3×3` | 0.2 ms |

每格 3 次扫描 × 2 次相关约 22 ms，对应现在 ~248 ms/格，**约 10×** 空间；
其中 `find_components` 是 O(像素) 的连通域，预计 3–8 ms/格，不是大头。
预期：night t1 30.0→12–14 s；t8 9.8→5.2–6.0 s；P 每页 2.45→1.3–1.5 s。

风险：响应图坐标/边界必须与 `score_at` 逐位一致；先写“旧 score_at vs 新响应图”
逐点对比测试，再用 fixture rest 计数和 `assessment/P` 硬门回归。

### 2.2 P0/P1：用连通域做空间索引，减少扫描窗口（数据结构）

`read_rests` 已经调用 `find_components`（`rest_candidates.cpp`）拿到谱表带内、
去掉谱线后的连通域（注意/符干/梁/休止都在里面）。现在 `merge_template_rests`
完全不用这些框，仍对整格 3 次全宽扫描。

改法：

1. 把 `components` 的 bbox 传进 `match_rest_templates`，按模板尺寸过滤
   （宽/高在休止字形范围内），只在这些框外扩模板半径的窗口里评估响应图。
2. 组件数远小于列数；多数格子只有 0–3 个休止，空白位置根本不需要评分。
3. 连通域为空时直接返回，不做 3 次扫描 + WZNCC。
4. 过滤器只做“可能包含休止”的几何预筛，不改变最终判据；漏掉的组件仍可在全宽
   响应图兜底（可配置开关，默认窗口模式）。

这是纯 measure 内部的数据结构改动；与 2.1 叠加，预期在 10× 基础上再省 2–5×
（视每格组件数）。先用 `--dump` 的 evidence/组件统计验证召回，再切默认。

### 2.3 P1：staff 模板粗筛 + 候选局部评分（算法）

现状：7 个模板各在整条 staff 带上跑 `cv::matchTemplate(TM_CCOEFF_NORMED)`
（`src/measure/staff/head/scan.cpp:95-103`），单格 p50 79.7 ms，模板 72%。

改法（按风险从低到高）：

1. **1/2 分辨率粗筛 + 全分辨率复核**：在 1/2 staff 带上匹配降采样模板，
   取局部极大值，回到全分辨率只在候选点 ±模板半径的小 patch 上精确评分。
   matchTemplate 成本约按面积降 4×，预期 staff 模板 4.7→1.5–2.0 s（t1）。
2. **候选点局部评分**：candidates 阶段已经产出候选中心（650 ms，数据结构是点集），
   把全图 `matchTemplate` 换成对每个候选 patch 的局部相关；候选数远小于像素数。
   需要保证候选召回，风险高于 1，作为 1 的后续。
3. **模板分组预筛**：按候选的宽高/填充率先选 solid vs hollow small vs large，
   每组只跑对应模板，减少 7 个模板的乘数。

预期：staff t1 6.56→3.0–4.0 s；t8 2.07→1.0–1.3 s。
回归：fixture 符头/空心数、assessment notehead F1 不变。

### 2.4 P1：每格预处理/模板缓存（缓存）

当前重复：

- staff `preprocess` 240 ms（`to_gray` + Otsu）；
- rest `match_rest_templates` 内部又 `to_gray` + `binary_ink_hysteresis`
  （`rest_template.cpp:144-147`）；
- rest `find_components` 内部再 `to_gray` + Otsu（`rest_candidates.cpp`）；
- TAB 扫描也有自己的输入转换；
- `resample_template`/`build_rest_masks` 每格每扫描重建。

改法：

1. 在 measure 层内部定义 `CellScratch { gray, binary_hysteresis, integral }`，
   由 `read_measure_cell` 创建一次，传给内部 `read_measure`/`read_rests`/`audit_measure`
   的重载；public API 不变（内部 overload）。
2. `find_components` 复用 `CellScratch.gray` 和自己需要的 Otsu 二值；
   与 hysteresis 二值分开（语义不同），但灰度只算一次。
3. 模板 mask/resample 结果按 `(deg 量化, 模板族)` 缓存；跨格复用，
   用 `std::map` + `mutex` 或按 worker 的 thread-local 缓存。
4. `components` 的 bbox 向量保留给 2.2 的窗口索引。

预期：每格省 5–15 ms；night t1 约 −0.4–1.0 s，t8 约 −0.2–0.5 s。
风险：缓存键必须包含 deg/模板版本；不能跨输入图片缓存二值图。

### 2.5 P2：skeleton / decode 的算法优化（不是并行）

- **skeleton 1.46 s**：`build_skeleton`（`src/skeleton/api/build.cpp:59`）按页串行，
  每页做 `to_gray` + 行投影/系统检测。先做算法级：
  - 标量逐像素灰度换成 SIMD `cvtColor` 或查表（11-28 报告估算 80–160 ms/4 页）；
  - 行投影用积分图/前缀和，避免每个 system 重扫整页；
  - 复用 purify 已算过的内容框/行统计（如果 purify 能顺带产出，属于 API 扩展，先评估）。
- **decode 0.73 s（139 MP，5.2 ms/MP）**：`decode_image` 现在是 2 份全尺寸缓冲
  （`imread` 的 BGR + `cvtColor` 直接写进 `Image::pixels`），不是 3 份。
  还能省的空间：
  - OpenCV 4.10 没有 `IMREAD_COLOR_RGB`；升级到 4.11+/5.x 可直接解码成 RGB，
    省掉 `cvtColor`（约 1.1 ms/MP，4 页 ~0.15 s）；
  - 让 `Image` 直接接管 `cv::Mat` 缓冲，省掉写 `pixels` 的一次拷贝（~0.1 s，主要省内存）；
  - `IMREAD_REDUCED_COLOR_2/4` 实测只省 10–16%（libpng 仍要整幅 inflate），
    且 P/old_man 半分辨率 7234 < 目标 8192，会丢精度，不能默认用。
  结论：算法上最多再省 10–15%（~0.1 s），占优化后总时长约 2%；先不动，优先 staff。
- 这些做完后串行地板可从 2.84 s 降到 ~2.2–2.5 s。

### 2.6 最后才考虑并行

只有当前面算法/缓存落地、单线程工作量降下来后，才评估：

- `parallel_for_cells` 内嵌套 OpenCV 线程（rests worker·秒 20.1→36.9，+64%）；
- decode 预取下一页、skeleton 页级并行。

并行是放大器，不是替代品：当前 8 线程只有 3.06×，先加线程只会把 36.9 s 的浪费放大。
如果算法优化后仍需要并行，优先做“并行段内 OpenCV 单线程”的 A/B，再决定是否加。

## 3. 测试优化（缓存优先，不并行）

### 3.1 目标

66.2 s → **18–22 s**，不改断言、不跳过用例、不降低覆盖。

### 3.2 改法

1. **fixture 级共享缓存（P0，缓存）**
   在 `test_staff_fixture.cpp` 加进程级 `FixtureCache`：
   - 每个 unit 只 `load_crops()` / `load_expected()` 一次；
   - 每格只跑一次 `read_staff_symbols`，存 `StaffSymbols`；
   - 横梁/符头/临时记号三个用例复用同一份结果。

   预计 staff 三个用例 32.7 s → 10–12 s；PNG 解码从 ~4.1k 次降到 831 次。
2. **让 rest 优化顺带解决 P TAB 用例（算法）**
   P TAB 用例 30.7 s 里绝大部分是 `read_rests` 的模板扫描；2.1/2.2 落地后
   预计 30.7→4–6 s，不需要在测试里另写并行。
3. **缓存 measure 结果（可选，缓存）**
   P TAB 用例按格缓存 `(tab, rests)`，如果以后多个用例要读同一格，可直接复用；
   当前只有一个用例，先不做。
4. **保留完整覆盖**
   不建议把 fixture 用例减到 1 个 unit；如果 suite 仍 >30 s，再按 `[fixture][slow]`
   拆 ctest label，默认提交检查跑 fast 层，fixture 门禁单独跑；不要用 `SUCCEED` 静默跳过。

预期：缓存后 ~35 s；rest 优化后 ~18–22 s；不需要测试内并行。

## 4. 优先级与验收

| 优先级 | 动作 | 类型 | 预估 | 验收 |
|---|---|---|---|---|
| P0 | 休止模板响应图 + 积分图 | 算法 | measure −80~90%，night 9.8→5.5–6.0 s | measure 测试全绿；P/V assessment 硬门；rest 计数逐格不变 |
| P0 | 测试 fixture 缓存 | 缓存 | staff 用例 32.7→10–12 s | 62 cases / 10792 assertions 全绿，无 skip |
| P1 | 连通域窗口索引 | 数据结构 | 在 P0 基础上再 −2~5× 扫描量 | rest 召回不变；组件统计可解释 |
| 已落地 | staff 1/2 粗筛 + 候选收紧 | 算法 | staff t8 2203→1085 ms；night 5813→4105 ms | 63 cases 全绿；P/V assessment pass |
| P1 | 每格预处理/模板缓存 | 缓存 | t1 −0.4–1.0 s | 同输入输出一致；缓存键含 deg/版本 |
| 已落地 | skeleton 算法（extents/flatten/cut 复用） | 算法 | skeleton 1456→924 ms；night 4866→4323 ms | 63 cases 全绿；P/V assessment pass |
| P2 | decode 直读 RGB / Image 接管缓冲 | 算法 | decode −10~15% | 峰值内存不升；图像逐字节一致 |
| P2 | 并行/线程嵌套 | 并行 | 最后 A/B | 同输出；CPU 利用率下降 |

当前组合结果：P/night_dancer 8 线程 **4.1 s**（每页 1.03 s），测试 **11 s**；下一档目标 ≤3.5 s / ≤8 s。
以上不依赖新增并行。

### 4.1 已落地（2026-12-05）

1. **rest 响应图**：[rest_template_match.cpp](../../../src/measure/staff/rest/rest_template_match.cpp)
   用 `matchTemplate` + 积分图做 coverage/precision 响应图，只把候选 x 交给原来的
   精确 `score_at` 复算（近似筛 + 精确兜底，margin 1e-4），保持 gate/WZNCC/NMS 逐位一致。
   新增 [test_rest_response.cpp](../../../src/measure/tests/unit/test_rest_response.cpp) 在真实裁片上
   逐点对比响应图与 `score_at`（2806 assertions）。
2. **fixture 缓存**：[test_staff_fixture.cpp](../../../src/measure/tests/unit/test_staff_fixture.cpp)
   按 unit 缓存 `load_crops`/`load_expected`，按 `MeasureCrop*` 缓存 `StaffSymbols`；
   5 个用例共享，staff 识别每格只跑一次。

实测（同一二进制、同一轮）：

| 场景 | 优化前 | 优化后 |
|---|---:|---:|
| P/night_dancer 8 线程总耗时 | 9805 ms | **5813 ms** |
| ├ measure | 4854 ms | **738 ms** |
| └ rests 逐格耗时和 | 36919 ms | **4708 ms** |
| P/night_dancer 1 线程总耗时 | 30012 ms | **13541 ms** |
| ├ measure | 20602 ms | **3319 ms** |
| └ rests | 20063 ms | **2755 ms**（34 ms/格） |
| P/old_man_and_sea 8 线程 | 2757 ms | 2203 ms |
| V/hanabi 8 线程 | 1904 ms | 1596 ms |
| measure 测试 suite | 66.2 s | **16.5 s** |
| └ P TAB 用例 | 30.70 s | 4.23 s |
| └ 三个 staff fixture 用例 | 32.7 s | 11.3 s（首次识别）+ 缓存命中 |

正确性：

- `aiaomr_measure_tests` 63 cases / 13598 assertions 全绿（新增响应图等价测试）；
- `assessment/P`、`assessment/V` 的 `--until measure --formal` 全部 pass；
- P TAB 的 rest 计数、staff fixture 的符头/横梁/临时记号断言均未改。

优化后第一瓶颈变成 **staff（8 线程 2.2 s，占 38%；t1 7.2 s）**，其次 skeleton 1.47 s、
decode 0.73 s、purify 0.65 s。

3. **staff 1/2 粗筛 + 全分辨率复核**（[scan.cpp](../../../src/measure/staff/head/scan.cpp)）：
   大裁片先在 1/2 staff 带上 matchTemplate，局部极大按分数取前 N 个/模板，
   回全分辨率在峰附近做一次小 ROI 匹配；小裁片保留原全分辨率路径。
   两种路径共用原来的 ink_fraction/去重/verify_candidate 过滤。
   粗筛参数从初版 128 峰/0.35 收紧到 **64 峰/0.45，复核门 0.50**；
   verified 从 1926 降到 770（同一批 fixture/assessment 仍全过）。

| 指标 | 优化前 | 优化后 |
|---|---:|---:|
| P/night_dancer 8 线程总耗时 | 5813 ms | **4105 ms** |
| ├ staff | 2203 ms | **1085 ms** |
| P/night_dancer 1 线程总耗时 | 13541 ms | **8763 ms** |
| ├ staff | 7185 ms | **2988 ms** |
| ├ staff 模板匹配 | 5299 ms | **1077 ms** |
| └ staff candidates | 694 ms | 776 ms |
| measure 测试 suite | 16.5 s | **11 s** |

正确性：63 cases / 13598 assertions 全绿；`assessment/P`、`assessment/V` 的
`--until measure --formal` 全部 pass。

4. **skeleton 算法优化**（[preprocess.cpp](../../../src/skeleton/system/preprocess.cpp)、
   [lines.cpp](../../../src/skeleton/system/lines.cpp)、[page.cpp](../../../src/skeleton/api/page.cpp)）：
   - `ink_extents` 从逐像素 min/max 改成“左右两端找首/末墨迹”，并预先把 cut 转成 uint8；
   - `flatten_illumination` 预计算 x 方向的 tile 下标/权重，内层不再每像素 floor/clamp/lambda；
   - `find_systems` 接收 build 已算好的 cut，去掉每页重复的 `adaptive_cut`；
   - 保持行检测/系统切分判据不变。

| 指标 | 优化前 | 优化后 |
|---|---:|---:|
| P/night_dancer 8 线程总耗时 | 4866 ms | **4323 ms** |
| ├ skeleton | 1456 ms | **924 ms** |
| P/night_dancer 1 线程 skeleton | 1447 ms | **934 ms** |
| P/old_man_and_sea 8 线程 | 2058 ms | 1908 ms |
| V/hanabi 8 线程 | 1487 ms | 1339 ms |

当前耗时结构（night，8 线程，总 4105 ms）：staff 1085 ms（26%）、skeleton 924 ms（23%）、
decode 735 ms（18%）、measure 684 ms（17%）、purify 652 ms（16%）。
下一步优先 decode 的拷贝/直读 RGB（§2.5）和每格预处理/模板缓存（§2.4），仍不加并行。

## 5. 测量与复现

```powershell
# 运行阶段
.\.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 3 `
  --cases P/night_dancer P/old_man_and_sea V/hanabi --out build\tmp\opt_after.json

# 单线程归因
$env:AIAOMR_THREADS = 1
build\ninja\src\cli\aiaomr.exe run --input assessment\P\bass\night_dancer\images `
  --out build\tmp\t1 --class P --until measure --provider stub --json

# 测试
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
build\ninja\src\measure\aiaomr_measure_tests.exe --durations yes
```

## 6. 不做 / 风险

- **不先加线程**：当前 8 线程只有 3.06×，先加只会放大嵌套并发。
- **不降分辨率**：P 类已经用 `target_tab_band_px=76` 降过一次；再降会丢音符。
- **不删模板族**：16/32 分休止已改模板路径，删掉会回到形态学误判。
- **rest 响应图必须逐位对齐**：`any_dark_near`/`any_template_near` 的边界语义要用
  0 边界 dilation 精确复现；先写“旧 score_at vs 新响应图”逐点对比测试，再替换主路径。
- **连通域窗口索引**要先证明召回：组件过滤条件太紧会漏掉与符干/梁粘连的休止；
  用 fixture 的 rest 计数 + `--dump` evidence 回归，保留全宽兜底开关。
- **缓存键**：二值图不能跨图片缓存；模板缓存必须带 deg 量化/模板版本；
  测试缓存以 unit 路径为键，fixture 变更时重新加载。
- skeleton 的算法优化不要改变行检测结果；先加 sub-stage 计时再改。

## 7. 建议的落地顺序

1. rest 响应图：先写 score 对比测试，再替换 `scan_line` 内部；跑 fixture + assessment。
2. 测试 fixture 缓存（独立、低风险）；同时让 rest 优化自然降低 P TAB 用例。
3. 连通域窗口索引 + 每格预处理/模板缓存。
4. staff 1/2 粗筛（已完成）。
5. skeleton 算法（已完成）、decode 直读 RGB；最后才评估并行。







