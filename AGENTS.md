# AGENTS.md

给在本仓库工作的 AI agent（及人类协作者）的操作手册。约 12 KB；细节放 `docs/`。最近修订：2026-12-17。

## 0. 简介与必读

AIAOMR 把贝斯谱图片识别成 Guitar Pro 5（`.gp5`）。C++ 五层单向流水线：

```
recognition → purify → skeleton → measure → writers
```

每层一个目录、只暴露 public API；`cli/` 只编排；`common/` 只放值类型/基础工具。本期以 TAB 读谱为主，staff 子阶段读五线谱符号；AI 审核默认关闭；GP5 由 native C++ 子集编码器写出，PyGuitarPro 只作 dev oracle。

必读：[outline.md](docs/architecture/outline.md)（架构权威）→ [module_contracts.md](docs/architecture/module_contracts.md)（二级模块/内部契约）→ [threshold_policy.md](docs/architecture/threshold_policy.md)（**阈值/px/例外/校准强制纪律**）→ [历史计划](docs/plan/20261214_architecture_algorithm_plan.md)（只作历史，进度看 [remaining_items](docs/plan/20261217_remaining_items.md)）→ [build.md](docs/build.md)、[coding_style.md](docs/architecture/coding_style.md)、`docs/spec/*_spec.md`。

当前默认：purify `detect_systems` 默认开，skeleton 只消费 purify systems；legacy `find_systems`/`lines` 已删，无 `--no-detect-systems`（回滚 revert `4e56ae9`+`a88d9b8`）。`writers` 用 `write_score`；measure reader 只收 `MeasureInput`；head/rest 走单一 decision table；P/V/S 类画像在 purify，CLI 只传 class hint。不要按旧文档/旧记忆写接口。

## 1. 现状

### 1.1 入口

代码/文档/语料/评估见 `README.md`、outline；`build/`、`third_party/`、`archive/` 不入库（旧 Python v0 仅本地 oracle）。

### 1.2 当前阶段（动态；以 outline/计划/任务板为准）

- 五层已通；M4 writers 装配已接（`write_score`）；M3 measure 硬门通过，重点转向鲁棒性/证据/校准；S 页/未见来源缺真值。
- 已落地：P0；A1–A6、A12；B1 head/rest 决策表；B2/B2b barline 同源；B6-2；A3；C2/C5/C6（见计划附录）。
- C3：109 条件全量扰动；P 旋转 6/6；V `rotate_p2deg` F1 1.0；**V `rotate_m2deg` 已由 raw-deskew-before-clean 修到 F1 .998 / 69 measures / 0 gate fail**（V-M2；剩 1 FN）；staff_gallery 光域、hanabi noise 已修。**C3 只作 dev/回归。**
- C4：444 规则（calibrated 2/comment 22/uncalibrated 420；legacy 61）；`CAL-1` 后 health 已用 `--strict-evidence`。**C1 现口径＝扩充测试集**（增加真实单元/GP5 truth/覆盖；不是 holdout/准入门，**没有事项依赖 C1**）：现有 5 个 GP5 truth 单元（P4/V1），da_shi/stay_with_me/yuai 无完整 truth，S 暂缺；`holdout_audit.py` 只作现有 split 覆盖缺口观测。`PX-1`/`DE-RESCUE`/`CAL-1`/`V-M2`/`GRID-2` 与 TEST-COMPRESS 两轮已完成；measure 的消融开关与旧例外/覆盖式判定命名已移除（剩余判定是主 decision table 的 `check`/`placement`/`template` 规则；历史名称只留在 plan/assessment 历史记录）；**多尺度 core 66 复跑 66/66 exit0、gate 8→6**，残余 6 格：hanabi m2@0.70 rest 2 门、kletka ±2°@0.70 2 格、hanabi noise σ15 3 格；full 156 未跑；测试第二轮去冗余 **−1,287 行**（含 tests/support；C++ 577 cases，pytest 482 passed）；下一步修多尺度残余/full 156，并按需扩充测试集。

### 1.3 文档与工具

