# AIAOMR 重构纲要（outline）

> 状态：Draft v0.2（2026-11-12）。详细审计、方案对比与风险见 [survey/survey.md](survey/survey.md) 与 [survey/](survey/README.md)；
> 冲突时以本文为准。目标：贝斯谱图片 → `.gp5`，先做五层流水线，GUI 后置。

## 0. 摘要

图片经 **recognition** 判类型/版面，**purify** 按类净化，**skeleton** 读全局信息并切成干净小节图，
**measure** 机械读 TAB，**writers** 用 PyGuitarPro 写出 `.gp5`。

设计原则：

- **层间只暴露 API**：每层一个目录、一个 public 头；内部实现不跨层。
- **机械优先**：能确定读的不用 AI；AI 只做识别与（预留的）审核，失败可回落。
- **弃权显式**：判不准给 `Abstain{reason}`，不补音、不猜时值。

本期只做 TAB；五线谱、简谱后续接入（简谱暂不做）。AI 审核流程保留但不启用。
验收：`assessment/` 有 truth 的曲子跑通、每层可单测并导图、`.gp5` 可打开。
不做：GUI、音频扒谱、纯五线谱、多乐器/多轨、GPU、实时处理、通用 OMR。

## 1. 项目结构

### 1.1 结构概述

```
recognition ─► purify ─► skeleton ─► measure ─► writers
```

- 每层一个目录，只暴露 public API；内部头文件不跨层。
- 层间只传值类型，无全局状态、无隐式共享文件；`cli/` 只编排，不含业务判断。
- 每层可单独替换/测试；测试替身通过同一 API 注入。

```
aiaomr/
├─ include/aiaomr/
│  ├─ common/  recognition/  purify/
│  └─ skeleton/  measure/  writers/
├─ src/
│  ├─ recognition/{classify,layout}/
│  ├─ purify/{normalize,crop,deskew,mask,stitch,evidence}/
│  ├─ skeleton/{meta,system,measure_split,crop}/
│  ├─ measure/{tab,evidence}/          # rhythm 待节奏重设计后再建

│  ├─ writers/{score_doc,sidecar_client}/
│  ├─ <layer>/tests/{unit,api,fixtures}/   # 每层旁边
│  └─ cli/
├─ python/{aiaomr_writer,aiaomr_assess}/   # 写出 sidecar / 评分工具
├─ assessment/{P,V,S,_template}/            # 测试语料，每曲一个子目录
├─ tests/{integration,golden,assessment,fixtures}/  # 跨层/共享
├─ schemas/  docs/  configs/
└─ CMakeLists.txt
```

### 1.2 图像识别层（recognition）

用 AI（VLM）判断图片类别、乐器、版面行结构，**不读音符**。

- 输入：原始图片；输出 `ImageProfile{class, instrument, strings, rows[], confidence}`。
- `class` 对应 P/V/S；`rows` 是版面行与记谱标记（如 `staff+TAB`、`TAB`、`staff`）。
- 低置信/未知返回 `Unknown`，由 CLI 要求 `--class`，不静默猜；AI 失败默认 `P` + warning。
- 调用按图片 sha256 缓存；`--provider stub` 本地回放，测试不出网。
- 内部模块：`classify/`（类别/乐器）与 `layout/`（行序列与顺序），两者共享同一次 VLM 结果。

### 1.3 输入净化层（purify）

按 class 选择流程；**模块按功能划分，不按 class 划分**。

| class | 输入 | 主要步骤 | 输出 |
|---|---|---|---|
| P | 纯净图片 | 方向/EXIF、轻去噪、裁剪 | 净化页 |
| V | 视频截图/长图 | UI 遮罩、帧对齐、去重、拼接 | 拼页 |
| S | 滚动条截图/长图 | 滚动区域检测、重叠对齐、拼接 | 拼页 |

- 其他 class 暂不定义。
- 共用模块：`normalize/`、`crop/`、`deskew/`、`mask/`、`stitch/`、`evidence/`。
- 输出 `PurifiedSet{pages[], report}`；只净化图像、留证据，不做乐谱语义。
- 净化失败保留原图继续，并在 `report.warnings` 记录；不阻断。

### 1.4 骨架层（skeleton）

