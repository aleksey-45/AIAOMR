# AIAOMR v3 机器主判 + AI 决策层计划（2026-11-08）

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 按"AI 空间感差"这一判断重划职责：**读谱（定位、节奏、弦品、音高、骨架符号）尽量由机器决定**；AI 收缩为两层决策——① 干净输入下的**信息整合与符号改正**（只给候选/修正，不给音符与坐标）；② 干扰大/复杂输入下的**路由器**（选机械管线/变体，必要时拒收）。最终干净 class-3 语料做到：骨架模型调用 0、逐小节模型读数调用 0、复读只作为机器内部冲突的仲裁。

**Architecture:** 新增路由层（操作注册表 + 程序画像 + 可选 AI 路由）与统一的"音符最终化"（去重/隔离/tie 全曲链接），把现在散在 read/verify 的覆盖逻辑收成一次；骨架读取从模型改为字形模板（谱号/调号/拍号/调弦/速度/多小节休止/印刷号）；AI 的 prompt 与 schema 与"读谱"物理隔离（只允许 route / correction 两类输出）。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、PyGuitarPro、pytest（**不新增依赖**；模板/分类只用 numpy/cv2）。

**Spec:** `docs/spec-v3.md`；当前现状与缺口 `docs/current-state.md`；上一轮简化计划 `docs/superpowers/plans/2026-11-07-aiaomr-v3-simplify.md`；检测器调参明细 `docs/detectors.md`。

## 基线（提交 `c54806b` 之后，四曲冷基线 `out/tmp/bench-base`）

| 曲目 | 模式 | 几何弃权小节 | 逐小节模型读数调用 | 指标 | 审计 |
|---|---|---|---|---|---|
| NIGHT DANCER | geometry | 0/102 | **0** | 102/102、弦+品 352/352 | 0/0 |
| Клетка | geometry | 0/65 | **0** | 65/65、480/480 | 0/0 |
| 六兆年 | hybrid | 7/162 | **7** | 159/162、810/816 | bar=3 |
| 老人与海 | hybrid | 12/58 | 3（回放口径） | 已验 38 节 100% | 0/0 |

固定 AI 开销：**骨架 6 次/首**（谱号/调号/拍号/调弦/速度/曲名/结构）+ 复读（A1/A4b/A8b 候选时）。
六兆年报警分布：A1×3、A4b×38、A8×66、A8b×2；弃权/可疑小节 7 个。
行为等价门沿用 `out/tmp/bench-base` 的 16 个 artifact sha（4 曲 × rhythm-geometry/tab-geometry/judgements/.gp5）。

## Global Constraints

- **AI 的输出边界**：任何 AI 调用只允许两类 schema——`route`（闭集操作 ID + 参数 + 置信度 + 理由）与 `correction`（`{measure, beat, field, value, reason}`）；**禁止**输出音符表、拍序列、坐标、整段读数。两类 schema 与"读谱"prompt 物理隔离，版本号独立。
- **确定性**：路由/修正必须可复现（temperature 0；按输入 SHA + routeVersion/correctionVersion 缓存）；同一输入两次运行的事件与产物一致。
- **失败即默认**：无 key、超时、schema 非法、置信度低 → 回落保守默认管线并记 warning，不阻断（报警不阻断的延伸）；路由/修正调用计入预算闸。
- **不新增依赖/GPU**；模板化遵循 `docs/detectors.md` 的来源与回归样本要求；新判据先写 `detectors.md` 再改代码。
- **AI 不算"读"**：不把整页图发给模型（若批准缩略图例外，只用于路由、≤0.2 MP、单独 prompt 版本）；不"为看清一个数字单独发小图"除非规格明确开例外。
- 行为等价任务：四曲 16 sha 全等 + 全量 pytest + `code_health` 0；行为改变任务：四曲指标不降 + 真图/合成门 + 单独记录差异。
- 并行阶段不 `git add`/`commit`，由 Lead 统一提交。

## Review Focus

- **识别质量优先**：任何"机器化"都要先证明在四曲上不劣于现状，再谈调用数下降；不允许"模型调用变少、指标变差"。
- **路由的失败模式**：坏输入不能被路由成"更差的机械管线"还不报警；低置信必须回落默认 + warning，且 `route.decided` 可审计。
- **符号族样本门槛**：每类字形/符号 ≥3 个**非留出**真图样本才允许上模板（T2 符尾模板的教训）；训练/留出按页/曲/字体切分，两份数字都报。
- **tie/音符最终化**：跨小节 tie 是跨 read 状态（`_link_ties` 全曲链），最终化必须在所有覆盖之后**只跑一次**；否则单边 tie 会静默进 GP5（审计不查 tie）。
- **规格红线**：缩略图例外、坏输入兜底策略（保留 `model` 最后手段、预算/无 key 才拒收），都是**产品行为变化**，必须进 spec/AGENTS 并单独批准。

## 待定决策（#2 已定，其余按默认执行）

