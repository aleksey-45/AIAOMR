# AGENTS.md

给在这个仓库里干活的 AI agent 看的说明。人如果要参与，也照这个来。

## 这个仓库是干什么的

把贝斯谱的图片认成 Guitar Pro 5 文件（`.gp5`）。核心做法是一句话：几何定坐标，模型定符号，TAB 定音，程序验算。

当前主范围是 P0（两分钱实测标定参数）与 P1（第 3 类输入从一张图跑到可打开的 `.gp5`）；手机照片、图形界面不在范围。class-5 视频截图自 2026-11-09 起有**页级实验能力**（机械 UI 掩码/帧对齐/拼页；只验收打上花火第 1 页，整曲未承诺），见下 AI 权限边界。

程序最后是一个命令行工具，名字叫 `aiaomr`。终端上它同时输出两条流：标准输出是给机器读的事件（一行一个 JSON），标准错误是给人看的日志。以后的图形界面只读这条事件流，不重写任何业务逻辑。

## 开工前先读这些

1. `docs/spec-v3.md` —— 规范，唯一权威。计划、代码、本文档与它冲突时，以它为准。
2. `docs/superpowers/plans/2026-11-08-aiaomr-v3-machine-first.md` —— 当前这一轮的实施计划（机器主判 + AI 决策层，T0–T8）。每个任务的第一步都是先写一个会失败的测试。更早的 `2026-10-18-aiaomr-v3-console.md` 是上一轮。
3. `docs/plan-v3.md` —— 方案，讲背景与取舍。想知道"为什么要这么设计"再读。
4. 真要调模型之前，读 `src/aiaomr/providers/deepseek_flash/README.md`。

不要凭记忆写代码。拿不准的字段名、错误码、参数值，都回规格里查对应的那一节；规格里没写的东西不要自己发明。

## 目录与依赖方向

代码分四层，依赖只能从上往下指：

- `providers/`（L1）模型接入，**唯一允许发 HTTP 的目录**；
- `measure/`（L2）裁片、**所有模型调用**（全局事实 + 逐小节）、校验返回、变成结构化事实；
- `score/`（L3）定位、骨架**策略**（模型访问经 L2）、验算、终裁、装配；
- `writers/`（L4）中间数据写成文件，只吃 IR。

`kernel/` 是四层共用的纯数据（数据结构、错误码、配置），只能依赖标准库和 pydantic。`events/` 只负责把事件写出去和渲染成人话，不许有业务判断。`cli/` 只做参数解析与阶段编排，也不许有业务判断。

依赖方向由 `tests/test_layers.py` 扫描 import 强制检查，不是靠自觉。

几个"只允许在一处"的规矩：

- 弦号换算只允许两处：TAB/模型 → IR 在 `measure/`，IR → GP 在 `writers/gp5/`。所有 TAB 都是"顶线 = 第 1 弦 = 最高音弦"，这是排版约定，不是"倒置"。
- 厂商字面量（模型名、endpoint、`detail` 取值）只允许出现在 `providers/` 和 `configs/providers/` 里。
- 业务层不许自己发请求，要用模型只能走 `providers`；**模型调用点只允许在 `measure/`（L2）**，`score/` 禁止 import `providers/`。AI 决策层只有两个 L2 入口：`measure/route.py`、`measure/correction.py`。
- `score/locate/` 里 `staff/` 只认五线谱线组、`tab/` 只认 TAB 线组/小节线/数字；把两者配成系统**只允许**在 `system.py`；`tab/digits.py` 扫描数字时不许抹弦线，只用线的大致位置定带范围和弦号。

## 红线

下面这些踩了就是错，不是"风格问题"。

