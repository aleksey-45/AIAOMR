# 审计 03：乐理语义、结构打分、验算与装配（旧 Python v0）

> 对象：`archive/aiaomr-python-v0`（根 README.md:3 确认旧版已整体归档）的语义/裁决层。
> 方法：**只读静态审计**。逐文件读代码 + 文档 + 测试清单；**未运行 pytest、未跑端到端、未改任何旧文件**。
> 行号均为归档树内 `file:line`；"物理行"按 `Get-Content` 口径（与 `tools/code_health.py` 一致），
> 非空行口径少 10–25%（见 `docs/structure-review.md:7`）。数字凡未复算者标"文档口径"。

## 0. 结论先行

1. **语义链是通的但存在"半个音高"**：符头→书写音高→发声音高（`score/staff/pitch.py`）与符号→时值
   （`score/staff/duration.py`）都已实现并在读链里跑；但**几何音高只作 A2 对账证据**，IR 的
   `Note.pitch` 是 TAB 弦品算出来的（`score/tab/apply.py:69-78`），`pitchClaim` 来自模型 → M-03。
2. **不变量只实现了一半**：A1–A5、A7、A8、A8b、A9 有代码；**A6/A10/A11/A12 在整个 `src/` 没有
   规则字面量**（grep 只命中 `assemble/assemble.py:36,38` 的 A7/A9）；A4 实现恒真、A2 无边界
   保护、A7 缺"与小节框数对账"（§4）。
3. **结构打分"图是仪器、分是裁决"**：候选图/关系边只写事件与 `judgements.relations`，
   `decision` 恒 `None`（`structure/graph.py:3-6`）；真正影响读数的只有 `read_merge` 的硬约束 +
   锚定 + 结构分（class-5 only）。关系指标 harness（`score/metrics/`，900 行）只被
   `tools/relation_metrics.py:26` 调用，产品内没有闭环。
4. **结构分自身的边际效果没有被消融证明**：文档只给端到端数字（雨爱 coverage 0.566→0.8434、
   GT 28/28/0；花火 beatLevel 106/107），没有"去掉结构分"的对照；`appearance_score` 两条入口恒 0、
   `W_RIFF=0` 且 `riff_deviation`/`group_durations` 无调用——三处死代码。
5. **装配只做"展开+编号"**：多小节休止展开、printed 优先/累加兜底、A7/A9 记录都实现了；
   反复/ending/jump/section **既不展开也不记录**（`Structure()` 永远为空，`assemble.py:186`）。
6. **纠错层设计是本次最值得保留的部分**：机器事实表不含首读音符（盲读独立性）、按小节整组
   all-or-nothing、证据对"原始读"计算、后置机器不变量（`integrate_apply.py:185-294`）；
   缺陷是改 `string/fret` 不重算派生 `pitch`，依赖后序机器值覆盖兜底（M-04）。
7. **精度数字口径混杂**：51/51、73/73、102/102、127/127、88/88 全部来自"单曲/单页/单排版"；
   73/73 同时被用于"逐拍"和"TAB 非空小节"两个不同分母（M-14）。不能直接当 C++ 回归门。
8. **文档漂移集中在"接线状态"**（§9）：`staff-pitch.md`/`staff-rhythm.md` 说"未接线"、
   `current-state.md` 同文件两处互相矛盾、`§10` 说 A7/A9 未实现——都与代码不符。

## 1. 范围、口径与体量

审计范围（含接线观察点 `read_merge.py`，共 36 个文件 **6810 物理行**）：

| 目录/文件 | 物理行 | 职责 |
|---|---|---|
| `score/staff/`（7 文件） | 1018 | 语义链：`pitch.py` 步数→音高、`read.py` 符头→小节→发声音高、`duration.py` 类别→时值、`rhythm.py` 逐拍组装、`rhythm_types.py` 本地数据类 |
| `score/structure/`（14 文件） | 2838 | 候选→关系边→符号图→结构分/候选裁决；`beam_groups` 组级梁层；`symbol_evidence` 证据图适配 |
| `score/verify/`（6 文件） | 940 | A1–A8b 纯函数校验、TAB onset 对账（R-20）、A2 音高对账、复读候选 |
| `score/assemble/`（2 文件） | 190 | 多小节休止展开、编号对账、IR 组装 |
| `score/skeleton/`（2 文件） | 183 | 骨架兜底/继承、结构条→`multiRest` 映射（模型访问在 L2） |
| `score/geometry_measures.py` | 356 | 几何节奏 + TAB 块 → `MeasureRead`；可疑小节 |
| `score/rhythm_second_opinion.py` | 387 | A1 第二意见；几何节奏 ± 机器值重建；class-5 双 cut 共识 |
| `score/finalize_notes.py` | 140 | 去重 / unreadable 隔离 / 全曲 tie 链与双向校验 |
| `score/integrate.py` + `integrate_apply.py` | 138+294 | 机器事实表 + AI 纠错采纳（机器不变量） |
| `score/read_merge.py`（接线点） | 326 | class-5 合并：硬约束过滤 + 有序候选 + 结构分裁决 |

上下文：整个 `score/` 115 个文件 **21666 物理行**（非空 18933，"约 1.9 万行"取后者）。
范围外但强相关：`score/metrics/` 900 行（关系指标 harness，off-product）、`score/tab/apply.py`
（机器值覆盖，接在 verify 末尾）、`cli/stage_read.py`/`stage_verify.py`（接线点）。

测试（只读文件名与用例名计数，未运行）：本范围相关 20 个测试文件 **164 个 `test_*` 函数**，
其中 `test_rhythm_parse.py` 30、`test_relation_metrics.py` 18、`test_staff_pitch.py` 14、
`test_staff_rhythm.py` 12、`test_integrate.py` 10、`test_structure_*` 38。

## 2. 音符证据链