- 读重要信息：谱号、调号、拍号；不重要信息：BPM、作者、和弦标记。
- 预先处理小节重复记号、换拍号等，**不把原始结构暴露给下一层**。
- 定位印刷小节号、切分小节、定位谱行；裁切时把谱号/拍号裁干净。
- 只向下交付**裁切后的小节图**；全局信息与结构留在 `ScoreMeta`，最终交给输出层。
- 失败语义：单系统失败记 warning 并跳过；整页无有效谱行才报错。

### 1.5 小节层（measure）

- 本期只读 TAB；五线谱、简谱后续接入，简谱暂不做。
- 全部机械读谱；AI 审核保留为 `ReadOptions.enable_ai_review=false`（默认跳过）。
- TAB 内部步骤：数字块扫描 → 字形分类 → 弦号分配 → 逐拍时值/休止 → 连音与证据。
- 输出逐拍时值/休止、弦号、品位、连音与证据；判不准给 `Abstain{reason}`，不补音。
- 只接收 `MeasureCrop` + `MeasureContext`，不接触整页图或全局结构。

### 1.6 输出层（writers）

- 本期只写 `.gp5`，使用 **PyGuitarPro**。
- C++ 生成 `ScoreDocument`（JSON），调 `python -m aiaomr_writer` 写出；Python 侧校验 + roundtrip。
- 写出前检查弦号/品位/时值/文本编码（中文按 cp936）；失败不产出半成品。
- 先写 `.tmp` 再原子改名；sidecar 超时/非零退出统一报 `E_WRITE`。

### 1.7 测试案例与人工审核

```
assessment/{P,V,S}/<song_ascii>/
  images/          # 输入
  truth.gp5        # 真值（或 truth.json）
  expected/        # 中间图/JSON 期望（可选）
  manifest.json    # class、乐器、来源、许可、显示名
```

- 路径与目录名**只用 ASCII**；曲名放 `manifest.json` 的显示名字段。
- 每首曲子独立目录；有 truth 的才纳入准确率门。
- 测试分层：单测、API 契约、中间结果 golden、assessment 端到端。
- **每层都要能导出中间图像**：recognition 版面框、purify 前后对照/拼页、
  skeleton 谱行与小节裁片（含拼接后整行/小节）、measure 检测框与读数。
  统一 `--dump [DIR]` 写 `DIR/<layer>/`，供人工审核与图像 golden。

### 1.8 层间数据与状态

- 中间产物一律 JSON + 图像文件；文件名稳定、可排序、带 `schema_version`。
- 不传指针/句柄；每层只读输入、返回新值对象；缓存按 `输入 sha256 + 层版本 + 参数版本` 命名，损坏当 miss。
- 同一输入重复运行，稳定字段必须一致（时间/耗时/路径除外）。

### 1.9 错误与弃权

- 所有 API 返回 `Result<T>`；错误分 `InputError`、`ProcessingError`、`ToolError`。
- `Abstain` 只表示“判不准”，不表示失败；上层保留原因，不得改写成休止/空值。
- 日志走 stderr；stdout 只给 CLI 结果或 `--json` 事件流，方便后续 GUI。

## 2. 拟定 API

统一返回 `Result<T>`（`T` 或 `Error`），错误不抛异常；每层只暴露一个 public 头。

```cpp
enum class InputClass { P, V, S, Unknown };
struct ImageProfile { InputClass cls; Instrument inst; int strings; std::vector<RowKind> rows; double confidence; };
struct SkeletonResult { ScoreMeta meta; std::vector<MeasureCrop> measures; };
struct MeasureData { int index; std::vector<Beat> beats; std::vector<Evidence> evidence;
                     std::optional<Abstain> abstain; };
struct ScoreDocument { ScoreMeta meta; std::vector<MeasureData> measures; };

ImageProfile recognize(const Image&, const RecognizeOptions&);
PurifiedSet purify(const Image&, const ImageProfile&, const PurifyOptions&);
SkeletonResult build_skeleton(const PurifiedSet&, const SkeletonOptions&);
MeasureData read_measure(const MeasureCrop&, const MeasureContext&, const ReadOptions&);
WriteResult write_gp5(const ScoreDocument&, const std::filesystem::path&);
```

约定：

