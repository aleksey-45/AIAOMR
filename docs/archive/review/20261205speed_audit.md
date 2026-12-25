# 速度审计：运行 / 测试 / 编译（2026-12-05）

审计对象：工作区 `E:\Workspace\AIAOMR` 当前未提交状态（HEAD `f8d23e2` + 大量 WIP 改动）。
测量窗口 2026-12-05 12:59–13:38，Windows / MSVC 14.43 / Release `/O2` / Ninja / 20 逻辑核。
只测速度和计数，不改业务代码；所有生成物在 `build/tmp/`。

> 干扰声明：测量期间另一个会话在跑 `tools/run_cases.ps1 -Mode fuzz`（Godot，平均约 0.5 核）
> 和一次 `run_assessment.py`；13:13–13:16 还有另一个会话在改
> `include/aiaomr/measure/api.hpp`、`src/writers/score_doc/rhythm_events.cpp`。
> 同一轮内重复测量 CV < 1%，但绝对值应看作**偏高的上界**；结论以占比和 CPU 时间为主。

## 0. 结论

1. **运行最大头是 measure 的休止模板匹配**：P/night_dancer 占 wall 47.6%、t1 下占总耗时约 69%
   （t1 下 22.5 s / 81 格 = 278 ms/格），`staff`（22.2%）和串行段（decode+purify+skeleton，
   30%）排其后。8 个格线程只换来 3.2× 加速，因为每个 worker 内部又开了 OpenCV 线程。
2. **测试 87.5 s，97% 花在 5 个真实 fixture 用例**；单是 P TAB 用例 37.3 s。原因是同一批
   273 个格在 5 个 `TEST_CASE` 里各解码一遍裁片、staff 识别又重复跑 3 遍，而且全部串行。
3. **编译全量 CLI 86.9 s / 210 个 TU / 累计编译 1548 s**：平均 7.4 s、p90 9.1 s、max 14.7 s。
   每个 TU 的固定头文件成本约 2 s：`nlohmann/json.hpp` 单独预处理就是 172k 行 / 5 MB，
   `common/api.hpp` 又把它带进**所有** TU；项目自身代码只占很小一部分。
4. **头文件依赖完全没被 Ninja 记录**（`#deps 0`）：改公共头文件 0.33 s 就 "no work to do"，
   是假增量，且会留下 stale 目标文件。实测已出现一次 linkage 不一致；用
   `chcp 65001` 重新 configure 后 `#deps` 正常（见 §3.3）。
5. 优先级：**修 deps（正确性）> 休止模板扫描 > 测试去重/并行 > json 头外移 + PCH**。

## 1. 运行速度

### 1.1 当前阶段耗时（`--until measure --provider stub`）

每用例先 warmup，再 2 次取中位数（`tools/perf/run_perf.py --repeat 2`）：

| 用例 | 总 ms | decode | purify | skeleton | staff | measure | 其中 rests 逐格耗时和 |
|---|---:|---:|---:|---:|---:|---:|---:|
| P/night_dancer（4 页 81 格） | 10386 | 793 | 734 | 1584 | 2311 | **4946 (47.6%)** | 37633 |
| P/old_man_and_sea（1 页 58 格） | 3276 | 438 | 769 | 465 | 687 | 908 (27.7%) | 6162 |
| V/hanabi（4 帧 69 格） | 2203 | 99 | 638 | 401 | 545 | 517 (23.5%) | 3862 |

复测（默认 `build/ninja` 二进制）P/night_dancer：总 11398 ms，measure 5552 ms，
`measure_rests_sum` 42108 ms，staff 2462 ms。与本表同量级，确认不是单次抖动。

读法：

- `measure_rests_sum` 是**逐格耗时求和（worker·秒）**，不是 wall。
  night 的 measure wall 4.95 s、rests 逐格耗时和 37.6 s ⇒ measure 阶段约 95% 的并行工作量花在 `read_rests`
  （`src/cli/pipeline/measure_cells.cpp:52`），TAB 数字识别只占小头。
- P 类每页 2.6 s（night）/3.3 s（old_man），高于 outline 的 ≤2 s/页目标；即使扣掉后台干扰，
  也没有余量。
- V 类的第一大头仍是 purify（28.9%），休止模板也占 23.5%。

### 1.2 线程缩放：8 线程只有 3.2×

同一个 P/night_dancer，只改 `AIAOMR_THREADS`：

| 线程 | 总 ms | measure wall | rests 逐格耗时和 | staff wall | 加速比 |
|---:|---:|---:|---:|---:|---:|
| 1 | 33539 | 23115 | 22477 | 7269 | 1.00× |
| 4 | 13626 | 7542 | 29284 | 2794 | 2.46× |
| 8（默认） | 10386 | 4946 | 37633 | 2311 | 3.23× |