| 环节 | 负责模块（file:line） | 产物/去向 | 已接主链？ | 备注 |
|---|---|---|---|---|
| 符头候选 | `locate/staff/heads.py`；`staff/read.py:160` | `NoteHead`（x/y/filled/score） | 是（音高与节奏两处各跑一遍） | 模板 NCC，检测器不给 margin（`structure/convert.py:68-78`） |
| 书写音高 | `staff/pitch.py:110-138`、`staff/read.py:176-211` | `StaffNote.step/pitch`（本地 dataclass） | 几何链内部是，**不进 IR** | 低音谱号最下线=G2；0.25 半格容差外 abstain |
| 调号/临时记号 | `staff/pitch.py:71-94`、`staff/read.py:96-130,181-208` | `written` 修正；同小节延续 `carry` | 同上 | 认不出调名/记号 → `None`（abstain，不猜） |
| 发声音高 | `staff/pitch.py:141-143`；`read.py:203,211` | `sounding = written + clefTranspose` | **只作 A2 证据**（`verify/pitch_evidence.py:38-75` → `stage_verify.py:135`） | IR `Note.pitch` 实际由 TAB 算（`tab/apply.py:69-78`） |
| 符号类别→时值 | `staff/duration.py:8-28`；`staff/rhythm.py:166-213` | `RhythmNote.duration` | 是 | 实/空心+干+梁层+钩查表；`beams and flags` 冲突 → abstain |
| 休止字形→时值 | `staff/rhythm.py:273-279,353-372` | `RhythmBeat(rest=True)` | 是 | `bar` 类不产拍，单独记多小节休止 |
| 逐拍组装 | `staff/rhythm.py:303-399` | `MeasureRhythm{beats,status,sumMatches,sumReason}` | 是（RD-14 几何主判据；AD-09 第二意见） | `status` 与拍和分开；只记不判错、不补 |
| 连音线 | `locate/staff/ties.py` → `rhythm.py:101` `tied_heads` → `geometry_measures.py:280-282,298-320` → `finalize_notes.py:67-122` | `tie`/`tieFromPrevious` 双向链 | 是 | 三处实现：读链标记、静默后半复制、全曲重链；口径需对齐（M-10） |
| TAB onset 对账 | `verify/onset_anchor.py:27-39,86,149,352`；`geometry_measures.py:323-356` | onset 聚类/偏移标定/缺口补扫/逐拍配对 | 是 | 容差 `BLOCK_BEAT_DX_DEG=0.9` 格；未配 = 可疑，不猜 |
| 音高对账（谱面 vs TAB） | `verify/pitch_evidence.py:20-75` | `judgements.staffPitch` | 是（只读、只 A2 小节） | 不写 IR、不发报警、不阻断；无 A2 则零 CV 开销 |
| 结构候选图 | `structure/extract.py:84-124`、`convert.py`、`pages.py:35-60` | `SymbolGraph`（节点/边/梁组） | class-5 only（`stage_read.py:121-139,352`） | class-3 立即返回 None，字节不变 |
| 装配 | `assemble/assemble.py:112-189` | IR（index/printed/measures） | 是 | 多小节休止展开 + 编号对账 |

## 3. 乐理语义逐环节

### 3.1 符头 → 书写音高 → 发声音高

- 步数换算只看谱线几何：`step_of` 取相邻谱线中位间距的一半为一步，最下线为 0，偏差
  >0.25 半格返回 `None`（`staff/pitch.py:110-120`）。低音谱号最下线 = G2，向上跨 C 时八度进位
  （`pitch.py:123-131`）。
- 调号支持 15 大调 + 15 小调（小调走关系大调），未知调名返回 `None`，调用方必须 abstain
  （`pitch.py:71-94`；`read.py:189-192`）。
- 临时记号：字形分类在 `locate/staff/accidentals.py`，配对在 `read.py:96-130`（y 差 ≤0.45 格、
  左侧 0.05–1.55 格带、一 mark 只配一头）；`sharp +1 / flat −1 / natural 抵消调号`，同小节
  同音名同八度延续用 `carry[(measure,letter,octave)]`，换小节自然清空（`read.py:170-208`）。
  认不出 → `accidental_unrecognized` 且 `pitch=None`（`read.py:181-184`）——符合"判不准就 abstain"。
- **发声音高只到这里为止**：`sounding_of_step = written + clefTranspose`（`pitch.py:141-143`；
  GP 贝斯惯例 −12，`skeleton/read.py:37`）。该值被 A2 证据消费，但没有写进 IR：IR `Note.pitch`
  由 TAB 机器值 `tuning[string-1] + fret` 计算（`tab/apply.py:69-78`）。所以"谱面说 A、TAB 说 B"
  时 IR 采信 TAB；A2 只在模型自报 `pitchClaim` 与 TAB 不和的少数小节才触发几何音高（M-01）。

### 3.2 符号类别 → 时值

- 纯查表：`filled=False` → `whole`（无干）/`half`（有干）；`filled=True` 且无干 → `None`；
  `beams+flags` ∈ 0..3 → quarter/eighth/16th/32nd，否则 `None`（`staff/duration.py:8-28`）。
- 证据来源：干（R-15）、梁（R-16 入射层数或 class-5 组级层数）、钩（R-17）、附点（R-18）。
  共享符干的每个头映射到同一根干（`rhythm.py:157-163`）；class-5 的组级梁层冲突
  → `duration=None` + `beam_group_conflict`（`rhythm.py:189-195`）。
- 休止：`rect_sits→half`、`rect_hangs→whole`、`squiggle→quarter`、`hook+n` 映射；
  `bar` 单独进多小节休止（`rhythm.py:55-57,273-279,353-372`）。
