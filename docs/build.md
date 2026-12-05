# 构建与测试操作规范

本文只讲**怎么在本仓库构建、测试、排错**；架构与层契约见 `docs/architecture/outline.md`。

## 1. 环境

- Windows + Visual Studio 2022（MSVC C++20）
- CMake ≥ 3.25
- OpenCV / curl 在 `third_party/`，不提交
- 推荐 **Developer PowerShell for VS 2022**；普通 PowerShell 需先 `vcvars64.bat`

不要使用 PATH 里的 pip `ninja.exe`。本机验证过它在沙箱里会卡住；应使用 VS 自带的：

```text
C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe
```

`CMakePresets.json` 已把 VS 的 Ninja 目录临时加到 PATH 前面；其他 VS 版本/安装路径由 `VSINSTALLDIR` 自动处理。

### 1.1 Python 开发环境（仅评估/优化）

产品 `aiaomr.exe` 是纯 C++，不依赖 Python、`.venv` 或 PyGuitarPro。只有 assessment、
truth 读取与性能基准需要 Python；其中 PyGuitarPro 是**开发期 oracle**（读取 truth `.gp5`），
不进入产品运行链。

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install pyguitarpro psutil tomli
```

所有评估/基准命令显式使用 `.\.venv\Scripts\python.exe`，并需要把 `python/` 加入模块路径：

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment\P --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

不要用 PATH 里的系统 `python` 跑 assessment/benchmark：子进程会用同一个解释器，
在 truth 读取阶段报 `No module named 'guitarpro'`（错误信息提示 `.venv` 未安装，但实际
通常是解释器选错）。`.venv/` 在 `.gitignore` 中，不提交。

## 2. 日常构建（推荐）

```powershell
# 第一次或 CMakeLists 变更后：先切 UTF-8 代码页再 configure，修 /showIncludes 依赖
.\tools\configure_dev.ps1

# 只构建 CLI；不要默认构建全部测试
cmake --build --preset dev-cli -j 20

# 只构建 measure 测试
cmake --build --preset dev-measure-tests -j 20

# 运行 measure 测试需要真实 fixture 目录；只跑已构建的 target
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja -R aiaomr_measure_tests --output-on-failure
```

`dev-ninja` 是单配置 Release 构建，输出在 `build/ninja/`，已被 `.gitignore` 忽略。

`configure_dev.ps1` 只做两件事：`chcp 65001` + `cmake --preset dev-ninja`。中文 VS 下
cl 的 `/showIncludes` 与 CMake 生成的 `msvc_deps_prefix` 代码页不一致时，Ninja 会把头文件
依赖记成 `#deps 0`，改头不重编；UTF-8 代码页下 configure 才能记对依赖。
必须在 Developer PowerShell 里跑（需要 `cmake`/`cl` 在 PATH）。
**修复前配置过的旧 `build/` 目录要重配一次**：普通 reconfigure 不会重写旧前缀，用
`.\tools\configure_dev.ps1 -Clean` 删掉 preset 的 build 目录后重配（之后全量重建一次）。

**日常不要运行** `cmake --build build --config Release`（不带 `--target`），它会把 6 个测试 exe 全部链接一遍。

### 2.1 PCH（默认开启）

`AIAOMR_ENABLE_PCH`（默认 `ON`）给各层库和 CLI 预编译固定大头：所有 target 都带的
`common/api.hpp`（含 nlohmann/json），图像层再加 OpenCV `core/imgproc`。
它只改构建配置，不改源码、public 头或层依赖。

```powershell
# 关掉做 A/B（同一份源码，只差 PCH）
chcp 65001
cmake -S . -B build/nopch -G Ninja -DCMAKE_BUILD_TYPE=Release -DAIAOMR_ENABLE_PCH=OFF
ninja -C build/nopch aiaomr -j 20
```

代价：每个 target 一份 PCH（约 190–230 MB，7 个 target 合计约 1.5 GB）；改
`common/api.hpp` 时 PCH 先重建 2–4 s。本机实测全量 CLI 从 81 s 降到 33–53 s（取决于后台负载），
改一个 measure `.cpp` 从 3.9 s 降到 2.1 s（§6）。

## 3. VS generator（需要调试器时）

```powershell
cmake --preset vs2022
cmake --build build --config Release --target aiaomr
```

VS generator 下 CMake 会加 `/MP`，让同一工程内的多个 `.cpp` 并行编译；Ninja 已经用 `-j` 并行，不再叠加 `/MP`，避免嵌套并发。

## 4. 只构建受影响目标

| 目的 | 目标 |
|---|---|
| 跑 CLI / 评估 | `aiaomr` |
| measure 单元/真实 fixture | `aiaomr_measure_tests` |
| skeleton | `aiaomr_skeleton_tests` |
| 全量 ctest 前 | 只构建对应层测试；不要每次全量 |