| 决策 | 默认 | 影响 |
|---|---|---|
| 路由能否看缩略图 | **否**（先用零成本画像特征） | 精度 vs AGENTS"不整页发图"红线 |
| 坏输入（class 1/5/6） | **已定（2026-11-08）：有限机械尝试 → 模型整首兜底**（标低置信 + warning、计入预算、仍受裁片与审计约束）；仅预算耗尽/无 key 时拒收（退出码 1） | 产品行为变化，需 spec 修订 |
| 路由调用预算 | 只在画像判"干扰/复杂"时调用，每页 ≤1 次，按 SHA 缓存 | 干净语料 0 路由调用 |
| 曲名/艺术家文本 | 允许 AI 读文本（非空间读谱）或文件名兜底 | 需要 spec 明确"文本字段例外" |

---

### Task T0：弃权普查与画像指标（只读，无代码产品行为）

**Files:** `out/tmp/` 临时脚本（不入库）；产出写进本计划执行记录或 `docs/current-state.md`（Lead 统一改）

- [x] 统计四曲 + gallery/held-out 页：每个 `suspicious` 小节的 reason（no_rhythm / abstain_x / block_abstain / onset_beat_mismatch / rhythm_*）、每类报警的可疑小节数、每类符号族的真图样本数（X 头、括号块、legato、tuplet、跨行 tie、多声部）。
- [x] 统计骨架每个字段（谱号/调号/拍号/调弦/速度/多小节休止/印刷号/曲名）在四曲上的模型读数与"可模板化"难度（是否有现成形状/数字资源）。
- [x] 产出排序表：**哪些符号族必须先补机器检测**、哪些骨架字段可以直接模板化、哪些必须保留 AI（文本）。
- 门：只读脚本，不写产品代码；数字可复现（命令写进回答）。

### Task T1：机械操作注册表 + 程序路由（行为等价）

**Files:** Create `src/aiaomr/score/route.py`（注册表 + 画像 + `choose_route`）；Modify `cli/stage_locate.py`（input 阶段调用）、`cli/stage_read.py`（`choose_read_mode` 改为读路由结果）、`cli/run.py`（`--class auto`? 可选）；`tests/score/test_route.py`、`tests/test_cli.py`

- [x] `OperationRegistry`：为现有与规划中的机械操作登记 `opId`、参数 schema、前置条件、回退值（`normalize.*` / `locate.*` / `read.*` / `reject.*`）；未知 opId 一律非法。
- [x] `PageProfile`：零成本画像（分辨率、模糊/噪点、倾斜、彩色覆盖比例、投影谱线置信度、TAB 线组置信度——均用现有 CV 指标，不调模型）。
- [x] `choose_route(profile, class_hint)`：等价复刻现有 `choose_read_mode` 行为（geometry/hybrid/model 三态映射为 op 组合），默认路由 = 当前默认管线；发 `route.decided` 事件（`ops`、`confidence`、`reasons`、`profile` 摘要）。
- [x] TDD：先写"干净 class-3 → 默认路由"与"未知 opId → 非法回落默认"的测试；再实现。
- 门：四曲 16 sha 全等（行为等价）；`judgements.readMode` 不变；全量 pytest；`code_health` 0；事件 seq/`run.finished` 不变。
- Commit：`refactor(score): 机械操作注册表与程序路由（行为等价）`

### Task T2：音符最终化（去重/隔离/tie 一次过）——含跨小节 tie 修复

**Files:** Create `src/aiaomr/score/finalize_notes.py`；Modify `cli/stage_read.py`（去掉局部 dedupe/quarantine）、`cli/stage_verify.py`（所有覆盖之后调用一次）、`score/tab/apply.py`（tie 逻辑迁出/复用）、`score/geometry_measures.py`（`_link_ties` 迁出为公共全曲函数）；`tests/score/test_finalize_notes.py`

- [x] 先写失败测试：① 最小复现——两条相邻 read，`_link_ties` 后两端成立，`apply_machine_values` 后目标端被断（现行为）；② 同拍同弦重复音在复读替换后必须被最终化丢弃并计数；③ tie 两端配对校验（`tie` ↔ `tieFromPrevious` 同弦同品同音高，配不上清掉并记 warning）；④ 空/unreadable/多小节休止 read 原样透传。
- [x] 实现 `finalize_notes(reads, skeleton) -> (reads, report)`：dedupe → unreadable 隔离 → 全曲 tie 链接（跨 read `previous`）→ tie 双向校验；纯函数、无事件；事件由 cli 从 `report` 发（`read.duplicates`、`finalize.tieBroken` warning）。
- [x] `apply_machine_values` 不再自己维护 `previous` 断 tie；机器值改写后由 `finalize_notes` 统一重链。
- [x] 单独行为门：跨小节 tie 修复**会改 `.gp5` 字节**（六兆年存在跨小节 tie）。门改为：四曲 string_fret/pitch_exact/bars_add_up/audit **不降**；新增"IR tie 与真值 tie 一致数"（真值 JSON 有 `tie`/`tieFromPrevious`）上升；全量 pytest。
- Commit：`fix(score): 音符最终化统一（去重/隔离/跨小节 tie 一次过）`