- **不做的事**：不按横向间距推时值、不用拍和反推时值、不补休止（`_measure_sum` 只返回
  complete/underfilled/overfilled，`rhythm.py:282-300`）。三连音/双声部无样本，文档已标缺口
  （`docs/staff-rhythm.md:150-158`）。

### 3.3 逐拍组装与拍和

`read_system_rhythm` 先跑一遍检测器链（休止先出→符头→干→梁→钩→附点），再把符头和休止按 x
排序成 `RhythmBeat`（`rhythm.py:327-398`）。`status` 只表示符号判没判出；拍和另用
`sumMatches/sumReason`，`quality_of` 派生 `is_confident`（`rhythm_types.py:127-165`）——
这是第二意见采纳条件的唯一出处（`rhythm_second_opinion.py:351`），避免了"多处手写字段组合"。

### 3.4 连音线

三层：① 几何 tie 弧检测 `find_ties` 产出 `tied_heads`（`rhythm.py:101`）；② 组装时
`Beat.tie`；③ `geometry_measures.build_reads` 给 `tieFromPrevious`，TAB 没有数字的连音后半
复制上一拍同弦同品并清空起音技巧（`geometry_measures.py:298-320`）；④ `finalize_notes`
全曲重链 + 双向校验，断链写 `tieBroken`（`finalize_notes.py:67-122`）。
注意语义：`tie` 表示"该音向后连"，`tieFromPrevious` 表示"该音是后半"，两字段必须成对；
`finalize_notes` 对配不上的目标端清标志并记原因，不猜（`finalize_notes.py:100-121`）。

### 3.5 TAB onset 对账（R-20）

- `onset_anchor.py`：非 tied 块按 x 聚类成攻击 onset（`_ONSET_CLUSTER_DX_DEG=0.35`）、
  用中位 Δx 标定系统偏移（`calibrate_offset`）、逐拍配对（`_ONSET_MATCH_DX_DEG=0.9`）、
  缺口用窄 x 窗口二次扫描补符头（`recover_missing_heads`，`onset_anchor.py:352`）。
- `geometry_measures._pair_onsets_to_beats` 再做"先估系统偏置、再顺序配对"，非连音拍缺
  onset = 未配 → `ONSET_BEAT_MISMATCH` 可疑（`geometry_measures.py:323-356`）。
- **重要口径**：TAB 攻击数不是 raw 块数——括号连音块 `(tied)` 不算攻击、同 x 多弦算一个
  onset（`read_merge.py:143-169` 用真实反例注释：花火 display5 4 块/3 攻击、雨爱 82/84 1 块/0 攻击）。

### 3.6 三种"音高"的固定关系

| 名字 | 来源 | 用途 | 是否可写 IR |
|---|---|---|---|
| `Note.pitch` | TAB 弦+品+调弦（`tab/apply.py:69-78`）；几何路径也走同一公式 | GP5 发声音高、审计 | 是 |
| `Note.pitchClaim` | 模型从五线谱读的 MIDI | A2 对账 | 是（但仅作声明） |
| `StaffNote.pitch`（本地） | 谱线几何+调号+临时记号（`staff/read.py:176-211`） | A2 的独立证据 | **否**（`pitch_evidence.py` 只读） |

## 4. 不变量 A1–A12 逐条

口径来自 `spec-v3.md:915-930`（"验算层必须全部检查"）。"失败动作"以代码实际行为为准。

| ID | 检查文件 | 已实现？ | 失败动作 | 备注 |
|---|---|---|---|---|
| A1 拍和 | `verify/invariants.py:78-101` | 是 | 报警（`Alarm("A1")`） | 跳 unreadable 与全休止；生效拍号取"≤本小节的最后一条事件" |
| A2 pitchClaim | `invariants.py:104-121` | 是 | 报警 | `tuning[string-1]` **无边界保护**；`Note.string` 无 ge/le（`kernel/ir.py:97`）→ 异常弦号 IndexError |
| A3 范围 | `invariants.py:124-138` | 是 | 报警 | 但 A2 先跑，A3 兜不住 A2 的越界崩溃 |
| A4 数字 ≤ 音头 | `invariants.py:154-163` | **形式实现、恒真** | 报警（永不触发） | `digits = 有 digit 的音数 ≤ len(notes) = heads`，由数据结构保证 |
| A4b 数字绑定 | `invariants.py:148-153` | 是 | 报警 | 没 digit 又不是 tie 后半 → A4b；这是真正抓漏读/多读的规则 |
| A5 调弦反解 | `invariants.py:166-180` | 部分 | 报警 measure=0 | 众数且样本 ≥3 才报；不按小节定位 |
| A6 tie 两端音高 | 无 alarm；`finalize_notes.py:93-122` 断链 | **部分** | 断 tie + `finalize.tieBroken` 事件 | 不是 A6 报警，不进报警清单 |
| A7 印刷号链 | `assemble/assemble.py:52-90`（`_RULE_PRINTED`） | 部分 | 写 `IR.judgements`（不阻断） | 只做链/累加/号差；**缺"与小节框数对账"** |
| A8 字形标签 | `verify/digit_check.py:79-103` | 是 | 报警 | 比较对象是模型 `digit.value`（字符串），不是 spec 写的 `fret`；块字形数≠digit 长度时跳过 |
| A8b 块数 vs 音数 | `digit_check.py:117-173` | 是 | 报警 | 连音后半缺块不算漏读 |
| A9 多小节休止 | `assemble.py:62-89`（`_RULE_MULTIREST`） | 部分 | 写 `IR.judgements` | count≤0 报；与前后号差在"下一个 printed 出现时"校验 → **曲末最后一段永远不校验** |
| A10 模型未标 unreadable | 无 | **未实现** | — | 只在 `finalize_notes.quarantine_unreadable` 记录失败小节，无 A10 报警 |
| A11 换拍号聚类 | 无 | **未实现** | — | 无 ≥3 小节聚类逻辑 |
| A12 换调号聚类 | 无 | **未实现** | — | 同上 |

