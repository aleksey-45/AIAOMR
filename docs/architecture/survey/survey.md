# AIAOMR C++ 重构 · 旧版审计与新架构调研（survey）

> 状态：**Draft v0.1，待评审**（2026-11-12）
> 范围：旧 Python v0 框架审计结论 + 新 C++ 架构提案 + 迁移路线（详细版）。
> 读者：实现者、评审者、后续接手者。**简版架构纲要见 [outline.md](outline.md)**。
> 证据：旧版审计见 [survey/](survey/README.md)；旧版唯一权威规范为
> [`archive/aiaomr-python-v0/docs/spec-v3.md`](../../archive/aiaomr-python-v0/docs/spec-v3.md)（下称"旧 spec"），
> 现状见 [`archive/aiaomr-python-v0/docs/current-state.md`](../../archive/aiaomr-python-v0/docs/current-state.md)。
> 注意：旧版代码只保留在本地（`archive/` 已被 `.gitignore` 排除、不入库），上述链接与各报告里的
> `../../archive/...` 仅作历史记录，无本地归档时不可打开。
> 冲突处理：**对外契约**（IR v3、事件流 v1、CLI、退出码、成本口径）以旧 spec 为基线；
> **内部结构**以本文为准。任何偏离都要写进 §8.4 的"已知偏离清单"并配新 golden。
> 变更控制：新增/推翻架构决策必须改本文的 §3 决策表并留下 ADR 编号；不得只改代码。

---

## 0. 摘要

旧版是一个已经跑通"图片 → 系统/小节/符号证据 → 逐小节读数 → 不变量验算 → `.gp5`"的 Python 实现：

- **能做什么**：class-3（干净导出的五线谱 + 4 弦 TAB）NIGHT DANCER 全曲可写出；花火 class-5 页 1 与整曲 4 帧实验口径可写出；TAB 机器读在语料上 0 模型调用。
- **体量**：176 个 `.py`、29,940 物理行（非空 25,934），其中 `score/` 占 72%（21,666 行 / 115 文件）；测试 120 文件 / 588 函数 / 876 收集用例。
- **它证明的领域结论**：几何定坐标、TAB 定音、记谱定时、程序验算、AI 只做路由与受限纠错——这条分工是对的，应当继承。
- **它没解决的结构问题**：分层名义化、隐式契约、三套缓存/幂等、阈值散落、prompt 与 schema 双源、验证覆盖缺口、多重音符真相、测试/语料不可复现。重写的主要理由是这些**结构债**，不是 Python 语言本身。

新架构用 **C++20 + CMake + vcpkg**，按**领域能力**而非"模型访问层级"切分 9 个库 target，把旧版四层重组为：

```
foundation / contracts
   ├─ imaging ← vision
   ├─ music
   ├─ providers ← ai
   ├─ gp5
   └─ pipeline ← cli
```

核心决定（详见 §3）：

1. **对外契约冻结**：IR v3、事件流 v1、CLI 参数、退出码、成本单位不变；新增只做兼容扩展。
2. **一个数据模型**：`contracts` 里定义强类型 ID、单位、坐标空间、证据、告警、IR；禁止 `dict<string, any>` 式 hints。
3. **目录即代码**：错误码、事件、配置键、检测器参数、prompt 版本各有一份机器可读目录，生成 C++ 常量/校验器/文档表。
4. **一个 artifact store + 一个 call cache + 一个 cost ledger**：内容寻址键、统一信封、统一原子写、失败也记账。
5. **证据有弃权**：`Outcome<T> = Value | Abstain(reason) | Failed(diag)`；程序不补音符、不猜时值。
6. **AI 边界用类型强制**：只有 `providers` 能发 HTTP；`ai` 的 route/correction 输入类型里没有图片字段；失败即默认。
7. **GP5 先 sidecar**：`IGp5Writer` 与原生 writer 同构，sidecar 只写 `.tmp`，主进程原子提交。
8. **迁移靠差分 + golden**：旧 Python 只做一次性 oracle；冻结 golden 后 CI 不再依赖旧环境。

最大的两个风险：**语料不完整**（class-3 四曲只有 truth 没有图片）与**行为等价**（OpenCV/浮点/舍入差异）。M0/M1 必须先解决这两件事，否则后续里程碑都是空中楼阁。

---

## 1. 背景、目标与边界

### 1.1 旧版事实基线

| 项 | 事实 | 来源 |
|---|---|---|
| 代码 | 176 个 `.py`，29,940 物理行 / 25,934 非空行；`score/` 21,666 行（72%） | [01](survey/01-runtime-core-cli.md) §1、[05](survey/05-quality-corpus.md) §1 |
| 包分布 | `kernel` 871、`events` 567、`cli` 3,295、`eval` 212、`providers` 508、`measure` 2,349、`score` 21,666、`writers` 449（物理行） | 同上 |
| 视觉层 | `score/locate` 52 文件 / 8,903 非空行（10,089 物理）；`staff/` 33 / 6,121（6,861）；`tab/` 9 / 1,407（1,616）；`class5/` 7 / 1,268（1,449） | [02](survey/02-locate-cv.md) §1 |
| 语义层 | `staff/` 1,018、`structure/` 2,838、`verify/` 940、`assemble/` 190、`skeleton/` 183、顶层 1,315 + `read_merge` 326（物理行） | [03](survey/03-music-structure.md) §1 |
| 测试 | 120 文件 / 588 `test_*` 函数 / **876 收集用例**（796 非 slow + 80 slow），测试代码 13,723 非空行（17,675 物理行） | [05](survey/05-quality-corpus.md) §1（本次实测） |
| 最近门禁 | 文档记载 845 passed / 31 skipped（845+31=876，自洽；本次未复跑） | [05](survey/05-quality-corpus.md) §8 |
| 语料 | 入库 29 文件 ≈6.8 MB；class-3 四曲只有 truth、**没有图片**；class5 有图/部分 truth | [05](survey/05-quality-corpus.md) §3 |
| 性能（文档口径） | NIGHT DANCER 4 页 / 27 系统 / 102 小节：冷跑 **27.5 s**（locate 2.19 / skeleton 0.69 / read 20.83），普通重跑 1.5 s，`--resume` 1.49 s；测量时机器约 44% 外部负载 | `current-state.md` §11 |
| 成本（文档口径） | 预算 **¥0.0150 / 8 小节（谷价，四位小数）**；P0 13 次调用 ¥0.0324；P1 四首约 ¥0.42（精确 ¥0.4240，`p1-report.md`）；单次 ¥0.0025–0.0035 | `p1-report.md`；`current-state.md` §11 |

> 行数口径：总代码/包分布/语义层为物理行；视觉层与测试行为非空行并括注物理行。

> 数字使用规则：标注"文档口径"的数字依赖未入库的 `out/` 产物，不能直接当新仓库回归门；
> 新仓库必须在 M1–M4 自己重冻基线（见 §9.5、§9.9）。

### 1.2 为什么重写

不是"Python 慢"，而是旧版在以下五类问题上已经到结构极限（证据见 §2）：

1. **边界不是类型**：`hints: dict[str, Any]`、`RunContext` 38 个字段（25 个弱类型）、Reporter 被反塞 4 个属性、`page._page_facts` 私有属性——跨层契约靠约定，拼错静默。
2. **真相不唯一**：同一音符存在 `Note.pitch`（TAB 派生）、`Note.pitchClaim`（模型）、`StaffNote.pitch`（几何）、`ParsedNote`、`Candidate` 五种表示；prompt 字段表与 pydantic schema 两份；阈值在代码与文档两份。
3. **幂等不可推理**：三套缓存（`calls/` 请求体重放、`measures/<callId>.json`、route/correction 的 inputSha 信封）键不同；`callId` 是版面位置号；重试成功的调用在 resume 时重复付费；失败调用漏账。
4. **可执行验证缺位**：不变量 A6/A10/A11/A12 没实现，A4 恒真，A2 越界抛异常；端到端真页面 golden 门不存在；语料门没有执行者。
5. **工程结构被工具反向塑形**：400 行硬预算逼出 facade + 实现模块的双写；spec 引用锚点让死常量保留；事件契约（GUI API）与实际发出的事件 15 缺 / 19 多。

C++ 带来的直接收益是**编译期契约**、**单一二进制部署**、**确定性内存/线程控制**、**与 OpenCV 同层性能**；但这些只有在新结构下才成立，照搬 Python 结构等于把债翻译一遍。

### 1.3 目标（可验证）

| 编号 | 目标 | 验收口径 |
|---|---|---|
| G-01 | 对外功能等价 | class-3 四曲（定义见 §9.5）在固定输入 + 回放响应下产出 IR 语义等价、`.gp5` 可被 alphaTab 审计 0/0 |
| G-02 | 契约不破 | IR v3 字段级兼容；事件流 v1 兼容；CLI 参数/退出码兼容；同一输入重跑稳定视图逐字段相同 |
| G-03 | 性能 | NIGHT DANCER 4 页冷跑 CPU 路径 ≤ 15 s（无网络）；warm ≤ 1 s；内存 ≤ 1 GB（预算先定，M3 实测后校准） |
| G-04 | 成本 | 真实 API 路径保持 ≤ ¥0.0150 / 8 小节（谷价）；失败调用也入账；resume 不重复付费 |
| G-05 | 可验证 | 每条不变量有测试；端到端 golden 门进 nightly；差分报告可复现；确定性双跑门进 CI |
| G-06 | 可部署 | Windows 单 exe（MSVC）为主，Linux/macOS 可构建；无 Python 运行时依赖（GP5 sidecar 可选） |

### 1.4 非目标（v1 明确不做）

- 图形界面（GUI 只做后续薄壳，消费事件流，不重写业务）。
- 音频扒谱、实时/流式、移动端、GPU、本地深度模型、`homr`/`oemer`/`Audiveris`。
- 简谱、纯五线谱（无 TAB）、多轨/多乐器、和弦图、MusicXML/ASCII TAB 输出。
- 通用 OMR 能力承诺；class-1 手机照片、class-6 长条视频 v1 不承诺。
- 多 provider 的"假统一抽象"；新增 provider 必须先有能力和语料对照。

### 1.5 兼容性承诺

| 契约 | 承诺 | 说明 |
|---|---|---|
| IR | v3 字段名/语义不变 | 新证据只写 `judgements` 或旁路 `evidence/*.json`；结构性变更升 v4 并另立迁移 |
| 事件 | v1 字段/事件名兼容，**只增不改** | 旧版 51 个事件名先逐条裁决（实现 / 标 reserved / 标 deprecated），见 §5.5 |
| CLI | `aiaomr run --input ...` 参数与语义不变 | 新增参数只做可选；`--until`/`--force` 接受旧 stage 名 |
| 退出码 | `0/1/2/3/130` 语义不变 | 错误码→退出码唯一映射表 |
| 成本 | 人民币 / 每 8 小节 / 谷价 / 四位小数 | 内部整数微元，对外格式化 |
| 产物 | `out/<song>/` 公开文件名不变 | `pageset.json`/`skeleton.json`/`measures/`/`ir.json`/`judgements.json`/`metrics.json`/`events.ndjson` 保留 |
| 旧代码 | `archive/` 只读 | 只作 oracle / 参照，不再修改、不再作为产品路径 |

---

## 2. 旧版框架审计（摘要）

完整证据见五份审计报告。本节只保留**架构级**结论；问题编号（C/L/M/A/Q）直接引用报告，便于逐条追溯。

### 2.1 真实形状 vs 名义分层

旧版名义上是四层 `providers(L1) → measure(L2) → score(L3) → writers(L4)`，但实际依赖与体量是：

```
主要构成（非穷举；物理行）：
cli / events / eval                     4,074 行
  └─ score/                             21,666 行（72%）
       ├─ locate/  10,089  纯 CV（含 staff 6,861 / tab 1,616）
       ├─ staff/   1,018   乐理语义
       ├─ structure/ 2,838 候选图/结构分
       ├─ verify/    940   不变量
       ├─ assemble/  190   装配
       ├─ class5/  1,449   视频输入归一化
       ├─ skeleton/  183   骨架
       └─ 其余顶层  4,959  metrics/tab/几何读数/纠错等
  └─ measure/   2,349     裁片 + 模型调用
  └─ providers/   508     HTTP
  └─ writers/     449     GP5
  └─ kernel/      871     数据/配置/错误
  （另根 `__init__`/`__main__` 23 行，合计 29,940）
```

