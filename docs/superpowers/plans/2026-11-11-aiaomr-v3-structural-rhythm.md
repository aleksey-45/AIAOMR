# AIAOMR v3 结构节奏解析改造计划（2026-11-11）

## 背景

花火和雨爱在人类/视觉上属于同一类贝斯谱，但机械判据表现差很多：

- 花火（页 1 / 4 帧）经过多轮针对性修复，已达到页 1 51/51 + 88/88、v6 整曲小节 106/107、
  bars 107/107、audit pitch=0/bar=0；class-3 四曲离线基准也保持稳定。
- 雨爱（7 帧滚动拼页，85 小节）首次真正 out-of-distribution：几何 clean 仅 **34/84**，
  audit **barErrors=39**；模型读数大面积错误。

根因不是某一页“变难了”，而是当前实现把**符号语义判定**放进了局部几何阈值：

- `stem_detect` 用宽度带/最大行宽判符干；
- `beams` 逐音符判梁层；
- `rests` 用重叠阈值合并碎片；
- `flags` 用行支持阈值判钩数；
- `read_merge` 用几何时值骨架兜底。

这些阈值是在花火（deg≈17）与 class-3 干净样本上标定的；雨爱（deg≈13.25、1 px 符干、跨小节
tie/滑音、黄色高亮）一进入分布外，阈值悬崖立即出现。继续加阈值/加分支只能拟合单页，不能收敛
到符号语义。

文献里的机械 OMR 并不仅靠阈值：常见做法是 staff-relative 归一化 → primitive 候选 →
符号关系图 → rhythm interpretation/节奏树 → 全局约束与验证。本计划把现有模块按这个结构重排。

## 外部依据与当前审计（2026-11-11）

外部调研见 `out/analysis/structural-scoring/EXTERNAL.md`，当前实现审计见
`out/analysis/structural-scoring/CURRENT.md`。两条结论直接约束本计划：

### 外部可借模式

1. **两层分数 + 系统级符号图**（Audiveris）：intrinsic（局部字形）只排序，contextual（关系）
   只消歧；边分 support/negative/neutral，接受前在系统/小节范围约简。**不把总分当概率。**
2. **不标"音符"、只标 primitive + 关系**（MUSCIMA++）：关系类型是闭集（deprules），
   音符由关系确定性重建；评测按 writer-independent 切分。
3. **关系指标先匹配节点再评边**（Match+AUC）：检测不完美时不能拿 GT 边直接评；要报 PR/PR-AUC，
   不能只报单阈值准确率。
4. **abstain/coverage**（selective classification）：用 risk–coverage 选操作点，分层弃权；
   外部 OMR 基本不报 coverage，我们应补。
5. **校准只到分类器级**：温度缩放/ECE 在 OMR 已有先例，但小节/关系边概率没有现成基线；
   四曲/两页样本只能当初始值。
6. **TAB 是外部盲区**：Audiveris 识别到 TAB 后整块忽略；CWMN 数据集无 TAB；TabOMR/OTR 只到
   符号级。我们计划里的 TAB 关系图/指标没有外部基线，必须自定义并在人工核对集上验证。

### 当前审计关键数字（雨爱 / 花火 v6）

- 关系层几乎全是硬门：head-stem 30/465 未附着头（6.5%）、58/493 无头符干（11.8%）；
- 梁组无组级裁决：雨爱 32/143=22.4%、v6 36/63=57.1% 的组内入射梁数不一致，合法 8+16 与错连不可分；
- 符尾 score 不参与决策：v6 35 个 flag score 0.213–0.768 全部接受，雨爱含 score 0.184 仍接受；
- TAB-note 关系算完即丢：雨爱 11/396 onset 无头、80/465 头无 anchor（17.2%）；
- 评测关系盲：v6 四项交付指标全 1.0，但 truth 小节仅 106/107（m92 拍型不同）；
- `delivery.confidence` 是 0.5/0.3/0.2 启发式加权，未校准；head NCC 工作点贴阈值。

**评分/关系契约以 `docs/spec-structural-scoring.md`（草案）为准**；本计划负责落地与验收。

## 评分/关系规范条目（S-REL）

| 条目 | 内容 | 落点 |
|---|---|---|
| S-REL-1 | 关系边契约：`{edge_type, status, score, margin, evidence}`，禁止 bool-only 边；边类型闭集 | P1 + spec |
| S-REL-2 | P0 关系指标门：head-stem、beam-group、flag、TAB-note、tie、rest-TAB 的率/P-R | P0/P1/G1/G2 |
| S-REL-3 | `onset_anchor.Reconciliation/Recovery` 的 offset/matched/missing/unanchored/still_missing 必须上报，不得丢弃 | P0 便宜项 |
| S-REL-4 | 梁组层数由组内平行梁段投票，逐干层数只作投票输入；合法混合需标注判据 | P2 |
| S-REL-5 | 符号/关系阈值迁到 `configs/thresholds.toml`（value/source/samples/accept_precision/coverage），禁止 truth 调参 | P1/P3 |
| S-REL-6 | eval 增顺序/关系敏感指标（拍级 alignment、tie/chord/rest/beam、risk–coverage），m92 作回归 | P3/P4 |
| S-REL-7 | 无人消费的分数（flag/accidental/printedNumber/head score）二选一：接入或删除；confidence 更名 | P4 |
| S-REL-8 | 输入层已有分数/阈值/事件（scroll/consensus/ink/align/route）纳入指标口径，不重写 | P0/P4 |
| S-REL-0 | 关系 GT/标注协议：雨爱/花火各 1 页，每关系 ≥30 组、双人标+裁决+IAA；和弦/梁组合法混合/附点休止宿主/TAB 技法纳入标注 | P0 |
| S-REL-9 | 关系语法：edge class 对闭集、方向/无环、support/negative/neutral 与 accepted/abstained/conflict 分开；定义系统级约简顺序 | P1 |
| S-REL-10 | 关系评估匹配协议：类别映射 + 最大权二分 + T_match + 未匹配 FP/FN + 多对一规则；PR-AUC/edge P/R | P0/P1 |
| S-REL-11 | contextual 分传播公式：support 计数/强度、negative 互斥、neutral 包含；防重复计证据；多解仍 abstain | P1 |
| S-REL-12 | canonical metrics artifact + locked split：记录 input/frame/artifact sha、cache 版本、codeState、指标；按曲/页/来源锁定 | P0 |
| S-REL-13 | 校准协议：校准对象（边存在/小节 clean）、样本量门槛、按来源切分、ECE/risk–coverage、样本不足只报排序分 | P3 |
| S-REL-14 | 合成 GT（含 TAB）：渲染退化变体 + 精确标签，用于阈值压力测试/校准，不作为真实验收 | P0/P1 |
| S-REL-15 | 人工复核闭环 + provenance：review 队列按关系风险排序，标注回写、版本/来源登记 | P2 |
| S-REL-16 | 本体/长尾：SMuFL 命名、和弦/多调弦/技法（hammer/pull/bend/harmonic/dead）、无样本类先规则+单测 | P1/P2 |
| S-REL-17 | 文档冲突裁决：`docs/plan-measure-score.md` 的 0–100 总分/A6/A8/adjudicate 口径标 superseded；spec §1.1 vs §1.3 的 tie 节点/边二义定稿 | P0 |

