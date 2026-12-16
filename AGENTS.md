# AGENTS.md

给在本仓库工作的 AI agent（以及人类协作者）的操作手册。本文件保持约 10 KB；细节放 `docs/`，不要往这里堆。

## 0. 简介

AIAOMR 把贝斯谱图片识别成 Guitar Pro 5 文件（`.gp5`）。根目录是 **C++ 重写**，当前在 measure 的 staff 子阶段（见 §1.4）。

必读顺序：

1. `docs/architecture/outline.md` —— **当前架构的唯一权威**（五层流水线、API、CLI、技术栈、里程碑）。
2. `docs/architecture/survey/survey.md` —— 详细审计与方案对比；与 outline 冲突时以 outline 为准。

一句话架构：

```
recognition → purify → skeleton → measure → writers
```

五层单向依赖；每层一个目录、只暴露 public API；`cli/` 只编排。本期以 TAB 读谱为主（staff 子阶段读五线谱符号），简谱暂不做；
机械读谱为主，AI 审核流程保留但默认关闭；GP5 由 **native C++ 子集编码器**写出，
PyGuitarPro 只作 dev 测试 oracle（不进运行链）。

## 1. 现状

### 1.1 仓库入口

代码/文档/语料/评估入口见 `README.md` 与 `docs/architecture/outline.md`；`build/`、`third_party/`、`archive/` 不入库
（旧 Python 版 v0 只保留在本地作 oracle）。

### 1.4 当前阶段

当前处于 M3（measure）：TAB 读谱已通过 assessment 硬门；staff 子阶段在读五线谱休止/符头/符干/横梁，
符尾 1–3 钩已接入（gallery S02 20 flags/36 hooks）；休止四/八/十六/三十二分已改由模板产出
（形态学钩族已删除，64 分待做）；小节内临时记号 ♯/♭/♮（真实字形模板匹配）与附点已接入
（docs/plan/20261124accidental_dot_plan.md）；TAB 滑音斜线（`tab_slide_notes` P 硬门）、五线谱
tie/slur 弧（含同系统跨小节拼接补检、谱表下方低音 slur）与 staff 侧滑音斜线已接入
（docs/plan/20261127connection_marks_plan.md）；节奏域待重新设计（writers 已有基础时值/对齐/tie 实现，S6）。writers 装配已改为
“TAB 或 staff 任一侧有证据就写音符”：缺时值按四分音符、缺音高用 staff 谱面音高换算弦/品，兜底逐条标
lossy/warning（docs/spec/gp5_format_notes.md §11）。下一步按 outline §5：
M3 收尾（大文件拆分/config/性能回归）→ M4 writers 端到端 → M5 V/S。

不要把旧版数字当新仓库验收：旧精度/耗时依赖已归档的 `archive/out/`（本地，不入库），新基线必须自己重冻（outline §1.1、§5）。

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
- 构建/测试操作规范见 [docs/build.md](docs/build.md)：日常用 Ninja preset、只构建目标，不要默认全量。
- 改完报告：改了哪些文件、跑了什么命令、真实输出、未完成/风险。**没跑过的不要说跑过**。
- 不顺手修无关 bug、不批量格式化、不跨作用域重构；发现新问题记到 backlog。

**视觉动态调试**：unit test/日志定位不到、或问题涉及图像布局/几何（裁片、谱线、符头、符干、
横梁、像素剖面）时，除常规 debug 外可直接看 assessment 派生裁片做动态调试——用 `read_image`
本地看图、取行/列像素剖面、量坐标与厚度；不需要浏览器。

- 图像样本只能来自 `assessment/` 原图或 CLI 已产出的裁片/图；**禁止合成页、代码生成图或改画样本**。
- 调试产物只写 `build/tmp/` 或 `assessment/review/`，不复制回仓库其它目录。
- 记录证据：看了哪张图（路径+裁剪框）、像素/坐标测量值、结论与否定的依据；不要只写“看起来对”。
- 视觉调试只做辅助定位；最终仍以单元测试/dump（如 `staff.json`）回归为准。

