# AIAOMR

<p align="center"><img src="assets/brand/png/AIAOMR-lockup-horizontal-black.png" alt="AIAOMR" width="520"></p>

*Artificial Intelligence and Automation Optical Music Recognition（人工智能与自动化光学乐谱识别）*

AIAOMR 把乐谱图片转换成可编辑的 Guitar Pro 7/8 文件（`.gp`），也可以同时输出 MusicXML 4.0。项目使用 C++20 实现，目前以贝斯 TAB 为主，也支持其他有音高的 TAB 和五线谱；不支持鼓谱等无音高打击乐记谱，也不做音频扒谱。

识别过程分为图片分类、页面净化、小节切分、符号读取、乐谱装配和文件写出。当前版本主要依靠几何分析与模板匹配，不包含神经网络；无法确定的结果会标记为 `Abstain{reason}`，而不是补一个看似合理的答案。产品运行不需要 Python 或 GPU，显式指定图片类别或使用 stub 后端即可离线运行。

- **版本**：v0.5.2（2026-12-29）
- **平台**：Windows 10/11 + MSVC 2022 为主要开发环境；Linux GCC/Clang 可构建
- **许可**：[Apache License 2.0](LICENSE)

## 项目缘起

这个项目来自日常练谱的需求。把纸面或视频里的贝斯谱手工录进 Guitar Pro 很费时间，也容易出错；现有工具又未必兼顾 TAB、离线使用和结果检查。因此，AIAOMR 选择先把自己需要的读谱流程做好：优先支持 TAB，保留每个阶段的中间结果，判不准时明确说明。

