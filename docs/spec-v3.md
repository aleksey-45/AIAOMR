# AIAOMR v3 设计规范（Spec）

- 版本：3.0
- 日期：2026-10-17
- 状态：**待审核**
- 上游文档：`docs/plan-v3.md`（方案与决策记录；本规范只写"必须怎么做"，不重复理由）
- 规范用词：**必须**（MUST）、**禁止**（MUST NOT）、**应当**（SHOULD）、**可以**（MAY）

---

## 0. 地位与术语

| 术语 | 定义 |
|---|---|
| **定位层** | 只输出坐标与几何量、不输出任何语义结论的纯 CV 部分 |
| **读取层** | 视觉模型调用，输出结构化符号事实 |
| **验算层** | 纯程序，检查不变量并产生报警，**不阻断交付** |
| **终裁** | 视觉模型对报警项的最终判定，可推翻定位层与读取层的任何结论 |
| **IR** | canonical 中间表示，唯一事实来源（§3.1） |
| **报警** | 不变量被违反的记录，进入 `judgements[]`，不阻止导出 |
| **class** | 输入档：1 拍照 / 3 理想图 / 5 谱视频截图 / 6 演奏视频底部条 |

本规范与 `docs/plan-v3.md` 冲突时，以本规范为准（更具体者优先）。

---

## 1. 系统边界

### 1.1 输入

- 单个目录或文件列表，扩展名 `png/jpg/jpeg/webp`。
- 必须声明 `--class`（1/3/5/6 之一）；不声明时按 3 处理并在报告里记录该默认。
- 接收的图片可为任意尺寸。**单图解码后 >64 000 000 像素者必须先切片**（见 §2.1 R-06）。
- **class-5/6 为有限支持**：class-5 视频帧先走机械归一化（UI 掩码/小节线闭合、帧对齐去重、拼页），再按页走 class-3 管线；当前只验收打上花火**第 1 页**（判据与样本见 `docs/detectors.md`「class-5 播放器截图输入净化」），整曲与其它 class-5 页面尚未承诺。

### 1.2 输出

| 产物 | 位置 | 是否交付 |
|---|---|---|
| `<song>.gp5` | `out/<song>/` | **是，唯一交付物** |
| `ir.json` | `out/<song>/` | 否（内部） |
| `judgements.json` | `out/<song>/` | 否（内部） |
| `calls/*.json` | `out/<song>/calls/` | 否（内部，用于回放与回归） |
| `build/report.json` | `out/<song>/build/` | 否（内部） |
| `events.ndjson` | `out/<song>/` | 否（内部；与 stdout 同格式，供 GUI 回放） |
| `run.log` | `out/<song>/` | 否（内部；stderr 全文） |

### 1.3 运行环境

| 项 | 约束 |
|---|---|
| Python | 3.10+ |
| GPU | **默认使用、自动回落**：有可用 GPU 与加速后端时，纯几何 CV 阶段默认走 GPU；无 GPU/驱动/后端、或显式关闭时静默回落 CPU。两条路径的产物（IR、`.gp5`、中间 JSON）必须一致，业务判据、阈值与成本口径不因设备改变（§1.8） |
| 网络 | 必需（DeepSeek API）；离线时仅 `--provider stub` 可运行 |
| Node.js | 仅用于 alphaTab 审计（`tools/audit.mjs`）；缺失时审计降级为 `skipped` 并在报告里标红 |

### 1.4 依赖（版本必须在 `pyproject.toml` 锁定）

`pillow`、`numpy`、`opencv-python-headless`、`requests`、`pydantic`（schema 以代码为准）、`PyGuitarPro`（LGPL，vendored）、`imagecodecs`（BSD-3，快速 PNG 解码；**必须懒加载**，不得进入 CLI 启动链）、`pytest`（dev）、`tomli`（仅 Python 3.10 读 TOML 用；3.11 起走标准库 `tomllib`）。可选 `perf` extra（只做性能实验，缺包时回落纯 Python，同样必须懒加载）：`numba`（BSD-2）、`scipy`（BSD-3）。

GPU 加速后端只允许放在可选 `gpu` extra（懒加载、不得进入 CLI 启动链、缺包/缺驱动时静默回落 CPU；许可证限 MIT/BSD/Apache-2.0）；具体库与版本在实施时与 `pyproject.toml`、本节和 `AGENTS.md` 红线同时登记（§1.8）。当前登记：`gpu = cupy-cuda12x==14.2.0`（MIT）；无 CUDA Toolkit 的机器用 `gpu-ctk` 变体（`cupy-cuda12x[ctk]`，带 NVRTC/头文件；安装体积约 2.4 GB），`gpu` extra **不得**被默认安装命令包含。

**禁止**引入：`homr`、`oemer`、`Audiveris`、任何 AGPL 依赖；**禁止**引入 `litellm` 之类"假装所有 provider 一样"的通用网关（见 §1.7 的教训）；**禁止**借 GPU 加速引入任何深度模型、模型推理运行时或本地 OMR 引擎——GPU 只用于纯几何 CV（§1.8）。

### 1.5 目录布局（按四层依赖组织）

```
AIAOMR/
├── pyproject.toml
├── src/aiaomr/
│   ├── cli/                   # 唯一入口：参数解析 + 阶段编排（run.py + stage_*.py + route.py + preprocess.py + bridges/context/budget/control/helpers/reporter/reread/crops/geometry_cache）
│   ├── events/                # 事件对象 / NDJSON 输出 / human 渲染（model / emitter / render）
│   │
│   ├── kernel/                # 共享内核：纯数据 + 错误码 + 配置（无 IO、无逻辑）
│   │   ├── ir.py              # IR 数据类（唯一 schema 来源）
│   │   ├── contracts.py       # PageSet / Crop / MeasureTask / MeasureResult / Skeleton
│   │   ├── errors.py
│   │   └── config.py          # configs/*.toml 三层合并与校验（原目录图里的 src/aiaomr/config.py 已并入这里）
│   │
│   ├── providers/             # 【L1 模型接入层】唯一允许发 HTTP 的目录
│   │   ├── base.py            # VisionProvider Protocol + ProviderCapabilities
│   │   ├── registry.py        # name -> factory；未注册启动即报错
│   │   └── deepseek_flash/    # 当前唯一实现
│   │       ├── client.py      # 请求构造、重试分类、错误映射、usage 归一化
│   │       ├── caps.py        # 能力声明（§2.3.2）
│   │       └── README.md      # 接入说明、已知坑、计费口径（必须维护）
│   │
│   ├── measure/               # 【L2 读谱层】模型调用：骨架事实 + 可疑小节复核 + route/correction 决策层
│   │   ├── crop_plan.py       # 裁切规划（1.6 MP；`--resume` 用 crops.json 指纹复用已生成裁片）
│   │   ├── crop_manifest.py   # 裁片指纹清单（crops.json）的读写，与裁切规划分离
│   │   ├── global_facts.py    # 全局事实（拍号/调号/调弦/速度/曲名）的 prompt、请求、严格解析
│   │   ├── structure.py       # 多小节休止结构读（每页 contact sheet，RD-12；CV 读不出时的兜底）
│   │   ├── route.py           # AI 路由请求（特征版、闭集 opId、缓存；L2 唯一调用点之一，§2.12）
│   │   ├── correction.py      # AI 整合/纠错请求（受限 corrections[] schema；L2 唯一调用点之一，§2.12）
│   │   ├── rhythm_review.py   # 节奏复审请求（AD-06..08 实验线，产品主链不调）
│   │   ├── schema.py          # 小节输出 Pydantic（由 kernel 类型派生）
│   │   ├── read.py            # 编排：取裁片 → 调 L1 → L2/L3/L4 校验 → MeasureResult[]
│   │   ├── align.py           # 几何数字块 ↔ 模型音配对（纯函数）
│   │   ├── convert.py         # 模型输出 → 逐小节事实（弦号换算只在这里做一次）
│   │   ├── prompt_registry.py # prompt 模板 → 版本号注册表（§4.2 / §13，版本唯一真相）
│   │   └── prompts/           # 全局事实 / 结构 / 骨架 / 小节读取 prompt（与 provider 无关的公共部分）
│   │
│   ├── score/                 # 【L3 读谱框架层】页 → 系统 → 小节 → IR
│   │   ├── route.py           # 程序路由：操作注册表/零成本页面画像/三态选择（T1，行为等价）
│   │   ├── preprofile.py      # pre-locate 画像与 deskew/lowres 机械操作（I3，§2.13）
│   │   ├── ai_router.py       # AI 路由决策：干净短路、失败回落默认（T5，§2.12）
│   │   ├── finalize_notes.py  # 音符最终化：去重/隔离/全曲 tie 链/双向校验（T2，只跑一次）
│   │   ├── geometry_measures.py     # 几何逐小节读数（R-22/RD-14）与可疑清单
│   │   ├── rhythm_second_opinion.py # 几何节奏读数 + A1 第二意见 + 几何缓存序列化（AD-09）
│   │   ├── locate/            # 定位：系统/小节网格/裁片坐标
│   │   │   ├── preprocess.py  # 两带共用：二值化、横向线 run、墨迹跨度
│   │   │   ├── system.py      # 唯一配对处：五线组 + TAB 组 → System
│   │   │   ├── page.py        # 一页 → PageSet（编排）
│   │   │   ├── compute.py     # GPU 设备探测/静默回落（可选后端懒加载；§1.8）
│   │   │   ├── staff/         # 五线谱侧：lines/heads/accidentals/stems/beams/flags/dots/rests/ties/headers
│   │   │   └── tab/           # TAB 侧：lines/bars/digits/glyphs/glyph_svg/slides
│   │   ├── staff/             # 五线谱音高与小节内节奏证据（pitch/read/duration/rhythm/rhythm_types）
│   │   ├── skeleton/          # 骨架策略（分级/兜底/变化事件；模型访问经 L2）
│   │   ├── verify/            # 不变量 A1–A12 + TAB onset 对账（R-20）
│   │   ├── tab/               # TAB 字形事实与机器值覆盖（read.py 是 facade，facts/apply 放实现）
│   │   └── assemble/          # 反复展开、编号链、IR 组装
│   │
│   ├── writers/               # 【L4 输出格式层】IR → 字节，只依赖 kernel
│   │   ├── base.py            # Writer Protocol: write(ir, path) -> Report
│   │   ├── registry.py        # 可插拔注册
│   │   ├── gp5/               # PyGuitarPro 写出 + validate + roundtrip
│   │   └── audit.py           # alphaTab 审计的外部结果解析
│   │
│   └── eval/                  # 非层：评测、语料门、selftest（尚未接 CLI，见 §2.10）
│
├── tools/                     # 开发工具：audit.mjs（alphaTab 审计）、dump.mjs、code_health.py、review/、corpus/
├── configs/
│   ├── default.toml           # 与 provider 无关的参数
│   ├── thresholds.toml        # 验收阈值（§9.2；尚未接线，见 §2.9 EV-01）
│   └── providers/
│       └── deepseek-flash.toml  # provider 专属参数
├── assets/glyphs/             # TAB 字形 SVG 模板资产（R-14）
├── corpus/                    # 语料真值 .gp5（§9.3）
├── legacy/                    # 已废弃几何读谱层的归档（只作历史参考，不参与构建/测试）
├── scripts/                   # 一次性探针（P0/标定），不属产品路径
├── tests/                     # 单元/契约/端到端 + test_layers.py（LAY-01..08）+ fixtures/
├── out/                       # 运行产物（不入库）
└── docs/

**P2 预留、当前未实现**（原目录图把它们画成了已存在；实现前不要按图找）：
`score/schedule.py`（系统级并行/预算/重试编排）、`score/adjudicate/`（复读与终裁）、
`score/prompts/`（复读/终裁 prompt）、`writers/musicxml/`、`writers/ascii_tab/`、
`providers/deepseek_flash/prompts/`（覆盖层 prompt 差异）、顶层 `fixtures/`（录制响应，实际在
`out/<song>/calls/`）。新增目录仍必须登记到这里（§1.6）。
```

### 1.6 目录说明（每个目录的职责边界）

| 目录 | 层 | 允许放什么 | **禁止**放什么 |
|---|---|---|---|
| `kernel/` | 内核 | 纯数据类、Protocol、错误码、常量、配置加载（只读 `configs/*.toml`，这是 kernel 唯一的文件 IO 例外） | HTTP、网络、图像处理、业务判定、任何厂商字面量 |
| `providers/base.py` + `registry.py` | L1 | Protocol、能力声明、注册表、异常类型 | 具体厂商代码、业务逻辑 |
| `providers/deepseek_flash/` | L1 | 请求构造、能力值、计费、prompt 差异、README | 裁切策略、验算、装配、导出 |
| `measure/` | L2 | 裁切规划、全局事实与小节的**模型访问**（prompt、请求、严格解析）、小节 schema、节奏复审（实验，AD-06..AD-08） | 页/系统级结构、IR 组装、文件写出 |
| `score/locate/` | L3 | 编排（`page.py`）、两带共用的 CV 原语（`preprocess.py`）、配对（`system.py`）、GPU/CPU 设备探测与回落（`compute.py`，纯基础设施） | 任何语义判定、任何 HTTP、把带内部判据写进共用原语、任何业务判据/算子实现 |
| `score/locate/staff/` | L3 | 五线谱带的线组检测（5 条等距线、deg）、音符头几何候选（位置/尺寸/实心空心/模板分）、符干/横梁/符尾/附点/休止的几何与字形类别候选（R-15..R-19） | 认 TAB 线、任何音高/时值/谱号语义（时值只在 `score/staff/duration.py` 换算） |
| `score/staff/` | L3 | 五线谱音高：符头中心 + 谱线 + 谱号 + 调号 → 发声音高候选；逐小节归属；节奏证据：符号类别 → 时值名、逐小节逐拍组装（本地 frozen dataclass，不写 IR、不进报警） | 任何 provider/模型调用、IR 组装、报警判定、CLI/事件 |
| `score/locate/tab/` | L3 | TAB 带的线组检测（4/5/6 线）、小节线与反复记号（R-10）、数字块扫描（不抹弦线，只用线的位置定弦） | 认五线谱符号、任何 provider/模型调用 |
| `score/skeleton/` `score/verify/` `score/adjudicate/` `score/assemble/` | L3 | 骨架策略（分级、兜底、变化事件）、不变量、复读终裁、装配 | **任何 provider/模型调用**（模型访问必须经 L2） |
| `score/schedule.py` | L3 | 并行、预算、重试编排 | 厂商参数 |
| `writers/` | L4 | IR → gp5/musicxml/ascii，validate/roundtrip | 模型调用、裁切、验算 |
| `eval/` | 非层 | 打分、语料门、selftest | 混进产品路径 |
| `configs/default.toml` | — | 与 provider 无关的**可调参数**（§5.1） | 厂商参数、固定常量 |
| `configs/providers/<name>.toml` | — | provider 专属**策略**参数：并发、thinking、max_tokens（§5.1） | 业务阈值、厂商能力值（模型名/重试次数只在 caps.py） |
| 各层 `prompts/`（L2/L3） | L2/L3 | 与 provider 无关的公共约束 | 厂商特定口径 |
| `providers/<name>/prompts/` | L1 | 只写差异，覆盖 base 对应段落 | 复制整份 base |
| `fixtures/<provider>/` | — | 录制好的请求/响应 | 真值、密钥 |
| `corpus/` | — | 真图、真值 `.gp`、合成语料 | 运行产物 |
| `out/<song>/` | — | 运行产物（IR、calls、crops、gp5） | 应入库的东西 |

**落盘硬规则**：新增任何目录，必须在本表登记一行；未登记的目录在 code review 时视为违规。

### 1.7 从外部项目学到的七条（对应本规范的修改）

