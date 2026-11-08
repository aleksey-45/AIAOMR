# AIAOMR v3 印刷小节号链计划（2026-11-08）

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把五线谱上方的**印刷小节号**（小数字，标"第几小节"）升级为定位、多小节休止展开与装配编号的**主证据链**，同时严格排除速度、TAB 品数、休止计数、连音数字、页码/UI 等干扰数字。输入只保证"人可读 + 标准统一符号"，不保证版面/字体/分辨率一致；因此判据必须是位置/锚定/链式校验，而不是 OCR 强猜。

**Architecture:** 新增 `score/locate/staff/numbers.py`：上沿带检测 → 小节线锚定 → 数字模板分类 → 多位数分组 → 链校验，输出 `PrintedChain`；locate 阶段用链做"系统小节数对账 + 多小节休止计数反推 + 网格可疑标记"；skeleton 把链写入既有 `printedMeasureNumbers`；assemble 的 AS-03 升级为"号链优先 + 累加兜底 + A7/A9 对账"，总小节数仍 = 实际读到条数（不读全局总数）。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、pytest（不新增依赖）。

**Spec:** `docs/spec-v3.md`（AS-01/AS-03、RD-12、S-06、§6.1 A7/A9、§7 报警不阻断）；`docs/detectors.md`；当前计划 `2026-11-08-aiaomr-v3-interfaces.md`；打上花火第一页真值口径见 `docs/current-state.md`（印刷 1–51 已确认可用）。

## 基线

- 四曲指标/审计：ND 352/352、102/102、0/0；Клетка 480/480、65/65、0/0；六兆年 812/816、161/162、bar=1、读数调用 4；老人与海 111/111、137/137、0/0（HEAD `06f9f58` 冷跑 `out/tmp/bench-final/run`）
- 全量 pytest 1343 passed / 4 skipped / 1 xfailed；`code_health` 0
- 打上花火页 1（`打上花火#1.png`）：locate 8 系统/24 格；真值该页印刷 1–51；现状 `printedMeasureNumbers=None`、开头 16 小节休止漏检、调号读成 F#minor（图上 4 升号）、IR 36 小节 vs 51

## Global Constraints

- **不读全局总小节数**（红线）：只允许用**局部号链**（逐系统/逐页读到的号）作为分段/编号/对账证据；总数仍 = 实际读到条数。
- **五道闸**（M1 必须全部实现）：① 位置带（五线谱最上线以上 0.5–3.0 格，排除谱线带内/TAB 带/页脚/标题区）；② 小节线锚定（x 距小节线 ≤0.5 格，一条数字只配一条小节线）；③ 字形/字号带（0–9 模板，高度 0.6–1.0 格；多位数同 y 同高分组合）；④ 上下文链（单调、相邻差 1 或可解释休止跳变、字体/偏移一致）；⑤ 结构对账（号差 == 小节框数，多小节休止按休止条数字折算）。
- **拿不准不认**：链断/冲突/字号越界只记原因（`number_off_staff`/`number_no_barline`/`number_size_out_of_band`/`number_chain_broken`/`number_vs_count_mismatch`）并报警，不猜、不阻断交付。
- **样本门槛**：每类负样本（速度数字、TAB 品数、多小节休止大号数字、连音数字、页码/页脚/UI 数字）≥3 个非留出真图样本；正样本按**刻印/页**留出，不允许同页训练+测试、不允许逐曲白名单。
- **行为门**：ND/Клетка/老人与海 16 artifact sha 必须全等（无号链页不改变输出）；六兆年允许改善（bars/audit 不降）；打上花火页 1 单独验收（链 1–51 + IR 51 小节 + 受限评测）。
- 并行阶段不 `git add`/`commit`，Lead 统一提交；不碰 spec/AGENTS/计划文件（Lead 维护）。

## 数据接口（M1 定，M2/M3 消费）

```python
@dataclass(frozen=True)
class PrintedNumber:      # 单个候选号
    page: int; system: int
    value: int | None     # 多位数合并后的值；None = 候选但不可信
    x: float; anchor_bar: int | None
    confidence: float; reasons: tuple[str, ...]

@dataclass(frozen=True)
class PrintedChain:       # 一页/一曲的号链
    entries: tuple[PrintedNumber, ...]
    # 便捷映射：系统首号/相邻号差/链校验报告
    def system_start(self, system: int) -> PrintedNumber | None: ...
    def deltas(self) -> tuple[tuple[int, int, int], ...]  # (system, from, to)
    def report(self) -> dict
```

## 任务

### Task M1：印刷号检测器（symbol-read）

**Files:** 新建 `src/aiaomr/score/locate/staff/numbers.py`、`tests/score/locate/staff/test_numbers.py`、`tests/corpus/test_measure_numbers.py`（真图门）；`docs/detectors.md`（新判据，Lead 可同步）

- [ ] 候选生成：灰度 → 上沿带（谱线最上线以上 0.5–3.0 deg）→ 连通域 → 数字模板/字形分类（复用 `assets/glyphs` 或 `tab` 数字模板，尺寸按 deg 归一）；非数字/带圈/连体块拒绝。
- [ ] 小节线锚定：候选左缘/中心距小节线 x ≤0.5 deg；一条线只配一个号；不贴线直接丢。
- [ ] 多位数分组：同 y（≤0.15 deg）、同高（≤10%）、间距 ≤0.6 deg 合并；合并后值合理（1–4 位，非 0 开头）才认。
- [ ] 链校验：单调递增、相邻差 1（或可解释的休止跳变，来自 `Skeleton.multiRest`/休止条）；断链/重复/倒序 → 不认并写原因。
- [ ] TDD：合成图正/负样本（速度数字、TAB 品数、休止大号数字、连音数字、页码）先红后绿；真图门用 ND/Клетка/六兆年/老人与海 + 打上花火页 1，报告每页号链（打上花火期望 `1,16(休止计数),17..23,25..33,45..51` 的“号”部分为 `1,17,18...`）。
- 门：检测器单测全绿；真图门只报告不阻断（首版允许缺号）；`code_health` 0。
- Commit：`feat(locate): 印刷小节号检测（五道闸）`

