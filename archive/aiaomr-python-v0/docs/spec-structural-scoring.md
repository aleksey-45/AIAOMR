# AIAOMR 结构符号评分规范（草案，2026-11-11）

> **状态：草案 v2，Lead 已评审（2026-11-11）；待并入 `docs/spec-v3.md`。**
> 本文件定义"符号候选/关系边/分数/阈值/指标/弃权"的契约，不直接改 `docs/spec-v3.md`。
> 评审结论：① 边契约/两层分数/阈值生命周期/关系指标四条主干保留；② 裁决两处二义——
> §1.1 的 `tie` 节点改名为 `tie_arc`（视觉弧候选），`tie` 只作 §1.3 的关系边；`beam_group`
> 补为节点；§1.2 的 `status` 明确为图层的 support/negative/neutral，决策层的
> accepted/abstained/conflict 用独立字段 `decision`；③ §5.1 补节点匹配协议与 artifact 字段。
> 并入位置：§2.11（staff 符号/节奏）、§5.2（固定常量）、§6.1（不变量）、§9.2（评测指标）；
> 并入前，与 `docs/spec-v3.md` 冲突时以 spec-v3 为准。

## 0. 结论先行

1. **分数分两层，不合并成"概率"**：intrinsic（局部字形分）只排序；contextual（关系分）只消歧；接受由"唯一一致解 + 硬约束"决定。
2. **关系边必须有契约**：`{edge_type, status, score, margin, evidence}`；禁止只输出 bool 的关系边。
3. **硬约束不参与加权**：TAB 弦/品/pitch、onset、拍和、tie 连续、互斥、梁组一致性是硬约束/强证据。
4. **每个关系独立指标**：节点匹配后再算 edge P/R；报 PR 曲线/risk–coverage，不只报单阈值准确率。
5. **TAB 是一等证据**：缺外部基线，指标自定义；TAB presence 可否决休止，空档不能当反向真值。
6. **truth 只评分**：不进入拟合/阈值选择；参数按来源/曲/页切分，真实页只验收。

## 1. 数据模型

### 1.1 符号假设

```text
SymbolHypothesis:
  kind:      node 类别闭集
             （head/stem/beam_segment/beam_group/flag/rest/dot/accidental/tie_arc/tab_block/chord）
  bbox:      规范化坐标
  score:     0..1，排序分；不是概率（未校准不得称 confidence/probability）
  margin:    top1 - top2；无第二候选为 None
  status:    accepted | abstained | conflict
  evidence:  具体来源（模板/NCC/kNN/几何/上下文）
```

**`tie` 的二义裁决（2026-11-11）**：节点只保留视觉原始字形候选 `tie_arc`（弧线候选，带
score/margin）；`tie` 是 §1.3 的关系边类型（前后音符/符头之间的连接），由 `tie_arc` 与
符头端点共同支撑，不得把两者混成一个字段。`beam_group` 是组级节点（§1.3 的 `beam-group`
边端点），不是新的检测器字形。

### 1.2 关系边

```text
RelationEdge:
  edge_type: 闭集（见 §1.3）
  source_id / target_id
  status:    support | negative | neutral      # 图层：这条边是否被证据支持
  decision:  None | accepted | abstained | conflict  # 决策层：系统级约简后的结果
  score:     0..1，排序/复审用；不是概率
  margin:    None | top1-top2
  evidence:  命中距离/覆盖/梁段/弦品等
```

**禁止只输出 bool 边**；至少带 `edge_type/status/score/evidence`。`status` 与 `decision`
必须分开（评审裁决，2026-11-11）：图层只回答"证据支不支持这条边"，决策层在系统/小节范围
约简后才给出 accepted/abstained/conflict；两层不得共用一个字段。

### 1.3 边类型闭集

