# AIAOMR v3 简化计划（2026-11-07）：共享几何特征、字形模板化、置信度收敛、spec 瘦身

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use `- [ ]` checkbox syntax.

**Goal:** 在不降识别质量、不新增依赖、不引入逐小节白名单的前提下，把"每个 bug 加 2–4 个常量"的规则层增量改成一次结构性简化：① 抽出共享的笔画/弧形/块几何特征模块，让 rest/dots/flags/beams 用同一套量；② 字形分类试点模板化（先从符尾钩数做起，成功再推广到休止）；③ 把 `status`/`abstain`/`sumMatches`/`suspicious` 五套并行置信度编码收敛成一个质量对象；④ 把 spec §5.2 的 77 行调参表迁到 `docs/detectors.md`，spec 只留接口、不变量与索引。全程用四曲基准 sha 与真图语料门钉住"行为不变"或"只变好"。

**Architecture:** ①③ 都在 `score/locate/staff/*` 与 `score/*` 的检测/组织层，是**行为等价重构**，门是四曲 `rhythm-geometry.json` / `tab-geometry.json` / `judgements.json` / `.gp5` sha 全等；② 是**行为改变**，门是 ND p1 符尾 40/40 + 四曲逐项不回归 + 留出页；④ 只动 `docs/`、spec 与 AGENTS 的登记措辞，不进业务代码。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、pytest（**不新增依赖**；模板化用 numpy 实现，不引 sklearn/torch）。

**Spec:** `docs/spec-v3.md`（唯一权威）；基线判据见 `docs/threshold-audit.md`、`docs/structure-review.md`；上一轮修复见 `docs/current-state.md` 的 2026-11-06 条目。

## 基线（提交 ee726ba，2026-11-07 实测）

四曲基准（`tools/bench_songs.py --out-root out/tmp/bench-round2`，离线 replay；评分时设
`ALPHATAB_PATH=E:\Workspace\AIAOMR\tools\gpverify\node_modules\@coderline\alphatab\dist\alphaTab.core.mjs`）：

| 曲目 | mode | calls | 小节自洽 | 弦+品 | 审计 |
|---|---|---|---|---|---|
| NIGHT DANCER | geometry | 0 | 102/102 | 352/352 | pitch=0 bar=0 |
| Клетка | geometry | 0 | 65/65 | 480/480 | pitch=0 bar=0 |
| 六兆年 | hybrid | 7 | 159/162（98.2%） | 810/816 | pitch=0 bar=3 |
| 老人与海 | hybrid | 3 | 100%（已验 38 节） | 111/111 | pitch=0 bar=0 |

冻结 sha（sha256 前 12 位；T1/T3 的"行为等价"门必须逐项相等）：

| 曲目 | rhythm-geometry | tab-geometry | judgements | .gp5 |
|---|---|---|---|---|
| night-dancer | `D084B86F2A04` | `4FA2D8492462` | `2276472EB9F8` | `0FFEDD0072EF` |
| kletka | `EDA3CEABD017` | `B5EFD93D6172` | `912C961610B1` | `90DCAAEBB31D` |
| rokunen | `E35500A00E48` | `F9111F13D9C1` | `B34B25C42EEA` | `ACA5B9F79FA5` |
| old-man | `5CACEF138616` | `5F19730CF127` | `8BED2351CCA3` | `1764B774F34C` |

工程基线：全量 `pytest -q` = **1027 passed / 4 skipped / 1 xfailed**（209s）；
`tools/code_health.py` = 0 违规；模块级常量 **223** 个、spec §5.2 **77 行**（`rests.py` 27 个、
`digits.py`/`digit_scan.py` 各 17）。墙钟随负载波动，门只卡 sha 与指标，不卡秒数。

## Global Constraints

- 不新增依赖、不碰 GPU、不引入 AGPL；模板化只用 numpy/cv2 现有能力。
- **不按小节打补丁**：禁止逐小节白名单、真值查询、按曲目开关；判据必须是可写成一句话的几何/字形量。
- 行为等价重构（T1/T3）必须过"四曲 sha 全等 + 全量 pytest"；任何一项不等就停手定位，不许"差不多"。
- 行为改变（T2）必须过"真图门不回归 + 四曲逐项不降"；留出样本（未参与调参的页/曲）单独统计。
- 代码预算照旧：文件 ≤400 行、函数 ≤100 行、注释/非空行 ≤25%、禁止跨模块私有名；`code_health` 0 违规。
- 新增阈值常量前先问"能否用已有特征/模板表达"；本计划整体要求 **§5.2 行数不增**（T4 后显著下降）。
- 不跑真实 API；并行阶段不 `git add`/`git commit`，由 Lead 统一提交；临时脚本放 `out/tmp/`。