问题不是"层数不对"，而是 **L3 把定位、符号、乐理、打分、验算、装配、缓存全装进一个包**；`tests/test_layers.py` 只能检查 import 方向，检查不出内聚。新架构按**领域能力**切分（§4），保留旧版真正有效的四条约束：

- 唯一 HTTP 入口（`providers`）；
- 唯一模型调用点（`ai`，且只有 route/correction 两个决策入口 + read/facts）；
- `writers` 只吃 IR；
- 业务层不感知厂商。

### 2.2 结构性问题清单（P0/P1）

| 编号 | 问题 | 关键证据 | 新架构对策 |
|---|---|---|---|
| **O-01** | 分层名义化：`score/` 占 72%，CV/语义/打分/验算混居 | 01 §1；02 §1；03 §1 | D-02 领域分层；每个 target 一个依赖白名单 |
| **O-02** | 隐式契约/全局状态：`hints` 11+ 键无 schema、两种坐标系、5 个静默默认；`RunContext` 38 字段；Reporter 反塞属性 | 02 §3（`crop_plan.py:199-210`、`cli/bridges.py:97-153`）；01 §2.3（`run.py:49,134-138`） | D-03 强类型 contracts；阶段函数只收自己需要的输入（§6.15） |
| **O-03** | 三套缓存/幂等、键不同；`callId` 是位置号；重试成功 resume 重复付费；失败漏账 | 04 §8 A-01/A-02/A-03/A-04；01 §4 | D-05 一个 store + 一个 call cache + 一个 cost ledger（§5.7/§5.8） |
| **O-04** | 阈值/常量散落：px 与 deg 混用违反 R-03；约 200 个常量靠 `detectors.md` 手工同步；登记了但从不使用 | 02 §7 L-03；01 §6.2；05 §5 | D-04 参数目录 + 单位字段 + 生成文档；CI 三方一致（§5.6） |
| **O-05** | prompt 与 schema 双源（付费重试事故真因，A-08）；`promptVersion` 冗余写入模板尾部（A-16，双写漂移、前缀 golden 需按版本重钉；"整段必 cache miss"不成立） | 04 §8 A-08/A-16；旧 spec §2.3.1 | D-08/D-09 schema 为源 + prompt 字段表生成；版本只进元数据/后缀（§5.9） |
| **O-06** | AI 边界落地不完整：caps 6 字段零消费；route 两处短路；失败 usage 丢弃；stub 与生产记录格式不一致 | 04 §8 A-03/A-04/A-05/A-13 | D-06 类型强制 + 统一 CallRecord；`ai` 不碰图（§6.9） |
| **O-07** | 验证覆盖缺口：A6/A10/A11/A12 未实现；A4 恒真；A2 越界 IndexError；A7 缺框数对账；A9 曲末不校验 | 03 §4；03 §7 M-02 | D-07 规则枚举 + `NotImplemented` 显式化；A2 用 checked accessor（§6.12） |
| **O-08** | 多重音符真相：`Note.pitch`/`pitchClaim`/`StaffNote.pitch`/`ParsedNote`/`Candidate` | 03 §3.6、§5.4、M-03；03 §11.5 | D-03 单一不可变 `Note`；`sounding` 为派生只读；`pitchClaim` 只作证据（§6.10） |
| **O-09** | 装配/输出未完成：`Structure` 永远为空；IR `note.tie` 起点不落盘（roundtrip 只校验 `tieFromPrevious`）；4 种滑弦 + `dead_note` 之外的 techniques 静默丢弃且不计数；GP5 roundtrip verify 不比小节 tick 和 | 03 §7；04 §5、A-07 | D-10 GP5 契约测试；M-11 结构记录进 v1；tie/技巧按旧 spec 修正（§6.13/6.14） |
| **O-10** | 测试/语料不可复现：class-3 四曲无图、六兆年无 truth；端到端 golden 缺失；语料门无执行者；`out/` 5 GB 未入库 | 05 §3、Q-01..Q-04 | D-14 语料 manifest 四件套；D-13 golden/差分（§9.5） |
| **O-11** | 事件契约漂移：spec 51 名 vs 代码 55 名（15 缺/19 多）；stage 枚举外值；字段名 `class_`；金额字符串 vs 数字 | 01 §3.3、C-03 | D-04 `events.yaml` 生成 + 目录一致性测试（§5.5） |
| **O-12** | 文档漂移：callId、事件、指标、行数、接线状态、TAB 恒 4 线（5/6 弦）bug 等多处与代码不符 | 01 §8；02 §8；03 §9；04 §7；05 §8 | D-04 生成文档 + 审计报告作"事实校正表"；旧 spec 冻结 |

### 2.3 值得继承的资产（不重写语义）

1. **领域分工**：几何定坐标、TAB 定音、记谱定时、程序验算、模型终裁（只做受限纠错）。
2. **坐标约定**：`staffLines` 自上而下；TAB 顶线 = 第 1 弦 = 最高音弦；`deg = (bottom-top)/4`；页面像素 vs 裁片坐标必须显式（旧版混用，新架构要类型化）。
3. **几何算法**：解析椭圆模板 + NCC 的符头检测；结构法符干/横梁/符尾/附点/休止；TAB 数字块 + SVG 字形 kNN；印刷号链五道闸；class-5 机械归一化。算法可移植，`lru_cache`/全局状态不可移植。
4. **弃权优先**：`unknown`/`abstain` + 原因码；判不准不猜、不补音符。
5. **不变量目录 A1–A12** 与"报警不阻断、`--strict` 才阻断"的交付策略。
6. **四道闸 G1–G4**：请求约束 → 严格 JSON → 结构校验 → 业务判定；schema 由代码派生（新架构用 schema 派生校验器）。
7. **AI 权限边界**：只允许 route/correction；correction 锚定机器事实；机器值优先；盲读独立性。
8. **成本口径**：人民币 / 8 小节 / 谷价 / 四位小数；`cnyPer8`；预算闸。
9. **事件流即 GUI API**：stdout NDJSON、stderr 日志、`events.ndjson` 永落盘、`run.finished` 恰好一次、seq 连续。
10. **工程门禁思路**：分层、参数文档、代码健康、spec 引用；只是实现方式要换（§11.3）。

### 2.4 审计结论：port / rewrite / drop

| 处置 | 内容 |
|---|---|
| **Port（语义保留）** | IR v3 schema 与校验；错误码/退出码；事件流契约；坐标约定；不变量规则；correction 整组采纳与机器值优先；TAB 机器读；GP5 validate/build/verify 三步；语料真值与 fixture |
| **Rewrite（结构重写）** | 分层/目录；配置/参数/事件目录；run state/pipeline；缓存/幂等/成本账本；provider HTTP；prompt registry；GP5 接口；测试与 CI |
| **Drop（不进产品）** | `legacy/geometry/`；`rhythm_review.py` 实验线；`symbol_evidence` 产品接线（保留为工具）；`consensus` 生产路径；死常量/facade；`Structure()` 空实现 |
| **Fix during port（先修再迁）** | TAB 5/6 弦检测；A2 越界崩溃；prompt 双源/版本冗余；缓存重复付费/漏账；`run.finished` 恰好一次；`tie` 写出与技巧计数；`Structure` 记录；A6/A10–A12 |

---

## 3. 架构原则与关键决策

### 3.1 十条原则

1. **契约先行**：先写数据模型和 schema，再写算法；跨 target 只传 `contracts` 中的值类型。
2. **一个真相**：同一个概念只有一个类型、一个常量来源、一个缓存键、一个账本。
3. **证据不是结论**：检测器输出"值 + 置信 + 来源 + 弃权原因"，语义层才做裁决。
4. **弃权是一等状态**：不允许用 `optional` 吞掉"为什么不知道"；更不允许补写。
5. **失败显式**：`Result<T>` 全链路；系统级失败 vs 阻断级失败用类型区分。
6. **确定性可构造**：整数 tick、稳定排序、无时间/随机入决策、OpenCV 单线程、规范化 JSON。
7. **AI 是受限 oracle**：类型上禁止它碰图/写 IR；失败即默认；每次调用留证、记账。
8. **可观测是 API**：事件目录即契约；stage 计时/计数/回落原因必须可查询。
9. **验证先于迁移**：旧 Python 只做一次性差分 oracle；冻结 golden 后 CI 不依赖旧环境。
10. **简单优先**：不加不能回答"删掉它会多出什么具体问题"的层；代码预算服务于可读性，不反向塑形。

### 3.2 决策表

| ID | 决策 | 理由（对应问题） | 代价 |
|---|---|---|---|
| **D-01** | 对外契约冻结，内部重组 | 旧 IR/事件/CLI 已被 GUI 与工具消费；破坏契约会毁掉已有验证资产 | 新证据需要旁路文件；v4 变更流程更重 |
| **D-02** | 用领域 target 替代 L1–L4 编号 | O-01：`score/` 约 72% 混居；领域边界比"模型访问层级"更稳定 | 需要重新学习目录；旧文档路径失效 |
| **D-03** | `contracts` 单一数据模型 + 强类型 ID/单位/坐标空间 | O-02/O-08：hints、RunContext、多重音符真相 | 前期建模成本；类型数量增加 |
| **D-04** | 错误/事件/配置/参数/prompt 版本各一份机器可读目录，生成代码与文档 | O-04/O-05/O-11/O-12：多份真相与漂移 | 构建期多一步 codegen；生成物需纳入 CI 校验 |
| **D-05** | 一个 artifact store + 一个 call cache + 一个 cost ledger | O-03：三套缓存、重复付费、漏账 | 迁移期需要兼容旧路径/旧缓存 |
| **D-06** | `Outcome<T>` 证据模型；派生字段只读 | O-07/O-09：多重真相、补写风险 | 所有检测器签名要改；调用方要处理 abstain |
| **D-07** | A1–A12 规则枚举全实现；未实现必须显式 `NotImplemented` | O-07：A4 恒真、A6/A10–A12 缺失 | M3 前必须补齐规则或明确降级 |
| **D-08** | JSON Schema 为外部载荷唯一真相，生成校验器与 prompt 字段表 | O-05：手写 prompt 与 schema 双源 | 需要 schema → C++ 的 codegen（见 §11.1） |
| **D-09** | prompt 稳定前缀/可变后缀物理分离；版本只进元数据或后缀 | O-05/A-16：版本升级破坏 cache 前缀 | prompt 文件结构变化；需要 golden 前缀 sha |
| **D-10** | GP5 先 sidecar、`IGp5Writer` 同构；原生 writer 以字节 golden 验收 | O-09/A-07：PyGuitarPro 耦合；字节兼容需第二把尺 | sidecar 进程/协议成本；原生 writer 延后 |
| **D-11** | 线程池 + 阶段级 `parallel_map`；不用进程池；OpenCV 全局单线程 | O-02：两套并行模型；Python GIL/进程池启动成本 | 需要自己的 executor/取消/背压 |
| **D-12** | 确定性写进架构：整数 tick、稳定排序、规范化 JSON、显式舍入 | O-03/O-04/L-05/L-08/M-15：缓存键/浮点/容器顺序 | 开发时更啰嗦；性能优化受限 |
| **D-13** | 测试以 artifact 契约、golden、差分、语料门为主 | O-10/Q-01..Q-04：真页面门不可执行 | 前期 golden 建设成本；语料整理成本 |
| **D-14** | 语料自包含 manifest（图 + truth + 许可 + 来源）；Node/alphaTab 仅外部校验器 | O-10/Q-08：半自包含语料；工具不可移植 | 语料版权与体积管理；需用户提供缺失图片 |
| **D-15** | 代码预算改为"软预算 + 单文件硬上限 1,000 行 + 结构门禁"：超阈值触发 review，不以行数作为唯一拆分依据 | 旧版 400 行硬预算逼出 facade 双写（02 §7 L-12）；但完全无上限会让大包复现 | 需要 code review 纪律；用 clang-tidy 辅助 |
| **D-16** | class-5 输入归一化独立成阶段；v1 只承诺已冻结样本 | O-02/L-04：`deg≤24` 散落、`fix_task_deg` 补丁 | class-5 能力延后；需要显式 profile |

---

## 4. 新架构总览

### 4.1 依赖图（一个箭头 = 允许依赖）