### Task T3：机器读骨架（谱号/调号/拍号/调弦/速度/多小节休止/印刷号）

**Files:** Create `src/aiaomr/score/skeleton_cv.py`（或 `score/locate/skeleton.py`）；Modify `cli/stage_skeleton.py`、`measure/global_facts.py`（模型路径保留为文本兜底）；`tests/score/test_skeleton_cv.py`、`tests/corpus/`（真图页眉门）

- [x] 复用现有形状/模板资源：低音谱号模板（head/形状框架）、调号升降号计数（`accidental_shapes.py`）、拍号数字（TAB 数字模板）、多小节休止条+数字（R-19 + 数字模板）、印刷小节号（数字模板）；速度数字（数字模板）；调弦字母（小字符集模板，需样本门槛）。
- [x] 先写测试：四曲页眉逐字段与当前 `skeleton.json` 对照（调号/拍号/调弦/速度/多小节休止）；差异逐条列出并人工判是否机器更对；`skeleton.json` 行为改变需单独基线。
- [x] AI 只保留文本字段：曲名/艺术家（或文件名兜底）；若决定连文本也不给 AI，则用文件名+元数据并在 spec 里写明。
- 门：四曲 `skeleton` 字段正确（与真值/现模型读数对照）；骨架模型调用 **6→0（文本字段除外）**；四曲读数指标不降；全量 pytest。
- Commit：`feat(skeleton): 谱号/调号/拍号/调弦/速度/休止改机器模板读取`

### Task T4：符号族补齐（机器接管剩余弃权）

**Files:** `score/locate/staff/`（X 头模板、括号块解析、slur/legato、tuplet）、`score/tab/glyphs.py`/`digit_scan.py`（括号剥离）、`score/staff/pitch.py`（legato 推 fret 用 R-12 音高）；对应测试与 fixtures

- [x] T4a **X 符头**：模板分类（无样本不接线，参照 T2 教训）；门：语料 X 头全对、四曲指标不降。
- [x] T4b **括号块 `(9)`**：机器字形分类前剥离括号字形、分类内层数字，块标 `tied`；门：六兆年 m34 一类块由 abstain 变可用，模型调用数下降。
- [x] T4c **legato/勾弦（TAB 不印数字）**：用五线谱音高（R-12）+ 同弦延续 + slur 弧判定推 fret/弦，替代"模型读"；配 A4b 报警收敛；门：六兆年这类小节 bars_add_up 不降、A4b 数下降。
- [x] T4d **tuplet/多声部**：先普查样本量；样本不足按 T2 回退条款**不接线**，只留证据。
- 门（逐字族）：每类 ≥3 非留出真图样本；四曲指标不降；**逐小节模型读数调用目标 7→0**（达不到就报告差在哪类）。
- Commit：按子任务分提交（`feat(locate): X 符头模板`、`feat(tab): 括号连音块解析`、`feat(score): legato 无数字音用几何音高补全`）

### Task T5：AI 路由层（干扰大/复杂输入）

**Files:** Create `src/aiaomr/score/ai_router.py`、`src/aiaomr/measure/prompts/route.md`、`measure/route.py`（L2 调用）；`cli/route.py` 编排；`tests/measure/test_route_prompt.py`、`tests/score/test_ai_router.py`、`tools/make_degraded_corpus.py`（合成退化测试集）

- [x] 路由输入：特征版（`PageProfile`）优先；只有决策点"低置信 + 高干扰"才允许缩略图版（**默认关闭**，等规格批准）。
- [x] schema：`{inputClass, pages:[{page, ops[], params, confidence, reasons}]}`；闭集 opId；未知/非法 → 默认路由 + warning；重试 ≤1；缓存 `route/<inputSha>/<routeVersion>.json`；temperature 0。
- [x] 干净语料短路：画像判"干净" → 不调用 AI 路由（0 调用），直接默认管线（门：四曲 16 sha 全等）。
- [x] 合成退化集：从干净页生成 JPEG 压缩/倾斜/彩色条/低分辨率/扫描噪点/播放器 UI 覆盖；A/B：默认管线 vs 路由结果，指标看**下游** bars/string_fret/pitch/audit + 调用成本。
- [x] 事件：`route.decided`（含 `ops/params/confidence/reasons/profile`）、`route.skipped`（干净短路）；预算闸；失败回落默认。
- 门：干净语料 0 路由调用 + sha 全等；退化集路由后下游指标不劣于默认；全量 pytest。
- Commit：`feat(route): AI 决策层路由到机械操作（特征优先，失败回落默认）`

### Task T6：AI 整合/纠错层（受限 schema，替代逐小节读图）