## Review Focus

- **最容易被"顺手改坏"的是符头集合与节奏读数**：T1 只是搬代码，不许改任何数值；任何浮点/取整差异都会让 nd/六兆年 rhythm sha 漂移，必须逐字节对。
- **模板化不是换黑箱**：T2 必须保留"判不准就 abstain 并给原因"，且模板集的训练/留出切分按**页/曲**分，不许把同一系统的样本同时放进训练和验证。
- **置信度收敛不许丢信息**：`sumReason` 的 7 个取值、`abstain` 的 8 个原因都是对外可追溯证据（judgements/缓存），收敛后要能一一映射回去。
- **spec 瘦身不是删规矩**：接口/不变量/错误码/退出码留在 spec；只是把"像素级调参值"迁到 `docs/detectors.md` 并标来源（推导/标定/测试）。
- **不扩大范围**：本计划不做连音/多声部/X 符头等新识别能力（另立计划），只做结构简化与质量不降。

---

### Task T1：共享几何特征模块（behavior-identical）

**Files:** Create `src/aiaomr/score/locate/staff/shapes.py`（≤250 行）；Modify `rests.py`、`dots.py`（搬代码，不改判据）；`tests/score/locate/staff/test_shapes.py`（新）

- 收拢现在散落的像素形状量（各处各写一遍）：
  - `frame(glyph|mask)` → `x0/y0/width/height/area/fill/aspect`（填充率、长宽比只在 shapes 里算一次）；
  - `principal_axis(xs, ys)` → `(angle_deg, max_residual_px, length_px)`（cv2.fitLine + 垂直距离，等幂）；
  - `is_diagonal_stroke(glyph, deg, angle, max_residual_deg, min_length_deg)`（把 R-19 斜标判据原样搬进来，常数仍在 `rests.py` 里注册并 re-export，避免 spec 引用断）；
  - `has_vertical_stem(glyph, deg, ...)`（把 `rests._has_stem_column` 的算法搬进来，`rests` 保留同名包装）。
- 步骤：① 先写 `test_shapes.py`：对同一批合成/真图 glyph，`frame` 与现有 `_Glyph` 属性一致、`is_diagonal_stroke` 对 m31 斜标（真图 fixture `rokunen_p2_s3_slash_x1000_y1800.png`）与真 16 分休止给出与现实现相同的布尔；② 跑红；③ 搬代码，`rests.py`/`dots.py` 改为调用；④ 全量测试 + 四曲 sha 门。
- 门（硬）：`pytest tests/score/locate/staff -q` 全绿；四曲 `rhythm-geometry`/`tab-geometry`/`judgements`/`.gp5` sha 与基线**逐项相等**；`pytest -q` 全绿；`code_health` 0。
- 验收：`rests.py` 去掉 ≥60 行形状样板、`dots.py` 去掉填充/长宽比重复；两模块行数各降 ≥8%；公开接口与 spec §5.2 引用不变。
- Commit：`refactor(locate): 共享字形几何特征（直线度/填充率/竖直笔画）`

### Task T2：字形分类模板化试点（符尾钩数）

**Files:** Create `src/aiaomr/score/locate/staff/glyph_templates.py`（≤300 行）、`tests/score/locate/staff/test_flag_templates.py`；Modify `flags.py`（钩数分类入口加模板分支，默认走模板、旧规则留作 fallback 且可开关）

- 资产与切分：**2026-11-07 执行时修正**——产品层不许依赖 `tests/`，模板归一化 PNG 入 `assets/glyphs/flags/`（含 manifest；生成脚本 `tools/build_flag_assets.py`），**训练**用 ND p1 系统 1–3 的符尾窗，**留出** = ND p1 系统 4–5 + `tests/fixtures/staff/flags/gp8/`（跨刻印）；留出样本不参与任何阈值调整，每次改动同时报两份数字。
- 方法（不引依赖）：归一化到固定画布（16×24，与 TAB 字形同口径）→ 二值/灰度模板 kNN（k=1/3 可用，禁止用训练样本自评分）→ 输出 `(hooks, score, margin)`；`margin <` 阈值或候选形状不在符尾尺寸带时 abstain（交给旧规则或 abstain）。
- 步骤：① 先写会失败的门测试：留出集 ≥ 训练集准确率 − 5 个百分点，且 40 个真图符尾钩数全对；② 建模板与分类器；③ 接进 `flags.py`（只改"钩数 0/1/2/3"这一决策，窗口/墨迹 bbox 不变）；④ 四曲基准 + ND p1 门 + 六兆年 bars ≥ 159。
- 门：ND p1 符尾 40/40 不降；四曲 self-consistency 不降（六兆年 ≥159/162、audit bar ≤3；其余 100% 不变）；`pytest tests/corpus -q` 全绿；模板训练/留出两份数字入 `docs/detectors.md`。
- 若留出集明显劣于旧规则：**回退模板分支**，保留测试与报告，结论写"暂不推广到休止"，不硬上。
- Commit：`feat(locate): 符尾钩数改用模板分类（留出页验证，旧规则兜底）`