## 边界与硬性约束

- **class-3 字节不变**：新路径先只在 class-5 启用；class-3 四曲 16 artifact sha、页 1 验收保持不变。
- **truth 只评分**：不把 truth/评测指标带进管线；不按小节白名单/单曲阈值调参。
- **不新增依赖、不用 GPU**；不重写 `score/locate` 全部，保留版面/候选提取。
- **不新增 magic number**：新判据优先用比例/局部中位数/图一致性；确需常量时登记
  `docs/detectors.md`，并说明训练/留出验证与稳定性条件。
- **替换而非并行**：结构路径验收通过后直接切换并删除旧 class-5 语义决策，不保留长期 feature flag / fallback 双路径。
- 源码文件 ≤400 行、函数 ≤100 行、注释+docstring ≤25%；新增模块不得破坏 `tests/test_layers.py`。

## 目标架构

```text
页面归一化（canonical deg / 灰度和二值）
  → primitive 候选集（符头/符干/梁段/符尾/休止/附点/连音/小节线，带分数）
  → TAB 图节点（4/6 弦、string/fret、x、tie/slide/技法标记）
  → 符号图（head-stem、stem-beam、beam-group、tab-note、rest-head/stem 互斥、tie 链）
  → 梁组层数一致性（组内共享时值）
  → 小节节奏候选选择/约束校验（拍号 + TAB onset + tie + 梁组；DP 仅作可选兜底）
  → 不变量校验（拍和 / TAB / onset / pitch）
  → IR；无解则 abstain
```

## TAB 关系证据（贝斯/吉他，不是可选）

TAB 不是“辅助参考”，而是**弦/品/onset/技法的强锚点**；符号关系图必须包含 TAB 节点。

### TAB 节点

每个 TAB block 至少带：

- `x`：横向 onset 位置；
- `string`：由 TAB 线几何给出（贝斯 4 弦，吉他 6 弦；顶线=第 1 弦）；
- `fret`：数字字形（"12" 是一个数字、两个字形）；
- `tie/slide/hammer/pull/bend/harmonic/dead` 等技法标记（若有）；
- `confidence`：数字/线位置/技法各自的置信度，不是单一 bool。

### 必须进入关系分的边

| 边 | 证据/约束 |
|---|---|
| TAB block ↔ 符头/符干 | 同一 onset：x 对齐（复用现有 onset 容差）；TAB 有 block 而图里没有音符 → 提示漏检 |
| TAB string/fret → pitch | 弦号+品+调弦（贝斯 `[28,33,38,43]`）算发声音高；与谱面音高/符头位置互相验证 |
| 同 x 多个 TAB block ↔ 和弦 | 弦集合 = 符头和弦的 membership；不能多弦/少弦 |
| TAB block 空档 ↔ 休止 | TAB presence 否决该位置的休止候选；空档只作休止候选的**范围约束**，空 TAB 不能单独证明休止 |
| TAB tie/slide/hammer ↔ 连音/滑音 | 技法标记与谱面 tie/slur/slide 互为证据；slide/legato 不重新 attack 的情况不能当新音 |
| TAB onset/gap ↔ 梁组/时值 | TAB attack 数、相邻 onset 间距约束小节候选时值和休止切分 |

### 贝斯/吉他特有注意

- 弦数：贝斯 4、吉他 6（也可能 5 弦贝斯/7 弦吉他）；TAB 线数必须与调弦配置一致；
- 空弦 0 品是有效音；不能把“0”当休止/占位；
- 数字可能是多字形（`12`）、X（闷音）、泛音/击勾弦等；`fret` 只认闭集；
- capo/降弦/变调夹会改变 pitch 映射，配置里必须显式给出；
- TAB 可能省略休止、tie 后半可能没有新数字；**缺失不能当反向真值**，只能降权/abstain。

### 打分方式

- 弦/品/pitch 和 onset 对齐是**硬约束/高权重证据**；
- 谱面图像负责“这个符号是什么/时值”，TAB 负责“这里必须有什么音、什么弦品、什么 onset”；
- 两边冲突 → 该小节降级/abstain，不以任何一边单独硬判。

## 关系评分与指标（当前缺口）

当前实现的"分数/指标"明显偏局部：符头模板分、符干几何门、符尾钩数、tie 命中分；
但真正决定语义的**关系**大多没有分数，也没有指标，导致 bar 和/字符串指标看起来还行，关系却是错的。

| 关系 | 当前实现 | 应有角色 | 必须有的指标 |
|---|---|---|---|
| 符头-符干附着 | `dx/dy` 硬门，无 score | 附着证据分；未附着头必须能被解释 | 未附着头率、无头符干率、attach precision/recall |
| 梁组一致性 | 逐音符 `beam_layers` 硬判 | 组级层数一致性，组内共享时值 | 梁组层数一致率、组归属 precision/recall |
| 符尾 ↔ 符干自由端 | 单窗口 blob + 行/列计数，`FlagMark.score`=墨密度但不参与决策 | 自由端附着、无梁、钩数候选；tie/slide 弧必须排除 | 钩数 precision/recall、flag-stem 附着率、flag-beam 冲突率、score 校准 |
| TAB block ↔ 音符 | 只用于 string/pitch hint，无关系分 | onset/弦/品/技法强证据 | TAB-note onset 匹配率、chord 弦集合一致率、pitch 一致率 |
| TAB 空档 ↔ 休止 | 无 TAB 约束，rest-first 局部判 | TAB presence 否决休止；空档约束切分 | 休止类别 P/R、休止-TAB 冲突率、误休止率、漏休止率 |
| 附点 ↔ 符头/休止 | 小连通域几何硬门；`DotMark` 无 score | 字形分 + 左邻附着 + 不与符尾/噪声混淆 | 附点 P/R、附点-宿主附着率、附点数/附点时长混淆矩阵 |
| tie/slide 链 | 单点 hit 分 + bool | 链级连续性与技法区分 | tie 链 precision/recall、slide/tie 混淆率 |
| 和弦 membership | 无显式关系 | 同 x 多弦集合必须与符头集合一致 | 弦集合一致率、和弦漏/多音率 |
| 小节节奏约束 | 事后 audit（barErrors） | 解析时硬约束/abstain | clean/abstain 率、barErrors、可解析覆盖率 |
| 分数校准 | 无 | 概率校准 + accept/margin 操作点 | ECE、accept precision、coverage |

### 附点 / 休止的独立指标

附点和休止不能只靠 `barErrors` 间接暴露；当前 `DotMark`/`RestMark` 都没有 score，评测也没有对应指标。

- **附点**：按宿主（符头/休止）匹配后算 P/R；附点数 0/1/2 准确率；附点-宿主附着率；
  附点对时值的影响（1.5×/1.75×）混淆矩阵；误把符尾端头/噪声当附点的比例。
