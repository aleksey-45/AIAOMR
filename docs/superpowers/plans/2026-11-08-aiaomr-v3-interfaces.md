# AIAOMR v3 接口补齐计划（2026-11-08）

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 把机器主判批次留下的四个接口缺口补齐，让 AI 决策层与交付层在离线可验证、可扩展、可被 GUI/CLI 稳定消费：① correction/route 的离线 replay fixture 接口；② X 头/mute 的受限 correction 扩展（correction-2）；③ pre-locate 画像 + `normalize.deskew`/`normalize.lowres` 机械操作接口；④ delivery 置信度阈值接口。**不新增识别能力本身**（不接 X 头检测、不做通用透视校正），只补接口与机械操作，并保持四曲干净基线不变。

**Architecture:** 回放接口走 stub provider 的 `<callId>.resp.json` 约定，bench 只在 replay 列表加目录；correction-2 在 `measure/correction.py` + `score/integrate.py` 扩一个受限字段，采纳仍受机器证据与不变量约束；pre-locate 路由在 `score/route.py` 增加不需要 `PageSet` 的画像入口与两个 normalize op，`cli/run.py` 在 locate 前加预处理阶段；delivery 阈值进 `configs/default.toml`，只产出 `needsReview` 建议位，不作为阻断条件。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、PyGuitarPro、pytest（不新增依赖）。

**Spec:** `docs/spec-v3.md`（§2.12 AI 边界、§7 交付策略、§4.2 prompt、§5.1 参数、§10.4 事件）；上一轮计划 `2026-11-08-aiaomr-v3-machine-first.md`；检测器明细 `docs/detectors.md`。

## 基线（HEAD `1d7f9b7` 之后）

| 曲目 | mode | 读数调用 | string_fret | bars | audit | delivery.confidence |
|---|---|---|---|---|---|---|
| NIGHT DANCER | geometry | 0 | 352/352 | 102/102 | 0/0 | 0.55（离线审计不可用） |
| Клетка | geometry | 0 | 480/480 | 65/65 | 0/0 | 0.72 |
| 六兆年 | hybrid | 4 | 812/816 | 161/162 | bar=1 | 0.5426（离线）/0.2926（真审计） |
| 老人与海 | geometry | 0 | 111/111 | 137/137 | 0/0 | 0.67 |

工程门：全量 pytest **1269 passed / 4 skipped / 1 xfailed**；`code_health` 0；四曲 16 artifact sha 以 HEAD 冷跑为基线（`out/tmp/bench-final/run`）。

## Global Constraints

- **不新增识别能力**：X 头检测仍按样本门槛不接线；pre-locate 只做 deskew/上采样两个机械操作，不做透视/去噪/分割新算法。
- **干净语料必须行为等价**：四曲 16 artifact sha 逐项相等；预处理在干净页必须是 no-op（不得改像素、不得改事件序列语义）。
- **AI 边界不变**：correction 仍受机器不变量与证据约束；route 仍只吃零成本特征；失败即默认。
- **接口可离线验证**：所有新增接口必须有 stub/离线测试，不依赖真实 API key；fixture 零计费（stub 无 `cost_cny`）。
- **不新增依赖/GPU**；新常量先登 `docs/detectors.md`；可调参数进 `configs/default.toml` 并登记 spec §5.1。
- 并行阶段不 `git add`/`commit`，Lead 统一提交；不碰 `docs/spec-v3.md` 与计划文件（Lead 维护）。

## 待定决策（默认值，执行时按默认走）

| 决策 | 默认 |
|---|---|
| delivery 阈值值 | `delivery.review_threshold = 0.50`（可配置；只写 `needsReview`，不阻断交付） |
| correction-2 字段 | 新增 `mute: bool`（受限；只有机器 TAB 块 `mute`/X 标签证据才允许采纳，`mute=True` 写 `fret=0`、`pitch=None`） |
| deskew 触发 | pre-locate 画像 `|skew| > 1.0°` 才旋转；低分辨率 `MP < 1.6` 才上采样；干净页 no-op |
| 回放 fixture 落点 | 规则反例 `tests/fixtures/replay-*`；真实语料回放 `out/tmp/*`（不入库），bench `SONGS[*].replay` 增行由 Lead 在收口时决定是否入库 |

