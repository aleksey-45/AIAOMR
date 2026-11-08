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
- [ ] 用 `打上花火#1.png` 重跑 locate/几何节奏/TAB 机器读，逐层输出 m26/m28 证据：五线谱符头/符干/横梁/附点/休止、tie 弧（R-21）、TAB 块（弦/品/tied）、几何 rhythm 的 `status/abstain/sumReason`、AD-09 是否触发/为何放弃。
- [ ] 对照真值 dump（`out/tmp/m4_hanabi_truth.json`）与离线 IR（`out/tmp/m4-final/hanabi`）、真实 key IR（`out/tmp/realkey2/hanabi`），定位是几何 abstain、模型误读、tie 漏检还是 AD-09 重建条件不满足。
- [ ] 产出：根因结论 + 最小通用修复方案（含反例风险）+ 需要的新判据/常量；只写 `out/tmp/`。
- 门：结论可复现（命令/脚本），不改产品代码。

## Task N2：节奏/连音修复（symbol-read，依赖 N1）
- [ ] 按 N1 结论实现最小通用规则（候选：附点八分+十六分横梁组的 dots/时值、16 分 tie 弧检测、tie 后半静默补音、AD-09 machine rebuild 条件放宽）。
- [ ] TDD：先写会失败的合成/真图用例；新判据登记 `docs/detectors.md`。
- 门：打上花火页 1 `bars_add_up` 51/51、审计 barErrors=0（或仅剩与真值/审计工具相关的已记录项）；四曲 16 sha 全等；全量 pytest + code_health 0。
- Commit：`fix(score): 附点八分/16 分与 tie 链的节奏读数（打上花火页 1）`

## Task N3：验收（ai-layer）
- [ ] 打上花火页 1 离线 + 真实 key（独立 out-root）复跑：IR/printed 仍 51、A7/A9=0、`bars_add_up` 与审计、string_fret/pitch 对照 N2 前。
- [ ] 四曲门（`m4_four_song_gate.py`）+ 全量 pytest + code_health。
- [ ] 报告修复前后对照与剩余差异（如 m26/m28 仍有差，逐条原因）。

## Task N4：规格/文档收口（Lead）
- [ ] spec/detectors/current-state/plans README 更新；记录偏差与剩余缺口；最终门。

## 不做
- 不做 class-5 视频帧（另立计划）；不改阈值；不用模型补音符；
- 不为打上花火单页加白名单/特判；若 N1 证明确实是模型读数问题且无通用几何解，则报告"不改代码，等 class-5/模型复读另立计划"。
