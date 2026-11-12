# AGENTS.md

给在这个仓库里干活的 AI agent 看的说明。人如果要参与，也照这个来。

## 这个仓库是干什么的

把贝斯谱的图片认成 Guitar Pro 5 文件（`.gp5`）。核心做法是一句话：几何定坐标，模型定符号，TAB 定音，程序验算。

当前主范围是 P0（两分钱实测标定参数）与 P1（第 3 类输入从一张图跑到可打开的 `.gp5`）；手机照片、图形界面不在范围。class-5 视频截图自 2026-11-09 起有**页级实验能力**（机械 UI 掩码/帧对齐/拼页；只验收打上花火第 1 页），2026-11-10 起有**整曲 4 帧拼页实验能力**（只覆盖打上花火这 4 帧，验收口径与 truth 分工见 `docs/current-state.md`；其它 class-5 页面/整曲未承诺），见下 AI 权限边界。

程序最后是一个命令行工具，名字叫 `aiaomr`。终端上它同时输出两条流：标准输出是给机器读的事件（一行一个 JSON），标准错误是给人看的日志。以后的图形界面只读这条事件流，不重写任何业务逻辑。

## 开工前先读这些

1. `docs/spec-v3.md` —— 规范，唯一权威。计划、代码、本文档与它冲突时，以它为准。
2. `docs/superpowers/plans/2026-11-08-aiaomr-v3-machine-first.md` —— 当前这一轮的实施计划（机器主判 + AI 决策层，T0–T8）。每个任务的第一步都是先写一个会失败的测试。更早的 `2026-10-18-aiaomr-v3-console.md` 是上一轮。
3. `docs/plan-v3.md` —— 方案，讲背景与取舍。想知道"为什么要这么设计"再读。
4. 真要调模型之前，读 `src/aiaomr/providers/deepseek_flash/README.md`。
5. 质量门禁与测试瘦身/删代码规则：`docs/quality-audit-2026-11-10.md`（§9 是删测试的判定规则：不删 golden/错误码/幂等/不变量；只删重复、隐含、实现细节、不可达输入）。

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

- 不用 GPU，不引入 homr、oemer、Audiveris，也不引入 litellm 这类假装所有模型接口一样的中间层。第三方依赖：pillow、numpy、opencv-python-headless、requests、pydantic、PyGuitarPro、pytest、imagecodecs（BSD-3，快速 PNG 解码），以及可选的 `perf` extra：numba（BSD-2）、scipy（BSD-3）——后者只做性能实验，**必须懒加载、不得进入 CLI 启动链，缺包时回落纯 Python**；dev-only 的 `ruff`（MIT，lint/format）只做静态检查，不 import、不进运行时/CLI 启动链。只在 Python 3.10 上用来读 TOML 的 `tomli` 保留。不许引入 AGPL 授权的依赖；GPU 仍然禁用。新增依赖必须同时登记 `pyproject.toml`、`docs/spec-v3.md` §1.4 与本条。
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

- AI 只允许两类输出：`route`（闭集 opId + 参数 + 置信度 + 理由）与 `correction`（`{measure, beat, field, value, reason}`，字段闭集）；**禁止**输出音符表、拍序列、坐标、整段读数。两类 prompt/schema 与读谱 prompt 物理隔离、版本独立（`route-2`、`correction-3`），登记 `measure/prompt_registry.py`。
- 不把整页图发给 AI，也不为看清一个数字单发小图（缩略图例外未批准）。路由只吃零成本画像特征，纠错只吃机器事实、`images=()`。
- 失败即默认：无 key/超时/schema 非法/低置信 → 回落默认管线 + warning，不阻断（预算超限除外）。
- correction 必须过机器不变量才采纳；route 的 opId 必须在 `OperationRegistry` 闭集内。
- 坏输入（class 1/5/6）：有限机械尝试 → 整首模型读兜底（标低置信 + warning、计预算、仍受裁片/审计约束）；仅预算耗尽或无 key 才拒收。
- 交付：能写出、自检可解析就交付成品；报警/可疑小节/审计告警只记录、不扣成品；`--strict` 才阻断。不交付仅图片不可用、预算耗尽、写文件失败。
- correction 的 `string/fret/mute` 在机器值覆盖（`apply_machine_values`）之前生效，**机器值存在时以机器值为准**；AI 只在机器弃权块处真正补齐。`correction` 字段闭集含 `mute`（correction-2 起，当前 correction-3）。
- pre-locate 机械操作（`normalize.deskew`/`normalize.lowres`）由 `PreProfile` 条件触发，**不进入**读管线闭集、不交给 route AI 选择；干净页必须 no-op（四曲 16 artifact sha 不变）；`--until preprocess`。
- `delivery.review_threshold` 只产出 `needsReview` 建议位，**不阻断交付、不改退出码**。
- class-5 视频截图：UI 掩码/小节线闭合、帧对齐/去重、机械拼页属于**机械输入归一化**，不整页发模型；页级验收仍只保打上花火第 1 页，整曲 4 帧拼页是实验能力（只覆盖这 4 帧，truth 由用户手写、交付口径见 `docs/current-state.md`），其它 class-5 页面未承诺（判据/样本见 `docs/detectors.md` class-5 节）。