```
                         ┌──────────────┐
                         │  aiaomr_cli  │
                         └──────┬───────┘
                                ▼
                         ┌──────────────┐
                         │aiaomr_pipeline│  stages / cache / events / cost
                         └──┬───┬───┬───┬┘
             ┌──────────────┘   │   │   └──────────────┐
             ▼                  ▼   ▼                  ▼
      ┌────────────┐    ┌────────────┐ ┌──────────┐ ┌────────────┐
      │ aiaomr_ai  │    │aiaomr_vision│ │aiaomr_gp5│ │ aiaomr_eval │
      └─────┬──────┘    └──────┬─────┘ └────┬─────┘ └─────┬──────┘
            ▼                  ▼            │             │
      ┌────────────┐    ┌────────────┐     │             │
      │aiaomr_prov │    │aiaomr_imag │     │             │
      │  (curl)    │    │  (OpenCV)  │     │             │
      └─────┬──────┘    └──────┬─────┘     │             │
            └────────┬─────────┴───────────┴─────────────┘
                     ▼
             ┌──────────────┐        ┌──────────────┐
             │aiaomr_music  │───────►│aiaomr_contracts│
             └──────────────┘        └──────┬───────┘
                                            ▼
                                    ┌──────────────┐
                                    │aiaomr_foundation│
                                    └──────────────┘
```

约束（CMake + include 扫描双保险）：

- 只有 `aiaomr_providers` 链接 `CURL::libcurl`；
- `aiaomr_vision`/`aiaomr_music`/`aiaomr_gp5` 不依赖 `aiaomr_ai`/`aiaomr_providers`；
- `aiaomr_ai` 不依赖 `aiaomr_vision`/`aiaomr_music`；只依赖 `contracts`/`foundation`/`providers`；
- `aiaomr_cli` 只依赖 `pipeline` + `foundation`（参数/格式/退出码），不含业务判断；
- `tests/` 可以依赖任意 target，但按层镜像目录。

### 4.2 Target 职责表

| Target | 职责 | 明确不做 |
|---|---|---|
| `aiaomr_foundation` | `Result<T>`/`Diag`/`ErrorCode`、Sha256、规范化 JSON、时间/时区、日志、线程池、原子写、配置基础类型、版本号 | 业务类型、OpenCV、HTTP |
| `aiaomr_contracts` | 强类型 ID/单位/坐标；几何/证据/告警/判据；IR v3；事件数据；配置结构；AI 载荷；评测指标 | 任何 IO/算法/网络 |
| `aiaomr_imaging` | 解码（libspng/libjpeg-turbo）、EXIF、RGB/检测灰度/Luma、二值化、line-run、裁剪/缩放/编码 | 符号语义、模型调用 |
| `aiaomr_vision` | 版面（页/系统/小节网格/谱号区）、符号证据（staff/tab）、骨架 CV、裁片规划、class-5 归一化 | 音高/时值裁决、AI 调用、IR |
| `aiaomr_music` | 音高/节奏/时值、TAB 事实、结构记录、不变量、终裁后的最终化、装配 | 读图、AI、HTTP、写文件 |
| `aiaomr_providers` | HTTP、provider 能力表、重试/限流、请求/响应记录、回放、价格表 | prompt、裁片、业务判定 |
| `aiaomr_ai` | prompt 注册/渲染、读谱调用、全局事实兜底、route/correction、schema 校验、调用缓存 | 图像检测、音乐裁决 |
| `aiaomr_gp5` | `IGp5Writer`（sidecar + native）、validate/build/verify、alphaTab 审计适配 | 读图、模型、IR 生成 |
| `aiaomr_pipeline` | 阶段 DAG、run state、`--until/--force` 语义、artifact store/cache、事件、成本、交付、取消/恢复 | 具体算法 |
| `aiaomr_cli` | 参数解析（把 `--until/--force` 解析成 `optional<Stage>`/`set<Stage>` 交给 Pipeline）、`--format`、退出码、human 渲染装配 | 阈值、几何参数、业务判断 |
| `aiaomr_eval` | 读 truth、指标计算、`thresholds.toml`、`eval.*` 事件/报告 | 产品路径 |

### 4.3 目录布局

```
CMakeLists.txt
CMakePresets.json
cmake/                      # toolchain、warnings、sanitizers、vcpkg
catalogs/                   # 机器可读目录（唯一真相）
  errors.yaml
  events.yaml
  config_schema.toml
  params.toml               # 检测器/算法参数（含 unit/doc/samples）
  prompt_versions.toml
schemas/                    # 对外 JSON Schema（IR/事件/AI 载荷）
  ir-3.0.json
  events-v1.json
  ai/read.schema.json
  ai/route.schema.json
  ai/correction.schema.json
config/
  default.toml
  providers/deepseek-flash.toml
  thresholds.toml
include/aiaomr/<target>/    # 公共头（仅按依赖图暴露）
src/<target>/               # 实现
src/cli/main.cpp
apps/sidecar/               # Python + PyGuitarPro（GP5 sidecar）
prompts/                    # 正文模板；版本在 catalogs
registry/                   # 生成物？不：生成物进 build/generated，禁止手改
tests/
  contract/ unit/ integration/ golden/ corpus/ differential/ perf/ determinism/
corpus/                     # 见 §7
tools/                      # codegen、校验、bench、oracle、外部校验
doc/                        # 架构/规范/ADR（本文件所在）
out/                        # 运行产物（不入库）
```

### 4.4 阶段 DAG

```
input ─► normalize* ─► locate ─► route* ─► skeleton ─► read ─► verify
                                                          │        │
                                                          ▼        ▼
                                                       correct* ─► finalize
                                                                    │
                                                                    ▼
                                                          assemble ─► write ─► audit
```

`*` 为条件/可选阶段：`normalize` 只对触发页/class-5 生效；`route` 干净页短路；`correct` 只在有 AI 候选时执行。

| 内部阶段 | 输入 | 输出（artifact） | 说明 |
|---|---|---|---|
| input | 文件/目录 | `input.json`、`InputSet` | sha256、EXIF/尺寸、class、排序 |
| normalize | `InputSet` | `normalize/*.png`、`normalize.json`、`NormalizedPages` | deskew/lowres/class5 帧对齐/去重/拼页/UI 证据 |
| locate | `NormalizedPages` | `pageset.json`、`printed-chain.json`、`CropPlan[]` | 纯 CV；不做语义 |
| route | `PageProfile` | `route.json` | AI 或程序默认；闭集 opId；无图 |
| skeleton | 头部/系统裁片 | `skeleton.json` | CV 主读 + AI 文本/数字兜底 |
| read | 裁片 + hints + skeleton | `measures/*.json`、`tab-facts.json`、`calls/*` | 几何主判 + AI 可疑复核 |
| verify | reads + pageset + skeleton | `alarms.json`、`judgements.json` | A1–A12；只报警不阻断 |
| correct | 机器事实 | `corrections.json` | AI 闭集；机器不变量裁决在 music |
| finalize | reads + corrections | `reads-final.json` | 去重/unreadable 隔离/tie 链；纯函数 |
| assemble | reads-final + skeleton + structure | `ir.json` | 多小节休止/编号/反复记录 |
| write | IR | `<song>.gp5`、`roundtrip.json` | validate/build/verify；原子提交 |
| audit | gp5 | `audit.json` | Node/alphaTab；不可用即 skipped |

> 对外事件里的 `stage` 仍用旧枚举（`input/preprocess/locate/route/skeleton/read/verify/reread/assemble/write/audit/run`）；内部细分阶段通过映射落到这些值，避免破坏 GUI 契约。

### 4.5 运行时序（关键路径）

```
Input ─ normalize ─ locate ─ route ─ skeleton
                                   │
                                   ▼
              ┌──────────── read（几何 + AI 复核）────────────┐
              │  crop plan → parallel symbol evidence →       │
              │  geometry read → suspect list → AI calls      │
              └──────────────────┬───────────────────────────┘
                                 ▼
                     verify → correct? → finalize
                                 ▼
                assemble → write → audit → RunFinished
```

- 阶段之间只通过 `contracts` 类型和 artifact store 传递，不通过全局可变对象。
- 每个阶段函数签名只列它真正读写的输入/输出；`Pipeline` 负责组装。
- 任何阶段失败返回 `Failure`，由 `Pipeline` 决定继续/阻断/降级；不允许异常穿透。

### 4.6 执行与并发模型

- `TaskExecutor`：固定大小 `std::jthread` 池 + 有界队列 + 取消令牌；`parallel_map(items, fn)` 返回按输入顺序排列的结果（确定性）。
- **不用进程池**：C++ 没有 GIL，OpenCV 在库内设置 `cv::setNumThreads(1)`，并行由 executor 统一控制。
- 并行粒度：
  - normalize/locate/skeleton：按页；
  - symbol evidence/rhythm：按系统；
  - AI read：按调用（信号量限制 `min(config, caps)`）；
  - class-5 帧画像：按帧。
- 背压：AI 调用信号量 + 结果队列容量固定；提交端不得无限堆积。
- 取消：`std::stop_source`；SIGINT 处理器只置停止标志；阶段边界检查；`RunGuard` 保证 `run.finished`（`status=aborted`，退出码 130）。
- 内存：裁片/位图按需释放；大页分块；峰值预算 ≤1 GB（M3 实测校准）。

### 4.7 确定性设计（硬要求）

| 面 | 规则 |
|---|---|
| 整数时间 | tick 用 `int32`（1/32 音符 = 1）；时值表与附点因子用整数；禁止浮点回算 tick |
| 浮点 | 内部 `double`；输出 JSON 用固定格式（如 6 位小数、去尾零）；比较用容差而非 `==` |
| 舍入 | 显式 `round_half_even`（对齐 Python 银行家舍入）或全整数；每个使用点写注释 + 测试 |
| 容器 | 输出前按显式 key 排序；禁止 `unordered_map` 迭代序进入产物；禁止指针/对象身份当键 |
| 时间/随机 | 决策不使用 `now()`/随机数；时间只进 `ts`/`durationMs`；评测输入固定 |
| OpenCV | 锁精确版本（vcpkg baseline）；关键 NCC 记录跨版本 golden；必要时自写相关 |
| 环境 | `TZ=UTC`、`LC_ALL=C`；路径/编码不依赖 locale；Windows 换行显式 |
| 缓存键 | 规范化 JSON（键排序、数字格式固定、无 NaN）作为哈希输入 |
| 双跑门 | 同一输入跑两次，稳定视图逐字段相等；跨 OS 各跑一次（§9.6） |

### 4.8 失败、取消、恢复语义

- **系统级失败**（单系统/单次调用）：记录 `SystemFailure` 到 judgements/events，继续其余系统；无退出码。
- **阻断级失败**（输入不可用/预算/写出校验）：`BlockingFailure` 带退出码，停止推进，保留产物，`resumable=true`。
- **降级**：AI 失败/无 key/超时/schema 非法 → 默认管线 + warning；class-5 归一化失败 → 原图继续 + warning。
- **恢复**：`--resume` 由 pipeline 统一解释（缓存命中）；`--force <stage>` 使该阶段及下游失效；stage 不得自行改写 CLI 参数。
- **终态**：RAII `RunGuard` 在析构时若未发 `run.finished`，补发 `status=failed` + 内部错误；任何路径都必须有终态事件。

---

## 5. 核心契约

### 5.1 强类型 ID、单位、坐标空间

```cpp
// contracts/ids.hpp
struct PageIndex { int value; };          // 1-based，对用户/事件
struct SystemId  { int value; };          // 内部全局唯一；物化 pageset.json 保持旧版"每页 1 基"
struct MeasureIndex { int value; };       // 1-based，IR 连续编号
struct LocalMeasureIndex { int value; };  // 0-based，页内/系统内
struct CallId { std::array<std::byte, 8> bytes; };  // sha256 前 16 hex 字符（spec §8 口径）
struct Sha256 { std::array<std::byte, 32> bytes; };
```

坐标空间用类型区分，禁止裸 `double` 跨空间传递：

| 类型 | 含义 | 规则 |
|---|---|---|
| `PagePx` | 页面像素坐标（处理后的页） | 原点左上，y 向下 |
| `CropPx` | 裁片内像素坐标 | 与页面通过 `CropTransform{scale, offset}` 互转 |
| `Deg` | 谱线间距单位 | 页面 `deg=(y1-y0)/4`；裁片 `deg` = **裁片内实测谱线间距**，不是页面 deg × scale |
| `Normalized` | 字形画布坐标 | 仅 TAB glyph 内部使用（16×24） |