| edge_type | 端点 | 语义 |
|---|---|---|
| `head-stem` | head ↔ stem | 符头-符干附着 |
| `stem-beam` | stem ↔ beam_segment | 符干-梁段附着 |
| `beam-group` | beam_segment ↔ beam_group | 梁组包含/同层 |
| `flag-stem` | flag ↔ stem | 符尾贴符干自由端 |
| `tab-note` | tab_block ↔ head | onset/弦/品/技法（`note` 是 IR 概念；关系层节点只用 `head`） |
| `rest-tab` | rest ↔ tab_block | TAB 与休止互斥；**TAB 空档是隐含负例，不造节点/边**，正例只标 rest 与同位置 tab_block 的冲突 |
| `dot-attach` | dot ↔ head/rest | 附点附着到宿主 |
| `tie` | 前后 head/note | tie 链（`tie_arc` 只作弧线证据） |
| `chord-member` | head ↔ chord | 同 onset 弦集合（`chord` 是虚拟 onset 节点） |

**端点合法性**：边只能在 §1.4 允许的 class-pair 之间连；`tie_arc` 节点只连 `tie` 边，
不冒充 `tie` 关系本身；`beam_group` 只由 `beam-group` 边与 `beam_segment` 相连。

### 1.4 关系语法与关系 GT

- **关系语法**：`edge_type` 只是类型，还必须定义允许的 class-pair（如 stem↔head、beam_segment↔stem、flag↔stem 自由端）、方向、无环约束、alternative/exclusion（同一 glyph 的竞争解释）与系统级约简顺序；不能任意两点连边。
- **状态分开**：图层的 `support/negative/neutral` 表示关系种类；决策层的 `accepted/abstained/conflict` 表示结果，两者不能混成一个 status。
- **关系 GT**：关系 P/R 不能由 note-level truth 推导；需人工标注至少 1 页/关系 ≥30 组，双人标注 + 裁决 + IAA，并按 writer-independent/来源切分。没有关系 GT 时只能报内部自洽率（如未附着头率），不得冒充 P/R。
- **两种 GT 来源**：① `bbox` 模式（人工标注视觉关系：head-stem/stem-beam/beam-group/flag-stem/dot-attach/rest-tab）；② `key` 模式（truth GP5 可机械派生：tab-note/chord-member/tie，键 = `measure/beat/string/fret`）。两者都按 §5.1.1 匹配，但**不得混合成同一个指标分母**；协议与字段见 `docs/annotation-protocol.md`。
- **机械 GT 与人工 GT 的分工**：key 模式由 truth 派生（`tools/relation_gt.py`），按协议做 20% 抽检后可报 P/R 并标 `source.kind=truth_gp5`；bbox 人工 GT 必须双标+裁决+IAA 后才能报 P/R。两种 GT 不能共用同一分母/同一页面同一次调参。
- **truth 版本**：同一曲存在多份 truth（如花火用户修正版 vs corpus 冻结版）时，小节级内容可能不同（实测 18 小节差异），**每份 GT 单独锁定 sha 与分母**，不同版本之间不得混算。

## 2. 关系规则

### 2.1 硬约束（不参与加权）

- 拍和 = 拍号（含 multiRest 规则）；
- TAB onset 数 = 发声音符数；TAB string/fret + 调弦 = pitch；
- tie/slide 链连续；tie 后半不得当新 attack；
- 同位置 TAB presence 否决休止候选；
- 同 onset 弦集合 = 和弦 membership；
- 梁组层数一致性（组内共享；合法混合需单独标注判据）。

### 2.2 软证据

- 头-干附着分（dx/dy 归一化、端点覆盖、长干标记）；
- 梁段/梁组一致度；
- 符尾钩数候选分；
- 附点字形分、附点-宿主附着分；
- tie 命中分/margin；
- 休止字形分与 TAB 冲突分。

软证据只做**排序/复审/消歧**；不能加权平均成"总分"直接接受/拒绝。

### 2.3 贝斯/吉他 TAB 专项

- TAB block 带 `x/string/fret/technique/score/margin`；弦数按配置（4/5/6/7）；
- `0` 品是有效音；`X` 闷音、泛音、击勾弦是闭集；
- TAB 空档只约束休止范围，不证明休止；TAB 缺失不能当"没有音"；
- TAB 关系无外部基线，指标先在人工核对集上测 precision。

## 3. 分数语义与接受

1. `score` 是排序分，不是概率；未校准只能写"分"。
2. intrinsic 分只用于候选保留/排序；contextual 分只用于消歧。
3. 接受规则：硬约束 + 唯一一致候选分配；多解/无解 → abstain。
4. "总分"（若保留）只能是复审排序分，不得作为接受判据。
5. 每个被接受的符号/关系必须能追溯到 evidence；无法追溯 → abstain。