- **休止**：按类别（rect_hangs/rect_sits/squiggle/hook/bar/unknown）分别 P/R；休止-TAB 冲突率；
  误休止率（TAB 有 onset 却读成休止）、漏休止率（TAB 空档但没有休止）；休止时值混淆矩阵；
  多小节休止段数/计数准确率；unknown 率。

**这些关系不允许只作为低权重 bonus 或干脆没有指标。** 弦/品/pitch、onset、tie 连续、拍和是硬约束/高权重证据；
其余软证据权重由合成数据拟合，但每个关系必须有独立指标，否则失败不可诊断。

## 旧模块处置

| 模块 | 处置 |
|---|---|
| `score/locate/staff/{raster,preprocess,system,tab/*}` | 保留；负责版面/坐标/候选，不做符号语义 |
| `stems/stem_detect` / `heads/head_candidates` | 保留候选提取；输出候选+分数；旧硬阈值只给旧路径 |
| `beams/beam_detect` / `flags` / `rests` / `dots` | 保留候选/证据；语义决策交给结构层；class-5 不再逐音符定梁层/钩数 |
| `score/staff/rhythm.py` | class-5 的逐符号时值决策退役，由结构解析输出；class-3 暂留旧路径 |
| `score/read_merge.py` | class-5 改为“解析结果 + 不变量”；class-3 保留旧 `merge_suspicious` |
| `score/class5/ink_read.py` / `consensus.py` | 保留为辅助证据/质量门，不承担主决策 |

长期目标是一套“版面候选 + 结构解析”，class-3 也逐步切到同一套 primitives；不长期维护两套
并行的语义实现。

## 阶段任务

| 阶段 | 内容 | 主要写作用域 | 验收 |
|---|---|---|---|
| **P0 基线/语料** | 记录当前基线（花火 v6、雨爱、class-3 四曲）；建机械验收集（花火页1、4帧、雨爱、≥2 页 held-out 干净/不同缩放）；指标下沉到 primitive/关系/小节级；关系指标基线（S-REL-2）；上报 onset Reconciliation/Recovery（S-REL-3）；固定 canonical v6 metrics artifact（解决 e2e audit bar=2 vs preview bar=0）；不设生产双路径开关 | `cli/stage_read.py`、`tests/`、`out/analysis/`（不入库） | 基线完整；语料一键可跑；关系指标有分母；旧路径在验收前保持基线行为 |
| **P1 候选 API + 图骨架** | 新增候选 dataclass / 图结构 / 旧检测器 adapter；只暴露候选+分数+margin，不改变旧决策；按 `docs/spec-structural-scoring.md` 的边契约（S-REL-1）建 head-stem、stem-beam、beam-group、**tab-note（弦/品/onset/技法）**、rest 互斥、tie；同步建 relation metrics（S-REL-2） | 新 `score/structure/*`、`tests/score/test_structure_*` | 基线对照通过；候选召回不低于旧接受集；边契约/单测通过；TAB block 节点与 note/rest/tie 的边可查询；relation metric 有分母 |
| **P2 梁组一致性** | 梁段按端点/斜率/间距聚组；组内层数由平行梁段数量/间距整体投票；逐干层数只作投票输入；组内共享时值；合法 8+16 混合需人工标注判据（S-REL-4） | `score/structure/beam_groups.py`、`score/staff/rhythm.py`（适配）、`score/beams/*` adapter、tests | 雨爱 m13/m15 overfilled 消失或明确 abstain；梁组一致率/组归属 P-R 可测；花火/class-3 不回归 |
| **P3a 小节候选选择（必做）** | 每 onset 保留时值候选；用拍和=拍号、**TAB onset/空档**、tie 连续、梁组层数做**约束校验与候选选择**；不合成、不补拍；唯一一致解才接受，歧义/无解 abstain；接入 `read_merge`；阈值/操作点按 S-REL-5 登记 | `score/structure/rhythm_parse.py`、`score/read_merge.py`、`cli/stage_read.py`、tests | 雨爱可解析小节 clean 提升、barErrors 下降；TAB 与休止/音符冲突被明确处理；TAB onset/string-fret/pitch、tie 链、rest-TAB 指标可测；花火/class-3 不回归 |
| **P3b 可选 DP/局部搜索（非必做）** | 仅当 P3a 统计显示“多候选歧义”是主要残差时才实现；状态=onset×已用 ticks×tie/梁组状态；只选已有候选、不生成新时值；默认关闭，held-out 验证通过才启用 | `score/structure/rhythm_search.py`（可选）、tests | 歧义小节有明确收益；无收益则删除该模块，保留 P3a |
| **P4 迁移/退役** | class-5 切新路径；删除旧 class-5 逐符号决策函数/测试/缓存/文档；eval 增顺序/关系敏感指标与 risk–coverage（S-REL-6）；无人消费分数接入或删除（S-REL-7）；更新 detectors/current-state | 旧模块、`docs/*`、cache 版本 | 全量 pytest/ruff/health/detector docs/class-3 bench 全绿；旧决策无消费者；v6/m92 回归用例通过 |

### P0 详细（地基，先于 P1）

外部缺口的结论是"不是缺更多字段，而是缺关系 GT、关系语法、传播/校准流程"。P0 必须先补这六件：

1. **canonical metrics artifact**：固定 `baseline-{v6,yuai}.json`，记录 input/frame/stitch/pageset/skeleton/printed artifact sha、cache 版本（当前 `STITCH_CACHE_VERSION=4`、rhythm cache=8）、代码状态（consensus/dual-cut/ink/count-glyph）、指标；解决 e2e audit bar=2 vs preview bar=0 两套产物。
2. **关系 GT/标注协议**：雨爱/花火各 1 页，每关系 ≥30 组，双人标注+裁决+IAA；覆盖和弦（当前 0 样本）、梁组合法 8+16、附点/休止宿主、TAB 技法（slide/hammer/pull/bend/harmonic/dead）。
3. **relation metrics harness**：新 `score/metrics/relations.py` + `tools/relation_metrics.py`，产出 `relations-{corpus}.json`：先匹配节点，再算 edge TP/FP/FN、P/R、分母、阈值点；含 coverage/accept precision/ECE。
4. **节点匹配协议**：类别映射（head/stem/beam/rest/dot/tab_block ↔ truth）、最大权二分、T_match、未匹配记 FP/FN、多对一规则；一个可手算 fixture。
5. **关系证据落点**：`judgements.relations[] = {edge_type, system, measure, source_id, target_id, status, score, margin, evidence}` + `read.relations.*` 事件 schema；A1–A9 既有消费者兼容。
6. **新机制证据入指标**：closure/whiteCover、consensus samples/score/fallback、ink pageQuality、双 cut disagreements、count-glyph reject 目前只进 JSON/事件，必须进 P0 metrics，否则"机制有、指标无"固化。
7. **文档冲突裁决**：`docs/plan-measure-score.md` 的 0–100 总分/A6/A8/adjudicate 口径标 superseded 或重写；spec §1.1 的 tie 节点 vs §1.3 的 tie 边二义定稿。