约定：

- `System.staff_lines` 自上而下 5 条；`TabGeometry.lines` 顶线 = 第 1 弦 = 最高音弦（排版约定）。
- IR 的 `string` 1 = 最低音弦；TAB→IR 换算只在 `vision::tab_to_ir_string()` 一处；IR→GP5 只在 `gp5` 一处。
- 所有结构带显式 `page`/`system`/`measure` 身份；禁止用 `page` 1-based 与 `System.page` 0-based 混用（旧版 L-20）。

### 5.2 结果、错误与退出码

```cpp
enum class ErrorCode { InputUnreadable, NoSystem, TabStaffMissing, SkeletonUnread,
                       VlmHttp, VlmEmpty, VlmSchema, BudgetExceeded,
                       BuildValidate, BuildRoundtrip, Audit, Internal };

enum class Severity { System, Blocking };   // System 只能记录；Blocking 带退出码

struct Diag {
  ErrorCode code; Severity severity; std::string message;
  std::string location; std::vector<std::string> suggestions;
  bool resumable;
};

template <class T> class Result;  // Value(T) | Error(Diag)；无异常
```

- 错误码/严重级/退出码来自 `catalogs/errors.yaml`，生成 `errors.gen.hpp` 与文档表；**唯一映射**。
- 退出码：0 成功；1 输入/阶段失败；2 工具故障/`--strict` 审计失败；3 预算；130 中断。
- `Severity::System` 不能构造 `BlockingFailure`（编译期类型区分；旧版 C-06 的"系统级被兜底成退出码 2"不可能再发生）。
- 所有面向用户的错误消息为中文；日志可中英混合，但不进 stdout 事件流。

### 5.3 IR v3

- 字段、语义、`measureCount` 计算规则与旧 spec §3.1 完全一致；`version: "3.0"`。
- IR 校验分两层：**结构校验**覆盖第 1–4、6、7 条；**音乐不变量**（第 5 条 tick 和、A2 音高恒等式等）由 `verify` 规则检查（§6.12），写出 `validate` 只判断结构上能否表达（与旧 spec E-01 一致）。结构校验清单：
  1. `len(tuning) == stringCount`；
  2. `tuning` 严格递增；
  3. `measures[].index` 从 1 连续；
  4. `measureCount == len(measures)`（计算字段）；
  5. 非 rest 小节 tick 和 == 生效拍号（**音乐不变量，由 verify 检查，不进结构校验**）；
  6. 事件列表 `measure` 严格递增；
  7. `string ∈ 1..stringCount`、`fret ∈ 0..fretCount`。
- `schemaVersion` 与 `version` 由同一常量派生；`Meta.generatedAt` 用 UTC 毫秒。
- 写盘：单一路径 `atomic_write_json()`（同目录 `.tmp` → `fsync` → rename；Windows `MoveFileExW(MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)`）。
- 旁路证据（不破坏 v3）：`judgements.json`、`evidence/*.json`、`read/*.json`、`calls/*`；IR 只放交付所需字段。
- Schema：`schemas/ir-3.0.json`（JSON Schema 2020-12）为规范文本；C++ 结构体由 CI 契约测试保证双向一致（序列化→schema 校验；golden→反序列化）。

### 5.4 证据模型

```cpp
template <class T>
struct Evidence {
  T value;
  double confidence;             // 0..1，可缺省为 1
  std::vector<EvidenceRef> refs; // page/system/measure/crop/call
  std::string detector_id;       // 对应 catalogs/params.toml
  uint32_t params_version;
};

enum class AbstainReason { NoSymbols, HeadFillUnknown, StemMissing, BeamFlagConflict,
                           LevelsGt3, FlagUnknown, BeamGroupConflict, RestUnknown,
                           MultiRest, NoTimeSignature, GlyphUnknown, OutOfRange,
                           Unreadable, LowConfidence, NotImplemented };

template <class T>
using Detected = std::variant<Evidence<T>, Abstain>;   // 没有"空值"

template <class T>
using Outcome = std::variant<T, Abstain, Diag>;        // 阶段/规则用
```

规则：

- 检测器只输出候选/证据，不输出音高/时值语义（旧 spec R-12/R-13 的边界）。
- `Abstain` 必带原因；禁止 `std::nullopt` 表示"不知道"。
- 语义层消费 `Detected`，决策记录写入 `judgements`；不得把弃权改写成"休止/空小节"（旧版 M-09 的语义缺口，新增 `MeasureStatus::Abstained` 旁路）。
- `pitch` 是 `tuning[string-1] + fret` 的派生只读视图；`pitchClaim` 单独存为声明证据，不进权威字段。

### 5.5 事件流 v1

- `catalogs/events.yaml` 定义：`name`、`stage`、`level`、`data` schema、`since`、`status(active|reserved|deprecated)`。
- 生成 `enum class EventName`、`enum class Stage`、每个事件的 `Data` 结构体；`emit` 只接受强类型；未登记事件**编译失败**。
- 事件信封：`v=1`、`seq`（sink 唯一持有，从 1 连续）、`ts`（UTC 毫秒 `Z`）、`level`、`stage`、`event`、`data`（JSON）。
- 两条流：stdout 只 NDJSON（`--format ndjson`）或 human（`--format human`）；stderr 日志；`events.ndjson` 永远落盘且只写 NDJSON。
- `run.started`/`run.finished` 各恰好一次：`RunGuard` RAII；任何异常/阻断/中断路径都走同一收尾函数。
- 字段名兼容：JSON 里用旧名（如 `class`，C++ 成员可叫 `input_class`）；金额用数字还是字符串按旧实现（四位小数字符串）而非 spec 示例，避免破坏 GUI。
- 事件目录一致性测试：CI 枚举每个事件发一遍，校验 schema；spec 生成的表与 `events.yaml` diff 必须为空。
- `progress`：v1 实现简单节流（≤5 次/秒，stage/done/total/unit）；不实现就标 `reserved`，禁止半实现。

### 5.6 配置与参数目录

- `catalogs/config_schema.toml`：键、类型、默认、范围、归属（default/provider/CLI）、版本。生成 C++ 解析器、`Config` 结构、旧 spec §5 参数表。
- 合并顺序：`config/default.toml` → `config/providers/<name>.toml` → CLI 覆盖；未知键即 `ConfigError`；生成 `configSha` 写入 `run.started`/缓存键。
- `catalogs/params.toml`：检测器/算法参数，每条 `{id, value, unit(deg|px|ratio|count|ms), scope, profile, doc_ref, samples, rationale}`。生成：
  - `params.gen.hpp`（`constexpr` 常量）；
  - `docs/detectors.md` 的明细表（自动生成，不手改）；
  - 测试锁值表。
- 规则：代码里禁止出现未登记的数字常量（clang-tidy 自定义检查 + code review）；`px` 单位必须写明"为什么不能换成 deg"；新增/修改参数必须同时改目录、生成物、golden。
- 配置查找顺序：`--config-dir` > `AIAOMR_CONFIG_DIR` > 可执行文件旁 `share/aiaomr/config` > 源码树（仅测试）。

### 5.7 Artifact store、缓存与恢复

**一个 store**：`ArtifactStore`，内容寻址，统一信封：

```json
{"_cache":{"format":1,"kind":"pageset","version":3,
           "inputSha":"...","configSha":"...","algoVersion":2,
           "paramsSha":"...","deps":["..."],"createdAt":"..."},
 "payload":{...}}
```

- `ArtifactKey = H(kind‖inputSha‖configSha‖algoVersion‖paramsSha‖deps)`；`deps` 是上游 artifact key（有向图）。
- 读取：信封缺失/版本不符/键不符/JSON 损坏 → **miss**（不是崩溃）；写入原子。
- 公开视图：`out/<song>/pageset.json`、`skeleton.json`、`measures/*.json`、`ir.json`、`judgements.json` 从 store 物化，保持旧路径兼容；store 在 `out/<song>/artifacts/`。
- 版本集中：`contracts/cache_versions.hpp`（或生成）唯一登记 `pageset/skeleton/profile/printed/rhythm/tab/align/stitch/...`；no scattered constants。
- `--resume`：pipeline 统一查 store；`--force <stage>` 使该 stage 及 DAG 下游失效；stage 不自审 CLI。
- **Call cache**（AI 专用）：
  - `CallKey = H(inputSha‖cropSha‖promptId‖promptVersion‖schemaVersion‖provider‖model‖semanticRequestHash)`；
  - 按调用类型组装：**图像调用**含 `cropSha`；**文本调用**（route/correction/全局事实）`cropSha` 为空，用 `factsSha`（机器事实规范化哈希）替代，确保算法/参数版本变化会使旧 corrections 失效；
  - 记录原始请求（未追加 repair 文本）+ 最终请求 + 响应 + usage + attempts；
  - 命中即复用、不重新发请求；重试不改变 key（修 A-02），计费按下条不变式执行。
  - 计费不变式：缓存命中/回放**不计费**；每次真实 HTTP attempt（成功或失败）**恰好计费一次**；ledger 条目 id = `CallKey + attemptNo`，保证同一 attempt 不重复入账（resume 命中缓存 → 不计费）。
- 任何缓存/回放都不得跨输入误复用：key 必须包含 input sha 与 layout/config 版本。

### 5.8 成本账本

- 内部单位：`int64` **微元**（1e-6 元）。价格表存"微元 / 百万 token"整数：miss 1,000,000、hit 20,000、out 4,000,000（对应 1.0 / 0.02 / 4.0 元）；峰价翻倍。
- 计算公式：`cost = (miss*miss_price + hit*hit_price + out*out_price + 500000) / 1000000`（half-up），全整数；对外格式化为 4 位小数。
- 预算：`cny_per_8measures = 15,000` 微元；`call_measures = max(1, 该次调用覆盖的小节数)`；**有**小节分母的调用单次额度 = `per8 * ceil(call_measures / 8)`（修旧版 C-05 单位混用），**无**小节分母的调用（route 预读、全局事实、结构读）跳过单次闸、只走累计闸并在事件标注；累计上限 = `per8 * ceil(total_measures/8)`。
- 账本：append-only `cost.jsonl`；`metrics.json` 只做汇总；每次调用/每次失败尝试都 `charge`；`cny`（谷价）、`cnyActual`（峰价，显式 `is_peak(now)`）、`cnyPer8` 三口径。
- 预算闸检查点：调用前只做**累计预估预检**（预估超限即阻断，避免付费后才发现）；调用后按实际 `charge`，在 `charge` 内执行单次额度与累计上限两道闸。

### 5.9 AI 边界与 prompt/schema 单一真相

- `aiaomr_ai` 只做两类决策（route/correction）+ 读谱调用/全局事实兜底；不读图做检测，不产出 IR。
- 输入类型强制：
  - `RouteRequest` 只有 `PageProfile` + 全局约束（无图片字段）；
  - `CorrectionRequest` 只有机器事实（无 notes/图片字段）；
  - `ReadRequest` 才有 `ImageBlob`。
- 输出 schema：`schemas/ai/*.json`；C++ 校验器由 schema 生成（或手写 + schema 契约测试）；prompt 字段表也从 schema 生成，禁止手写两份。
- Prompt：`prompts/<name>/prefix.md` + `suffix.md`（或单模板 `{{suffix}}`）；**版本号只进请求元数据/后缀**；编译期嵌入二进制并校验 sha；golden 断言前缀逐字节稳定。
- 四道闸：G1 请求约束（prompt+schema+几何提示）→ G2 严格解析（禁止正则抠 JSON）→ G3 结构校验（schema）→ G4 业务不变量（music）。
- 失败即默认：无 key/超时/schema 非法/低置信 → 回落默认管线 + warning，不阻断（预算超限除外）。
- Correction 采纳：整组 all-or-nothing；证据对原始读计算；机器值优先；`string/fret/mute` 的 AI 修正只在机器弃权块真正生效（继承旧版语义）。

---

## 6. 子系统设计

### 6.1 foundation

