# AGENTS.md

给在本仓库工作的 AI agent（以及人类协作者）的操作手册。本文件保持约 10 KB；细节放 `docs/`，不要往这里堆。

## 0. 简介

AIAOMR 把贝斯谱图片识别成 Guitar Pro 5 文件（`.gp5`）。旧 Python v0 已整体归档，根目录开始 **C++ 重写**；
当前只有文档，**尚无 CMake 工程和源码**。

必读顺序：

1. `docs/architecture/outline.md` —— **当前架构的唯一权威**（五层流水线、API、CLI、技术栈、里程碑）。
2. `docs/architecture/survey/README.md` —— 旧版五份子系统审计的索引。
3. `docs/architecture/survey/survey.md` —— 详细审计与方案对比；与 outline 冲突时以 outline 为准。
4. `archive/aiaomr-python-v0/AGENTS.md` —— 旧版协作规则（只作历史参考，不再是本仓库规则）。

一句话架构：

```
recognition → purify → skeleton → measure → writers
```

五层单向依赖；每层一个目录、只暴露 public API；`cli/` 只编排。本期只做 TAB，简谱暂不做；
机械读谱为主，AI 审核流程保留但默认关闭；GP5 由 Python + PyGuitarPro sidecar 写出。

## 1. 现状

### 1.1 仓库里有什么

| 路径 | 状态 |
|---|---|
| `README.md` | 项目入口：当前状态、必读文档、下一步 |
| `docs/architecture/outline.md` | 现行架构纲要（v0.2） |
| `docs/architecture/survey/survey.md`、`survey/` | 旧版审计与调研（事实参考，不是规范） |
| `archive/aiaomr-python-v0/` | 旧 Python v0 全量归档：src/tests/tools/docs/corpus |
| `.venv/` | 旧版 Python 3.10 环境，仅用于跑旧测试/对照，不是新项目运行时 |
| `archive/out/` | 旧版运行产物（已归档）；不要当新项目输入 |
| `assessment/` | 已迁移 6 个单元（4 ready / 2 dev-only）；见 `assessment/README.md` |
| `src/`、`include/`、`tests/` | 目录骨架已建；CMakeLists 与源码文件属于 M0a |

### 1.2 旧版能做什么（文档口径，未在新仓库复现）

- class-3 干净图（五线谱 + 4 弦 TAB）：NIGHT DANCER 全曲可写出 `.gp5`；TAB 机器读在语料上 0 模型调用。
- class-5 视频截图：打上花火 4 帧拼页实验覆盖整曲 107 小节，truth 完整；其它 class-5 页面不承诺。
- 旧版约 176 个 `.py`、29,940 物理行；测试 120 文件 / 588 函数 / **876 收集用例**（845 passed / 31 skipped 为末次记录）。
- 旧版存在的结构问题：分层名义化、`hints` 隐式契约、三套缓存、阈值散落、prompt/schema 双源、
  不变量 A6/A10–A12 缺失、多重音符真相、语料门不可执行。详见 `survey/`。

### 1.3 语料现状

- 已迁移到 `assessment/`：P 类 `night_dancer`（4 页）、`old_man_and_sea`（1 页）、`kletka`（3 页）
  从 `archive/out/p1/*/input/` 恢复；`hanabi`（4 帧，truth 107 小节）有完整 truth。
- `yuai`、`stay_with_me` 有图无 truth，只作 dev smoke；`rokunen` 有 `truth.json` 但图片缺失，暂不建单元。
- 新 `assessment/` 结构见 `assessment/README.md`；**目录名只用 ASCII**，显示名/原名放 `manifest.json`。
- 缺图/缺 truth 的项显式标 `incomplete`，不假装通过。

### 1.4 当前阶段

当前处于 M0a：目录骨架已建，尚无 CMakeLists、源码、API 头与 CLI。下一步按 outline §5：
M0 目录/API 骨架 → M1 recognition+purify(P) → M2 skeleton(P) → M3 measure(TAB) → M4 writers 端到端 → M5 V/S。