补充：报警一律 `Alarm{rule,measure,claimed,expected,evidence}`（`invariants.py:24-41`），
`check_all` 不抛异常、不阻断（`invariants.py:183-209`）。但 A2 的越界是**未捕获异常**，
会从 verify 阶段冒出去——与"报警不阻断"不一致（M-02）。

## 5. 结构打分：候选图 → 关系 → 评分

### 5.1 数据层与构建链

1. **候选**（`structure/candidates.py:15-34`）：节点 kind 闭集 11 类、边类型闭集 9 类、
   图层状态 `support/negative/neutral`、决策态 `accepted/abstained/conflict` 分开定义；
   `score` 0..1 是排序分，"不是概率"写进文档（`candidates.py:1-7`）。
2. **转换/提取**（`convert.py`/`extract.py`）：按 read 链同样顺序跑检测器（休止先出→头→干→梁→
   钩→tie→附点），检测器给不出的项写 `None` 并记 `UNAVAILABLE`（`convert.py:39-50`），不伪造。
3. **关系边**（`relations.py:52-307`）：head-stem、stem-beam、beam-group、flag-stem、tab-note、
   rest-tab、dot-attach、tie、chord-member 各一个纯函数；分数=归一化特征的积/比，复用检测器已
   登记常量（`STEM_ATTACH_*`、`BEAM_ATTACH_TOL_DEG`、`BLOCK_BEAT_DX_DEG`），未引入魔数。
4. **图**（`graph.py:182-210`）：每系统 800 节点/1600 边上限，超限截断并记
   `truncated_nodes/edges`；节点/边按显式排序键输出，测试锁确定性
   （`test_structure_graph.py::test_graph_is_deterministic_under_candidate_order`）。
5. **梁组**（`beam_groups.py:195-235`）：共享符干组 + 平行兄弟组合并（overlap≥0.5、
   中心 y 差 0.5–2.0 格）+ 端点覆盖补偿 0.45 格 + 互补覆盖规则 → `uniform/legal_mixture/conflict`；
   conflict 组符干层数 `None`（读链 abstain）。
6. **结构分/候选裁决**（`structural_score.py` + `rhythm_parse.py`）：见 5.3。

### 5.2 接线状态（这是本次最重要的"证据 vs 产品"分界）

| 能力 | 入口 | class-3 | class-5 | 是否影响 IR |
|---|---|---|---|---|
| 符号图 + 关系边 | `cli/stage_read.py:121-139,352` | 不构建（立即 None） | 构建，发 `read.relations` 计数 | **否**（只写事件 + verify 写 `judgements.relations`） |
| 关系 GT 指标 | `tools/relation_metrics.py:26` → `score/metrics/` | — | 离线工具 | 否（产品内无调用） |
| 组级梁层 | `staff/rhythm.py:86-90`（`group_beam_layers=True`） | 不接线 | 接（`video_scale` 门控） | **是**（冲突→duration None→abstain） |
| 硬约束 + 结构分裁决 | `read_merge.py:247-263,283-298` | 不接线（走 `merge_suspicious`） | 接（hybrid/model 两路径） | **是**（决定 accept/abstain） |
| 证据图审核位 | `symbol_evidence.py:265-315` | 不接线 | 接（只加 `read.evidence`/`judgements.readEvidence`） | **否**（`stage_read.py:203-209,367`） |
| 关系边决策 | 字段 `decision` | — | 恒 `None` | 否 |

### 5.3 打分口径与阈值

- 排序键：`rank_key = (硬约束全过, 锚定状态, -结构分, -外观分, 候选 id)`（`structural_score.py:372-380`）。
  锚定状态：TAB 攻击数可验证=0 / 无信息=1 / 失败=2（`anchor_rank`，`:166-172`）；硬约束失败
  （含 `unanchored_head` 单候选也 veto，`:152-163`）直接淘汰。
- 结构分 = 加权平均：`W_DIGIT_FRET=1.0`（digit↔fret 一致率）、`W_BEAM_LAYERS=1.0`（beam 层/钩数
  token↔时值）、`W_ONSET_SPACING=0.5`（相邻 attack 的 px/tick 比值稳定性）、`W_RIFF=0.0`
  （只读）；无证据的分量不参与加权，全无证据返回 `None`（`structural_score.py:31-40,284-309`）。
- 决策：`STRUCT_MARGIN=0.10`（同源 top1−top2 < margin → `ambiguous_candidates` abstain）、
  `MAX_CANDIDATES=4`（截断）、跨源平局走"几何主判"（`rhythm_parse.py:293-331`）。
- 语义硬约束闭集 7 码：`sum_mismatch/duration_unknown/empty_beat/rest_with_notes/
  tab_onset_mismatch/tie_broken/unanchored_head`（`rhythm_parse.py:41-55`）；abstain 原因闭集
  2 码：`no_valid_candidate/ambiguous_candidates`（`:52-55`）。
- 阈值归属问题：以上常量只出现在代码与**尚未并入 spec-v3 的草案**（`spec-structural-scoring.md`
  §6A:344-352）；`docs/detectors.md` 只登记了 `T_MATCH`、`BEAM_GROUP_*`（`:478,486`），
  没有 `W_*`/`STRUCT_MARGIN`/`MAX_CANDIDATES`/`ONSET_SPACING_RATIO_TOL` → 违反同规范 §4.1
  "代码常量需在 detectors.md 登记；无登记不得上线"（M-06）。

### 5.4 复杂度与真实效果

- 复杂度：structure 包 2838 行 + `read_merge` 326 行 + metrics 900 行 ≈ 4k 行，服务的决策只有
  class-5 一类输入；同一份"音符"在 `MeasureRead`/`ParsedBeat`/`ParsedNote`/`Candidate`/dict facts
  五种表示间来回转换。