- `Result<T>`（`std::variant<T, Diag>`，无异常）、`Diag`、`ErrorCode`；
- `Sha256`：自建小型 SHA-256（约 200 行 + NIST 测试向量），不引入 OpenSSL/libsodium；`hex` 编解码；
- 规范化 JSON：键排序、固定浮点格式；`atomic_write()`；`read_json_strict()`；
- `Clock`（UTC）、`is_peak(now, peak_hours, tz)`；`TaskExecutor`/`parallel_map`/`stop_source`；
- 日志：stderr、级别、字段化；敏感信息脱敏（API key/完整 prompt/完整响应）。
- 不做：业务语义、文件布局策略。

### 6.2 imaging

- 解码：PNG 用 libspng（快、无 OpenCV 版本差异），JPEG 用 libjpeg-turbo，其余 OpenCV `imread` 兜底；>64 MP 按系统边界分块（R-06）。
- EXIF transpose（R-01）；RGB→`DetectionGray`（彩色像素置白）与 `Luma` 两种视图，**只保留这两种**（旧版三套灰度）。
- 原语：`adaptive_cut`、`line_runs`、`uniform_spacing`、连通域排序、`line/col` 投影；所有阈值从 `DetectorParams` 进。
- 裁片渲染：`render_crop(page, box, deg)` → `ImageBlob` + `CropTransform`；编码 PNG（libspng）。
- 验收：同一输入在 Windows/Linux 解码像素 sha 相同；灰度口径测试；无 OpenCV 全局状态。

### 6.3 vision/layout

- `find_systems`：行 run → 五线组 + TAB 组唯一配对（`system.py` 语义保留）；TAB 线数 **6→5→4**（修 L-01）或按线距连续性增长，禁止固定 4。
- `find_measure_grid`：TAB 带竖线 → 反复记号合并 → 首尾装饰剔除；系统首尾 `<0.45×中位宽` 规则（R-04）。
- `headerX1`：谱号/调号/拍号字形串右缘；失败回退。
- 印刷号链：五道闸；只作局部证据；`PrintedChain{entries, reasons, gridUncertain}`。
- `CropPlan`：按系统带 + 小节分组 + `target_mp + max_measures_per_call`；`Crop.deg` = 裁片内实测；`Crop.has_clef` 强制；`CropTransform` 显式。
- Profile：`LayoutProfile{Class3, Class5Video}` 显式参数集；禁止散落 `deg<=24`。
- 验收：pageset 与旧版差分（系统/小节计数精确，坐标容差 ±0.5 px；`deg` 比较按 §8.3 的像素推导区间）；R-04/R-08/R-10 回归样本。

### 6.4 vision/symbols

- 五线谱：`heads`（解析椭圆模板 + NCC + 加线补扫）、`accidentals`、`stems`、`beams`、`flags`、`dots`、`rests`、`ties`、`numbers`、`headers`；每个检测器纯函数，输入 `GrayView + SystemGeometry + DetectorParams + TemplateSet`，输出 `Detected<T>`。
- TAB：`lines`、`bars`、`digits`（不抹弦线）、`glyphs`（SVG kNN）、`slides`；`TabBlock`/`TabGlyph` 带弦号与 x。
- 模板/缓存：`TemplateSet` 显式传入，禁止全局 `lru_cache`；模板版本进 `paramsSha`。
- 性能：符头扫描先做 ROI/金字塔预筛（旧版 90 模板 × 2.3–2.5 s/系统不可接受）；分层扫描与早停；目标见 §9.7。
- 验收：符号计数/位置与旧版 golden 对比；**TAB 字形分类准确率**（LOO raw/strict：ND-v2 0.918/0.903、六兆年 0.995/0.997，文档口径）与**TAB 机器读逐小节"弦+品全对"**（ND 73/73、六兆年 127/127，文档口径）分开设门，需重冻；不得用后者掩盖前者回归。

### 6.5 vision/skeleton

- CV 主读：拍号/调号/多小节休止/印刷号/谱号（固定低音谱号）；模板来自 `skeleton` 参数集。
- 分级：P0 拍号+调弦/弦数、P1 调号、P2 速度/多小节休止、P3 曲名/作者；缺项兜底，不失败（S-01/S-05）。
- 变化点：事件列表 `{measure, value}`；续行不印 ≠ 变化；A11/A12 聚类检测由 music/verify 负责。
- 模型兜底：只允许一次头部调用，走 `ai`；text/数字字段；失败默认。

### 6.6 vision/normalize（preprocess + class-5）

- pre-locate：`PreProfile`（缩略图 ≤1600 长边、0.3 s/页）→ `deskew`（仅 **1° < |skew| ≤ 5°** 触发，>5° 保持原图）/`lowres`（仅 **MP < 1.6 且页高 ≥ 800 px** 触发）；干净页 no-op，像素 sha 不变；失败保留原图 + warning（PP-01..05）。
- class-5：帧序/去重以**印刷号链 + 系统带重叠/IoU** 为主证据；行投影互相关只用于排序方向一致性告警；位移估计只出现在 **≥5 帧滚动拼页**（滚动互相关 + 2D 模板校验）与默认关闭的共识路径；4 帧路径按 `PageAssembly.bands` 机械裁切。UI 掩码只作"无证据"，不改像素；另有白控件、小节线闭合。输出 `NormalizedPages{pages, frameOrder, dedupe, stitchMode, uiEvidence, warnings}`。
- 边界：class-5 v1 只承诺冻结样本（花火 page1 + 4 帧整曲实验）；SWM/雨爱只作开发语料，不承诺准确率。
- 验收：class-3 四曲 16 artifact sha 不变；class-5 page sha 与旧版逐字节相同（或记录偏离）；`fix_task_deg` 不再存在。

### 6.7 providers

- `IProvider`：`caps()` + `read(VisionRequest)` + `read(TextRequest)`；返回 `CallOutcome{content|Diag, usage, attempts, duration}`；**失败也带 usage**。
- `Capabilities` 17 字段与旧版一致（name/model/supports_vision/image_token_rule/max_side_px/max_images_per_request/max_image_bytes/supported_formats/supports_json_mode/supports_detail_param/supports_thinking_toggle/max_concurrency/pricing/peak_pricing/peak_hours/retry_empty/retry_http）。`pricing` 与 `peak_pricing` 是两个独立价格表（谷/峰），`cnyActual` 只读后者。
- HTTP：libcurl easy + share；三段超时（connect 10 s、total 300 s、low-speed）；错误分类 `Retry/Fatal/Auth`；401/403 不重试；永久网络错误不重试；响应体上限 32 MiB。
- `min(config, caps)` 在构造处一次性夹紧；未消费 caps 字段要么接线要么删（旧版 A-05）。
- 记录/回放：`CallRecord` 唯一格式（request/response/usage/meta）；`--provider stub` 只读记录，禁止网络；版本不符 → miss + WARN（旧版 D-12）。
- 价格：`PricingTable` 整数微元/百万 token；峰时判定显式；节假日表作为配置（v1 可空，但必须显式记录限制）。

### 6.8 ai/measure（读谱与全局事实）

- 裁片来自 `CropPlan` + `ImageBlob`；`has_clef` 闸门；尺寸/像素预算；`max_measures_per_call` 从配置。
- Prompt 渲染：prefix 稳定 + suffix（小节号/拍号/调号/调弦/expectedBlockCount/引用条说明）；版本元数据。
- 调用：`read_systems(tasks) -> MeasureResult[]`；并发 `min(cfg, caps)`；重试 ≤1 + 500 字错误摘要；严格 JSON。
- 结构校验：schema（fret 范围/string 可空/非休止拍有音符/小节号逐项一致）；失败 → `E_VLM_SCHEMA` 系统级。
- 几何提示：TAB 弦线 y、数字块数 claim/expected、`string` 由几何定（RD-13）。
- 全局事实：`global_facts.py` 语义保留；失败不抛业务异常，返回 `(facts|none, error, usage)`；usage 必进账本。
- 验收：回放测试覆盖 401/429/空返回/schema 失败/usage；无真实网络。

### 6.9 ai/decide（route / correction）

- `RouteRequest` 只含零成本画像与全局约束；`CorrectionRequest` 只含机器事实；两者类型无图片字段。
- 闭集：`OpId` 枚举由 `OperationRegistry` 表生成；correction 字段枚举 + 值域校验。
- 缓存：复用 §5.7 的 `CallKey`（文本调用的 `semanticRequestHash` 覆盖机器事实表与算法版本）；版本不符 miss；不缓存失败。
- 失败：返回 `AiUnavailable`（含 usage/attempts）；上层默认管线 + warning；不阻断。
- 验收：干净页 0 调用；非法 opId 拒绝；盲读约束（facts 无 notes 字段）由类型与测试双锁。

### 6.10 music/notation + rhythm + tab

- `Note{string, fret}` + 派生 `sounding = tuning[string-1] + fret`（TAB 权威，只读视图）；谱面推导 `written → staffSounding = written + clefTranspose` **只作证据层**，供 A2 对账；`pitchClaim` 是独立的声明证据。禁止把两条推导合并，禁止写 IR 权威字段。
- `Duration`/`Ticks`：整数 tick 表；附点因子整数；`expected_ticks = beats*32/beatType` 整数。
- `pitch`（谱面证据）：符头中心 → 线/间 step → 书写音高（低音谱号最下线 G2）→ 调号/临时记号 → `written + clefTranspose`；偏差 >0.25 半格 abstain。
- `rhythm`：符号类别查表（实/空心/干/梁/钩/附点/休止）；`sumMatches` 与 `status` 分离；不按横向间距推时值。
- TAB 事实：`TabBlock{string,fret,x,tied,mute}`、`TabGlyph`；机器值覆盖 AI 值（`apply_machine_values` 语义）。
- tie：`tie`（向后连）/`tieFromPrevious`（后半）成对；全曲只 finalize 一次。

### 6.11 music/structure（图=仪器；结构分=保留的 class-5 裁决项）

- **图和关系边默认只作仪器**：候选/关系/证据图用于审核与指标，不进决策；输出确定性排序 + `Truncated(n)` 显式。
- **结构分是独立的特性开关**：旧版 class-5 `read_merge` 的 `rank_key` 已包含结构分（文档口径 P3a→P3b-lite coverage 0.566→0.8434、notes 224→380），默认**保留当前 class-5 行为**，不得整体关闭后当作等价。开启/关闭都进 `params/config`；M5 前补"仅硬约束+锚定 vs 再加结构分"的消融。
- 若决定默认关闭，必须写入 `known-deviations` 并重冻 class-5 golden，不得静默改变行为。
- 记录反复/ending/jump/section（v1 至少写 IR `structure`；展开规则单独测试）。
- 删除：`W_RIFF`/`riff_deviation`/`group_durations`/恒 0 的 appearance 分等死代码。

### 6.12 music/verify

- 规则表 `enum class Rule {A1..A12}`，每条 `check(const IrDraft&, ...) -> RuleResult{applicable, alarms[]}`：
  - A1 拍和；A2 pitchClaim；A3 范围（**先于 A2**，用 checked accessor）；A4 数字↔音头（改为真检查或删除）；A4b 绑定；A5 调弦；A6 tie 音高；A7 印刷号链 + **框数对账**；A8 字形标签；A8b 块数；A9 多小节休止 + **曲末校验**；A10 unreadable；A11 换拍号聚类；A12 换调号聚类。
- 不抛异常：越界 → `applicable=false + Diagnostic`；`NotImplemented` 显式列在启动/verify 事件中。
- 报警不阻断；A11/A12 产出"候选"而非直接改 IR。
- 验收：每个规则至少 2 个正/反例；A2 越界不再崩；A6/A10–A12 有实现或有明确降级记录。

### 6.13 music/finalize + assemble

- finalize（纯函数，全曲一次）：dedupe → unreadable 隔离 → tie 全曲链 → 双向校验；输出 `FinalizeReport`；不改音符集合。
- assemble：多小节休止展开（N 来自 `MeasureRead.multiRest`——骨架 CV 计数字形或号链反推；**A9 只做对账报警，不提供 N**）、`index` 连续、`printed` 优先/累加兜底、时间签名事件映射、结构记录；IR 组装只此一处。
- `Structure` 不再恒空：反复/ending/jump/section 至少记录；展开规则与 IR 写入分测试。
- abstain：`MeasureStatus::Abstained` 只存在于 pipeline/证据层；**IR v3 无 abstain 字段，进入 IR 后仍是 `rest=true` 空小节**，下游不可区分。若要让 IR 可区分，必须升 v3.1 并重评 Q-01，不能靠旁路"暗中区分"。