---

### Task I1：correction/route 离线 replay fixture 接口（ai-layer）

**Files:** `tools/bench_songs.py`（replay 目录接线，可选）、`tests/fixtures/replay-correction/**`（规则反例）、`tests/measure/test_correction_replay.py`（新）、`tests/measure/test_route_replay.py`（新）、`out/tmp/correction-replay/**`（真实语料回放，不入库）

- [x] 固化回放查找规则：`<replay_dir>/<callId>.resp.json`；correction callId 固定 `correction`、route callId 固定 `route`；content 优先顶层 `content`、回退 `raw.choices[0].message.content`；`usage` 写 `{}` 以零计费。
- [x] 规则反例集（fixture 目录）：R1 rest 正反例、R2 tie 正反例（含跨小节/onset 证据）、R3 越界、correction-2 mute 正反例（I2 后补）。
- [x] 真实语料回放：六兆年 m12/m45/m147 各一条 correction 回答（空回答 + m147 fret 各一份），验证端到端 adopted/rejected/清警与 `judgements.correction`，全程零计费。
- [x] 文档：`docs/detectors.md` 或 README 段落写清 fixture 命名/放置/零计费口径；不污染真实计费统计。
- 门：回放测试全绿；四曲离线 bench 不因 fixture 改变（除非显式启用回放目录）；`code_health` 0。
- Commit：`test(measure): correction/route 离线回放 fixture 接口`

### Task I2：X 头/mute 的 correction-2（ai-layer）

**Files:** `src/aiaomr/measure/correction.py`、`measure/prompts/correction.md`、`measure/prompt_registry.py`、`score/integrate.py`、`tests/measure/test_correction_prompt.py`、`tests/score/test_integrate.py`

- [x] schema 扩展：`field ∈ {duration,dots,rest,string,fret,tieFromPrevious,mute}`；`value` 对 `mute` 只接受 bool；prompt 前缀升 `correction-2`（字节稳定），登记 registry。
- [x] 采纳规则：`mute=True` 仅在**该音对应机器 TAB 块带 mute/X 标签证据**时允许，写 `fret=0`、`pitch=None`（dead note 口径，参考 `apply_machine_values`）；`mute=False` 仅允许原本已 mute 的 no-op；证据按 onset 配对，不用副本自证。
- [x] 明确**不接线 X 头检测**：m12/m45 的真值矛盾（页面 X vs 真值 fret2）仍不采纳；仅提供接口。
- [x] TDD：先红（mute 证据缺失拒绝、证据成立采纳、correction-1 回放不兼容需升版本）。
- 门：integrate/correction 相关测试全绿；全量 pytest；四曲离线指标不变；`code_health` 0。
- Commit：`feat(measure): correction-2 支持 mute 受限字段`

### Task I3：pre-locate 画像 + deskew/lowres 机械操作（symbol-read）

**Files:** `src/aiaomr/score/route.py`（PreProfile + 两个 opId）、`src/aiaomr/cli/preprocess.py`（新）、`cli/route.py`（pre-locate 决策）、`cli/run.py`（locate 前插预处理）、`tests/score/test_route.py`、`tests/score/test_preprocess.py`（新）

- [x] `PreProfile`：不依赖 `PageSet` 的画像（分辨率/倾斜/彩色比例/噪点/模糊），只用现有 CV 函数与 `PageProfile` 同口径。
- [x] opId：`normalize.deskew`（按画像 skew 旋转图，角度 = −skew，重算用 `principal_axis`/投影方差）、`normalize.lowres`（MP<1.6 时 LANCZOS 上采样到 1.6MP）；注册到 `OperationRegistry`，干净页不触发。
- [x] `cli/preprocess.py`：在 locate 前跑，只对需要纠正的页做变换，发 `preprocess.applied` 事件（page/op/角度/尺寸）；零成本、失败降级不阻断。
- [x] TDD：合成 tilt 2.5°/低分辨率页 → 预处理后 locate 能切出系统；干净四曲 → 不触发、像素不变。
- 门：四曲 16 artifact sha 全等（干净 no-op）；**tilt_2.5° 退化页 deskew 后 locate systems=7/21 小节（硬门）**；low_res_20％ 只要求 PreProfile 正确判 MP<1.6 并触发 `normalize.lowres`+`preprocess.applied`（20% 下采样已糊掉谱线，locate 仍 0 记为已知信息损失，不要求 systems>0；实测可定位下限 ≥3.1MP / ≤2.2MP 不可）；下游不劣；全量 pytest + `code_health` 0。
- Commit：`feat(route): pre-locate 画像与 deskew/lowres 机械操作`