**Files:** Create `measure/prompts/correction.md`、`measure/correction.py`（L2）、`score/integrate.py`（L3 采纳规则）；Modify `cli/reread.py`/`stage_verify.py`（复读改为"整合请求"）；prompt registry 升版本

- [x] 输入：机器事实表（逐拍时值、TAB 块值+候选标签+分数、tie、音高、弃权清单、全局约束）；输出：`corrections[]`（只允许 `{measure, beat, field ∈ {duration,dots,rest,string,fret,tieFromPrevious}, value, reason}`）。
- [x] 采纳规则：修正必须通过机器不变量（tick 和、块数、同弦同品、tie 配对）才生效；否则记拒绝；原读数保留并报警。
- [x] 复读（A1/A4b/A8b）重写为"整合请求"：不再让模型重读整段，只要求它对机器给出的候选/冲突做选择；盲读约束改为"只给机器候选与证据，不给第一次读数"。
- [x] 测试：候选二选一、tie 修正、拒绝路径、盲读独立性（请求不含原读数）、`--resume` 缓存。
- 门：四曲指标不降；AI 调用数（读数类）目标 0（若 T4 完成后）；全量 pytest。
- Commit：`feat(measure): AI 只做候选整合与符号改正（受限 correction schema）`

### Task T7：规格与红线修订

**Files:** `docs/spec-v3.md`（§2 职责、§2.10 阶段、§2.11 AI 边界、§4.2 prompt 表、§7/§8 事件、§5.1 开关）、`AGENTS.md`、`docs/README.md`

- [x] 新增"AI 权限边界"：只允许 route/correction 两类输出；prompt/schema 与读谱物理隔离；版本号独立。
- [x] 路由层：`route.decided` 事件、操作注册表、干净短路、失败回落；`--class auto`（如实现）。
- [x] 坏输入策略（2026-11-08 用户定：采用兜底）：保留"整首退回模型"作为最后手段（标低置信 + warning、计入预算、仍受裁片/审计约束），仅在预算耗尽或无 key 时拒收（退出码 1）。
- [x] 缩略图例外（若批准）：≤0.2 MP、仅路由 prompt、禁止用于读数、单独 prompt 版本与审计字段；不批准则明文禁止。
- [x] 文本字段例外：曲名/艺术家等文本允许 AI 读（非空间读谱）或文件名兜底。
- [x] 交付策略（2026-11-08 用户要求：置信度达标就交付成品）：默认交付——只要 locate 成功、`.gp5` 写出且自检可解析就交付，报警/可疑小节/审计告警只记录不扣成品；`--strict` 才阻断。不交付仅三种：图片根本不可用、预算耗尽、写文件失败。`run.finished` 增加交付摘要 `{delivered, confidence, warnings[], suspicious}`，置信度由审计结果+可疑比例+报警计数汇总，先报四曲实测再定"建议复检"阈值，不作为阻断条件。
- 门：`test_spec_refs`、`test_layers`、`test_detector_docs` 全绿；`detectors.md` 与代码常量一致。
- Commit：`docs(spec): AI 权限边界、路由层与坏输入策略修订`

### Task T8：验证与收口（Lead）

- [x] 四曲干净基线（指标 + sha）与 held-out（gallery/退化集合成）复测；AI 足迹表：骨架调用、读数调用、复读调用、路由调用、成本。
- [x] 确定性：同输入跑两次，路由/修正/产物一致；`--resume` 不重复计费。
- [x] 回退开关：`hybrid` 旧路径保留到机器版稳定（配置或 `--read-mode`）；记录切换条件。
- [x] 交付验证：四曲（含六兆年 audit bar=3、老人与海多小节休止）默认交付成品；`run.finished.delivery` 带 delivered/confidence/warnings/suspicious；`--strict` 才阻断。
- [x] 更新 `docs/current-state.md` 时间线、`docs/superpowers/plans/README.md` 状态与 `docs/detectors.md` 新判据；由 Lead 统一提交。

## 本计划不做的事

- 不做手机照片/视频截图/长条谱的**识别能力本身**（只做路由与拒收策略；能力另立计划）。
- 不引 OCR/深度学习/GPU/新依赖；不把整页图或小图发给模型（除规格批准的缩略图例外）。
- 不改验收阈值（0.90/0.95 仍只在任务 15 例外流程里动）；不按小节打补丁、不查真值纠错。
- 不一次性删除 `model` 模式：先加路由与拒收，指标稳定后再删旧兜底。

## Execution Handoff

建议顺序：T0 普查 → T1（等价路由骨架）→ T2（音符最终化，tie 修复单独门）→ T3（机器骨架）→ T4（符号族，逐字族回退）→ T5（AI 路由）→ T6（AI 整合/纠错）→ T7（规格）→ T8（收口）。T1/T2 是后续一切的前置；T5/T6 依赖 T3/T4 把"机器能判"的部分先做实。执行期间不 `git add`/`commit`；每任务报告文件、门命令输出、指标/调用数对照与偏差；行为改变任务必须单独列差异与回退方案。