## 4. 阈值与校准

### 4.1 阈值生命周期

- 符号/关系阈值只允许出现在 `configs/thresholds.toml`（或已登记常量），字段：

```text
value / edge_type / source(synthetic|heldout_page) / samples
/ accept_precision / coverage / owner
```

- 禁止 truth 选阈值；禁止同页既调参又报指标。
- 代码常量需在 `docs/detectors.md` 登记；无登记不得上线。

### 4.2 校准

- 校准对象必须明确：如"边存在"或"小节 clean"二分类；
- 样本足够才做温度缩放/等渗；否则只报排序分与 coverage；
- 校准质量用 ECE/reliability；样本量不足不报"已校准"；
- 按来源/曲/页切分 train/val/held-out。

## 5. 指标

### 5.1 关系级指标

先匹配节点（检测结果 vs truth），再在匹配后的边上算指标；**匹配误差不能算到 assembly 头上**。

#### 5.1.1 节点匹配协议（2026-11-11 定稿）

- **类别映射**（检测 kind → GT kind）：
  `head→head`、`stem→stem`、`beam_segment→beam_segment`、`beam_group→beam_group`、
  `flag→flag`、`rest→rest`、`dot→dot`、`accidental→accidental`、`tie_arc→tie_arc`、
  `tab_block→tab_block`；跨类不匹配（近似类如 head↔rest 一律不算命中）。
- **两种匹配模式**（GT 来源不同）：
  1. `bbox` 模式：GT 带 bbox（人工标注/合成真值）。权重 = **class-aware IoU × 检测 score**
     （IoU < `T_MATCH` 的配对视作不可行；`T_MATCH` 初值由 P0 报告登记 `docs/detectors.md`，
     代码常量名 `T_MATCH`）；用**最大权二分**（匈牙利算法，纯 Python，不引 scipy）求全局最优，
     不用贪心；权重相同按 `(检测 id, GT id)` 字典序定序，保证确定性。
  2. `key` 模式：GT 来自 truth GP5（无 bbox，只有 `measure/beat/string/fret`）。以
     `(measure, beat, string, fret)` 精确键匹配（字段可缺省但必须在 GT 里声明）；同键多候选时
     再按 x 距离与检测 score 定序。**两种模式不得混算同一指标**，artifact 里记录 mode。
- **未匹配处理**：未匹配的检测节点 = FP；未匹配的 GT 节点 = FN；两者都进入分母。
- **多对一/一对多**：和弦（同 onset 多个 head）按 head 逐对匹配；`chord` 为虚拟 onset 节点，
  bbox 模式不参与 IoU（用"已匹配成员 head 的交集"做最大权二分），key 模式按 `(measure,beat)`
  匹配；`beam_group` 允许"一个组节点 ↔ 多个 `beam_segment`"的一对多，但一条 `beam-group`
  边仍是一对一端点。GT 与检测必须同层标注（组和段都标），只标一边会导致全 FN/FP。
- 匹配结果落 artifact：`matching.mode/T_match`、`nodes.{matched,tp,fp,fn}`、
  `unmatchedDetections[]`/`unmatchedTruth[]`（id/kind/bbox/key；`MATCHING_ITEM_LIMIT`=50 截断
  并写 `*Truncated`）、`multiToOne{chordStructural,beamGroupFanIn}`，供人工复核。

#### 5.1.2 边指标

- 用节点匹配把检测节点 id 映射到 GT id，映射不上的检测边记 FP；然后对每个 `edge_type`
  算 `tp/fp/fn`、`precision/recall/F1`、分母（`denominators = {detected, truth, matched}`）。
- 至少报两个操作点 + PR 曲线或 risk–coverage：按边 `score` 扫描（≥3 个阈值）输出
  `thresholds[] = {score, precision, recall, tp, fp, fn}`；不同操作点不得只报最好的那个。