串行地板 = decode 0.79 + purify 0.73 + skeleton 1.58 ≈ 3.1 s。按 Amdahl，
(23.1+7.3)/8 + 3.1 = 6.9 s 是 8 线程的理想值，实测 10.4 s，损失 3.5 s。
同时 rests 的逐格耗时和从 22.5 s 涨到 37.6 s（+67%）：`parallel_for_cells` 起 8 个 worker
（`src/cli/pipeline/parallel_cells.hpp:24`），每个 worker 里的 OpenCV 操作又默认开
`cv::getNumThreads()` 个线程，形成 8×N 的嵌套并发，CPU 利用率只有 664%（6.6/20 核）。

### 1.3 休止模板为什么贵

`read_rests` 每格重新做灰度 + hysteresis 二值（`src/measure/staff/rest/rest_template.cpp:144-147`），
然后至少 3 次全宽扫描：`find_multi_rests`、quarter、eighth（同文件 `:191,206,212`）。
每次 `scan_line`（`rest_template_match.cpp:242`）：

- 对**每一个 x**（格子宽，P 类常见 700–1400 px）调用 `score_at`；
- `score_at` 遍历整个模板（约 20×40），每个模板墨/目标墨像素各做一次 3×3 邻域检查
  （`any_dark_near` / `any_template_near`，`:185-202`），即 ~9× 放大；
- 门不过时还对同一个 x 再试 4 个 y 偏移（`:262-275`），最坏 5×；
- 仍不过则跑两遍 `rest_weighted_zncc` 复核（`:281`）；
- 顺序扫描无法用积分图/早停，纯标量。

粗算单格：1300 x × 800 px × 9 × 5 已是数千万次邻域判断/模板，再乘 3 个模板族，
与实测 278 ms/格吻合。`build_rest_masks` 还在每次 `scan_line` 里重建（`:255`），
同一格的 quarter/eighth/multi 三份 mask 完全可复用。

### 1.4 staff 与串行段

staff 的 t1 子计时（`staff.done.timings_ms`，总 7269 ms）：

| template_solid | template_hollow_large | template_hollow_small | candidates | preprocess | 其余 |
|---:|---:|---:|---:|---:|---:|
| 1936 (27%) | 1982 (27%) | 1314 (18%) | 720 | 267 | 250 |

模板族合计 5232 ms = 72%，与 11-28 报告的 78–82% 一致。并行后 staff wall 2.3 s，
但 8 线程同样只加速 3.1×。

decode/purify/skeleton 都在 `pipeline_stages.cpp:175` 的同一个串行 for 里按页执行：
decode 0.79 s、purify 0.73 s、skeleton 1.58 s，合计 3.1 s，占默认总时长 30%。
这三段目前没有页级/系统级并行。

## 2. 测试速度

### 2.1 现状

`aiaomr_measure_tests`（62 test cases / 10792 assertions，全绿）单进程 **87.5 s**：

| 用例 | 耗时 s | 占 suite |
|---|---:|---:|
| staff fixture: P 真图骨架上的 TAB 列/音数与 rest 类型 | **37.33** | 42.7% |
| staff fixture: P+hanabi 真图骨架上的符头数和空心/实心 | 18.18 | 20.8% |
| staff fixture: 真实页横梁层数与跨 stem 贡献 | 14.76 | 16.9% |
| staff fixture: 小节内临时记号与附点 | 13.41 | 15.3% |
| audit: P 单元真实检出后 unexplained 低且无候选 | 2.15 | 2.5% |
| staff fixture: skeleton truth 的格数与多小节展开 | 1.25 | 1.4% |
| 其余 56 个用例合计 | 0.4 | 0.5% |

即 **97.1% 的 suite 时间在 5 个真实 fixture 用例**（`src/measure/tests/unit/test_staff_fixture.cpp`），
算上 audit 的真实页用例是 99.5%。
同一份测试在 13:00 的旧快照上是 101.2 s / 56 cases（P TAB 用例 49.1 s）；两次相差主要来自
13:13–13:16 另一个会话的改动，说明这份 suite 的绝对值会随当前 WIP 漂移，量级和归因不变。

### 2.2 为什么慢

fixture 只有 4 个单元 / 273 个显示格 / 831 张 PNG：

| 单元 | 格数 | skeleton PNG |
|---|---:|---:|
| P/kletka | 65 | 195 |
| P/night_dancer | 81 | 243 |
| P/old_man_and_sea | 58 | 174 |
| V/hanabi | 69 | 207 |