- 已证效果（文档口径，未复跑）：雨爱 P3a 后 `barErrors 37→0`、notes 421→224、coverage 0.566；
  P3b-lite 后 notes 224→380、coverage **0.8434**、GT **28/28/0**；花火 page1 **51/51+88/88**、
  full **303/303**、audit 0/0、beatLevel **106/107**；class-3 四曲 16 artifact sha 不变
  （`docs/superpowers/plans/2026-11-11-aiaomr-v3-structural-rhythm.md:457-464,480`；
  `current-state.md:512`）。
- 未见效果：① 结构分项的边际贡献没有消融（硬约束/锚定 veto 与结构分混在一个 rank_key）；
  ② `appearance_score` 恒 0（`read_merge.py:289`；`parse_contexts` 不设置），tie-break 实际不生效；
  ③ `W_RIFF=0`、`riff_deviation`（`structural_score.py:312`）、`group_durations`
  （`beam_groups.py:238`）无调用；④ 关系图 `decision` 恒 None，图只是仪器。

## 6. 终裁与纠错

### 6.1 `finalize_notes`（全曲只跑一次）

顺序固定：`dedupe_beat_notes`（同拍同弦去重）→ `quarantine_unreadable`（模型失败且几何有空拍
→ 整小节 unreadable）→ `_link_and_validate`（多小节休止段跳过）→ `FinalizeReport`
（`finalize_notes.py:125-140`）。`link_ties` 是读数阶段的旧入口（`geometry_measures.py:294`），
`_link_and_validate` 才是权威版本；两者对"配不上"的处理不同（前者保留，后者清标志并记原因），
C++ 应合并成一份（M-10）。调用点在所有覆盖之后（`stage_verify.py:172-183`），先发
`read.duplicates`/`finalize.tieBroken` 事件再进装配——纯函数 + 事件外置，这个分层值得保留。

### 6.2 `integrate` / `integrate_apply`

- 机器事实表 `build_correction_facts` 只含：全局调弦/弦数/品数/移调/拍号、逐小节
  `expectedTicks`/`unreadable`/几何逐拍/ TAB 块（含机器标签）/报警；**明确不含首读音符**
  （`integrate.py:1-5,78-124`；测试 `test_integrate.py::test_build_facts_never_contains_first_read_notes`）。
- 采纳是**按小节整组 all-or-nothing**：任一字段被拒 → 整组拒绝、原读保留
  （`integrate_apply.py:281-292`）；`working_before` 是"本批开始前的原始读"，
  同批先采纳的修正不能给后面的 tie 当证据（`:269-270`）。
- 后置机器不变量（`:185-213`）：rest/notes 互斥；只有 `rhythm` 被碰过才校验 tick 和；
  只有 `tabs` 被碰过才校验块↔音配对与同弦。tie 要求"配对块 tied 或 A4b 合法解"且
  "前一拍/上一小节末有同弦同品源"（`:157-182`）；mute 要求配对块 mute/X 证据，清除只允许
  原本已闷音的 no-op（`:130-154`）。
- 与 AI 的关系：**AI 只能改字段值，不能改证据**；证据一律对原始读计算（`:225-230`），
  机器值覆盖在纠错之后（`stage_verify.py:133` → `:171`），所以非弃权块以机器值为准
  （AGENTS AI 权限边界）。这是"AI 与机器不变量互相约束"的落地方式，**建议整体照搬到 C++**。

### 6.3 已知缺口

改 `string/fret` 后不重算 `pitch`/`pitchClaim`（`integrate_apply.py:112-127`）；若该块机器标签
abstain，后序 `apply_machine_values` 不会覆盖（`tab/apply.py:102-106`：`match is None` 只处理
tie），于是 IR 里 `fret` 与 `pitch` 可能不一致，只在写后 audit 暴露（默认非阻断）。C++ 应把
pitch 做成 `fret+string+tuning` 的派生值而非可独立写入字段（M-04）。

## 7. 装配

- **多小节休止展开**：`count = max(1, int(read.multiRest))`，展开为 N 个 `Measure(rest=True,
  beats=[])`，首条带 `multiRest=count`、其余 1，`printed=printed+offset`
  （`assemble.py:126-143`）；`index` 始终连续 1..N。多小节段没进任务时由 read 阶段补读
  （`stage_read.py:180-189`）。
- **编号**：`printed` 优先、缺号用 `last_printed+1` 兜底（`assemble.py:145-148`）；`check_numbering`
  对 printed 链做"递增/重复/跳变"判定（A7）与"多小节休止段条数 = 前后号差"判定（A9），
  只产出 `IR.judgements`、不阻断（`:52-109`）；`timeSignatures` 从 box 域映射到 IR 小节号
  （`:161-167`，多小节休止展开后两者不等）。
- **反复/ending/jump/section**：IR 有 `Structure{repeats,endings,jumps,sections}` 字段
  （`kernel/ir.py:126-151`），但 `assemble` 只传 `structure or Structure()`
  （`assemble.py:186`），`src/` 内无任何 `Repeat(/Ending(/Jump(/Section(` 构造 → **既不展开
  也不记录**，与 spec AS-02"只记录不展开"不符（M-11）。
- **abstain 与报警传播**：class-5 parse abstain 写成 `MeasureRead(index, beats=[], unreadable=True)`
  （`read_merge.py:315-316`），装配成 `rest=True` 空小节（`assemble.py:151-158`），不产生
  per-measure judgement；只在 `read.parse` 事件与 `judgements.readParse` 里留计数/原因
  （`read_merge.py:199-213`）。报警不阻断、真正阻断只有
  图片不可用/预算/自检失败——与 AGENTS 红线一致，但"abstain 不可被下游区分于真实休止"
  （都是 `Measure.rest=True`）是 IR 语义缺口（M-09）。