改一层代码，只构建该层库 + CLI 或该层测试；跨层改动再构建下游。

## 5. 测试约定

- 测试默认离线；不跑真实 API。
- 图像测试只用 `assessment/` 派生图或 CLI 已有产物；**禁止合成页/代码生成图片**。
- staff 真实 fixture 的默认目录：`build/tmp/staff_fixtures`；需显式设 `AIAOMR_STAFF_FIXTURE_DIR`。
- Windows 系统临时目录可能不可写；跑 `staff_dump_test` 前可设：

```powershell
$env:TMP = "$PWD\build\tmp\temp"
$env:TEMP = $env:TMP
New-Item -ItemType Directory -Force $env:TMP | Out-Null
```

- 全量 assessment 只在评估门时跑；日常只跑相关 target / 单个测试。
- 生成物只写 `build/tmp/` 或 `assessment/review/`；不提交构建产物。

## 5.1 性能基准（可选）

优化前后对比使用 `tools/assessment/benchmark.py`；需要 `.venv` 与 psutil，且外层必须用
venv 解释器（benchmark 用 `sys.executable` 启动 assessment 子进程）：

```powershell
.\.venv\Scripts\python.exe tools\assessment\benchmark.py `
  --label baseline --out-dir build\tmp\perf_baseline --runs 2 --full

.\.venv\Scripts\python.exe tools\assessment\benchmark.py `
  --label optimized --out-dir build\tmp\perf_optimized --runs 2 `
  --compare build\tmp\perf_baseline\benchmark.json
```

生成物只写 `--out-dir`；结果 JSON/Markdown 可对比 wall / CPU / RSS 与逐 stage p50/p95。

## 6. 实测速度（本机 20 核）

同一份源码、同一台机器；`-j 20`；PCH 列是 `AIAOMR_ENABLE_PCH=ON`（默认）。

| 场景 | 无 PCH | PCH |
|---|---:|---:|
| 无改动 | 0.3 s | 0.3 s |
| 改一个 measure `.cpp` 后构建 CLI | 3.9 s | 2.1 s |
| 全量 CLI（210 个 TU） | 80.8 s | **33–53 s** |
| measure 库单 TU 平均（全量并行时） | 7.5 s | 2.3 s |

7 个 PCH 每个构建 2.6–4.4 s、190–229 MB；这笔一次性成本已包含在上表全量里。

结论：**Ninja + 只构建目标 + PCH** 是当前最快的日常组合；改一个文件剩下约 1.4 s 是
测 measure 库链接 + CLI 链接，编译本身已不是主要成本。

## 7. 排错

| 现象 | 处理 |
|---|---|
| `ninja` 卡住/无输出 | 确认用的是 VS 自带 ninja，不是 pip 版；重新 `.\tools\configure_dev.ps1` |
| 改了头文件但依赖它的 `.cpp` 没重编（规则里的 `msvc_deps_prefix` 与 cl 输出代码页不一致，Ninja 记成 `#deps 0`） | 用 `.\tools\configure_dev.ps1` 重新 configure（UTF-8 代码页）；修复前配置的旧 `build/` 目录先删掉重配。不要只删 obj |
| 新增 `.cpp` 没被编译 | `CONFIGURE_DEPENDS` 的 glob 需要重新 configure：`.\tools\configure_dev.ps1` |
| 链接不到 runtime DLL | 用目标自带的 `aiaomr_copy_runtime_dlls`；或把 `third_party/opencv/build/x64/vc16/bin` 加 PATH |
| `staff_dump` 写文件失败 | 系统 TMP 不可写；按 §5 改 `TMP/TEMP` |
| 改了 CMakeLists 后行为怪 | 删对应 build 目录重配；不要手改 `CMakeCache.txt` |
| 想彻底重编 | 删 `build/ninja/` 或 `build/`，再 configure；不要提交 build 目录 |

## 8. 未采用的优化

- **ccache/sccache**：本机未安装；对“改一个文件”的增量帮助有限，只适合全量重建/切分支。
- **Unity build**：全量更快、增量更慢，且会掩盖 include 问题；不作为日常默认。
- **把 json 完整头移出公共头**：能用，但会动 public API 的 include 结构；当前 PCH 已覆盖
  这部分成本，暂不为此改层接口。

## 9. 提交前最小检查

```powershell
cmake --build --preset dev-cli -j 20
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja -R aiaomr_measure_tests --output-on-failure
python tools/check_layers.py
python tools/check_spec_counts.py
python tools/check_format.py     # 只查改动行；未格式化 WIP 会红，不阻塞日常
python tools/check_tidy.py       # 可选、非阻塞：对改动 .cpp 跑 clang-tidy，需先配置出 build/ninja/compile_commands.json；加 --strict 才在有问题时 exit 1
```

只改文档时不必跑全量；但仍应确认没有把 `build/`、`build-*/`、`assessment/review/` 加入提交。