- relation-specific：head-stem 未附着头率/无头符干率、beam-group 一致率/组归属 P-R、flag 钩数 P/R、TAB-note onset 命中率/弦集合/pitch 一致率、rest-TAB 冲突率、tie 链 P/R、
  附点宿主匹配后的 P/R、附点数 0/1/2 准确率、附着率、时长混淆矩阵、休止类别 P/R、
  误休止率、漏休止率、休止时值混淆、多小节休止段数/计数。
- **无 GT 模式**：只能报内部自洽率（未附着头率、无头符干率、梁组不一致率、flag-stem 附着率、
  TAB onset 命中率、rest-TAB 冲突率），artifact 里 `gt: null`、`internal: {...}`；
  **不得把内部自洽率写成 P/R**。
- **梁组内部自洽口径**（2026-11-11 定）：组 = `beam-group` 边的 **support + neutral** 端点
  （不一致组由检测器标 neutral，若只统计 support 边会把不一致组整组过滤、指标恒 0）；
  `stem-beam` 入射计数只用 support 边；`inconsistent` = 组内各符干入射梁段数不唯一；
  `rate = inconsistent / evaluable`。分母必须报（组数/evaluable 组数），且与 P2 的组级
  层数投票口径分开记录，不得混算。
- **P2 组级层数投票口径**（2026-11-11 补充，S-REL-4）：组 = 共享符干的梁段 + **平行兄弟组**
  （x 重叠 ≥ `BEAM_GROUP_OVERLAP_RATIO`、梁中心 y 差在 `BEAM_GROUP_LAYER_GAP_DEG` 带内；
  视频尺度端点裁剪会导致同一组的两层梁各只接一根符干，必须按组合并）。组内每根梁的覆盖
  = 原接符干 ∪ 组内符干 x 落在 `[x0-END_TOL, x1+END_TOL]`（`BEAM_GROUP_END_TOL_DEG`）者
  （补偿端点裁剪；合法部分梁的缺口是一整根符干间距，远大于该容差，不会被吞）；**互补覆盖
  规则**：合并组恰由两个"各一根梁"的初始子组构成时（端点裁剪把同一梁组的两层各切到一根
  符干的精确形态；单独一根梁成组 = 没有主梁的钩、不能独立成立），两根梁互为补齐层、覆盖
  组内全部符干（每干层数 = 组内梁数）；`[2,1]` 等多层组合仍只走 `END_TOL` 容差。
  每符干层数 = 覆盖它的梁数。分类：
  `uniform`（各干层数相同）、`legal_mixture`（层数不同，但按"到自由端距离"排序后每干覆盖的
  rank 是前缀、各 rank 覆盖符干集合连续且逐层嵌套——如合法 16+16+8）、
  `conflict`（不满足上述条件，或梁覆盖符干不连续）；**conflict 组的符干时值必须 abstain
  （`beam_group_conflict`），不得按入射计数猜**。指标：`classification.{uniform,legal_mixture,
  conflict,missing}`、`conflictRate = conflict/evaluable`、`layerRate = 1 - conflict/evaluable`
  （evaluable = 非 missing 组数；无 token 的旧 artifact 记 missing，两个率为 null）。

#### 5.1.3 artifact 字段（`relations-{corpus}.json`）

```text
{
  version, corpus, mode: "bbox|key|internal", generator,
  gt: {path, sha256} | null, gtScope: {edgeTypes[], complete}, gtComplete,
  source: {inputSha256, codeState, cacheVersions, generatedAt},
  matching: {mode, T_match, nodes: {matched, tp, fp, fn},
             unmatchedDetections[], unmatchedTruth[],
             unmatchedDetectionsTruncated, unmatchedTruthTruncated,
             multiToOne: {chordStructural, beamGroupFanIn}},
  nodes: {matched, fp, fn, precision, recall, byKind:{<kind>: {...}}},
  matched, tp, fp, fn, denominators: {detected, truth, matched},
  thresholds: [{score, tp, fp, fn, precision, recall, f1, coverage, acceptPrecision}],
  edges: {
    operatingThreshold,
    byType: {<edge_type>: {scored, matched, tp, fp, fn, precision, recall, f1, detected, truth,
                           denominators, duplicates, unscored,
                           detectSide: {edges, support, negative, neutral, accepted, abstained, conflict},
                           thresholds[]}},
    micro: {tp, fp, fn, precision, recall, f1, ...},
    macro: {precision, recall, f1, typesInMacro}
  },
  coverage: {decisions: {accepted, abstained, conflict}, items, ratio},
  acceptPrecision: {accepted, correct, value},
  ece, calibration: {object, samples, minSamples, bins, ece, status, reason},
  internal: {...},                         # 同一 artifact 可带，便于诊断；不得冒充 P/R
  samples: {detectNodes, gtNodes, detectEdges, gtEdges, supportEdges, thresholdPoints}
}
```