但 5 个 `TEST_CASE` 各自无条件调用 `load_crops(unit)`（`:28-94`），每次把该单元所有格的
crop/staff/tab 三张 PNG 全部解码；5 个用例合计约 5×273×3 ≈ **4.1k 次 PNG 解码**，
而总 PNG 只有 831 张。

更贵的是识别重复：

- 横梁（`:119`）、符头（`:191`）、临时记号/附点（`:370`）三个用例各自对全部 273 格调用
  `read_staff_symbols`，共 **819 次**；生产路径同样的 staff 识别 81 格只要 2.3 s（8 线程）
  或 7.3 s（单线程），测试是 46.4 s 串行、约 57 ms/次。
- P TAB 用例（`:301`）对 204 个 P 格逐个 `read_measure` + `read_rests`，37.3 s ≈ 183 ms/格；
  与生产 t1 的 measure 285 ms/格同量级，说明它就是在**单线程重跑生产最贵的那一段**，
  只不过没有并行、也没有跨用例复用。

### 2.3 测试编译

`aiaomr_measure_tests` 在库已就绪时增量构建 **14.8–20.9 s**（20.9 s 含 vcvars 2.5 s）：

- `catch_amalgamated.cpp` 单 TU **12.8 s**（512 KB 头 + 实现，/O2）；
- 19 个测试 TU 各 3.7–10.9 s，链接 1.6 s。

测试编译不是主要瓶颈，但每个测试 TU 仍为 `common/api.hpp`→json 付固定成本（见 §3.2）。

## 3. 编译速度

### 3.1 全量与增量

| 场景 | 命令 | 实测 |
|---|---|---:|
| 无改动 | `ninja -C build\ninja aiaomr` | **0.34 s** |
| 改一个叶子 `.cpp`（candidates.cpp） | 1 TU + measure.lib + exe | **4.91 s** |
| 强制作废 measure 库（58 TU） | `-j 20` | **22.35 s** |
| 全量 CLI（210 TU） | `-j 20` | **86.9 s**（另一次 84.2 s） |
| 全量 CLI（210 TU） | `-j 14` | 91.5 s |
| 测试目标增量（libs 已就绪） | 23 步 | 20.9 s |

全量构建的 210 个编译步骤耗时合计 **1548 s（逐 TU wall 求和）**，平均 7.4 s，p50 7.39 s、p90 9.06 s、
max 14.7 s（`src/cli/core/options.cpp`）。86.9 s wall ≈ 17.8 个逻辑核持续满载：
它是**吞吐受限**，不是关键路径受限；`-j 14` 更慢，20 已是本机较好的值。

链接不贵：exe 2.49 s；各静态库 0.18–1.48 s。

### 3.2 每个 TU 的固定成本：json 头

用与项目相同的 `/O2 /utf-8` 单独编译探针（vcvars 环境，空载）：

| 编译单元 | 时间 | 预处理行数 / 大小 |
|---|---:|---:|
| `int main(){}` | 0.18 s | — |
| 只 `#include <nlohmann/json.hpp>` | 2.02 s | 172,363 行 / 5.0 MB |
| 只 `#include <opencv2/imgproc.hpp>` | 0.97 s | 159,726 行 / 4.2 MB |
| 只 `#include "aiaomr/common/api.hpp"` | 2.09 s | 172,640 行 / 5.0 MB |
| 真实 TU `src/measure/tab/digits/candidates.cpp` | 2.14 s | 174,485 行 / 5.1 MB，97 个头 |

`include/aiaomr/common/api.hpp:19` 直接 `#include <nlohmann/json.hpp>`，
而所有层的 public 头都包含 `common/api.hpp`；所以 **210 个 TU 每一个都先解析 17 万行
JSON + STL**，项目代码只有几百行。空载下真实 TU 的 2.14 s 里约 1.9 s 是这层固定头
（`common/api.hpp` 探针 2.09 s vs 空 TU 0.18 s）；并行时每个 TU 仍要独立走完 5 MB 预处理，
这部分不会因为并行而消失。

**PCH 原型（13:50 补测）**：把 `common/api.hpp` + `<opencv2/core.hpp>` + `<opencv2/imgproc.hpp>`
做成一个 PCH（`/Yc`，构建 2.28 s，223.6 MB），同一个 `candidates.cpp` 用 `/Yu` 编译从
**2.08 s 降到 0.45 s（4.6×）**。这条路线不改源码、不改头文件布局，只加 CMake
`target_precompile_headers`，具体见 §4.3。

### 3.3 头文件依赖是坏的（正确性 + 速度）