### 2.3 边界与红线

- **不修改本地 `archive/`（不入库）**：旧代码只作参照/oracle；发现旧 bug 记录到 `survey/` 或 issue，不直接改。
- **V 类语料不入库**：`assessment/V/`（视频截图）可能涉及著作权，已被 `.gitignore` 排除；只在本地评估，不 `git add`。
- **不把原始高分辨率整页发给 AI**：recognition 只发降采样缩略图（默认长边 ≤1600、≤1.2 MP）；
  其它层不送图；AI 不生成 IR、不写文件。
- **不猜**：识别/measure 层判不准返回 `Abstain{reason}`，不补音符、不补休止、不猜时值；
  writers 装配层只有一侧证据（TAB 或 staff）时允许按默认时值/谱面音高兜底写出，但必须逐条标
  lossy/warning（不静默，见 docs/architecture/outline.md §1.6）。
- 不用 GPU；不引入 AGPL 依赖、`homr`/`oemer`/`Audiveris`；新依赖必须先征得同意并写进 outline §4。
- 测试默认离线：AI 用 `--provider stub --stub-path <file|dir>`（或 config `[recognition] stub_path`）回放；测试不得发真实网络请求。
- 不使用/不提交 `out/`、`.venv/`、模型响应/密钥、二进制产物；不把 key 写进配置/日志/fixture。
- **生成物只写 `assessment/review/` 或系统临时目录**；不创建 `out/`，不把临时诊断图复制回仓库其它目录。
- **人工审核展示**：只附 CLI/assessment 实际生成的图片链接（overlay/contact 原图）；不额外拼图、加框、裁切、做 contact sheet 或复制到新目录。需要看某页时，直接给对应生成文件的路径。
- **审核图只输出 `--until` 最后一个环节**：每页一张 `page_XXX.<stage>.review.png`（后阶段叠加前阶段内容，不写中间环节图）；staff 阶段画符头（品红 70% 椭圆填充）、符干（品红 1px）、横梁（亮紫 `#C77DFF` 70% 填充 + 1px）、符尾（亮粉 `#F48FB1` 70% 粗带）、临时记号 ♯/♭/♮ 与附点/休止附点（墨迹 100% 染绿，不画框/标签）；`--measure-index N` 额外输出单小节图。
- 层间只通过 API：禁止 include 其它层的内部头；`cli/` 不放业务逻辑。
- 不静默失败：所有错误返回 `Result<T>`；日志走 stderr，stdout 只放结果/事件流。

### 2.4 多 agent 并行

同一文件同一时间只允许一个 agent 写；开工用 `team_task_get` 取当前 revision 并 `claim`，只改写作用域内文件，完成 `complete`。
并行阶段不 `git add/commit`；不跑全量端到端/真实 API；报告文件、命令、真实输出、未验证项。

### 2.5 何时停手

架构/接口冲突、语料缺失、需真实 key 或改 outline/survey 时停下报告。

### 2.6 阈值/px/救援/校准纪律（强制）

详见 [docs/architecture/threshold_policy.md](docs/architecture/threshold_policy.md)。摘要：

- **决策阈值禁用绝对 px / luma / chroma**：用 `deg`、页宽高比例、线距/系统高度、模板尺度、噪声底或相对对比度；`px` 只限坐标/索引/连通性/插值/抗锯齿等机械量，命名 `*Px` 并注释“为什么不参与判定”。存量 px 阈值只减不增。
- 禁止从当前失败样本取中值/常数（如 `250px`）；新阈值必须有尺度无关推导或 C4 `measured` 分布；C3 只作回归，C1 holdout 独立；补 scale/DPI/noise/contrast/rotate 网格，不得只验失败条件。
- 不新增散落 rescue/override：进单一 decision table，带 `rule_id`/独立证据/预算/命中；零贡献合并删除；删有命中规则前先 disable-all 消融 + 替代 + holdout 证据；不得为净删降低准确率。
- 任务描述和报告必须列：每个新增/修改阈值的 rule_id、值、单位、推导/分布、C4 状态、px 例外、验证覆盖与未验证项、生产净行数；C4 `--strict-evidence` 作为证据准入，inventory 不得冒充 calibration。

