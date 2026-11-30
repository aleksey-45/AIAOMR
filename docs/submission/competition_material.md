# 原创/重要贡献赛道 参赛提交材料

> 本文件为提交材料草稿，方括号【】内容需参赛者补齐；正式提交前请与报名信息核对。

## 1. 基本信息

| 项目 | 内容 |
|---|---|
| 项目名称 | AIAOMR — 贝斯谱图片到 Guitar Pro 5 的机械读谱流水线 |
| 参赛赛道 | 原创/重要贡献赛道（原创开源软件） |
| 参赛者/团队 | 【待填：姓名/学号/团队】 |
| 联系方式 | 【待填：邮箱/电话】 |
| 原 GitHub 仓库 | <https://github.com/aleksey-45/AIAOMR> |
| 学校托管仓库 | <https://git.hust.edu.cn/U202612431/aiaomr>（可见性：内部） |
| 开源许可证 | Apache License 2.0（见仓库根目录 `LICENSE`） |
| 代码规模 | C++20，五层流水线 + CLI + Python 评估工具 + assessment 语料 |

## 2. 项目简介

AIAOMR 解决的是“贝斯谱图片 → 可编辑 Guitar Pro 5 文件”的自动化问题。输入一张或
多张贝斯谱图片（P 扫描页 / V 视频帧），输出可直接用 Guitar Pro 打开、继续编辑的
`.gp5` 文件。

系统采用五层单向流水线：

```
recognition → purify → skeleton → measure → writers
```

- **recognition**：输入分类与行结构提示；默认离线 stub，可接大模型但非运行必需。
- **purify**：方向校正、归一化、内容框、去斜、缩放、多帧拼接。
- **skeleton**：系统/小节切分、谱号/调号/拍号、印刷小节号、多小节休止、裁片。
- **measure**：TAB 读谱（弦号/品位/连音/闷音/滑音）+ staff 符号读取
  （休止/符头/符干/横梁/符尾/附点/临时记号/连音弧）。
- **writers**：装配布局、从 staff 推导真实时值、按 x 对齐 TAB 音高、native GP5 编码。

最终产物是 `.gp5`；PyGuitarPro 只作为离线测试 oracle，不进入产品运行链。

## 3. 核心功能与技术亮点

- **端到端 GP5 产出**：`aiaomr run --until write` 直接写出 `.gp5`，native C++ 编码器
  支持单轨 4–7 弦、时值/附点、休止、tie/ghost/dead、滑音、拍号/调号、反复/结尾段。
- **真实节奏层**：时值/休止来自 staff 符号（符头填充、符干 + 梁层/符尾钩、附点、
  tie、`RestData`），不是拍号网格近似；TAB 列按页面 x 对齐最近的 staff 节奏事件。
- **机械优先、不猜**：判不准的符头/时值不产 beat；TAB 对不上、双附点、V 拍号缺失等
  全部进入结构化 `lossy_reasons`，`--strict` 时拒绝写出，不生成“看起来完整”的坏文件。
- **确定性**：同一输入重复运行，稳定 JSON/字节输出一致；测试默认离线。
- **正式评估模式**：`--formal` 下以最终 `.gp5` 是否产出作为交付判据，内部准确率
  gate 降级为 warning，保留 `gate_status` 供追溯。
- **可审核**：每阶段 `--dump` / `--review`；review 目录同时包含阶段图和最终 GP5。

## 4. 验证结果

在仓库内执行：

```powershell
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20
ctest --test-dir build/ninja --output-on-failure

$env:PYTHONPATH = "python"
.venv\Scripts\python.exe -m aiaomr_assess --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

结果（2026-11-30）：

- `ctest`：7/7 测试通过。
- 正式全量 assessment：9 个单元 `pass=9 / fail=0 / pending=0`。
- review 目录内产出 7 份最终 `.gp5`（其余 2 个为无 truth 的 purify smoke 单元）。
- P/kletka `--until write --strict`：`lossy=false`，GP5 正常写出。
- P/night_dancer：102 measures / 0 kEmpty；P/old_man_and_sea：仅 1 个 kEmpty。
- V/hanabi：107 measures 全部有 beat，仍有缺拍号/kEmpty 等 lossy（V 视频检测缺口，
  以 warning/lossy 暴露，不静默补）。

提交材料中的验证证据路径示例：

- 报告：`assessment/review/<timestamp>/report.md`
- 最终 GP5：`assessment/review/<timestamp>/<P|V>/<unit>/<unit>.gp5`
- 单测/评估命令见上。

## 5. 构建与运行（复现）

环境：Windows + Visual Studio 2022（MSVC C++20）、CMake ≥ 3.25。
`python tools/fetch_deps.py` 准备 `third_party/`（OpenCV/curl，不提交）。

```powershell
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20

build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\kletka\images\page_001.png `
  --out out\kletka --song kletka --class P --until write `
  --title Kletka --artist "..." --tempo 120 --tuning 28 33 38 43
```

更多构建说明见 `docs/build.md`；架构契约见 `docs/architecture/outline.md`。

## 6. 原创性与贡献说明

- 【待填：说明本项目为原创/重要贡献的具体部分，例如：五层流水线设计、TAB+staff
  混合读谱、staff 符号时值推导、native GP5 编码器、assessment 体系等。】
- 旧 Python 版（v0）已整体归档在 `archive/aiaomr-python-v0/`，仅作参照/oracle，
  不参与构建与运行；C++ 版为当前主线实现。
- 第三方依赖与许可证：OpenCV、curl、Catch2 等按各自许可证使用，未修改其源码。

## 7. 已知限制

- V（视频帧）的 staff 符号/拍号检测仍有缺口：少数小节出现 `kEmpty`、时值合计不符、
  `time_signature_defaulted`；这些都会以 lossy/warning 暴露，不静默补。
- 连音弧在 V 视频中偶有漏检；双附点时值暂不支持；这些暂不阻塞 GP5 产出。
- `--strict` 仅保证 lossy=0 的单元；正式提交以“能产出 GP5”为准（`--formal`）。

## 8. 附件清单

- 源代码：学校托管仓库（内部可见）
- 原 GitHub 仓库链接
- 示例 GP5：`assessment/review/<timestamp>/.../*.gp5`
- 评估报告：`assessment/review/<timestamp>/report.md`