- 输入对象由调用方持有，层内不保存引用；输出对象按值返回。
- `read_measure` 不修改 `MeasureCrop`，同一输入可重复读且结果确定。
- options 带默认值；生产配置从 TOML 读，测试可直接构造；API 版本写入中间 JSON。

测试/开发 API（不进生产链）：

```cpp
struct DumpOptions { path dir; bool images; bool json; };
void dump(const ImageProfile&, int page, const DumpOptions&);
void dump(const PurifiedSet&, const DumpOptions&);
void dump(const SkeletonResult&, const DumpOptions&);   // 含拼接后的谱行/小节图
void dump(const MeasureData&, const DumpOptions&);
TestCase load_case(const path&);
CompareResult compare(const path& actual, const path& golden);
AssessmentReport run_assessment(const path& set_root, const AssessmentOptions&);
```

## 3. CLI 设计

简洁、可脚本化；GUI 以后只消费同一套命令/事件，不重写业务。

```bash
aiaomr run --input <图片|目录> --out <目录>
           [--song <ascii_name>] [--strings <4..12>]
           [--class auto|P|V|S] [--until recognition|purify|skeleton|measure|write]
           [--dump [DIR]] [--review] [--json] [--provider stub|deepseek]

aiaomr assess --set assessment/P [--case <song_ascii>] [--dump [DIR]] [--review] [--report <json>]
aiaomr --version
```

- `--until` 停在指定层；`--dump` 导出该层及之前所有中间图/JSON。
- `--review` 生成人工审核材料，只给人看、不参与评分；每首曲子的审核目录**平铺**：
  `assess --review` 写 `assessment/review/<时间戳>/<class>/<song>/`，`run --review` 写
  `assessment/review/<时间戳>/single/<song>/`。recognition 只写 profile JSON（无图片），
  purify 写 purified/stitch PNG + annotations.json（不写 mask.png）。
- `--json` 时 stdout 一行一个事件（`run.started`、`stage.done`、`run.finished`），默认 human 摘要；stderr 日志。
- 退出码：0 成功；1 输入/处理失败；2 写出/工具失败；3 参数错误。
- 测试入口即 `aiaomr assess`；开发时 `run --until skeleton --dump` 人工看图。
- 配置文件 `configs/default.toml`；`--config` 可覆盖；未知键报错。
- GUI 接入时只读 `--json` 事件与产物路径，不解析 human 输出。

## 4. 技术栈

| 部分 | 选型 |
|---|---|
| 核心 | **C++20**；CMake ≥3.25 + vcpkg；OpenCV、libcurl + nlohmann/json、toml++、CLI11 |
| 平台 | Windows/MSVC 为主，Linux GCC/Clang 可构建 |
| 测试 | Catch2（C++ unit/API）；pytest（assessment/契约） |
| 容器 | 默认 `vector`/`array`；有序用 `map`；纯查找用 `unordered_*`；禁用/慎用 `vector<bool>`、`valarray`、`list`；详见 AGENTS §3.3 |
| 输出 | **Python 3.10+** + PyGuitarPro（sidecar，只写 `.gp5`） |
| 约束 | 不用 GPU；测试默认离线（`--provider stub`）；Python 只用于写出与测试工具 |

- 构建：`cmake --preset dev`，测试 `ctest`；Python 侧 `pytest`。
- 性能初值：单页 P 类 ≤2s（不含 AI），V/S 按帧数线性；内存 ≤1GB。
- 成本：AI 只在 recognition（及预留审核）调用；按图 sha 缓存，重复运行不计费。

## 5. 验收与里程碑

| 阶段 | 交付 | 验收 |
|---|---|---|
| M0 | 目录/API 骨架、common 类型、assessment 骨架、CLI 解析 | 编译通过；空层可串起来；`--version` |
| M1 | recognition + purify（P 类） | P 类干净图能输出 `PurifiedSet`；dump 可看 |
| M2 | skeleton（P 类） | 小节切分/编号/裁切可用；中间图可复核 |
| M3 | measure（TAB） | 机械读谱输出 `MeasureData`；abstain 正确 |
| M4 | writers + 端到端 | assessment 曲目写出 `.gp5`，roundtrip OK |
| M5 | V/S 类净化、五线谱接入 | V/S 样本跑通；五线谱作为后续扩展 |