### P0.5 简化基线 B0（对照实验，不是回退路径）

在开 P1/P2 前先做一个**最小 TAB-first 模型**，验证"更简单的模型是否更好"：

- 输入：TAB block（x/string/fret/tie/技法）+ 小节/拍号；不建完整符号图、不调多类证据权重；
- 每个小节：按 TAB onset 排序，用拍号、TAB attack 数、梁/符尾/休止的少量强证据枚举时值切分；
- 唯一一致解 → 接受；多解/无解 → abstain；不做 bar-sum 猜；
- 指标：barErrors、clean/abstain、coverage、TAB-note onset/pitch 一致率、关系指标；
- 对照：雨爱 + 花火 + 2 页 held-out。若 B0 在 held-out 不差于复杂路径，就以 B0 为参考并砍掉不必要的模块；
  若明显更差，说明复杂结构确实必要，再按 P1–P3 推进。

B0 是**实验对照**，不是并行 fallback；结论写回本计划，不能因为 B0 简单就跳过指标/留出验证。

### P2 详细（第一块可验证收益）

1. 从现有 `beams` 输出取候选段（不做逐音符接受）；
2. 按符干/端点/斜率把梁段聚成组；
3. 组内层数 = 平行梁段数量（用梁间距/梁厚比校验），组内音符共享；
4. 与符干-符头附着结果结合，得到组内每个音符的时值候选；
5. 失败（组内矛盾/梁段缺失）→ 该组 abstain，不猜。

### P3a 详细（必做，先不写 DP）

- 输入：每小节 onset 列表（TAB block x/string/fret + 符头候选）、时值候选、tie/技法候选、梁组；
- 先做**局部约束传播**：梁组层数固定该组时值；TAB onset 数固定发声音符数；TAB string/fret + 调弦固定 pitch；tie 固定前后连接；
- TAB presence 否决同位置休止候选；TAB 空档只约束休止范围，不单独证明休止；
- 再检查：候选时值 + 休止能否恰好凑成拍号；能且唯一 → 接受；多解 → abstain（不用 bar sum 猜）；
- 不允许“为了凑满小节”合成音/休止；无解 → 该小节 abstain，交给模型/二次读；
- 输出 `RhythmParse`（beats/abstain/evidence），不写 IR。

### P3b 何时才需要 DP

只有 P3a 的统计表明以下情况是主要残差时才做：

- 同一小节存在多组**都有结构支持**的时值候选（例如梁层候选矛盾、tie 归属多解）；
- 简单传播无法唯一化，而 DP 能用“全局拍和 + tie 连续”在候选中选出唯一解；
- 且 held-out 页上 DP 比 P3a 的 clean/barErrors 明显更好。

若 P3a 已把雨爱歧义率压到很低，P3b 直接不做；DP 不是目标，可解释的候选选择才是。

## 接口约定（暂定，名字可调）

- `score/structure/candidates.py`：
  - `HeadCandidate(x,y,filled_score,hollow_score,score)`
  - `StemCandidate(x,top,bottom,width_median,slope,head_scores)`
  - `BeamSegment/BeamGroupCandidate(...)`
  - `RestCandidate/FlagCandidate/DotCandidate/TieCandidate(...)`
- `score/structure/graph.py`：`SymbolGraph(nodes, edges)`，边带证据分，不直接接受/拒绝。
- `score/structure/beam_groups.py`：`group_beams(...) -> BeamGroupCandidate`；
  `group_durations(...) -> dict[onset, duration_candidates]`。
- `score/structure/rhythm_parse.py`：`parse_measure(...) -> RhythmParse | None`；
  `RhythmParse` 含 beats、abstain、evidence；不写 IR。
- `cli/stage_read.py`：结构路径**直接替换** class-5 逐符号决策；不设生产双路径开关；验收期只通过测试夹具/基线对照，切换后删除旧路径。
- 缓存版本：切换时 bump；旧缓存不参与新路径。

## 验收门

| 门 | 条件 |
|---|---|
| G0 | 基线冻结（含 canonical metrics artifact、v6 两份产物差异处理）；语料与关系指标口径记录完成 |
| G1 | 候选/图接口单测通过；每个关系边有 score 和独立 metric；基线对照通过 |
| G2 | 雨爱 m13/m15 结构修复；梁组层数一致率、头-干附着率、**符尾钩数 P/R**、**附点/休止类别 P/R**、TAB-note onset 匹配率可测；花火/class-3 不回归 |
| G3 | 雨爱 barErrors 降至 ≤15（暂定）；TAB onset/string-fret/pitch 一致率、chord 弦集合一致率、**休止-TAB 冲突率/误休止率/漏休止率**、附点-宿主附着率、tie 链指标、符尾 score 校准进验收；accept precision/coverage 可解释；不按 truth 调参；花火/class-3 不回归 |
| G4 | class-5 默认切结构路径；旧 class-5 决策代码/测试/缓存/文档删除；全量门禁绿 |

**当前基线（2026-11-11）**：

- 花火 v6（修正 truth）：小节完全一致 106/107、弦品 303/303、bars 107/107、audit pitch=0/bar=0；
  页 1 51/51 + 88/88。
