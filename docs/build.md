# 构建与测试操作规范

本文只讲**怎么在本仓库构建、测试、排错**；架构与层契约见 `docs/architecture/outline.md`。

## 1. 环境

- Windows + Visual Studio 2022（MSVC C++20；Community 或 Build Tools 均可）
- CMake ≥ 3.25
- OpenCV / curl 在 `third_party/`，不提交
- 推荐 **Developer PowerShell for VS 2022**；普通 PowerShell 需先 `vcvars64.bat`

不要使用 PATH 里的 pip `ninja.exe`。本机验证过它在沙箱里会卡住；应使用 VS 自带的：

```text
C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe
C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe
```

`CMakePresets.json` 已把 VS 的 Ninja 目录临时加到 PATH 前面；其他 VS 版本/安装路径由
`VSINSTALLDIR` 自动处理（Build Tools 的 `vcvars64.bat` 也会设置它）。

**当前工作机（2026-12-21 重装后）**：工具链是 **Visual Studio Build Tools 2022**，装在
`C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`（MSVC 14.44.35207；
不是 `Program Files\...\Community`）。普通 PowerShell / `cmd` 里先 call 它的
`VC\Auxiliary\Build\vcvars64.bat`，再运行 cmake/ctest；例如：

```powershell
cmd /c 'call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul && powershell -NoProfile -ExecutionPolicy Bypass -File tools\configure_dev.ps1'
```

CMake/ctest/Ninja 在 Build Tools 的 `Common7\IDE\CommonExtensions\Microsoft\CMake\{CMake,Ninja}\`
与 `...\Microsoft\CMake\Ninja\` 下（vcvars 会加入 PATH）。Python 解释器是
`%LOCALAPPDATA%\Programs\Python\Python310\python.exe`（3.10.11，`.venv` 指向它）；重装 Python
后旧 `.venv` 可直接复用。`clang-format` / `clang-tidy` 在 VS 的
`VC\Tools\Llvm\x64\bin\` 下，`tools/check_format.py` 与 `tools/check_tidy.py` 同时搜索
`Program Files` 与 `Program Files (x86)` 的 VS 2022 安装目录，也可用 `CLANG_FORMAT` /
`CLANG_TIDY` 覆盖。**VS 换了 edition/盘符时以 `vswhere.exe` 或 `VSINSTALLDIR` 为准，
不要把本机路径写死进脚本。**

### 1.1 Python 开发环境（仅评估/优化）

产品 `aiaomr.exe` 是纯 C++，不依赖 Python、`.venv` 或 PyGuitarPro。只有 assessment、
truth 读取与性能基准需要 Python；truth 是 Guitar Pro `.gp`，由
`python/aiaomr_assess/truth/gp7_truth.py` 纯 Python（zipfile + GPIF XML）读取，不需要
PyGuitarPro。`.gp` 读回/旧 truth 转换用 alphaTab 1.9.0（`tools/assessment/gp7_oracle/`，
Node 开发期 oracle），不进入产品运行链。

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install psutil tomli
```

（跑 `python/aiaomr_assess/tests` 另需 `pytest`。）

所有评估/基准命令显式使用 `.\.venv\Scripts\python.exe`，并需要把 `python/` 加入模块路径：

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment\P --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

不要用 PATH 里的系统 `python` 跑 assessment/benchmark：子进程会用同一个解释器，
会缺 `psutil`/`tomli` 等依赖（错误信息提示 `.venv` 未安装，但实际通常是解释器选错）。
`.venv/` 在 `.gitignore` 中，不提交。

**离线模型训练/研究（设计稿，未实现）**：研究与训练已迁至同级仓库 `AIAOMR-research`；
本仓 `docs/spec/training_spec.md` 仅保留迁移指针，产品 ↔ 研究最小契约见该仓
`docs/contracts/product-research.md`。训练是 dev-only，不进入产品运行链；训练代码/清单/数据/产物
都在研究仓（代码 `tools/training/`，原始产物 `build/tmp/training/`），研究仓另有内部语料/truth 私有目录。
产品仓保留 C++ 运行链、显式 glyph/evidence 导出契约（待实现）、最终模型推理/嵌入权重；运行时纯 C++、
无 Python/sklearn 依赖。任务范围（如印刷数字排除拍号、X 为正类）由研究仓任务 README 定义。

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

