# AIAOMR — 贝斯谱图片到 Guitar Pro 5 的机械读谱流水线

AIAOMR 把贝斯谱**图片**识别成可编辑的 Guitar Pro 5（`.gp5`）文件。C++20 重写，
五层流水线全部接通，最终产物是 GP5；识别不依赖外部 AI 服务（测试/离线用 stub 或
`--class` 提示）。

> 旧 Python 版（v0）整体归档在 [archive/aiaomr-python-v0/](archive/aiaomr-python-v0/)，
> 只作参照/oracle，不参与构建。

## 当前状态（2026-11-30）

- **端到端可用**：`aiaomr run --until write` 直接产出 `.gp5`，native C++ 编码器写出，
  不依赖 PyGuitarPro 运行链（PyGuitarPro 仅作 dev 测试 oracle）。
- **真实节奏**：时值/休止来自 staff 符号（符头填充、符干+梁层/符尾钩、附点、tie、
  `RestData`），音高/是否有音来自 TAB；TAB 列按页面 x 对齐 staff 节奏事件。
- **正式 assessment 全绿**：`--until measure --formal` 下 9 个单元
  `pass=9 / fail=0 / pending=0`，review 目录内包含最终 GP5。
- **测试**：`ctest` 7/7 通过；`check_format` / `check_layers` / 配置默认值 / spec 一致性检查均通过。
- 已知限制：V 视频的 staff 符号/拍号检测仍有缺口（少数 kEmpty、时值合计不符会以
  lossy/warning 标出）；`--strict` 只保证 lossy=0 的单元。

## 架构

```
recognition → purify → skeleton → measure → writers
```

- `recognition`：输入分类/行结构提示（stub 或 DeepSeek；默认离线 stub）。
- `purify`：方向/归一/内容框/去斜/缩放/多帧拼接。
- `skeleton`：系统与小节切分、谱号/调号/拍号、印刷小节号、多小节休止、裁片。
- `measure`：TAB 读谱（弦号/品位/连音/闷音/滑音）+ staff 子阶段
  （休止/符头/符干/横梁/符尾/附点/临时记号/连音弧）。
- `writers`：`assemble_layout` 装配 + 真实节奏推导 + native GP5 编码；
  lossy/strict 契约与 review dump。

详细契约以 [docs/architecture/outline.md](docs/architecture/outline.md) 为准。

## 构建与测试

环境：Windows + Visual Studio 2022（MSVC C++20）、CMake ≥ 3.25；
OpenCV/curl 由 `python tools/fetch_deps.py` 准备到 `third_party/`（不提交）。

```powershell
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20        # CLI
cmake --build --preset dev-measure-tests -j 20

$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja --output-on-failure
```

完整构建/排错规范见 [docs/build.md](docs/build.md)。

## 使用

```powershell
build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\kletka\images\page_001.png `
  --out out\kletka --song kletka --class P --until write `
  --title Kletka --artist "..." --tempo 120 `
  --tuning 28 33 38 43
```

产物：`<out>/<song>.gp5`；`--dump` 可导出中间 JSON；`--review --review-root <dir>`
会把阶段图、最终 GP5 一起放进 review 目录。`--strict` 时有损即拒绝写出（非 0 退出）。

## 评估

```powershell
$env:PYTHONPATH = "python"
.venv\Scripts\python.exe -m aiaomr_assess --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

正式模式规则：只要单元产出最终 `.gp5` 且 CLI exit=0，就判 `pass`；内部
staff/measure gate 的失败或 pending 降级为 warnings，并保留 `gate_status` 供追溯。
报告与最终 GP5 在 `assessment/review/<timestamp>/`。

## 目录

```
recognition/ purify/ skeleton/ measure/ writers/   # 五层（include/<layer>/api.hpp）
src/cli/                                           # 只编排
assessment/                                        # P/V 单元、truth、expected、review
docs/architecture/outline.md                       # 架构唯一权威
tests/support/                                     # 跨层测试辅助（header-only）
```

## 许可证

本项目使用 [Apache License 2.0](LICENSE)。

## 链接

- 原 GitHub：<https://github.com/aleksey-45/AIAOMR>
- 学校托管（git.hust.edu.cn）：<https://git.hust.edu.cn/U202612431/aiaomr>