### 6.14 gp5

- `IGp5Writer`：`validate(IR) -> Diags`、`build(IR) -> bytes`、`verify(IR, bytes) -> Diags`；上层只依赖接口。
- `SidecarGp5Writer`（M3）：Python + PyGuitarPro，stdin/stdout 单行 JSON 协议（`protocol:1`、`cmd:write`、`irPath`、`outPath`、`encoding:cp936`）；只写 `<out>.tmp`，主进程 fsync+rename；60 s 超时；sidecar 只报 `E_BUILD_VALIDATE`/`E_BUILD_ROUNDTRIP`（`E_AUDIT` 由主进程独立 audit 阶段产生）；启动握手校验版本；同一 IR 输出字节相同。
- `NativeGp5Writer`（M5）：目标字节 sha 相同；做不到则退到 audit 同分 + IR 往返一致，并记录偏离。
- 修正旧版契约：`tieFromPrevious` 落成 `NoteType.tie`；`note.tie` 起点不落盘（旧契约），roundtrip 同时校验 tie 下标；4 种滑弦 + `dead_note` 之外的 techniques 未支持项**计数**而非静默丢弃；validate 补调弦升序；cp936 逐字段编码；`build` warning 进事件。
- audit：Node + alphaTab 独立校验器；不可用即 skipped；不得因 skipped 跳过 roundtrip。

### 6.15 pipeline + cli + events

- `RunOptions`（CLI 解析结果）与 `RunState`（阶段产物 `std::optional<T>`）分离；阶段函数只收所需输入。
- Pipeline：DAG 调度、`--until/--force`、resume、取消、终态；`RunGuard` 保证 `run.finished`。
- ArtifactStore/CostLedger/EventSink/Delivery 由 pipeline 持有；stage 只接收接口引用。
- CLI：`run`（兼容旧参数）、`--config-dir`、`--provider`、`--format`、`--strict`、`--resume`、`--force`、`-v/-q`；**无业务判断**。
- human 渲染：表驱动（事件 → 一行摘要）；只打阶段摘要与最终块；明细进 `run.log`；`run.log` 真正落 stderr 全文。
- 退出码：由唯一映射表决定；`--until` 提前停止 → `status=stopped`，仍发成本字段（修 C-08）。

### 6.16 tools / eval

- `aiaomr-eval` 独立可执行：读 truth + `thresholds.toml`，输出 `eval.*` 事件/JSON；8 个指标（旧版只 4 个）+ selftest（故意破坏候选必须被抓）。
- `tools/gen_contracts.py`：从 catalogs/schemas 生成 C++、文档表、prompt 字段表；CI 校验生成物与源一致。
- `tools/checks/`：layers/include、事件目录、参数目录、文档表、字节确定性。
- `tools/oracle/`：一次性 Python 差分导出（pin 环境 + stub replay）；不进入常规 CI。
- `tools/audit.mjs`、`dump.mjs`：Node + alphaTab（`npm ci` + lockfile；外部校验）。
- `tools/bench`：Google Benchmark / 自建计时；输出 JSON 存档。

---

## 7. 数据与文件布局

### 7.1 语料（新仓库根）

```
corpus/
  manifest.json               # song/id, images[], truth, license, source, pageScope, evalScope, split
  class3-night-dancer/
    images/…                  # 需从旧机器/用户恢复（当前归档缺失）
    truth/NIGHT DANCER.gp5
    golden/…                  # 冻结的 pageset/ir/gp5 sha
    LICENSE-NOTES.md
  class3-old-man/ class3-kletka/ class3-rokunen/ …
  class5-hanabi/
    images/1..4.png
    truth/打上花火.gp5
    truth-user.json            # 107 小节用户手写 truth，与 truth/ 并列
    golden/…
```

- **四件套**：images、truth、license/source、manifest；缺一不可评测。
- "四曲"统一定义为 **class-3 四首**（NIGHT DANCER / 老人与海 / Клетка / 六兆年）；花火是 class-5，单列。
- 缺失项：class-3 四曲图片、六兆年 truth；**M0b** 从旧机 `E:\Bass Guitar\AIAOMR`/`out/p1` 或用户提供恢复，否则差分门只能覆盖已有 fixture。
- truth 只作评分/差分，不参与调参；用户手写 truth 单独标注。
- 版权：商业曲谱不公开分发；仓库内加许可说明与来源；对外发布前重审。

### 7.2 运行产物（保持旧路径兼容）

```
out/<song>/
  run.json                    # runId/configSha/versions/argv
  events.ndjson               # 永远 NDJSON
  metrics.json
  cost.jsonl
  run.log
  input.json
  normalize/…
  pageset.json                # 稳定视图
  printed-chain.json
  skeleton.json
  measures/<callId>.json
  read/tab-facts.json
  calls/<callId>.{req,resp}.json
  alarms.json
  judgements.json
  corrections.json
  ir.json
  <song>.gp5
  audit.json
  artifacts/<kind>/<key>.json # 内容寻址 store（内部）
```

- 稳定视图与 store 的关系：store 是唯一事实；视图是物化缓存（可重建）。
- 所有 JSON/GP5 原子写；坏缓存当 miss；不产生半截文件。

### 7.3 配置/目录/生成物

```
catalogs/*.yaml|toml   → build/generated/*.hpp + docs 表 + prompt 字段表
schemas/*.json         → build/generated/*_validator.cpp（或手写校验器 + 契约测试）
```

- 生成物不入库（或入库但 CI 校验可重现）；禁止手改生成物。
- `paramsSha` 由 `catalogs/params.toml` 规范化哈希；改动必 bump 缓存版本。

---

## 8. 旧 → 新映射

### 8.1 映射表

| 旧模块 | 新 target | 处置 | 备注 |
|---|---|---|---|
| `kernel/ir.py` | `contracts/ir` + `schemas/ir-3.0.json` | Port schema / Rewrite code | 结构校验补全；音乐不变量归 verify |
| `kernel/contracts.py` | `contracts/geometry` + `contracts/evidence` | Rewrite | hints → 强类型 |
| `kernel/errors.py` | `foundation/errors`（生成） | Port 表 / Rewrite | 唯一映射；contracts 不自持 ErrorCode |
| `kernel/config.py` | `foundation/config` + `catalogs/config_schema.toml` | Rewrite | 未知键报错；install share |
| `events/*` | `contracts/events` + `pipeline/events` | Port 契约 / Rewrite | `events.yaml` 生成 |
| `cli/run.py` + `stage_*` | `pipeline/stages` + `cli` | Rewrite | DAG/Stage 枚举 |
| `cli/{budget,control,context,delivery,helpers,geometry_cache}.py` | `pipeline/{cost,run_state,delivery,store}` | Rewrite | 单账本/单 store |
| `cli/{bridges,geometry_evidence,reread}.py` | `pipeline/adapters` / `tools` | Rewrite/Drop | reread 旧链废弃 |
| `cli/{preprocess,stage_input}.py`（class5） | `vision/normalize` | Rewrite | 一等阶段 |
| `providers/*` | `providers` | Port 语义 / Rewrite HTTP | 只有它 link curl |
| `measure/crop_plan`、`crop_render`、`crop_manifest` | `vision/crop` | Port | `Crop.deg` 语义修正 |
| `measure/read`、`vision_retry`、`schema` | `ai/measure` | Port | prompt/schema 生成 |
| `measure/global_facts`、`structure` | `ai/measure` | Port | CV 主读、AI 兜底 |
| `measure/route`、`correction`、`text_call` | `ai/decide` | Port | 类型禁图 |
| `measure/prompt_registry`、`prompts` | `ai/prompts` + `catalogs` | Port/Rewrite | 版本不进前缀 |
| `measure/{align,convert}` | `music/tab` + `music/notation` | Port | 弦号换算一处 |
| `measure/rhythm_review.py` | `tools/research` | Drop | 实验线不进产品 |
| `score/locate/{page,preprocess,system,skeleton_*,staff/**,tab/**}` | `vision/layout` + `vision/symbols` | Port 算法 / Rewrite 接口 | 33 文件 staff 拆分按能力重组；`ink.py` 单列在下一行 |
| `score/skeleton*` | `vision/skeleton` | Port | CV 主读 |
| `score/locate/ink.py` | `imaging/ink`（观测原语） | Port | 纸色归一化/迟滞/质量门；不写业务 |
| `score/class5/{scroll,stitch,align,consensus}.py` | `vision/normalize` | Port | 帧序/去重/拼页；consensus 默认关闭 |
| `score/class5/time_signature.py` | `vision/skeleton` | Port | box 域拍号事件 |
| `score/class5/ink_read.py` | `music/read`（class-5 分支）+ `imaging/ink` | Port | 依赖 rhythm，不能放 vision |
| `score/preprofile.py` | `vision/normalize` | Port | 干净页 no-op |
| `score/staff/**` | `music/notation` + `music/rhythm` | Port | 单音符真相 |
| `score/structure/**` | `music/structure` | Port 仪器 / 裁决待消融 | 默认不裁决 |
| `score/verify/**` | `music/verify` | Port + 补 A6/A10–A12 | 规则枚举 |
| `score/assemble/**` | `music/assemble` | Port + Structure 记录 | 展开/编号 |
| `score/finalize_notes.py` | `music/finalize` | Port | tie 单实现 |
| `score/integrate*.py` | `music/correction_apply` | Port | `Correction` 改 contracts POD（AI 产出、music 消费），禁止 music→ai |
| `score/tab/**` | `vision/symbols/tab` + `music/tab` | Split | 检测 vs 事实 |
| `score/geometry_measures`、`rhythm_second_opinion` | `pipeline/vision_read`（CV/缓存/进程/双 cut）+ `music/read`（纯映射/裁决） | Port 拆分 | 避免把 cv2/进程池带进 music |
| `score/read_merge.py` | `music/structure/merge` | Port（class-5） | 硬约束+锚定 |
| `score/route`、`ai_router` | `pipeline/route_policy` + `ai/decide` | Rewrite | 单入口 |
| `score/metrics/**` | `tools/metrics` | Move | 仅仪器 |
| `writers/gp5/**` | `gp5/native` + `apps/sidecar` | Port 语义 / Sidecar 先行 | 三步契约 |
| `writers/audit.py` | `gp5/audit` | Port | Node 可选 |
| `eval/**` | `aiaomr_eval` / `tools/eval` | Rewrite | 8 指标 + 门禁 |
| `tools/**` | `tools/**` | Adapt | 保留概念，去外部路径 |
| `legacy/geometry/**` | — | Drop | 只归档 |
| `assets/glyphs/**` | `assets/glyphs` | Keep | 冻结 + sha 锁 |

### 8.2 明确要修的旧缺陷（先修再迁；标 P0 的优先）

| 旧问题 | 修法 |
|---|---|
| 三套缓存/幂等 + `callId` 位置号（A-01，P0） | 单 store + 单 CallKey；`callId` 回 spec 哈希；公开视图兼容旧路径 |
| prompt 与 schema 双源（A-08，P0） | schema 生成字段表与校验器；CI 锁"两份"一致 |
| TAB 只认 4 线（L-01） | 6→5→4 或按线距连续性；新增 5/6 弦合成测试 |
| A2 越界 IndexError（M-02） | A3 先于 A2；checked accessor；IR 边界校验 |
| prompt 版本冗余进模板（A-16，P1 清理） | 版本只进元数据/后缀；前缀 sha golden（不是"整段必 miss"） |
| 重试成功 resume 重复付费（A-02） | CallKey 用原始请求；记录 repair 请求另存 |
| 失败调用漏账（A-03/A-04） | CallOutcome 必带 usage；所有路径 charge |
| `run.finished` 不保证恰好一次（C-01） | RunGuard + Result 全链路 |
| `tie` 不写出/技巧静默丢（A-07） | 按旧 spec 修正；技巧计数进事件 |
| `Structure` 恒空（M-11） | 至少记录；展开规则测试 |
| class-5 `deg` 放大 59.8× 补丁（L-04） | `Crop.deg` 定义为裁片内实测；删除 fix_task_deg |
| 事件契约 15 缺/19 多（C-03） | 事件目录裁决；生成 + 一致性测试 |