## 执行记录（2026-11-08 开始）

### 基线复核（`--score-only` 对 `out/tmp/bench-base`，alphaTab 可用后首次拿到四指标）

| 曲目 | alignment | string_fret | pitch_exact | bars_add_up | audit |
|---|---|---|---|---|---|
| NIGHT DANCER | 102/102 | 352/352 | 352/352 | 102/102 | bar=0 |
| Клетка | 65/65 | 480/480 | 480/480 | 65/65 | bar=0 |
| 六兆年 | 162/162 | 810/816 | 810/816 | 159/162 | bar=3 |
| 老人与海 | 38/38（已验） | 111/111 | 111/111 | 58/58 | bar=0 |

16 sha 以 `out/tmp/bench-base` 实际文件为准（rokunen/judgements = `2E1D75E1BC6D`；简化计划冻结表该项是旧热缓存，不作数）。

### T0 弃权普查（ai-layer，只读；报告 `out/tmp/t0/REPORT.md`）

四曲 suspicious：ND 0、Клетка 0、六兆年 7、老人与海 12（与 `read.done.suspicious` 逐一对账）。

- 老人与海 12/12 = 几何判出多小节休止条但 `skeleton.multiRest` 为空（structure 回放缺失）→ 归 T3。
- 六兆年 7：m1 整小节休止缺符号；m12/m45 onset+sum mismatch（TAB mute 与真值一致）；m69 legato 无数字勾弦；m34/m146/m147 括号/连音块 abstain → 归 T2/T4b/T4c。
- 符号族真图样本（非留出/留出）：X 头 2/0（<3，T4a 不接线）、括号块 tied 9 + abstain 4（够，T4b）、legato 6+2（够，T4c）、tuplet 0/107（不接线）、跨小节 tie ND6 + 六兆年3/1（T2）、多声部 0/0（不接线）。
- 骨架字段：调号/拍号/调弦/速度/多小节休止模型读数四曲全对；可直接模板化 = 调号/拍号/多小节休止；谱号 = clefTranspose -12 常量、印刷小节号全 None（按 AS-03 累加兜底，建议不读）；速度/调弦受样本门槛限制，暂用 1 次 header 模型调用（偏差记录）。
- 排序：① 多小节休止机器化（T3）② 括号块剥离（T4b）③ legato（T4c）④ 跨小节 tie 全链（T2）⑤ X 头暂缓 ⑥ tuplet/多声部不接线。

### 执行分工

- `mech-read`：T1 → T2；`symbol-read`：T3 → T4；`ai-layer`：T0 → T5 → T6；Lead：T7/T8、每任务门复核与提交。

### T1 机械操作注册表 + 程序路由（`f0d9792`，完成）

- 新增 `score/route.py`（290 行：OperationRegistry/OpSpec/PageProfile/RouteDecision/choose_route/default_ops）；`cli/stage_locate.py` 在 locate 后量零成本画像（失败降级空画像不阻断）；`cli/stage_read.py` 的 `choose_read_mode` 改为调路由并发 `route.decided`；`tests/score/test_route.py` 22 条、`tests/test_cli.py` +2。
- 门（Lead 独立复跑）：四曲 16 artifact sha `TOTAL_DIFF=0`；事件 seq 连续、`route.decided` 恰好 1 条、`run.finished` 恰好一次；四曲 readMode 不变（geometry/geometry/hybrid/hybrid）；全量 pytest 1139 passed / 4 skipped / 1 xfailed；`code_health` 0。
- 偏差：画像必须在 locate 之后量（行组置信度要定位结果），ND locate 2.3→5.3s、六兆年 2.75→7.1s；已试降采样到 1.6MP（0.2s）但线组置信度失真，未采用。无新增常量、无新增可调参数。spec §10.4 事件表需补 `route.decided`、`docs/detectors.md` 的 `MODEL_FALLBACK_RATIO` 引用改指 `score/route.py`，均在 T7 统一处理。

### T3 机器读骨架（`f2ae058`，完成）

- 新增 `score/locate/skeleton.py`（398 行）+ `score/skeleton_cv.py`（97 行）：印刷小节号/拍号/调号/谱号/休止计数数字的字形定位与模板匹配，多小节休止推导；`cli/stage_skeleton.py` 改为 CV 覆盖 + 1 次头部模型调用只取文本/数字字段（`skeleton.source` 事件逐字段标 cv/model）。
- 门（Lead 复核）：骨架模型调用 **6→1**（非文本 0）；四曲指标不降（ND/Клетка/六兆年 与基线逐项相同）；三曲 `skeleton.json` 与基线语义相等；老人与海 `multiRest` 空→12 段、IR 58→137 小节、T0 的 12/12 可疑消除；corpus+targeted 55 passed；`code_health` 0；`check_detector_docs` 一致。
- 偏差/缺口：调弦与速度仍由同一次头部调用取（非留出样本不足，等补样本）；拍号数字只接线 4/2 两类（其余 abstain→模型兜底）；调号只映射大调；老人与海 IR 小节数 58→137 是基线变更（真值 38 节仍 100%，音符落点由错的 4–22 变为正确的 25–38）；`skeleton.json` 不加字段，来源走事件。

