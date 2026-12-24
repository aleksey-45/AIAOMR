# AIAOMR

<p align="center"><img src="assets/brand/png/AIAOMR-lockup-horizontal-black.png" alt="AIAOMR" width="520"></p>

*Artificial Intelligence and Automation Optical Music Recognition（人工智能与自动化光学乐谱识别）*

**贝斯谱和其他乐谱图片 → Guitar Pro 7/8（`.gp`）与 MusicXML 的机械读谱流水线。**

AIAOMR 把贝斯谱和其他乐谱图片转成可编辑的 Guitar Pro 7/8 文件（`.gp`，ZIP + GPIF XML），
并可并列写出 MusicXML 4.0：图片先分类、净化、切成小节，再由 TAB 读出弦号与品位、由五线谱
符号读出时值，最后由内置的 C++ writer 写出 `.gp`（`--musicxml` 时另写 `.musicxml`）。

能力边界：只处理**有音高**的 TAB / 五线谱记谱（贝斯、吉他、钢琴/键盘、单簧管等）；
**不含打击乐/鼓谱**（无音高打击乐记谱不在支持范围内）。

设计取向是「能确定读的不用 AI」：读谱由确定性几何与模板匹配完成，判不准就返回
`Abstain{reason}` 而不猜；因此默认链路可离线运行，不需要 GPU，也不依赖 Python 运行链。