### Task I4：delivery 置信度阈值接口（mech-read）

**Files:** `configs/default.toml`（`delivery.review_threshold`）、`src/aiaomr/kernel/config.py`（参数解析）、`cli/delivery.py`、`events/render.py`、`cli/run.py`/`control.py`（needsReview 透传）、`tests/test_events.py`、`tests/test_cli.py`

- [x] 参数：`delivery.review_threshold = 0.50`（0–1，默认 0.50，登记 spec §5.1）；只读不阻断。
- [x] `delivery.needsReview = confidence < review_threshold`；未交付时 `needsReview=true`，但**不改变** delivered/退出码（`--strict` 语义不变）。
- [x] human 渲染：成功行附加 `· 建议复检`（needsReview 时）；`run.finished.delivery` 增加 `reviewThreshold`/`needsReview` 字段，GUI 可只用字段不解析文本。
- [x] TDD：四曲 needsReview 实测（六兆年真审计 bar=1 时 true；ND/Клетка/老人与海 false）；`--strict` 审计失败仍 delivered=false/退出码 2。
- 门：全量 pytest；code_health 0；四曲 bench delivered/confidence 不回归。
- Commit：`feat(cli): delivery 置信度复检阈值接口`

### Task I5：规格/文档收口与最终验证（Lead）

**Files:** `docs/spec-v3.md`（§5.1、§7、§10.4、§4.2、§2.12）、`AGENTS.md`、`docs/detectors.md`、`docs/current-state.md`、`docs/superpowers/plans/README.md`、本计划执行记录

- [x] spec：correction-2 字段与证据、`mute` 语义、pre-locate 画像与两个 opId、`preprocess.applied` 事件、delivery `reviewThreshold/needsReview`、`configs/default.toml` 新参数；AGENTS 同步接口规则。
- [x] 最终验证：四曲干净 16 sha 全等；退化集 tilt/lowres 可定位；全量 pytest；code_health 0；确定性（两次冷跑产物一致）。
- [x] 更新 `current-state.md` 时间线、plans README、detectors.md（新判据/常量）。
- Commit：`docs(spec): 补齐回放/correction-2/pre-locate/delivery 阈值接口`

## 本计划不做的事

- 不做 X 头检测接线、不做通用透视/去噪/分割、不做手机照片/视频截图能力。
- 不改验收阈值、不按小节打补丁、不查真值纠错。
- 不引入新依赖/GPU；不把整页图/小图发给 AI。
- 不做真实 API key 的端到端回归（fixture 接口补齐后另行按需跑）。

## Execution Handoff

建议顺序：I1（回放接口，独立）→ I2（correction-2，依赖 I1 的 fixture 机制）→ I4（delivery 阈值，独立、快）→ I3（pre-locate，涉及 `cli/run.py`，最后避免与其他改动冲突）→ I5（Lead 收口）。每任务先写失败测试；报告文件清单、门命令输出、指标/调用数对照与偏差；Lead 复核后统一提交。

## 执行记录（2026-11-08）