- 规范：`docs/architecture/{outline,module_contracts,threshold_policy,assessment}.md`、`docs/spec/*_spec.md`（`manual_review_spec`、`calibration_registry`、`event_schema_spec` 等）。
- 评估：`python/aiaomr_assess/`；`tools/assessment/protocols/`（C3 扰动/LOO/敏感性/消融，**必须显式 stub**）；`tools/calibration_registry.py`、`check_calibration_registry.py`。
- 检查：`tools/check_{layers,format,config_defaults,spec_counts,calibration_registry}.py`；`check_layers --strict-submodules`；C4 `--strict-evidence`。
- 生成物/一次性数据只写 `build/tmp/`；C3/C4 结果 JSON 已单行化，**不要新增巨大 JSON 入库**，摘要/脚本优先。
- 分层参数参考（描述性）：[`purify_parameters.md`](docs/spec/purify_parameters.md)、[`skeleton_parameters.md`](docs/spec/skeleton_parameters.md)、[`measure_parameters.md`](docs/spec/measure_parameters.md)（按功能组分章、逐参数列类型/默认值/单位/配置键/来源/说明）。
- 未完成项（原编号抽取）：[`20261217_remaining_items.md`](docs/plan/20261217_remaining_items.md)（A/B/C/P2/P0 及未编号残余；主计划 `20261214_...` 保留不再维护）。**C1＝扩充测试集，不阻塞任何事项。**
- 归档：`docs/archive/` 只放过期历史资料（旧 plan/旧 review/旧 survey/旧 manual_review 计划/旧 holdout 计划），不作当前指令；当前权威仍是 `docs/architecture/{outline,module_contracts,threshold_policy,assessment}.md`、`docs/spec/*_spec.md`、`docs/build.md`、`README.md`、本文件；`20261214` 主计划与 `20261214_audit_evidence` 保留。

## 2. 工作纪律

### 2.1 开工前

- 先读相关 outline/spec/module_contracts；不凭记忆写 API/目录。
- 确认层与写作用域；跨层先说明；字段/错误码查 outline/spec，没写就问 Lead/用户，不发明。
- 任务描述必须有阈值/证据要求（§2.6）；没有先补。

### 2.2 工作方式

- 小步、一次一件可验证的事；**测试先行**（红→绿）；不写工期估计。
- 改完报告：文件、真实命令/输出、未做/风险、阈值/证据/生产净行数；**没跑过的不要说跑过**。
- 不顺手修无关 bug、不批量格式化、不跨作用域重构；新问题记 backlog。
- 每层可 `--dump`；视觉调试只辅助，最终以测试/dump 回归为准。真实样本来自 `assessment/` 原图或 CLI 裁片，**真实整页禁止合成/改画**（阈值/纯函数单测可用合成小图）；调试产物只写 `build/tmp/` 或 `assessment/review/`，记录图路径/裁剪框/测量证据。

### 2.3 边界与红线

- **不改 `archive/`**（本地 oracle）；**V 语料不入库**（`assessment/V/` 已 gitignore，只本地评估）；旧 bug 记 `survey/`/issue。
- **不把原始高分辨率整页发给 AI**：recognition 只发缩略图（长边 ≤1600、≤1.2 MP）；其它层不送图；AI 不生成 IR、不写文件。
- **不猜**：识别/measure 判不准返回 `Abstain{reason}`，不补音符/休止/时值；writers 单侧证据可兜底但须逐条 lossy/warning（outline §1.6）。不用 GPU；不引入 AGPL、`homr`/`oemer`/`Audiveris`；新依赖先征得同意并写 outline §4。
- 测试/评估默认离线：显式 `--provider stub --stub-path <file|dir>`（或 config `stub_path`）；**不得发真实网络请求，不要误用默认 deepseek**。
- 不提交 `out/`、`.venv/`、模型响应/密钥、大图/大二进制；不把 key 写进配置/日志/fixture。**小 PNG 测试 fixture 例外**：来自 `assessment/` 或 CLI 裁片、说明来源、尽量小；整页/模型/视频不入库。
- 生成物只写 `assessment/review/`、系统临时目录或 `build/tmp/`；不创建 `out/`，不把临时诊断图复制回别处。
- **人工审核**：只附 CLI/assessment 实际生成图；不拼图/加框/裁切/contact sheet/复制目录。`--review` 只输出 `--until` 最后环节，每页 `page_XXX.<stage>.review.png`；颜色/标签/单小节图见 `manual_review_spec.md`。
- 层间只通过 API；禁止 include 其它层内部头；`cli/` 不放业务；不静默失败（`Result<T>`，stderr 日志，stdout 只放结果/事件）。

