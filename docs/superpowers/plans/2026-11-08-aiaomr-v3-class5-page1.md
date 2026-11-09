# AIAOMR v3 class-5 打上花火第一页专项计划（2026-11-08）

**Goal:** 让**视频截图（class 5）**的打上花火**第 1 页**（印刷 1–51，对应系统 1–4）走通并做对：UI 遮挡/小节线闭合、帧对齐去重、印刷号读取三项机械能力落地；验收用 `打上花火/truth.gp`（GPX，已核实与 corpus 真值全 107 小节 0 差异）的第一页。**先只保第 1 页**，整曲延后。

**基线（2026-11-08，guidance 系统带 sys01–04 当页）：** IR=51 小节，但 note 对 **78/88**、完全一致小节 **42/51**，差 m17/19/21/25/27/28/29/31；audit barErrors=5；`printed` 全空（M1 原因 `number_size_out_of_band` 62 / `number_off_staff` 48）；真实 key cny≈0.0164。clean page1（`打上花火#1.png`）为 51/51、88/88、bar=0，是同一份谱面的高质量参照。

**现状判断：** 视频帧是 2560×1600 的播放器截图（deg≈17，clean 导出 4960×7015）；几何在视频尺度下对**附点/连音/短梁**判读不稳，模型复核（hybrid 9–10 次）没有修好。class-5 目前走 model 兜底、不在 class-3 主链；本计划只新增 class-5 机械能力，不改 class-3 四曲行为。

## Global Constraints

- **不拿真值当输入**：truth.gp 只用于验收评分；prompt/管线不得读取 truth。
- **不做像素修补/生成式擦 UI**：UI 只允许掩白/框出为"无证据"；被不透明控件挡住的小节线只能从**可见谱表段**推断闭合，并留证据/报警，不猜音符。
- **class-3 四曲 16 artifact sha 必须全等**；class-5 改动只影响 class 5 / 新显式开关路径。
- **样本门槛**：新判据（UI 掩码阈值、小节线闭合、印刷号字号带）先用 class-5 帧做诊断，**仅第 1 页有真值**；其他帧只能做"与 clean page1 同谱面的系统 1–4"验证与四曲回归，样本不足处显式记录 + 回退条件。
- 模型只能 read/route/correction 既有入口；class-5 兜底仍受裁片/审计约束，不整页发模型。

## Task C1：class-5 输入画像 + UI 掩码 + 小节线闭合（symbol-read）

**Files:** `score/locate/class5.py`（新，或并入 `score/locate/staff/`）、`score/locate/page.py`、`cli/stage_locate.py`、`tests/score/locate/test_class5.py`、`docs/detectors.md`

- [x] 画像：从帧图检测 UI（色度/饱和度异常、不透明圆角控件、播放头竖线、水印）；产出 mask（只用于"无证据"，不改谱面像素）。
- [x] 小节线闭合：当小节线在谱表段可见、TAB 段被不透明控件遮挡时，允许以**谱表段竖线**闭合小节；一条竖线只闭合一次；证据写 judgements/suspicious，不猜。
- [x] 打印号/休止计数数字：放宽视频尺度字号带（deg 归一，允许 1.0–1.4 格），记录新增原因码；不得把 TAB 品数/速度数字收进来。
- [x] TDD：合成帧（UI 白块压 TAB、竖线可见）+ 真实帧 1 的 sys01–04 真图门；四曲 16 sha 不变。
- 门：page1 系统 1–4 的 `printed` 可读率 > 0 且链正确（1,17,...），UI 掩码不破坏 clean page1（class3 sha）。

## Task C2：帧对齐/去重/拼页（mech-read）

**Files:** `score/class5/align.py`（新）、`cli/stage_input.py` 或新 stage、`tests/score/test_class5_align.py`