- `mode="internal"` 表示无 GT：此时 `gt=null`、`edges/thresholds` 为空，只报 `internal` 自洽率。
- `edge_type` 不在 `gtScope.edgeTypes` 内或 `gtComplete=false` 时，该类型 `scored=false`、
  `tp/fp/fn/denominators=null`，只报 `detectSide` 与 `reason`（防部分标注导致 FP 虚高）。
- **coverage 口径**：`accepted / 检测方全部关系边`（分母含 support/negative/neutral/conflict 各态）；
  `acceptPrecision = 被接受预测中正确比例`（= micro precision）。
- 阈值点至少 3 个：`0.0`（accept-all 锚点）、`0.5`（固定工作点）、`1.0`（accept-perfect 锚点）
  加自动扫描的 support score 级；逐 edge_type 各有一组，不许只报最优操作点。
- ECE 样本 < `ECE_MIN_SAMPLES`（=100，10 箱 × 每箱 ≥10）时 `ece=null`、
  `calibration.status="not_calibrated"`，只报排序分与 coverage，**不得写"已校准"**。

指标命名与分母口径沿用 §5.3 基线；同一 artifact 只能对应一个 locked split，**禁止**同页
既调参又报指标。

### 5.2 系统级指标

- coverage：accept/复审/abstain 比例；
- accept precision：被接受部分中正确比例；
- ECE（样本足够时）；
- 现有 alignment/string_fret/pitch/bars 保留，但必须补顺序/关系敏感指标：
  - 拍级 alignment（拍序+时值）；
  - tie/chord/rest/beam 组；
  - m92 类型（四指标满分但拍型错）作为回归用例。

### 5.3 基线（2026-11-11）

- 花火 v6：四项交付指标全 1.0，但 truth 小节 106/107（m92 拍型错）→ 指标盲区证据。
- 雨爱：465 heads / 493 stems / 30 未附着头（6.5%）/58 无头符干（11.8%）/75 tie/5 flag（含 score 0.184）。
- 梁组“组内入射数不一致”：雨爱 32/143=22.4%，花火 v6 36/63=57.1%。
- TAB：雨爱 11/396 onset 无头、80/465 头无 anchor（17.2%）；v6 3/248、54/299。
- 附点/休止：雨爱 41/20、v6 65/11；`DotMark`/`RestMark` 无 score、无 P/R；rest-TAB 冲突仅临时定义（0/20、0/11）。
- 现有报告仍缺 accept precision/coverage/ECE/relation P-R。

### 5.4 可复现与切分

- **canonical metrics artifact**：固定 `baseline-{corpus}.json`，至少含 `{inputSha256, frameShas, artifactShas, cacheVersions, codeState(consensus/dual-cut/ink/count-glyph), metrics}`；同一指标对比必须同代际，否则先重冻。
- **locked held-out split**：按曲/页/来源锁定，记录 sha；验收页不参与任何阈值/权重/校准选择；同页既调参又报指标一律无效。
- **指标产物**：`relations-{corpus}.json` 至少含每边 `{matched,tp,fp,fn,precision,recall,denominators,thresholds}`，以及 coverage/accept precision/ECE；保存生成脚本与样本量。

## 6. 弃权层级

允许在以下层级弃权，并记录 reason：

- 音符/拍：符号分不足、关系冲突；
- 小节：拍和/梁组/tie/TAB 约束不唯一；
- 系统：归一化/版面失败；
- 页面：输入质量门失败。

弃权不是失败；报告必须给 coverage 与 accept precision，不能只报准确率。

## 7. 归一化前提