### 2.4 多 agent 并行

同文件同时只一个 agent 写；开工 `team_task_get`→`claim`，只改写作用域内文件，完成后 `complete`；并行阶段不 `git add/commit`，不跑全量端到端/真实 API；报告含阈值/证据项。

### 2.5 何时停手

架构/接口冲突、语料/truth 缺失、需真实 key、或需改 outline/survey/纪律时，停下报告。

### 2.6 阈值/px/例外/校准纪律（强制）

完整规则见 [threshold_policy.md](docs/architecture/threshold_policy.md)。摘要：

- **决策阈值禁用绝对 px/luma/chroma**：用 `deg`、页宽高比例、线距/系统高度、模板尺度、噪声底、相对对比；`px` 只限坐标/索引/连通性/插值/抗锯齿等机械量，命名 `*Px` 并注释为什么不参与判定；存量只减不增。
- **禁止从当前失败样本取中值/常数**（如 `250px`）；新阈值须有尺度无关推导或可复核的 C4 `measured` 分布；C3/dev 回归通过不能冒充泛化；C1 只是扩充测试集，不设准入门、不被任何事项依赖；按风险补 scale/DPI/noise/contrast/rotate 网格。
- **不新增散落例外检查/覆盖式判定**：进单一 decision table，带 `rule_id`/独立证据/预算/命中；零贡献合并删除；删有命中规则前先 disable-all 消融+替代+足够测试/新单元证据；不为净删降低准确率。
- **C4**：`unit`+`measured`/推导+owner+selection_method；`--strict-evidence` 为准入门；inventory 不得冒充 calibration。
- **任务/报告必须列**：每个新增/修改阈值的 rule_id/值/单位/推导或分布/C4 状态/px 例外；验证覆盖与未验证项；生产净行数（`src+include` 非测试，`git diff --stat`）。

## 3. 代码规范

### 3.1 分层与契约

- 每层一个 CMake target，依赖 `recognition → purify → skeleton → measure → writers`；`cli` 只依赖五层 public API；每层一个 public 头 `include/aiaomr/<layer>/api.hpp`，内部头在 `src/<layer>/`。`common/` 只放值类型/`Result<T>`/`Error`/`Image`/`Rect`/JSON 工具，不放业务。
- 二级模块/依赖见 `module_contracts.md`（measure 目标 `head/rest/beam/marks → symbols → audit → evidence`，`tab → api`；`audit/evidence` 只读 sink）；**measure 生产代码不出现 `MeasureCrop`**，reader/helper 只收 `MeasureInput`/`MeasureNeighbor`，投影只在 `src/measure/api/cells.cpp`。
- 子目录=子域：同族 ≥3 文件且需独立内部头/测试缝才建目录；≤2 并回父目录；父目录平铺源文件 ≤15；`check_layers` 强制。新增层/子模块先改 outline/contracts。
- `writers`：`score_doc`（装配/节奏/校验）与 `gp5`（纯编码）分开，`write_score` 统一入口，`write_gp5` 只编码；`ticks.hpp` 是 tick 单源。`purify`：P/V/S 画像在 `resolve_for_class`；CLI 只传 class/显式 options。

### 3.2 C++ 风格

- C++20；4 空格；行宽 100；`snake_case`/`PascalCase`/`kPascalCase`；`#pragma once`；值语义/const/RAII；跨层返回 `Result<T>`；`enum class`；不用魔法数字，单位写进类型/注释；注释写“为什么”且不过多历史；标识符英文、文档/注释中文。详见 [coding_style.md](docs/architecture/coding_style.md)。

### 3.3 API 与数据

- API 只收/返回值类型、不暴露内部布局/不保存引用；中间 JSON 带 `schema_version`、字段稳定；`Error` 与 `Abstain` 分开；缓存键含输入 sha256+层/参数版本；确定性；容器/迭代序/禁用项详见 [coding_style.md](docs/architecture/coding_style.md)。

### 3.4 测试