## 8. 测试与精度数字

### 8.1 数字来源与分母（文档口径，未复算）

| 数字 | 含义 | 出处 | 分母 | 样本范围 |
|---|---|---|---|---|
| **51/51** | ND p1 发声音高召回 | `docs/staff-pitch.md:60-66`；`docs/current-state.md:18,196` | 51 个真值音符 | NIGHT DANCER 第 1 页系统 1–5，仅此一页 |
| **15/15** | 盒音高全对 | `staff-pitch.md:62` | 15 个盒 | 同上；2 个纯休止盒判出 0 音 |
| **51/51**（部件×4） | 符干/横梁/符尾/附点 各 | `docs/staff-rhythm.md:57-60` | 每项 51 | 同上 |
| **73/73** | p1 逐拍正确率/覆盖率 | `staff-rhythm.md:77-78` | 73 真值拍 | 同上；`status=ok` 13/13 |
| **102/102** | ND 全曲 `bars_add_up` | `current-state.md:99` | 102 小节 | ND 全曲；**tick 归一口径**，逐拍序列是 100/102 |
| **352/352** | ND 全曲逐音弦+品 | `current-state.md:99,101` | 352 音 | ND 全曲 |
| **73/73、127/127** | TAB 机器读逐小节全对 | `current-state.md:382` | ND 非空 73 小节 / 六兆年 127 | **与上一行 73/73 分母不同**（M-14） |
| **88/88** | 花火 page1 note（弦+品/音高） | `current-state.md:138-140` | 88 音 | 打上花火视频截图第 1 页（有用户确认 truth） |
| **51/51** | 花火 page1 alignment | 同上 | 51 小节 | 同上 |
| **303/303、106/107** | 花火 full note / 拍级 | `current-state.md:512`；`spec-structural-scoring.md:260` | 303 音 / 107 小节 | 4 帧整曲草稿，真值用户手写 |
| **28/28/0** | 雨爱 GT verify accepted/exact/wrong | `current-state.md:485-489` | 28 小节 GT | 人工 GT 种子（非全曲），coverage 0.8434 |

### 8.2 容易误用的点

- 51/51、73/73、15/15 都是**单曲单页单排版**（ND p1，`deg=35.5`，扫描页）；文档自己标了
  "0 误检不能外推"（`staff-pitch.md:138`）与"规则式分类跨字体不稳"（`staff-rhythm.md:147`）。
- 102/102 是 `bars_add_up`（tick 归一的拍和自洽），**不是逐拍内容全对**；后者 100/102，
  余 2 是"两个二分休止 vs 一个全休止"的记法等价（`current-state.md:99-100`）。
- 88/88、51/51（花火）来自 class-5 视频截图管线，与 class-3 的读法不是同一条链；
  class-3 的门是"四曲 16 artifact sha 不变"，不是准确率。
- 结构/关系层没有 note-level 关系 GT：`relations-{corpus}.json` 的 `mode=internal` 只能报
  内部自洽率，**不得当 P/R 用**（`spec-structural-scoring.md:180-182,235`）。

## 9. 旧文档与代码不一致（单列）

| # | 文档说法 | 代码事实 | 判定 |
|---|---|---|---|
| 1 | `current-state.md:353` "音高证据仍未接线（src 无调用方）" | `cli/stage_verify.py:10,135` 已调用 `staff_pitch_evidence`（2026-11-06 起，只读 A2 证据） | **过时**；同文件 `:196` 已写"已接线"，自相矛盾 |
| 2 | `staff-pitch.md:4` "不写 IR、不发报警、不进 CLI 阶段（SP-07）" | 同上，已进 verify 阶段（仍不写 IR/不发报警） | 前半对、后半过时 |
| 3 | `staff-rhythm.md:4,162` "本层只做独立对账证据……未接线" | RD-14 几何主判据 + AD-09 第二意见已接（`cli/stage_read.py:325,353`；`cli/stage_verify.py:123`） | **过时** |
| 4 | `current-state.md:406,418` "A6/A7/A9–A12 尚未实现" | A7/A9 已实现（`assemble.py:36-38,52-90`，M3 2026-11-08）；A6/A10/A11/A12 确实没有 | **部分过时** |
| 5 | `spec-v3.md:123` "verify/ 不变量 A1–A12"；`:913` "必须全部检查" | 实际 A1–A5、A7、A8、A8b、A9；A6/A10/A11/A12 无规则字面量 | **规格未落地**（不是文档写错，是缺口） |
| 6 | `spec-v3.md:925` A8 = "字形模板标签 == 模型 `fret`" | `digit_check.py:59` 比较 `note.digit.value`（数字字符串），且长度不等时跳过 | 口径不一致（实现更保守） |
| 7 | `spec-structural-scoring.md:6-8` 评审裁决 status 改 `support/negative/neutral`、decision 独立 | 同文件 `:28-33` 的 §1.1 文本块仍写 `status: accepted\|abstained\|conflict`；代码按 support/negative/neutral（`candidates.py:30-32`） | **文档内部矛盾**（正文未随裁决更新） |
| 8 | `plan-measure-score.md:19` "A7/A9 在 `score/assemble.py`" | 实际是包内模块 `score/assemble/assemble.py`（包/模块/函数三重同名，`docs/structure-review.md:86` 也记为名实不符） | 路径过时 |
| 9 | `spec-structural-scoring.md` §4.1 "代码常量需在 detectors.md 登记" | `W_DIGIT_FRET`/`W_BEAM_LAYERS`/`W_ONSET_SPACING`/`STRUCT_MARGIN`/`MAX_CANDIDATES`/`ONSET_SPACING_RATIO_TOL` 只在该草案 §6A，`detectors.md` 无登记 | **规范自违反**（M-06） |