**日常不要运行** `cmake --build build --config Release`（不带 `--target`），它会把 8 个测试 exe 全部链接一遍。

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
- CLI 默认从**当前工作目录**的 `configs/` 读取 4 份 TOML（assessment/检查脚本均以仓库根为
  cwd）；请在仓库根运行。默认配置缺文件/坏 TOML、未知键/坏类型返回 `E_CONFIG_ERROR`；
  `--config` 可重复并递归深合并（详见 README「配置」）。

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

## 9. 提交前最小检查与 health 门禁

### 9.1 ctest health（fail-closed）

`dev-ninja` configure 后，7 个离线检查器注册为 ctest 测试（`LABELS health`，工作目录为仓库根）。
它们不依赖 C++ 构建产物，只依赖 Python 3.10+、git 与 clang-format：

| 测试名 | 检查器 | 检查内容 |
|---|---|---|
| `health_layers` | `tools/check_layers.py` | 层间 include 方向、MeasureCrop 白名单、公共头预算、行数/目录结构 |
| `health_format` | `tools/check_format.py` | `git diff HEAD` 改动行 + 未跟踪的新 `.cpp`/`.hpp` 整文件的 clang-format |
| `health_config_defaults` | `tools/check_config_defaults.py --quiet` | configs / api.hpp / spec 三方默认值 |
| `health_spec_counts` | `tools/check_spec_counts.py` | spec 里的阈值/键数与代码、配置一致 |
| `health_units` | `tools/assessment/check_units.py --strict` | assessment 单元静态完整性（不跑 CLI、不联网） |
| `health_calibration_registry` | `tools/check_calibration_registry.py` | C4 calibration registry 的阈值/constexpr/样本引用覆盖、口径与 md 同步（不构建、不联网） |
| `health_px_thresholds` | `tools/check_px_thresholds.py --strict` | PX-1 绝对 px/luma/chroma 阈值：生产源码候选必须逐条登记 `tools/px_threshold_manifest.json`；legacy 只减不增、无证据不得标 calibrated、C4 rule 交叉校验（不构建、不联网） |

```powershell
cmake --preset dev-ninja
ctest --test-dir build/ninja -L health --output-on-failure
```

- **任一违规非 0**：脚本以非 0 退出（1=违规，2=工具/环境错误），ctest 记为 Failed；没有 `WILL_FAIL`
  或跳过分支。缺 clang-format、缺 git 仓库等环境问题同样失败，不静默通过。
- `health_format` 按 `git diff HEAD` + `git ls-files --others` 查“当前工作区相对 HEAD 的改动”，
  未提交 WIP 未格式化时会红（预期，提交前先格式化改动行）；无改动/无未跟踪 C++ 文件时通过。
  `build*/`、`.venv/`、`third_party/`、`archive/`、`out/` 不纳入。
- `health_units --strict` 只读 `assessment/*/*/*/manifest.json` 等静态文件；`truth=null` 记 `dev-only`
  不算失败，`incomplete`/`invalid` 才失败。
- `health_calibration_registry` 只读源码/registry/md，不构建、不联网；默认不传 `--strict-evidence`：
  当前未标定规则只记 WARN 且 exit 0；覆盖缺失、口径/源码/md 漂移等校验失败仍 exit 1，工具/文件
  解析错误 exit 2。接入 `--strict-evidence` 会因当前未标定规则缺 measured 分布直接失败，故不接。