名称里的 AI 是项目方向，不代表当前实现。现阶段只有 recognition 提供可选的在线分类后端；小型 CNN 和 LLM 辅助识别仍在[开发计划](#开发计划)中。

## 主要功能

- **图片输入**：支持扫描页（P）和视频截图（V）；滚动长图（S）已有实现路径，但尚无评估单元。
- **版面处理**：识别谱行与小节，读取谱号、调号、拍号、印刷小节号和多小节休止。
- **TAB 与五线谱**：读取弦号、品位、休止、符头、符干、横梁、附点、临时记号和 tie 等；节奏以五线谱符号为准，音高可来自 TAB。
- **乐谱输出**：写出 Guitar Pro 7/8 `.gp`；加 `--musicxml` 可额外生成 MusicXML 4.0。两种格式都支持多轨和写轨选择。
- **结果检查**：可导出各阶段图片与 JSON，也可生成人工审核图。无法完整表达的内容会记录 lossy 原因；`--strict` 下遇到有损写出会直接失败。

## 快速开始

以下命令默认在仓库根目录执行。CLI 会从当前工作目录读取 `configs/`，换目录运行时需要注意这一点。

### 环境要求

- Windows 10/11，推荐使用 *Developer PowerShell for VS 2022*
- Visual Studio 2022，包含“使用 C++ 的桌面开发”
- CMake 3.25 或更高版本
- Python 3.10+，仅构建辅助脚本和开发工具需要
- Node.js 18+，仅可选的 WebUI 演示需要

OpenCV、curl 等依赖由脚本下载到 `third_party/`，不提交到仓库。

### 构建

```powershell
python tools/fetch_deps.py
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20

build\ninja\src\cli\aiaomr.exe --version
```

构建产物位于 `build/ninja/`。请使用 Visual Studio 自带的 Ninja，不要使用 PATH 中的 pip `ninja.exe`；中文 Visual Studio 环境和其他构建问题见 [docs/build.md](docs/build.md)。

### 转换一份乐谱

```powershell
build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\bass\kletka\images `
  --out build\tmp\kletka --song kletka --class P --until write `
  --title Kletka --artist "Artist" --tempo 120 --tuning 28 33 38 43
```

这条命令生成 `build\tmp\kletka\kletka.gp`。加上 `--musicxml` 后，还会生成同目录下的 `kletka.musicxml`。

`--input` 接受单张图片、多个文件或目录。目录按文件名自然序读取；传入多个文件时保持给定顺序。`--class P` 表示输入是扫描页，也会跳过 recognition 的在线分类。

### 审核中间结果

在上述命令中加入 `--review`：

```powershell
build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\bass\kletka\images --out build\tmp\kletka --class P `
  --until write --review
```

审核材料写入 `assessment/review/single/<song>/`，包括停止阶段的标注图和 JSON。需要检查全部中间层时，可使用 `--dump`；产物默认位于 `<out>/dump/`。

### WebUI 演示

```powershell
node tools\webui\server.mjs
# 打开 http://127.0.0.1:8787
```

这是一个无第三方依赖的本机演示页，流程为上传图片、调用 CLI、下载 `.gp`。详见 [tools/webui/README.md](tools/webui/README.md)。

## CLI 用法

CLI 提供两个子命令：

| 命令 | 用途 |
|---|---|
| `aiaomr run` | 从图片运行识别流水线 |
| `aiaomr write` | 从 `ScoreDocument` JSON 写出 `.gp`，用于开发和测试 |

常用参数如下：

| 参数 | 说明 |
|---|---|
| `--input <file\|dir>...` | 输入图片或目录，可重复 |
| `--out <dir>` | 输出目录，必填 |
| `--song <name>` | 输出文件名，默认取输入文件名主干 |
| `--class auto\|P\|V\|S` | 指定输入类别；显式指定后跳过自动分类 |
| `--rows <row plan>` | 显式指定小节内的行结构；flat rows 简写（如 `staff,tab`）与完整语法见[行计划规范](docs/spec/row_plan_spec.md) |
| `--strings <4..12>` | 指定弦数 |
| `--until <stage>` | 停在 `recognition`、`purify`、`skeleton`、`staff`、`measure` 或 `write` |
| `--musicxml` | 写出 `.gp` 的同时生成 MusicXML 4.0 |
| `--write-tracks target\|all\|<id,...>` | 选择目标轨、全部轨或指定轨 |
| `--provider deepseek\|stub` | recognition 后端，默认为 `deepseek` |
| `--stub-path <file\|dir>` | stub 后端的回放文件或目录 |
| `--dump [DIR]` | 导出中间结果；`--dump-level` 控制详细程度 |
| `--review` | 生成人工审核材料 |
| `--strict` | 有损写出时失败，不生成目标文件 |
| `--json` | 向 stdout 输出结构化事件，日志仍写入 stderr |
| `--config <toml>` | 追加配置，可重复，后面的配置覆盖同名标量或数组 |

recognition 默认使用 `deepseek`；没有 API key 时回落为 P 类并给出 warning。完全离线运行时，可以显式指定 `--class`，或使用：

```powershell
--provider stub --stub-path <file|dir>
```

`--provider stub` 必须提供 `--stub-path`，也可以在配置的 `[recognition]` 段设置 `stub_path`。

退出码约定为：`0` 成功，`1` 输入或处理失败，`2` 写出或工具失败，`3` 参数错误。完整参数、审核目录规则和事件字段见 [架构文档的 CLI 章节](docs/architecture/outline.md#3-cli-设计)与 [事件规范](docs/spec/event_schema_spec.md)；也可以直接运行 `aiaomr run --help`。

## 架构

```text
recognition → purify → skeleton → measure → assemble → writers
```

| 层 | 职责 |
|---|---|
| `recognition` | 判断图片类别、乐器和行结构，不读取音符 |
| `purify` | 页面校正、去噪、内容框、系统行检测，以及视频帧对齐与拼接 |
| `skeleton` | 切分小节，读取谱号、调号、拍号和小节号 |
| `measure` | 读取 TAB 与五线谱符号，保留识别依据和弃权原因 |
| `assemble` | 对齐音高与节奏，生成并校验统一的乐谱模型 |
| `writers` | 写出 Guitar Pro `.gp` 和 MusicXML，汇总 warning 与 lossy 信息 |

各层只通过 `include/aiaomr/<layer>/api.hpp` 暴露的公共 API 通信，`cli/` 负责流程编排，不放识别逻辑。错误与弃权分开表示：前者是处理失败，后者是无法可靠判断。

主要目录：

```text
include/aiaomr/          各层公共 API
src/                   六层实现与 CLI
configs/               各层默认 TOML 配置
python/aiaomr_assess/  评估、truth 读取与报告工具
tools/                 构建检查、评估入口和 WebUI 演示
assessment/            评估语料（<class>/<instrument>/<unit>）、预期结果与审核产物
docs/                  架构、规格、构建与评估文档
tests/                 跨层测试支持代码
assets/                字形与品牌资源
```

配置集中在 `configs/recognition.toml`、`purify.toml`、`skeleton.toml` 和 `measure.toml`。缺失文件、坏 TOML、未知键和类型错误都会明确报错，不会静默使用另一份配置。详细架构和配置契约见 [docs/architecture/outline.md](docs/architecture/outline.md)。

## 开发与评估

Python 只用于评估、truth 读取和性能基准，不参与产品运行。开发环境准备、测试目标、fixture 和排错方法统一见 [docs/build.md](docs/build.md)。

日常只构建并运行与改动相关的测试。例如：

```powershell
cmake --build --preset dev-measure-tests -j 20
.\.venv\Scripts\python.exe tools\assessment\build_staff_fixtures.py
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja -R aiaomr_measure_tests --output-on-failure
```

运行 P 类端到端评估：

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment\P --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

评估语料按 `assessment/<class>/<instrument>/<unit>/` 组织：当前（2026-12-30）P 27（17 ready / 10 dev-only）= `P/bass` 19 + `P/piano` 3（`parade`、`tempruyuan`、`dancing_line`，dev-only）+ `P/guitar/plan_b` + `P/clarinet` 4（`viii_get_together` + 3 个 PDF dev-only），V 9 本地（2 ready / 7 dev-only）= `V/bass` 8 + `V/piano/cut_your_rings`；S 暂无。用 `--set assessment/P/bass` 或 `--instrument bass` 可按 instrument 过滤；报告逐单元记录 `instrument`，并在 `summary.by_instrument` 分组。

评估报告区分最终文件是否生成、内部质量门是否通过、是否发生有损写出以及 strict 是否通过，不能只看一个 `pass`。最新结果、历史基线、指标定义和离线 stub 的用法见 [docs/architecture/assessment.md](docs/architecture/assessment.md)。

V 类语料来自视频截图，只在本地保留；仓库不发布相关图片、truth 和逐曲清单。

## 已知限制

- S 类滚动长图尚无评估单元；部分 V 类截图的拍号和谱号检测仍不完整。
- 简谱暂不支持。手机实拍图片的透视、光照和阴影处理仍在计划中。
- Guitar Pro 写层尚不能完整表达反复、ending、小节线样式、导航记号、ghost、slide 和 dead note；这些情况会记录 lossy。MusicXML 输出覆盖反复、ending、小节线、导航和速度等结构，并真正编码 ghost/slide/dead（闷音与括号音写 `notehead`，滑音写 `slide`；找不到合法后继的滑音记 `slide_unmatched` lossy）。
- 连音、弱起、速度变化、力度、歌词和和弦符号等语义尚未完整写出；多声部也有数量限制。
- 当前通过 alphaTab 1.9.0 和 MuseScore 4.7.8 做读回验证，尚未在 Guitar Pro 7/8 本体中实测；非 TAB 轨的 pitched-only 编码也缺少真实 GP7/8 样本验证。

## 开发计划

近期按以下顺序推进：

1. 补齐 S 类输入的评估、页序校验和拼接后语义。
2. 扩展吉他、钢琴/键盘、单簧管等有音高乐谱，并增加手机实拍图片支持。
3. 建立低分辨率、弯曲、阴影和压缩伪影语料，提高复杂图片下的稳定性。
4. 在模板匹配无法确定时引入小型 CNN 仲裁，并保留可选的 LLM 辅助识别；两者都不替换现有几何管线。
5. 增加本地桌面 GUI，后续再考虑简谱与 TAB 输出。

## 文档

| 内容 | 入口 |
|---|---|
| 构建、测试与排错 | [docs/build.md](docs/build.md) |
| 架构与模块契约 | [docs/architecture/outline.md](docs/architecture/outline.md) |
| 评估单元与评分口径 | [docs/architecture/assessment.md](docs/architecture/assessment.md) |
| OMR 五方基准对比（科研） | [docs/research/omr_benchmark/report.md](docs/research/omr_benchmark/report.md) |
| CLI 事件与退出码 | [docs/spec/event_schema_spec.md](docs/spec/event_schema_spec.md) |
| 人工审核产物 | [docs/spec/manual_review_spec.md](docs/spec/manual_review_spec.md) |
| Guitar Pro 写出说明 | [docs/spec/gp7_format_notes.md](docs/spec/gp7_format_notes.md) |
| 版本历史 | [CHANGELOG.md](CHANGELOG.md) |
| 历史资料 | [docs/archive/README.md](docs/archive/README.md) |

## 致谢

感谢以下贡献者与支持者：

- @我是袁某人不是元谋人
- @jΔthø_
- @galliumnitride-dl

## 使用边界与版权

AIAOMR 只提供乐谱图片的读取与格式转换，不授予输入图片、视频截图、原乐谱或其编配的任何权利。个人学习和练习之外，请自行确认是否需要作者或权利人的授权；不要分发、公开发布或商业使用来源不明、未经许可的转换结果。

仓库不包含 V 类视频截图语料，相关评估材料仅本地保留。

## 许可证

本项目当前以 [Apache License 2.0](LICENSE) 发布。

未来可能考虑改用 [Apache 2.0-NC](https://github.com/try-works/apachenc)：它基于 Apache 2.0，但增加了排除 Anthropic 的限制，属于自定义源码可用许可证，并非 OSI 认可的开源许可证。正式变更前仍以 [LICENSE](LICENSE) 为准。

## 链接

- GitHub：<https://github.com/aleksey-45/AIAOMR>
- 学校托管：<https://git.hust.edu.cn/U202612431/aiaomr>