- [x] 用**印刷号链 + 谱线互相关**求帧间重叠与顺序（禁止时间戳/手工常量）；输出系统带（page, system, printed_first, source frame）与去重后顺序。
- [x] 拼页：第 1 页 = sys1–4（帧 1 的 sys1–3 + 帧 2 的 sys4=45–51）；跨帧重复系统只保留一份；与 guidance 的 13 系统清单对照（允许 guidance 仅作验证，不作运行时输入）。
- [x] TDD：合成重叠帧（重叠 2 系统）+ 真实 4 帧；去重后系统数 13、第 1 页 24 display units → 展开 51 小节。
- 门：第 1 页系统带序列与 guidance 一致；四曲 class3 不受影响。

## Task C3：模型兜底对比实验（ai-layer，只读）

- [x] 用 page1 系统带（1x/2x/3x 放大）分别跑 model 读（class5 兜底路径/或临时脚本），与 truth.gp 第 1 页比 note 对；判断几何修复 vs 模型兜底哪条能把 page1 做到 ≥95% notes。
- [x] 记录 calls/cny/audit；只写 out/tmp，不改产品；报告结论。
- 门：报告可复现；不提前烧钱（先 1x，若明显差再 2x/3x）。

## Task C4：第 1 页端到端与验收（ai-layer/Lead）

- [x] 用 C1+C2 的机械能力 + 现有几何（必要时模型兜底）产出**页面级** class-5 第 1 页 IR/.gp5。
- [x] 对 truth.gp 第 1 页（51 小节）评测：alignment、string_fret、pitch、bars、audit barErrors；目标 **alignment 51/51、string_fret ≥ 86/88、audit barErrors ≤ 1**（"做对"的最低线；达不到就报差在哪，不改阈值）。
- [x] 四曲 class3 16 sha、全量 pytest、code_health 0；真实 key 成本/调用记录。
- 门：验收数字 + 失败小节逐条原因；只交付草稿并说明剩余差异。

## Task C5：收口（Lead）

- [x] spec §2.2/class-5 边界、§10 events、detectors 新判据、current-state、plans README、本计划执行记录；最终验证与提交。

## 不做

- 不做整曲（先第 1 页）；不生成式修补 UI；不把 truth 当输入；不改 class-3 判据阈值；不按单曲白名单。

## 执行记录（2026-11-09）

| 任务 | 提交 | 结果 |
|---|---|---|
| C1 UI/小节线/号链/短梁 | `262f99e` | `score/locate/class5.py` + video 号链（第 1 页 printed 24/24）+ deg≤24 短梁；class3 四曲门 PASS |
| C2 帧对齐/去重 | `7087768`（接线 `3b5f53f`） | `score/class5/align.py`：4 帧→13 系统、第 1 页 24 units、`class5-align.json`/事件；合成+真实测试 |
| C1b 几何优先/模型补块 | `437528b` | `score/read_merge.py`：page1 78→79/88 |
| C1c 视频尺度节奏 | `03daba5` | 符头补回/tie 符尾守卫；page1 82/88、bar=2 |
| C1d 裁片 deg/薄梁 | `3549354` | `fix_task_deg`（59.79→17）+ 3px 薄梁回收；page1 **87/88、bars 51/51、audit bar=0** |
| C4 验收 | （验证，无代码） | 真实 key 一次：alignment 51/51、string/pitch 87/88、barErrors=0、calls 22、cny 0.0213；四曲 16/16 sha、全量 1402 passed（干净树）、code_health 0 |
| C1e m19 修复 | `ccb8a9e` | 滑弦斜线剔除（`digit_scan.drop_slide_marks`）；第 1 页 note **88/88**、bars 51/51、audit=0；四曲 16/16 sha、全量 1436 passed |
| C5 收口 | 本文档提交 | spec §1.1/§5.2/§8/§10.4、AGENTS class-5 口径、detectors 对齐判据、current-state 时间线 |

**已知缺口/后续**：m19 已由 C1e 修复（斜线候选并入 `11` 导致整组丢块，现 88/88）；C2 alignment 的 `printed_first` 仍空（号链无可信号）；整曲（帧 2/3/4 合并）与其它 class-5 页面未做。**回退条件**见 detectors class-5 节。