`ninja -t deps` 对任意对象都只有 `#deps 0`：

```
src/measure/CMakeFiles/aiaomr_measure.dir/tab/digits/candidates.cpp.obj: #deps 0 ...
```

后果实测：

- `touch include/aiaomr/measure/api.hpp` 后构建：**0.33 s，"ninja: no work to do"**。
  即改公共头不会重编任何依赖它的 TU；如果只按“增量构建成功”判断，会得到**旧二进制**。
- 审计期间另一个会话修改了 `include/aiaomr/measure/api.hpp`（13:13），
  随后一次只剩 14 步的增量构建在链接时报 `LNK1120 unresolved external`；
  必须整目录重建才恢复（本次 86.9 s 的全量就是这么来的）。
- `docs/build.md:131` 已把这个现象记成“中文 VS 的 /showIncludes 前缀不被识别”，
  并建议删 obj 重建——这正是每次改头都要付全量代价的原因。

根因已定位到字节级：`build/ninja/CMakeFiles/rules.ninja` 里的
`msvc_deps_prefix` 是 CMake 以错误代码页转写过的 UTF-8，而 cl 的 `/showIncludes`
输出是另一串字节，Ninja 永远匹配不到。

**验证过的修复**：在 UTF-8 代码页下重新 configure：

```bat
chcp 65001
cmake -S . -B build\probe_utf8 -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build\probe_utf8 src\common\CMakeFiles\aiaomr_common.dir\json.cpp.obj
ninja -C build\probe_utf8 -t deps src\common\CMakeFiles\aiaomr_common.dir\json.cpp.obj
```

结果 `#deps 2`，列出了 `include/aiaomr/common/api.hpp` 和 `nlohmann/json.hpp`；
`rules.ninja` 的前缀字节与 cl 输出一致（`e6 b3 a8 e6 84 8f ...`）。
修好后，改 measure 公共头至少触发 measure 库 58 TU / ~22 s 的重建（再加 writers/cli 的依赖 TU，而不是 0.33 s），
改 common 公共头应触发全量 ~87 s——这才是真实成本，但不会再产生 stale 二进制。

## 4. 优化优先级

### 4.1 运行（按 wall 收益）

| 优先级 | 动作 | 依据 | 预期（估算） |
|---|---|---|---|
| P0 | 休止模板扫描：预计算 `any_template_near` 布尔掩模、按墨迹列投影选 x、粗筛不过直接跳过 y 偏移、复用 binary/masks | 22.5–42 worker·s/4 页，占 wall 47.6% | rests 耗时 −70~90%，night 总 wall 10.4→6–7 s |
| P0 | 去掉嵌套 OpenCV 线程：worker 内 `cv::setNumThreads(1)`，或用单线程 OpenCV 构建 | 8 worker 仅 3.2×，rests 逐格耗时膨胀 +67% | 同等工作量下 wall −20~30% |
| P1 | staff 模板粗搜降采样 + 全分辨率复核（先 1/2 分辨率筛候选） | template 族占 staff 72%（5.2/7.3 s t1） | staff −40~60% |
| P1 | 页级并行 decode/recognition/purify；skeleton 按 page/system 并行 | 串行地板 3.1 s，占 30% | wall −1.5~2 s |
| P2 | 复用 staff 的灰度/二值图给 rest（现在每格重复 `to_gray` + hysteresis） | `rest_template.cpp:144` 与 staff 预处理重复 | measure CPU −5~10% |
| P2 | decode 三份 RGB 拷贝、skeleton 标量灰度（`perf_time_memory_20261128.md` §5.1/§5.5） | 内存与 ~10% CPU | 内存峰值 −300 MB，时间小 |

### 4.2 测试（87.5 s → 目标 20–30 s）

| 优先级 | 动作 | 预期 |
|---|---|---|
| P0 | fixture 级共享缓存：每单元只 `load_crops` 一次、每格只 `read_staff_symbols` 一次，三个 staff 用例复用 | 46.4 s → 10–15 s |
| P0 | P TAB 用例按格并行（复用 `parallel_cells.hpp` 的做法）或拆成多个 ctest 并行跑 | 37.3 s → 7–10 s |
| P1 | 给 fixture 用例打 `[fixture][slow]`，日常 ctest 只跑 fast 层；全量 fixture 作为门禁单独跑 | 提交前 suite 从 87.5 s 降到 ~0.5 s |
| P1 | 去掉重复 PNG 解码（831 张图缓存为 Mat，或测试直接读 skeleton.json 一次） | −3~6 s |

### 4.3 编译（已落地：81 s → 33–53 s）