- 雨爱：85 小节/415 音符；几何 clean 34/84；audit pitch=0/**barErrors=39**；truth 待补。
- 雨爱关系现状（2026-11-11 抽查）：465 个符头中 **30 个未接符干（6.5%）**；493 个符干中 **58 个无头（11.8%）**；
  75 条 tie 候选；只有 5 个 flag（其中 score=0.18 仍被接受）；`RestMark`/`Stem` 没有 score。
  这些关系目前**没有任何指标**，正是“分数/指标严重不足”的位置。
- 附点/休止：雨爱 41 附点 / 20 休止（rect_hangs 10、squiggle 9、rect_sits 1，unknown 0）；
  花火 v6 65 附点 / 11 休止（hook 6、squiggle 4、rect_hangs 1）。`DotMark`/`RestMark` 无 score，
  eval 无 P/R；rest-TAB 冲突只在审计报告里临时定义（雨爱 0/20、v6 0/11），未进管线指标。
- 梁组：雨爱 32/143=**22.4%**、花火 v6 36/63=**57.1%** 的组内入射梁数不一致；合法 8+16 与错连不可分。
- TAB：雨爱 11/396 onset 无头、80/465 头无 anchor（17.2%）；v6 3/248、54/299；对账结果算完即丢。
- 评测关系盲：v6 四项交付指标全 1.0（107/107、303/303、303/303、107/107），但 truth 小节仅
  **106/107**（m92 拍型不同）——`_multiset_match` 不计顺序、bars 只看 tick 和。
- 花火 v6 的 e2e 与 preview 两份产物不一致（audit bar=2 vs 0、gp5 大小不同）：P0 需固定 canonical metrics artifact。
- class-3 四曲：ND 102/102、Клетка 65/65、老人与海 111/111、六兆年 alignment 162/162 /
  string 811/816 / bars 160/162 / audit bar=2；四曲基线不变是硬门。

## 测试与语料

- **单测**：候选/图/梁组/DP 的合成用例；TAB block↔note/rest、string/fret→pitch、TAB 空档/休止互斥；旧路径 parity。
- **机械语料**（不入库）：
  - 花火页 1、花火 4 帧（回归）；
  - 雨爱 7 帧（OOD）；
  - class-3 四曲（回归，逐字节）；
  - 至少 2 页 held-out：不同制谱字体/缩放/JPEG/扫描退化；
  - 合成渲染变体：不同 deg/缩放/压缩/高亮，用于参数标定与留出验证。
- **指标**：primitive precision/recall、relation edge P/R（head-stem/beam-group/flag/tab-note/tie/rest-tab）、
  梁组层数准确率、小节 clean/abstain、barErrors、coverage/accept precision、truth 指标
  （truth 只评分）、耗时/成本；至少一个 PR/risk–coverage 曲线点。
- **回归命令**：全量 pytest、ruff、`code_health`、`check_detector_docs`、class-3 bench；
  class-5 端到端用受控回放 + 真实 key 各一份。

## 风险与对策

| 风险 | 对策 |
|---|---|
| 候选组合爆炸 | 图/DP 按系统裁剪；超限 abstain；先只做梁组 |
| canonical deg 重采样模糊 | 先只做候选级验证；不行则保留原尺度 + 比例特征 |
| 双路径长期共存 | P4 强制删除旧 class-5 决策；不保留 fallback 分支 |
| 语料不足/再次过拟合 | 训练/留出分离；真实页只验收；参数由合成渲染标定 |
| TAB 关系无外部基线 | 指标自定义；先在人工核对集测 precision；不引外部 TAB 数据/实现 |
| 校准样本不足 | 四曲/两页只当初始值；样本不足只报排序分+coverage，不报“已校准” |
| 关系 GT/标注成本 | 先各 1 页、每关系 ≥30 组、双标+IAA；不足则只报内部自洽率，不冒充 P/R |
| 基线代际漂移 | P0 canonical artifact 记录 cache/代码状态/sha；现跑即漂移时不跨代际比较 |
| 外部权重不可直接借 | 只借公式/操作点/图语义；校准自建，不引 AGPL/GPU/NC 数据 |
| 文档冲突 | P0 裁决 `plan-measure-score.md` 与 spec tie 二义；旧字段标 superseded |
| v6 产物不唯一 | P0 固定 canonical metrics artifact，current-state 记录版本 |
| 短期 barErrors 不降 | 接受更多 abstain，以可解释错误换乱猜；不按单页硬开 |

## 第一步

1. 评审 `docs/spec-structural-scoring.md` 草案（边契约/两层分数/阈值生命周期/关系指标）。
2. 执行 **P0**：固定 canonical metrics artifact、关系 GT/标注协议、relation metrics harness、节点匹配协议、`judgements.relations` schema、新机制证据入指标；解决 v6 两份产物与基线代际漂移。
3. 执行 **P1**，随后立即做 **P2 梁组一致性 spike**；P2 在雨爱 m13/m15 有效且花火/class-3 不回归后，
   再进 **P3a 候选约束选择**；P3b 的 DP 只有在 P3a 统计证明“多候选歧义”是主要残差时才做。

## 执行记录

（倒序，最新在前。）

### 第二轮（2026-11-11，P2 梁组一致性；Lead + 3 并行 agent）

**已完成（对照 G2；详见 `out/analysis/structural-scoring/P2-EVAL.md`）**

- **P2 组级层数投票**：`score/structure/beam_groups.py` 新纯函数 `group_beam_layers`
  （共享符干初始组 → 平行兄弟组合并（x 重叠≥0.5、梁中心 y 差 0.5–2.0 格）→ 覆盖补偿
  `BEAM_GROUP_END_TOL_DEG`=0.45 + **互补覆盖规则**（[1,1] 裁剪对两梁互为补齐层）→
  uniform/legal_mixture/conflict 分类；conflict 符干层数 None）。`group_beams(candidates, deg)`
  接入结构图与 dump `stats.beamGroups`；`beam-group` 边 legal_mixture 由 neutral 升 support。
  根因实测：视频尺度斜梁端点被裁剪 ~4–7.5px，两层平行梁各只接一根符干 → 被拆成两个单梁组，
  16 分读成八分（雨爱 m13/m15）。**不覆盖**：[2,1] 形态需补 4px、不可补 7.5px 的对照组
  （m21/m49）保持原读数；0.60 容差方案会坏 m21/m49，已否决。
- **class-5 读链接线**：`rhythm.py::_read_symbols(group_beam_layers=False)`；`video_scale`
  贯通几何池 payload/串行读/双 cut/ink 二次读；conflict→`duration=None`+`beam_group_conflict`；
  class-3 默认 False、几何池 `video_scale=False`、`refine_*` 只 class-5 执行 → 不接线。
  另按 400 行预算把谱带 payload 拆到新 `score/rhythm_band_payload.py`（facade 保留旧私有名）。
- **指标**：`internal.beamGroup` 保留旧字段 + 新增 `classification{uniform,legal_mixture,
  conflict,missing}`/`conflictRate`/`layerRate`（旧 artifact 兼容，两率 null）。
- **实测（独立评估 p2-eval，最终代码整树 sha `899a9b75…`）**：
  - 雨爱：**m13 36/32→32/32 complete、m15 34/32→32/32 complete、m25 40/32→32/32**；
    m72 组 conflict→3 拍 `beam_group_conflict` abstain；geometry complete 37→**38**、
    overfilled 12→**9**、underfilled 10→**12**（新 underfilled m21/m49 = 16 分休止缺失，P3a）；
    A1 38→**37**；audit barErrors 38→**37**；IR 417→**421 音**，差异小节 [13,15,21,25,50]
    （21/50 新坏是可疑合并回退模型整读的连带，不是梁层误判）；replay miss 0。
  - 花火：page1 51/51 + 88/88；full 303/303、bars 107/107、拍级 106/107；audit 0/0/notes303；
    IR 相对 HEAD **0 小节变化**；check 只剩 judgements/events 的 P1+P2 增量（无 geometry/eval 差异）。
  - class-3：四曲 16 artifact 原始 sha **16/16 全等**；ND 页1 梁层人工标注 51/51、24/24、无 conflict 误伤。
  - 梁组分类：花火 74 组（38/36/0，layerRate 1.0）、雨爱 177 组（144/32/1，conflictRate 0.00565）；
    旧 neutral 边 72→0、67→3。
- **文档**：spec-structural-scoring §5.1.2 补 P2 口径；spec-v3 §2.11 SP-11 增
  `beam_group_conflict`；detectors.md 登记三常量 + 样本窗口 + 回退条件。
- **门禁**：全量 pytest **727 passed / 31 skipped**；ruff/code_health/check_detector_docs 0；
  分层/预算守卫绿。

**P2 偏差/未完成**

1. 组归属 P/R、合法 8+16 混合人工 GT 仍需 bbox 标注（`ANNOTATION-WORKLIST.md`）；本轮只报分类率。
2. m21/m49 的 16 分休止缺失、m21/m50 的合并回退问题归 P3a/合并策略，非 P2 缺陷。
3. 常量 END_TOL=0.45 窗口来自单样本（[2,1] 需 4px、不可 7.5px）；[2,2] 型裁剪对未覆盖，按
   detectors 回退条件再标定。
4. legal_mixture 由 neutral 升 support 改变 `byStatus` 分布（下游已核对无回归）。

**下一步**

1. **P3a 小节候选约束选择**（TAB onset/拍号/tie/梁组；不用 bar-sum 猜）：先做雨爱 m21/m49
   休止与 m21/m50 合并策略，再上候选约束；P3b DP 仅在统计证明需要时做。
2. bbox 关系 GT 标注（人工）→ 真实关系 P/R；P4 收口（class-5 切换/旧决策退役/顺序敏感指标）。



### 第一轮（2026-11-11，P0 地基 + P1 骨架；Lead + 4 并行 agent）

**已完成（对照 G0/G1）**

- **G0 基线冻结**：`out/analysis/structural-scoring/` 下 `baseline-{v6,yuai}.json`、
  `baseline-class3.json`、`BASELINE.md`（新工具 `tools/baseline_metrics.py`，含 `freeze/check/bench`）。
  canonical v6 = HEAD `2bc0830` 冷回放：107 小节/303 音、页 1 51/51 + 88/88、四指标全 1.0、
  拍级 106/107（m92）、audit pitch=0/bar=0、gp5 与 `preview/hanabi/class5-full-v6` 逐字节相同。
  **v6 两套产物归并**：preview v6 ≡ v6c/v6b；旧 `out/tmp/e2e/v6`（bar=2/notes=304）是 m105 符尾修复前
  旧代际，IR 差异实证只在 m22/m105，不再作可比基线。雨爱 canonical：85 小节/417 音/barErrors=38
  （旧 `yuai/full` 是 `--resume` 热缓存旧代际，差异只在 m38，非 replay miss）。
  class-3 四曲 16 artifact（4 曲 × {rhythm-geometry, tab-geometry, judgements, gp5}）与历史
  `out/bench` **16/16 原始 sha 全等**、四曲指标逐项相等；第二遍 bench 16 artifact 逐字节相等。
- **P0 第 2/7 项 标注协议 + 文档裁决**：`docs/annotation-protocol.md`（关系语法/key+bbox 双模式/
  双标+裁决+IAA/locked split/truth 版本隔离）；`tools/relation_gt.py` + `gt-hanabi.json`
  （606 节点/359 边：tab-note 303、tie 56）与 `gt-hanabi-page1.json`（176/111）；
  `docs/plan-measure-score.md` 加 superseded 横幅 + 18 条映射表；spec 草案评审裁决
  （`tie` 节点改 `tie_arc`、status/decision 分层、补 `chord`/`beam_group` 节点、§5.1 节点匹配协议、
  artifact schema、beamGroup 内部分母口径）。
- **P0 第 3/4 项 关系指标**：`src/aiaomr/score/metrics/`（matching/relations/artifact/internal，
  纯 Python 最大权二分、bbox/key 双模式、T_MATCH=0.3、thresholds 多操作点、coverage/acceptPrecision、
  ECE 门槛未达标只报排序分）+ `tools/relation_metrics.py`；手算 fixture/贪心反例/多对一/内部自洽测试。
  三语料内部自洽率（`relations-*-internal.json`）：TAB onset 缺 3/248（花火）、11/396（雨爱）与
  CURRENT 基线完全一致；雨爱未附着头 32/465（6.88%）、无头符干 59/492（11.99%）；梁组不一致
  花火 36/74、雨爱 32/181、ND 4/15（CURRENT 分子 36/32 一致，分母口径差异已注明）。
- **真实关系 P/R（key 模式）**：交付 IR vs truth GT：花火整曲 tab-note **303/303=1.0**、
  tie **56/56=1.0**；页 1 88/88、23/23。同时实证 **指标盲区**：note 级关系满分但真值小节 106/107
  （m92）——拍序/结构错误看不见，必须等 P3a/bbox GT。
- **P0 第 5/6 项 关系落点 + 新机制入指标**：`src/aiaomr/score/structure/`（candidates/graph/relations/
  beam_groups/convert/extract/adapters/pages/dump）+ `tools/structure_dump.py`；class-5 read 构建
  符号图并发 `read.relations`（v1）、verify 写 `judgements.relations`（970 条、0 null score）；
  class-3 首行短路不接线。接线回归：`ir.json` 稳定 sha 不变、gp5 逐字节相同（`f73974b8…`）、
  audit notes=303/pitch=0/bar=0。fail-open（构建异常只 warn 不阻断）。
  `baseline-{v6,yuai}.json` 的 `evidence` 段已纳入 closure/whiteCover、consensus（缺字段带 reason）、
  ink pageQuality、双 cut disagreements、count-glyph reject/conflict。
- **常量登记**：`docs/detectors.md`「其他」表登记 T_MATCH/ECE/操作点/MATCHING_ITEM_LIMIT/
  TIE_RECONSTRUCT_*/MAX_NODES|EDGES_PER_SYSTEM/VIDEO_SCALE_DEG_MAX/DUMP_VERSION（含来源与样本限制）。