### Task T3：置信度编码收敛（behavior-identical）

**Files:** Modify `src/aiaomr/score/staff/rhythm_types.py`、`rhythm.py`；`score/geometry_measures.py`、`score/rhythm_second_opinion.py`；`cli/stage_read.py`（只用新 helper）；`tests/score/staff/test_quality.py`（新）

- 现状五套并行：`MeasureRhythm.status`（ok/partial/unknown）、`abstain`（8 种原因）、`sumMatches/sumReason`（7 种）、`GeometryReads.suspicious`（6 种 reason）、报警规则；调用方到处手写组合条件。
- 做法（**2026-11-07 执行时按硬门修正**：缓存 JSON 本身在 sha 门内，所以不改 `MeasureRhythm` 字段、不改 `to_cache/from_cache` 版本，只做派生）：新增 frozen dataclass `MeasureQuality(symbols, sum, abstain, reasons)` + `quality_of(measure)` 派生函数 + 谓词 `symbols_ok`/`sum_complete`/`sum_mismatched`/`is_confident`；可疑原因 6 个字面量提成常量；把 `read`/`verify`/second opinion 的手写组合条件改调谓词（目标 ≥10 处）。
- 步骤：① 先加"旧字段 ↔ 新对象"等价测试（status×abstain×sum 全组合 + 旧布尔参考实现的穷举对照 + 缓存往返形状锁定）；② 红；③ 实现并迁移调用点；④ 四曲 sha 门 + 全量 pytest。
- 门：四曲冷基线 sha 全等（含 `rhythm-geometry.json`）；`pytest -q` 全绿；`code_health` 0。
- 验收：`cli/stage_read.py`、`score/geometry_measures.py` 里手写组合条件减少 ≥10 处；行为不变。
- Commit：`refactor(score): 收敛小节质量编码（status/abstain/sum/suspicious 统一）`

### Task T4：spec §5.2 瘦身 + `docs/detectors.md`

**Files:** Create `docs/detectors.md`；Modify `docs/spec-v3.md`（§5.2 改索引）、`docs/threshold-audit.md`（并入或标 superseded）、`AGENTS.md`（登记措辞）、`docs/README.md`（文档索引）

- 把 §5.2 的 77 行"像素级调参值"迁到 `docs/detectors.md`，每行带：判据一句话、值、单位（deg/px/比例）、**来源**（推导/标定/测试）、回归样本（fixture/曲目）、最近改动 commit；按检测器分组（lines/heads/stems/beams/flags/dots/rests/ties/glyph）。
- spec §5.2 保留：登记原则、命名规则、**索引表**（检测器 → 常量组 → `docs/detectors.md#锚点`）、"改判据先改 detectors 再改代码"的流程；§5.1 可调参数表不动。
- AGENTS.md 把"固定值…登记第 5.2 节"改成"登记 spec §5.2 索引或 `docs/detectors.md` 明细，两处必须一致"，并加一条：**新增常量必须先复用 `shapes.py`/模板特征，仍不够才允许新增**。
- 步骤：① 脚本从 spec §5.2 抽表生成 `docs/detectors.md` 初稿（人工补来源列）；② 改 spec/AGENTS/docs 索引；③ 跑 `test_spec_refs`、`test_code_budget`、`pytest tests -q -m "not slow"`；④ 留出检查：新文档里每条常量都能在代码里找到（脚本比对），反之代码常量都出现在文档里。
- 门：`tests/test_spec_refs.py` 全绿（spec 里 `模块.py::名字` 引用仍可解析）；`docs/detectors.md` 覆盖全部模块级常量（脚本 `tools/check_detector_docs.py`，新工具，只读）；spec 行数 −60 左右且 §5.2 语义完整。
- Commit：`docs(spec): §5.2 调参表迁入 docs/detectors.md 并加索引与来源`

### Task T5：集成验证与收口（Lead）