- canonical deg 重采样、谱线网格拟合、系统坐标归一；
- 不在每个窗口重估阈值/二值 cut 作为语义决策；
- 归一化残差超限 → 该系统 abstain；
- 归一化不改变硬约束；它只保证外来渲染落入同一坐标/尺度。

## 8. 未解/风险

1. 和弦 onset 样本为 0：`chord-member` 指标暂不可测，需补页。
2. 梁组“合法 8+16 混合”与错连需人工标注 30–50 组后才能定一致率口径。
3. 花火 v6 存在两份不一致产物（e2e audit bar=2 vs preview bar=0，gp5 大小不同），需固定 canonical metrics artifact。**（2026-11-11 已定位：preview v6 与 `out/tmp/e2e/v6c` 同一代运行，`v6` 是更早代际；P0 canonical 以当前代码重放为准，见 `out/analysis/structural-scoring/BASELINE.md`。）**
4. TAB 关系无外部基线；指标必须自定并在人工核对集验证。
5. A2（模型 pitchClaim vs TAB）与 staffPitchDisagree 口径不同；机器值覆盖会掩盖关系错误，需要独立指标。
6. 校准样本量：四曲/两页只能当初始值，不能报"已校准"。
7. 关系 GT 缺位：当前只有 note-level truth，关系 P/R 无分母；需按 §1.4 标注。
8. 基线代际漂移：v6 的 stitch cache 版本与当前代码不一致；未重冻前不能跨代际比较。
9. 合成 GT 与人工复核闭环缺失：合成退化只能做压力测试；review 队列/标注回写/provenance 未定。
10. 文档冲突：`docs/plan-measure-score.md` 的 0–100 总分/A6/A8 口径需标 superseded；spec §1.1 tie 节点 vs §1.3 tie 边二义需定稿。**（2026-11-11 已裁决：§1.1 节点改 `tie_arc`、`tie` 只作 §1.3 边、§1.2 拆 status/decision；旧设计稿由 P0 任务标 superseded。）**

## 9. 验收与迁移

- 验收门见 `docs/superpowers/plans/2026-11-11-aiaomr-v3-structural-rhythm.md` G0–G4。
- **替换而非并行**：结构路径通过后直接切 class-5 并删除旧语义决策；不保留长期 fallback。
- class-3 在新路径验收前保持字节不变；迁移完成后共用同一套 primitives/关系契约。
- 本规范评审通过后并入 `docs/spec-v3.md`；`docs/detectors.md` 只登记具体数值和来源。
- **P0 落地状态（2026-11-11）**：本规范 §1.1/§1.2/§1.3/§1.4/§5.1 已按评审裁决修订；
  关系 GT 协议见 `docs/annotation-protocol.md`；canonical 基线见
  `out/analysis/structural-scoring/baseline-{v6,yuai}.json`（重冻后）；关系指标产物见
  `relations-{corpus}.json`。并入 spec-v3 的版本号与章节映射在 P4 收口时统一做。

## 10. 参考来源

外部调研的完整清单/许可证结论见 `out/analysis/structural-scoring/EXTERNAL.md`；本规范只借概念，
不引第三方代码/数据。关键来源（访问 2026-11-11）：

- Audiveris Glyph/Inter、SIG、Constants、Tablature（AGPL，只读文档）：
  <https://audiveris.github.io/audiveris/_pages/tutorials/main_concepts/glyph_inter/>、
  <https://audiveris.github.io/audiveris/_pages/guides/advanced/constants/>、
  <https://audiveris.github.io/audiveris/_pages/guides/specific/tablature/>
- MUSCIMA++（primitive + 关系图、writer-independent 切分；数据集 CC-BY-NC-SA，不引数据）：
  <https://ufal.mff.cuni.cz/muscima>
- 关系级评估 Match+AUC（先匹配节点、再评边、PR-AUC）：
  <https://arxiv.org/abs/2409.00316>
- Selective classification / risk–coverage：
  <https://arxiv.org/abs/1705.08500>；hierarchical：
  <https://neurips.cc/virtual/2024/poster/93110>
- 校准/ECE（温度缩放）：
  <https://arxiv.org/abs/1706.04599>
- TAB OMR 现状（无关系图/节奏指标；数据集 NC，不引数据）：
  <https://zenodo.org/records/22042921>