## 开发环境

- Python 3.10 以上，虚拟环境在仓库根的 `.venv/`。命令用 `.venv/Scripts/python.exe -m ...`（Git bash 里也这么写）。
- 装依赖：`.venv/Scripts/python.exe -m pip install -e ".[dev]"`（`pyproject.toml` 建好之后）。第一次搭环境可以直接装包名。
- 测试：`.venv/Scripts/python.exe -m pytest -q`。跑单个文件：`.venv/Scripts/python.exe -m pytest tests/kernel/test_ir.py -v`。
- Node 只用来跑 alphaTab 审计：`node tools/audit.mjs <文件.gp5>`。没装 Node 时相关测试跳过，不算失败。
- lint：`.venv/Scripts/ruff.exe check src tests`（dev-only，配置在 `pyproject.toml` 的 `[tool.ruff]`；`tools/`/`scripts/` 一次性脚本暂不纳入）。
- 乐谱/真值/样例操作统一走 `tools/scores.py`（见下面“工具”一节），不要手记各脚本的路径与参数。
- 测试默认离线：`--provider stub` 只读 `fixtures/` 或 `out/<song>/calls/`，不许发网络请求。真实调用只发生在任务 0 和任务 15，而且要先确认 `DEEPSEEK_API_KEY` 在环境里。

## 工具（dev-only，不参与产品路径）

- `tools/scores.py`：乐谱文件/测试样例统一入口（stdlib-only）：
  - `scores.py dump <file.gp|gp5> [-o out.json]`：alphaTab → 真值 JSON（包装 `tools/dump.mjs`）；
  - `scores.py audit <file.gp5>`：alphaTab 独立审计（包装 `tools/audit.mjs`，不变量 A/B）；
  - `scores.py truth <truth.json> --out <file.gp5> --song <名>`：真值 JSON → GP5 副本；
  - `scores.py gallery build|check|gp5|verify`：五线谱画廊语料生成/校验（包装 `tools/corpus/*`）；
  - `scores.py degrade [args]`：合成退化语料；`scores.py glyphs`：重建字形资产；
  - `scores.py check`：静态核对测试样例（JSON 可解析、manifest 引用的文件存在、`.gp5` 魔数、无密钥字样）；
  - `--list` / `--dry-run`：列子命令/只打印命令。Node 缺失时命令会给出明确错误并返回非 0。
- `tools/review/*`：人工审核脚本，只写 `out/review/`；`tools/audit.mjs`/`dump.mjs` 是 alphaTab 依赖（Node 可选）。
- `tools/scores.py check` 和 `.venv/Scripts/python.exe tools/code_health.py`、`tools/check_detector_docs.py` 都可以在改文档/样例前后跑；**会写 tracked fixture 的生成命令（gallery build/gp5、truth、glyphs）需 Lead 明确批准**，默认只写 `out/tmp/`。

## 写代码的规矩

