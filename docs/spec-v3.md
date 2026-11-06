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
| GPU | **不使用**。禁止依赖 CUDA/onnxruntime-gpu |
| 网络 | 必需（DeepSeek API）；离线时仅 `--provider stub` 可运行 |
| Node.js | 仅用于 alphaTab 审计（`tools/audit.mjs`）；缺失时审计降级为 `skipped` 并在报告里标红 |

### 1.4 依赖（版本必须在 `pyproject.toml` 锁定）

`pillow`、`numpy`、`opencv-python-headless`、`requests`、`pydantic`（schema 以代码为准）、`PyGuitarPro`（LGPL，vendored）、`pytest`（dev）、`tomli`（仅 Python 3.10 读 TOML 用；3.11 起走标准库 `tomllib`）。

**禁止**引入：`homr`、`oemer`、`Audiveris`、任何 AGPL 依赖；**禁止**引入 `litellm` 之类"假装所有 provider 一样"的通用网关（见 §1.7 的教训）。

### 1.5 目录布局（按四层依赖组织）

```
AIAOMR/
├── pyproject.toml
├── src/aiaomr/
│   ├── cli/                   # 唯一入口：参数解析 + 阶段编排（run.py + stage_*.py + bridges/context/budget/control/helpers/reporter/reread/crops/geometry_cache）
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
│   ├── measure/               # 【L2 读谱层】模型调用：骨架事实 + 可疑小节复核
│   │   ├── crop_plan.py       # 裁切规划（1.6 MP；`--resume` 用 crops.json 指纹复用已生成裁片）
│   │   ├── crop_manifest.py   # 裁片指纹清单（crops.json）的读写，与裁切规划分离
│   │   ├── global_facts.py    # 全局事实（拍号/调号/调弦/速度/曲名）的 prompt、请求、严格解析
│   │   ├── structure.py       # 多小节休止结构读（每页 contact sheet，RD-12）
│   │   ├── rhythm_review.py   # 节奏复审请求（AD-06..08 实验线，产品主链不调）
│   │   ├── schema.py          # 小节输出 Pydantic（由 kernel 类型派生）
│   │   ├── read.py            # 编排：取裁片 → 调 L1 → L2/L3/L4 校验 → MeasureResult[]
│   │   ├── align.py           # 几何数字块 ↔ 模型音配对（纯函数）
│   │   ├── convert.py         # 模型输出 → 逐小节事实（弦号换算只在这里做一次）
│   │   ├── prompt_registry.py # prompt 模板 → 版本号注册表（§4.2 / §13，版本唯一真相）
│   │   └── prompts/           # 全局事实 / 结构 / 骨架 / 小节读取 prompt（与 provider 无关的公共部分）
│   │
│   ├── score/                 # 【L3 读谱框架层】页 → 系统 → 小节 → IR
│   │   ├── geometry_measures.py     # 几何逐小节读数（R-22/RD-14）与可疑清单
│   │   ├── rhythm_second_opinion.py # 几何节奏读数 + A1 第二意见 + 几何缓存序列化（AD-09）
│   │   ├── locate/            # 定位：系统/小节网格/裁片坐标
│   │   │   ├── preprocess.py  # 两带共用：二值化、横向线 run、墨迹跨度
│   │   │   ├── system.py      # 唯一配对处：五线组 + TAB 组 → System
│   │   │   ├── page.py        # 一页 → PageSet（编排）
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
| `score/locate/` | L3 | 编排（`page.py`）、两带共用的 CV 原语（`preprocess.py`）、配对（`system.py`） | 任何语义判定、任何 HTTP、把带内部判据写进共用原语 |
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

**职责**：读全局参数与**中途变化点**。**不读总小节数**（由小节网格推导）。

**输入**：首页裁片 + 每个系统的左侧头部裁片（用于发现中途变化），config
**输出**：`Skeleton`（§3.2）
**模型访问**：prompt、请求、严格解析都在 L2 的 `measure/global_facts.py`（S-IF4）；本节只定义"拿到事实之后"的分级、兜底与变化事件。

#### 2.2.1 分级（按"读错的后果"排，而不是按"好不好读"排）

| 级 | 项 | 读不出时 | 为什么是这个级 |
|---|---|---|---|
| **P0** | **拍号**（含中途变化） | 用"小节时值众数"推断（≥3 小节），标 `inferred` | 直接决定 A1；错一个小节后面全错 |
| **P0** | **调弦 + 弦数** | 弦数由定位层数 TAB 线；调弦由 A5 反解（`音高−品位` 众数） | 决定所有 `string/fret → 音高` |
| **P1** | **调号**（含中途变化） | 默认 C（无升降），标 `defaulted` | **不影响最终音高**（音高由 TAB 反解），但错会让 A2 假警报连片，且 GP5 显示错 |
| **P2** | 初始速度、中途速度变化 | 默认 120，标 `defaulted` | 只影响播放，人改代价最小；**能读则读** |
| **P3** | 曲名 / 作者 | 文件名 stem / 空 | 人改代价最小 |
| **—** | ~~总小节数~~ | **不读**：`measureCount = len(measures)`，由定位层推导 | 没有验证机制（旧项目纯声明）、极易读错、且**没有任何用途**——A7 用印刷小节号链就够了 |

#### 2.2.2 规则

| ID | 规则 |
|---|---|
| S-01 | 骨架**必须**由视觉调用产出；P0–P3 缺项按上表兜底，**禁止**因缺项失败 |
| S-02 | 调弦**必须**再由验算层用 `音高 − 品位` 反解验证（A5） |
| S-03 | 调号**不参与**音高计算，只用于 A2 比对与导出显示 |
| S-04 | 拍号/调号是**事件列表**（`{measure, value}`），不是单值；续行系统不印时**继承**上一值 |
| S-05 | **续行系统不印拍号/调号**（旧项目实测：老人与海、打上花火的中段系统都不印）——"没印"**不等于**"变化"，禁止把缺印当变化 |
| S-06 | 总小节数**禁止**读取；一切"总小节数不符"的检查取消 |

#### 2.2.3 中途换拍号 / 换调号的检测（两道，先读后聚类）

**(a) 直接读**：每个系统左侧若出现拍号/调号记号（且该系统不是续行），VLM **必须**读出并生成 `{measure, value}` 事件。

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

**职责**：按 §5 裁切规则生成裁片 → 调 `providers` → 校验 schema → 合并为 `MeasureResult[]`；另外负责**全局事实**（`HeaderFacts` / `KeyFacts`）的模型读取（`global_facts.py`，S-IF4）。**2026-10-26 起重构为几何主判据**：逐小节默认读数由 L3 几何层产出（见 RD-14），本层逐小节模型读取只服务「可疑复核」；全局事实仍由模型读。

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
| RD-12 | **多小节休止必须在骨架阶段判定**：按页把每个系统的谱表带（每行带谱号引用条，上沿 9 格以包住计数数字）拼成 contact sheet；模型返回（页、行、行内显示小节、条数），映射成全局显示小节后存 `Skeleton.multiRest`；score 读小节时**直接跳过**这些显示小节，装配层按 AS-01 展开。**禁止**用"粗横线在中线 / 覆盖率 / TAB 无墨迹"这类像素判据决定哪些小节是休止条 |
| RD-13 | **弦号只许由几何定**：数字落在哪条 TAB 线上由几何扫描（线位置）决定，模型**禁止**输出 `string`；模型只报数字原文与节奏，程序用几何弦号 + 调弦算音高。几何块与模型音按 beat 顺序配对：`tied` 括号块不参与"新弹响"配对，`tieFromPrevious=true` 的音继承前一个音的弦号、不要求有块 |
| RD-14 | **逐小节读数默认由几何层产出**（`score/geometry_measures.py`）：只用几何证据——逐拍节奏（`read_system_rhythm`）+ TAB 机器读数（块弦号 + SVG 字形品数）——生成 `MeasureRead`（逐拍时值/休止、音符弦品、跨小节 tie）。模型逐小节读取**只用于可疑复核**：几何节奏 abstain/拍和错、TAB 字形 abstain、onset 数与发声拍数不一致、拍与 onset 的 x 偏置离群的小节才调模型；复核结果覆盖该小节，其余小节**不调模型**。模型复核失败只报警不阻断（预算超限仍阻断）；失败小节几何又缺音符时记 `unreadable`（装配成休止小节，不补音符）。读数模式由程序按输入类别与几何可疑比例选：类别 **≠3** 或可疑比例 >`MODEL_FALLBACK_RATIO`=0.50 → **整首退回模型逐小节读**（坏输入保底，与旧模型路径同质量）；0 可疑 → 纯几何；其余 → 混合（几何 + 可疑复核）。`read.done`/`judgements.readMode` 记录模式。同一拍内同弦重复音（模型输出错误，GP5 写不进去）后来的丢弃并记 `read.duplicates` 事件；写出前校验也拒绝同拍同弦。几何判不出就记可疑，**不猜**时值/音符。TAB 字形分类跑**两遍自举**：第一遍几何读数当弱种子重分类，两遍不一致的小节只记 `glyph_unstable` warning（不覆盖读数）；装配前仍按 R-14 用机器模板值覆盖（机器读为准） |五线谱连音线由 `find_ties` 检测：TAB 没印数字的连音后半按上一音补齐并标 `tieFromPrevious`（R-21）。几何缓存的键 = 输入 SHA + 拍号 + **版面指纹**（`PageSet` 序列化哈希）；定位结果变了旧几何读数作废，避免按小节号错配。
| RD-15 | **滑弦技巧由几何斜线决定**（R-11 检测 + §3.4 枚举）：`side`/`direction` → `slide_in_from_below`（左+up）、`slide_in_from_above`（左+down）、`slide_out_down`（右+down）、`slide_out_up`（右+up）；写进 `Note.techniques`（写谱时落成 GP5 note effect）。**括号连音块 `(3)` 的括号斜弧不算滑音**（块 `tied=True` 的记号一律排除）；模型不参与 |

**节奏复审（实验，AD-06..AD-08）**：`measure/rhythm_review.py` 是独立入口，只消费 staff-only 裁片（TAB 带抹白）+ 几何参考节奏；输出只有逐拍时值/附点/休止，**不写回 `MeasureRead`、不参与正式读谱**。是否接线由后续计划决定。

### 2.5 `verify` —— 验算与报警（L3）

**职责**：把 `MeasureResult[]` + `PageSet` + `Skeleton` 合成 IR 草稿，并跑 §6 全部不变量。

| ID | 规则 |
|---|---|
| F-01 | 音高 `pitch` **必须**由 `tuning[string-1] + fret` 计算；模型给的 `pitchClaim` 只用于 A2 比对，**不得**直接进入 IR 的权威字段。**例外**：闷音 `dead_note`（TAB 的 `X`）只有品数占位（`fret=0`）、**没有音高**（`pitch=None`），不参与音高计算与 A2 比对 |
| F-02 | **禁止**任何"差额补齐"式写入：不允许程序自己生成 beat 或休止 |
| F-03 | 每条报警**必须**记录 `{rule, measure, claimed, expected, evidence}` |
| F-04 | 报警**不得**阻止导出（与旧项目 `REFUSING TO BUILD` 的关键差异） |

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
| AS-01 | 多小节休止**必须**展开为 N 个空小节，N 来自 A9 的读数；N ≤ 0 必须报警 |
| AS-02 | 反复/房子/D.S./Coda **必须**生成演奏顺序表；音符只写一次，禁止物理重复展开 |
| AS-03 | 小节编号以印刷号优先、累加兜底；冲突报警 A7 |
| AS-04 | 只支持单声部；多声部**必须**只保留主声部并在报告中记录丢弃 |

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
| 多小节休止结构 | L2 | `measure/prompts/structure.md` |
| 骨架（分级） | L2 | `measure/prompts/skeleton.md`（模型访问点在 L2 `measure/global_facts.py`，见 §2.2；L3 只消费 `HeaderFacts`/`KeyFacts`） |
| 调号窄问题 | L2 | `measure/prompts/keysig.md` |
| 节奏复审（实验） | L2 | `measure/prompts/rhythm_review.md` |
| 复读 | L3 | `score/prompts/reread.md`（**P2 预留，未实现**；当前 `cli/reread.py` 复用 L2 `system.md`，盲读只带 claim/expected） |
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

**`system.md` 必须额外注入**（运行时可变量，全部放后缀，V-11）：

- 要读的小节号（IR 连续小节号；多小节休止的显示小节不进读取窗口）；
- 拍号、调号、调弦（每根弦的 MIDI 与音名）、`stringCount`；
- 弦号由几何/程序决定，模型**不要输出** `string`（RD-13）；`pitch` 只作对账，口径见 SP-03
  （低音谱号书写音高比发声音高高一个八度）；
- 有几何证据时注入每个小节的数字块数 claim/expected（`expectedBlockCount`，复读也用它做盲读对账）；
- 若为拆分裁片，注明"左边那条窄条是谱号/调号引用，不属于本段内容"（RD-03）。

**`reread.md` 必须额外注入**：原报警规则、claim/expected。**禁止**携带上一次读出的音符列表或整段响应——复读必须是盲读，否则两次读数不独立，AD-02 的"两次一致就采纳"就没有意义。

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

参数只保留**真正驱动行为、且需要按部署调整**的键。固定值写死成代码常量，登记在 §5.2。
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

### 5.2 固定常量（写死在代码里，不是参数）

| 常量 | 值 | 出处 |
|---|---|---|
| 五线谱上下外拓 | 2 格 deg | `measure/crop_plan.py::_STAFF_PAD_DEG`（RD-11） |
| TAB 上下外拓 | 1 格 deg | `measure/crop_plan.py::_TAB_PAD_DEG`（RD-11） |
| 拆分裁片引用条宽度（回退值） | 40–100 px（按 `4×deg` 取值后 clamp）；正常路径用谱号区字形串右缘，见下面两行 | `score/locate/page.py` |
| 系统开头/结尾装饰判别 | 开头：首间隔 < 0.45×中位小节宽 → 最左侧是系统左框装饰，不产生小节盒，第一小节从系统边线开始；结尾：末间隔 < 0.45×中位小节宽 → 外侧是系统右框/终止线外框，去掉并取内线为最后一小节边界（终止双纵线合为一个边界）；中位宽用除候选间隔以外的间隔估；只作用于首/尾，中间窄间隔走多小节休止端头逻辑 | `score/locate/tab/bars.py::_HEADER_REGION_RATIO`/`_drop_system_start_decoration`/`_drop_system_end_decoration`（R-04） |
| 谱号区右界（`headerX1`） | 第一个真实 `MeasureBox` 左端起：x 窗口 ≤10.5 格、y 带 = 五线谱首末线上下各 0.5 格；按 `staffLines` 中心 ±1 px 抹谱线行后做连通域，块面积 ≥0.02 格²；**右缘触及窗口右边界的块视为被截断的不完整字形，不参与字形串**（其右缘不可信，会把紧邻反复记号的首符头算进谱号区——Клетка m7/m19 回归）；从离系统边线 ≤2.0 格的字形开始，与下一个字形水平间隙 ≤1.1 格就并入（谱号+调号+首系统拍号）；串右缘 + 0.4 格 pad；找不到字形时回退上一行公式（不抛异常） | `score/locate/staff/headers.py::_HEADER_*`（R-12） |
| 行分割灰度阈值 | `clamp(P80 − 60, 60, 200)` | `score/locate/preprocess.py::adaptive_cut` |
| 谱线行合并间隔 | 2 px | `score/locate/preprocess.py::_ROW_MERGE_GAP` |
| 谱线行覆盖率下限 | 0.60 | `score/locate/preprocess.py::line_runs` 默认参数（旧项目实测 0.72 会漏切） |
| 五线谱等距容差 | 0.25 | `score/locate/staff/lines.py::_SPACING_TOL` |
| 符头模板扫描搜索带 | 基础带 = 五条谱线上下各 2.5 格（只限候选中心，模板窗口不裁剪）；带外由加线感知动态带补扫（见下面两行）；`find_noteheads` 支持 `exclude`（图像坐标 bbox 列表，候选中心落入即弃，供 R-19 rest-first 使用） | `score/locate/staff/heads.py::_BAND_PAD_DEG`（R-12） |
| 符头模板尺寸范围 | 候选外接框宽 0.7–1.6 格、高 0.5–1.6 格；模板按 0.5/0.55/0.6 倍宽、0.4/0.45/0.5 倍高、4 个倾角（−25/−15/−5/0°）生成 | `score/locate/staff/heads.py::_HEAD_*`（R-12） |
| 符头线/间位置容差 | 0.25 半格（半格 = deg/2） | `score/locate/staff/heads.py::_GRID_TOL_HALF`（SP-02） |
| 符头模板分下限 | 0.70（低于即弃，不猜） | `score/locate/staff/heads.py::_NCC_MIN` |
| 符头形状校验 | 模板窗口内墨量占比 0.30–0.88、墨迹外接框高/宽跨度 ≥0.60、墨迹强度阈值 0.5 | `score/locate/staff/heads.py::_PATCH_*`（R-12） |
| 符头空心环宽 | 0.24 格 | `score/locate/staff/heads.py::_HEAD_RING_DEG` |
| 空心符头模板（whole/minim） | whole：外 1.60/1.72×0.98/1.00 格、内孔 0.72×0.76 格、倾角 −4/0/4°；minim：外 1.26/1.32×0.88/0.92 格、内孔 1.02×0.46 格（透镜孔）、倾角 −32/−28/−24°；另有"线从中间穿过"的在线变体（线厚 0.06 格）；两族模板分下限 0.65（实心与原空心环仍 0.70）；空心候选测量窗 1.9 格、宽度验收上限 2.1 格（实心仍 0.7–1.6 格） | `score/locate/staff/heads.py::_HOLLOW_*`（R-12） |
| 符头峰值窗口 | 0.35 格（局部极大） | `score/locate/staff/heads.py::_HEAD_PEAK_WIN_DEG` |
| 实心/空心分差 | 两类最高分差 < 2% 判不准（`filled=None`） | `score/locate/staff/heads.py::_HEAD_FILL_MARGIN` |
| 符头去重 | (x,y) 双条件：同 x 且纵向错开 ≤0.4 格才当重复（和弦/八度同 x 保留）；旧 0.8 格 x 去重仅作兼容口径 | `score/locate/staff/heads.py::_ONSET_STACK_DX_DEG`/`_ONSET_STACK_DY_DEG`/`_NMS_DX_DEG`（R-12） |
| 谱线外短横加线检测 | 区域：谱线外 0.4–8.5 格（下方在 TAB 首线前截断）；单行连续暗段长 1.5–3.0 格；纵向厚度 0.06–0.17 格且 ≥2 行；相邻行 x 区间重叠 ≥60% | `score/locate/staff/lines.py::_LEDGER_REGION_DEG`/`_LEDGER_INNER_GAP_DEG`/`_LEDGER_MIN_LENGTH_DEG`/`_LEDGER_MAX_LENGTH_DEG`/`_LEDGER_MIN_THICKNESS_DEG`/`_LEDGER_MAX_THICKNESS_DEG`/`_LEDGER_MIN_ROWS`/`_LEDGER_ROW_OVERLAP`（R-12） |
| 加线感知动态带二次扫描 | 每条加线的局部条带：x ±1.0 格、候选中心 y ±0.8 格；ROI 另加模板半高；与基础带结果按 (x,y) 0.05 格容差去重、取最高分；x 向 NMS 0.8 格口径不变 | `score/locate/staff/heads.py::_LEDGER_SCAN_PAD_X_DEG`/`_LEDGER_SCAN_PAD_Y_DEG`/`_DEDUP_EPS_DEG`（R-12） |
| 符干检测带与按页厚度 | 检测带 = 五线谱上下各 6 格（有 TAB 时下界让开 `tabY0` 以上 1.0 格）；厚度直方图只在五线上下各 1 格内统计横向暗段长度，范围 0.05–0.40 格，无众数时用 0.14 格 | `score/locate/staff/stems.py::_STEM_BAND_PAD_DEG`/`_STEM_TAB_PAD_DEG`/`_THICKNESS_HIST_DEG`/`_THICKNESS_HIST_PAD_DEG`/`_STEM_PAGE_THICKNESS_FALLBACK_DEG`（R-15） |
| 符干候选过滤与配对 | 厚度 0.08–0.30 格、长度 1.2–5.5 格、断口 ≤0.10 格、相邻列合并 ≤0.06 格、斜率 ≤0.15；符干两端连着的"宽行"（横向跨度 >2×符干宽：符头/横梁/加线）先剪掉再量长度；按页厚度众数找到时，候选厚度还要落在页中位厚度的 0.5–2.0 倍内；配符头 |dx| ≤0.85 格、自由端到符头中心 |dy| ≤0.70 格；谱线行按"检测带内横向覆盖 ≥70% 宽"忽略；小节线丢弃 = 长度 ≥90% 谱表高且距小节边界 <0.20 格 | `score/locate/staff/stems.py::_STEM_THICKNESS_DEG`/`_STEM_LENGTH_DEG`/`_STEM_GAP_DEG`/`_STEM_COL_MERGE_DEG`/`_STEM_SLOPE_MAX`/`_STEM_WIDE_ROW_FACTOR`/`_STEM_WIDTH_VS_PAGE`/`_STEM_ATTACH_DX_DEG`/`_STEM_ATTACH_DY_DEG`/`_LINE_ROW_COVERAGE`/`_BARLINE_LENGTH_RATIO`/`_BARLINE_EDGE_DEG`（R-15） ；**长干例外**：末端接着符头（|dx| ≤0.85、|dy| ≤0.70 格）的干允许超过 5.5 格上限、最多 12.0 格（`_STEM_HEADED_MAX_LENGTH_DEG`），无头连接的长竖线仍拒绝 |
| 横梁候选生成 | 3×3 中值 + 3×3 高斯；宽度 ≥0.8 格；厚度 = 像素数/宽度，落在"中位符干厚 × 2.0–4.5"（本页两种梁厚 ≈2.4× 与 3.8×）；**不按斜率过滤**（大跳音程的梁实测斜率到 1.17，斜率不是梁的判据；细长斜笔画由厚度带/贴合挡掉）；只接 1 根符干的候选，整体斜率 >0.50 视为符尾（真梁连 ≥2 根干，单根干上的斜笔画是符尾）；候选必须是**平行带**（上/下沿最小二乘斜率差 ≤ `_BEAM_EDGE_SLOPE_TOL` = 0.30；真梁实测 ≤0.05、被谱线切碎的段 ≤0.17，符尾弯钩 0.44-0.94）；单层兜底要求候选宽 ≥2×厚（紧凑装饰是宽高相近的弯钩，不是梁）；去符干 = 抹掉横向段长度 ≤ 符干厚 + 0.12 格的笔画；**不做闭运算**（本页梁厚 0.5 格、叠层间隙 0.25 格，3×3 闭运算会把叠层粘成一块） | `score/locate/staff/beams.py::_BEAM_SMOOTH_KERNEL_PX`/`_BEAM_THICKNESS_RATIO`/`_BEAM_STEM_ERASE_DEG`/`_BEAM_MIN_ASPECT_RATIO`/`_BEAM_EDGE_SLOPE_TOL`/`_BEAM_SINGLE_SLOPE_MAX`（R-16） |
| 横梁分层与合并 | **按列方向游程分层：黑带 = 梁层，白带 = 层间证据**（相邻黑带的缝 > `_BEAM_ROW_GAP_DEG` 格、扣除已知谱线行后仍为白；白带要出现在 ≥`_BEAM_WHITE_SUPPORT`（0.30）比例的列里才承认这条层边界，否则降为单层；被擦谱线行造成的缝桥接回同一层）；列方向没有白带证据就是单层，**不再按整段厚度倍数猜叠层**（普通单梁与紧贴双梁厚度差 <1.5 px；紧贴双梁按单层处理，属已知限制）；多层时每层厚度必须落在梁厚带内，最多 3 层；同一条梁线的碎段合并条件 = x 重叠 ≥50%（或缺口 ≤0.40 格）、每列中心高度差 ≤一个"期望梁厚"（=中位符干厚 × 3.5）、且合并厚度（像素数 / x 并集宽度）≤ 单层梁厚上限；符干间距 0.8–12 格；线方程归属容差 0.30 格、梁带 2.0 格（3 层叠梁的第三层实测离自由端 1.7 格，旧 1.2 格会漏） | `score/locate/staff/beams.py::_BEAM_ROW_GAP_DEG`/`_BEAM_WHITE_SUPPORT`/`_BEAM_MERGE_GAP_DEG`/`_BEAM_MERGE_OVERLAP`/`_BEAM_EXPECTED_THICKNESS_RATIO`/`_BEAM_MAX_LAYERS`/`_BEAM_GAP_DEG`/`_BEAM_ATTACH_TOL_DEG`/`_BEAM_BAND_DEG`（R-16） |
| 横梁列方向分层与同层守卫 | 列方向按**白带证据**分层：`column_bands` 逐列切黑带（缝 > `_BEAM_ROW_GAP_DEG` 格才算新带；擦线行造成的缝桥接），`legal_layer_count` 从最高黑带数往下取第一条支撑 ≥ `_BEAM_WHITE_SUPPORT` 的层数（N=1 永远合法）；`column_stroke_layers` 只在该层数 ≥2 时输出层，证据不足返回空（单层）。跨谱线碎段合并厚度 = 两段像素数 / x 并集宽度；同 stem 中心线差 ≤ `_BEAM_SAME_LAYER_RATIO`（0.6）× 期望梁厚视为同一层、只记 x 更宽段 | `score/locate/staff/beam_layers.py::column_bands`/`legal_layer_count`/`column_stroke_layers`；`score/locate/staff/beams.py::_BEAM_WHITE_SUPPORT`/`_BEAM_SAME_LAYER_RATIO`；同层守卫 `beams.py::_guard_same_layer`（R-16） |
| 符尾窗口与钩数 | 自由端右侧 0.05–1.40 格、上下各 1.80 格（窗口左边界再向符干外留 0.30 格，供函数在窗口里找到符干列）；谱线行（横向覆盖 ≥70% 宽，复用 `score/locate/staff/raster.py::LINE_ROW_COVERAGE`）整行忽略、符干自身列抹掉；一段钩：最小墨块 0.06 格²、最小宽 0.15 格、最小高 0.50 格（0.42 格小方点/圆点不是钩；真符尾钩高 1.0-1.3 格）、行合并 0.15 格；横向铺满窗口（>1.30 格宽）的扁平段是横梁/谱线残留，不算钩；最多 3 钩 | `score/locate/staff/flags.py::_FLAG_DX_DEG`/`_FLAG_WINDOW_DEG`/`_FLAG_DY_DEG`/`_FLAG_STEM_MARGIN_DEG`/`_FLAG_MIN_AREA_DEG2`/`_FLAG_MIN_WIDTH_DEG`/`_FLAG_MIN_HEIGHT_DEG`/`_FLAG_ROW_MERGE_DEG`/`_FLAG_MAX_HOOKS`（R-17） ；**跨刻印补充**：窗口朝符干一侧 = `_FLAG_FLAG_SIDE_RATIO` × 该符干长度；钩数在"贴自由端最大墨迹团"内用"行内横向段数 max / 纵向笔画层数 max"（谱线行桥接、每笔 ≥ `_FLAG_STROKE_MIN_ROWS_DEG=0.056` 格、笔画层数 ≥ `_FLAG_STROKE_SUPPORT_COLS_DEG=0.085` 格的支持；deg=35.5 时 =2 行/3 列）计数，单段=1、高<宽=横梁残片 0、认不出=None。常量：`_FLAG_FLAG_SIDE_RATIO=0.90`、`_FLAG_STROKE_MIN_ROWS=2`、`_FLAG_STROKE_SUPPORT_COLS=3` |
| 附点候选与左邻校验 | 独立小连通域（只去谱线行、不做结构掩膜）；面积 0.005–0.30 格²、边长 0.25–0.50 格、长宽比 0.5–2.0、填充率 ≥0.50（细弧碎片填充约 0.21）；点中心到左邻右缘 0.08–1.30 格、dy ≤0.55 格（休止锚点改按字形外接框纵向范围）；左邻必须是符头/休止或该点所属音符自己的 stem/beam/flag（结构→符头映射），否则丢弃；与符尾墨迹 bbox 外扩 0.12 格相交**且**紧贴被擦谱线行 ±1 px 的候选是跨线切断的符尾端头，丢弃；一个点只配一个锚点；**第二点禁用**（语料无双附点样本，恢复条件见 R-18） | `score/locate/staff/dots.py::_DOT_DX_DEG`/`_DOT_DY_DEG`/`_DOT_MIN_AREA_DEG2`/`_DOT_MAX_AREA_DEG2`/`_DOT_MAX_SIDE_DEG`/`_DOT_MIN_SIDE_DEG`/`_DOT_ASPECT`/`_DOT_LEFT_PAD_DEG`/`_DOT_FLAG_CLEAR_DEG`/`_DOT_LINE_ROW_PAD_PX`/`_DOT_FILL_MIN`（R-18） |
| 休止检测带与尺寸 | 检测带 = 五线上下各 0.5 格（有 TAB 时下界再让开 `tabY0` 以上 1.0 格）；**只忽略已知谱线行（`staffLines` 中心 ±1 px）**，不用"整行覆盖"判据（多小节休止条本身能横跨大半个带）；字形高 1.0–3.6 格、宽 0.35–1.7 格、面积 ≥0.02 格² | `score/locate/staff/rests.py::_REST_BAND_PAD_DEG`/`_REST_TAB_PAD_DEG`/`_REST_LINE_ROW_PAD_PX`/`_REST_H_DEG`/`_REST_W_DEG`/`_REST_MIN_AREA_DEG2`（R-19） |
| 休止碎片合并与两阶段裁决 | x 重叠 ≥45%、纵向间隙 ≤0.60 格；贴线容差 0.30 格；**跨出五线之外**（外扩 0.30 格）的块不是休止；**符干/带干符号**：连续 ≥3 列、每列墨迹（≤0.60 格间隙合并后）占块高 ≥80%、相邻列行程首尾差 0 px → 排除（八分音符的干+尾会被连成一块）。上下文排除（与符头净空 0.70 格、与符干/横梁净空 0.30 格）改由 `settle_rests` 按类别执行：`bar` 豁免；`rect_sits`/`rect_hangs` 只做结构否决、且优先于符头（rest-first 屏蔽框 = 其外接框，`rests.py::exclusion_boxes`）；`squiggle`/`hook` 只做符头否决；`unknown` 两者都做 | `score/locate/staff/rests.py::_REST_MERGE_OVERLAP`/`_REST_MERGE_GAP_DEG`/`_REST_LINE_SNAP_DEG`/`_REST_HEAD_CLEAR_DEG`/`_REST_STRUCTURE_CLEAR_DEG`/`_REST_INSIDE_PAD_DEG`/`_REST_STEM_MIN_COLUMNS`/`_REST_STEM_COLUMN_FILL`/`_REST_STEM_ALIGN_PX`（R-19） |
| 休止类别判据 | `rect`：宽 0.8–1.6 格、高 0.18–0.60 格、填充 ≥0.82（整小节休止实测 0.845，其 bbox 含被擦谱线行）、宽高比 ≥1.8（半休止 41/19=2.16、全休止 40/21≈1.9，旧 2.0 漏全休止）；下沿贴**中线** = `rect_sits`、上沿贴**第 4 线** = `rect_hangs`，没贴到该贴的线（多为梁片）丢掉（本页半休止 41×19 px）；`squiggle`：高 ≥2.0 格且高宽比 ≥1.30（本页四分/附点四分休止 ~107 px 高）；`hook`：按最左墨迹相对主体左缘凸出 0.30 格的连续行段数数钩 1–3，同一钩的行段间隔 ≤2 行（本页八分休止 60 px 高）；`bar`：贯穿 ≥50% 盒宽、高 ≤2.5 格（本页休止条 627×69 px，含两端竖衬线）；**细直斜线**（滑弦/连音斜标）不是休止：主轴与水平 30–75°、墨迹到主轴 ≤0.12 格、长度 ≥0.9 格（六兆年 m31 的斜标 42×43 px、53° 曾被数成 2 钩 16 分休止，使小节假 overfilled）；认不准且宽 ≥0.60 格的给 `unknown`（更窄的竖条/旗笔画不是休止字形，直接丢） | `score/locate/staff/rests.py::_REST_RECT_W_DEG`/`_REST_RECT_H_DEG`/`_REST_RECT_FILL_MIN`/`_REST_RECT_ASPECT_MIN`/`_REST_SQUIGGLE_H_DEG`/`_REST_QUARTER_ASPECT_MIN`/`_REST_HOOK_PROTRUDE`/`_REST_HOOK_ROW_GAP_PX`/`_REST_BAR_WIDTH_RATIO`/`_REST_BAR_H_DEG`/`_REST_UNKNOWN_MIN_W_DEG`/`_REST_SLASH_ANGLE_DEG`/`_REST_SLASH_STRAIGHT_DEG`/`_REST_SLASH_MIN_LEN_DEG`（R-19） |
| 节奏复审裁片抹白 | TAB 带从"TAB 顶线上方 0.50 格"起整片抹白；谱号区/五线谱带/谱表下方加线不得抹；没有 TAB 带时整片保留 | `measure/rhythm_review.py::_RHYTHM_REVIEW_TAB_MASK_PAD_DEG`（AD-06） |
| 临时记号定位窗口 | 符头外接框左边缘向左 0.0–1.3 格（近端 0.0：GP 导出的记号右缘贴符头；符头墨迹由"不与符头外接框重叠 + 不贴窗口边界"守卫排除）、y±0.75 格；块宽 0.15–1.2 格、高 0.35–1.6 格、面积 ≥0.03 格²、y 中心差 ≤0.45 格、与已检出符头间距 0.1 格；谱线行按横线跳过（左右各看 2 格）；窗口"背景亮度"取 90 分位（中位数会被紧贴的记号墨迹拉黑） | `score/locate/staff/accidentals.py::_ACCIDENTAL_*`（R-13、SP-05） |
| 临时记号模板扫描 | 字形画布：锚点（字形右边缘、音高 y）左 1.55 / 右 0.20 / 上 1.95 / 下 1.60 格；谱线行忽略带 0.06 格 + 1 px；模板 3× 超采样、墨迹阈值 0.5；尺度 0.82–1.16、平移 ±0.2/±0.1/0 格 | `score/locate/staff/accidentals.py::_GLYPH_*`（R-13） |
| 临时记号结构判据 | 字形高 2.0–3.4 格、宽 ≤1.35 格；竖笔列：高墨占比 ≥0.72、列合并 2 px、宽 0.06–0.40 格、列位置 −1.15～−0.05 格；两根竖笔对齐容差 0.30 格、错位判定 ≥0.40 格（1 根竖笔=降号、2 根齐平=升号、2 根上下错位=还原号）；NCC 下限 flat 0.42 / sharp 0.55 / natural 0.55 | `score/locate/staff/accidentals.py::_STROKE_*`、`_TALL_STROKE_RATIO`、`_*_NCC_MIN`（R-13） |
| 临时记号模板几何 | flat 高 2.42 格、sharp 高 2.79 格、natural 高 2.70 格；竖笔/横笔/弧肚的相对坐标见模块常量（单位格） | `score/locate/staff/accidentals.py::_FLAT_SHAPE`、`_SHARP_SHAPE`、`_NATURAL_SHAPE`（R-13） |
| A1 节奏第二意见读数带 | 几何节奏读数按系统把页图裁到谱线上下各 8 格（有 TAB 带时下界截到 `tabY0` 前一行）；任务数 >2 时按系统分进程并行（进程数 = min(系统数, CPU 数)），≤2 时本进程串行 | `score/rhythm_second_opinion.py::_SECOND_OPINION_BAND_DEG`/`_SECOND_OPINION_SERIAL_TASKS`（AD-09） |
| 临时记号配符头 | 字形中心与符头中心 dy ≤0.45 格、横向在符头左 0.05–1.55 格内、一个字形只配一个符头（取最近） | `score/staff/read.py::_ACCIDENTAL_MATCH_*`（SP-05） |
| 低音谱号最下线 | 书写音高 G2（MIDI 43）、`clefTranspose = −12` | `score/staff/pitch.py::_BASS_CLEF_BOTTOM_STEP`（SP-03） |
| TAB 线数 | {4,5,6} | `score/locate/tab/lines.py::TAB_COUNTS` |
| TAB 等距容差 | 0.25 | `score/locate/tab/lines.py::_TAB_SPACING_TOL` |
| TAB 线距下限 | >1.2×五线距 | `score/locate/system.py::_TAB_SPACING_RATIO` |
| 五线组与 TAB 组间隔 | 2–20 deg | `score/locate/system.py::_TAB_GAP_MIN_DEG` / `_TAB_GAP_MAX_DEG` |
| 反复记号线距上限 | 2 deg | `score/locate/tab/bars.py::_REPEAT_GAP_DEG`（符号内部间距；Клетка 实测 0.77 deg，四首最小真小节 12.87 deg） |
| 反复记号圆点 | 外接框 ≤0.8 deg、面积 ≥6 px、落在 1.5 / 2.5 deg 两行（行容差 0.35 deg） | `score/locate/tab/bars.py::_REPEAT_DOT_*` |
| TAB 数字扫描 | 灰度跨度 ≥8；带外扩 0.5 弦距；字形宽 0.15–0.80、高 0.45–1.00、面积 ≥0.03 弦距²；两位合并间隙 0.35；定弦容差 0.5 弦距；单块字形数 ≤2 | `score/locate/tab/digits.py::_*`（不抹弦线，只用线位置定弦） |
| TAB onset x-anchor | 同小节 onset = 数字块中心页面 x 单链聚类（相邻块 ≤0.35 格）；Δx 偏置 = 单弦 onset × ±1.5 格内唯一符头 1:1 配对中位数（样本 ≥3，否则 0）；命中半径 ±0.9 格；期望头数 = 不同弦数；`read_tab_facts` 的块字典带页面坐标 `x/xLeft/xRight`（`page_x = crop.left + crop_x / 裁片宽 × (crop.right − crop.left)`） | `score/verify/onset_anchor.py::_ONSET_*`、`score/tab/read.py::page_x_to_crop`/`crop_x_to_page`（R-20） |
| 缺口窄窗二次扫描（R-20 补扫） | 每个缺口 onset 的窄窗：x = onset.x+Δx 偏置 ±0.6 格、y = 谱线上下各 8.5 格（下方在 `tabY0` 前截断）；ROI 按最大模板半宽/半高外扩但候选中心必须落在窗口内；窄窗去重 (x,y) 双条件 |Δx|、|Δy| ≤0.4 格（只用于窄窗，全局 x-NMS 0.8 格不变）；补回头与已检出头按 (x,y) 0.05 格合并，补不出仍进 `still_missing` | `heads.py::find_noteheads_in_window`/`_ONSET_STACK_DX_DEG`/`_ONSET_STACK_DY_DEG`、`onset_anchor.py::_ONSET_SCAN_PAD_X_DEG`/`_ONSET_SCAN_PAD_Y_DEG`/`_DEDUP_EPS_DEG`（R-20） |
| 密集段补充 anchor（逐字形） | 某小节逐字形数 > 块覆盖字形数时，把 `scan_digit_glyphs` 的逐字形 x 当补充 anchor（仅作窗口搜索提示，不进主 anchor 证据；括号按 `_GLYPH_*` 数字字形范围过滤） | `score/locate/tab/digits.py::DigitGlyph`/`scan_digit_glyphs`、`score/verify/onset_anchor.py::onsets_of_glyphs`/`supplementary_onsets`（R-20） |
| 补充 anchor 窗口宽度例外 | 邻头贴连污染时宽度上界 3.0 格、位置保留、宽度截回常规验收上界；高度/NCC/形状/线网格/实心空心不变；仅 merged_aware=True | `score/locate/staff/heads.py::_ONSET_MERGED_WIDTH_MAX_DEG`（R-12/R-20） |
| TAB 括号品数 | 细窄字形宽 ≤0.35 弦距、高 ≤1.60 弦距；左右各一个括号夹住的数字块标 `tied`，括号不计字形数 | `score/locate/tab/digits.py::_PAREN_*` |
| 字形切分尺寸 | 宽 0.12–0.90 弦距、高 0.45–1.05 弦距、面积 ≥0.025 弦距²；**局部投票擦线**：线厚=裁片线行暗列纵向行程 20 分位（实测参数；无墨退化 1 px），只在线行 ±1 行走廊擦「列向行程 < `_LINE_KEEP_RUN_RATIO`(3.0)×线厚」的像素，数字竖笔画保留，**不做闭运算**；每块 1–2 个字形 | `score/locate/tab/glyphs.py::_GLYPH_*`、`_LINE_KEEP_RUN_RATIO`（R-14） |
| 字形归一化 | 等比 letterbox 到 16×24 画布、高斯 σ=0.8、余弦相似度 | `score/locate/tab/glyphs.py::_CANVAS_WIDTH`/`_CANVAS_HEIGHT`/`_BLUR_SIGMA`（R-14） |
| 字形库投票 | kNN k=5（类内 top-k 相似度均值）、每类 ≥3 样本、accept score 0.80、accept margin 0.02；不足 → abstain | `score/locate/tab/glyphs.py::_KNN_K`/`_MIN_SAMPLES_PER_CLASS`/`_ACCEPT_SCORE`/`_ACCEPT_MARGIN`（R-14） |
| 字形库清理 | 类 medoid 相似度 <0.55 的样本删除（一轮）；类样本 ≤3 不动 | `score/locate/tab/glyphs.py::_CLEAN_MEDOID_SIMILARITY`（R-14） |
| 字形标签集 | `0`–`9` 与 `X`（闷音/哑音）：同一分类链；X 是闷音占位（只记品数槽位、没有音高，dead_note） | `score/locate/tab/glyphs.py::DIGIT_LABELS`/`MUTE_LABEL`（R-14） |
| 字形模板资产 | `assets/glyphs/*.svg`（GP 导出谱面共用的刻印字体；标签来自真值审计后的干净字形，X 来自真实闷音样本）；单套、不做字体判定 | `score/locate/tab/glyph_svg.py::DATA_DIR`（R-14） |
| 字形模板渲染 | SVG 画布 `100×100`、渲染高 `64 px`；每类加 3 个笔画粗细先验（阈值 0.30/0.50/0.70） | `score/locate/tab/glyph_svg.py::SVG_CANVAS`/`RENDER_HEIGHT`、`glyphs.py::GlyphLibrary.add_priors`（R-14） |
| 几何读数 onset↔拍配对 | 按 x 顺序对齐 onset 与发声拍；TAB 数字与符头的**系统 x 偏置**取各组差值中位数，个别拍偏离中位偏置超过 `BLOCK_BEAT_DX_DEG`=0.9 格即记未配（不猜） | `score/geometry_measures.py::BLOCK_BEAT_DX_DEG`（RD-14） |
| 读数模式切换阈值 | 几何可疑比例 > `MODEL_FALLBACK_RATIO`=0.50 或输入类别 ≠3 时，整首退回模型逐小节读 | `cli/stage_read.py::MODEL_FALLBACK_RATIO`（RD-14） |
| 定位墨迹判据 | 检测用灰度只认**无彩**墨迹：RGB 通道差 > `_CHROMA_MAX`=40 的像素当白底（视频进度条/高亮底色/水印不是墨迹） | `score/locate/page.py::_CHROMA_MAX`（R-04 补充） |
| 连音线检测 | 同音高 \|Δy\|≤0.30 格、间距 0.8–12 格、符干反侧 0.20–0.70 格基线、弧高 0.15–1.00 格、二次弧采样（中间 60%，邻域半径 `_TIE_WINDOW_DEG`=0.10 格）命中≥0.65；命中后一符头标 tie | `score/locate/staff/ties.py::_TIE_*`（R-21） |
| 几何读数滑弦挂接 | 斜线挂到哪个 onset 的 x 容差 `SLIDE_ATTACH_DX_DEG`=0.60 格；括号连音块上的斜线不算滑音 | `score/geometry_measures.py::SLIDE_ATTACH_DX_DEG`（RD-15） |
| 几何读数 onset 聚类 | 同小节内 TAB 块按 x 单链聚类，相邻块间距 ≤ `ONSET_CLUSTER_DX_DEG`=0.35 格算同一 onset（同 R-20 口径） | `score/geometry_measures.py::ONSET_CLUSTER_DX_DEG`（RD-14） |
| TAB 机器读 | `read_tab_facts(reads=None)`：SVG 模板 + 几何弦号直接出每块 `(弦号, 品数/X/tied)`；不做模型调用，也不做 medoid 清理；可疑块 = 模板 abstain / 字形数与块不符。装配前 `apply_machine_values` 用机器值覆盖模型 fret/digit/pitch（abstain 保留模型值，不猜；闷音 X → dead_note: fret=0、pitch=None；连音后半无块时继承前音） | `score/tab/read.py::read_tab_facts`/`apply_machine_values`（R-14） |
| TAB 盲读复读 | 候选 = A8b 报警小节 + 机器模板 abstain 所在小节 + 模型 unreadable 小节；复读沿用原小节裁片（含谱号区、不再放大），提示词带拍号/调弦 + **几何块数（claim/expected）**，**不带上一次读数**（盲读）；采纳条件 = 复读音数与机器块数一致（连音后半可无块），否则保留原读。事件 `reread.started`/`reread.finished`（alarmId=`tab:<小节>`、`callId`、`changed`） | `score/tab/reread.py::candidate_measures`/`merge_reread`、`cli/reread.py` 与 `cli/stage_verify.py`（AD-01 的 TAB 子集） |
| 调号映射 | 骨架调号（`BbMajor`/`F#Minor`/`Bbm`）→ PyGuitarPro 属性名（`BMajorFlat`/`FMinorSharp`/`BMinorFlat`）；映射不了 → validate 报 `E_BUILD_VALIDATE` | `writers/gp5/writer.py::_gp_key_name`（§4.3） |
| TAB 连音一致性 | 机器改值后，`tieFromPrevious` 必须接同弦同品的上一个音；否则断开 tie（不写非法延音） | `score/tab/read.py::apply_machine_values`（R-14） |
| 数字周围斜线 | 角度 20°–75°、长度 ≥0.5 弦距、到数字横向间隙 ≤1.2 弦距；线段与数字块重叠 >50% 不算 | `score/locate/tab/slides.py::_SLIDE_*`（R-11） |
| 多小节休止结构读 | 每页 contact sheet 目标 1.2 MP；每行上沿 9 deg、下沿 1 deg；行=系统，模型返回（行，行内显示小节，条数）；输出上限 800 tokens（`_STRUCTURE_MAX_TOKENS`） | `measure/structure.py::_TOP_PAD_DEG` / `_BOTTOM_PAD_DEG` / `_TARGET_MP` / `_STRUCTURE_MAX_TOKENS`（RD-12） |
| 骨架头部 / 调号窄图输出上限 | 1500 / 600 tokens（固定常量，不按小节数估） | `measure/global_facts.py::_SKELETON_MAX_TOKENS` / `_KEYSIG_MAX_TOKENS` |
| TAB 数字墨迹包含 | 干净单字形当模板；模板墨迹被覆盖 ≥0.90 即认数字（多余墨迹不扣分）；尺寸上限 3.0×2.2 格、面积 0.80 格²；同域多数字 NMS 0.5 格 | `score/locate/tab/digits.py::_TEMPLATE_*` |
| GP5 文本编码 | `cp936` | `writers/gp5/writer.py::ENCODING` |
| 记账精度 | 0.0001 | `kernel/config.py::_MONEY_QUANT` |
| 模型名 / 重试次数 | `deepseek-flash` / 2 / 5 | `providers/deepseek_flash/caps.py` |
| 谱线厚度上限 | 25 px | **待接线**：原 `locate.max_line_thickness_px` 键已删除；当前代码仍用 `2.5×P25` 动态代理，修复方案见 `docs/threshold-audit.md` X2 |

**禁止**在代码中出现未列入 §5.1 或 §5.2 的魔数。新增**可调参数**必须先进 §5.1；
新增**固定常量**必须登记 §5.2、写明出处，并补一条锁住该值的测试。

---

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
| A7 | 印刷小节号严格递增且与累加一致 | 报警 |
| A8 | 字形模板标签 == 模型 `fret`（标签来自 R-14 的自举字形库；`X` 与数字同样按标签相等对账；标签长度与 `digit` 字符数不一致时不比较，交给计数检查） | 报警 |
| A8b | 几何字形块数 == 模型音数（按"块↔音单调配对"判：还有未配对的块、或有未配对且不是连音后半的音 → 报警；连音后半没有新块不算漏读）。用来抓 A8 抓不到的"整音漏读/多读" | 报警 |
| A9 | 多小节休止条数 > 0 | 报警 |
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
| 审计失败 | `.gp5` 已产出并保留：默认 `build.audit.failed=true`、发 `audit.failed` 警告、退出码 0；`--strict` 时退出码 2 |

**唯一硬停止条件**：输入不可用、成本超限、写出校验失败。其余一律"记录 + 继续"。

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
| `run.finished` | 任何结束（含阻断） | `status`（ok/failed/aborted）、`exitCode`、`gp5`、`seconds`、`cny`、`artifacts[]`；失败时另有 `block{stage,error,reason,location,suggestions[]}`、`spentCny`、`spentCnyPer8`、`resumable`（见 §7.1.1） |
| `run.aborted` | 收到 SIGINT/SIGTERM | `signal`、`stage`、`partialArtifacts[]` |

**ingest 级**

| event | 何时 | `data` |
|---|---|---|
| `input.registered` | 每个输入文件 | `file`、`sha256`、`width`、`height`、`mp` |
| `input.rejected` | 不可用 | `file`、`error`、`reason` |

**locate 级**

| event | 何时 | `data` |
|---|---|---|
| `locate.page` | 每页 | `file`、`systems`、`deg` |
| `locate.system` | 每个系统 | `system`、`page`、`measures`、`y0/y1`、`tabLines[]`、`deg`、`warn?` |
| `locate.done` | 阶段结束 | `systems`、`measures`、`durationMs` |

**skeleton 级**

| event | 何时 | `data` |
|---|---|---|
| `skeleton.done` | 一次调用后 | `title`、`artist`、`tempo`、`tuning[]`、`stringCount`、`timeSignature`、`measureCount`、`defaulted[]` |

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
| `read.done` | 阶段结束 | `systems`、`measures`、`calls`、`emptyReturns`、`cny`、`durationMs` |

**verify / adjudicate 级**

| event | 何时 | `data` |
|---|---|---|
| `alarm.raised` | 每条报警 | `alarmId`、`rule`（A1…A10）、`measure`、`claimed`、`expected`、`crop` |
| `reread.started` / `reread.finished` | 报警复读 | `alarmId`、`callId`、`changed` |
| `adjudicate.call` / `adjudicate.done` | 终裁 | `alarmId`、`final`、`reason`、`overrode`（`read`/`locate`/`null`）、`callId` |
| `verify.done` | 阶段结束 | `alarms`、`byRule{}`、`durationMs` |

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
| 0 | 成功（`.gp5` 已写出；审计未通过时默认也只记 `warnings=["E_AUDIT"]`，`--strict` 下才算失败） |
| 1 | 输入不可用 / 阶段级失败（见 §3.3、§7） |
| 2 | 工具故障（模型调用、写出、审计） |
| 3 | 成本超限（`E_BUDGET_EXCEEDED`） |
| 130 | 被 SIGINT 中断 |

中断时**必须**先打印 `run.finished`（`status=aborted`）或 `run.aborted`，已写出的产物保留（GUI 可提示"部分完成"）。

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
- **控制台输出契约**（§10）：stdout = NDJSON 事件流、stderr = 日志、`events.ndjson` / `run.log` 落盘；**GUI 只做 spawn + 解析**，不重写逻辑。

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