- **门禁**：全量 pytest、ruff（src tests）、`code_health`、`check_detector_docs`、`test_layers`、
  `test_code_budget` 全绿；class-3 四曲 16 sha 与历史基线全等（见 `BASELINE.md`）。

**偏差/未完成（写入下一轮输入）**

1. **关系 GT 还差人工标注**：本轮只交协议/worklist/template + truth 可派生 GT；bbox 人工关系 GT
   （head-stem/stem-beam/beam-group/flag-stem/dot-attach/rest-tab）与双标/IAA 未做 → 原始符号图的
   真实关系 P/R 仍无分母；key 模式对原始符号图要等 P3a 出 beat（P1 dump 不伪造 beat）。
2. **P1 候选召回对照未做**（"候选召回不低于旧接受集"）：需要旧接受集导出与逐类对照，排 P2 前置。
3. **性能**：class-5 read 新增串行候选提取约 14.6 s/页（花火 13 系统拼页）；P2/P4 若保留接线
   需进几何池并行或按需跳过（未优化，未进指标门）。
4. **梁组口径**：内部不一致率分子与 CURRENT 一致、分母因分组规则不同；P2 要做组级层数投票，
   合法 8+16 混合仍需人工标注 30–50 组。
5. **成本/校准**：T_MATCH/ECE 无真实关系 GT 校准（标"待标定"）；Hungarian 465 节点量级 11–16 s/类
   （仅 GT 模式，`--internal` 不触发），后续可加稀疏剪枝。
6. 雨爱 truth 待补；`chord-member` 四曲样本 0；TAB 技法（hammer/pull/bend/harmonic/dead）无 edge_type
   承载，等 S-REL-16。

