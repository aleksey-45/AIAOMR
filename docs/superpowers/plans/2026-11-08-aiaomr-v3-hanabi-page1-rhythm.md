# AIAOMR v3 打上花火页 1 节奏修复计划（2026-11-08）

**Goal:** 在印刷号链把打上花火页 1 对齐到真值 51 小节之后，修掉剩余的**节奏读数**差异（m26/m28 的附点八分+十六分与 tie 链、静默连音），让该页 `bars_add_up` 与 alphaTab 审计 barErrors 达标，同时四曲零回归。**不按单曲打补丁**：判据必须是通用节奏/连音规则，并在非留出样本上验证。

**背景（已确认事实）：**
- 页 1 号链/IR 已修好：IR=51、printed 1..51、A7/A9=0；offline alignment 51/51、string_fret 86/88、bars 49/51；真实 key alignment 51/51、string_fret 83/88、bars 49/51。
- 剩余差异在 m26/m28：真值各 7 音（含 tie 链 `6 tie → 6 tieFromPrevious` 与 `2 tie → 2 tieFromPrevious`），IR 少音；tick 超/缺（offline 4560、真实 key 4800/3600）。
- 这两小节 A1 报警触发模型复核（2 次 read calls），真实 key 模型读数反而更差（m26 只 3 音），说明**不能靠模型复核兜底**，需要几何节奏/tie 修复或 AD-09 机器重建。

**约束：**
- 不改验收阈值、不按小节白名单、不查真值纠错；新判据必须先登 `docs/detectors.md`，样本门槛 ≥3 非留出真图（按刻印/页留出）。
- 四曲 16 artifact sha 必须全等（本批允许打上花火页 1 单独行为改变）。
- 报警不阻断；不得用模型输出直接补音符/猜时值。

## Task N1：m26/m28 根因诊断（symbol-read，只读）
- [x] 用 `打上花火#1.png` 重跑 locate/几何节奏/TAB 机器读，逐层输出 m26/m28 证据：五线谱符头/符干/横梁/附点/休止、tie 弧（R-21）、TAB 块（弦/品/tied）、几何 rhythm 的 `status/abstain/sumReason`、AD-09 是否触发/为何放弃。
- [x] 对照真值 dump（`out/tmp/m4_hanabi_truth.json`）与离线 IR（`out/tmp/m4-final/hanabi`）、真实 key IR（`out/tmp/realkey2/hanabi`），定位是几何 abstain、模型误读、tie 漏检还是 AD-09 重建条件不满足。
- [x] 产出：根因结论 + 最小通用修复方案（含反例风险）+ 需要的新判据/常量；只写 `out/tmp/`。
- 门：结论可复现（命令/脚本），不改产品代码。

## Task N2：节奏/连音修复（symbol-read，依赖 N1）
- [x] 按 N1 结论实现最小通用规则（候选：附点八分+十六分横梁组的 dots/时值、16 分 tie 弧检测、tie 后半静默补音、AD-09 machine rebuild 条件放宽）。
- [x] TDD：先写会失败的合成/真图用例；新判据登记 `docs/detectors.md`。
- 门：打上花火页 1 `bars_add_up` 51/51、审计 barErrors=0（或仅剩与真值/审计工具相关的已记录项）；四曲 16 sha 全等；全量 pytest + code_health 0。
- Commit：`fix(score): 附点八分/16 分与 tie 链的节奏读数（打上花火页 1）`

## Task N3：验收（ai-layer）
- [x] 打上花火页 1 离线 + 真实 key（独立 out-root）复跑：IR/printed 仍 51、A7/A9=0、`bars_add_up` 与审计、string_fret/pitch 对照 N2 前。
- [x] 四曲门（`m4_four_song_gate.py`）+ 全量 pytest + code_health。
- [x] 报告修复前后对照与剩余差异（如 m26/m28 仍有差，逐条原因）。

## Task N4：规格/文档收口（Lead）
- [x] spec/detectors/current-state/plans README 更新；记录偏差与剩余缺口；最终门。

## 不做
- 不做 class-5 视频帧（另立计划）；不改阈值；不用模型补音符；
- 不为打上花火单页加白名单/特判；若 N1 证明确实是模型读数问题且无通用几何解，则报告"不改代码，等 class-5/模型复读另立计划"。

## 执行记录（2026-11-08）

| 任务 | 提交 | 结果 |
|---|---|---|
| N1 根因诊断 | （只读，`out/tmp/n1/report.md`） | 根因闭环：display m10/m12「附点八分+16 分」的**短第二梁**宽/厚 1.91 < `BEAM_MIN_ASPECT_RATIO=2.0` 被拒 → 16 分读成八分 → 几何 overfilled → 模型复核更差；AD-09 三条条件均被卡（`is_confident`/模型音数/块数差静默 tie）。tie/附点/TAB 本身正常 |
| N2 修复 | `6598a26` | `beam_detect.py::hook_beams` 两遍法窄例外：只回收邻同一符干主梁、宽 ≤1.25 格、宽/厚 ≥1.50、厚度带、白缝 ≤0.30 格、斜率 ≤0.30 的短层；全局 2.0 不动；11 合成正负 + 花火真图门 + 画廊零回归；全量 1404 passed |
| N3 验收 | （验证，无代码） | 花火页1 离线：IR=51/printed 1..51/A7A9=0/multiRest 16/2/12、`read geometry calls=0 suspicious=0`、AD-09 suspects=[]、A1=[]、audit bar=0、bars 51/51、alignment/string_fret/pitch 51/51、88/88、88/88；**真实 key** 同样全绿，calls 仅 skeleton header、cny 0.0004/cnyActual 0.0009、confidence 0.82/needsReview=false、A8×18 不阻断；四曲 16/16 sha、全量 1404 passed、code_health 0 |
| N4 收口 | 本文档提交 | detectors R-16 已登（含样本缺口/回退条件）；current-state 时间线；plans README 状态 |

**偏差/后续**：
1. 层间白缝上限取实测 **0.30 格**（正样本 0.23–0.25；N1 建议的 0.12 会拒绝正样本），已写 detectors。
2. 样本门槛：正向非留出样本 **0**（门户页仅 2 处，按页留出不算；画廊 8 组 dotted8+16 是完整双梁已正确、四曲补丁零变化）→ 按 Lead 批准作为"既有判据过严的 bug 修复"例外接线，**回退条件已写入 detectors**。
3. **AD-09 未改**：beam 修好后几何 calls=0，无需 machine rebuild；"允许 `块数 == 非休止拍数 − 静默 tie 后半数`"列为后续项。
4. 页 2/3 与 class-5 视频不在本计划；页1 剩余仅 A8×18 字形 warning（不阻断）。