| 优先级 | 动作 | 结果 / 预期 |
|---|---|---|
| 已落地 | 修 deps：`tools/configure_dev.ps1` 在 UTF-8 代码页下 configure；旧 build 目录用 `-Clean` 重配 | `#deps 6`，增量变真；不再 stale |
| 已落地 | 按层 PCH：`AIAOMR_ENABLE_PCH`（默认 ON）预编译 common/json，图像层加 OpenCV core/imgproc | 全量 80.8→33–53 s；单 TU 3.9→2.1 s |
| 可选 | 把 `nlohmann/json.hpp` 移出 `common/api.hpp`（`json_fwd` + `common/json.hpp`） | PCH 已覆盖，暂不为它改 public API |
| 可选 | ccache/sccache 只用于全量重建/切分支，日常单文件收益有限 | 切分支/CI 有效 |
| 不做 | unity build；会掩盖 include 问题且增量更慢（build.md §8） | — |

### 4.4 已落地改动（2026-12-05）

- 新增 `cmake/Pch.cmake`、`cmake/aiaomr_pch.hpp`、`cmake/aiaomr_pch_base.hpp`；
  `CMakeLists.txt` 加 `AIAOMR_ENABLE_PCH`（默认 ON），各层与 CLI 的 CMakeLists 调用
  `aiaomr_enable_pch(...)`。**没有改任何 `.cpp`/public 头/层依赖。**
- 新增 `tools/configure_dev.ps1`：`chcp 65001` + `cmake --preset dev-ninja`；
  `-Clean` 会先删 preset 的 build 目录（旧目录的 `msvc_deps_prefix` 不会因普通 reconfigure 更新）。
- `docs/build.md` 更新日常命令、PCH 说明、实测速度、deps 排错。

验证：

- 同一份源码 A/B：全量 CLI 80.8 s（无 PCH）→ 53.1 s（PCH）；切换到默认 build 目录后另一次
  空载全量 **33.0 s**。单改 measure `.cpp` 3.9 s → 2.1–2.3 s；measure 库单 TU 平均 7.5→2.3 s。
- PCH 构建的 `aiaomr_measure_tests`：9 个 fixture 用例 76.8 s 全绿；fast 层 53 个用例 0.3 s 全绿。
- PCH 版 CLI 与无 PCH 版同一页计数一致：`notes=352 rests=114 columns=352 cells=81`。
- 旧 build 目录修复后 `ninja -t deps` 返回 `#deps 6`（含 `measure/api.hpp`、`purify/api.hpp` 等）。
- 代价：7 个 PCH 共约 1.5 GB（193–229 MB/个），改 `common/api.hpp` 时 PCH 先重建 2–4 s。

## 5. 复现命令

```powershell
# 运行（3 用例，2 次重复）
.\.venv\Scripts\python.exe tools\perf\run_perf.py --repeat 2 `
  --cases P/night_dancer P/old_man_and_sea V/hanabi --out build\tmp\perf_audit.json

# 线程缩放
$env:AIAOMR_THREADS = 1
build\ninja\src\cli\aiaomr.exe run --input assessment\P\bass\night_dancer\images `
  --out build\tmp\run_t1 --class P --until measure --provider stub --json

# 测试耗时
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
build\ninja\src\measure\aiaomr_measure_tests.exe --durations yes

# 全量编译（vcvars64 环境；故意先删 src，确保不依赖 stale obj）
Remove-Item build\ninja\src -Recurse -Force
Remove-Item build\ninja\.ninja_log,build\ninja\.ninja_deps -Force
ninja -C build\ninja aiaomr -j 20

# 依赖检查
ninja -C build\ninja -t deps src\common\CMakeFiles\aiaomr_common.dir\json.cpp.obj
```

## 6. 未验证与限制

- 未测真实 AI（`--provider deepseek`）；recognition 在 stub 下 0.1–300 ms，真实网络延迟不在本表。
- 未测 `--dump/--review` 的写盘开销；11-28 报告显示它会把 wall 放大 2–5 倍，本次全部关闭。
- 未做 bisect：无法把“休止模板 47.6%”归因到具体 commit，只能确认它由
  `rest_template.cpp` 的模板路径产生。
- 未做 CPU 采样/火焰图（未用 perf/WPA 采集）；结论来自阶段计时、`cells_ms`、
  代码级复杂度与微基准。
- 测试耗时是**单进程串行**；`ctest -j` 目前只有 8 个测试二进制，收益主要来自上面说的
  用例内并行。
- 测量期间有后台 Godot fuzz 和另一个会话的编辑；绝对值可能高 5–10%，
  但同轮内重复、t1/t4/t8 对比和 CPU 归因不受影响。