**下一步（按计划顺序）**

1. 用 `ANNOTATION-WORKLIST.md` 做 bbox 关系 GT（先花火页 1/整曲；双人+裁决+IAA）→ 跑 bbox 模式
   真实关系 P/R，冻结 `relations-hanabi-bbox.json`。
2. **P2 梁组一致性**：组级平行梁段投票 → 组内共享时值；用 `judgements.relations`/structure dump
   做对照；雨爱 m13/m15 overfilled 消失或明确 abstain；花火/class-3 不回归。
3. P3a 小节候选约束选择（TAB onset/拍号/tie/梁组；不用 bar-sum 猜）；P3b DP 仅在统计证明需要时做。
4. P4 收口：class-5 切换、旧逐符号决策退役、评测加顺序/关系敏感指标与 risk–coverage。

### 第三轮（2026-11-12，P3a 修几何 + 几何优先受约束合并；Lead + 3 并行 agent）

- **视觉读取**：按用户要求用视觉逐小节读雨爱 37 个坏 bar（`out/tmp/yuai-measure-read/VISUAL-READ.md` + 5 张带号 montage）；结构诊断 `out/tmp/p3a-diag/GEOMETRY-DIAG.md`（R1 stem 列组污染 / R2 16 分休止误分类 / R3 pass2 TAB 丢块 / R4/R5 未做）。
- **修几何（class-5 deg≤24 门控）**：新 `score/locate/staff/stem_columns.py`（核心列还原符干心/斜率 + 二次配对 dx≤1.10 格）→ 雨爱 **stem_missing 24→3、symbols_unknown 24→3、geometry complete 38→45/84、37 坏 bar 中 5 个变 complete（m14/20/29/43/57）**；`rests.py` 视频尺度 16 分休止（两圆点+斜干）识别 → m20/m43 变 32/32、m70 48→42；class-3 不进门控、16 artifact sha 全等。
- **P3a 约束合并**：新 `score/structure/rhythm_parse.py`（硬约束闭集）+ `read_merge.py`（几何优先 → 受约束模型兜底 → 无解 `unreadable` 明确 abstain）；`read.parse` 事件（version=1，counts/reasons/coverage）+ `judgements.readParse`（class-5 才写）。
- **最终端到端（提交 `9947b2d`）**：雨爱 **audit barErrors 37→0**，acceptedGeometry 44 / acceptedModel 3 / abstained 36，coverage **0.566**（IR 音符 421→224，弃权代价必须与 coverage 同报）；花火 v6 page1 51/51 + 88/88、full 303/303、bars 107/107、audit 0/0 不回归（coverage 1.0）；class-3 四曲 16 artifact 原始 sha 全等。门：全量 pytest **763 passed / 31 skipped**、ruff/code_health/check_detector_docs 全绿。
- **未完成（P3a-2）**：R2b 与梁粘连的 16 分休止需拆连通域（当前按红线 abstain）；R5 m24/m60/m67 head 召回打点；R4 m77/m79 升梁组首音；correction 候选膨胀（abstain 小节进候选）；`stage_read.py` 已 395/400 行，下一轮新增前先拆 helper。

### 第四轮（2026-11-12，P3a-2 修几何 + 几何正确率；Lead + 5 并行 agent）

- **正确率参照**：对雨爱 39 个非 complete display 小节建**视觉人工 GT**（`out/tmp/p3a2-gt/gt-39.json`，终稿 sha 983523aa），再做**四轮盲读独立抽检**（先读图后开 GT）：39/39 覆盖，**发现并修正 8 处 GT 内容错误**（m55/64/27/48/54/65/60/70，均为模板复制/休止位置类）；m66 为 acceptedWrong 误报、m16 保留 uncertain。
- **几何修复（全部 class-5 deg≤24 门控）**：新 `rest_video.py`（视频尺度粘连 16 分休止补检 + ♮ 假休止排除）、`dots.py` 视频附点 max side 0.50→0.60 格、`stem_detect.py`/`stem_columns.py` 符干列合并长行程门槛、`beam_layers.py` 少带列并回最近层、`beam_detect.py`+`beam_layers.py` m64 高位 slide 假梁过滤（单端候选背向自由端 >1 梁厚且与同 stem 梁中心距 >3 梁厚才丢；雨爱只丢 1 候选、花火 0）。
- **最终端到端（本轮提交）**：雨爱 audit **pitch=0 / barErrors=0**、notes **380**（P2 421 → P3a 224 → 本轮 380）；`read.parse` acceptedGeometry **67** / acceptedModel 3 / abstained **13**、coverage **0.8434**；最终 GT verify **accepted 28 / exact 28 / acceptedWrong 0 / rate 1.0**（修前 0/0/0）。花火 v6：page1 51/51+88/88、full 107/107+303/303、bars 107/107、audit 0/0；**beatLevel 105/107（m55/m92），m55 为并行梁判据下游 parse-merge 变化引起的已知 canonical 回归**（页面级指标全对，P3a-3 在 relations/merge 域确认）。class-3 四曲 16 artifact raw+stable sha 全等。门：全量 pytest **774 passed / 31 skipped**、ruff、code_health 0、check_detector_docs 全绿。
- **开发语料**：用户提供 **Stay With Me** 12 张 class-5 截图，已接入 `out/tmp/stay-with-me/`（locate 1 拼页/30 systems/121 物理框/deg 14.75；117 张 4× 小节裁片 + `gt-dev.json`（display 1–11 GT 种子，sumTicks 全 32））；拼页两处已知缺陷（sys7 重复 4 框、display 112–114 被拼缝裁掉）留作回归样本；UI 黄高亮/播放头对 locate 无可见影响，ink/字形级使用建议按 overlay 当无证据。
- **未完成（P3a-3）**：m54/m65 第二层梁丢失、m70 rests 误检、m68 stems direction=None、m60/m67 head 召回（页面冲淡区）、m52/m9 拼缝/页面质量、m72 梁组冲突保持 abstain、m16/m24 低置信保持 abstain；correction 候选膨胀与 `stage_read.py` 行数预算仍待处理。

### 第五轮（2026-11-12，class-5 滚动拼页 offset/seam 修复；Lead + p2-eval）