- 先写会失败的测试，跑一遍确认它失败，再动实现。测试用例里直接写死规格里的数字（1.6 百万像素、0.0150 元、cp936 这类），不要写成"大约"。
- 错误一律用 `kernel/errors.py` 里的错误码，不许自己编字符串。错误码和严重级别照规格第 3.3 节。
- 可调参数进 `configs/*.toml` 并登记到规格第 5.1 节；固定值写死成代码常量，按检测器登记到 `docs/detectors.md`（规格 §5.2 只留索引），两处必须一致，`tools/check_detector_docs.py` 会查。代码里不许出现两表之外的魔数。
- 所有时间戳用 UTC，带毫秒；写 JSON 时关掉 ASCII 转义，保证中文原样输出，每写完一行要刷缓冲。
- 命名用英文，注释和文档用中文。句子写通顺，不要电报体。
- **简单 > 复杂**：不为拆而拆、不新增层级/抽象；每加一层要能回答“删掉它会多出什么具体问题”，回答不出来就合并。源码优先删死代码/未用参数，测试优先删重复/隐含断言，而不是继续加包装。
- **测试只写能抓住真实缺陷的**：不测内部不可达输入、不测实现细节（缓存字段/签名/mock 调用次数）；同一行为只留一条测试；多结果可在同一测试里多断言（Assertion Roulette 的成因是 Eager Test/无消息，不是断言数量）。删测试必须能回答“删了以后谁还覆盖这个失败模式”；golden/错误码/幂等/不变量/CLI 事件契约/分层守卫不许删。
- **测试样例优先用 `tests/fixtures/` 的工厂**（`pages/ir/tab/fakes/text_call`），不复制 helper；不新增测试目录层级；同主题的薄测试文件应合并。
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

同一个工作区，同一个文件同一时间只许一个 agent 写。**写作用域由 Lead 在共享任务板上用 `write_scopes` 下发**（旧文档里的“任务 1/2/3”固定表已废弃；以 `team_task_get` 的当前任务为准）。并行时按下面执行：

- 开工先 `team_task_get(<task-id>)`，用当前 revision `claim`；只改该任务 `write_scopes` 里的文件，做完 `complete` 并 send_message 给 `lead`。
- **并行阶段不要执行 `git add` / `git commit` / `git commit -a` / `git add -A`**。共用同一索引，Lead 统一提交。
- 不要碰 `docs/spec-v3.md`、`docs/plan-v3.md`、`docs/current-state.md`、`AGENTS.md` 和计划文件；发现写错，停手报告。
- 不跑全量 `pytest`（Lead 最后跑）；不写 `out/` 端到端产物；**不跑会写 tracked fixture 的生成命令**（`scores.py gallery build/gp5`、`truth`、`glyphs` 等），除非 Lead 明确批准。
- 不要跑全仓库格式化或批量替换；要跨作用域改动，先在回答里说明。
- 测试瘦身/删代码类任务必须报告：改前/改后 test 函数、行数、assert、收集用例数；每条删除/合并写“删什么/为什么/谁还覆盖”；不许删 golden/错误码/幂等/不变量/分层守卫。
- 跨任务写作用域重叠时（任务板会标 warning），先只做不冲突部分，冲突部分在报告里列给 Lead 协调。
- 完成后报告：改了哪些文件、跑过的命令与真实输出、未完成/风险。**没跑过的不要说跑过。**

## 一个任务算做完的标准

- 计划/任务描述里的每一步都做了，相关测试从红变绿；
- 没有越出写作用域，没有碰规格/计划/AGENTS/current-state；
- 机械门禁自检（按任务范围）：`.venv/Scripts/python.exe tools/code_health.py` 0 违规、`.venv/Scripts/ruff.exe check src tests`（改 src/tests 时）、`tools/check_detector_docs.py`（改检测器常量时）、`tests/test_layers.py`、`tests/test_code_budget.py` 绿；
- 回答里给出改了哪些文件、跑了什么命令、看到了什么输出——**没跑过的不要说跑过**；
- 如果实现过程中发现规格有问题，单独写一段说明，不要顺手改。

## 遇到不确定的时候

- 字段名、错误码、参数值：查规格对应章节。
- 计划与规格冲突：以规格为准，并在回答里指出冲突在哪。
- 规格自己没说清楚：停下来问 Lead，不要猜着写。
- 不要为了让测试变绿去改阈值、放宽断言、删测试。验收阈值只有任务 15 能按规格第 16 节的例外流程调整。