- **GPU 默认开启、无 GPU 静默回落 CPU**（2026-11-09 用户定，spec §1.3/§1.8）：加速只作用于现有纯几何 CV，必须与 CPU 路径产物等价（IR/`.gp5`/中间 JSON 逐字段或 sha 相等），不得改变任何业务判据、阈值与成本口径。GPU 加速后端只允许放在可选 `gpu` extra（懒加载、不得进入 CLI 启动链、缺包/缺驱动时静默回落 CPU；许可证限 MIT/BSD/Apache-2.0）。当前登记：`gpu = cupy-cuda12x==14.2.0`（MIT，约 100 MB wheel），**要求用户自备 CUDA Toolkit 12.x**；**不得附带 `[ctk]` 变体**（GB 级 CUDA 组件），默认安装与发布包不得包含 GPU 依赖。不引入 homr、oemer、Audiveris，也不引入 litellm 这类假装所有模型接口一样的中间层，**不许借 GPU 引入深度模型或本地模型推理**。第三方依赖：pillow、numpy、opencv-python-headless、requests、pydantic、PyGuitarPro、pytest、imagecodecs（BSD-3，快速 PNG 解码），以及可选的 `perf` extra：numba（BSD-2）、scipy（BSD-3）——后者只做性能实验，**必须懒加载、不得进入 CLI 启动链，缺包时回落纯 Python**。只在 Python 3.10 上用来读 TOML 的 `tomli` 保留。不许引入 AGPL 授权的依赖。新增依赖必须同时登记 `pyproject.toml`、`docs/spec-v3.md` §1.4 与本条。
- 不把整页图发给模型；不为看清一个数字单独发一张小图；裁片必须包含完整的谱号区，不包含就不许送出去。
- 不把**全局总小节数**当独立读数，小节总数取实际读到的条数；允许并优先用五线谱上方的**印刷小节号链**（逐系统读到的号）做局部定位分段、装配编号与跨页/跨帧对账，号链冲突只报警不阻断（A7/A9）。
- 模型不许输出 IR、不许写文件；提示词里不许出现真值、`truth.gp` 的内容、任何评测指标。
- 不许用正则从回复里抠 JSON，一律严格 `json.loads`。
- 程序不许自己补音符、补休止、猜时值。模型说看不清就记下来，不许往下编。
- 报警不阻断。真正会停下来的只有三种：图片根本没法用、成本超预算、写出的文件通不过自检。
- 提示词必须拆成"稳定前缀 + 可变后缀"，前缀逐字节不变（为了命中缓存，缓存命中价是未命中的五十分之一）。
- 重试时只回传截断到 500 字以内的错误摘要，不许把上一次的完整回复贴回去。
- 复读必须盲读：只给报警规则和 claim/expected，不许带上一次读出的音符（否则两次读数不独立）。
- 钱的单位只有一个：人民币每 8 小节，闲时价格，四位小数。比较成本一律换算成闲时价。
- 所有 JSON 和 `.gp5` 都先写临时文件再改名。已经付过钱的调用不许重复付，`--resume` 要能接着跑。
- 标准输出只放事件，一行一个 JSON，不许打印自由文本和进度条；`run.finished` 全局恰好一次；序号从 1 连续递增。
- 中文标题必须能按 cp936 编出去，编不进去就报错退出，不许写出乱码。
- 不许硬编码厂商限制，运行时一律取 `min(配置值, caps 值)`。
- 日志、fixture、`calls/*.json` 里不许出现 `DEEPSEEK_API_KEY`。

### AI 权限边界（2026-11-08 起，配套 spec §2.12）

- AI 只允许两类输出：`route`（闭集 opId + 参数 + 置信度 + 理由）与 `correction`（`{measure, beat, field, value, reason}`，字段闭集）；**禁止**输出音符表、拍序列、坐标、整段读数。两类 prompt/schema 与读谱 prompt 物理隔离、版本独立（`route-2`、`correction-2`），登记 `measure/prompt_registry.py`。
- 不把整页图发给 AI，也不为看清一个数字单发小图（缩略图例外未批准）。路由只吃零成本画像特征，纠错只吃机器事实、`images=()`。
- 失败即默认：无 key/超时/schema 非法/低置信 → 回落默认管线 + warning，不阻断（预算超限除外）。
- correction 必须过机器不变量才采纳；route 的 opId 必须在 `OperationRegistry` 闭集内。
- 坏输入（class 1/5/6）：有限机械尝试 → 整首模型读兜底（标低置信 + warning、计预算、仍受裁片/审计约束）；仅预算耗尽或无 key 才拒收。
- 交付：能写出、自检可解析就交付成品；报警/可疑小节/审计告警只记录、不扣成品；`--strict` 才阻断。不交付仅图片不可用、预算耗尽、写文件失败。
- correction 的 `string/fret/mute` 在机器值覆盖（`apply_machine_values`）之前生效，**机器值存在时以机器值为准**；AI 只在机器弃权块处真正补齐。`correction` 字段闭集含 `mute`（correction-2）。
- pre-locate 机械操作（`normalize.deskew`/`normalize.lowres`）由 `PreProfile` 条件触发，**不进入**读管线闭集、不交给 route AI 选择；干净页必须 no-op（四曲 16 artifact sha 不变）；`--until preprocess`。
- `delivery.review_threshold` 只产出 `needsReview` 建议位，**不阻断交付、不改退出码**。
- class-5 视频截图：UI 掩码/小节线闭合、帧对齐/去重属于**机械输入归一化**，不整页发模型；当前只验收打上花火第 1 页，整曲与其它 class-5 页面未承诺（判据/样本见 `docs/detectors.md` class-5 节）。

## 开发环境

- Python 3.10 以上，虚拟环境在仓库根的 `.venv/`。命令用 `.venv/Scripts/python.exe -m ...`（Git bash 里也这么写）。
- 装依赖：`.venv/Scripts/python.exe -m pip install -e ".[dev]"`（`pyproject.toml` 建好之后）。第一次搭环境可以直接装包名。
- 测试：`.venv/Scripts/python.exe -m pytest -q`。跑单个文件：`.venv/Scripts/python.exe -m pytest tests/kernel/test_ir.py -v`。
- Node 只用来跑 alphaTab 审计：`node tools/audit.mjs <文件.gp5>`。没装 Node 时相关测试跳过，不算失败。
- GPU 加速默认自动探测；**没有 GPU 的机器上测试与 CI 必须全绿**，GPU 专项测试一律 `skipif`（`AIAOMR_GPU=0` 可强制走 CPU 路径复现回落）。
- 测试默认离线：`--provider stub` 只读 `fixtures/` 或 `out/<song>/calls/`，不许发网络请求。真实调用只发生在任务 0 和任务 15，而且要先确认 `DEEPSEEK_API_KEY` 在环境里。