不要把旧版数字当新仓库验收：旧精度/耗时依赖已归档的 `archive/out/`，新基线必须自己重冻（outline §1.1、§5）。

## 2. 提示

### 2.1 开工前

- 先读 outline 的相关章节；不要凭记忆写 API 或目录。
- 确认当前任务属于哪一层、写作用域是什么；跨层改动先说明。
- 如果任务与 outline 冲突，停下报告，不要自行改架构。
- 不确定的字段、类型、错误码：查 outline；outline 没写就 **问 Lead/用户**，不要发明。

### 2.2 工作方式

- 小步：一次只做一件可验证的事；先最小闭环，再补边角。
- 不写时间估计：AI 对工期的估计通常快约 50 倍；计划只写任务、依赖、验收、风险，不写“X 天/人日”。
- 测试先行：先写失败测试/验收用例，再实现；没有测试的层不算完成。
- 每层都要能 `--dump` 中间图/JSON；测试和人工审核共用同一导出。
- 改完报告：改了哪些文件、跑了什么命令、真实输出、未完成/风险。**没跑过的不要说跑过**。
- 不顺手修无关 bug、不批量格式化、不跨作用域重构；发现新问题记到 backlog。

### 2.3 边界与红线

- **不修改 `archive/`**：旧代码只作参照/oracle；发现旧 bug 记录到 `survey/` 或 issue，不直接改。
- **不把原始高分辨率整页发给 AI**：recognition 只发降采样缩略图（默认长边 ≤1600、≤1.2 MP）；
  其它层不送图；AI 不生成 IR、不写文件。
- **不猜**：判不准返回 `Abstain{reason}`；程序不补音符、不补休止、不猜时值。
- 不用 GPU；不引入 AGPL 依赖、`homr`/`oemer`/`Audiveris`；新依赖必须先征得同意并写进 outline §4。
- 测试默认离线：AI 用 `--provider stub` 回放；测试不得发真实网络请求。
- 不提交 `out/`、`.venv/`、模型响应/密钥、二进制产物；不把 key 写进配置/日志/fixture。
- 层间只通过 API：禁止 include 其它层的内部头；`cli/` 不放业务逻辑。
- 不静默失败：所有错误返回 `Result<T>`；日志走 stderr，stdout 只放结果/事件流。

### 2.4 多 agent 并行

- 同一文件同一时间只允许一个 agent 写；写作用域由 Lead 在任务板下发。
- 开工先 `team_task_get`，用当前 revision `claim`；只改写作用域内文件，完成 `complete` 并报告。
- 并行阶段**不要** `git add/commit`；由 Lead 统一提交。
- 不跑全量端到端/真实 API；不写 tracked fixture；不擅自改 outline/survey。
- 报告格式：文件、命令、真实输出、未验证项；跨作用域冲突列给 Lead。

### 2.5 何时停手

- 架构/接口冲突、语料缺失导致无法验收、需要真实 API key、需要改 outline/survey：
  停下来报告，不要“先写着再说”。

## 3. 代码规范

### 3.1 目录与分层

- 目标目录见 outline §1.1；每层一个 CMake target，依赖方向固定：
  `recognition → purify → skeleton → measure → writers`，`cli` 只依赖五层 public API。
- 每层一个 public 头（`include/aiaomr/<layer>/api.hpp`）；内部头放 `src/<layer>/`，不跨层暴露。
- `common/` 只放值类型、`Result<T>`、`Error`、`Image`、`Rect`、JSON 工具；不放业务逻辑。
- 新增层/子模块先改 outline，再写代码；不要在实现里偷偷加“小层”。

### 3.2 C++ 风格

- C++20；4 空格缩进；行宽 100；`snake_case` 函数/变量，`PascalCase` 类型，成员 `_` 后缀，常量 `kPascalCase`。
- 头文件用 `#pragma once`；include 顺序：本层 public → 其它层 public → 标准库 → 三方库。
- 优先值语义/`const`/RAII；不裸 `new/delete`；不全局可变状态；不隐式所有权。
- 所有跨层 API 返回 `Result<T>`，不抛异常；内部可使用异常但必须在边界转成 `Error`。
- `enum class`；不用魔法数字，参数进 `configs/` 或注册表；单位写进类型/注释（px、deg、tick）。
- 注释写“为什么”，不写“是什么”；禁止在注释内使用markdown语法或保留过多历史记录；公开 API 必须有简短 doc comment；代码标识符英文，文档/注释中文。