- `health_px_thresholds --strict` 只读源码与 `tools/px_threshold_manifest.json`（PX-1 的 C4 扩展清单，
  inventory 非 calibration）：未登记的新 px/luma/chroma 常量、内联光度门、固定平滑核、候选/采样窗口
  直接 fail；源码值改动、过期清单条目、legacy 数 > `LEGACY_BUDGET`、缺 owner/derivation/expiry/C4
  交叉引用也 fail。当前 legacy 均为 uncalibrated（58 条），不冒充 calibrated；`--strict` 可单独运行。
- Python 解释器：CMake 优先 `find_package(Python3 3.10)`，其次仓库 `.venv`；也可显式传
  `-DAIAOMR_HEALTH_PYTHON=<python.exe>`。都找不到时 configure 直接失败（避免门禁被静默跳过）。
- health 只放离线检查器；评估/基准、真实 fixture、`check_tidy` 不进 health。全量 C++ 测试仍用
  `ctest --test-dir build/ninja`（不带 `-L health`），已构建的 C++ 测试不带 `health` label。

> 当前状态（2026-12-30，v0.5.2 后；C++/pytest 为 v0.5.2 快照）：health **7/7** 通过（layers / format / config_defaults /
> spec_counts / units / calibration_registry / px_thresholds）。C++ 8 套件 **491 cases / 115,381 assertions**
> （common 13/163、purify 65/1,389、recognition 29/360、skeleton 82/91,996、measure 130/15,255、assemble 73/1,251、
> writers 32/458、cli 67/4,509）；pytest **152 passed / 1 skipped**；`check_units --strict` ready=19 / dev-only=16；
> `make_expected --check` skeleton=16 / measure=16 / failed=0。C4 registry **493 条**（skeleton 136 + measure 138 +
> constexpr 219；status calibrated 2 / comment_evidence 38 / uncalibrated 453；准入 measured 2 / derived 114 /
> legacy 377、new_or_changed 4（与基线的差异项，不另加总）；decision 430 / pipeline_support 63；px 规则 0，
> px 豁免 17）。px manifest **69 entries / legacy 55/55**，evidence `px_manifest_legacy=55/58`；
> `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_spec_counts`、
> `check_format`、`git diff --check` 通过。评估语料为 `assessment/<class>/<instrument>/<unit>/`：
> P 27（17 ready / 10 dev-only；`P/bass` 19 + `P/piano` 3 + `P/guitar/plan_b` + `P/clarinet` 4）、
> V 8 本地（2 ready / 6 dev-only；`V/bass` 7 + `V/piano/cut_your_rings`）、S 暂无；详细计数见
> [assessment.md §2](architecture/assessment.md) 与 `AGENTS.md` §1。
> 历史快照（2026-12-25，v0.5.1 发布，仅作历史）：`ctest` **15/15**、C++ 397 cases / 17,332 assertions、
> pytest 115 passed、ready=19/dev-only=11、`make_expected` skeleton=16/measure=16/failed=0、C4 registry 490 条
> （measured 2 / derived 109 / legacy 379 / new_or_changed 0；px 规则 0，px legacy 58）、P 24 / V 6。
> 若后续改动阈值/源码行号，先 `python tools/calibration_registry.py --build` 重建 registry 与 md，
> 否则 `health_calibration_registry` 会报漂移。
### 9.2 提交前最小检查

```powershell
cmake --build --preset dev-cli -j 20
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja -R aiaomr_measure_tests --output-on-failure
ctest --test-dir build/ninja -L health --output-on-failure
python tools/check_tidy.py       # 可选、report-only、不在 health：对改动 .cpp 跑 clang-tidy，
                                 # 需 build/ninja/compile_commands.json；末行明确 clean 或 NOT CLEAN
                                 # 并单列 analysis_failed=<N>（TU 分析失败数）；--strict 才 exit 1
```

`check_tidy` 在 clang-tidy 环境/库未修复前**不是全过门**：默认模式末行即使写 `NOT CLEAN` 也 exit 0，
这只表示“不阻塞日常”，不表示所有 TU 都通过；`clean` 才代表无 warning/error/skipped/分析失败。

只改文档时不必跑全量；但仍应确认没有把 `build/`、`build-*/`、`assessment/review/` 加入提交。