### 8.3 必须保留以通过差分的行为

- 坐标数值/排序/网格切分；检测器参数值；印刷号链判据；TAB 字形分类参数；GP5 字节语义。
- 差分容差：整数/计数/字符串**精确**；同实现双跑精确；跨实现坐标 `±0.5 px`，`deg` 不直接按 `±0.01 deg` 比（`deg=(bottom-top)/4`，两线各 ±0.5 px 会放大到 ±0.125–0.25 deg）——改为比较"按像素容差推导的 deg 区间（约 ±0.05–0.25 deg）"或比较 deg 归一化后的格单位量；IR 语义（音符集合/时值/结构）精确。
- 不要求缓存文件逐字节与旧版相同；只要求"稳定视图"（去除时间/耗时/路径字段）。

### 8.4 已知偏离清单（初始）

新建 `doc/architecture/known-deviations.md`，每条记录：旧行为、新行为、原因、影响、新 golden、批准人。初始条目：
1. TAB 5/6 弦检测修正；
2. A2/A4 等不变量行为变化；
3. class-5 `deg` 语义修正；
4. 事件目录收敛（部分旧事件标 deprecated）；
5. GP5 `tie`/技巧写出修正；
6. 缓存文件格式/路径变化（公开视图不变）。

---

## 9. 测试与验收体系

### 9.1 测试层级

| 层 | 目录 | 内容 | 运行时机 |
|---|---|---|---|
| 契约 | `tests/contract` | IR/事件/AI 载荷 schema；错误码表；配置表；生成物一致 | PR |
| 单元 | `tests/unit` | 纯函数：几何原语、检测器、乐理、规则、装配 | PR |
| 集成 | `tests/integration` | stage 函数 + fake provider + temp store；失败/取消路径 | PR |
| golden | `tests/golden` | 稳定视图字段 diff；GP5 sha；事件流 golden | PR/nightly |
| 语料 | `tests/corpus` | 真图 + truth + 准确率门（class-3 四曲、花火页 1） | nightly |
| 差分 | `tests/differential` | 旧 Python oracle 产物对比（一次性/离线） | M1–M4 本地/手动 |
| 确定性 | `tests/determinism` | 双跑稳定视图；跨 OS；TZ/locale | nightly |
| 性能 | `tests/perf` | Google Benchmark；冷/热/resume；内存 | nightly |
| 模糊 | `tests/fuzz` | JSON/IR/CLI 解析器；sanitizer | nightly |
| 外部校验 | `tests/external` | Node/alphaTab 输出契约（`audit.result`/dump 的 JSON schema、版本字段）；不可用即 skip | nightly |

框架：**Catch2 v3**（CMake/CTest 原生、无运行时依赖）；可选 RapidCheck（属性测试）、Google Benchmark。

### 9.2 契约测试（最高优先）

- 每个外部 artifact 一份 schema：IR、pageset、skeleton、tab-facts、judgements、事件、GP5 sidecar 协议。
- 每份 schema 至少：合法样本通过、缺字段/越界/未知字段失败、roundtrip 稳定。
- 事件目录：枚举每个 `EventName` 发一遍 → schema 校验 → 与 `events.yaml` 一致；`run.started/finished` 双发/漏发测试。
- 错误码：每个 `ErrorCode` 有严重级/退出码断言；`Severity::System` 不能阻断的编译期测试。

### 9.3 Golden

- 稳定视图：去掉 `generatedAt/seconds/durationMs/timings/cny/paths` 后逐字段 diff；沿用旧 `baseline_metrics` 的 drop keys 思路。
- 字节级：GP5 先规范化（固定排序/编码/换行）再 sha256；golden 清单入 `corpus/<song>/golden/sha256.json`。
- 每个里程碑新增/更新 golden 必须同时更新 `known-deviations`（如适用）。

### 9.4 差分（旧 Python 作为 oracle）

- 一次性：固定 Python 3.10 + 锁定依赖 + `--provider stub` + 入库回放夹具；**导出集与 §9.5 的 16-artifact/golden 清单同源**（pageset、printed-chain、skeleton、tab-facts、rhythm-geometry、judgements、measures、IR、events/metrics 稳定视图、GP5 规范化字节）；清单进 `corpus/manifest.json` 或复用旧 `baseline_metrics.ARTIFACTS`，不得出现"导出的东西验证不了要验的门"。
- 对比：稳定视图逐字段；容差表见 §8.3；差异分类（数值/结构/已知缺陷）。
- 冻结：差分结论转成 golden 后，**常规 CI 不再依赖 Python**；只在 nightly/手动保留 oracle job（可选）。
- 风险：旧版自身 bug、OpenCV 差异、环境腐烂；用 `known-regressions` 白名单 + 一次性产物冻结。

### 9.5 语料与语料门

- `corpus/manifest.json` 四件套；`split: dev|test` 防止调参污染测试集。
- 门槛（先声明后测量）：
  - `string_fret ≥ 0.90`、`bars_add_up ≥ 0.95`、`alarm_resolved = 1.00`；
  - audit `pitchMismatch = 0`、`barErrors = 0`；roundtrip OK；
  - class-5 花火页 1：alignment 51/51 + string+fret 88/88（文档口径，重冻后确认）；
  - 四曲 16 artifact 稳定视图 sha 全等（class-3 回归门）。
- 缺语料在 release/nightly **失败而非 skip**；PR 用合成/单页 fixture。

### 9.6 确定性门

- 同输入双跑：稳定视图逐字段相等；GP5 规范化 sha 相等。
- 跨 OS：Windows/Linux 各跑一次；换行/编码/浮点格式差异暴露。
- 环境固定：`TZ=UTC`、`LC_ALL=C`、`SOURCE_DATE_EPOCH`；JSON 键排序、浮点格式固定。
- 失败即回归；不得用"允许偶发差异"绕过。

### 9.7 性能与成本门

- 基准：NIGHT DANCER 4 页 / 27 系统 / 102 小节；冷/热/resume 三口径；输出 JSON 存档。
- 初定预算（M1/M3/M4 实测校准）：
  - **CPU 路径（无网络）**：locate ≤ 1.5 s；skeleton ≤ 0.5 s；geometry read ≤ 8 s；冷跑 ≤ 15 s；warm ≤ 1 s；resume ≤ 1.5 s；内存 ≤ 1 GB。
  - **真实 API 路径**：`AI wall ≤ 10 s` 只是待校准目标（旧真实 NIGHT DANCER 约 32.6 s，网络/并发主导）；总墙钟与成本在 M4 用真实账单重定，不并入 CPU 冷跑门。
- 成本：真实 API 路径 ≤ ¥0.0150/8 小节；调用数目标按实测重定（旧版 `max_measures_per_call=1` 导致 76 次，与旧 spec ≤24 冲突——见 §12 Q-06）。
- 性能回归：关键路径 +20% 失败（nightly）；PR 只跑 smoke。

### 9.8 CI 矩阵

| Job | 内容 | 频率 |
|---|---|---|
| `pr-windows` | MSVC Debug/Release；`ctest -L "contract\|unit\|integration"`；生成物一致；clang-format/tidy | 每次 PR |
| `pr-linux` | GCC/Clang；ASan/UBSan；同上 | 每次 PR |
| `nightly-corpus` | 语料门 + golden + 确定性 + 性能 | 每晚 |
| `nightly-node` | `npm ci` + alphaTab audit/dump 外部校验 | 每晚 |
| `oracle`（可选） | 旧 Python 差分（pin 环境） | 手动/阶段门 |
| `release` | 打包 exe、sidecar、配置、许可；冒烟 | 发布 |

- PR 目标 <5 min；nightly <60 min；测试标签（`contract/unit/integration/golden/corpus/determinism/perf`）由 CTest 管理。
- 覆盖率：先记录基线，core（contracts/music verify/assemble/gp5）目标 ≥80%，不搞全仓数字游戏。

### 9.9 每个阶段的 Definition of Done

1. 代码 + 单测/契约测试；2. 生成物/文档同步；3. golden 更新（如有偏离）；4. 性能/内存实测；
5. 事件/错误路径测试；6. 代码审查通过（分层/常量/无死代码）；7. 里程碑门通过。

---

## 10. 迁移路线

> 工期为 1–2 名熟悉 C++/OpenCV 的工程师估算，含测试与文档，不含语料恢复等待；每个里程碑以门禁通过为准，不以日历为准。

### M0a · 内部基座（1–2 周，可独立关门）

**交付**：仓库骨架/CMake/vcpkg；`foundation`/`contracts` 初版；IR/事件 schema；`catalogs` + codegen；旧 Python oracle 导出脚本；CI 骨架；`known-deviations.md` 模板；**迁移 archive 已有真图资产**（`tests/fixtures/staff/` 138 文件、gallery 5 页、`corpus/class5-hanabi` 4 帧）与 `out/analysis/structural-scoring` 中 `baseline-*.json`/`gt-hanabi*.json`（人工审核后冻结 sha）。

**门禁 G0a**：`ctest -L contract` 绿；IR golden 反序列化/序列化稳定；事件目录一致；生成物可重现；**已有 fixture 的 manifest/sha 校验通过**。

### M0b · 外部语料补齐（依赖用户/旧机，可与 M0a 并行）

**交付**：class-3 四曲图片（NIGHT DANCER / 老人与海 / Клетка / 六兆年）、六兆年 truth；`corpus/manifest.json` 四件套完整；缺项清单与来源记录。

**门禁 G0b**：四曲 manifest 校验通过；缺项**显式失败**（不是 skip）；G0b 未完成不阻塞 M0a，但阻塞 M1 的四曲差分门与 M3 的语料门。

### M1 · 视觉定位垂直切片（2–3 周）

**交付**：imaging + layout + crop plan；`aiaomr run --until locate` 输出 `pageset.json`/`printed-chain.json`；差分报告。

**门禁 G1**：class-3 四曲（及 fixture）系统/小节计数精确；坐标容差内；16 artifact 稳定视图 sha 或容差等价；R-04/R-08/R-10 回归；干净页 no-op。

### M2 · 符号证据与 TAB 机器读（2–3 周）

**交付**：staff/tab 检测器；骨架 CV；TAB 字形 kNN；`--until skeleton` 证据 JSON；无 AI 调用。

**门禁 G2**：符号计数/位置与旧版 golden 对比；TAB 字形分类（LOO）与机器读"弦+品全对"两个门分开；5/6 弦修复测试；性能预算；class-5 normalize 只对冻结样本。

### M3 · 离线端到端（2–3 周）

**交付**：music 语义/verify/finalize/assemble；GP5 sidecar；stub 回放；`--until audit` 离线跑通 NIGHT DANCER。

**门禁 G3**：IR 语义等价；`roundtrip OK`；alphaTab audit 0/0；事件流合法；resume/--force/取消；A1–A5/A7–A9 实现（A6/A10–A12 明确状态）。

### M4 · AI 真实路径（2–3 周）

**交付**：providers + ai/measure/decide；真实 DeepSeek 调用；cost ledger；route/correction；read 可疑复核；class-3 四曲真实跑（或回放+抽样）。

**门禁 G4**：成本 ≤ 预算；失败也入账；resume 不重复付费；AI 失败默认回落；correction 不变量拒绝路径覆盖；事件 `route.*/reread.*` 完整。

### M5 · class-5 与硬化（2–3 周）

**交付**：class-5 normalize 接线；结构记录/可选的评分（消融后）；native GP5 writer（或明确延后）；性能优化；跨平台构建。

**门禁 G5**：花火页 1 门；4 帧实验口径；SWM/雨爱只作开发集；双跑确定；性能/内存达标；已知偏离清单完整。

### M6 · 发布（1–2 周）

**交付**：Windows 安装包/单 exe；sidecar；配置/许可；用户文档；回滚方案。

**门禁 G6**：干净机器冒烟；无 Python 运行时 core 可用；`aiaomr-eval` 语料门；版本号/变更记录。

### 关键顺序理由

- 先做 M0a/M0b 语料/契约，因为差分与 golden 是所有后续工作的判据；语料缺图是当前最大阻塞，但 M0a 不被它卡死。
- M1/M2 先视觉、不接 AI，才能把 OpenCV/浮点/坐标问题暴露在便宜阶段。
- M3 用回放做离线端到端，避免网络成本掩盖结构问题。
- M4 才接真实 AI；成本/缓存/失败语义此时才有真实数据。
- class-5 放 M5，避免其 OOD 问题拖累 class-3 主线。