- 目录/规范详见 [coding_style.md](docs/architecture/coding_style.md)：每层 `tests/{unit,api,fixtures}`，C++ Catch2 + Python pytest，离线 stub；golden 更新保留旧样本；`purify/report.json` 计时字段比较前归一化；测试抓真实失败模式，不堆大段快照/重复字段；C3 必须显式 stub。

### 3.5 Python 规范

Python 3.10+，仅用于 `python/aiaomr_assess/`、assessment/测试工具；ruff+black、类型注解；PyGuitarPro 只作 dev oracle。评估/基准显式用 `.\.venv\Scripts\python.exe`（产品 `aiaomr.exe` 不需要 Python/venv）；system python 缺 `guitarpro` 会失败。

### 3.6 配置、日志、提交

- 配置 TOML：`configs/{recognition,purify,skeleton,measure}.toml`；未知键报错；路径/密钥不写死；A6 后 `--config` 可重复/深合并，显式键优先于类画像；默认 config 缺失/坏 TOML 为 `E_CONFIG_ERROR`。
- 日志 stderr 结构化；不打印完整 prompt/响应/密钥；stdout 只放结果/事件。
- 提交：Conventional Commits（feat/fix/test/docs/refactor/chore），一次一件事；提交前跑本层测试；C3/C4 大生成物不入库。
- 不提交生成物、`.venv/`、`out/`、大图/模型；新文件先确认 `.gitignore`；小裁片 fixture 按 §2.3 例外。本文件保持约 10–12 KB，细节写 `docs/`/注释。

### 3.7 完成标准

1. 验收项全部完成；测试红→绿；未做/未验证项明确列出；没越出写作用域；未改根目录 `archive/`、`outline.md`（除非任务明确要求；`docs/archive/` 只是过期文档归档）。
2. `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_calibration_registry`（必要时重建）、`git diff --check` 通过；可 `--dump`，错误/弃权路径有测试。
3. 报告含真实命令/输出、新增/修改阈值（§2.6）、C4 状态、px 例外、生产净行数、未做/风险；不留死代码/魔法数字/未标定新阈值；不以同一批 C3 通过宣称泛化。

## 4. 常用门禁（本机；完整见 docs/build.md）

- **构建/测试**：`cmake --preset dev-ninja`；新测试/CMake 改动后 reconfigure（GLOB）；本机 VerifyGlobs 卡住时用 `build/tmp/audit/scripts/{gen_noglob.py,build_p1_parallel.py}`（本地脚本，不入库）；**不要并发构建**。C++ 测试 `build/ninja/src/{common,cli,measure,skeleton,writers,purify,recognition}/*_tests.exe`；真实 fixture 需 `AIAOMR_STAFF_FIXTURE_DIR=build\tmp\staff_fixtures`、`TMP/TEMP=build\tmp\temp`、`PATH` 含 `build/ninja/src/cli`；细节见 `docs/build.md`。
- **门禁**：`ctest --test-dir build/ninja -L health --output-on-failure`（layers/format/config_defaults/spec_counts/units/calibration_registry/px_thresholds 7 项；calibration 已带 `--strict-evidence`，违规必败）；`check_layers [--strict-submodules]`、`check_format`、`check_config_defaults`、`check_spec_counts`、`calibration_registry --build`→`check_calibration_registry.py --strict-evidence`、`check_px_thresholds.py --strict`、`git diff --check`。pytest：`$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests tools\tests tools\assessment\protocols\tests -q`。
- **评估**：C3 protocols 必须 stub，结果写 `build/tmp/c3/...`，摘要/证据在 `docs/review/20261214_audit_evidence/calibration`（JSON 单行）；不为通过调阈值/加门。C4：源码/constexpr/样本注释变化后重建 registry 再检查；registry JSON 是单行生成物，不要手改；`--strict-evidence` 已入 health；证据迁移见 `calibration_evidence.py`/`admission_baseline.md`。多尺度：`tools/assessment/protocols/multiscale_grid.py`（core 66/full 156；V-M2 后 core 已复跑 gate 8→6，摘要 7.4KB；full 未跑）。C1/测试集：`holdout_audit.py` 只作现有 split 覆盖缺口观测（当前 P0/V0/S0，S 暂缺）；C1＝扩充测试集，不阻塞其它事项。