## 10. 问题清单（M-01…，按严重度）

**P0（决定架构正确性）**

- **M-01 未接线证据（音高）**：几何音高整链（`staff/read.py`+`pitch.py`+accidentals ≈1070 行，
  `docs/structure-review.md:76` 记 0 产品调用方）只服务 A2 报警小节；A2 又只比模型 `pitchClaim`
  与 TAB。结果：**TAB 与谱面同时错、或模型没报 pitchClaim 时，几何音高永远不参与裁决**。
- **M-02 验算覆盖缺口 + 可达缺陷**：A6/A10/A11/A12 未实现；A4 恒真（`invariants.py:154-163`）；
  A7 缺小节框数对账；A9 尾部不校验；A2 越界弦号直接 IndexError（`invariants.py:110`）——
  "报警不阻断"被异常打破。
- **M-03 双重/多重真相**：`Note.pitch`（TAB 派生）/`Note.pitchClaim`（模型）/`StaffNote.pitch`
  （几何）；结构层再造 `ParsedNote`/`ParsedBeat`；integrate 再造 dict facts；没有单一音符事实
  类型（§3.6、§5.4）。C++ 必须收敛，否则每加一条证据链就多一份转义。
- **M-04 纠错后派生字段不重算**：`integrate_apply._apply_tabs` 只改 string/fret
  （`:112-127`），pitch 不重算；abstain 块机器覆盖不接管（`tab/apply.py:102-106`）→ IR 可出现
  fret↔pitch 矛盾，只在 audit 暴露。
- **M-05 结构分的真实效果未做消融**：结构分与硬约束/锚定混在 `rank_key`；外观分恒 0；
  `W_RIFF`/`riff_deviation`/`group_durations` 死代码；无法回答"结构分本身值多少"。

**P1（影响可维护性/可移植性）**

- **M-06 阈值归属**：结构层 6 个常量未进 `detectors.md`/`configs/thresholds.toml`；
  违反"两表之外不许有魔数"的失败模式已实际发生。
- **M-07 关系图无消费方**：`decision` 恒 None；`score/metrics` 900 行只被离线工具 import；
  图上任何边都不改变 IR。若要保留，必须在 C++ 里明确"仪器"定位并设 caps/开关。
- **M-08 结构层复杂度**：≈4k 行服务单一 class；五种音符表示；三类证据（梁组/tie/onset）各有
  一套本地类型与常量副本。
- **M-09 abstain 语义不可区分**：parse abstain → `unreadable=True` → `Measure.rest=True`，
  与真实休止同形；只靠事件/journal 记录。C++ 应把 `abstained` 作为第一类状态。
- **M-10 tie 校验双实现**：`finalize_notes._link_and_validate` 与
  `structural_score.tie_violations` 各一套"邻居缺失不猜"逻辑，口径漂移风险实际存在
  （A6 的断链结果只进事件、不进报警）。
- **M-11 Structure 永远为空**：反复/ending/jump/section 既不展开也不记录；`assemble.py:186`
  传默认空对象，src 无构造点。
- **M-12 编号边界**：A9 曲末段不校验；A7/A9 judgement id 可重复（`assemble.py:98`
  `f"{rule}-m{measure}"`）。

**P2（文档/口径）**

- **M-13 常量副本**：`TIE_RECONSTRUCT_DY_DEG`/`TIE_RECONSTRUCT_GAP_DEG` 与 `ties.py` 私有常量
  手工同步（`candidates.py:36-39` 注释自认"同值"）。
- **M-14 精度数字口径混杂**：73/73 两个分母（§8.1）；102/102 是 tick 归一而非逐拍；
  单页门被当成全曲门引用。
- **M-15 样本外推**：51/51、73/73、88/88 均为单页；结构层 GT 仅 28 小节；不能当 C++ 回归门，
  只能当 smoke + 单页回归。
- **M-16 文档接线状态漂移**：§9 的 1–4、7–9 条。

## 11. 保留 / 重写 / 丢弃 + C++ 建议

### 11.1 分档

| 判定 | 模块/机制 | 理由 |
|---|---|---|
| **保留并重写**（语义正确，接口要收） | `duration.py` 查表、`pitch.py` 步数/调号/移调、`read.py` 临时记号配对与同小节延续、`rhythm.py` 逐拍组装 + 拍和状态机、`beat_groups` 组级梁层、`onset_anchor` 的 onset 聚类/偏移标定、`finalize_notes` 的顺序与双向 tie、`integrate_apply` 的整组采纳 + 机器不变量、`assemble` 的展开/编号/双轨 | 判据是纯函数、有真实数字支撑、红线一致（判不准 abstain、不补不猜） |
| **保留为"仪器"（不进决策）** | 候选图/关系边、`score/metrics` 指标 harness、`symbol_evidence` 审核位 | 价值在审核/回归，不在裁决；必须显式标注、可整块关闭 |
| **必须消融后再决定** | `structural_score` 的结构分/onset spacing/锚定排序 | 当前无法证明边际收益；C++ 先落硬约束+锚定，结构分作为可关的实验项 |
| **丢弃** | `W_RIFF`/`riff_deviation`、`group_durations`、`appearance_score` 字段、`Score/assemble.py` 式路径别名、A4 等恒真检查 | 无调用/恒真/无信息 |
| **先补再迁移** | A6/A10/A11/A12、A7 框数对账、A9 尾段、Structure 记录 | 规格明确要求，现无实现 |

### 11.2 `music` 模块边界（建议）

```
music/notation   Note{string,fret,written,sounding,spelling,accidental}  // sounding 为派生只读
music/rhythm     Duration/Ticks(int, 1/32=1)、Beat{ticks,dots,rest,notes}、TieChain
music/tab        TabBlock{string,fret,x,tied,mute}、to_pitch(tuning)
music/structure  Repeat/Ending/Jump/MultiRest、expand(Structure)->MeasureList
music/score      Spelling: clef/key/accidental -> written -> sounding（纯函数）
```