- 全量 `pytest -q`（0 失败）+ `code_health`（0 违规）+ `test_layers`/`test_spec_refs`。
- 四曲基准重跑（`ALPHATAB_PATH` 指到本机 alphaTab）：逐项核对 T1/T3 的 sha 门；T2 后指标不降。
- 统计简化收益：§5.2 行数、模块级常量数、rests/dots 行数、新增判据"每个 bug 的常量增量"（写进 current-state）。
- 更新 `docs/current-state.md` 时间线与 `docs/superpowers/plans/README.md` 状态；报告改动/门结果/未达标项；由 Lead 统一提交（一次提交一件事）。

## 本计划不做的事

- 不做连音/多声部/X 符头/legato 等新识别能力（另立计划；六兆年剩余 3 小节归入那一计划）。
- 不改 CLI 契约、事件字段、错误码、退出码；不改 `configs/`。
- 不引第三方分类器/深度学习；模板化只在 numpy/cv2 内实现。
- 不动 `docs/plan-v3.md`、不改真值与验收阈值（0.90/0.95 仍只在任务 15 例外流程里动）。

## Execution Handoff

计划批准后按 T1 → T2 → T3 → T4 顺序执行（T1/T3 是等价重构，可并行由两人做；T2 依赖 T1 的 shapes 特征；T4 最后）。执行期间不 `git add`/`commit`，每任务完成后报告：改了哪些文件、门命令与输出、sha 对比表、偏差。若 T2 留出集不达标，按计划回退并在报告中保留结论。

## 执行结果（2026-11-07）

| 任务 | 状态 | 结果与门 |
|---|---|---|
| T1 共享几何特征 | **完成** | 新增 `shapes.py`（133 行：Frame/GlyphBox/principal_axis/is_diagonal_stroke/has_vertical_stem）；`rests.py` 非空行 317→280（−37，−11.7%）；`dots.py` 行数持平（GlyphBox 构造抵消，重复的填充率/宽高比手算已删除）。门：`tests/score/locate/staff`+page 451 passed；四曲 16/16 sha 与冷基线逐项相等；全量 1037 passed；code_health 0。偏差：初版基线目录的 rokunen/judgements 是 `--resume` 热缓存产物（计数器不同），已改用冷启动基线 `out/tmp/bench-base` 复测，16/16 相等。 |
| T2 符尾模板化 | **回退（不接线）** | 数据切分冲突：训练=ND p1 系统 1–3 只有 1 钩真符尾 11 个，2 钩/3 钩为 0；gp8 的 2 钩 3 个、3 钩 4 个全在留出集。实测单类模板：留出 ND 1 钩相似度 0.985–1.000、跨刻印 gp8 ≤0.445；合成 2/3 钩模板不可分（真 1 钩对 2 钩模板 0.645，比真 2 钩的 0.47–0.49 还高）。按回退条款零代码改动、不接线。**重开条件**：非留出 2 钩 ≥3 + 3 钩 ≥3 真图窗，或改"多刻印训练 + 另一刻印留出"切分并重写口径。 |
| T3 质量编码收敛 | **完成** | `rhythm_types.MeasureQuality` + `quality_of` + 谓词（symbols_ok、sum_complete、sum_mismatched、is_confident）；迁移 13 处手写组合（geometry_measures、second_opinion、stage_read）；可疑原因 6 个字面量常量化。门：四曲 16/16 sha 相等（含 `rhythm-geometry.json`，证明缓存字节不变）；全量 1093 passed；code_health 0。偏差：计划原写"缓存版本+1"，因 sha 门要求改为只派生、缓存格式不变（本计划 T3 条目已按执行时修正）。 |
| T4 spec 瘦身 | **完成** | 新建 `docs/detectors.md`（316 行；`score/locate/**` 全部模块级常量入册，带判据/值/出处/来源/回归样本）；spec §5.2 由 77 行表缩为 13 行检测器索引（spec 1426→1366 行）；新增 `tools/check_detector_docs.py`（只读双向守卫）与 `tests/test_detector_docs.py`；AGENTS 登记措辞、docs/README 索引、threshold-audit 迁移注记同步。门：`test_spec_refs`、`test_code_budget`、`test_layers`、`test_detector_docs` 共 26 passed；code_health 0。 |

简化收益：locate 层固定常量从"spec 只覆盖约半数"变为 **100% 入册**（机械检查）；新增判据的流程改为
"先写 detectors.md（来源+回归样本）→ 再改代码 → 锁值测试"，抑制"一个 bug 加 2–4 个常量"的增量；
`shapes.py` 成为字形几何量的唯一来源。**未完成**：T2（数据缺口，非实现问题）。