### T2 音符最终化（`1c3bc4c`，完成）

- 新增 `score/finalize_notes.py`（140 行，纯函数：dedupe → unreadable 隔离 → 全曲 tie 链接 → tie 双向校验）；`geometry_measures.py` 迁出 `dedupe_beat_notes`/`quarantine_unreadable`/`_link_ties`（re-export 不破旧 import）；`cli/stage_read.py` 去掉局部 dedupe/quarantine；`cli/stage_verify.py` 在复读/二次意见/机器值**全部覆盖之后只调一次**；`score/tab/apply.py` 不再自己断 tie。
- 关键修正：读数阶段的 `link_ties` 不再按未修正的机器值提前清目标端（断 tie 全交最终化），恢复 ND 6 处、六兆年 2 处跨小节真值 tie。
- 门：四曲指标与 T3 基线逐项相同；IR tie 与真值一致数聚合 1732→1744（+12）；GP5 层 `tieFromPrevious` ND +6、六兆年 +2，无减少；主工作区全量 pytest 1195 passed / 4 skipped / 1 xfailed；隔离 clean tree（HEAD+T2 only）pytest 1113 passed 0 failed、四曲指标逐项相等；`code_health` 0。
- 偏差：六兆年 m146/m147 括号块单边 tie 被最终化双边化，按真值口径多 4 个 spurious 端点（GP5 层 `tieFromPrevious` 未变），待 T4b 修括号块后消失；cli 用 `ctx.unreadable_measures` 动态属性；`read.duplicates` 改由 verify 阶段发、`finalize.tieBroken` 新增 warning（四曲 0 条）；spec §10.4 待 T7 补 `finalize.tieBroken`。提交拆分：`cli/stage_read.py` 与 T5 的 `requested_ops` 共用文件，T2 提交只含 T2 改动，T5 的 3 行留在工作区随 T5 提交。

### T5 AI 路由层（`382ea3c`，完成）

- 新增 `measure/route.py`（L2：`allowed_ops` 必传、权威闭集进可变后缀、越界算 schema 失败→重试 1 次后 `E_VLM_SCHEMA`、缓存 `<out>/route/<sha>/route-2.json`、`RouteError(code, attempts, usage)`）；`measure/prompts/route.md`（route-2）；`score/ai_router.py`（L3 干净判据短路 + 权威闭集调用 + 失败回落默认）；`cli/route.py`（`stage_route`：class≠3/no_profile 直接 skipped、catch-all 只有预算 Blocked 例外、CostGuard 单次计费）；`cli/run.py` 在 locate 与 skeleton 间插 route 阶段（不进 `--until` STAGES）；`tools/make_degraded_corpus.py`。
- 事件：`route.skipped`（clean_short_circuit / input_class_not_3 / no_profile）、`route.proposed`（AI 提案，source∈ai|fallback）；`route.decided` 仍是 read 阶段最终决定，同名两义已消除。
- 门（干净树 f0d9792+T5，独立 out-root）：四曲 16/16 artifact sha 与 `bench-base` 相等；四曲各 1 条 `route.skipped(clean_short_circuit)`、0 条 `route.proposed`（0 路由调用）；退化集 A/B 12/12 页产物 sha 与 exit/mode/calls 与默认管线完全一致（不劣）；targeted 141 passed。
- 干净阈值（草案，T7 登记）：class=3、MP∈[1.6,200]、|skew|≤1.0、colorRatio≤0.003、noise≤0.05、staff/tab 线组置信度≥0.5；实测干净页 color≤0.0016/线组≥0.95，退化页 color_bars 0.0205、player_ui 0.0044、scan_noise 0.18。
- 边界：tilt/低分辨率在 locate 阶段就 `E_NO_SYSTEM`，route 在 locate 之后触发不了 → 默认与路由同样失败，记已知边界；pre-locate 路由/deskew 是新的机械能力，另立计划。jpeg_q15 特征与干净页无差（有意短路）。
- 偏差：共享工作区 `code_health` 的 2 条违规来自 T4 WIP（`glyphs.py` 413 行、`test_t4_symbols.py` 注释 26.6%），T5 文件自身合规；T4 收口后全量复核。真实 AI 决策质量与集成 sha 门留 T8（有 key 时复测）。

### T4 符号族补齐（`502b975`，完成；T4a/T4d 按样本门槛不接线）

