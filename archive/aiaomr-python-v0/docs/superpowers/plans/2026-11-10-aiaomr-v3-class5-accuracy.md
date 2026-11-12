# AIAOMR v3 class-5 打上花火正确率优化计划（2026-11-10）

**Goal:** 在不引入过拟合的前提下，降低打上花火 class-5 整曲 gp5 对用户手写 truth 的错误。基线（v1 交付）：
小节完全一致 100/107、拍和 103/107、调号 C# major（truth B major）；7 个差异小节 =
6 个模型整读兜底（31/55/58/87/92/105）+ 1 个几何时值切分（m57，truth 疑似笔误）。

## 过拟合约束（硬性）

- **truth 只用于评分**：不进管线、不做运行时输入；不按小节白名单/单曲特判；不根据 truth 反推阈值。
- 只做**机制修复**：每条新判据必须能回答"它修的是哪个通用失效模式"，并给出样本量与回退条件；
  样本不足处（本曲只有 1 页视频调号、1 个 m31 类样本）必须显式登记，不能靠调参凑分。
- 门控：class-5 改动按 `--class 5` / `deg≤24` 门控；class-3 四曲行为不变（指标对照 + gallery 回归）。
- m57 疑似 truth 笔误（TAB/画面为 3 个 (2,1) 音，truth 写成八分+四分），**不列入优化目标**，
  等用户复核后再决定。
- 评估同时报"修复点效果"与"整体指标"，并保留 v1 对照；不用 truth 挑 run、不挑模型返回。

## Task A：调号（class-5 视频尺度）

- 根因（已核实）：视频帧抗锯齿把 5 个升号粘成一个列 run（实测整组宽 5.06 格），
  `KEYSIG_RUN_MAX_W_DEG`=2.2 格把整组当超宽块丢弃 → CV abstain → 回退模型文本读，
  模型把 B major(5♯) 读成 C# major(7♯)，跨 run 还在 E/C# 漂。
- 修法：`read_key_signature(..., video_scale=True)` 仅 class-5 放宽区段宽度上限到
  `KEYSIG_VIDEO_RUN_MAX_W_DEG`=8.0 格，仍用竖笔配对/混类/还原号闸计数。
- 样本/测试：合成 5♯/7♯/5♭/还原号竖笔组；gallery 1♯/2♭（class-3）不变；真实视频页 1（1 页，5♯）。
- 回退：class-3 调号读数变化、或 class-5 视频调号误判 → 移除 `video_scale` 分支。

## Task B：m31 类 `rest_unknown` 整页二次读

- 根因（已核实）：几何池用系统带裁切读节奏，带内 `adaptive_cut`=185 vs 整页 184（差 1 灰度级），
  八分休止被分类成 unknown → 整小节弃权走模型兜底（拍和 5280）。
- 修法：class-5 `deg≤24` 的节奏补正里，对 `rest_unknown` 小节用**整页灰度**重读同一系统；
  仅当重读 `status=ok` 且拍和自洽才采纳，否则保留原读（不猜时值）。
- 样本/测试：合成"带读 unknown / 整页读 clean"用例；真实视频页 1 m31（1 小节）。
- 回退：class-3 任一读数变化、或出现"整页读覆盖带读反而更差"的留出样本 → 移除该分支。

## 验收

- v2 对 truth：小节完全一致、拍和、调号、事件级弦品/音高、连音；与 v1 逐项对照。
- 页 1（已验证真值）：alignment 51/51、string_fret/pitch 88/88 不降。
- class-3 四曲：离线基准指标与 `docs/current-state.md` 基线一致（ND 102/102、Клетка 65/65、
  老人与海验证段 111/111、六兆年 811/816/160/162/bar=2 为本工作区 replay 基线）。
- 全量 pytest、ruff、code_health、check_detector_docs；真实 key 复跑一次，记录成本。

## 执行记录（2026-11-10）

| 任务 | 提交 | 结果 |
|---|---|---|
| A 调号（视频尺度） | `73f6f30` | `skeleton_printed.py::read_key_signature(..., video_scale)` + `skeleton_cv.py` 按 `--class 5` 传入 + `skeleton_const.py::KEYSIG_VIDEO_RUN_MAX_W_DEG`=8.0（`SKELETON_CACHE_VERSION` 1→2）；真实视频页 1 CV 读 **BMajor(5)**（修前模型 C#Major）；合成 5♯/7♯/5♭/还原号用例；gallery 1♯/2♭ 与四曲回归不变 |
| B m31 整页二次读 | `6d92778` | `rhythm_second_opinion.py::refine_rhythms_with_tab_onsets` 对 `rest_unknown` 小节用整页灰度重读同一系统（仅干净+拍和自洽才采纳）；`rest_unknown` 用例（带读 unknown/整页 clean、整页不干净不采纳）；rhythm cache 版本 6→7；回放 run 的 fallback 去掉 display15、审计 barErrors 4→3 |
| 验收（对用户 truth，受控回放） | 同上 | 小节完全一致 **100→101/107**、拍和 **103→104/107**、事件级弦品 299/300、发声音 246/246；调号 C#→**B major**；页 1 51/51 + 88/88 不变；真实 key 两次 run 小节完全一致均 101/107（弦品 297/298/300、barErrors 2/3、调号均正确） |
| 回归/门禁 | 无代码 | 全量 pytest **606 passed / 31 skipped**；ruff、code_health、check_detector_docs 全 0；class-3 四曲离线基准与 `current-state` 基线一致（ND 102/102、Клетка 65/65、老人与海 111/111、六兆年 811/816、bars 160/162、bar=2）；页 1 指标不降 |

**偏差与未决**：残留拍结构 55/57/58/87/92/105（5 个模型兜底 + m57 truth 疑似笔误）、音符 57/87；
未复活已删除的 A1 复读编排（记录 6 次 run 的模型变体，无"拍和 + 音数一致"的可采纳候选，收益证据不足）；
交付 v2 用 v1 模型读数回放（受控对照），真实 key 生产方差在交付 README 中单列。

## 不做

- 不为 m55/m58/m87/m92/m105 的模型兜底读数按 truth 调参/加白名单；
- 不改 m57 的读法去迎合疑似笔误的 truth；
- 不复活已删除的 A1 复读编排（如后续要做，另立计划并先证明模型 reread 的采纳不变量收益）；
- 不改 class-3 判据阈值与验收阈值。