---

## 11. 工程与依赖

### 11.1 工具链与构建

| 项 | 决定 | 说明 |
|---|---|---|
| 标准 | **C++20** | `std::jthread`/`std::span`/`std::variant`；`std::expected` 用本地 `Result<T>` 替代（避免 C++23 工具链要求） |
| 构建 | CMake ≥3.25 + Ninja | Presets：`dev`（Debug+ASan）、`release`、`ci` |
| 包管理 | vcpkg manifest，固定 baseline | 依赖锁定、可复现；替代 pip/venv |
| 编译器 | Windows MSVC 19.3x 为主；clang-cl 兼容；Linux GCC 12+/Clang 15+ | CI 矩阵覆盖 |
| 格式化/静态检查 | clang-format、clang-tidy | 规则进 `.clang-tidy`；CI 检查 |
| 生成 | Python 3.10+ + codegen（仅构建期，非运行时） | `tools/gen_contracts.py`；生成物入 build 目录 |

### 11.2 依赖表

| 依赖 | 用途 | 许可 | 备注 |
|---|---|---|---|
| OpenCV（锁精确版本；旧版测试环境为 opencv-python 5.0.0.93，C++ 侧按 vcpkg 可用版本 4.x/5.x + 差分验证） | 图像处理、NCC、形态学、连通域 | Apache-2.0 | 锁 vcpkg baseline；`setNumThreads(1)`；跨大版本必须做像素/检测差分 |
| libspng | PNG 快速解码 | BSD-2 | 主 PNG 路径 |
| libjpeg-turbo | JPEG 解码 | BSD-3 | 主 JPEG 路径 |
| libcurl | HTTP | MIT | 只 `providers` 链接 |
| nlohmann/json | JSON | MIT | 序列化/解析 |
| toml++ | TOML 配置 | MIT | 配置/参数目录 |
| Catch2 v3 | 测试 | BSL-1.0 | CTest 集成 |
| fmt | 格式化/日志 | MIT | 可选 spdlog；先 fmt + 自建 logger |
| （可选）Google Benchmark | 性能 | Apache-2.0 | nightly |
| （可选）RapidCheck | 属性测试 | MIT | 模糊/属性 |
| （外部）Node + alphaTab | GP5 审计/truth 导出 | **MPL-2.0** | 独立校验器；随分发附 MPL 文本与源码获取方式；仅解析/审计不渲染（未来渲染不得移除其署名） |
| （外部）Python + PyGuitarPro | GP5 sidecar | **LGPL-3.0-only** | 进程隔离 sidecar；随分发附 LGPL 文本与源码获取方式；修改其源码需公开改动 |

禁止：GPU、AGPL、`homr`/`oemer`/`Audiveris`、litellm 式假统一层。

### 11.3 代码规范与质量门

- 命名：类型 PascalCase；函数/变量 snake_case；成员 `_` 后缀；常量 `kPascalCase`；命名英文，注释/文档中文。
- 文件：>500 行或函数 >80 行触发 review 讨论（**软预算**，不 CI 失败）；**单 target 单文件硬上限 1,000 行**（header/实现分开计，生成文件排除），超过必须拆分；拆分判据是职责/依赖，不是行数。
- 注释：公开 API 必须有 doc comment；"为什么"进代码，"是什么/怎么用"进 `doc/`；不强制百分比。
- 分层：CMake target 依赖 + `tools/checks/layers.py` 扫 `#include "aiaomr/<target>/` 双保险；禁止 `detail` 跨 target。
- 常量：`catalogs/params.toml` 唯一来源；clang-tidy 自定义检查未登记数字；px 必须写理由。
- 事件/错误/配置：生成代码；CI 校验生成物与源一致。
- 死代码：CI 用 clang `-Wunused` + 代码审查；不保留"文档锚点"式死常量。
- 测试：删除测试必须回答"删了谁还覆盖这个失败模式"；golden/契约/错误码/幂等/分层守卫不可删。

### 11.4 打包与运行

- Windows：单 `aiaomr.exe` + `share/aiaomr/{config,catalogs,prompts}` + 可选 sidecar；静态链接 vcpkg 依赖（或 DLL 同目录）。
- Linux/macOS：同布局；`aiaomr-eval`、`aiaomr-bench` 独立可执行。
- 运行时无 Python（sidecar 除外）；无网络即可跑回放/评测。
- 版本：语义化版本；`--version` 输出 commit/依赖版本；`run.started` 带版本。

---

## 12. 风险与开放问题

### 12.1 风险

| ID | 风险 | 影响 | 缓解 |
|---|---|---|---|
| R-01 | class-3 四曲图片/六兆年 truth 缺失 | 差分/语料门无法执行 | M0b 从旧机/用户恢复；先冻结已有 fixture；缺项显式失败 |
| R-02 | 行为等价难（OpenCV/浮点/舍入/排序） | 差分大面积红 | 容差分层、锁版本、整数 tick、稳定排序、golden 重冻 |
| R-03 | 迁移范围大（2.6 万行） | 工期/质量风险 | 垂直切片、里程碑门、先视觉后 AI、不追求一次等价 |
| R-04 | GP5 字节兼容（PyGuitarPro/native） | 交付失败/审计失败 | sidecar 先行；字节 golden；audit 外部校验；原生 writer 延后 |
| R-05 | AI provider 变更/限流/价格 | 成本/可用性 | provider 接口隔离；回放；预算；失败默认 |
| R-06 | class-5 OOD 质量差 | 承诺落空 | v1 只承诺冻结样本；SWM/雨爱标开发集；不阻塞 class-3 |
| R-07 | 语料版权/隐私 | 无法公开仓库 | manifest 许可字段；不公开分发商业曲谱；内部使用 |
| R-08 | 团队 C++/OpenCV 经验 | 开发速度/缺陷 | 先 M0a/M1 建立范式；code review；小步提交 |
| R-09 | 测试 golden 维护成本 | 回归噪声 | 稳定视图 + 容差 + 生成器；golden 更新流程化 |
| R-10 | 范围蔓延（GUI/多格式/多 provider） | 主线延期 | 非目标写死；新需求进 backlog，不混入里程碑 |

### 12.2 开放问题（需评审拍板）

| ID | 问题 | 建议默认 | 影响 |
|---|---|---|---|
| Q-01 | 是否保留 IR v3 不变？ | 是；新证据走 judgements/旁路 | 否则 GUI/工具/差分全要改 |
| Q-02 | GP5 v1 用 sidecar 还是直接原生？ | sidecar；M5 评估原生 | 交付时间/许可风险 |
| Q-03 | class-3 四曲图片由谁提供/如何恢复？ | 用户提供或从旧机 `E:\Bass Guitar\AIAOMR` 恢复 | M0b 阻塞项 |
| Q-04 | 差分是"bug-for-bug"还是"先修再迁"？ | 先修 P0 缺陷（§8.2），其余 bug-for-bug；偏离记录 | golden/工期 |
| Q-05 | 性能目标是否按 §9.7 初值？ | 先按初值，M3 实测校准 | 验收口径 |
| Q-06 | 调用数目标：旧 spec ≤24 与 `max_measures_per_call=1`（实测 76 次读小节；含骨架/结构共 82）冲突，取哪个？ | 以准确率优先，重定调用数预算（如 ≤4×ceil(measures/4)），并更新 spec | 成本/准确率 |
| Q-07 | class-5 是否进 v1 验收？ | 只进"实验能力"；v1 门只认花火页 1 + 4 帧实验 | 范围 |
| Q-08 | 结构打分是否保留裁决权？ | **图/关系/证据图默认仪器；结构分保留当前 class-5 行为（feature flag）**；补"仅硬约束+锚定 vs 再加结构分"消融后再定默认 | 复杂度/质量 |
| Q-09 | 是否接受 Python sidecar 作为可选运行时依赖？ | 接受（仅 GP5）；core 无 Python | 部署 |
| Q-10 | 语料是否随仓库分发？ | 内部仓库可；公开前重审许可 | 合规 |
| Q-11 | 是否支持 5/6 弦 TAB 为 v1 门？ | 代码先修，语料有样本后再承诺 | 质量 |
| Q-12 | 是否保留 `progress` 事件？ | 实现简单节流或标 reserved；禁止半实现 | GUI 契约 |

---

## 13. 附录

### A. 术语表

| 术语 | 含义 |
|---|---|
| IR | 中间表示（`ir.json`，v3），L3→L4 唯一交付契约 |
| class-3 / class-5 | 输入档：干净导出图 / 滚动视频截图 |
| system / measure | 系统（五线谱带 + TAB 带）/ 小节 |
| deg | 谱线间距单位；页面 `(bottom-top)/4`，裁片内实测 |
| TAB 机器读 | 用 SVG 字形模板 + 几何弦号直接出 `(弦, 品)`，零模型调用 |
| 弃权（abstain） | 判不准，记录原因，不猜 |
| 四道闸 | 请求约束/JSON 解析/结构校验/业务不变量 |
| route / correction | AI 仅允许的两类输出：闭集路由 / 受限字段纠错 |
| oracle | 旧 Python 实现，仅用于一次性差分 |
| golden | 冻结的稳定视图/字节 sha，用于回归 |

### B. 审计证据索引

| 报告 | 覆盖 | 关键编号 |
|---|---|---|
| [01 运行时底座](survey/01-runtime-core-cli.md) | kernel/events/cli/eval、缓存、成本、事件 | C-01…C-14；D-01…D-14 |
| [02 视觉层](survey/02-locate-cv.md) | locate/symbols/class5、坐标、OpenCV | L-01…L-20 |
| [03 语义层](survey/03-music-structure.md) | notation/rhythm/structure/verify/assemble | M-01…M-16 |
| [04 AI 与输出](survey/04-ai-measure-write.md) | providers/measure/writers、GP5 | A-01…A-16；D-01…D-14 |
| [05 验证资产](survey/05-quality-corpus.md) | tests/corpus/tools/CI/文档 | Q-01…Q-14 |

### C. 可复算 / 不可复算数字

| 数字 | 状态 | 用途 |
|---|---|---|
| 176 文件 / 29,940 物理行 / 25,934 非空行 | 实测（审计） | 体量引用 |
| 876 收集用例 / 796 非 slow / 80 slow / 588 函数 / 120 文件 | 实测（审计） | 测试基线 |
| 845 passed / 31 skipped | 文档口径（与 876 自洽） | 旧版末次门禁，仅参考 |
| 51/51、88/88、107/107、303/303、audit 0/0、beatLevel 106/107 | 文档口径（依赖未入库 `out/`） | 旧能力证据，不作新门 |
| 28/28/0、coverage 0.8434、SWM 54/120 | 文档口径 | class-5/结构实验证据 |
| locate 2.19 s / cold 27.5 s / warm 1.5 s / resume 1.49 s | 文档口径（机器有负载） | 性能基线参考 |
| ¥0.0150/8 小节；P0 ¥0.0324；P1 ¥0.4240 | 文档口径 | 成本预算依据 |

> 新仓库的验收数字必须来自 §9 的门禁，并写入 `corpus/<song>/golden/`；不得直接引用上表作为通过证据。

### D. 决策记录（ADR）模板

```markdown
## ADR-000X：<决策标题>
- 状态：提议 / 接受 / 废弃
- 日期：YYYY-MM-DD
- 背景：<问题与证据（审计编号/file:line）>
- 决策：<一句话>
- 备选：<放弃的方案与原因>
- 影响：<接口/数据/兼容性/测试/工期>
- 验证：<如何证明决策有效>
```

---

## 14. 下一步（提交评审时请确认）

1. §3.2 的 16 条决策是否认可，尤其 D-02（领域分层）、D-05（单 store/账本）、D-10（GP5 sidecar）。
2. §8.2 的"先修再迁"清单是否同意；哪些旧行为必须 bug-for-bug。
3. §10 的里程碑顺序与 §9.7 的性能预算是否可接受。
4. §12.2 的 Q-01…Q-12 请拍板，尤其 Q-03（语料恢复）与 Q-06（调用数目标冲突）。
5. 评审通过后，下一份文档是 `doc/architecture/spec-v4.md`（契约/规则的规范化）与 M0a/M0b 任务分解，不在本文展开。