- Smashcima/SMuFL（合成退化思想/字形命名；不引字体/依赖）：
  <https://pypi.org/project/smashcima/>、<https://www.smufl.org/>

## 6A. P3b-lite 结构/语义裁决常量（2026-11-12）

> 实现：`score/structure/structural_score.py` + `rhythm_parse.py` + `read_merge.py`（class-5 才接线；class-3 字节不变）。
> 定位：外观分只作候选排序；接受/弃权由语义硬约束 + 结构一致性分决定；`rank_key=(硬约束全过, 锚定状态, -结构分, -外观分, 确定性 id)`。

**权重/阈值常量**（集中模块顶部，便于 few-shot 校准）：
- `W_DIGIT_FRET = 1.0`：TAB 数字 ↔ 弦/品一致性分量权重；
- `W_BEAM_LAYERS = 1.0`：evidence token 梁层/符尾钩数 ↔ 时值分量权重；
- `W_ONSET_SPACING = 0.5`：attack 间 (px/tick) 比值稳定性分量权重（软，不 veto）；
- `W_RIFF = 0.0`：跨小节重复 riff 一致性（只读统计，暂不进决策）；
- `STRUCT_MARGIN = 0.10`：同源 top1−top2 结构分差小于该值 → `ambiguous_candidates` abstain；
- `MAX_CANDIDATES = 4`：候选 top-K 截断（超限以 `truncated:n>k` evidence 记录）；
- `ONSET_SPACING_RATIO_TOL = 0.5`：相邻 attack 的 px/tick 比值偏离中位数的容忍比例。

**硬约束 violations（闭集 7 码）**：`sum_mismatch`、`duration_unknown`、`empty_beat`、`rest_with_notes`、`tab_onset_mismatch`、`tie_broken`、`unanchored_head`。
**软证据码（不参与 veto）**：`STRUCTURE_CODES = {onset_spacing_mismatch}`。
**abstain reasons（闭集 2 码）**：`no_valid_candidate`、`ambiguous_candidates`。
**锚定规则**：head↔TAB 攻击数一致；发声音无 TAB 数字且非 tie 延续/非闷音 X → `unanchored_head`（单候选也 veto）；tie 连续性含跨小节，邻居缺失不猜；同签名（拍序/附点/休止/tie 全等）两源=共识接受；跨源平局保留几何主判（tie-break），同源近平局 abstain。
**证据 token**：`candidate:<source>:rank<k>:score<x>`、`detail:<source>:<token>`、`margin:<x>`、`onsetSpacing:k/n`。
**注意**：`structural_score.py` 已达 400 行预算，下一次新增前需拆分（常量表抽独立模块 + facade re-export）。

## 6B. read 证据审核位（P4-evidence-wire，2026-11-12）

- 事件 `read.evidence`（version=1，class-5 only）：`systems`、`missingHeads`、`missingByReason`（当前 `tab_digit_without_head`）、`missingDigits`、`penalties`、`lowCredibility`、`convergedSystems`、`rounds`、`truncated`、`path`、`wallMs`。
- `judgements.readEvidence`（version=1，class-5 only；只加字段）：上述计数 + `missingHeads[]`（system/page/measure/x/y/tabX/reason）+ `systemsDetail[]`。
- 语义：missing_head 是**审核/召回位**，不静默补音、不改 IR accepted beats；credibility/无头 stem/长度边只作排序/审核；无支撑梁不接。
- 常量（`score/structure/symbol_evidence.py`）：`MAX_MISSING_PER_SYSTEM=64`、`MAX_SYSTEMS_PER_PAGE=128`、`READ_EVIDENCE_VERSION=1`；节点/边 caps 沿用 `graph.py` 的 `NODE_CAP=800`/`EDGE_CAP=1600`；证据权重沿用 task-26（`SUPPORT_WEIGHT=0.6`、`PENALTY_*`、`TAB_MATCH_DX_DEG=0.9`、`ATTACH_DX_DEG=0.9`、`STEM_LENGTH_*`、`MAX_ROUNDS=3`、`LOW_CREDIBILITY=0.75`）。
- class-3：不检测、不发事件、不写字段（实测 0 条）。