原则：**一种音符事实**（值类型，不可变）；pitch 是 `f(tuning,string,fret)` 的派生视图，
不允许独立写入；`pitchClaim` 只能作为"声明证据"单独存放，不进 Note 的规范字段。
`assemble` 只做 `ReadMeasure* -> IR`；`Structure` 展开属于 `music/structure`，不进装配器。

### 11.3 证据图类型（若保留）

- 节点：`SymbolNode{id, kind(enum), bbox, score(optional), margin(optional), evidence[]}`，
  id 用 `(system, kind, 序号)`，**由构造器分配、不含指针**；边：
  `RelationEdge{type(enum), src, dst, layer: Support|Negative|Neutral, decision: None|Accepted|Abstained|Conflict, score, margin, evidence[]}`。
- 构建 = 纯函数 `Graph build(SystemCandidates, Calib)`；输出确定性排序（type→src→dst）；
  规模上限在构造器里返回 `Truncated(n)`，不静默丢。
- 决策层独立：`Reduce(Graph) -> Decisions`，当前为空实现（返回全 None），保留接口不保留幻想。

### 11.4 `verify` 纯函数设计

- 每条不变量一个函数：`InvariantResult check_a1(const IrView&)`，返回
  `{applicable, alarms[]}`；**不抛异常**，越界走 `applicable=false + error`。
- 规则号用 `enum class Rule {A1..A12}`，缺实现显式返回 `NotImplemented` 并在启动时列出，
  杜绝"A1–A12 名义全覆盖、实际缺四分之一"。
- 校验顺序：先范围（A3）再派生（A2/A5），或统一用 checked accessor；A4 这类恒真检查删除或
  改为"几何 heads vs 数字"的真检查（当前 A8b 已覆盖其意图）。
- 输出 `Alarms` 是纯数据（不写文件、不发事件）；事件渲染放上层。

### 11.5 确定性与移植陷阱

- **整数 tick**：1/32=1、quarter=8；附点因子 1.5/1.75 在现有表下乘积全为整数，C++ 用
  `int` 常量表，禁止浮点回算；`expected_ticks = beats*32/beatType` 用整数运算。
- **容器顺序**：Python 依赖 dict 插入序、`sorted` 稳定性、`max(items,key=count)` 的隐式平局
  （A5，`invariants.py:176`）；C++ 必须显式 tie-break（rule→measure→claimed→id），
  禁用 `unordered_map` 迭代顺序参与输出。
- **对象身份当键**：`geometry_measures.py:258` 用 `id(beat)` 做拍位置的字典键——C++ 里是
  指针身份，赋值/复制后即失效；必须改成显式 beat 下标。
- **深拷贝链**：`model_copy(deep=True)` 在 read_merge/finalize/integrate 每阶段整树复制
  （`read_merge.py:258`、`finalize_notes.py:135`、`integrate_apply.py:268-270`）；
  C++ 用不可变值 + arena/persistent 结构，或明确"本阶段独占可变"。
- **浮点比较**：`page_measure != band_measure`（`rhythm_second_opinion.py:301`）依赖 dataclass
  逐字段相等；C++ 需定义 `operator==` 并注意 double 相等。`np.median`/`calibrate_offset` 的
  中位数算法要固定（排序后取中位）以保确定性。
- **`round()` 语义**：`ticks_of_duration`（`invariants.py:19-21`）与
  `expected_ticks`（`:59-60`）用 Python 银行家舍入；当前表下不产生 `.5`，但换算法/加三连音会
  分叉，建议一律整数运算。

### 11.6 与 AI 层解耦

- music 层**不出现**任何 AI 类型/`Correction`；纠错是上层 `apply(Reads, Corrections) -> Either<Report>`，
  纯函数、证据对原始读计算、整组采纳（照搬 `integrate_apply.py` 的语义）。
- 机器值覆盖是**独立阶段**，在纠错之后、finalize 之前（`stage_verify.py:171` 的顺序）；
  二者不要合并，否则"机器值优先"与"AI 补弃权块"的边界会重新变模糊。
- 事实表是纯函数产物（`build_correction_facts`），C++ 用可序列化 POD；**不含首读音符**这一
  盲读约束写在类型上（facts 类型没有 notes 字段），而不是靠文档。
- 关系图/证据图与 AI 层零耦合：AI 永远不吃图，只吃 facts；图只进审核产物。
## 12. 未验证与存疑

1. 本次**未运行**任何测试/端到端；精度数字都是文档口径，未复算。C++ 回归门必须自己重冻。
2. 未核 `spec-v3.md` §2.5/§2.6/§2.7 逐条条文与实现的一致性（只按 §6.1/§2.2 抽样）。
3. `score/metrics` 的 `T_MATCH=0.3`、最大权二分、内部自洽率口径未逐行审（只在文档层确认
   它是 off-product）；`symbol_evidence` 依赖的证据图本体（`locate/staff/symbol_evidence.py`）
   不在本任务范围，只看了适配层，其迭代/惩罚权重未核值。
4. 雨爱 `read.parse 67/3/13`、coverage 0.8434、GT 28/28/0 是文档口径；GT 只有 28 小节人工种子，
   不代表全曲。多小节休止与 `printed` 的边界（首条 printed 为 None、跨页号链断）未穷举，
   A7/A9 边界只有 2 条测试锁定（`test_assemble_numbering.py`）。
5. 未确认 class-3 是否仍有路径经过 `read_merge`（代码看 `enabled()` 只认 class==5，
   `stage_read.py:247,283` 两处调用都传 `input_class`），但误传 class 不会崩溃而是返回 None；
   建议 C++ 用类型/编译期门控替代运行时整型比较。