- **问题**：用户指出 Stay With Me 的 display 112–114 明明在截图里却被拼页吞掉。Lead 复算 12 帧相邻相关，发现旧 `estimate_offsets`（行投影全局峰/fallback）有 6 对偏移错：2→3 1208→963（+245，造成 system7 重复粘贴 4 框）、3→4/6→7/8→9/9→10 分别偏 194–211、10→11 1006→1170（−164，接旧 seam 切穿 112–114 系统）。11→12 的 210 经 NCC/窄带模板复核**是真峰**（Lead 初判有误，已更正）。
- **修法**（`src/aiaomr/score/class5/scroll.py`，398 行，事件/缓存 schema 不变）：行投影 top-6 候选 + 小重叠帧底/帧顶窄带 `cv2.matchTemplate` 候选 + 全重叠区 NCC（2× 粗搜 + 全分辨 ±2，阈值 0.80）整数微调；兼容闸：旧 legacy seam 未切穿墨迹（两侧暗像素≤4）就原样返回（花火/雨爱逐字节不变），只有切穿才用校验 offset；seam 仅在切墨时移到 ±160 行内最近"两侧全白行"。新增 `tests/score/test_class5_scroll.py`（6 用例，含周期性假峰/seam 切穿/SWM 真图）。
- **验证（Lead 亲跑）**：Stay With Me 12 帧 → **30 systems / 120 物理框**（display 123−3 个 4 连休框=120，无重复块，112–114 恢复，号链 113/114 读出）；花火 v6 page sha `c457b1d3…`、雨爱 page sha `e109d579…` 均与 canonical **逐字节一致**（13/69、17/84）；全量 pytest **780 passed / 31 skipped**、ruff、code_health 0、detector docs 绿。
- **已知/待定**：112 号仅缺号链锚点读出（`number_no_barline`，页面/系统已恢复；号链模块不在本次写作用域）；雨爱旧 5→6 fallback 58px 误差为守 page sha 未修（记录为已知风险，若允许改 page sha 可下一轮修正并重冻基线）；SWM locate 的 offset 校验约 15s（小重叠帧），yuai/v6 0.6–0.7s。

### 第六轮（2026-11-12，P4 语义/证据/自适应；Lead + 4 并行 agent）

- **拼页修复**（`7db6110`）：class-5 滚动拼页 offset/seam 修正 → Stay With Me 30 systems/120 框（display 1–23 完整、112–114 恢复、system7 重复消除）；花火/雨爱 page sha 逐字节不变。
- **SWM OOD 几何第一批**（rhythmwire）：视频尺度 S 形四分休止 / 八分休止 1px 左凸 / header hollow 补扫（d10）/ 贴连 16 分补头（d6）→ SWM complete 32→52（43.3%）、seed expanded 10/11、reliable acceptedWrong 0（seed）；雨爱/花火 head 计数 delta 0（只 d10/d6 目标 +1）。
- **拍号 2/4**（task-25）：class-5 印刷拍号检测（box25=2/4、box63=2/4）+ skeleton box 域表 + assemble box→IR 映射 → SWM complete 52→54（45%）且 d28 逐拍全等；雨爱 IR 逐字节不变、class-3 16 sha 不变。
- **语义/结构裁决**（parse-core task-23/27）：新 `structural_score.py`（锚定硬约束 + 结构分 + `rank_key` + top-K + margin + 单候选锚定 veto），beat x/token L3 旁路透传；雨爱 read.parse 67/3/13 coverage 0.8434、**GT 28/28/0**；花火 page1 51/51+88/88、full 303/303、audit 0/0、**beatLevel 106/107（m55 回归消失，beatDiff 仅 m92=canonical）**；class-3 16 sha 不变。SWM attack 口径错读 2→1（d19 因 tie 无源被 veto）；d18 经证明在 onset 间距证据上不可分（符号级误读）→ 转检测线。
- **符号互相举证 pilot**（structure task-26）：`symbol_evidence.py`（确定性定点迭代）——`missing_head` 候选在雨爱 GT stem/head 类 4/10 命中、非 GT 0/29 误报（新增召回价值最明确）；无头 stem/低可信只作审核；stem 长度实测有头 median≈3.6 格、无头≈2.0 → SAFE=3.0/MIN=2.5。
- **形态宽分布自校准**（beamgroup task-24）：`appearance_calibration.py`（median/MAD → 宽支撑软分、样本<8 回落、class-3 不接线）+ stem 长度软验证接线；三语料分布实测（beam 厚 .47–.88 跨字体差异大）；行为只接 stem 长度，其余家族观测/软排序；SWM 读数与基线逐小节 0 diff（无新增误检）。
- **已知回归/接受项**：SWM d18 同族 5 处（`beam_layers:0+flag_hooks≥2+dot:1`；根因单八分旗标被读成 3 钩 + 旗尾脱离墨点被当附点）——按用户口径记为已知/接受，雨爱/花火同族 0、无新增；SWM 完整 e2e 缺 stub replay 夹具（用离线装配证明 IR `[(1,4,4),(28,2,4),(29,4,4),(66,2,4),(67,4,4)]`）。
- **最终门禁**：全量 pytest **839 passed / 31 skipped**（含 tests/corpus 42 passed/28 skipped）、ruff、code_health 0、check_detector_docs 绿；class-3 四曲 16 artifact raw+stable sha 全等。
- **未完成（P5/后续）**：SWM 剩余 overfilled 27/underfilled 29/beam_group_conflict 9/stem_missing 2（部分结构层可处理）；missing_head recall wiring（task-29）；head-anchored stem→flag/beam 顺序检出 pilot（task-28）；SWM GT 只覆盖 1–30（后 90 小节需扩 GT 或 truth）。

### 第七轮（2026-11-12，P4 收尾：head-anchored 检出 pilot + missing_head 证据接线）

- **task-28（head→stem→flag→beam 顺序检出 pilot，负结果）**：head-anchored stems 相对现有全图扫描 **precision 100%、pilot 独有 0**，但**无新增召回**（headed 召回 SWM 85.6%/雨爱 91.5%/花火 85.2%，漏短干/偏移 >0.6 格）；flag 孤立性先验单独重建**过报严重**（雨爱 54 vs 5 ≈10×，梁组欠分割 38–51%）；近水平先验本身无合法反例（|dy/dx|≤tan30° 成立），瓶颈在梁分段/端点裁剪；pilot 代码已移出产品文件（`stem_columns.py` 恢复 HEAD），仅留 dev-only 报告/数据（`out/tmp/p4-fix/head-anchor/`）。**结论：不替换现有全图列扫描；orphan 干证据化也不做（收益低）。**
- **d18 复核更正**：最终树 display18=system3/box15 仍读成 `32nd + dots=1`（evidence `beam_layers:0,flag_hooks:3,dot:1`），**已知回归仍在**（此前"已不存在"的说法是 box 映射错误），继续按用户口径记为已知/接受。
- **task-29（missing_head 审核位接线，已接产品但只加字段）**：新 `score/structure/symbol_evidence.py` 适配层 + `read.evidence` 事件 + `judgements.readEvidence`（只加字段，不改 IR/决策）；雨爱 e2e **IR 逐字节不变**、GT 28/28/0、read.parse 67/3/13 coverage 0.8434、`missingHeads=8`（与 pilot 一致）；花火 page1 51/51+88/88+audit 0/0、beat 106/107；class-3 无字段/无事件、16/16 sha；SWM 离线 missing_head=16。**代价**：证据链重复跑一遍逐系统检测（~11s/页，class-5），优化方案（复用 read.relations 提取通道）待定。
- **最终门禁（本轮）**：全量 pytest **845 passed / 31 skipped**、ruff、code_health 0、check_detector_docs 绿；class-3 四曲 16 artifact raw+stable sha 全等。