名称里的 AI 描述方向而非现状：**当前发布版不含神经网络**，recognition 的 AI 分类只是可选路径
（需 API key；CLI 默认 `--provider deepseek`，无 key 时回落 `P` + warning；离线用
`--provider stub --stub-path ...`）。神经网络与 LLM 辅助识别是下一阶段的重点目标，
见[开发目标](#接下来的开发目标)。

| 项目 | 说明 |
|---|---|
| 版本 | v0.5.0（`aiaomr --version`；开发中，尚未打 tag/发布） |
| 实现 | C++20，六层单向依赖流水线 |
| 平台 | Windows 10/11 + MSVC 2022（主力）；Linux GCC/Clang 可构建 |
| 输出 | Guitar Pro 7/8 `.gp`（ZIP + GPIF XML）+ 可选 MusicXML 4.0；native C++ writer，运行时无 Python |
| 许可 | [Apache License 2.0](LICENSE) |

## 项目缘起

项目源于日常练习中的具体痛点。作为贝斯手，把纸面或视频里的谱子手工录进 Guitar Pro 既慢又容易出错，
而市面上的 OMR（光学乐谱识别）工具与服务普遍按量收费，难以反复试错。

开源方案同样难以直接满足需求：识别准确率不足以支撑可编辑的输出，速度慢，不少实现依赖神经网络在
CPU/GPU 上推理，而且多数只处理五线谱，对 TAB（吉他/贝斯记谱）支持有限。与其在既有工具上反复取舍，
不如按自己的读谱流程重新设计一条流水线——以机械读谱为主、先做 TAB、把「判不准就弃权」写进契约，
这就是 AIAOMR 的起点。

旧 Python 版（v0）不随仓库发布：它只在本机保留作对照 oracle，已被 `.gitignore` 排除，不参与构建。

当前提供两个入口：命令行 `aiaomr`（产品路径，可脚本化，见 [CLI 参考](#cli-参考)）与
`tools/webui/` 下的简易 WebUI 演示页（上传图片 → 下载 `.gp`）；桌面 GUI 列入[开发目标](#接下来的开发目标)。

## 目录

- [项目缘起](#项目缘起)
- [核心能力](#核心能力)
- [快速开始](#快速开始)
- [CLI 参考](#cli-参考)
- [输出与产物](#输出与产物)
- [架构](#架构)
- [目录结构](#目录结构)
- [配置](#配置)
- [测试与评估](#测试与评估)
- [已知限制](#已知限制)
- [接下来的开发目标](#接下来的开发目标)
- [文档](#文档)
- [致谢](#致谢)
- [使用边界与版权](#使用边界与版权)

## 核心能力

| 能力 | 说明 |
|---|---|
| 输入自适应 | recognition 判定图片类别：P（扫描页）/ V（视频截图）/ S（滚动长图，有实现路径、尚无评估单元）；置信不足要求显式 `--class`，不静默猜 |
| 版面与骨架 | 系统/谱行切分、小节边界、谱号/调号/拍号、印刷小节号、多小节休止、干净小节裁片 |
| TAB 读谱 | 弦号、品位、连音、闷音、滑音、括号音；0/1 条 TAB 线按 `missing_tab_lines` 报错，闷音 X 走评分门控；判不准给 `Abstain{reason}`，不补音、不猜时值 |
| 五线谱符号 | 休止（四/八/十六/三十二分）、符头（实心/空心）、符干、横梁、符尾钩、附点（真实墨面积填充率）、临时记号 ♯/♭/♮、tie 延续 |
| 真实节奏 | 时值来自 staff 符号，音高来自 TAB；TAB 列按页面 x 对齐 staff 节奏事件；tie 只接紧邻前一拍同弦同品且非 dead 的音（休止/空拍清链，跨小节允许） |
| 乐谱写出 | Guitar Pro 7/8 `.gp`（多轨、双谱表、TAB 4–7 弦、whole 至 64 分含附点、休止、tie、slur、拍号/调号/谱号）；MusicXML 4.0 并列输出（双谱表、repeat/ending/barline/navigation/tempo）；GP7 写不出的内容记 lossy（见[已知限制](#已知限制)） |
| 保真契约 | 表达不了的内容标 lossy code 并继续写出（如反复次数不可读→`repeat_count_defaulted`）；`--strict` 时有损即失败、不落盘 |
| 离线可用 | 用 `--provider stub --stub-path <file\|dir>` 回放；CLI 默认 `--provider deepseek`（无 key 回落 P）；AI 仅用于 recognition，可完全关闭 |

## 快速开始

### 环境要求

| 依赖 | 版本 / 说明 |
|---|---|
| Windows | 10/11，推荐 *Developer PowerShell for VS 2022* |
| Visual Studio | 2022，含“使用 C++ 的桌面开发” |
| CMake | ≥ 3.25 |
| Python | 3.10+（仅 `tools/` 与 assessment 评估工具；**产品运行链不需要 Python**） |
| Node.js | 18+（可选，仅 WebUI 演示页） |

OpenCV、curl 等依赖由脚本下载到 `third_party/`，不提交仓库。

### 构建

```powershell
python tools/fetch_deps.py
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20

build\ninja\src\cli\aiaomr.exe --version
```

`dev-ninja` 是单配置 Release 构建，输出在 `build/ninja/`。Ninja 必须使用 VS 自带的版本，
不要使用 PATH 里的 pip `ninja.exe`；完整构建与排错规范见 [docs/build.md](docs/build.md)。

### Python 开发环境（仅评估/优化）

`aiaomr.exe` 是纯 C++ 产品，不需要 Python、`.venv` 或 PyGuitarPro。只有 assessment、
truth 读取与性能基准这些开发工具需要 Python 环境；truth 是 Guitar Pro `.gp`，由
`python/aiaomr_assess/truth/gp7_truth.py` 纯 Python（zipfile + GPIF XML）读取，不需要
PyGuitarPro。`.gp` 读回/旧 truth 转换的 alphaTab 1.9.0 是 Node 开发期 oracle
（`tools/assessment/gp7_oracle/`），不进入产品运行链。

首次准备：

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install psutil tomli
```

（跑 `python/aiaomr_assess/tests` 另需 `pytest`。）之后所有评估/基准命令都显式使用
`.\.venv\Scripts\python.exe`；不要用 PATH 里的系统 `python`，否则会缺依赖（`psutil`/
`tomli`/`pytest`）。`.venv/` 已在 `.gitignore` 中，不提交。

### 识别一张谱

```powershell
build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\kletka\images `
  --out build\tmp\kletka --song kletka --class P --until write `
  --title Kletka --artist "Artist" --tempo 120 --tuning 28 33 38 43
```

产物为 `build\tmp\kletka\kletka.gp`（Guitar Pro 7/8 格式），可直接用 Guitar Pro 打开；
加 `--musicxml` 时同次另写 `build\tmp\kletka\kletka.musicxml`（MusicXML 4.0）。
输入可以是单张图片、多个文件，或一个目录（按文件名自然序，多文件时严格保持给定顺序）。

### 人工审核

```powershell
build\ninja\src\cli\aiaomr.exe run `
  --input assessment\P\kletka\images --out build\tmp\kletka --class P `
  --until write --review
```

审核材料写入 `assessment/review/single/<song>/`：每页只写 `--until` 停下环节的
一张 `page_001.<stage>.review.png`（purify/skeleton/staff/measure 逐级叠加，最终环节图已包含
前序标注；不写中间环节图），JSON 在 `json/` 子目录，最终 `.gp` 放在单元根目录。

### WebUI 演示（可选）

```powershell
node tools\webui\server.mjs
# 打开 http://127.0.0.1:8787
```

无第三方依赖的极简页面：上传图片 → 调用本机 CLI → 下载 `.gp`。
详见 [tools/webui/README.md](tools/webui/README.md)。

## CLI 参考

| 命令 | 用途 |
|---|---|
| `aiaomr run` | 跑完整流水线（产品路径） |
| `aiaomr write` | 从 `ScoreDocument` JSON 写 `.gp`（开发/测试旁路，不读图） |
| `aiaomr --version` | 打印版本 |

`run` 的主要参数：

| 参数 | 说明 |
|---|---|
| `--input <file\|dir>...` | 输入图片或目录，可重复 |
| `--out <dir>` | 输出目录（必填） |
| `--song <ascii>` | 输出文件名，默认取输入文件名主干 |
| `--class auto\|P\|V\|S` | 指定类别，跳过 recognition 的 AI 判定 |
| `--rows staff\|tab\|number,...` | 显式给出小节内行结构 |
| `--detect-systems` | 兼容开关：purify 系统行检测**默认开启**（不传也产出 `systems[]`/`systems.json`）；保留仅为兼容，无可关闭 flag |
| `--restack` | purify 把页重排成只含乐谱行的新页（隐含系统行检测）；重排前原页在 dump/review 时落盘 `page_XXX.original.png` |
| `--strings <4..12>` | 弦数 |
| `--until <stage>` | 停止层：`recognition` / `purify` / `skeleton` / `staff` / `measure` / `write` |
| `--musicxml` | `--until write` 时同时写 `<out>/<song>.musicxml`（MusicXML 4.0；双谱表、repeat/ending/barline/navigation、tempo、逐 staff key/clef） |
| `--write-tracks target\|all\|<TrackId,...>` | 写出轨选择：默认 `target`（目标轨）；`all` 全部轨；显式 TrackId 列表按给出顺序选择（重复/未知 id 报错）；对 `.gp` 与 `--musicxml` 同语义 |
| `--provider deepseek\|stub` | recognition 后端，默认 `deepseek`（无 key 回落 P + warning；离线用 `stub`） |
| `--stub-path <file\|dir>` | `provider=stub` 的回放响应文件或目录（目录先找图像指纹 `<hash>.json`、再找 `default.json`）；也可用 config `[recognition] stub_path`（相对 cwd） |
| `--dump [DIR]` | 导出中间图/JSON，默认 `<out>/dump`；`--dump-level json\|eval\|core\|crops\|full` 控制粒度（eval=JSON+measure crop，评估最小集） |
| `--review` | 写人工审核材料；`--review-level minimal\|full`、`--review-root`、`--review-group`、`--run-name` 细化 |
| `--review-root <dir>` | 受控 review 根：默认 `assessment/review`，只允许 `assessment/review` 自身/子目录或 `build/tmp` 严格子目录；非法按参数错误退出 3 |
| `--review-group single\|P\|V\|S` | review 分组白名单；非法按参数错误退出 3 |
| `--strict` | 有损即失败：非 0 退出且不落盘 |
| `--json` | stdout 输出事件流（信封 `{"event","schema_version":1,"data"}`；事件名/字段/退出码见 [event_schema_spec](docs/spec/event_schema_spec.md)），日志仍走 stderr |
| `--config <toml>` | 追加配置覆盖；可重复，按给出顺序递归深合并（table 逐键合并，标量/数组后者覆盖） |
| `--title` `--artist` `--tabber` `--tempo` `--tuning` `--fret-count` `--clef-transpose` | 写入 `.gp` / MusicXML 的全局元数据，缺项用默认值并记 warning |
| `--measure-index <N>` | 额外输出单小节审核图 |

退出码：`0` 成功（含 `--help`/`--version`），`1` 输入/处理失败，`2` 写出/工具失败（含 `--strict`
拒绝写出，以及 `--review` 下 `review_errors` 非空），`3` 参数错误（含 CLI11 解析/缺必填/未知选项/
非法枚举/无子命令/非法 review 路径）。完整映射见 [event_schema_spec](docs/spec/event_schema_spec.md) §5。

- `--provider` 默认 `deepseek`；`--provider stub` 必须显式给 `--stub-path`（或 config
  `[recognition] stub_path`），否则参数错误退出 3；非法 provider 同样退出 3，`--class` 不跳过该校验。
- `--review` 清理只作用于受控根下 `<root>/<group>/<song>`；`--review-root` 越界、含 `..` 或
  `--review-group` 非白名单 → 退出 3 且不删除任何内容。
- `--json` 事件：`run.started`、`recognition.done`、`purify.done`、`skeleton.started/done`、
  `staff.done`、`measure.started/done`、`write.started/done`、`review.render`、`review.write_failed`、
  `run.finished`；失败发 `run.failed`。每个事件带 `schema_version`（当前 `1`，旧事件流缺省视为 1）；
  `write.done` 与 `run.finished` 的 `lossy_reasons` 同为 `[{code,message}]` 数组（空数组也输出），
  `run.finished(until=write)` 与 `write.done` 由同一写出摘要构造；`review.render`/`review_render_ms`
  仅在显式 `--review` 且实际渲染时输出。完整字段表/兼容策略见
  [docs/spec/event_schema_spec.md](docs/spec/event_schema_spec.md)。
- 注：`--provider` 默认值、`--provider stub` 的 `--stub-path` 要求、`[recognition] stub_path`
与 recognition 缓存键（`suffix.md` 内容 hash）已按 P0-12 实现；以源码与 `--help` 为准。
- 系统行检测默认开启：`PurifyOptions.detect_systems` 与 CLI 默认 `true`，不传 `--detect-systems`
  也产出 `systems[]`/`purify/systems.json`；`--detect-systems` 仅为兼容 no-op；**不提供**
  `--no-detect-systems`，回滚=revert 默认切换提交（见
  [purify_system_contract_spec](docs/spec/purify_system_contract_spec.md) §9.1）。

## 输出与产物

| 路径 | 内容 |
|---|---|
| `<out>/<song>.gp` | 最终乐谱文件（Guitar Pro 7/8） |
| `<out>/<song>.musicxml` | 可选：`--musicxml` 在 `--until write` 时并列写出的 MusicXML 4.0 |
| `<out>/dump/<layer>/` | `--dump` 导出的逐层中间图与 JSON（带 `schema_version`，可 diff） |
| `assessment/review/...` | `--review` 或 assessment 生成的人工审核材料（平铺，每次覆盖） |

`--json` 模式下 stdout 一行一个事件，GUI 或脚本只消费事件与产物路径，不解析人类可读摘要。

## 架构

```text
recognition → purify → skeleton → measure → assemble → writers
```

| 层 | 职责 |
|---|---|
| `recognition` | 判定图片类别、乐器与行结构，不读音符；按图片 sha256 + prompt/参数版本缓存（键含 `suffix.md` 内容 hash），Unknown/失败不缓存 |
| `purify` | 方向/去噪、内容框、去斜、遮罩、多帧对齐与拼接；系统行检测（band/rows/deg，默认开启：`systems.json`） |
| `skeleton` | 消费 purify 系统行；小节边界、谱号/调号/拍号、印刷小节号、多小节休止、裁片 |
| `measure` | TAB 读谱（数字块 → 字形分类 → 弦号分配 → 连音与证据）+ staff 子阶段（休止/符头/符干/横梁/符尾/附点/临时记号/tie） |
| `assemble` | canonical 乐谱模型（`ScoreDocument`/`LayoutResult`，含每小节 `clef`、导航列表与带 kind 的 slur span）；`assemble_layout` 拼装真实时值/对齐/音高/谱号/导航/连音，`validate_score` 模型不变量校验，模型 JSON/alignment 导出 |
| `writers` | Guitar Pro 7/8 `.gp` 与 MusicXML 4.0 写出：`write_gp7`（纯 C++ ZIP + GPIF XML：多轨、双谱表、TAB String+Fret、非 TAB pitched-only、Note 级 tie、Beat 级 Legato slur、移调/调号/谱号）、`write_musicxml`（双谱表、repeat/ending/barline/navigation、tempo、逐 staff key/clef）、统一入口 `write_score`（`assemble_layout` → `write_gp7`）；合并装配/写层 lossy+warnings 与 strict 契约；GP7 写不出的反复/小节线/导航/ghost/slide/dead 记 lossy |

设计约束：

- 每层一个目录、一个 public 头（`include/aiaomr/<layer>/api.hpp`）；内部头不跨层，`cli/` 只编排。
- 层间只传值类型，无全局状态；所有跨层 API 返回 `Result<T>`，错误不抛异常。
- 失败与弃权分离：`Error` 表示失败，`Abstain{reason}` 表示判不准，不互相混淆。
- 确定性：同一输入重复运行，除时间/耗时/路径外的稳定字段必须一致。
- 缓存键 = 输入 sha256 + 层版本 + 参数版本 + prompt/后缀内容 hash（recognition）；临时文件原子改名，
  损坏当 miss，不缓存失败或 `Unknown`。

权威契约见 [docs/architecture/outline.md](docs/architecture/outline.md)。

## 目录结构

```text
include/aiaomr/            各层 public API（common/recognition/purify/skeleton/measure/assemble/writers）
src/common/                值类型、Result<T>、Error、Image、Rect、JSON 与审核绘图工具
src/recognition/           classify / layout / prompts / evidence
src/purify/                normalize / crop / deskew / mask / stitch / system / video / evidence
src/skeleton/              api / system（lines/marks/printed）/ meta / internal
src/measure/               api / staff（beam/head/marks/rest/symbols）/ tab / audit / evidence
src/assemble/              layout（canonical 模型与拼装）/ evidence（模型 JSON/alignment 导出）
src/writers/               api.cpp + gp7/（GPIF/ZIP 写出器）+ musicxml.cpp + track_select.*
src/cli/                   core / pipeline / review；命令行编排与审核图渲染
python/aiaomr_assess/      cli / core / truth / staff / measure / skeleton / report / harness
                           （评估与 truth/expected 工具）
tools/                     构建检查、模板生成、assessment 入口、webui 演示
assessment/{P,V}/<song>/   语料：images/、truth/、expected/、manifest.json（S 暂无评估单元）
configs/                   各层 TOML 参数（recognition/purify/skeleton/measure）
docs/                      架构、规格、计划与构建说明
tests/support/             跨层测试头（header-only）；集成/golden 测试按需在 tests/ 下新建
assets/glyphs/             冻结的 TAB 字形 SVG provenance（运行链不读）
assets/brand/              品牌资产正式版：SVG / PNG / 用户定稿的图形标源文件 / 重建脚本
schemas/                   评估 manifest 的 JSON Schema 规范草案
```

## 配置

- 参数集中在 `configs/`：各层 TOML（`recognition/purify/skeleton/measure`）。CLI 从**当前工作目录**
  的 `configs/` 读取这 4 份默认配置，因此需在仓库根运行；任一默认文件缺失或坏 TOML 都返回
  `E_CONFIG_ERROR`（退出码 1），不再静默跳过。
- `--config <toml>` 可重复：在 4 份默认配置之上按给出顺序递归深合并（table 逐键合并；标量/数组
  后者覆盖；只校验最终合并结果）。显式 `--config` 缺失/坏 TOML 同样返回 `E_CONFIG_ERROR`。
- 未知键/未知段/坏类型/非 table 段返回 `E_CONFIG_ERROR`：四层 `load_options`（及
  `measure::load_rest_options`）是唯一键清单与校验器，CLI 不再维护第二份 schema；缺键回退该层
  默认值。`purify`/`skeleton` 仍接受旧扁平 `[purify]`/`[skeleton]` 同名键作兼容 fallback（子段优先）。
- recognition 可用 `[recognition] stub_path` 指定离线回放文件/目录（相对 cwd，P0-12）。
- 路径与密钥不写进配置、日志或 fixture；recognition 的真实后端从环境变量读取凭据。
- 测试与离线运行用 `--provider stub --stub-path <file|dir>` 回放固定结果；assessment 用
  `AIAOMR_ASSESS_STUB_DIR` 走 auto+stub（见 [assessment.md](docs/architecture/assessment.md)）。

## 测试与评估

### 单元与契约测试

```powershell
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20
cmake --build --preset dev-measure-tests -j 20

python tools/assessment/build_staff_fixtures.py
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja --output-on-failure
```

`ctest` 覆盖 8 个测试可执行文件：`aiaomr_common_tests`、`aiaomr_recognition_tests`、
`aiaomr_purify_tests`、`aiaomr_skeleton_tests`、`aiaomr_measure_tests`、`aiaomr_assemble_tests`、
`aiaomr_writers_tests`、`aiaomr_cli_tests`，以及 7 个 `health` 门禁测试（`health_layers`/`health_format`/
`health_config_defaults`/`health_spec_counts`/`health_units`/`health_calibration_registry`/
`health_px_thresholds`）。
日常只构建并运行相关目标（如 `ctest --test-dir build/ninja -R aiaomr_measure_tests`）；
全量 `ctest` 前需先构建全部测试，属发布前检查。staff 真实 fixture 需先生成并显式设置
`AIAOMR_STAFF_FIXTURE_DIR`。静态检查可用 `ctest --test-dir build/ninja -L health`（任一违规非 0）。

提交前的静态检查：

```powershell
python tools/check_layers.py
python tools/check_spec_counts.py
python tools/check_config_defaults.py
python tools/check_format.py
```

### assessment 端到端

```powershell
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment\P --until measure --formal `
  --exe build\ninja\src\cli\aiaomr.exe
```

正式模式判定：单元产出最终 `.gp` 且 CLI 退出码为 0 即记 `pass`；内部 staff/measure gate 的
失败或 pending 不消失——每个单元保留 `gate_status`（降级前状态）与 `degraded[]`（原失败项清单），
原 `failures` 仍在报告失败项节列出；报告顶层 `summary`（formal）与 `gate_summary`（降级前）
分列，`degraded` 列出被降级单元及原因。未产出 `.gp` 或 CLI 非 0 时不降级。runner 异常转为
`error` 条目写入报告（退出码 2）；`assessment/thresholds.toml` 缺失/损坏/缺键直接报错而不静默
回退默认值。报告、逐阶段审核图与最终 `.gp` 一并写入 `assessment/review/single/<song>/`。

报告 schema v2 增 `metric_contract`（C6 指标契约）：note F1、结构门（tie 保留率/总数、拍号继承、
measure 数、printed 链、多小节休止、休止/时值）、Abstain 率、lossy 率、strict 通过率、checks
命中率/预算、每页 warning 数、分数校准（分箱精度/ECE），并按来源/域/单元/dev/holdout 分报。
`report.md` 的 C6 总览把 gate、formal、lossy、strict 放在同一行，不把单项总表当“全过”；
缺数据一律显式 N/A（原因见 `metric_contract`）。旧 schema v1 报告仍可读/迁移；口径与字段定义见
[docs/architecture/assessment.md](docs/architecture/assessment.md) §3.4。checks 从 B6
`head/rest_decision_trace.json` 聚合（也可由结构化输入提供）；B6-2 起 trace 顶层
`rule_budgets` 为 6 条具名检查/placement/模板规则声明 `budget_per_page`（observed_max 监控阈值、
`enforced=false`），C6 `budget_status` 为 `declared`（部分声明 partial；旧/无声明
`not_declared`，不编造预算）。calibration 仍缺逐候选正确性标签 → N/A，不从文本猜。

离线评估默认按单元 class 走 `--class unit.cls --provider deepseek`（不触发 AI）；设置
`AIAOMR_ASSESS_STUB_DIR`（指向含 `P/V/S` 子目录的 stub fixture 根）时，改为对每个 unit 传
`--class auto --provider stub --stub-path <root>/<unit.cls>`，并要求 `class_match` 同时核对
`profile.class == unit.cls` 与 `provider == "stub"`（P0-12；fixtures 在
`tools/assessment/fixtures/stub/{P,V,S}`）。

历史语料与基线（2026-12-05，`--until measure --formal`；2026-12-21 新增的 P 语料与当前结果见
[assessment.md §7](docs/architecture/assessment.md)）：

| 类别 | 单元 | 类型 | 结果 |
|---|---|---|---|
| P | kletka / night_dancer / old_man_and_sea | truth 硬门 | pass（TAB 479/479、346/346、111/111） |
| P | staff_gallery | staff truth 硬门 | pass |
| P | parade | dev-only smoke | pass |
| V | 4 个单元（本地语料、不入库） | 1 truth 硬门 + 3 dev-only smoke | pass（hanabi TAB 247/247） |

合计 `pass=9 / fail=0 / pending=0 / error=0`。P 单元 TAB 读谱硬门为 `tab_note_f1 ≥ 0.95`
（实测 1.0）、`fabrication = 0`、`measure_coverage = 1.0`、`crop_ok`、`fatal_free`；
staff truth 单元按小节核对符头/符干/横梁/符尾/临时记号计数。无 truth 的单元只做
schema/计数 smoke，不计准确率。**注意 `pass=9` 是历史 `--formal` 交付口径，不等于
gate/lossy/strict 全过**：C6 总览在同框表暴露该旧报告的 night_dancer 跨小节 tie 保留率
**0/6**（6×`tie_dropped`；修复后应为 6/6）、staff_gallery printed 链 75/88 与 lossy 2/4；
正式判定请同时读 `gate`/`gate_summary`、lossy、strict 与 C6 结构门。评分设计见
[docs/architecture/assessment.md](docs/architecture/assessment.md)。

V 类语料来自视频截图、可能涉及著作权，只在本地保留：`assessment/V/` 已被 `.gitignore` 排除，
仓库不发布其图片、truth 与逐曲清单；复现 V 类结果需要自备同结构语料。

评估 harness（`python -m aiaomr_assess.harness.eval_harness`，audit+stitch）：`HOLDOUT_UNITS`
= `da_shi_sui_xiong_kou`/`stay_with_me`/`yuai`，`DEV_UNITS` = `kletka`/`night_dancer`/
`old_man_and_sea`/`staff_gallery`/`hanabi`/`parade`，两清单显式互斥；`--split dev|holdout|all`
按 split 选单元，报告头打印 dev/holdout/selected 清单；每行附 `source`（manifest
`source.kind`），聚合含 `source:*`/`unit:*` 分组，便于按来源/域/单元/dev/holdout 分报。harness
只覆盖 audit/stitch 子指标，单项表不代表 gate/lossy/strict 全过（整体 C6 见 assessment report）。
`--formal` 的 `gate_status`/`degraded[]` 与 truth_scope 外多检计数、阈值严格加载见
[docs/architecture/assessment.md](docs/architecture/assessment.md)。

### 性能基准（可选）

优化前后对比用 benchmark（需要 `.venv` + psutil，必须用 venv 解释器）：

```powershell
.\.venv\Scripts\python.exe tools\assessment\benchmark.py `
  --label baseline --out-dir build\tmp\perf_baseline --runs 2 --full

.\.venv\Scripts\python.exe tools\assessment\benchmark.py `
  --label optimized --out-dir build\tmp\perf_optimized --runs 2 `
  --compare build\tmp\perf_baseline\benchmark.json
```

benchmark 的子进程统一用 `sys.executable` 启动 assessment，所以**外层也必须用
`.\.venv\Scripts\python.exe`**；用系统 `python` 会缺依赖（`psutil` 等）。

## 已知限制

- **V 类视频头部信息有缺口**：部分视频截图的拍号/谱号检测不完整，`--strict` 会拒绝写出；
  正式模式按最终 `.gp` 交付判定，具体缺口见报告的 `gate_status` 与 `degraded[]`。
- **能力边界：不含打击乐/鼓谱**（无音高打击乐记谱不在支持范围内）；简谱不支持。
  纯 staff（不含 TAB 的五线谱）已有实现与 `gallery_without_tab` 评估单元；TAB 与五线谱
  均有支持路径，节奏推导以 staff 符号为准。
- **S 类（滚动长图）**尚无评估单元，仅有实现路径。
- **Guitar Pro 7/8 `.gp` 写出限制**：反复/ending、小节线样式、导航记号（segno/coda/fine/D.C./D.S.）
  在 GP7 写层记 lossy（`repeat_unrepresented`/`barline_unrepresented`/`navigation_dropped`）；
  ghost/slide/dead 也记 lossy（`ghost_unrepresented`/`slide_unrepresented`/`dead_note_unrepresented`）；
  多谱表写谱 key 冲突记 `key_conflict`。这些结构由并列的 MusicXML 4.0 输出覆盖
  （`--musicxml`）。Guitar Pro 本体未实测，读回由 alphaTab 1.9.0 / MuseScore 4.7.8 验证；
  非 TAB 轨的 pitched-only 编码未见真实 GP7/8 样本，属已知风险。
- **模型已纳入、写层只部分写或延后的语义**：tuplet/连音、弱起、速度变化、技巧记号
  （hammer/pull 等，slur 统一写 Legato）、力度/歌词/和弦符号、多声部（每 bar 每 staff 最多
  4 声部，超出 `E_WRITE`）等。
- **残差审计（audit）**：只把 accepted evidence 当已解释墨迹，拒绝/诊断 evidence 不进 symbol mask；
  谱表外加线（ledger lines）的 mask 尚未接入（TODO），加线墨迹仍会留在 residual。
- 不做音频扒谱、多轨编曲、GPU 加速与实时处理；桌面 GUI 见[开发目标](#接下来的开发目标)，
  只消费 CLI 事件与产物，不承载业务逻辑。

## 接下来的开发目标

排序原则：先扩输入覆盖，再提鲁棒性与识别精度，最后补新增输出与桌面端。
每一项都遵循同一流程——先补 assessment 语料与硬门，再实现；没有可量化验收的改动不进入主线。
其中**神经网络辅助识别与 LLM 接入（第 5、6 项）是下一阶段的重点目标**：它们要解决的是模板匹配
在低质量图片上的上限，而不是替换现有几何管线。

### 一、扩大输入覆盖

1. **支持 S 类（滚动条截图/长图）输出**：补齐 P/V/S 三种输入类别。复用 purify 的滚动区域检测、
   重叠对齐与拼接，重点补拼接后的页面语义、页序校验与 S 类评估单元；页门沿用
   `preserve_input_pages` 口径，做到页数、来源与顺序可核对。
2. **扩展其他有音高乐谱图片**：在贝斯谱之外覆盖吉他谱、钢琴/键盘、单簧管等有音高记谱；
   TAB 是吉他/贝斯共用的记谱，读谱逻辑不绑定具体乐器；主要补 4–7 弦各调弦下的音高语义、
   吉他谱常见记号，以及 Guitar Pro（GP7）的调弦/弦数/谱号映射；语料按乐器分组，评估门不混算。
   打击乐/鼓谱（无音高记谱）不在能力边界内。
3. **实现基于开源计算机视觉项目的乐谱照片识别**：面向手机实拍，先解决透视矫正、光照与阴影归一、
   谱线与符干定位；优先接入成熟开源 CV 项目处理底层视觉，不在本仓库重写通用图像算法。

### 二、重点：鲁棒性与智能识别增强

4. **增强鲁棒性/抗干扰能力**：针对弯曲、阴影、低分辨率、视频压缩伪影建立退化语料，
   把「能读」升级为「指标不退化」；每项改进都要在 assessment 报告中给出前后对比，
   不允许用降低 coverage 换取局部指标。
5. **添加简单 CNN 辅助识别数字/符头/休止**：用小型 CPU 模型（离线、可量化）在模板匹配判不准时
   做仲裁与补检，不替换现有几何管线；模型输出仍写入 evidence，判不准依旧返回 `Abstain`。
6. **可接入 LLM（如 DeepSeek、GLM）的 API 增强识别**：作为可选的后处理/审核通道，默认关闭、
   按图片 sha256 缓存、只发降采样缩略图；不生成 IR、不写文件，网络或模型失败时回落到机械路径。

### 三、桌面端与新增输出

7. **实现本地桌面 GUI（替代 WebUI 演示页）**：只消费 CLI 的 `--json` 事件与产物路径，
   负责选图、进度、阶段审核图浏览与 `.gp` 导出；业务逻辑全部留在 CLI，不做第二套管线。
8. **支持简谱 + TAB 输出**：新增简谱符号与排版（数字谱、调号/拍号、附点与连音），
   与 TAB 并列输出或择一输出；写出仍走 writers 层，并沿用 lossy/strict 契约与人工审核图。

## 文档

| 目的 | 文档 |
|---|---|
| 版本历史与发布说明 | [CHANGELOG.md](CHANGELOG.md) |
| 架构与 API 的唯一权威 | [docs/architecture/outline.md](docs/architecture/outline.md) |
| 构建、测试与排错 | [docs/build.md](docs/build.md) |
| 评估单元与评分设计 | [docs/architecture/assessment.md](docs/architecture/assessment.md) |
| 人工审核图规范 | [docs/spec/manual_review_spec.md](docs/spec/manual_review_spec.md)（旧版计划已归档：[docs/archive/architecture/manual_review.md](docs/archive/architecture/manual_review.md)，历史资料） |
| recognition / purify 设计 | [recognition.md](docs/architecture/recognition.md)、[purify.md](docs/architecture/purify.md) |
| 分层规格（spec） | `docs/spec/`，如 [measure_spec.md](docs/spec/measure_spec.md)、[gp7_format_notes.md](docs/spec/gp7_format_notes.md)、[event_schema_spec.md](docs/spec/event_schema_spec.md) |
| 重构审计与方案对比（历史） | [旧版 Python v0 调研（历史）](docs/archive/survey/survey.md) |
| 历史资料归档索引（不作当前指令） | [docs/archive/README.md](docs/archive/README.md) |

## 致谢

感谢以下贡献者与支持者：

- @我是袁某人不是元谋人
- @jΔthø_
- @galliumnitride-dl

## 使用边界与版权

AIAOMR 只提供“图片 → `.gp` / `.musicxml`”的读取与写出工具，不授予任何输入图像、视频截图、乐谱或其编配的权利。

- 推荐用途：个人学习、练习与内部排练。
- 用户应自行确保对输入图像、视频截图及所生成乐谱拥有必要权利；若输入来自他人视频或扒谱作品，请勿将生成的乐谱分发、公开发布或用于商业用途。
- 公开演出、录制发布或再分发所涉及的表演权、复制权与信息网络传播权，需由用户自行向权利人取得授权。
- 本项目仓库不包含 V 类（视频截图）语料；相关评估材料仅本地保留，不随仓库发布。

## 许可证

本项目以 [Apache License 2.0](LICENSE) 发布；使用边界见[使用边界与版权](#使用边界与版权)。

未来可能考虑改用 [Apache 2.0-NC](https://github.com/try-works/apachenc)（基于 Apache 2.0、排除 Anthropic 的自定义源码可用许可证，非 OSI 开源）；当前仍以 [LICENSE](LICENSE) 为准。

## 链接

- 原 GitHub：<https://github.com/aleksey-45/AIAOMR>
- 学校托管：<https://git.hust.edu.cn/U202612431/aiaomr>