- T4b 括号块：`digit_scan.py` 括号判据加高度（0.85–1.60 弦距，`_PAREN_MIN_HEIGHT_DEG`），左右括号各自剥离、剥到任一即 `tied`；六兆年 m34 `(9) 9 (9) 14` 4 块全可读、`tied`=[T,F,T,F]；样本 9 个非留出 tied 块 ≥3。
- T4c legato/长连音：`glyphs.py` 分类比对加 ±1px 平移变体（9 个，取最大相似度）＋先验阈值 0.30/0.50/0.70→0.25/0.35/0.50；`ties.py::_TIE_MAX_GAP_DEG` 12→26（六兆年 m69 跨 3 拍长连音实测约 24 格）。m146 第 5 个 9 可读、m69 tie 认出、onset 失配消除。
- T4a X 符头：非留出真图样本 2<3 → 不接线（m12/m45 仍走模型复核）；T4d tuplet/多声部非留出 0 → 不接线，证据表进 `docs/detectors.md`。
- 门（Lead 复核）：四曲指标不降且六兆年提升（810→812/816、159→161/162、audit bar 3→1）；逐小节模型读数调用 7→4（剩 m1 整小节休止缺符号、m12/m45 X 头、m147 两位数+弧线合并）；A4b 最终 IR 口径 3→0；全量 pytest 1246 passed / 4 skipped / 1 xfailed（含 T6 WIP）；`code_health` 0。
- tie 复核（`out/tmp/tie_metric.py`）：ND IR tie 端点 0→12（真值 12）、老人与海 2→0（真值 0）、Клетка 2/2 不变、六兆年 10→18（真值 16，多 2 个来自 m32/m140 跨小节同音高长弧，已记录）；tie 匹配音数 801→810。
- 偏差：m147 第 5 块（`10` 被弧线连成超宽连通域）仍 abstain，样本 1<3 且需要 R-12 几何音高补齐接入读小节层（不在 T4 locate 写作用域），按回退条款保留模型读数并留证据。

### T6 AI 整合/纠错层（`af41149`，完成）

- 新增 `measure/correction.py`（L2：受限 schema、`images=()` 文本请求、重试 ≤1、缓存 `correction-1`、结构化错误）、`measure/prompts/correction.md`、`score/integrate.py`（机器事实表 + 按小节原子分组过机器不变量：tick 和/TAB 块数同弦/tie 配对；整组拒绝保留原读）、`tests/measure/test_correction_prompt.py`、`tests/score/test_integrate.py`。
- `cli/reread.py` 新增 `integrate_corrections`（候选 = TAB suspects ∪ A8b ∪ A1/A4b ∪ unreadable 的超集；单曲一次文本整合请求；预算闸；失败 warning 回落不阻断；事件 `reread.started/finished/failed`）；`cli/stage_verify.py` 改为 验算 → AD-09 → 整合纠错 → staff pitch → judgements → 机器值 → finalize；`judgements.correction` 与 `verify.done` 计数；旧 `reread`/`alarmReread` 零值兼容键保留。
- 门（Lead 复核）：全量 pytest 1246 passed / 4 skipped / 1 xfailed；冷启动 bench 与 T4 基线逐项一致（六兆年 812/816、161/162、bar=1、calls=4）；16 artifact 中 12 个 sha 相同，仅 4 个 `judgements.json` 因新增 `correction` 段变化，`.gp5` 逐字节相同；读数调用 0/0/4/0 不变；旧六兆年 5 次送图复读 → 新 1 次文本整合请求；离线无 replay 时 `E_VLM_HTTP` 回落 warning、不阻断。`code_health` 0。
- 偏差：离线四曲 correction adopted=0（无 replay），清警能力由 A1/A4b 集成测试证明；真实 key 的清警/成本对照留 T8。

### T7 规格与红线修订（`1208d08`，完成）

- spec 新增 §2.12「AI 权限边界」（AI-01..09：只允许 route/correction、prompt 物理隔离、不送图/缩略图例外未批准、失败即默认、缓存确定性、采纳需机器依据、文本字段例外、不阻断交付）；§2.2 骨架改 CV 主读 + 单次文本兜底（S-01/S-07、P0–P3 表、2.2.3(a)）；§2.4 新增 RD-16/17/18（AI 两个 L2 入口、finalize 只跑一次、route 阶段位置）；§2.5 新增 F-05/F-06（整合纠错采纳与诊断顺序）；§4.2 prompt 表加 route-2/correction-1、旧复读标停用；§5.2 索引加骨架机器读取/路由行；§6.2 加 AI 禁止事项 12–14；§7 加坏输入兜底与交付策略（默认交付、`--strict` 才阻断、仅图片不可用/预算耗尽/写失败不交付）；§10.4 加 route 级事件、skeleton.cv.done/source、read.duplicates、finalize.tieBroken、reread.failed、verify.done 计数、run.finished.delivery；§10.7 退出码 0 与交付摘要。
- AGENTS.md：当前计划指向 machine-first；新增「AI 权限边界」一节、L2 两个 AI 入口、坏输入兜底与交付策略；docs/README.md 加当前轮次计划入口。
- 门：`test_spec_refs`/`test_layers`/`test_detector_docs`/`test_code_budget` 26 passed；`check_detector_docs` 一致；`code_health` 0。