## 3. 代码规范

### 3.1 目录与分层

- 目标目录见 outline §1.1；每层一个 CMake target，依赖方向固定：
  `recognition → purify → skeleton → measure → writers`，`cli` 只依赖五层 public API。
- 每层一个 public 头（`include/aiaomr/<layer>/api.hpp`）；内部头放 `src/<layer>/`，不跨层暴露。
- `common/` 只放值类型、`Result<T>`、`Error`、`Image`、`Rect`、JSON 工具；不放业务逻辑。
- 子目录 = 子域：同族 ≥3 个文件且需要独立内部头/测试缝才建目录；≤2 个并回父目录；
  父目录直接平铺的源文件 ≤15 个。`tools/check_layers.py` 强制平铺数、单文件空壳目录与跨层 include；
  子域内部头仍只在层内使用，不跨层暴露。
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

- 目录：每层旁边 `src/<layer>/tests/{unit,api,fixtures}`（按该层需要；diagnostics 等 opt-in
  用例不进默认 ctest）；跨层测试按需建 `tests/{integration,golden,assessment}`，共享 fixture 放
  `tests/fixtures`，跨层测试头放 `tests/support`（只允许 header-only 工具）。
- C++ 用 Catch2；Python 侧用 pytest；测试默认离线。
- 每层至少：一个 API 契约测试、一个错误/弃权测试、一个中间导出测试。
- 图像/JSON 对比用 golden；更新 golden 必须说明原因并保留旧样本。
- 测试必须能抓住真实失败模式：不测实现细节、不写恒真断言；删除测试要回答“谁还覆盖这个失败模式”。
- assessment 的每首曲子一个目录；路径 ASCII；有 truth 的才进准确率门。

### 3.5 Python 规范

Python 3.10+，只用于 `python/aiaomr_assess/`、assessment/测试工具；ruff+black、类型注解；
PyGuitarPro 只作 dev 测试 oracle，不进产品运行链。评估/基准必须显式用
`.\.venv\Scripts\python.exe`（产品 `aiaomr.exe` 不需要 Python/venv）；用系统 `python` 会因
缺少 `guitarpro` 失败。

### 3.6 配置、日志、提交

- 配置用 TOML：各层 `configs/<layer>.toml`（`recognition/purify/skeleton/measure`）；未知键报错；
  路径/密钥不写死。
- 日志：stderr，结构化字段；不打印完整 prompt/响应/密钥；stdout 只放结果/事件。
- 提交：Conventional Commits（`feat/fix/test/docs/refactor/chore`），一次一件事；提交前跑本层测试。
- 不提交生成物、`.venv/`、`out/`、大图/模型文件；新增文件先确认 .gitignore。
- 文档：架构变更先改 outline；本文件保持约 10 KB，细节写进 `docs/` 或代码注释。

### 3.7 完成标准

1. 任务描述与验收项全部完成；相关测试从红变绿。
2. 没有越出写作用域；没有改 archive/survey/outline（除非任务明确要求）。
3. 中间产物可 `--dump`；错误/弃权路径有测试。
4. 报告里给出真实命令与输出；未验证项明确列出。
5. 代码通过格式/静态检查：`python tools/check_format.py`（只查改动行；存量不批量格式化）、
   `.clang-tidy` 最小集（本机 VS LLVM 自带 clang-tidy，手工可选；未接入自动检查）或 ruff；无死代码/魔法数字。