| 教训 | 来源 | 落到本规范的哪一条 |
|---|---|---|
| 先观测再优化：按阶段量延迟/token/重试，p95 不可解释就是没观测 | [MS Learn: AI App Architecture](https://learn.microsoft.com/en-us/startups/build/ai/ai-app-architecture) | §8.2 每阶段指标落盘 |
| 结构化输出不是"提示词说严点"，而是**四道闸**：请求约束→语法解析→结构校验→业务判定 | [阿里云：结构化结果的校验、重试与降级](https://developer.aliyun.com/article/1754367) | §2.3.1 |
| Schema 必须由代码模型生成，不能手工维护多份 | 同上 | §3.1 + `kernel/ir.py` |
| 重试要按错误类型分类，且**只回传截断的错误摘要**，不回传完整响应 | 同上 | V-06、V-05b |
| `temperature=0` 不保证可复现；要靠 fixture 与幂等，不靠采样参数 | 同上 | §9.4、§8.1 |
| 抽象层的价值在统一路由与预算，代价是掩盖厂商差异、增加调试难度 | [LiteLLM in Production, PyData Berlin 2025](https://berlin.pydata.org/conferences/2025/NUNXEV.html) | §2.3.2 能力显式声明，不做假统一 |
| 确定性预处理 + 专用组件 + **受控**使用生成式模型 + 证据保留 + 可观测 | [Beyond "Everything with a Vision LLM"](https://zenodo.org/records/22706024) | §2.1–§2.3 的分层与 §8 的 calls/crops 留证 |

### 1.8 GPU 加速（默认开启、无 GPU 回落，2026-11-09 用户定）

GPU 只用于**纯几何 CV**（定位、符号几何、TAB 字形扫描等）的加速，**不是**引入深度模型或本地模型推理的入口。

- **默认开启**：启动时自动探测 GPU 与加速后端；可用则默认走 GPU，用户不必加开关。
- **自动回落**：无 GPU、驱动不兼容、后端缺包或初始化失败、显存不足时**静默回落 CPU**；回落只记 warning 与事件，不改退出码、不阻断（硬停止条件仍见 §7）。
- **显式关闭**：必须提供关闭途径（CLI 开关或配置项；实现时登记 §2.10 / §5.1），优先级高于自动探测。
- **产物等价**：同一输入在 GPU 与 CPU 两条路径上的 IR、`.gp5`、中间 JSON 与缓存必须一致（逐字段或 sha 相等）。阈值、排序、并列裁决（argmax/tie）必须确定性；GPU 浮点误差不得改变任何业务判定。四曲 16 artifact sha 是硬门。
- **依赖约束**：见 §1.4 的可选 `gpu` extra；缺包回落 CPU；安装方式必须写进 README。
- **进程模型**：GPU 上下文**不得**在每个 spawn worker 各建一份；加速集中在固定数量的 GPU 进程/单上下文，由实施计划定。
- **实现入口**：设备探测/静默回落 = `score/locate/compute.py::select_device`；GPU 后端适配器只在 `_backend_candidates()` 登记（G3 定案前为空表 → 恒走 CPU，行为与 §1.8 前逐字节一致）。
- **可观测**：实际使用的设备与后端版本必须可查（日志 + 事件/指标；具体字段实现时登记 §8.2 / §10.4）。
- **测试**：默认测试与 CI 必须全程 CPU 跑通（无 GPU 机器全绿）；GPU 路径用 `skipif` 门；有 GPU 时另跑等价门（四曲 16 artifact sha + 全量 pytest）。

---

## 2. 模块与接口

### 2.0 四层依赖模型（本规范的总纲）

代码按**依赖方向**分四层，每层只依赖下一层与 `kernel`。这是"低耦合"的可执行定义——不是口号，是 import 规则。

```
        cli / eval（编排与评测，可依赖全部）
                     │
                  ┌──▼──────────────┐
   L4 输出格式层   │ writers/        │  IR → gp5 / musicxml / ascii_tab
                  └──┬──────────────┘       只依赖 kernel
                     │
                  ┌──▼──────────────┐
   L3 读谱框架层   │ score/          │  页→系统→小节网格、骨架（策略）、调度、验算、终裁、装配
                  └──┬──────────────┘       依赖 L2 + kernel
                     │
                  ┌──▼──────────────┐
   L2 读谱层       │ measure/        │  裁切规划 + 模型调用（全局事实 + 小节）+ schema
                  └──┬──────────────┘       依赖 L1 + kernel
                     │
                  ┌──▼──────────────┐
   L1 模型接入层   │ providers/      │  HTTP、能力声明、重试、计费
                  └──┬──────────────┘       依赖 kernel
                     │
                  ┌──▼──────────────┐
      kernel       │ kernel/         │  纯数据 + 错误码 + Protocol（无 IO/无逻辑）
                  └─────────────────┘
```

#### 三条数据接缝（只传数据，不传对象）

| 接缝 | 生产者 → 消费者 | 契约 |
|---|---|---|
| **S-IF1** `MeasureTask` / `MeasureResult` | L3 → L2 | L3 给"这些小节 + 这张裁片 + 几何提示"，L2 回"逐小节的结构化事实"。**L3 不知道模型是谁** |
| **S-IF2** `IR` | L3 → L4 | IR 是唯一交付契约；writer **禁止**读 `out/` 里的中间产物，只吃 IR |
| **S-IF3** `ProviderCapabilities` | L1 → L2 | L2 的裁切规划**必须**读 caps 取上限，禁止硬编码厂商值 |
| **S-IF4** `HeaderFacts` / `KeyFacts` | L2 → L3 | L2 把"图片里的全局事实"解析成结构化数据；L3 的骨架只决定兜底与事件。**L3 不知道模型是谁** |

#### 依赖规则（评审时逐条核对，CI 自动检查）

| ID | 规则 |
|---|---|
| LAY-01 | `kernel/` **禁止** import 任何其他包（除标准库、pydantic，以及 Python 3.10 上读 TOML 用的 `tomli`） |
| LAY-02 | `providers/` **禁止** import `measure/`、`score/`、`writers/` |
| LAY-03 | `measure/` **禁止** import `score/`、`writers/`；**禁止**直接 `import requests`（必须经 L1） |
| LAY-04 | `score/` **禁止** import `writers/`、`providers/`；**禁止**直接发 HTTP。模型访问只允许在 L2（`measure/`） |
| LAY-05 | `writers/` **禁止** import `score/`、`measure/`、`providers/` |
| LAY-06 | 任何层**禁止** import `eval/` 与 `cli/`（依赖只能向下） |
| LAY-07 | 厂商字面量（`deepseek`、`8192`、`1024`、`0.30` 等）**只允许**出现在 `providers/<name>/`、`configs/providers/`，以及 `configs/default.toml` 的 `provider.name` 一处。默认 provider 名注册在 `providers/registry.py::DEFAULT_PROVIDER`，CLI 只引用常量 |
| LAY-08 | 上述规则由 `tests/test_layers.py` 用 `ast` 静态扫描强制；违反即 CI 失败 |

#### 为什么把"读谱"独立成层

- L2 是**唯一需要调用模型**的层，也是唯一会因换模型而重写的层。把它与"页/系统结构"分开，换模型时 L3 一行不改。
- 小节路径的接口粒度是**小节**（`MeasureResult`），但**传输粒度是系统**（一次调用读整系统 4–8 小节，摊薄固定开销）。这两件事分开：*接口按小节，调用按系统*——是这一层的核心设计。
- **全局事实也走 L2**：拍号/调号/调弦/速度/曲名的视觉读取在 `measure/global_facts.py`，接口是 `HeaderFacts` / `KeyFacts`（S-IF4）；L3 的骨架只做分级、兜底与变化事件（§2.2）。
- 将来接第二个视觉模型时，只需新增 `providers/<name>/` + 在 `configs/providers/` 加一份；L2/L3/L4 不动（V-14 要求出对照表）。

### 2.1 `geometer` —— 定位（L3）

**职责**：把输入图片变成"系统 / 小节网格 / 裁片坐标 / 几何提示"。

**输入**：`list[Path]`，class，config
**输出**：`PageSet`（§3.2）

| ID | 规则 |
|---|---|
| R-01 | 所有读图入口**必须**先 `exif_transpose` |
| R-02 | 系统 = 5 线谱线组 + 下方 TAB 线组配对；**配对只在 `score/locate/system.py`**，两种带的线组检测分别在 `locate/staff/lines.py` 与 `locate/tab/lines.py`。配对条件：纵向间隔 2–20×deg、TAB 线距 > 1.2×谱线距 |
| R-03 | 行/列投影阈值**必须**以 deg（谱线间距）为单位表达，禁止绝对像素常量 |
| R-04 | 系统开头的谱号区若由一对相邻竖线构成（首间隔 < 0.45×中位小节宽），**最左侧那条是系统左框装饰、不是小节线**：不产生"[装饰线, 系统边线]"假盒，第一小节从系统边线（第二条竖线）开始（对齐真图 `headerX0`）；该规则只作用于系统开头这一个间隔；**系统结尾对称**：结尾间隔 < 0.45×中位小节宽时，近邻竖线对（终止双纵线 `|`/`‖`）视为一个边界，外侧竖线是系统右框/终止线外框，去掉并取内线为最后一小节边界（先于多小节休止端头过滤，否则内线会被当噪声丢掉）；中间窄间隔不得因此并掉 |
| R-05 | `margin` 类裁剪**禁止**叠加：谱号区已排除时只允许 ≤20 px pad |
| R-06 | 单图 >64 MP **必须**按系统边界切成多块分别处理，再合并 `PageSet` |
| R-07 | TAB 线数 ∈ {4,5,6}；不属于该集合的系统**必须**报 `E_TAB_STAFF_MISSING` |
| R-08 | 短末行（宽度 < 50% 页宽）**必须**按局部宽度单独定位，不得因全页阈值被丢弃 |
| R-09 | class 5/6：帧对齐**必须**用谱线图案的互相关求位移，禁止用时间戳推 |
| R-10 | 反复记号（`\|:` / `:\|` / `:\|:`）**必须**作为一个边界符号识别，不能把符号内部的竖线间距当成小节：两条竖线间距 ≤ 2×deg 且圆点落在第 2、3 间 → 合为一条边界；系统第一个边界是 `\|:` 时视为谱号区后的装饰、不产生小节（Клетка 曾因此每系统多切 2 个假小节） |
| R-11 | TAB 数字块确定后**必须**检测数字周围的斜线（滑入/滑出）：角度 20°–75°、长度 ≥0.5×弦距、到数字的横向间隙 ≤1.2×弦距；斜线主体落在数字块内部时是数字笔画、不算滑音。判据在 `score/locate/tab/slides.py` |
| R-12 | **音符头候选**用模板扫描（滑动归一化互相关）在五线谱带里找，**禁止**先分割再分类：搜索带 = 五条谱线上下各外拓 2.5 格、左界取 `headerX1`（谱号/调号/拍号区不许当内容；`headerX1` = 第一个真实 `MeasureBox` 左端起、谱号+调号+首系统拍号字形串右缘 + 0.4 格 pad，找不到字形时回退 `headerX0 + clamp(4×deg, 40, 100)`，判据在 `score/locate/staff/headers.py`）、右界取最后一个 `MeasureBox.x1`；基础带之外按"加线感知动态带"补扫：检测谱线外短横加线（`lines.py::find_ledger_lines`），只在每根加线附近的局部条带里用同一套模板/形状/网格/去重口径二次扫描（`heads.py::_ledger_bands`），无加线的系统行为与只有基础带时完全一致；模板由解析几何生成或本页自举，**禁止**依赖外部字体文件与绝对像素偏移；空心字形按刻印实测另设 whole/minim 两族"外椭圆墨 − 内椭圆白"模板（whole 外 1.60–1.72×0.98–1.00 格、孔 0.72×0.76、倾角 −4/0/4°；minim 外 1.26–1.32×0.88–0.92 格、孔 1.02×0.46、倾角 −32/−28/−24°；另含"线从字形中间穿过"的在线变体），新空心族模板分下限 0.65、空心候选测量窗 1.9 格/宽度验收上限 2.1 格，实心模板与实心验收带（0.7–1.6 格）不变；候选必须过尺寸、形状（模板窗口内墨量占比与外接框跨度，用来挡掉谱线/横梁/休止横条）与"线/间"位置校验，只输出位置/尺寸/实心空心/模板分，**不输出音高语义**。**搜索带限制的是候选中心，取模板窗口时不许按带边界裁剪**（加线上的高音符头要靠带外的窗口才量得准）。搜索带之外只有 R-20 的缺口窄窗二次扫描是唯一例外（窗口与去重按 R-20 口径），全局搜索带与 x-NMS 不变。R-20 补充 anchor 窗口内另允许一条宽度例外：候选外接框宽度被贴连的相邻符头撑大时，宽度上界放宽到 3.0 格（位置保留、宽度截回常规验收上界），高度/NCC/形状/线间网格/实心空心/rest-first exclude 均不变；仅 `find_noteheads_in_window(merged_aware=True)` 生效，默认 False。判据在 `score/locate/staff/heads.py` |
| R-13 | **临时记号字形**（升/降/还原号）在符头左侧窗口里找（窗口口径 = SP-05：符头外接框左边缘向左 0.0–1.3 格、y±0.75 格；近端取 0.0 是因为 GP 导出的记号右缘几乎贴着符头，留 0.2 格会把字形切在窗口右边界上——符头/符干自身的墨迹由"墨迹块不与任何符头外接框（外扩 0.1 格）重叠、不贴窗口左右边界"两道守卫排除），用模板扫描/形状分类输出 `kind ∈ {sharp, flat, natural, unknown}` + 模板分 + 外接框；形状认不准必须给 `unknown`，**禁止**猜类别；**禁止**依赖外部字体文件与绝对像素偏移。定位层只输出字形类别，不输出音高/调号语义。判据在 `score/locate/staff/accidentals.py` |
| R-14 | **TAB 机器读优先**（模板分类，模型只做可疑/失败复核）：对 `scan_digits` 的每个数字块切出 1–2 个字形（**局部投票擦线、不做闭运算**：线厚 = 整张裁片线行上暗列纵向连续行程的 20 分位（实测参数，无墨退化 1 px）；每个块只在线行 ±1 行走廊里擦「该像素所在列纵向行程 < 3×线厚」的墨迹，数字自己的竖笔画保留；按弦距尺寸过滤），归一化到固定画布（16×24、σ=0.8）后**直接用仓库内 `assets/glyphs/` 的 SVG 模板分类**（kNN k=5、每类 3 个笔画粗细变体、accept score 0.80 / margin 0.02；资产：`0`–`9`、`X`、括号；GP 导出谱面共用同一刻印字体，单套，不做字体判定；**禁止** TTF/系统字体/任意外部字体文件），弦号由 TAB 线位置定——**这一步不需要模型调用**。模型 `digit` 只在**可疑/失败复核**时使用：模板 abstain、字形数与块不符、块数与真值/几何计数矛盾的小节；传 `reads` 的对账模式保留自举库与 A8/A8b 事实（每类 ≥3 由模型弱种子补足、类 medoid 清理 0.55、分类时排除该块自己的种子），但**不得**把模型 digit 当 TAB 值的主来源。标签为 `0`–`9`，另含 `X`（闷音/哑音字形）：X 与数字**同一条分类链**（同样入库、投票、abstain）；装配时 X 记为 `dead_note`（GP5 note type 3），**只有品数占位（`fret=0`）、没有音高（`pitch=None`）**；认不准必须 abstain，**禁止**猜。**范围**：五线谱上的闷音符头 `X` 暂不处理（当前无样本）；闷音在读音层先按"任意时长的普通音"处理，品数/音高语义留给后续规则。判据在 `score/locate/tab/glyphs.py`；从裁片到事实的中间流程在 `score/tab/read.py`（`reads=None` 为机器读，CLI 只负责打开裁片、调用它、把事实交给验算层，不写业务逻辑） |

| R-15 | **符干候选**用结构法：按页统计符干厚度（横向段长度直方图众数），逐列取最长暗行程（允许 ≤0.10 格小断裂），相邻列合并成一根符干；只输出 `Stem(x/top/bottom/thickness/direction/head_indices)`，不输出时值。**共享符干**：同一根干可以覆盖多个符头（同 x、纵向覆盖），`head_indices` 记全部配到的头（`head_index` 只保留为首个的向后兼容属性）；**长干例外**：末端真的接着符头（|dx| ≤0.85 格、|dy| ≤0.70 格）的干允许超过常规 5.5 格上限、最多 12.0 格（和弦共享干/被横梁拉远的单音符干），没有符头连接的长竖线仍按常规上限拒绝。判据在 `score/locate/staff/stems.py` |
| R-16 | **横梁候选**：去谱线/去符干（抹掉横向段长度 ≤ 符干厚的笔画）后做 3×3 平滑，按宽度、厚度（=像素数/宽度，落在"中位符干厚 × 2.0–4.5"）、平行带（上/下沿斜率差 ≤ `_BEAM_EDGE_SLOPE_TOL`=0.30）过滤，**不按整体斜率过滤**（大跳音程的梁实测斜率 1.17；符尾弯钩的边不平行，靠平行带判据挡掉）；单层兜底要求宽 ≥2×厚（`_BEAM_MIN_ASPECT_RATIO`=2.0，紧凑装饰不是梁），只接 1 根符干的候选整体斜率 >`_BEAM_SINGLE_SLOPE_MAX`=0.50 视为符尾；**不做闭运算**（叠层梁之间的间隙很小，闭运算会把两层粘成一块）。对每个候选分层：**按列方向游程判定——黑带 = 梁层，白带 = 层间证据**。相邻黑带之间的缝必须宽于 `_BEAM_ROW_GAP_DEG` 格、且扣除已知谱线行后仍为白，才算一条白带；合法 N 层要求该白带出现在至少 `_BEAM_WHITE_SUPPORT`（0.30）比例的列里。证据不足的层边界不算分层（降为单层），**不再用整段厚度倍数猜叠层**（本刻印单梁 0.513 格、紧贴双梁 0.55 格，厚度差 <1.5 px；紧贴双梁因此按单层处理，属已知限制）；被擦谱线行造成的缝按已知行集合桥接回同一层。多层时每层厚度必须落在梁厚带里；**单层兜底要求厚度 ≥ 梁厚下限**（过薄的文字/杂线碎片不是梁；上限不卡，扫描件单梁可略超带）。同一层、厚度相近、x 重叠或端点相接的相邻段**合并成整条梁线**。一条梁线覆盖到的每根符干各记一次入射——**长梁不能按相邻符干对重复计数**；只接一端的短段是 beam hook（部分梁），只给那根符干一层。`layer` 从最靠符干自由端数起。只输出 `Beam`，不输出时值。跨谱线碎段合并厚度按两段 **x 并集宽度**计；同 stem 层数一致性守卫——同一 stem 上两段在该 stem x 处的中心线差 ≤ `_BEAM_SAME_LAYER_RATIO`×期望梁厚视为同一层，只记 x 更宽的那段（长段+子段不许叠加成多层）。判据在 `score/locate/staff/beams.py`（对齐 Audiveris BEAMS 的 elementary beams / beam hooks 与"合并成整条梁"的做法） |
| R-17 | **符尾候选**：只在自由端没有横梁入射的符干上找；窗口 = 自由端外侧 1.80 格、朝符干一侧 = **0.90 × 该符干自身长度**（跨刻印：GP8 实测旗长/干长 0.50–0.89，旧对称窗会把 16/32 分的第 2/3 钩切在窗外）、符干右侧 0.05–1.40 格；钩数判据分两步：① 原"按行分组数墨迹段"只作预筛——判 0（横梁残片/四分音符干端）就保持 0；② 判 ≥1 后取**贴着自由端**的最大墨迹团（符头/附点离自由端远，被排除），在团内用"逐行横向墨迹段数 max"与"逐列纵向笔画层数 max（被抹掉的谱线行做桥接；一条笔画至少占 0.056 格、纵向笔画层数至少要有 0.085 格的支持；deg=35.5 时分别等于 2 行 / 3 列，阈值随 deg 缩放）"计数：横向单段且纵向 ≤1 层 = 1 钩，两者取不超过 3 的较大值；墨迹团高 < 宽视为横梁残片给 0；数不出给 `None` 并 abstain，**禁止猜**。只输出 `FlagMark`（除搜索窗 `bbox` 外附带符尾**墨迹**外接框 `ink_bbox`，供 R-18 排除被擦线切断的符尾端头）。判据在 `score/locate/staff/flags.py` |
| R-18 | **附点候选**：候选点必须是原图里的**独立小连通域**（只去谱线行，**不做**符头/结构掩膜；结构墨迹整块是大连通域，天然不当候选）；尺寸/长宽比/填充窄带过滤（面积 0.005–0.30 格²、边长 0.25–0.50 格、长宽比 0.5–2.0、**填充率 ≥0.50**——真点实测 0.80，连音/滑音弧被擦线切断的细弧片填充 ≈0.21，尺寸能骗过前三项）。**左邻校验**（用户规则）：点中心 y ±0.55 格行带内（**休止锚点改按字形外接框纵向范围**——八分休止 1.6 格高，附点画在上端旁边、不居中）向左最近的**合法**墨迹段必须是符头/休止外接框，或**该点所属音符自己的** stem/beam/flag（结构→符头映射）；落在别人的结构、谱线、加线上的一律当假点丢弃。dx 窗口：**点中心到左邻右缘 ≥0.08 格、点左缘到左邻右缘 ≤1.30 格**（左邻是符干/符尾时以结构右缘为基准）；一个墨点只配一个锚点。**第二个点本轮禁用**（语料无双附点样本；恢复条件：第一点实心圆 + 更小 gap/y 差 + 两点间无其它锚点）。断音点画在符头另一侧，不得计入。**符尾端头排除**：候选同时满足（a）与已检出符尾的**墨迹** bbox 外扩 `_DOT_FLAG_CLEAR_DEG`=0.12 格相交、（b）紧贴被擦谱线行 ±1 px（`_DOT_LINE_ROW_PAD_PX`），即判为跨线处被切断的符尾碎片（ND p3 m48 的假附点）；真附点在间里、离谱线行远，即使离符尾墨迹近也保留（gallery bar8 的附点八分）。只输出 `DotMark(anchor, anchor_index, count=1)`。判据在 `score/locate/staff/dots.py` |
| R-19 | **休止字形候选**：只忽略已知谱线行（`staffLines` 中心 ±1 px）后做连通域，按"x 重叠 ≥45%、纵向间隙 ≤0.60 格"合并被谱线切断的碎片；候选生成分两阶段：`find_rests(arr, system, deg)` 只做候选生成与字形分类，**不接收**符头/符干/横梁；跨出五线之外（外扩 0.30 格）、含符干列（连续 ≥3 列长竖直笔画）的块直接丢；**细直斜线**（滑弦/连音斜标：主轴与水平 30–75°、墨迹贴主轴 ≤0.12 格、长 ≥0.9 格）也不是休止。等符头/符干/横梁检出后，由 `settle_rests(marks, heads, stems, beams, deg)` 按类别裁决：`bar` 直接保留（休止条两端竖衬线会被符干检测误判，不做结构否决）；`rect_sits`/`rect_hangs` 先于符头（rest-first：其外接框经 `find_noteheads(..., exclude=)` 屏蔽符头搜索；贴着已检出符干/横梁、外扩 0.30 格相交的仍丢）；`squiggle`/`hook` 与 `unknown` 仍让位给符头（与符头净空 0.70 格内或 bbox 相交则丢），`unknown` 另保留结构否决。输出 `RestMark(kind ∈ {bar, rect_sits, rect_hangs, squiggle, hook, unknown}, hooks, dots)`。`bar`=多小节休止条（贯穿 ≥50% 盒宽的粗横条，含两端竖衬线）；`rect_sits`=下沿贴**中线**（二分休止）、`rect_hangs`=上沿贴**第 4 线**（全休止）——矩形但没贴到该贴的线（多为梁片/碎块）丢掉；`squiggle`=四分休止（含附点四分休止）、`hook`=八/十六/三十二分休止（`hooks`=1/2/3）。明显不是休止的块直接丢；**像休止但认不准必须给 `unknown`（上层 abstain，不许当成"没有休止"）**。判据在 `score/locate/staff/rests.py` |
| R-20 | **TAB onset x 对账**（独立证据，不改符头、不写 IR）：TAB 数字块中心换算成页面 x 后按 x 聚类成 onset（同小节内相邻块 ≤0.35 格；同一 onset 多弦 = 和弦）；系统级 Δx 偏置 = 单弦 onset 与 ±1.5 格内**唯一**符头 1:1 配对差值的中位数（样本 <3 取 0）；对账命中半径 ±0.9 格，期望符头数 = 该 onset 的**不同弦数**；有 anchor 无符头 → `head_missing` 缺口证据（允许按 R-12 同一套模板/形状/网格在窄 x 窗口内二次扫描补回：窗口 x = `onset.x + Δx偏置 ±0.6 格`、y = 谱线上下各 8.5 格（下方在 TAB 顶前截断），ROI 只为模板放得下而按最大模板半宽/半高外扩、候选中心必须落在窗口内；窄窗去重用 (x,y) 双条件（|Δx|、|Δy| ≤0.4 格），补回头与已检出头按 (x,y) 0.05 格合并；见 `heads.py::find_noteheads_in_window` 与 `onset_anchor.py::recover_missing_heads`），无 anchor 的符头允许出现（连音后半/密集段，`head_unanchored`）；**补充 anchor** = 某小节的逐字形 x（`digits.py::scan_digit_glyphs`，仅当该小节逐字形数 > 块覆盖字形数时启用；括号字形按 `_GLYPH_*` 数字字形范围过滤、不许当 anchor）；补充 anchor 只作窗口搜索提示，不进 `reconcile` 主 anchor 证据。**禁止**按 anchor 造音符、补时值或改 IR。判据在 `score/verify/onset_anchor.py` |
| R-21 | **连音线（tie）几何检测**：相邻同音高符头（\|Δy\| ≤0.30 格）、横向间距 0.8–12 格，在符干反侧 0.20–0.70 格基线偏移、弧高 0.15–1.00 格上做二次弧采样（取中间 60% 采样点，邻域半径 0.10 格按 deg 换算像素，不用固定像素窗口），命中 ≥0.65 时后一符头判为连音后半。TAB 上连音后半通常不印数字：几何读数复制上一音（同弦同品、不继承滑弦等起音技巧）并标 `tieFromPrevious=true`，不记可疑；找不到上一音（跨行/跨页断开）记 `tie_without_source` 可疑，不猜音符 `score/locate/staff/ties.py::find_ties` |**已知限制**：同侧水平直线（如 tuplet 括号）在弧高接近 0 时可被浅弧解释，无法仅凭 5×5 采样区分；实际横梁画在符干同侧，依赖 A1/A2 报警兜底。

**禁止**：输出任何音高、时值、谱号、调号等语义结论。

### 2.2 `skeleton` —— 骨架（分级，**不是"六项"**）

**职责**：读全局参数与**中途变化点**。**不读全局总小节数**（总数由小节网格与实际读数推导）；允许用五线谱上方的**印刷小节号链**做局部对账（S-06）。

**输入**：首页裁片 + 每个系统的左侧头部裁片（用于发现中途变化），config
**输出**：`Skeleton`（§3.2）
**模型访问**：prompt、请求、严格解析都在 L2 的 `measure/global_facts.py`（S-IF4）；本节只定义"拿到事实之后"的分级、兜底与变化事件。**2026-11-08 起骨架改为机器（CV）主读**：调号/拍号/多小节休止/印刷小节号由 `score/locate/skeleton.py` + `score/skeleton_cv.py` 用字形模板与印刷号跳变读（T3），只有 CV abstain 的字段（曲名/艺术家/速度/调弦等文本或数字）才走**一次**头部模型调用兜底。

#### 2.2.1 分级（按"读错的后果"排，而不是按"好不好读"排）

| 级 | 项 | 读不出时 | 为什么是这个级 |
|---|---|---|---|
| **P0** | **拍号**（含中途变化） | CV 数字模板读（T3）；读不出用"小节时值众数"推断（≥3 小节），标 `inferred` | 直接决定 A1；错一个小节后面全错 |
| **P0** | **调弦 + 弦数** | 弦数由定位层数 TAB 线；调弦暂由同一次头部模型调用取（干净样本不足，后续 CV 字母模板）；仍由 A5 反解验证 | 决定所有 `string/fret → 音高` |
| **P1** | **调号**（含中途变化） | CV 升降号计数（T3）；读不出默认 C（无升降），标 `defaulted` | **不影响最终音高**（音高由 TAB 反解），但错会让 A2 假警报连片，且 GP5 显示错 |
| **P2** | 初始速度、中途速度变化 | 暂由同一次头部模型调用取（速度数字干净样本不足）；读不出默认 120 | 只影响播放，人改代价最小；**能读则读** |
| **P2** | **多小节休止**（RD-12） | CV 休止条+计数数字+印刷号跳变推导（T3）；CV abstain 回退 contact sheet 结构模型读 | 决定小节展开（AS-01）与读数跳过；错会整体错位 |
| **P3** | 曲名 / 作者 | 头部模型调用取；读不出用文件名 stem / 空 | 人改代价最小 |
| **—** | **谱号** | 固定低音谱号（`clefTranspose=-12`），不读 | 本产品只支持贝斯谱 |
| **—** | ~~总小节数~~ | **不读全局总数**：`measureCount = len(measures)`，由定位层与实际读数推导；印刷号链只作局部对账（S-06） | 没有验证机制（旧项目纯声明）、极易读错、且**没有任何用途**——A7 用印刷小节号链就够了 |

#### 2.2.2 规则

| ID | 规则 |
|---|---|
| S-01 | 骨架**必须**由视觉证据产出：`score/locate/skeleton.py` 的 CV 模板读优先（T3），CV abstain 的字段允许一次头部模型调用兜底；P0–P3 缺项按上表兜底，**禁止**因缺项失败 |
| S-02 | 调弦**必须**再由验算层用 `音高 − 品位` 反解验证（A5） |
| S-03 | 调号**不参与**音高计算，只用于 A2 比对与导出显示 |
| S-04 | 拍号/调号是**事件列表**（`{measure, value}`），不是单值；续行系统不印时**继承**上一值 |
| S-05 | **续行系统不印拍号/调号**（旧项目实测：老人与海、打上花火的中段系统都不印）——"没印"**不等于**"变化"，禁止把缺印当变化 |
| S-06 | **禁止把全局总小节数当独立读数**；总数 = 实际读到条数。允许并优先使用**印刷小节号链**（逐系统/逐页读到的号）作为分段、编号与跨页/跨帧对齐的**局部证据**；号链缺失回退"累加兜底"，冲突只报警不阻断（A7/A9） |
| S-07 | 机器读取覆盖 `timeSignatures`/`keySignatures`/`multiRest`/`printed`/`clef` 后，`skeleton.source` 事件逐字段标 `cv`/`model`；骨架模型调用目标 **6→1**（仅文本/数字字段：曲名/艺术家/速度/调弦）。新增判据登记 `docs/detectors.md`「骨架机器读取」 |

#### 2.2.3 中途换拍号 / 换调号的检测（两道，先读后聚类）

**(a) 直接读**：每个系统左侧若出现拍号/调号记号（且该系统不是续行），CV 数字/升降号模板**必须**读出并生成 `{measure, value}` 事件；CV abstain 时才允许模型兜底（同一次头部调用）。

**(b) 聚类检测**：把"读不准"变成"可发现"。

| 报警 | 触发条件 | 动作 |
|---|---|---|
| **A11** `ts_change_suspected` | 连续 ≥3 个非休止小节的时值都等于 X，且 X ≠ 当前有效拍号 | 把该系统的头部裁片送终裁确认；确认后在该小节插入 TS 事件 |
| **A12** `key_change_suspected` | 从某小节起 A2 连续 ≥3 小节失配，且失配的半音数恒定为 d | 送终裁确认；确认后在该小节插入 KS 事件，并重算该段 `pitchClaim` 期望 |

**为什么必须做**：`Don't Cry` 就有中途换拍（`2/4 → 4/4`），旧项目当时只有全局 `timeSignature`，直接读错（`Don't Cry/blind.report.md:182-191`）。而 A11 不需要"看见"那个记号——小节时值立刻对不上，聚类就能报警。

### 2.3 `providers` —— 模型接入层（L1）

**职责**：`src/aiaomr/providers/` 是**唯一允许发 HTTP 的目录**；其余模块只依赖 `providers.base`。

**当前实现**：`deepseek_flash`（模型 `deepseek-flash` = DeepSeek-V4.1-Flash-1017），**v3 只支持这一个 provider**；其余厂商的实现留空，但接口与能力声明先立好（§2.3.2）。

| ID | 规则 |
|---|---|
| V-01 | 业务代码**禁止**出现模型名、endpoint、`detail` 等厂商字面量；一律经 `provider.name` + `caps` 取 |
| V-02 | 图片**必须**以 base64 data URL 放在 **user** 消息中；禁止放 system/assistant（DeepSeek 会对 system 里的图返回 400） |
| V-03 | 每次请求**必须**使用 JSON 模式（DeepSeek：`response_format={"type":"json_object"}`），且 prompt 必须包含字面量 `json` 与一个示例 |
| V-04 | 单请求图片数 ≤ `caps.max_images_per_request`（DeepSeek 取 14；≥15 张时单边上限从 8192 降到 4096） |
| V-05 | 空内容 / JSON 解析失败 → 按 `caps.retry_empty` 重试（默认 2，退避 1s/3s）；仍失败 → 裁片按小节二分后重试 1 次；仍失败 → 该系统级 `E_VLM_SCHEMA` |
| V-05b | 重试的修复提示**必须**只带**截断到 ≤500 字符**的错误摘要；**禁止**回传上一次完整响应 |
| V-06 | 按错误类型分类重试：`429/5xx/超时` → 退避重试 ≤ `caps.retry_http`（默认 5，优先用 `Retry-After`）；`401/403` → **禁止重试**，立即 `E_VLM_HTTP`；其余 `4xx` → 不重试，`E_VLM_HTTP` |
| V-07 | 并发数 = `min(config.vlm.max_concurrency, caps.max_concurrency)`；默认 16 |
| V-08 | 每次调用**必须**落盘 `calls/<callId>.{req,resp}.json`：`req` 含 `callId`、`promptVersion`、`schemaVersion`、`model`、`payload`；`resp` 含 `usage`、`durationMs`、`retryCount`、`raw`。`promptVersion`/`schemaVersion` 由 L2 在 `VisionRequest` 里**显式传入真实值**（禁止 provider 写死）；`validation`（G2/G3 结果）由 L2 的 `read.call.finished` 事件与 `judgements` 承载，不在 provider 文件里重复 |
| V-09 | 成本**按每 8 小节预算计**：任一次调用（≤8 小节；**含骨架/调号等全局事实调用**）记账后，若"该次调用成本（**人民币·谷价口径**）> `config.budget.cny_per_8measures`"或"累计 > `ceil(measureCount/8) × cny_per_8measures`"则中止并 `E_BUDGET_EXCEEDED` |
| V-10 | `--provider stub` 时**必须**只读 `fixtures/` 或 `calls/`，**禁止**任何网络请求 |
| V-11 | prompt **必须**拆成"稳定前缀 + 可变后缀"：公共约束与示例在前且逐字节稳定，几何/裁片相关在后。目的：命中 provider 的 prompt cache（DeepSeek cache-hit 价格是 cache-miss 的 1/50） |
| V-12 | 能力上限**必须**在运行时取 `min(配置值, caps 值)`，禁止硬编码厂商限制 |
| V-13 | 每个 provider 的 `README.md` **必须**记录：接入日期、模型版本串、计费口径、已踩的坑、与 base prompt 的差异 |
| V-14 | 新增/更换 provider **必须**重跑语料门，并在报告里附新旧对照 |

#### 2.3.1 四道闸（模型输出进入程序之前；G1–G4，区别于依赖层 L1–L4）

模型调用被视为**不完全可靠的外部服务**，输出必须依次通过四道闸，任一闸失败都不得进入 IR：

| 闸 | 做什么 | 失败处理 |
|---|---|---|
| G1 请求约束 | schema 写进 prompt + JSON 模式 + 几何提示（TAB 弦线坐标等） | — |
| G2 语法解析 | 严格 `json.loads`；**禁止**用正则抠 JSON | 重试（V-05） |
| G3 结构校验 | Pydantic 模型校验（字段、枚举、范围、小节号一致） | 带截断错误摘要重试 → 拆小裁片 |
| G4 业务判定 | §6.1 的十条不变量 | 报警 → 复读 → 终裁（**不是**丢弃） |

**Schema 由代码生成**：`kernel/ir.py` 与 `kernel/contracts.py` 里的 Pydantic 模型是唯一来源；prompt 里的字段表与校验用的模型**必须**由同一份代码派生，禁止手写两份。

#### 2.3.2 能力声明（`ProviderCapabilities`）

新增 provider 时**必须**填满下表；缺项启动即失败。目的是**不做假统一**：差异显式暴露，让裁切规划去适配。

| 能力 | DeepSeek V4.1-Flash | 用途 |
|---|---|---|
| `name` / `model` | `deepseek_flash` / `deepseek-flash` | 记录与切换 |
| `supports_vision` | true | 准入检查 |
| `image_token_rule` | `1024 × clamp(P, 0.296MP, 1.69MP) / 1.69MP`，下限 180 | 成本预估、裁片规划 |
| `max_side_px` | 8192（请求内 ≥15 张图时 4096） | 裁片尺寸上限 |
| `max_images_per_request` | 14（保守取值；文档允许 600） | 批量策略 |
| `max_image_bytes` | 32 MiB（inline） | 裁片编码 |
| `supported_formats` | JPEG / PNG / GIF / WebP | 编码选择 |
| `supports_json_mode` | true（**偶发空返回**） | 输出契约 |
| `supports_detail_param` | true（`low` 会降到 512²，**禁止**使用） | 裁片策略 |
| `supports_thinking_toggle` | true（**当前生产默认关**：P0 实测思考在整系统读数上失控，见 `docs/p0-results.md`） | 成本/质量开关 |
| `max_concurrency` | 2500 | 并发上限 |
| `pricing` | **人民币/百万 tokens**：输入 miss 1 元（谷）/2 元（峰）、输入 hit 0.02 元（谷）/0.04 元（峰）、输出 4 元（谷）/8 元（峰） | 成本核算（**一律按谷价归一化**） |
| `peak_hours` | 峰时 = **北京时间**周一至周五 9:00–12:00、14:00–18:00（不含中国法定节假日）；其余全部为空闲（谷时），谷价 = 峰价 1/2 | 成本核算 |
| `retry_empty` / `retry_http` | 2 / 5 | 重试策略 |

**模型名、重试次数、单图上限等厂商能力只在 `caps.py` 声明**；`configs/providers/<name>.toml` 只写 §5.1 的三个策略参数（并发、thinking、max_tokens），不重复能力值。

**新增 provider 的 checklist**（写进 `docs/providers.md`）：

1. `providers/<name>/caps.py` 填满上表；
2. `registry.py` 注册（未注册即启动报错）；
3. 继承 `providers/base.py` 的 `VisionProvider`，实现 `read_system(crop, hints) -> dict`；
4. 若需厂商特殊口径，只在 `prompts/<name>/` 写**差异**，禁止复制 base；
5. 写 `README.md`（V-13）；
6. 用 `fixtures/<name>/` 录制 ≥20 个真实调用；
7. 跑 `eval --provider <name>`，与 deepseek-flash 出对照表（V-14）。

### 2.4 `measure` —— 读谱层（L2）：全局事实 + 小节

**职责**：按 §5 裁切规则生成裁片 → 调 `providers` → 校验 schema → 合并为 `MeasureResult[]`；另外负责**全局事实**（`HeaderFacts` / `KeyFacts`）的模型读取（`global_facts.py`，S-IF4）。**2026-10-26 起重构为几何主判据**：逐小节默认读数由 L3 几何层产出（见 RD-14），本层逐小节模型读取只服务「可疑复核」。**2026-11-08 起**：全局事实改为 CV 主读、模型兜底（§2.2），并新增 AI 决策层两个调用入口 `route.py`/`correction.py`（§2.12）。

**接口粒度 = 小节；传输粒度 = 系统**。L3 只看见"逐小节的事实"，看不见"一次调用读了几小节"。

TAB 数字的**几何扫描**（`locate/tab/digits.py`）属于 L3 的定位/验算证据，不是 L2 读数的替代：它不抹弦线，只用弦线位置定弦号；带括号的品数（`(3)` / `(12)`）标 `tied=True`（括号不计字形数），是否算新弹响由调用方按连音/幽灵音语义决定。数字块确定后，`locate/tab/slides.py` 再检测数字周围的斜线（滑入/滑出），输出 `SlideMark`。这两类几何结果都归 L3；L2 **禁止** import 它们，需要时由 L3 通过 `MeasureTask.hints` 或验算层使用。

| ID | 规则 |
|---|---|
| RD-01 | 裁切单位**必须**是完整系统（五线谱带 + TAB 带） |
| RD-02 | 单系统像素 >1.6 MP 时**必须**按小节边界等分为 k 份，`k = ceil(P / 1.6MP)`，每份 ≤1.6 MP；单系统像素 <1.6 MP 时**必须**上采样到 1.6 MP（P0 实测：0.88 MP 直读只有 5/7 小节对，上采样后 7/7，见 `docs/p0-results.md`） |
| RD-03 | 拆分后第 2..k 份**必须**在左侧拼接同系统的谱号/调号条（宽 40–100 px），并在 prompt 中说明"左侧是引用条" |
| RD-04 | 任何裁片**必须**包含完整谱号区；不含者**禁止**送出 |
| RD-05 | 单次调用请求的小节数 ≤8 |
| RD-06 | 模型输出**必须**同时含 `string`、`fret` 与 `pitch`；缺任一字段即 `E_VLM_SCHEMA` |
| RD-06b | 所有 TAB 的**排版约定**都是"顶线 = 第 1 弦 = 最高音弦"，Guitar Pro 也沿用这个编号；IR 定的是"第 1 弦 = 最低音弦"。所以 L2 收到模型按 TAB 习惯给的 `string` 后**必须换算**成 IR 约定（`ir_string = stringCount - model_string + 1`）。这是必经的编号换算，不是纠正模型的"倒置"。提示词按 TAB 习惯描述并给一个上下不对称的例子；**禁止**假设模型会按 IR 编号输出 |
| RD-07 | 模型返回的小节号必须与请求一致，顺序不符即 `E_VLM_SCHEMA` |
| RD-08 | 对外**只**暴露 `read_systems(tasks: list[MeasureTask]) -> list[MeasureResult]`；**禁止**把 provider 客户端、裁片路径、原始响应泄漏给 L3 |
| RD-09 | 裁切上限**必须**取 `min(config, caps)`；`caps` 缺失即启动失败（V-12） |
| RD-10 | 本层**禁止**判断对错、**禁止**补写任何 beat；它只负责"把像素变成结构化事实并校验形状" |
| RD-11 | 裁片**必须**在谱表外留冗余，单位是 deg：五线谱上下各外拓 **固定 2 格**（`measure/crop_plan.py` 的 `_STAFF_PAD_DEG`）、TAB 上下各外拓 **固定 1 格**（`_TAB_PAD_DEG`）。加线、高把位符头、谱表外的品数都要落在裁片里。这两个值是排版规范，**不是可调参数** |
| RD-12 | **多小节休止必须在骨架阶段判定**：CV 先读休止条+计数数字并用印刷号跳变推导（T3，判据见 `docs/detectors.md`「骨架机器读取」）；CV abstain 时回退 contact sheet 模型读（按页把每个系统的谱表带、每行带谱号引用条、上沿 9 格以包住计数数字拼成 contact sheet，模型返回（页、行、行内显示小节、条数））。两种来源都映射成全局显示小节后存 `Skeleton.multiRest`；score 读小节时**直接跳过**这些显示小节，装配层按 AS-01 展开。**禁止**用"粗横线在中线 / 覆盖率 / TAB 无墨迹"这类像素判据决定哪些小节是休止条 |
| RD-13 | **弦号只许由几何定**：数字落在哪条 TAB 线上由几何扫描（线位置）决定，模型**禁止**输出 `string`；模型只报数字原文与节奏，程序用几何弦号 + 调弦算音高。几何块与模型音按 beat 顺序配对：`tied` 括号块不参与"新弹响"配对，`tieFromPrevious=true` 的音继承前一个音的弦号、不要求有块 |
| RD-14 | **逐小节读数默认由几何层产出**（`score/geometry_measures.py`）：只用几何证据——逐拍节奏（`read_system_rhythm`）+ TAB 机器读数（块弦号 + SVG 字形品数）——生成 `MeasureRead`（逐拍时值/休止、音符弦品、跨小节 tie）。模型逐小节读取**只用于可疑复核**：几何节奏 abstain/拍和错、TAB 字形 abstain、onset 数与发声拍数不一致、拍与 onset 的 x 偏置离群的小节才调模型；复核结果覆盖该小节，其余小节**不调模型**。模型复核失败只报警不阻断（预算超限仍阻断）；失败小节几何又缺音符时记 `unreadable`（装配成休止小节，不补音符）。读数模式由程序按输入类别与几何可疑比例选：类别 **≠3** 或可疑比例 >`MODEL_FALLBACK_RATIO`=0.50 → **整首退回模型逐小节读**（坏输入保底，与旧模型路径同质量）；0 可疑 → 纯几何；其余 → 混合（几何 + 可疑复核）。`read.done`/`judgements.readMode` 记录模式。同一拍内同弦重复音（模型输出错误，GP5 写不进去）后来的丢弃并记 `read.duplicates` 事件；写出前校验也拒绝同拍同弦。几何判不出就记可疑，**不猜**时值/音符。TAB 字形分类跑**两遍自举**：第一遍几何读数当弱种子重分类，两遍不一致的小节只记 `glyph_unstable` warning（不覆盖读数）；装配前仍按 R-14 用机器模板值覆盖（机器读为准） |五线谱连音线由 `find_ties` 检测：TAB 没印数字的连音后半按上一音补齐并标 `tieFromPrevious`（R-21）。几何缓存的键 = 输入 SHA + 拍号 + **版面指纹**（`PageSet` 序列化哈希）；定位结果变了旧几何读数作废，避免按小节号错配。
| RD-15 | **滑弦技巧由几何斜线决定**（R-11 检测 + §3.4 枚举）：`side`/`direction` → `slide_in_from_below`（左+up）、`slide_in_from_above`（左+down）、`slide_out_down`（右+down）、`slide_out_up`（右+up）；写进 `Note.techniques`（写谱时落成 GP5 note effect）。**括号连音块 `(3)` 的括号斜弧不算滑音**（块 `tied=True` 的记号一律排除）；模型不参与 |
| RD-16 | **AI 决策层只允许两个 L2 调用点**：`measure/route.py`（路由）与 `measure/correction.py`（整合/纠错）。两者只接受文本特征/机器事实、**不送图**；严格 `json.loads` + 受限 schema；重试 ≤1；按输入 SHA + 版本缓存；失败抛结构化错误并计入预算；详见 §2.12 |
| RD-17 | **音符最终化只跑一次**：`score/finalize_notes.py::finalize_notes(reads, skeleton, unreadable)` 在 verify 阶段所有覆盖（AD-09/整合纠错/机器值）之后调用，顺序 = dedupe → unreadable 隔离 → 全曲 tie 链接（跨 read）→ tie 双向校验；纯函数无事件，cli 从报告发 `read.duplicates` 与 `finalize.tieBroken` warning；`apply_machine_values` 不再自行断 tie |
| RD-18 | **路由阶段**在 `locate` 之后、`skeleton` 之前（`cli/route.py::stage_route`）：class≠3 或无画像直接 `route.skipped`、不算调用；干净页短路 0 调用；AI 提案失败回落默认管线 + warning；预算超限仍按全局红线阻断。见 §2.12 |

**节奏复审（实验，AD-06..AD-08）**：`measure/rhythm_review.py` 是独立入口，只消费 staff-only 裁片（TAB 带抹白）+ 几何参考节奏；输出只有逐拍时值/附点/休止，**不写回 `MeasureRead`、不参与正式读谱**。是否接线由后续计划决定。

### 2.5 `verify` —— 验算与报警（L3）

**职责**：把 `MeasureResult[]` + `PageSet` + `Skeleton` 合成 IR 草稿，并跑 §6 全部不变量。

| ID | 规则 |
|---|---|
| F-01 | 音高 `pitch` **必须**由 `tuning[string-1] + fret` 计算；模型给的 `pitchClaim` 只用于 A2 比对，**不得**直接进入 IR 的权威字段。**例外**：闷音 `dead_note`（TAB 的 `X`）只有品数占位（`fret=0`）、**没有音高**（`pitch=None`），不参与音高计算与 A2 比对 |
| F-02 | **禁止**任何"差额补齐"式写入：不允许程序自己生成 beat 或休止 |
| F-03 | 每条报警**必须**记录 `{rule, measure, claimed, expected, evidence}` |
| F-04 | 报警**不得**阻止导出（与旧项目 `REFUSING TO BUILD` 的关键差异） |
| F-05 | **整合纠错（AI 决策层）**：候选 = TAB suspects ∪ A8b ∪ A1/A4b ∪ unreadable；AI 只返回 `corrections[]`（七字段闭集，§2.12），采纳前**必须**通过机器不变量（tick 和、TAB 块数+同弦、tie 配对与证据、rest↔notes 互斥、mute 证据、string/fret 范围），不通过整组拒绝并保留原读数；结果写 `judgements.correction = {candidates, adopted, rejected, calls, cached, accepted[], skipped[], error}`；失败只记 warning，**不阻断交付**。`string/fret/mute` 在 `apply_machine_values` 之前生效，**机器值存在时以机器值为准**（TAB 定音），correction 只对机器弃权块真正进入 IR。拒绝原因码：`invalid_beat`/`unknown_measure`/`chord_ambiguous`/`invalid_target`/`tick_sum_mismatch`/`no_tab_evidence`/`pair_mismatch`/`rest_with_notes`/`rest_without_notes`/`tie_no_evidence`/`tie_no_adjacent_source`/`tie_clear_unsupported`/`string_out_of_range`/`fret_out_of_range`/`mute_no_evidence`/`mute_clear_unsupported` |
| F-06 | **诊断顺序**：`check_all` 验算 → AD-09 机器节奏兜底 → 整合纠错 → staff pitch 证据 → 写 `judgements`/`verify.done` → `apply_machine_values` 机器值覆盖 → `finalize_notes`（全曲只一次）→ 装配。顺序变化需成对更新本规范与 `tests/score/verify` |

### 2.6 `adjudicate` —— 终裁（L3）

**职责**：对 A1–A10 报警项发起复读与终裁。

| ID | 规则 |
|---|---|
| AD-01 | 每条报警**必须**按类型选择复读方式：A9（多小节休止条数）→ 用 contact sheet 一次读完；其余 → V2 复读（2–4 小节放大，含 header 条）。复读**必须**盲读：只带报警规则与 claim/expected，**禁止**携带上一次读出的音符列表或整段响应 |
| AD-02 | 两次**独立**读数一致 → 采纳；不一致 → 送终裁，输入为两次结果 + 报警原因 + 两张裁片 |
| AD-03 | 终裁**可以**推翻定位层与读取层的任何结论，但**必须**给出理由与引用坐标 |
| AD-04 | 终裁记录**必须**写入 `judgements[]`，含模型名、prompt 版本、时间 |
| AD-05 | `alarm_resolved` 必须为 1.00：任何报警不得停留在未记录状态 |
| AD-06 | **节奏复审（实验，只审节奏）**：送出的裁片必须是 **staff-only**——把 TAB 带（TAB 顶线上方 `_RHYTHM_REVIEW_TAB_MASK_PAD_DEG` 格起）整片抹白，谱号区、五线谱带、谱表下方的加线/低音音符头保留（**不能**从五线谱末线开始抹，否则会丢拍）；没有 TAB 带的系统整片保留；提示词与输出 schema **禁止**出现任何音高信息（`pitch`/`string`/`fret`/`digit`/`notes`/音名/调弦）；复审是盲读，**禁止**携带第一遍模型读数 |
| AD-07 | **几何参考节奏**：复审提示词可以且必须给出"几何层读出的逐拍节奏（参考）+ 拍号"；参考与五线谱不符时以图为准；参考错、复审改对是允许的，参考对、复审改错要记入误伤 |
| AD-08 | **实验阶段只报告不采纳**：复审结果一律不写 IR、不改 CLI、不发产品事件；"复审 vs 几何/第一遍读数"的差异只进 `out/review/rhythm-review-*.md`，是否接线由后续计划决定 |
| AD-09 | **A1 节奏第二意见（几何兜底）**：在 verify 阶段复读之后执行。模型读数 A1 失败的小节，若几何节奏读数 `status="ok"`、`sumMatches=True`、`abstain=None`，且**模型音符拍数 == 几何非休止拍数**，则采纳几何的逐拍时值/附点/休止结构（模型音符按顺序挂回，**音符集合不动**；拍记 `prov="derived"`）。若音符拍数不一致但 TAB 机器事实可用（该小节每块都判出值）且**块数 == 几何非休止拍数**，则用**几何节奏 + TAB 机器值重建**该小节（`mode="machine"`：音符弦号/品数来自机器读，音高按调弦+品数算，`pitchClaim=None`；重建仍有可疑、拍和仍不符或块值有 abstain 时放弃）。采纳/跳过逐小节写入 `judgements.rhythmSecondOpinion`（`adopted` 含 claimed/expected/after/mode，`skipped` 含原因），采纳后重算报警（被兜底的 A1 离开报警清单，但留痕满足 AD-05）。几何主判据（RD-14）之后它退化为可疑小节的安全网：只对模型复核后仍 A1 失败的小节做几何兜底。几何不自信、音符拍数对不上且机器重建不可用、和仍不符时保留模型读数，报警不阻断。这是图像证据的第二意见，不是补音符、补休止或猜时值。读数按系统把页图裁到谱线带（上下各 8 格、TAB 前截断）后按系统分进程并行；结果按输入 SHA + 拍号缓存到 `out/<song>/rhythm-geometry.json`（重跑/`--resume` 不重复跑 CV）。判据在 `score/rhythm_second_opinion.py` |
| AD-10 | **几何主判据 + 可疑复核的记录**：几何读数拍标 `prov="derived"`；读数模式（geometry/hybrid/model）写入 `read.done` 与 `judgements.readMode`；可疑小节清单与原因写入 `read.done` 事件（`suspicious` 数）并进入 `judgements`；被模型复核覆盖的小节保留原因供追溯。复核采纳模型时模型小节的 A1/A2/A8 等验算照常跑（报警不阻断）；装配前仍按 R-14 用机器模板值覆盖（机器读为准），A8 冲突只作告警、不阻断 |

**为什么盲读**：复读提示里若带上第一次读出的音符，模型很容易顺着自己的答案点头，一致率会虚高，报警等于没查。报警规则本身（哪一小节、哪条规则、claim 与 expected 各是多少）已经足够让模型知道该看什么，不需要把上一次的完整读数再给它一遍。

### 2.7 `assemble` —— 装配（L3）

| ID | 规则 |
|---|---|
| AS-01 | 多小节休止**必须**展开为 N 个空小节，N 来自 A9 的读数（或号链反推，见 AS-05）；N ≤ 0 必须报警 |
| AS-02 | 反复/房子/D.S./Coda **必须**生成演奏顺序表；音符只写一次，禁止物理重复展开 |
| AS-03 | 小节编号以印刷号优先、累加兜底；多小节休止展开 N 用前后号差校验；冲突报警 **A7**（编号链）与 **A9**（休止条数），只记录不阻断；IR 保留 `index`（连续 1..N）与 `printed` 双轨 |
| AS-04 | 只支持单声部；多声部**必须**只保留主声部并在报告中记录丢弃 |
| AS-05 | **印刷号链只作局部证据**：每个号必须过五道闸（位置带/小节线锚定/字形字号/链校验/结构对账，判据见 `docs/detectors.md`「印刷小节号链」）；号链缺失回退累加；`gridUncertain`/原因码写 `printed-chain.json` 与 `printed.chain` 事件，**不写 judgements**（避免干净基线被非语义差异污染） |

### 2.8 `writers` —— 输出格式层（L4）

| ID | 规则 |
|---|---|
| E-01 | 写出**必须**经 `validate → build → verify` 三步，任一步失败 → 对应错误码，不产出文件。`validate` 只判断结构上能否表达，不做音乐正确性判断（节奏对不对是报警的事） |
| E-02 | 弦号只有两处**换算**：IR→GP 只允许在 `writers/gp5/` 一处（IR 1=最低弦 → GP 1=最高弦）；TAB/模型→IR 只允许在 `measure/` 一处（RD-06b） |
| E-03 | `title/artist/album/tabber` **必须**逐字段 `encode(cp936)`，编不进 → `E_BUILD_VALIDATE` |
| E-04 | 中文标题**禁止**依赖 PyGuitarPro 自身往返验证（它测不出编码问题） |
| E-05 | 审计 `tools/audit.mjs` **必须**检查不变量 A（音高恒等式）与 B（小节时值），任一非零即报告失败 |
| E-06 | writer **必须**实现 `Writer` Protocol（`write(ir, path) -> Report`）并注册到 `writers/registry.py`；新增格式不得改 `score/` |
| E-07 | writer **禁止**读取 `out/` 里的中间产物（calls/、crops/、measures/），**只吃 IR** |

### 2.9 `eval` —— 评测（非层）

| ID | 规则 |
|---|---|
| EV-01 | 阈值**必须**在 `configs/thresholds.toml` 中先声明，代码不得内联；读取入口 `kernel/config.py::load_thresholds` |
| EV-02 | 每个指标**必须**带分母 |
| EV-03 | `--selftest` **必须**先证明尺子能测出人为破坏，否则 `HARNESS UNVERIFIED` 并拒绝计分 |
| EV-04 | 参数只从 spec 取，**禁止**从真值取 |

### 2.10 `cli` —— 唯一入口

CLI 是**单命令**契约：安装后执行 `aiaomr run`（等价 `python -m aiaomr`），阶段用 `--until` 控制，
不提供 `ingest`/`locate`/`eval` 等逐阶段子命令（阶段编排仍在 `cli/stage_*.py` 里，供内部与测试直接调用）。
阶段顺序：input → **preprocess（pre-locate 画像/deskew/lowres，§2.13）** → locate → **route（AI 决策层，§2.12；干净页短路）** → skeleton → read → verify → assemble → write → audit。
`eval` 是库（`aiaomr.eval.score`），语料门实现后再决定是否加子命令。

| 全局参数 | 作用 |
|---|---|
| `--input <path>` | 图片或图片目录（必填） |
| `--format human\|ndjson\|auto` | 见 §10.2 |
| `--provider <name>` | 选择 provider；默认取 `providers/registry.py::DEFAULT_PROVIDER` |
| `--until <stage>` | 停在指定阶段之后 |
| `--strict` | 审计未通过时按 `E_AUDIT` 阻断（默认写出并记报警，退出码 0；见 §4.4） |
| `--resume` | 从 `out/<song>/` 缓存继续；等价于直接重跑（幂等键命中即跳过） |
| `--force <stage>` | 重跑该阶段及其下游 |
| `--no-gpu` | 本次运行强制 CPU（优先级最高；等价 `AIAOMR_GPU=0`；无 GPU 时本就静默回落，§1.8） |
| `-v` / `-vv` / `--quiet` | stderr 日志级别 |

**禁止**：`cli/` 里出现任何业务判断（阈值、几何参数、厂商参数）；它只负责解析参数、按序调用各层、把结果转成 §10 的事件流。

### 2.11 `staff` —— 五线谱音高与节奏证据（L3，本版只做"按线定音高"与"小节内节奏"）

**职责**：把五线谱上的音符头变成"这个小节有哪些发声音高"的候选；把符头/符干/横梁/符尾/附点/休止字形变成"这个小节逐拍是什么时值"的候选。它**不是**主读路径：
P1 的音高仍由 TAB（调弦 + 品数）算（F-01）。几何音高已接为 verify 的 A2 独立对账证据
（`judgements.staffPitch`，只读：不写 IR、不发报警、不阻断）；几何节奏更早已接线为逐拍时值来源
（RD-14/AD-09）。接线范围见 SP-07、SP-12。

**输入**：页面灰度图 + `System`（含 `staffLines` 与 `MeasureBox`）+ 生效调号 + `clefTranspose`（音高用）；
同一张灰度图 + `System` + 生效拍号列表（节奏只用来否决拍和，SP-11）。
**输出**：`list[MeasurePitchSet]`（逐小节；每个音符带 `measure/x/y/step/pitch/filled/evidence`）；
`list[MeasureNoteSet]` / `list[MeasureRhythm]`（本地 frozen dataclass，逐小节音符时值与逐拍序列）。

| ID | 规则 |
|---|---|
| SP-01 | 音高**只许**由几何算：符头中心 y + 五条谱线 + 谱号 + 调号。**禁止**用 TAB 读数、模型读数或真值反推音高 |
| SP-02 | 线/间的一步 = 谱线间距的一半（`deg/2`）。符头中心按最近的线/间位置取整，偏差 > 0.25 半格即 abstain（不猜）。五条谱线位置取 `System.staffLines` |
| SP-03 | 低音谱号（F 谱号）固定：最下线 = 书写音高 G2（MIDI 43）。书写音高按调号的升降应用到音名，再 `sounding = written + clefTranspose`（GP 贝斯惯例 −12，见 §3.2）。提示词同口径（`system` prompt p1 起）：模型报 `pitch` 时按**发声音高**报（= 书写音高 − 12），`measure/read.py::build_suffix` 与 `measure/prompts/system.md` 必须一致，`tests/measure/test_read.py` 钉住 |
| SP-04 | 调号取 `keySignatures` 事件列表中该小节生效的值（§3.1 不变量）；`CMajor`/`CMinor` 无升降；未知调名 → 该小节所有音 abstain 并记原因 |
| SP-05 | 临时记号按 R-13 的字形识别结果应用：`sharp` → 该音取**自然音名 +1 半音**（覆盖调号）、`flat` → −1、`natural` → 0（抵消调号）；识别成功时 `evidence` 记 `accidental_sharp` / `accidental_flat` / `accidental_natural`（同小节延续的音加 `_carried` 后缀）。`unknown` 或"窗口里有字形但没识别出来" → 该音 abstain（`evidence=accidental_unrecognized`），**禁止**按调号硬算。临时记号在**本小节内**对其后同音名、同八度的音继续生效，换小节清空；跨小节与双声部不在本版范围。窗口：符头外接框左边缘向左 0.0–1.3 格、y±0.75 格；谱线整行按横线跳过 |
| SP-06 | 音符头几何（R-12）只交候选；音高换算在 `score/staff/pitch.py`，小节归属在 `score/staff/read.py`。`locate/` 里**禁止**出现音高/时值/谱号语义；临时记号的类别（R-13）是字形类别，不是音高 |
| SP-07 | 音高已接线为 verify 的 A2 独立对账证据：只对 A2 报警小节的系统跑几何音高，比较"五线谱发声音高集合"与"调弦+品数反推集合"，结果写 `judgements.staffPitch`（`{checked, agree, disagree, details[]}`）；**不写 IR、不发报警、不阻断**（几何 CV 异常只记 `error`）。验收数字仍只有单页（见 `docs/staff-pitch.md`），多页样本扩验前不得用它采纳/消警 |
| SP-08 | abstain **必须**带原因；漏检的符头不补、不猜。真图样本放 `tests/fixtures/staff/`（NIGHT DANCER 第 1 页系统 1-5：5 系统 / 15 盒 / 51 音，真值来自 `corpus/truth/NIGHT DANCER.gp5`），测试离线回放 |
| SP-09 | 时值**只许**由几何符号判：符头实心/空心、符干有无、入射横梁层数、符尾钩数、附点个数、休止字形类别。**禁止**用横向间距/拍格反推时值或 onset，**禁止**用模型读数或真值反推 |
| SP-10 | 每根符干的横梁条数 = **入射横梁段条数**，不是"两根符干之间的行数"；有梁入射的符干不数符尾；横梁与符尾同时非零判 `beam_flag_conflict`。**横梁层数与符尾钩数是同一个"短音符层级信号"，时值映射按两者相加**（主流实现 oemer 在 rhythm 步也把 beams/flags 合并计数）。**共享符干**：每个头取同一 `stem_index` 的横梁/符尾证据；多头符干的符尾窗口必须裁剪到"自由端 → 最近的自带头"之间再数钩（长窗口跨过和弦中间的头会把头团误当符尾） |
| SP-11 | 判不准就 abstain，必须带原因（`head_fill_unknown` / `stem_missing` / `beam_flag_conflict` / `levels_gt_3` / `flag_unknown` / `rest_unknown` / `multi_rest` / `no_symbols`）；附点检测不产生"不确定"状态（墨点要么配上唯一锚点、要么丢掉），因此没有 `dot_unknown`；**`status` 只表示符号判定**（ok/partial/unknown），**小节和的判定单独用 `sumMatches` + `sumReason`**（complete / underfilled / overfilled / multi_rest / no_symbols / no_time_signature / symbols_unknown）。`sumMatches=false` 只记录、不判错、**不调整时值、不补休止**：弱起、与弱起互补的末小节、跨系统切分的小节、漏读/排版错在图形上可能同形，本层不猜是哪一种 |
| SP-12 | 本版输出 `list[MeasureNoteSet]` 与 `list[MeasureRhythm]`，都是本地 frozen dataclass，不进 `kernel/`；不写 IR、不发报警、不改 CLI/事件，只被测试与审核工具消费（节奏作为逐拍时值来源经 RD-14/AD-09 在 `score/` 内消费；音高对账接线口径见 SP-07） |
| SP-13 | 验收：NIGHT DANCER p1 系统 1-5、15 盒（13 单小节 + 2 多小节休止）、73 拍（51 音符拍 + 22 休止拍）；门见计划 Task 6/8；真值必须 `tools/dump.mjs` 现导并校验每小节 tick 和 == 拍号；fixtures 冻结样本，测试离线回放 |

### 2.12 AI 权限边界（route / correction，2026-11-08）

**背景**：AI 的空间感不可靠，读谱（定位、节奏、弦品、音高、骨架符号）尽量由机器决定；AI 只做两件事——① 干扰大/复杂输入下**路由**到不同机械管线；② 干净输入下对机器候选做**信息整合与符号改正**。AI 不"读"音符。

| ID | 规则 |
|---|---|
| AI-01 | AI 调用只允许两类输出：`route`（闭集操作 ID + 参数 + 置信度 + 理由，schema 见 `measure/route.py`）与 `correction`（`{measure, beat, field, value, reason}`，`field ∈ {duration, dots, rest, string, fret, tieFromPrevious, mute}`，schema 见 `measure/correction.py`）。**禁止**输出音符表、拍序列、坐标、整段读数 |
| AI-02 | 两类 prompt 与"读谱"prompt（`system.md` 等）**物理隔离**、版本独立（`route-2`、`correction-2`），登记在 `measure/prompt_registry.py`；`route.md`/`correction.md` 里不得混入读谱任务 |
| AI-03 | 路由输入只给**零成本页面画像特征**（`PageProfile`：分辨率/倾斜/彩色比例/噪点/模糊/线组置信度）与全局约束；干净页（阈值见 `docs/detectors.md`「路由与 AI 决策层判据」）**短路 0 调用**。**不把整页图发给模型；缩略图例外未批准** |
| AI-04 | 纠错输入只给机器事实（逐拍几何节奏、TAB 块候选/分数/abstain、tie、A1/A4b claim/expected、全局约束），**禁止**携带第一次读数（盲读独立性）；`images=()`，不读图 |
| AI-05 | **失败即默认**：无 key、超时、schema 非法、低置信 → 回落保守默认管线并记 warning，不阻断（预算超限除外）。结果是"更笨但可复现的机械管线"，不是"没有结果" |
| AI-06 | **确定性**：按输入 SHA + 版本缓存；同一输入重跑命中缓存、事件与产物一致；不依赖采样参数（§9.4） |
| AI-07 | **采纳必须有机器依据**：correction 必须通过 F-05 的机器不变量；route 的 opId 必须是 `OperationRegistry` 闭集成员，非法 opId 一律回落默认路由 |
| AI-08 | **文本字段例外**：曲名/艺术家允许 AI 读（非空间读谱）或文件名兜底；除此之外 AI 不产出任何读谱结果 |
| AI-09 | **交付**：AI 决策与纠错只影响"怎么走/改哪个符号"，不阻断成品交付（§7 交付策略）；事件 `route.skipped`/`route.proposed`/`route.decided`/`reread.*` 记录全部决策供审计 |

---

### 2.13 pre-locate 预处理与机械操作（deskew / lowres，2026-11-08）

**职责**：在 `locate` 之前用**零成本画像**判断"这张图是否先要摆正/放大"，只做两个机械变换；脏输入不阻断，干净页必须 no-op。它**不是**读谱、不调模型、不新增识别能力。

| ID | 规则 |
|---|---|
| PP-01 | `PreProfile` 在长边 ≤1600 的缩略图上量（分辨率/倾斜/彩色比例/噪点/模糊，约 0.36s/页），不依赖 `PageSet`；blur/noise 为缩略图口径，事件里注明 |
| PP-02 | `normalize.deskew`：`\|skew\| > 1.0°` 才旋转（`rotate(−skew, BICUBIC, expand=True, 白底)`）；角度用"连通域碎片 fitLine 中位 + line_runs 质量精化（±0.12°/0.01°）"估计，确定性可复现；干净页估计严格 0 → 不触发 |
| PP-03 | `normalize.lowres`：整页级图（高度 ≥800px）且 `MP < 1.6` 时 LANCZOS 上采样到 1.6MP；**上采样不能恢复 20% 下采样糊掉的谱线**（实测可定位下限 ≥3.1MP、≤2.2MP 不可），仅作为接口与尽力补救 |
| PP-04 | 预处理在 `input` 之后、`locate` 之前（`cli/preprocess.py::stage_preprocess`，`--until` 阶段名 `preprocess`）；只对触发页写 `<out>/preprocess/pageNN_preprocessed.png` 并改 `ctx.pages` 路径，`pageset` 坐标天然是处理后图像；`preprocess.json` 记版本/源 sha/逐页 op/角度/尺寸，`--resume` 跳过 |
| PP-05 | 失败只发 `preprocess.failed`（warn）、保留原图继续，不阻断；干净页**不发事件、不改像素、不产生新文件**（四曲 16 artifact sha 必须全等）。两个 opId 登记在 `OperationRegistry.preprocess_ops()`，**不属于**读管线闭集（AI 路由不能选它们） |

---

## 3. 数据结构

### 3.1 IR（`ir.json`，`version: "3.0"`）

```jsonc
{
  "version": "3.0",
  "meta": {
    "provider": "deepseek_flash",
    "model": "deepseek-flash",
    "promptVersion": "p0",
    "schemaVersion": "3.0",
    "generatedAt": "2026-10-17T23:40:00Z"
  },
  "source": { "class": 3, "kind": "image", "files": ["…"], "inputSha256": "…" },
  "score": {
    "title": "", "artist": "", "tabber": "",
    "tuning": [28, 33, 38, 43],                    // MIDI，低→高，长度 = stringCount
    "stringCount": 4,
    "timeSignatures": [{ "measure": 1, "beats": 4, "beatType": 4 },
                       { "measure": 29, "beats": 2, "beatType": 4 }],   // 中途换拍是事件列表
    "keySignatures": [{ "measure": 1, "key": "BMajor" },
                      { "measure": 45, "key": "EMajor" }],             // 中途换调也是事件列表
    "tempos": [{ "measure": 1, "bpm": 96 }],                           // 能读则读；读不到就用默认 120
    "clefTranspose": -12,
    "fretCount": 24,
    "measureCount": 107                            // 计算字段：len(measures)，不读取
  },
  "skeletonProvenance": {                          // 每项的来源，便于排障
    "timeSignatures": "read|inferred|defaulted",
    "tuning": "read|derived",
    "keySignatures": "read|defaulted",
    "tempos": "read|defaulted",
    "title": "read|filename",
    "artist": "read|empty"
  },
  "measures": [{
    "index": 1,
    "printed": 1,                                  // 可为 null
    "rest": true,
    "multiRest": 2,                                // 展开前的条数；普通小节为 1
    "beats": [{
      "duration": "eighth",                        // whole|half|quarter|eighth|16th|32nd
      "dots": 0,                                   // 0|1|2（2 需要 emit 扩展，见 §4.3）
      "rest": false,
      "notes": [{
        "string": 1, "fret": 6, "tie": false,
        "tieFromPrevious": false,                  // 无印刷数字的音头必须为 true（A4b）
        "digit": { "value": "6", "glyphs": 1, "bound": true },  // 印刷数字绑定；无数字时省略
        "techniques": ["slide_in_from_below"],       // 枚举见 §3.4
        "pitch": 43,                               // 权威值：由 tuning[string-1]+fret 计算
        "pitchClaim": 43                           // 模型从五线谱读到的 MIDI，仅用于 A2 比对
      }],
      "prov": "read",                              // read | derived（derived 仅允许来自模型明示）
      "evidence": { "system": 1, "crop": [0, 0, 100, 100], "call": "c0007" }
    }]
  }],
  "structure": {
    "repeats": [{ "start": 1, "end": 8, "times": 2 }],
    "endings": [{ "measure": 8, "number": 1 }],
    "jumps": [{ "type": "dc", "measure": 12 }],
    "sections": [{ "measure": 17, "label": "Chorus" }]
  },
  "judgements": [{
    "id": "j001", "measure": 12, "rule": "bar_duration",
    "claimed": 4320, "expected": 3840, "final": 3840,
    "reason": "…", "model": "deepseek-flash", "promptVersion": "p0",
    "crops": ["…"], "ts": "…"
  }],
  "build": { "gp5": "…", "roundtrip": "OK",
             "audit": { "pitchMismatch": 0, "barErrors": 0, "failed": false } }
}
```

**不变量**：

- `len(score.tuning) == score.stringCount`
- `tuning` 严格递增
- `measures[].index` 从 1 连续递增
- `measureCount == len(measures)`（**计算字段，不读取**）
- 每个非 rest 小节的 `beats` 时值之和 == **该小节生效的**拍号（取 `timeSignatures` 中 `measure ≤ index` 的最后一项）
- `timeSignatures` / `keySignatures` / `tempos` 的 `measure` 严格递增，且每条都是"从该小节起生效"
- `beats[].notes[].string ∈ 1..stringCount`，`fret ∈ 0..fretCount`

### 3.2 中间结构（`kernel/contracts.py`）

| 类型 | 字段 |
|---|---|
| `PageSet` | `pages: list[Page]`、`class`、`degGlobal` |
| `Page` | `path`、`width`、`height`、`deg`、`systems: list[System]` |
| `System` | `id`、`page`、`y0/y1`（五线谱首末线）、`staffLines`（五条谱线的 y，自上而下，页面像素）、`tabY0/tabY1`、`tabLines: list[float]`、`measures: list[MeasureBox]`、`headerX0/x1`（谱号区） |
| `MeasureBox` | `index`、`printed`、`x0/x1`、`width` |
| `Crop` | `path`、`box=[l,t,r,b]`、`kind`（system / reread / sheet）、`px`、`deg`、**`has_clef: bool`**（不含谱号区的裁片禁止送出，RD-04） |
| `MeasureTask` | `system`、`measures: list[MeasureBox]`、`crop`、`hints`、`callId` |
| `MeasureRead` | `index`、`beats`、`unreadable` |
| `MeasureResult` | `callId`、`reads: list[MeasureRead]`、`usage`（可选，原始用量）、`errorCode`（可选，系统级失败时记录） |
| `RhythmReviewBeat` | `duration: Duration`、`dots: int (0-2)`、`rest: bool` |
| `RhythmReviewMeasure` | `index`、`beats: list[RhythmReviewBeat]`、`unreadable: bool`（默认 false） |
| `RhythmReviewResult` | `callId`、`reviews: list[RhythmReviewMeasure]`、`usage`（可选）、`errorCode`（可选） |
| `Skeleton` | `timeSignatures`、`keySignatures`、`tempos`、`tuning`、`stringCount`、`title`、`artist`、`provenance`、`clefTranspose`（低音谱号固定 −12）、`fretCount`（默认 24） |
| `Judgement` | 见 IR |

### 3.3 错误码

下表退出码仅用于**阶段级/全局级**失败；系统级失败（单个系统切不开、单次调用失败）按 §7 记录并继续，不设退出码。

| 码 | 含义 | 级别 | 退出码 |
|---|---|---|---|
| `E_INPUT_UNREADABLE` | 图片无法解码 / >64 MP 且无法切片 | 阶段 | 1 |
| `E_NO_SYSTEM` | 未找到任何合格系统 | 阶段 | 1 |
| `E_TAB_STAFF_MISSING` | 系统 TAB 线数 ∉ {4,5,6} | **系统** | — |
| `E_SKELETON_UNREAD` | 连骨架裁片都做不出来（无法定位页眉区）；**字段缺失不触发本错误** | 阶段 | 1 |
| `E_VLM_HTTP` | API 4xx/网络错误（持续失败） | 全局 | 2 |
| `E_VLM_EMPTY` | 重试后仍空返回 | **系统** | — |
| `E_VLM_SCHEMA` | JSON 结构不符（重试+拆分后仍不符） | **系统** | — |
| `E_BUDGET_EXCEEDED` | 单首成本超限 | 全局 | 3 |
| `E_BUILD_VALIDATE` | 写出前校验失败 | 阶段 | 2 |
| `E_BUILD_ROUNDTRIP` | 写出后重解析不一致 | 阶段 | 2 |
| `E_AUDIT` | alphaTab 审计不变量被违反 | 阶段 | 2 |

### 3.4 技巧枚举（按 GP5 能表达的能力分组）

GP5 的"技巧"分四类能力，**不是一堆平级标签**：音符效果（note effect）、拍效果（beat effect，每拍只能一个值）、音符类型（note type）、以及 GP5 根本表达不了的。枚举必须按这四类组织，否则导出时会静默丢信息。

#### A. 音符级（note effect）——每音符独立，可精确映射

| 枚举值 | 谱面常见写法（贝斯 TAB） | GP5 映射 |
|---|---|---|
| `slide_in_from_below` | `2/4`（斜杠在数字前） | slide，intoFromBelow |
| `slide_in_from_above` | `4\2` | slide，intoFromAbove |
| `slide_out_down` | `2\`（斜杠在后） | slide，shiftSlide 下 |
| `slide_out_up` | `2/` | slide，shiftSlide 上 |
| `hammer` | `2h4` | note effect hammer/pull（击） |
| `pull` | `4p2` | note effect hammer/pull（勾） |
| `bend` | `b`、`^`、`full` | note effect bend（需要高度，读不到则记 `bend_unknown`） |
| `vibrato` | `~` | note effect vibrato |
| `trill` | `tr` | note effect trill |
| `grace` | 小音符 | note effect grace |
| `staccato` | 数字上方/下方的小点 | note effect staccato |
| `palm_mute` | `P.M.` / `PM` | note effect palm mute |
| `let_ring` | `let ring` | note effect let ring |
| `harmonic_natural` | `<>` / `Harm.` | note effect harmonic（natural） |
| `harmonic_artificial` | `A.H.` | note effect harmonic（artificial，需记基音） |
| `harmonic_pinch` | `P.H.` / `S.H.` | note effect harmonic（pinch/tap） |
| `ghost` | `(5)` 括号 | note effect ghost |
| `accent` | `>` | note effect accent |
| `heavy_accent` | `^` 在数字上方 | note effect heavy accent |
| `tremolo_picking` | 数字上的斜线组 | note effect tremolo |

#### B. 拍级（beat effect）——**每拍只能一个值**

| 枚举值 | 谱面常见写法 | GP5 映射 | 约束 |
|---|---|---|---|
| `slap` | `S` / `T`（拇指） | beat string effect = slapping | 一拍内与 `pop` 互斥 |
| `pop` | `P`（勾弦） | beat string effect = popping | 与 `pull` 的 `p` 区分：大写且独立标注才是 pop |
| `tap` | `T` / `tapping` | beat string effect = tapping | 与 `slap` 的拇指标记易混 |

**冲突规则**：一拍内若同时出现 `slap` 与 `pop`，**必须**拆成两拍（时值允许时）；拆不开则保留优先级 `slap > pop > tap`，把另一个写入 `judgements[]` 的 `droppedTechniques` 字段。**禁止**静默丢弃。

#### C. 音符类型（不是 effect）

| 枚举值 | 谱面写法 | GP5 映射 |
|---|---|---|
| `dead_note` | 数字位写 `x`，或 `X` | note type 3（dead/muted），**不是** ghost |

#### D. 记录但不映射（GP5 表达不了，写进 IR 供将来 `.gp`/GPX 使用）

`wide_vibrato`、`fret_hand_mute`、`pickstroke`、`tremolo_bar`、`pick_scrape`、`thumbing`、`continuous_dynamics`、`microtone`。

#### E. 不在枚举内的一律

丢弃并计入 `unknown_techniques`，**同时**把该裁剪片写入 `judgements[]`（便于事后补枚举）。

**可读性提示**：A 组里 `bend` 的高度、`harmonic` 的人工/自然区分、`grace` 的时值，在低 deg 裁片上是首批读不出来的项——读不出时**必须**标 `unreadable`，不得猜。

---

## 4. 外部契约

### 4.1 Provider 调用（当前唯一实现：DeepSeek V4.1-Flash）

本节描述 **`deepseek_flash`** 的具体口径；其他 provider 的同类口径写在自己的 `providers/<name>/README.md`，业务层不得直接引用。

| 项 | 值 |
|---|---|
| Endpoint | `https://api.deepseek.com/chat/completions`（OpenAI 兼容） |
| 模型 | `deepseek-flash`（= DeepSeek-V4.1-Flash-1017；旧名 `deepseek-v4-flash` / `deepseek-v4-flash-vision-exp` 仍被接受） |
| 认证 | `Authorization: Bearer $DEEPSEEK_API_KEY`；**禁止**写入仓库、日志、fixture |
| 图片 | `{"type":"image_url","image_url":{"url":"data:image/png;base64,…","detail":"original"}}` |
| 文本 | `{"type":"text","text":"…"}`，**不得**出现 `data:` 之外的 URL |
| 参数白名单 | 只允许 `model / messages / response_format / max_tokens / thinking`；**禁止**传未在文档列出的字段 |
| 预算 | 从响应 `usage` 累计；离线估算用 `1024 × clamp(P, 0.296MP, 1.69MP)/1.69MP`，下限 180 |
| prompt cache | 稳定前缀逐字节不变可命中 cache-hit 价（**谷价 0.02 元/1M，是 miss 的 1/50**）；**这是 V-11 存在的原因** |
| 输出长度 | `max_tokens` 必须显式设置，按"小节数 × 预算 + 余量"估；禁止依赖默认值 |

### 4.2 Prompt 模板（归属各层的 `prompts/`）

**谁拥有 prompt**：任务属于哪一层，prompt 就放哪一层，避免"一个顶层 prompts/ 目录变成第二个业务逻辑库"。

| 模板 | 归属层 | 路径 |
|---|---|---|
| 小节读取 | L2 | `measure/prompts/system.md` |
| 多小节休止结构 | L2 | `measure/prompts/structure.md`（CV abstain 时的兜底） |
| 骨架（文本/数字兜底） | L2 | `measure/prompts/skeleton.md`（T3 起骨架 CV 主读，这里只兜底曲名/艺术家/速度/调弦；模型访问点在 L2 `measure/global_facts.py`，L3 只消费 `HeaderFacts`/`KeyFacts`） |
| 调号窄问题 | L2 | `measure/prompts/keysig.md`（CV abstain 时的兜底） |
| 节奏复审（实验） | L2 | `measure/prompts/rhythm_review.md` |
| 路由（AI 决策层） | L2 | `measure/prompts/route.md`（route-2：特征版输入、闭集 opId、置信度/理由；与读谱 prompt 物理隔离，§2.12） |
| 整合/纠错（AI 决策层） | L2 | `measure/prompts/correction.md`（correction-2：只给机器事实、受限 `corrections[]`（含 `mute`）、不送图，§2.12） |
| 复读（旧逐小节读图，已停用） | L3 | `score/prompts/reread.md`（P2 预留；`cli/reread.py` 旧盲读函数保留未接线，复读职责由整合/纠错替代） |
| 终裁 | L3 | `score/prompts/adjudicate.md`（P2 预留，未实现） |
| 厂商差异 | L1 | `providers/<name>/prompts/*.md`（**只写差异**，按同名文件覆盖对应段落） |

合并规则：`base（层内）` → `provider 覆盖` → 运行时变量注入。覆盖内容**必须**在 provider README 里列清楚（V-13）。

版本号唯一登记处是 `measure/prompt_registry.py::PROMPT_VERSIONS`：各 `load_*` 从注册表取版本再替换
`{{promptVersion}}`，调用落盘（V-08）与 IR `Meta.promptVersion` 也用同一注册表；`prompts/` 下新增模板
必须登记，否则 `tests/measure/test_prompts.py` 会红。

**所有模板必须包含**：

1. 字面量 `json` 与一个输出示例；
2. 输出 schema 的完整字段表；
3. 明确"看不清就写 `unreadable: true`，**禁止**猜测或补全"（骨架/调号/结构这类全局事实模板没有逐小节
   概念，用"没读到给 `null` / 不返回该条"的等价约定，且必须在前缀里写明）；
4. 明确"**不要**输出音高之外的推理过程，不要输出 IR，不要写文件"；
5. 版本号占位符 `{{promptVersion}}`，随请求落盘；
6. **稳定前缀**：第 1–5 项与示例必须放在最前且逐字节稳定，运行时变量只允许出现在其后（V-11）。

**AI 决策层模板（`route.md` / `correction.md`）额外要求**：只给零成本画像特征或机器事实，输出闭集 `route` 或受限 `corrections[]`；**禁止**包含读谱任务、**禁止**要求输出音符表/拍序列/坐标；请求 `images=()`（不送图）；失败/非法一律由 L3 回落默认管线（§2.12）。

**`system.md` 必须额外注入**（运行时可变量，全部放后缀，V-11）：

- 要读的小节号（IR 连续小节号；多小节休止的显示小节不进读取窗口）；
- 拍号、调号、调弦（每根弦的 MIDI 与音名）、`stringCount`；
- 弦号由几何/程序决定，模型**不要输出** `string`（RD-13）；`pitch` 只作对账，口径见 SP-03
  （低音谱号书写音高比发声音高高一个八度）；
- 有几何证据时注入每个小节的数字块数 claim/expected（`expectedBlockCount`，复读也用它做盲读对账）；
- 若为拆分裁片，注明"左边那条窄条是谱号/调号引用，不属于本段内容"（RD-03）。

**`reread.md` 必须额外注入**（旧逐小节复读，已停用；保留给历史对照）：原报警规则、claim/expected。**禁止**携带上一次读出的音符列表或整段响应——复读必须是盲读。当前生产路径的复读职责由 §2.12 的 `correction.md` 承担（只给机器候选与证据，不含第一次读数）。

**`adjudicate.md` 必须额外注入**：两次读数、两张裁片的来源说明、裁定要求（给出最终值 + 理由 + 引用坐标）。

**`rhythm_review.md` 必须额外注入**：小节号、拍号、几何层读出的逐拍参考节奏（明确"参考可能有错，以图为准"）；**禁止**注入任何音高信息（TAB 数字/弦号/品数/音名/调弦）、第一遍模型读数（AD-06/AD-07）。

**禁止**在 prompt 中出现：真值、`truth.gp` 内容、任何评测指标。

### 4.3 GP5 写出（`writers/gp5/`）

| IR | GP5 |
|---|---|
| `duration` | `_BASE_DURATIONS` 键；`dots=1` → `"dotted" + Cap(name)` |
| `dots=2` | **暂不支持** → `E_BUILD_VALIDATE` 并记录（P2 扩展） |
| `rest: true` 的 beat | `BeatStatus.rest` |
| `tie` | note type 2 |
| `string` | `n_strings - IR.string + 1`（唯一换算点） |
| `techniques` | 映射到 note effect / beat effect；未支持项丢弃并计数 |
| 多小节休止 | 已由 `assemble` 展开为空小节 |

**必须**在写出前 `validate()`：调弦升序、string 范围、fret 范围、时值名已知、`dots ≤ 1`、非休止拍必须有音符、文本可 cp936 编码。**小节时值合计不属于写出校验**——它是 A1 报警（§6.1），报警不阻断（F-04）；没有生效拍号时按 4/4 写出并记 warning。
**必须**在写出后 `verify()`：重新 `parse` 并逐音符比对；不一致 → `E_BUILD_ROUNDTRIP`。

### 4.4 审计（`tools/audit.mjs`）

输入 `.gp5`，输出 JSON：`{ pitchMismatch, barErrors, details[] }`。

判定：`pitchMismatch == 0 && barErrors == 0` 才算通过。**未通过默认不阻断**：
`.gp5` 保留、`build.audit.failed=true`、发 `audit.failed`（level=warn）与
`run.finished.data.warnings=["E_AUDIT"]`，退出码 0；只有 `--strict` 才按 `E_AUDIT`
阻断（退出码 2）。这是 F-04"报警不阻断"在审计环节的落法：文件照写，错误照记。

---

## 5. 参数表

参数只保留**真正驱动行为、且需要按部署调整**的键。固定值写死成代码常量，登记在 §5.2 索引与 docs/detectors.md 明细。
2026-10-19 清理：参数从 30 个减到 11 个，删除 19 个未接线/重复/矛盾的键，原因与清单见
`docs/threshold-audit.md` §12。

### 5.1 可调参数

**与 provider 无关的参数**放 `configs/default.toml`；**provider 专属策略参数**放
`configs/providers/<name>.toml`（只有并发、thinking、max_tokens；模型名与重试次数只在
`caps.py` 声明）。

| 参数 | 默认 | 说明 |
|---|---|---|
| `provider.name` | `deepseek_flash` | 由 `--provider` 决定；其余名字启动即报错 |
| `provider.max_concurrency` | 16 | 读小节的线程池大小；运行时与 `caps.max_concurrency` 取 min |
| `provider.thinking` | false | 思考开关；当前默认关（P0 实测，见 `docs/p0-results.md`） |
| `provider.max_tokens_rule` | `400*measures+800` | 输出上限公式（§4.1） |
| `crop.target_mp_min` | 1.6 | 裁片像素下限；低于此值**上采样**到 1.6 MP（P0 实测，见 `docs/p0-results.md`） |
| `crop.target_mp_max` | 1.6 | 裁片像素上限；高于此值按小节边界拆分 |
| `crop.max_measures_per_call` | 1 | 单次调用小节数。**2026-10-23 由 8 改 1**：1 小节/裁片的 A/B 实测把"音归错小节"的准确率从 31.2% 抬到 70.8%（16 小节 × 3 次、逐小节配对 12 胜 0 负 4 平），代价是全曲调用数 +25%（NIGHT DANCER 61→76 次，约 +¥0.02–0.03） |
| `budget.cny_per_8measures` | 0.0150 | **成本预算的唯一单位：人民币元 / 每 8 小节，谷价口径**；四位小数。P0 实测（thinking 关、1.6 MP 裁片）每 8 小节约 ¥0.004；单首派生上限 = `ceil(measureCount/8) × 该值` |
| `skeleton.default_tempo` | 120 | 速度读不出时的默认值 |
| `skeleton.default_key` | `CMajor` | 调号读不出时的默认值（不影响音高，只影响 A2 与显示） |
| `skeleton.title_from_filename` | true | 曲名读不出时用文件名 stem |
| `delivery.review_threshold` | 0.50 | 交付摘要的"建议复检"阈值（0–1）；`delivery.needsReview = confidence < 该值 或未交付`，只作建议、**不阻断交付/不改退出码**（§7 交付策略） |
| `compute.device` | `auto` | 设备策略 `auto\|cuda\|cpu`：`auto` = 有可用 GPU 后端就走、否则静默回落 CPU（§1.8）；优先级 `--no-gpu` > env `AIAOMR_GPU=0` > 本参数 |

### 5.2 固定常量（写死在代码里，不是参数）

**登记规则**：可调参数进 §5.1；固定常量写死成代码常量，按检测器登记到
[docs/detectors.md](detectors.md) 的明细表（判据 / 值 / 出处 / 来源 / 回归样本），本表只保留索引。
**改判据的顺序**：先改 detectors.md（写清来源与回归样本）→ 再改代码常量 → 同步测试锁值。

| 检测器 | 覆盖内容 | 明细 |
|---|---|---|
| 行分割与谱线 | 灰度高限、谱线行合并、加线检测、TAB 线距 | [detectors.md#lines](detectors.md#lines) |
| 页面/系统/小节线 | 裁片引用条、系统首尾装饰、反复记号线距/圆点、定位墨迹 | [detectors.md#page](detectors.md#page) |
| 谱号区 | headerX1 窗口/合并/pad 与截断块判据 | [detectors.md#header](detectors.md#header) |
| 符头 | 模板尺寸/验收带/加线带/去重 | [detectors.md#heads](detectors.md#heads) |
| 符干 | 厚度直方图、行程/剪裁、配头 | [detectors.md#stems](detectors.md#stems) |
| 横梁 | 候选形状/平行带/白缝分层/梁带 | [detectors.md#beams](detectors.md#beams) |
| 符尾 | 窗口/钩数/墨迹 bbox | [detectors.md#flags](detectors.md#flags) |
| 附点 | 尺寸/左邻/窗口/填充率/休止纵向范围 | [detectors.md#dots](detectors.md#dots) |
| 休止 | 检测带/尺寸/合并/类别/斜标排除 | [detectors.md#rests](detectors.md#rests) |
| 骨架机器读取 | 谱号/调号/拍号/多小节休止/印刷号/休止计数数字的 CV 判据 | [detectors.md](detectors.md)（「骨架机器读取」节） |
| 印刷小节号链 | 五道闸（位置带/小节线锚定/字号/多位数/链校验）、负样本清单、原因码 | [detectors.md](detectors.md)（「印刷小节号链」节） |
| class-5 视频截图 | UI 掩码/小节线闭合、视频尺度印刷号/节奏、帧对齐去重判据 | [detectors.md](detectors.md)（「class-5 播放器截图输入净化」节） |
| 路由与 AI 决策层 | 干净短路阈值、重试/缓存/版本、correction 机器不变量 | [detectors.md](detectors.md)（「路由与 AI 决策层判据」节） |
| pre-locate 预处理 | 缩略图口径、倾斜估计/精化、deskew/lowres 触发与边界 | [detectors.md](detectors.md)（「pre-locate 画像与机械操作」节） |
| 连音 | 同音高/间距/基线/弧采样 | [detectors.md#ties](detectors.md#ties) |
| TAB 字形 | 数字块扫描/模板覆盖/字形库/kNN | [detectors.md#tab](detectors.md#tab) |
| 滑弦与其他 | 滑线斜率/带、TAB facts 坐标换算 | [detectors.md#techniques](detectors.md#techniques) |
| 其他（measure/score/kernel/writers） | 裁片外拓、cp936、记账精度、模型名/重试次数等 | [detectors.md#misc](detectors.md#misc) |

**禁止**在代码中出现未列入 §5.1 或 detectors.md 的魔数。新增固定常量必须：① 先确认能否复用
score/locate/staff/shapes.py 的几何量或模板特征；② 在 detectors.md 写明判据/值/来源/回归样本；
③ 补一条锁住该值的测试；④ 	ools/check_detector_docs.py 必须通过。

## 6. 不变量与禁止事项

### 6.1 不变量（验算层必须全部检查）

| ID | 不变量 | 失败即 |
|---|---|---|
| A1 | 非 rest 小节的时值之和 == **该小节生效的**拍号（`timeSignatures` 最近一项） | 报警 |
| A2 | `pitchClaim == tuning[string-1] + fret`（`pitchClaim` 缺失时跳过本项） | 报警 |
| A3 | `string ∈ 1..N`，`fret ∈ 0..fretCount` | 报警 |
| **A4** | **数字↔音头的不对称**：`数字数 D ≤ 音头数 H` 恒成立；`D > H` 即报警（有音头没被检出）。**这里比的是"数字"不是"字形"**：`12` 是 1 个数字、2 个字形 | 报警 |
| **A4b** | **每个数字必须绑定恰好一个音头**（保序单射）；`H > D` 时，每个未绑定的音头**必须**标 `tieFromPrevious=true`，否则报警（"数字没印"或"音头多检"） | 报警 |
| A5 | `音高 − 品位` 的众数 == 声明调弦 | 报警 |
| A6 | 连音两端音高相同 | 报警 |
| A7 | 印刷小节号链与累加编号一致（跳变/重复/倒退报警），并与小节框数对账 | 报警 |
| A8 | 字形模板标签 == 模型 `fret`（标签来自 R-14 的自举字形库；`X` 与数字同样按标签相等对账；标签长度与 `digit` 字符数不一致时不比较，交给计数检查） | 报警 |
| A8b | 几何字形块数 == 模型音数（按"块↔音单调配对"判：还有未配对的块、或有未配对且不是连音后半的音 → 报警；连音后半没有新块不算漏读）。用来抓 A8 抓不到的"整音漏读/多读" | 报警 |
| A9 | 多小节休止条数 > 0，且与前后印刷号差一致 | 报警 |
| A10 | 模型未标 `unreadable` | 报警 |
| **A11** | 连续 ≥3 个非休止小节时值 = X 且 X ≠ 当前有效拍号 → 提出**换拍号**候选 | 报警 → 终裁（§2.2.3） |
| **A12** | 从某小节起 A2 连续 ≥3 小节失配且失配半音数恒定 → 提出**换调号**候选 | 报警 → 终裁（§2.2.3） |

**A4/A4b 的语义必须写进实现**（旧项目栽过两次）：

- **一个印刷数字 ⇒ 恰好一个音**；**一个音 ⇒ 可以没有数字**（连音后半、或字形未解码）。
- 所以 `D ≤ H` 正常、`D > H` 才是漏检；**反过来把 `H > D` 当异常会误杀正确谱**。
- 旧项目 `老人与海` m32 印 7 个数字 / 13 个字形 / 7 个音头——一开始拿**字形**比音头，报了一条假 EXC，让严格模式拒了一个完全正确的 spec。
- 休止**不在 TAB 上出现**（TAB 只印被弹响的音），所以休止只能来自记谱侧/模型，**不得**用"音头少了"去推。

### 6.2 禁止事项（评审时逐条核对）

1. 禁止把整页（>2 MP）喂给视觉模型。
2. 禁止单发单个数字/单个音符的裁片（必须拼 contact sheet）。
3. 禁止对裁片做内容放大（只在像素预算不足时允许 LANCZOS 升采样，且必须记录）。
4. 禁止程序补写任何 beat / 休止 / 时值。
5. 禁止在交付物中写入任何"存疑/待确认"字段。
6. 禁止在 prompt 中出现真值或指标。
7. 禁止依赖 `detail: low`（会压到 512×512）。
8. 禁止在 `writers/gp5/` 之外换算 `string`。
9. 禁止在未跑 `--selftest` 的评测器上引用任何分数。
10. 禁止为了过验收门而调整阈值（改阈值必须单独提交并写明理由）。
11. 真值 JSON 必须由 `tools/dump.mjs` 现导，并在加载时校验每小节时值之和等于拍号；不通过即 `EvalError`（§9.2）。
12. 禁止 AI 输出音符表、拍序列、坐标或整段读数；AI 只允许 `route` / `correction` 两类 schema（§2.12）。
13. 禁止把整页图或"为看清一个数字"的小图发给 AI；缩略图例外未批准（§2.12）。
14. 禁止在 `route.md` / `correction.md` 里混入读谱任务、上一次读数或任何图片。
15. 禁止把 `normalize.deskew` / `normalize.lowres` 混入读管线闭集或交给 route AI 选择；它们只由 `PreProfile` 条件触发，干净页必须 no-op（§2.13）。
16. 禁止因 GPU/CPU 设备不同改变任何业务判据、阈值、排序或产物；GPU 只允许加速纯几何 CV，不得接入模型调用或 prompt（§1.8）。

---

## 7. 失败语义

错误分两级，**只有阶段级/全局级才带退出码**：

| 级别 | 例子 | 行为 |
|---|---|---|
| **系统级** | 单个系统 `E_TAB_STAFF_MISSING`、单次调用重试后仍 `E_VLM_EMPTY` | **记录到 `judgements[]` 并继续处理其余系统**；不设退出码；该系统的报警照常进入复读/终裁 |
| **阶段级** | 整张图 `E_NO_SYSTEM`、`E_INPUT_UNREADABLE`、`E_SKELETON_UNREAD`（骨架裁片做不出来）、`E_BUILD_VALIDATE`、`E_BUILD_ROUNDTRIP` | 立即停止该阶段，按 §3.3 退出码返回 |
| **全局级** | `E_VLM_HTTP`（认证/网络持续失败）、`E_BUDGET_EXCEEDED` | 立即停止整首，保留已产生的产物 |

| 情况 | 行为 |
|---|---|
| 某系统读取失败 | **继续**其余系统；该系统相关报警全部记录，导出照常进行 |
| 骨架某字段缺失 | 用 `config.skeleton.defaults` 兜底，报告标 `defaulted` |
| 坏输入（class 1/5/6） | **整首模型读兜底**（T5 路由对 class≠3 直接跳过；标低置信 + warning、计入预算、仍受裁片/审计约束）；仅预算耗尽或无 key 时才拒收（退出码见 §3.3） |
| 审计失败 | `.gp5` 已产出并保留：默认 `build.audit.failed=true`、发 `audit.failed` 警告、退出码 0；`--strict` 时退出码 2 |

**唯一硬停止条件**：输入不可用、成本超限、写出校验失败。其余一律"记录 + 继续"。

**交付策略（2026-11-08 用户定）**：默认交付成品——只要 `locate` 成功、`.gp5` 写出且自检可解析就交付；报警、可疑小节、审计告警只记录、**不扣成品**；`--strict` 才按 §4.4 阻断。**不交付**仅三种：图片根本不可用、预算耗尽、写文件失败。`run.finished.data.delivery = {delivered, confidence, warnings[], suspicious, reviewThreshold, needsReview}`，`confidence` 由审计结果 + 可疑小节比例 + 报警计数汇总；`reviewThreshold` 来自 `configs/default.toml::delivery.review_threshold`（默认 0.50），`needsReview = confidence < reviewThreshold 或未交付`，只作"建议复检"**不阻断交付、不改退出码**。

### 7.1 阻断之后会发生什么

**阻断 = 停止推进，不是丢弃产物。**四种阻断，行为不同：

| 类型 | 触发 | 停止范围 | 已留产物 | 退出码 |
|---|---|---|---|---|
| **输入级** | `E_INPUT_UNREADABLE`、`E_NO_SYSTEM` | 整首不开始 | `input.json`（若已登记）、`events.ndjson`、`run.log` | 1 |
| **阶段级** | `E_SKELETON_UNREAD`（骨架裁片做不出）、`E_BUILD_VALIDATE`、`E_BUILD_ROUNDTRIP` | 停在该阶段 | 该阶段之前的**全部**产物（含 `calls/`、`crops/`、`measures/`）；**无 `.gp5`** | 2 |
| **全局级** | `E_VLM_HTTP`（持续失败）、`E_BUDGET_EXCEEDED` | 停在任意阶段 | 之前所有产物 + 已完成的 `measures/` | 2 / 3 |
| **中断** | SIGINT / SIGTERM | 当前阶段停止 | 之前所有产物；未完成的 `.tmp` **不会被读到** | 130 |

#### 7.1.1 阻断时必须输出的四样东西

1. **`run.finished` 事件**（`status` = `failed` / `aborted`）：

```jsonc
{"v":1,"seq":498,"ts":"…","level":"error","stage":"build","event":"run.finished",
 "data":{
   "status":"failed","exitCode":2,
   "block":{
     "stage":"build","error":"E_BUILD_VALIDATE",
     "reason":"m57 ticks 4020 ≠ 3840",
     "location":{"system":9,"measure":57,"crop":[…]},
     "suggestions":["重读 m56-58（A1 报警未消）","检查 m57 是否漏读休止"]
   },
   "spentCny":0.0721, "spentCnyPer8":0.0062,
   "artifacts":["out/x/pageset.json","out/x/calls/…","out/x/measures/…"],
   "resumable":true
 }}
```

2. **stderr 一行人读结论**（human 模式同样会显示）：
   `✗ 阻断于 build：E_BUILD_VALIDATE（m57 ticks 4020 ≠ 3840）· 已花费 ¥0.0721 · 可 --resume`
3. **`run.log` 全文** + **`events.ndjson`**：完整时间线，不截断。
4. **`metrics.json`**：已花费的成本与调用数**必须记账**（已发生的调用不能退钱，所以要能算清"白花多少"）。

#### 7.1.2 状态一致性（不会出现"半个文件"）

| 规则 | 说明 |
|---|---|
| 原子写 | 所有 JSON/GP5 **先写 `.tmp` 再 `rename`**；进程被杀不会留下半个文件 |
| `ir.json` | 只在 `assemble` **成功后**写入；之前不存在 |
| `measures/` | 每小节一个文件，原子写；已写入的即视为有效缓存 |
| `.gp5` | 只在 `validate → build → verify` **全部通过后**出现；失败时删除临时文件 |
| **审计失败例外** | `.gp5` **保留**（已生成）；默认 `build.audit.failed=true`、`status=ok`、`warnings=["E_AUDIT"]`、退出码 0；`--strict` 时 `status=failed`、退出码 2——GUI 应提示"文件已生成但审计未过" |

#### 7.1.3 在途请求怎么处理

阻断时可能还有并发调用在飞（默认 18 路）：

1. **停止派发新任务**；
2. **在途请求允许完成并记账**（已经发出、必然计费；丢弃响应但保留 `calls/`）；
3. 最多等一个固定上限（当前未实现；原 `run.inflight_grace_ms` 键已删除，实现时再定），超时则放弃等待但**仍按上限估算记账**；
4. 记账完成后再发 `run.finished`——**禁止**在记账前退出，否则成本统计不准。

#### 7.1.4 恢复

| 命令 | 行为 |
|---|---|
| `--resume` | 从 `out/<song>/` 的缓存继续；已完成阶段按幂等键（§8.1）直接复用，**不重复计费** |
| `--force <stage>` | 重跑该阶段及其下游（用于改参数后重试） |
| 直接重跑同名命令 | 等价于 `--resume`（幂等键命中即跳过） |

**恢复的典型场景**：

- 预算超限 → 调高 `budget.cny_per_8measures` → `--resume`（已花的钱不重复花）；
- 写出校验失败 → 看 `judgements` 里的报警 → 修 prompt/参数 → `--force fuse` 之后继续；
- 网络中断 → 直接重跑，`calls/` 命中的不重复请求。

#### 7.1.5 明确不做

- **不自动删除**任何中间产物（证据就是资产）；
- **不对阻断性错误自动重试**（只有 V-05/V-06 的**调用级**错误重试）；
- **不写半成品 `.gp5`**；
- **不在阻断后继续花 API 钱**（停止派发；在途只等不新增）；
- **不因单个小节读得差而阻断整首**：小节层面的低质量标 `unknown` 继续跑完，最后在报告里统一列出（分档口径见 `docs/plan-measure-score.md`；已定，2026-10-19）。

---

## 8. 状态布局、缓存与幂等

```
out/<song>/
├── input.json          # 输入登记（路径、sha256、class）
├── pageset.json        # 定位层结果
├── skeleton.json
├── crops/              # 实际送出的裁片（证据留存；当前总是保留，开关未实现）
├── calls/              # <callId>.req.json / <callId>.resp.json
├── measures/<n>.json   # 每小节读取结果（含 call 引用）
├── ir.json
├── judgements.json
├── printed-chain.json   # 印刷号链报告：values/reasons/gridUncertain/conflicts（M1/M2；信息产物，不是强制输入）
├── class5.json          # class-5 页级证据：UI mask/小节线闭合（C1；仅 --class 5）
├── class5-align.json    # class-5 帧对齐/去重：pages/dedupe/frameOrder/orderSource/warnings（C2；仅 --class 5）
├── metrics.json        # 每阶段指标（§8.2）
├── events.ndjson       # 本次运行完整事件流（与 stdout 同格式，GUI 可回放）
├── run.log             # stderr 全文（GUI 日志面板）
├── build/report.json
└── <song>.gp5
```

| 规则 | 说明 |
|---|---|
| 幂等 | 每个阶段以"上游产物 sha256 + 参数 sha256"为键；命中缓存直接复用 |
| `callId` | `sha256(stage ‖ cropSha256 ‖ promptVersion ‖ schemaVersion ‖ model)` 的前 16 位十六进制；同一输入重跑必须命中同一条 `calls/` 记录 |
| `--force <stage>` | 强制重跑该阶段及其下游 |
| 可回放 | `calls/` 完整保存请求与响应；`--provider stub` 时按顺序重放 |
| 并行 | 系统级并行；同一首歌的 `measures/` 写入必须按小节号原子落盘（先写 `.tmp` 再 rename） |

### 8.1 幂等与重复副作用

- 本项目所有动作都是"生成文件"，没有外部副作用（无支付/无通知），因此幂等只需保证**同一 `callId` 不重复计费**：命中 `calls/` 即复用，不再发请求。
- 重试不得改变 `callId` 的稳定性：重试用 `callId.attemptN` 记录，**主键仍是 `callId`**，取最后一次成功结果。

### 8.2 每阶段指标（`metrics.json`）

**必须**落盘，供评测与排障使用（对应"先观测再优化"）：

| 字段 | 说明 |
|---|---|
| `stage` | `locate / skeleton / read / fuse / adjudicate / assemble / build` |
| `durationMs` / `p95Ms` | 阶段耗时（按系统统计，取 p95） |
| `calls` / `retries` / `emptyReturns` | 调用数、重试数、空返回数 |
| `inputTokens` / `outputTokens` / `cachedTokens` | 来自 `usage` |
| `cny` / `cnyPer8` | 按 `caps.pricing` **谷价**归一化计算，**四位小数**；`cnyPer8 = 该次调用成本 × 8 / 该次调用的小节数`；另记 `cnyActual`（按实际时段计价，供对账参考） |
| `systems` / `measures` / `alarms` / `alarmsResolved` | 规模与报警闭环 |
| `degradations[]` | 每个降级点的原因（如"拆小裁片""接受终裁结果""审计跳过"） |
| `device` / `computeBackend` / `backendVersion` / `gpuFallbackReason` | 实际设备（`cpu`/`cuda`）、后端名与版本、未用 GPU 的原因枚举（`disabled`/`no_device`/`no_backend`/`init_failed`/`oom`）；无 GPU 时 `device="cpu"`（G2 骨架已产生设备结论，G3/G4 接 metrics） |

**禁止**把原始用户图片内容写进 `metrics.json`；只允许哈希与尺寸。

---

## 9. 测试规范

### 9.1 测试四类

| 层 | 内容 | 是否联网 |
|---|---|---|
| **架构** | `tests/test_layers.py`：用 `ast` 静态扫描 import，强制 LAY-01..08；厂商字面量泄漏检查 | 否 |
| 单元 | 几何函数、时值换算、身份校验、schema 校验 | 否 |
| 契约 | 裁切规则（RD-01..10）、prompt 字段完整性、GP5 validate/build/verify、`MeasureTask→MeasureResult` 接缝 | 否（`--provider stub`） |
| 端到端 | 4 首 class 3 真谱 → `.gp5` → 审计 | 是（记录 fixture 后可离线重放） |

**`test_layers.py` 是四层拆分能否维持的唯一机械保证**：靠人 review 迟早会破；让它 CI 红一次就够了。

### 9.2 语料门（`eval/score.py`）

- 指标：`rest_pattern / string_fret / pitch_exact / bars_add_up / system_recall / json_valid / alarm_resolved / structure_change_recall`
  - `structure_change_recall`：真值里有中途换拍/换调时，被正确检测到的比例（分母 = 真值中的变化点个数；语料用带换拍的曲子，如 `Don't Cry`）
- 阈值在 `configs/thresholds.toml` 先声明
- `--selftest` 通过后才允许计分
- 按输入档分档报分，**禁止**用"支持图片"一句话覆盖
- **真值必须现导并校验**：`tools/dump.mjs` 导出的 JSON 要带每小节拍号；`load_truth` 校验每小节时值之和等于拍号，不通过即 `EvalError`。旧产物 `out/p1/*/truth.json` 已确认不可信（每小节多出三个四分休止），不复用

### 9.3 语料

| 来源 | 用途 |
|---|---|
| `corpus/truth/{打上花火,老人与海,NIGHT DANCER,Клетка}.gp5` | 四首冻结真值**副本**，带分母打分与回归对照。GPX 源（后缀是 `.gp` 的 zip）已用 `tools/truth_to_gp5.py` 转成 `.gp5`，评测与人工比对都读副本，不再现场转换。**真值以谱面（视频里放的那份）为准**：`打上花火` 用的是 `打上花火.gp`（GPX），不是同目录的 `打上花火.gp5`——两者 107 小节里有 10 小节时值/音符不同（m19、m26、m30–m32、m54、m55、m57 等），后者是另一份转写，不能当这份谱面的真值 |
| `out/p1/<song>/truth.json` | `tools/dump.mjs` 导出的真值缓存（可重导，不进库） |
| `tests/fixtures/staff/` | NIGHT DANCER 第 1 页系统 1-5 的冻结真图裁片：既有音高真值，也有节奏真值（`manifest.json` 的 `truthRhythm`，逐拍时值 + 人工读图标注的 `beams`/`flags`）与真图字形裁片（符尾 40 片、休止字形 30 片）；附点有 `tests/fixtures/staff/dots/`（10 张真图裁片 + cases.json：标定 S05 bars37–39 / 留出 S01 bars5–9 + S09 67/70/85，R-18）；节奏验收门的分母来自这里（SP-13） |
| `out/review/rhythm-review-*.md` | 节奏复审实验报告（双臂对照、候选表、成本）；不入库、不进语料门（AD-08） |
| DadaGP 渲染 + 加噪 | class 1/5/6 合成语料 |

### 9.4 fixture 录制与回放

目的：让"不可复现的模型输出"在测试里变成**可复现的输入**。

| 规则 | 说明 |
|---|---|
| F-01 | 任何一次真实调用，`calls/<callId>.{req,resp}.json` 即可作为 fixture，无需另存格式 |
| F-02 | `fixtures/<provider>/<case>/` 收录"有代表性的"调用（≥20 条）：正常、空返回、schema 错、多小节、拆分裁片 |
| F-03 | fixture **禁止**含 API key；请求里的 base64 图片可替换为 `sha256` 占位，但必须保留尺寸与像素统计 |
| F-04 | CI 默认 `--provider stub`；只有 nightly 或手动触发才跑真实 API |
| F-05 | fixture 与当前 `promptVersion` 不一致时，回放**必须** WARN 并标记 `stale`，不得静默通过 |

---

## 10. 控制台输出契约（GUI 的 API）

### 10.1 为什么先定这个

当前只做**控制台版本**，之后要写 GUI。所以 CLI 的输出不是"给人看的日志"，而是 **GUI 的接口**：GUI 只做 `spawn → 逐行解析 → 渲染`，不重复实现任何业务逻辑。**先把这条契约钉死，GUI 才可能是一个薄壳。**

### 10.2 两条流（硬规则）

| 流 | `--format ndjson`（GUI / 管道） | `--format human`（人） |
|---|---|---|
| **stdout** | **只有 NDJSON**，一行一个 JSON 对象，**永不打印自由文本、永不打印进度条** | 人读的阶段摘要（见 §10.6） |
| **stderr** | 人读日志 `<level> <stage> <message>`，默认 WARN 以上；`-v` 加 INFO，`-vv` 加 DEBUG | 同左 |
| **文件** | `out/<song>/run.log`：stderr 全文 + 事件时间线（GUI 的"日志"面板直接读它） | 同左 |

- `--format auto`（默认）：stdout 是 TTY → `human`；否则 → `ndjson`。
- `--color auto|always|never`；**非 TTY 禁止输出 ANSI 色码**。
- stdout **必须行缓冲**（每行 `flush`），否则 GUI 的进度会滞后。
- `--quiet`：stderr 只保留 ERROR。

### 10.3 事件通用结构

```jsonc
{"v":1,"seq":17,"ts":"2026-10-18T00:12:03.412Z","level":"info","stage":"read",
 "event":"call.finished","data":{"callId":"a1b2c3d4e5f60718","ok":true,"durationMs":2841,
 "tokens":{"in":1104,"out":812,"cached":0},"cny":0.0047,"cnyPer8":0.0063,"retries":0}}
```

| 字段 | 规则 |
|---|---|
| `v` | 事件 schema 版本；破坏性变更必须升 |
| `seq` | 从 1 单调递增，用于丢行检测与排序 |
| `stage` | ∈ `ingest / locate / skeleton / read / verify / adjudicate / assemble / build / audit / eval / run` |
| `level` | ∈ `debug / info / warn / error` |
| `event` | 点分命名 `域.动作`；**GUI 遇到未知事件名必须忽略，不得崩溃** |
| `data` | 事件专属字段；遵循"小、平、可增量渲染" |

### 10.4 事件清单（"控制台上会出现什么"）

**run 级**

| event | 何时 | `data` 关键字段 |
|---|---|---|
| `run.started` | 启动 | `input`、`class`、`song`、`outDir`、`provider`、`configSha` |
| `gpu.detected` | 每次 run **真实 GPU 后端初始化成功后**（至多一条；廉价探测不算） | `backend`、`device`（=`cuda`）、`version`、`name`；level=info |
| `gpu.fallback` | 本次 run 未使用 GPU（至多一条）：启动时廉价探测即可判定的 `disabled`/`no_device`/`no_backend`，或中途初始化/首次使用失败的 `init_failed`/`oom`/`bad_payload` | `reason`（`disabled`/`no_device`/`no_backend`/`init_failed`/`oom`/`bad_payload`）、`requested`（`auto`/`cuda`）、`device`（=`cpu`）；level=warn，不改退出码/产物、不并入 `run.finished.warnings` |
| `run.finished` | 任何结束（含阻断） | `status`（ok/failed/aborted）、`exitCode`、`gp5`、`seconds`、`cny`、`artifacts[]`、`delivery{delivered,confidence,warnings[],suspicious,reviewThreshold,needsReview}`；失败时另有 `block{stage,error,reason,location,suggestions[]}`、`spentCny`、`spentCnyPer8`、`resumable`（见 §7.1.1） |
| `run.aborted` | 收到 SIGINT/SIGTERM | `signal`、`stage`、`partialArtifacts[]` |

**ingest 级**

| event | 何时 | `data` |
|---|---|---|
| `input.registered` | 每个输入文件 | `file`、`sha256`、`width`、`height`、`mp` |
| `input.rejected` | 不可用 | `file`、`error`、`reason` |
| `class5.align.done` | class-5 帧对齐/去重完成 | `pages`、`dedupe`、`frameOrder`、`orderSource`、`warnings` |
| `class5.align.failed` | 帧对齐异常（level=warn，不阻断） | `code`、`message` |

**preprocess 级（pre-locate，§2.13）**

| event | 何时 | `data` |
|---|---|---|
| `preprocess.applied` | 每页触发机械操作 | `page`、`op`（normalize.deskew/normalize.lowres）、`angleDeg`、`width`/`height`、`sourceMp`/`targetMp` |
| `preprocess.done` | 阶段结束 | `pages`、`applied`、`skipped`、`preprocessVersion`、`durationMs` |
| `preprocess.failed` | 预处理失败（level=warn） | `page`、`error`、`message`（保留原图继续） |

**locate 级**

| event | 何时 | `data` |
|---|---|---|
| `locate.page` | 每页 | `file`、`systems`、`deg` |
| `locate.system` | 每个系统 | `system`、`page`、`measures`、`y0/y1`、`tabLines[]`、`deg`、`warn?` |
| `locate.done` | 阶段结束 | `systems`、`measures`、`durationMs` |
| `printed.chain` | 印刷号链计算完成（信息事件） | `trusted`、`values`（系统→号）、`reasons`、`gridUncertain`、`conflicts`、`pages` |
| `printed.chain.failed` | 号链计算异常（level=warn，不阻断） | `code`、`message` |
| `class5.ui` | class-5 UI 画像/小节线闭合证据（仅 --class 5） | `pages[]`（`overlays`/`colorFrac`/`closures[]`） |

**skeleton 级**

| event | 何时 | `data` |
|---|---|---|
| `skeleton.cv.done` | CV 骨架读数后 | `timeSignature`、`keySignature`、`clef`、`printed`、`multiRest`（T3） |
| `skeleton.source` | CV 读数后 | 逐字段来源 `cv`/`model`（`timeSignatures`/`keySignatures`/`multiRest`/`printedMeasureNumbers`/`clef`/`tempo`/`tuning`/`title`/`artist`） |
| `skeleton.printed_multirest` | 用号链反推补上多小节休止段 | `added[]`、`sections` |
| `skeleton.multirest_conflict` | 号链反推与既有 multiRest 冲突（level=warn，不阻断） | `conflicts[]` |
| `skeleton.done` | 一次调用后 | `title`、`artist`、`tempo`、`tuning[]`、`stringCount`、`timeSignature`、`measureCount`、`defaulted[]` |

**route 级（AI 决策层，§2.12）**

| event | 何时 | `data` |
|---|---|---|
| `route.skipped` | 干净短路 / 不需要路由 | `reasons[]`（clean_short_circuit / input_class_not_3 / no_profile）、`calls`（0） |
| `route.proposed` | AI 路由提案 | `inputClass`、`pages[]`（`page`/`ops[]`/`params`/`confidence`/`reasons`）、`warnings[]`、`cached`、`calls`、`source`（ai/fallback）、`profile{}` |
| `route.decided` | read 阶段最终读数模式决定 | `mode`、`ops[]`、`params{}`、`confidence`、`reasons[]`、`warnings[]`、`profile{}` |

**read 级（每次模型调用都有）**

| event | 何时 | `data` |
|---|---|---|
| `read.dispatch` | 派单前 | `systems`、`batches`、`maxConcurrency` |
| `read.call.started` | 每次调用前 | `callId`、`system`、`measures[]`、`crop[l,t,r,b]`、`mpx`、`estTokens` |
| `read.call.finished` | 每次调用后 | `callId`、`ok`、`durationMs`、`tokens{in,out,cached}`、`cny`、`cnyPer8`、`retries`、`schemaValid` |
| `read.call.failed` | 重试/放弃 | `callId`、`error`（错误码）、`attempt`、`willRetry`、`willSplit` |
| `skeleton.structure.started` | 骨架结构读开始 | `pages` |
| `skeleton.structure.page_done` | 每页结构读完成 | `page`、`bars`、`error` |
| `skeleton.structure.done` | 结构读结束 | `bars`、`error` |
| `read.duplicates` | 同拍同弦重复音被最终化丢弃 | `dropped` |
| `read.done` | 阶段结束 | `systems`、`measures`、`calls`、`emptyReturns`、`cny`、`durationMs` |
| `read.class5.merge` | class-5 几何/模型合并（仅 --class 5） | `kept[]`、`filled[]`、`fallback[]`、`no_model[]`、`path`（hybrid/model） |

**verify / adjudicate 级**

| event | 何时 | `data` |
|---|---|---|
| `alarm.raised` | 每条报警 | `alarmId`、`rule`（A1…A10）、`measure`、`claimed`、`expected`、`crop` |
| `reread.started` / `reread.finished` | 整合纠错请求（T6；`alarmId="correction"`/`"correction:<measure>"`） | `alarmId`、`callId`、`candidates`/`changed` |
| `reread.failed` | 整合纠错失败回落（level=warn） | `code`、`message` |
| `finalize.tieBroken` | 最终化断掉不合法 tie（level=warn） | `count`、`broken[]`（`[{measure, beat, reason}]`） |
| `adjudicate.call` / `adjudicate.done` | 终裁 | `alarmId`、`final`、`reason`、`overrode`（`read`/`locate`/`null`）、`callId` |
| `verify.done` | 阶段结束 | `alarms`、`byRule{}`、`correctionAdopted`、`correctionRejected`、`rereadAdopted`（兼容保留 0）、`alarmRereadAdopted`（兼容保留 0）、`staffPitchDisagree`、`durationMs` |

**assemble / build / audit 级**

| event | 何时 | `data` |
|---|---|---|
| `assemble.done` | 装配后 | `measures`、`repeats`、`multiRestExpanded`、`droppedTechniques`、`durationMs` |
| `build.validate` | 写出前 | `ok`、`errors[]` |
| `build.written` | 写出后 | `path`、`bytes`、`roundtrip`（OK/FAIL） |
| `build.failed` | 失败 | `error`、`detail` |
| `audit.result` | 审计后 | `pitchMismatch`、`barErrors`、`skipped?` |
| `audit.failed` | 审计未通过且未启用 `--strict` | `pitchMismatch`、`barErrors`、`message`（level=warn；文件已保留） |

**通用**

| event | 何时 | `data` |
|---|---|---|
| `progress` | 阶段内节流上报 | `stage`、`done`、`total`、`unit`（systems/measures/calls） |
| `metrics.summary` | 结束前 | `systems`、`measures`、`calls`、`retries`、`emptyReturns`、`cny`、`cnyPer8`、`seconds`、`alarms`、`alarmsResolved`、`degradations[]` |

**eval 命令专用**

| event | 何时 | `data` |
|---|---|---|
| `eval.selftest` | 计分前 | `verified`、`failures[]` |
| `eval.metric` | 每个指标 | `name`、`value`、`denominator`、`threshold`、`pass` |
| `eval.verdict` | 结束 | `pass`、`failedMetrics[]` |

### 10.5 progress 节流

`progress` 事件默认 **≤5 次/秒**（`--progress-interval 200ms`）；GUI 用它画进度条，不要用 `read.call.*` 自己算进度（乱序与重试会算错）。

### 10.6 human 模式长什么样

```
$ aiaomr run --input 打上花火/1.png --class 3 --song 打上花火 --format human
locate      ▸ 18 systems, 107 measures                        1.2s
skeleton    ▸ B major, 4/4, ♩=96, 4-string EADG               3.1s
read        ▸ 18/18 systems, 21 calls, 0 empty returns        11.4s
verify      ▸ 9 alarms (A1×4, A8×3, A9×2)
adjudicate  ▸ 9/9 resolved  (overrode read 3, locate 1)        4.8s
build       ▸ ROUND-TRIP OK · audit 0/0
✓ out/打上花火/打上花火.gp5
  cost ¥0.1120 (off-peak; ¥0.0087 per 8 measures) · 14.2 s
```

human 模式下**只**打印这些阶段摘要行与最终块；明细进 `run.log`。

**阻断时长这样**（同一套行的最后一行换成失败块）：

```
$ aiaomr run --input … --class 3 --song 打上花火 --format human
locate      ▸ 18 systems, 107 measures                        1.2s
skeleton    ▸ B major, 4/4, ♩=96, 4-string EADG               3.1s
read        ▸ 18/18 systems, 21 calls, 0 empty returns        11.4s
verify      ▸ 9 alarms (A1×4, A8×3, A9×2)
adjudicate  ▸ 7/9 resolved                                    3.9s
build       ▸ ✗ E_BUILD_VALIDATE  m57 ticks 4020 ≠ 3840
✗ 阻断于 build · 已花费 ¥0.0721 · 产物保留在 out/打上花火/ · 可 --resume
  hints: 重读 m56-58；检查 m57 是否漏读休止
```

### 10.7 退出码与中断

| 退出码 | 含义 |
|---|---|
| 0 | 成功（`.gp5` 已写出；审计未通过时默认也只记 `warnings=["E_AUDIT"]`，`--strict` 下才算失败）。**默认交付成品**：报警/可疑小节/审计告警不扣成品（§7 交付策略） |
| 1 | 输入不可用 / 阶段级失败（见 §3.3、§7） |
| 2 | 工具故障（模型调用、写出、审计） |
| 3 | 成本超限（`E_BUDGET_EXCEEDED`） |
| 130 | 被 SIGINT 中断 |

`run.finished.data.delivery`（§7）给出 `{delivered, confidence, warnings[], suspicious, reviewThreshold, needsReview}`；`needsReview` 只作建议、不改退出码；`--strict` 且审计失败时 `delivered=false`、退出码 2。中断时**必须**先打印 `run.finished`（`status=aborted`）或 `run.aborted`，已写出的产物保留（GUI 可提示"部分完成"）。

**所有非零退出码的共同约定**（细节见 §7.1）：

- 产物**保留**、**原子写**（不会读到半个文件）；
- `run.finished.data.block` 必填，含 `stage` / `error` / `reason` / `location` / `suggestions[]`；
- `spentCny` / `spentCnyPer8` 必填（已发生的调用不退钱，要能算清）；
- `resumable: true`，修复后 `--resume` 不重复计费。

### 10.8 对 GUI 的稳定性承诺

1. 事件名、字段名、退出码是**兼容性契约**；破坏性变更必须升 `v`。
2. `run.finished.data.artifacts[]` 列出全部产物路径，GUI 不需要自己拼路径。
3. GUI **禁止**解析 stderr 判断状态；stderr 只用于日志面板。
4. 取消 = 发 SIGINT，然后等 `run.aborted` 或进程退出再回收。
5. 同一首歌重跑时，事件流应**逐行相同**（除 `ts`/`durationMs`/`cny` 外）；不一致即为回归。

### 10.9 明确不打印的东西

- API key、完整 prompt、完整模型响应（只落 `calls/`；`-vv` 也只打截断摘要 ≤500 字符）；
- 用户图片的原始内容（只打 sha256 与尺寸）；
- 真值内容（eval 只打指标与分母，**永不**打 `truth.gp` 里的音符）。

---

## 11. 验收命令

```bash
# 端到端 —— 人读模式（控制台版默认 TTY 下；`aiaomr` 由 [project.scripts] 安装）
aiaomr run --input "corpus/打上花火/1.png" --class 3 --song 打上花火
#   → out/打上花火/打上花火.gp5
#   → 阶段摘要 + 最终块（§10.6）

# 端到端 —— 事件流模式（GUI / 管道）
aiaomr run --input … --class 3 --song 打上花火 --format ndjson > out/打上花火/events.ndjson
#   → 每行一个 JSON；最后一行 run.finished
#   → `jq -e 'select(.event=="run.finished") | .data.exitCode == 0'`

# 事件流完整性
#   每行都必须是合法 JSON；seq 从 1 连续；run.started 与 run.finished 各恰好一次
python -c "import json,sys;[json.loads(l) for l in sys.stdin]" < out/打上花火/events.ndjson && echo EVENTS OK

# 显式指定 provider（将来多模型时用）
aiaomr run --input … --class 3 --provider deepseek_flash

# 审计
node tools/audit.mjs out/打上花火/打上花火.gp5
#   → {"pitchMismatch":0,"barErrors":0}

# 打分：eval 是库（当前无子命令）；语料门接入前先用尺子自测（EV-03）
python -c "from aiaomr.eval.score import selftest; selftest()"

# 离线回放（不联网）
aiaomr run --input … --class 3 --provider stub
```

**通过标准**：

- 审计全 0；
- `eval` 各指标不低于 `configs/thresholds.toml` 声明值；
- **事件流合法**：NDJSON 可逐行解析、`seq` 连续、`run.finished` 唯一；
- **重跑一致性**：同一输入重跑，事件流除 `ts`/`durationMs`/`cny` 外逐行相同（§10.8 第 5 条）。

---

## 12. 性能与成本预算

| 项 | 预算 | 超出即 |
|---|---|---|
| 调用次数/首 | ≤ 24 | 报告 WARN（不阻断） |
| 墙钟/首（107 小节） | ≤ 20 s | 报告 WARN |
| 成本 | **每 8 小节 ≤ ¥0.0150**（硬上限，**谷价**口径）。P0 实测（thinking 关、1.6 MP 裁片）：一次调用约 ¥0.0035，折合每 8 小节约 ¥0.004；thinking 开在整系统读数上会失控（16k reasoning token 仍无输出），当前默认关 | 单次调用超限或累计超派生上限即 `E_BUDGET_EXCEEDED` |
| 峰值内存 | ≤ 1.5 GB | 报告 WARN |

GPU 加速只影响墙钟，不改变成本/调用次数口径；报告墙钟时必须注明设备（CPU/GPU）与是否发生回落（§1.8）。

---

## 13. 版本与变更

| 版本项 | 规则 |
|---|---|
| IR `version` | 结构性变更必须升次版本；`3.0` 起 |
| `schemaVersion` | 跟随 `kernel/ir.py` 的 Pydantic 模型；任一字段变更即升 |
| prompt `version` | 任何语义改动必须升版本；每次调用落盘（V-08）。版本号唯一登记处 = `measure/prompt_registry.py::PROMPT_VERSIONS`；`prompts/` 下每个模板都必须登记（`tests/measure/test_prompts.py` 机械核对） |
| provider | 新增 provider **不**升 IR 版本（IR 与厂商无关），但必须升 `promptVersion` 并重跑语料门（V-14） |
| 阈值 | 只能通过提交修改，且提交信息必须写"为什么这次改阈值不算作弊" |
| 模型 | 更换模型必须重跑语料门并在报告里附对比 |

### 13.1 已定与待定

**已定（本规范确立）**

- **四层依赖模型**（§2.0）：L1 `providers` → L2 `measure` → L3 `score` → L4 `writers`，共享 `kernel`；三条数据接缝 S-IF1/2/3；LAY-01..08 由 `tests/test_layers.py` 机械强制；
- provider 抽象层：`providers/base.py` + `caps.py` + `registry.py`，`deepseek_flash` 为唯一实现；
- 四道闸（输出校验的 G1–G4）与 schema-as-code；
- 调用留证（`calls/` + `crops/` + `metrics.json`）；
- prompt 归属各层、稳定前缀以命中 cache；
- **控制台输出契约**（§10）：stdout = NDJSON 事件流、stderr = 日志、`events.ndjson` / `run.log` 落盘；**GUI 只做 spawn + 解析**，不重写逻辑；
- **GPU 加速默认开启**（2026-11-09 用户定，§1.3/§1.8）：有可用 GPU 时加速纯几何 CV，无 GPU 静默回落 CPU；两条路径产物等价，不改变任何业务判据。

### 13.2 GUI 演进（先控制台，后 GUI）

| 阶段 | 形态 | 约束 |
|---|---|---|
| **当前** | 纯控制台 CLI | 输出契约按 §10 定死 |
| 后续 | GUI 薄壳（Electron / Tauri / Web 均可） | 只消费 §10 事件流；**禁止**在 GUI 里实现裁切、验算、装配、写出 |
| 再后续 | 多 provider / 批处理 / 队列 | 复用同一 CLI 与事件契约 |

**判据**：如果一个功能在 GUI 里实现而不是在 CLI 里，它就不算完成——因为控制台版本无法回归它。

**待定**：见 §14 的待审核项；P0 用实测数据回填。

---

## 14. 待审核项（Spec 层的开放点）

| # | 项 | 状态 | 说明 |
|---|---|---|---|
| 1 | `crop.max_measures_per_call`（`target_mp 0.9–1.6` 保留） | **改为 1（用户 2026-10-23）** | 2026-10-17 确认初值为 8；2026-10-23 依据 A/B 实测（1 小节/裁片把"音归错小节"准确率 31.2%→70.8%，调用数 +25%）改为 1。`target_mp` 仍为 1.6 |
| 2 | ~~`read.min_deg_eff = 12`~~ | **已删除（用户 2026-10-19）** | 该键从未接线，WARN 也没有事件载体，随参数清理删除。若以后要做"压缩后有效谱线间距过低"的告警，按 §5.1 重新登记可调参数并补事件，不要直接复活旧键 |
| 3 | `budget.cny_per_8measures = 0.0150` | **已确认（用户 2026-10-18）** | **单位 = 人民币元 / 每 8 小节 / 谷价口径**，四位小数；它是预算闸不是账单。峰价按 2× 折算，闸门一律用谷价归一化，避免"同样的活跑在峰时被判超支" |
| 4 | 技巧枚举 | **已扩为四组（§3.4）** | A 音符级 20 项 / B 拍级 3 项（含互斥规则）/ C 音符类型 1 项 / D 只记录不映射 8 项 |
| 5 | 只支持单声部 | **已确认（用户 2026-10-17）** | 双音/和弦记为同 beat 多 note，仍单声部；>2 声部只保留主声部并记录 |
| 6 | **总小节数** | **已删除（用户 2026-10-18）** | 不读；`measureCount = len(measures)`；相关检查取消（S-06） |
| 7 | **中途换拍号 / 换调号** | **已支持（用户 2026-10-18）** | 拍号/调号改为事件列表；A11/A12 聚类检测兜底（§2.2.3） |
| 8 | **骨架分级** | **已改（用户 2026-10-18）** | P0 拍号+调弦/弦数、P1 调号、P2 速度、P3 曲名/作者；**任何一项读不出都不失败**，按表兜底并记 `skeletonProvenance` |
| 9 | **GPU 加速** | **改为默认开启（用户 2026-11-09）** | 原决策「不上 GPU」（`docs/plan-v3.md` §20-C）作废：有可用 GPU 时默认加速、无 GPU 静默回落 CPU，只用于纯几何 CV（§1.3/§1.8）。实施计划：`docs/superpowers/plans/2026-11-09-aiaomr-v3-gpu-accel.md` |