## 写代码的规矩

- 先写会失败的测试，跑一遍确认它失败，再动实现。测试用例里直接写死规格里的数字（1.6 百万像素、0.0150 元、cp936 这类），不要写成"大约"。
- 错误一律用 `kernel/errors.py` 里的错误码，不许自己编字符串。错误码和严重级别照规格第 3.3 节。
- 可调参数进 `configs/*.toml` 并登记到规格第 5.1 节；固定值写死成代码常量，按检测器登记到 `docs/detectors.md`（规格 §5.2 只留索引），两处必须一致，`tools/check_detector_docs.py` 会查。代码里不许出现两表之外的魔数。
- 所有时间戳用 UTC，带毫秒；写 JSON 时关掉 ASCII 转义，保证中文原样输出，每写完一行要刷缓冲。
- 命名用英文，注释和文档用中文。句子写通顺，不要电报体。
- 写完一个任务：测试全绿，然后在回答里说明改了哪些文件、测试输出是什么、对应规格哪几条。提交的约定见下面多 agent 一节。
- 提交用约定式前缀（feat / fix / test / chore / docs / refactor），一次提交只做一件事。

### 代码预算（机械检查，`tests/test_code_budget.py`）

预算是硬门槛，口径写在 `tools/code_health.py`，改代码前后都可以直接跑
`.venv/Scripts/python.exe tools/code_health.py`：

- **源文件 ≤400 行**（`src/aiaomr/**/*.py`）。超了就按"原文件瘦身为 facade + 实现搬到新模块"拆，
  原模块继续 re-export 现有名字，保证 `docs/detectors.md` 的 `模块.py::常量名` 引用和现有 import 不破。
- **单函数 ≤100 行**。超过通常说明函数混了多件事，拆成几个纯提取的小函数，不改行为。
- **注释 + docstring 行 / 非空行 ≤25%**（`src/`、`tests/`、`tools/`、`scripts/` 全查；
  非空行 <20 的小文件只查行长）。知识该进 `docs/`，代码里只留"为什么"；压不下就说明
  本该写进文档而不是代码。
- **源码不许跨模块 import 私有名**（下划线开头）。私有名跨模块露出说明边界没切干净：
  抽成公共模块或公共函数，别用 `_name` 当约定。
- 新增模块不得循环 import，不得破坏 `tests/test_layers.py` 的 LAY 规则。

## 多 agent 并行时的规矩

同一个工作区，同一个文件同一时间只许一个 agent 写。并行时按下面的写作用域分工，不要越界：

| 任务 | 允许写的文件 |
|---|---|
| 任务 1 | `pyproject.toml`、`src/aiaomr/__init__.py`、`src/aiaomr/kernel/{ir,contracts,errors}.py`、`tests/kernel/test_ir.py`、`tests/kernel/test_contracts.py`、`tests/test_layers.py` |
| 任务 2 | `src/aiaomr/events.py`、`tests/test_events.py` |
| 任务 3 | `src/aiaomr/kernel/config.py`、`configs/**`、`tests/kernel/test_config.py` |

并行期间的额外规矩：

- **并行阶段不要执行 `git add` / `git commit`。** 三个人共用同一个索引，先后 add 再 commit 会把对方的文件带进自己的提交。做完只报告改了哪些文件，由 Lead 统一提交。

- 提交时只 `git add` 自己作用域内的文件。**禁止** `git add -A`、`git add .`、`git commit -a`，会把别人写了一半的文件带进提交。
- 不要碰别人的文件，也不要跑全仓库格式化或批量替换。要跨作用域改动，先在回答里说明。
- 不要改 `docs/spec-v3.md`、`docs/plan-v3.md` 和计划文件。规格与计划由 Lead 维护；发现写错了，停手报告，不要自己改。
- 计划文件里的勾选框由 Lead 统一勾，agent 不要动。
- 并行跑测试没问题，但不要并行跑会写 `out/` 的端到端测试。

任务 1、2、3 做完之后，后面的任务按编号串行做，不再并行。

## 一个任务算做完的标准

- 计划里该任务的每一步都做了，测试从红变绿；
- 没有越出写作用域，没有碰规格和计划文件；
- 计划里给的 commit message 已经报给 Lead（并行阶段由 Lead 统一提交）；
- 回答里给出了改了哪些文件、跑了什么命令、看到了什么输出——**没跑过的不要说跑过**；
- 如果实现过程中发现规格有问题，单独写一段说明，不要顺手改。

## 遇到不确定的时候

- 字段名、错误码、参数值：查规格对应章节。
- 计划与规格冲突：以规格为准，并在回答里指出冲突在哪。
- 规格自己没说清楚：停下来问 Lead，不要猜着写。
- 不要为了让测试变绿去改阈值、放宽断言、删测试。验收阈值只有任务 15 能按规格第 16 节的例外流程调整。