| 任务 | 提交 | 结果 |
|---|---|---|
| I1 离线回放接口 | `7161473` | fixture 契约固化（`<replay_dir>/<callId>.resp.json`），11 correction + 2 route 场景、29 条回放测试；六兆年真实回放零计费（`CostGuard.charge` 未被调用）；四曲 16 artifact sha 不变 |
| I4 delivery 阈值 | `780e4a7` | `delivery.review_threshold=0.50`（config 0–1 校验）、`needsReview` 建议位；六兆年真审计 0.2926 → needsReview=true，`--strict` 仍 delivered=false/退出码 2；全量 1303 passed |
| I2 correction-2 | `236eb6f` | `mute` 受限字段（配对 TAB 块 mute/X 证据；`mute=True`→dead note）、prompt/schema 升 correction-2；机器值优先 overlay 语义两条测试锁住；全量 1292 passed（干净树） |
| I3 pre-locate | `e1b9290` | `score/preprofile.py` + `cli/preprocess.py` + `normalize.deskew/lowres`（不进读管线闭集）；tilt_2.5° 0→7 系统/21 小节；lowres 20% 触发但 locate 仍 0（已知信息损失，≥3.1MP/≤2.2MP 边界）；干净四曲 16 sha 全等；全量 1333 passed |
| I5 收口 | 本文档提交 | spec §2.13/§5.1/§7/§10.4/§10.7/§2.12、AGENTS、detectors、current-state、plans README 同步；docs 门 26 passed、`check_detector_docs` 一致 |

**最终验证（Lead）**：全量 pytest **1333 passed / 4 skipped / 1 xfailed**；`code_health` 0；四曲干净 16 artifact sha 对 I3 前基线 `TOTAL_DIFF=0`；四曲指标不回归（ND 352/352、Клетка 480/480、六兆年 812/816 + bars 161/162 + audit bar=1 + 读数调用 4、老人与海 111/111）。

**已知风险/后续**：① lowres 20% 的信息损失不可机械恢复（需改 locate 判据或采集要求，属新识别能力）；② `cli/route.py` 未承载 pre-locate 决策（放在 `score/preprofile.py::plan_preprocess` 纯函数 + `cli/preprocess.py`）；③ mute 目前只在调用方把机器 mute/X 标签证据传入时才可采纳（生产 CLI 暂未传 `machine_labels`，接口就绪）；④ correction-2 真实 key 端到端仍未跑（离线回放覆盖规则路径）。

## 后续记录（A–D，2026-11-08）

| 后续 | 提交 | 内容 |
|---|---|---|
| A 守卫扩展 | `2bfb427` | `tools/check_detector_docs.py` 扫到 `score/preprofile.py`（17 常量 `::名字`=值一致校验），+3 条测试；门 1337 passed |
| B mute 证据接通 | `731098a` | `cli/reread.py::_blocks_with_mute_evidence` 按块序合入 `machine_labels_by_measure` 的 mute/X 标签；四曲离线 16 artifact sha 全等 |
| C mute 离线端到端 | `4ff6d2f` | `i2_mute_evidence`/`i2_mute_no_evidence` fixture 入库；六兆年 m12 `adopted=1`、A4b 23→22、零计费；全量 1339 passed |
| D 真实 key 四曲 | （验证，无代码提交） | 四曲 exit 0、`delivered=true`；route 0 调用；骨架 1 调用/曲；六兆年 read 4、correction candidates=3/calls=1/adopted=0（真实模型返回空 corrections）；指标 ND 352/352、Клетка 480/480、六兆年 813/816 + bars 161/162 + audit bar=1、老人与海 111/111；delivery 0.80/0.97/0.2926（needsReview）/0.92；真实成本按 usage 复算 **¥0.0184**；`calls/`/日志无 key 泄漏；A2×7、A5×1 为非阻断新报警 |
| E 成本账本 | `e8b5739` | `CostGuard` 双账本（谷价/峰价）、`run.finished`/`metrics.json`/`metrics.summary` 上报 cny/cnyPer8/cnyActual（四位小数字符串）、block 路径 spentCny*；真实 ND 复跑 cny 0.0004 / cnyActual 0.0008 / cnyPer8 0.0000（舍入），stub 零计费 0.0000；全量 1343 passed、code_health 0 |

**D 实测发现（已由 E 补齐）**：`run.finished`/`metrics.json` 原先未暴露 `cny`/`cnyPer8`；E（`e8b5739`）已补成本账本（成功/中断/阻断路径 + `metrics.summary`），真实 ND 复跑验证 cny/cnyPer8/cnyActual 上报正常。