### 3.3 API 与数据

- API 只收/返回值类型；不传指针句柄、不暴露内部容器布局；输入由调用方持有，层内不保存引用。
- 结果必须可序列化：中间 JSON 带 `schema_version`；字段稳定、可排序、可 diff。
- 失败/弃权分开：`Error` 表示失败，`Abstain{reason}` 表示判不准；不得用空值混淆。
- 缓存键 = 输入 sha256 + 层版本 + 参数版本；损坏当 miss；不缓存失败。
- 确定性：同一输入重复运行，稳定字段（除时间/耗时/路径）必须一致。
- 容器默认 `std::vector`；固定长度用 `std::array`；需要有序用 `std::map`；只有纯查找用 `std::unordered_map/set`。
- 输出/缓存/golden 不得依赖 `unordered_*` 的迭代序；需要时排序成 `vector`。
- 禁用/慎用：`std::vector<bool>`（用 `vector<uint8_t>`）、`std::valarray`、`std::list/forward_list`（除非 splice/稳定引用）、需要更新键的 `priority_queue`；`std::map` 不用浮点键。
- 固定大小位集合可用 `std::bitset<N>`；动态/图像掩码用 `vector<uint8_t>` 或自定义 `BitMatrix`，不要把 bitset 当容器/序列化格式。
- 容器预分配 `reserve`；`string_view`/`span` 不跨调用保存；不用指针/对象身份当键。

### 3.4 测试

- 目录：每层旁边 `src/<layer>/tests/{unit,api,fixtures}`；跨层 `tests/{integration,golden,assessment}`；
  共享 fixture 放 `tests/fixtures`。
- C++ 用 Catch2；Python 侧用 pytest；测试默认离线。
- 每层至少：一个 API 契约测试、一个错误/弃权测试、一个中间导出测试。
- 图像/JSON 对比用 golden；更新 golden 必须说明原因并保留旧样本。
- 测试必须能抓住真实失败模式：不测实现细节、不写恒真断言；删除测试要回答“谁还覆盖这个失败模式”。
- assessment 的每首曲子一个目录；路径 ASCII；有 truth 的才进准确率门。

### 3.5 Python 规范

- Python 3.10+；只用于 `python/aiaomr_writer/`（PyGuitarPro sidecar）、assessment/测试工具。
- 风格：ruff + black 默认；类型注解；不 import 业务层；sidecar 只读 JSON、只写 `.gp5`/结果 JSON。
- 协议：stdin 一行 JSON 请求、stdout 一行 JSON 响应、stderr 日志；超时/错误码显式；原子写。
- 依赖放 `requirements.txt`；不把 PyGuitarPro 逻辑扩散到 C++ 核心。

### 3.6 配置、日志、提交

- 配置用 TOML：`configs/default.toml`；未知键报错；路径/密钥不写死。
- 日志：stderr，结构化字段；不打印完整 prompt/响应/密钥；stdout 只放结果/事件。
- 提交：Conventional Commits（`feat/fix/test/docs/refactor/chore`），一次一件事；提交前跑本层测试。
- 不提交生成物、`.venv/`、`out/`、大图/模型文件；新增文件先确认 .gitignore。
- 文档：架构变更先改 outline；本文件保持约 10 KB，细节写进 `docs/` 或代码注释。

### 3.7 完成标准

1. 任务描述与验收项全部完成；相关测试从红变绿。
2. 没有越出写作用域；没有改 archive/survey/outline（除非任务明确要求）。
3. 中间产物可 `--dump`；错误/弃权路径有测试。
4. 报告里给出真实命令与输出；未验证项明确列出。
5. 代码通过格式/静态检查（clang-format/clang-tidy 或 ruff），无死代码/魔法数字。