### T8 验证与收口（完成）

- **交付摘要**（`8d527b1`）：新增 `cli/delivery.py`（`build_delivery` 纯函数）并在 `cli/run.py`（成功/中断）、`cli/control.py`（阻断）、`cli/stage_output.py`（`--strict` 审计失败/write 失败）把 `delivery = {delivered, confidence, warnings[], suspicious}` 写进 `run.finished`；human 渲染加一句摘要，stdout 仍只有事件。公式：`0.50*审计 + 0.30*(1−可疑/小节) + 0.20*(1−min(报警,20)/20)`，审计通过 1/不可用 0.5/失败 0，未交付 = 0，不设阻断阈值。四曲全部 `delivered=true`：ND 0.55、Клетка 0.72、六兆年 0.5426（审计不可用）/0.2926（真 alphaTab、bar=1）、老人与海 0.67；六兆年审计 bar=1 仍交付、只降置信度；`--strict` 审计失败 `delivered=false`、退出码 2。
- **采纳层复审修复**（`85fa75b`）：R1 rest 与音符共存（`rest_with_notes`/`rest_without_notes` + 组后防御校验）、R2 tie 需机器证据（TAB `tied` 块或 A4b 无数字解）+ 紧邻前拍同弦同品源、清除 tie 只允许 no-op（`tie_no_evidence`/`tie_no_adjacent_source`/`tie_clear_unsupported`）、R3 `string`/`fret` 越界（`string_out_of_range`/`fret_out_of_range`）；原因码已登记 spec F-05。R4（rhythm 只查整小节和）/R5（空拍 tie）/R6（配对语义弱）记录为已知风险，留后续。
- **R2 残留补丁**（`T8d`）：复审 probe 证明两条可实际利用的绕过——① tied 证据只到"小节+弦"级（同小节别的拍的 tied 块可给本拍带数字音加 tie）、② 相邻源用改后副本（同组先改前一拍 fret 再给目标加 tie 可自证）。修法：tied 证据用 `pair_blocks_to_notes` 精确到该 note 的配对块；相邻源/证据/A4b 判定一律对**原始读**计算。补 5 条测试（跨拍证据反例、自证反例、同小节上一拍正例、string/fret 边界正例、冗余 False no-op），integrate 29 passed、全量 1267 passed、code_health 0。**T8e 再堵跨小节自证**：`apply_corrections` 保存 `original_working`，跨小节相邻源改传原始副本（probe2b 由 adopted 变 `tie_no_adjacent_source`），补 2 条测试，integrate 31 passed、全量 1269 passed。
- **最终门**（HEAD 为 8d527b1+85fa75b 后的文档提交前）：全量 pytest **1262 passed / 4 skipped / 1 xfailed**；`code_health` 0；`check_detector_docs` 一致；spec_refs/layers/code_budget 26 passed。
- **最终指标**（干净 HEAD 冷跑 `out/tmp/bench-t8/run`）：ND 102/102、352/352、352/352；Клетка 65/65、480/480、480/480；六兆年 162/162、**812/816**、**161/162**、audit **bar=1**；老人与海 38/38、111/111、137/137；逐小节读数调用 **0/0/4/0**（基线 0/0/7/12）；suspicious **0/0/4/0**（基线 0/0/7/12）；骨架调用 **6/5/9/3 → 1/1/1/1**；送图复读 **10→0** + 1 次文本整合尝试（离线无 replay 回落）；route **0 调用**（四曲 clean 短路）。
- **AI 足迹**：离线 replay 无真实计费；token 只来自历史骨架 usage；真实 key 的 correction adopted/rejected 与成本对照为后续项。
- **gallery 留出**：骨架印刷号 76/88、拍号 4/4、谱号 bass、调号 1♯/1♭/2♭ 全对；TAB 机器读可比 **67 小节 67/67 精确**、0 abstain 0 suspects；4 个密集跑句小节（数字贴连如 "1215"）块组装缺口 + 5 个连音终点不印品数不可比（四曲不受影响，已记录）。
- **确定性**：T8/T8a 两次冷跑 16/16 artifact sha 相同（delivery 只加事件字段）；`--resume` 不重复计费由 correction 缓存单测覆盖（`<out>/correction/<sha>/correction-1.json`）。
- **回退开关**：保留 class≠3 / `MODEL_FALLBACK_RATIO`=0.50 → 整首模型读兜底，以及 git revert；本计划未加额外配置开关（最小改动）。
- **已知缺口/后续**：六兆年 m1（整小节休止缺符号）/m12、m45（X 头样本 2<3）/m147（两位数被弧线合并）读数调用；correction 真实 key 四曲端到端（fixture 方案 `out/tmp/t8c_fixture.md`，不入库）；gallery 密集跑句块组装；pre-locate 路由/deskew；X 头 schema 扩展；R4/R5/R6。