### Task M2：号链进定位与多小节休止反推（symbol-read）

**Files:** `score/locate/page.py`/`system.py`（对账/标记）、`cli/stage_locate.py`（算链并挂 `ctx.printed_chain`）、`cli/stage_skeleton.py`（写 `skeleton.printedMeasureNumbers`）、`score/locate/staff/numbers.py`；`tests/score/test_measure_chain.py`（新）

- [ ] locate 后跑 M1 得链；按系统对账：`号差 vs 小节框数`；对不上 → 该系统标 `gridUncertain`（进 `judgements`/suspicious，不重切、不猜）。
- [ ] **多小节休止计数反推**：若某系统有前后两个可信号且中间只有一条休止条，`count = 号差`（覆盖打上花火开头 16 漏检）；与既有 `multiRest` 冲突时保留证据并报警。
- [ ] `skeleton.printedMeasureNumbers` 写链（现有字段）；`stage_read` 用它填 `MeasureRead.printed`（现有路径），保持 AS-03 口径。
- [ ] TDD：合成链对账（差 1/差 2/断链/重复）、打上花火页 1 号链反推 16/2/12、四曲无号链页不受影响。
- 门：四曲 ND/Клетка/老人与海 16 sha 全等；六兆年/打上花火行为变化单列；全量 pytest；`code_health` 0。
- Commit：`feat(locate): 号链对账与多小节休止反推`

### Task M3：AS-03 升级与写谱编号对账（mech-read）

**Files:** `score/assemble/assemble.py`、`tests/score/test_assemble_numbering.py`（新）、`tests/score/test_assemble.py`

- [ ] 编号链：`printed` 优先、累加兜底；号链与装配顺序冲突 → 记 A7 类报警（不阻断），输出 `printed` 与 `index` 双轨。
- [ ] 多小节休止展开：N 来自 `MeasureRead.multiRest`（含 M2 反推），用前后号差校验；不一致记 A9 类报警。
- [ ] 总数仍 = 实际读到条数；`score.measureCount`、`.gp5` 小节数与 IR 一致；`printed` 写进 IR（已有字段）。
- [ ] TDD：号链 1,17,... 场景、多位数、缺号回退累加、冲突报警、多小节休止对账。
- 门：四曲指标不降；全量 pytest；`code_health` 0。
- Commit：`feat(assemble): 印刷号链优先与编号对账（AS-03/A7/A9）`

### Task M4：验收与回归（ai-layer）

**Files:** `out/tmp/*`（只读/评测脚本，不入库）；必要时 `tests/corpus/test_measure_numbers.py`（真图门由 M1 提供）

- [ ] 四曲冷跑：ND/Клетка/老人与海 16 sha 不变；六兆年 bars/audit 不降；全量 pytest + code_health。
- [ ] 打上花火页 1：号链读出 `1,17,18,...` 且 16/2/12 休止计数反推正确；IR 应为 **51 小节**；用 `max_measures=51` 对 `corpus/truth/打上花火.gp5` 评测（alignment/string_fret/pitch_exact/bars_add_up），与修复前对照。
- [ ] 真实 key 复跑打上花火页 1（约 ¥0.01 级，`--provider deepseek_flash`，独立 out-root），记录 calls/cny/audit/delivery；key 处理同前（DSH 凭据只注入进程环境）。
- [ ] 报告：修复前后对照表、错误原因分类、剩余缺口（不达标就报告差在哪，不改阈值）。
- 门：四曲门 + 打上花火页 1 链/IR 达标；全量 pytest。
- Commit：`test(corpus): 印刷号链验收（四曲+打上花火页 1）`

### Task M5：规格/文档收口（Lead）

**Files:** `docs/spec-v3.md`（S-06/AS-03/A7/A9、§5.2 索引、§10.4 事件）、`AGENTS.md`（红线措辞）、`docs/detectors.md`、`docs/current-state.md`、`docs/superpowers/plans/README.md`、本计划执行记录

- [ ] 红线措辞：把"不读总小节数"改为"禁止把全局总小节数当独立读数；允许并优先印刷号链作为局部定位/编号证据，总数=实际读到条数"。
- [ ] spec：号链五道闸、原因码、A7/A9 对账、`printedMeasureNumbers` 口径、事件（`printed.chain`? 新增/复用）。
- [ ] detectors：号链判据/字号带/锚定容差/负样本清单/回归样本。
- [ ] 最终验证：四曲 16 sha、打上花火页 1、全量 pytest、code_health 0、确定性（两次冷跑一致）。
- Commit：`docs(spec): 印刷号链作为定位与装配证据`

## 本计划不做的事

- 不读全局总小节数；不按曲/页白名单；不引入 OCR/新依赖/GPU。
- 不做 class-5 视频帧对齐/UI 净化（另立计划）；不把整页发模型。
- 不改验收阈值；不因单曲指标调整判据。

## Execution Handoff

顺序：M1（接口+检测器）→ M2（定位对账）→ M3（装配/写谱，可与 M2 并行但需 M1 接口冻结）→ M4（验收）→ M5（Lead 收口）。每位执行者先写失败测试；报告文件、门命令输出、指标/调用数对照与偏差；Lead 复核后统一提交。
