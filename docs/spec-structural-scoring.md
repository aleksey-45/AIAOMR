# AIAOMR 结构符号评分规范（草案，2026-11-11）

> **状态：草案，待评审后合并。**
> 本文件定义"符号候选/关系边/分数/阈值/指标/弃权"的契约，不直接改 `docs/spec-v3.md`。
> 评审通过后按以下位置并入权威规范：
> §2.11（staff 符号/节奏）、§5.2（固定常量）、§6.1（不变量）、§9.2（评测指标）；
> 在此之前，与 `docs/spec-v3.md` 冲突时以 spec-v3 为准。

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
  kind:      node 类别闭集（head/stem/beam_segment/flag/rest/dot/accidental/tie/tab_block）
  bbox:      规范化坐标
  score:     0..1，排序分；不是概率（未校准不得称 confidence/probability）
  margin:    top1 - top2；无第二候选为 None
  status:    accepted | abstained | conflict
  evidence:  具体来源（模板/NCC/kNN/几何/上下文）
```

### 1.2 关系边

```text
RelationEdge:
  edge_type: 闭集（见 §2）
  source_id / target_id
  status:    support | negative | neutral（或 accepted/abstained/conflict，二选一由实现定）
  score:     0..1，排序/复审用；不是概率
  margin:    None | top1-top2
  evidence:  命中距离/覆盖/梁段/弦品等
```

**禁止只输出 bool 边**；至少带 `edge_type/status/score/evidence`。

### 1.3 边类型闭集

| edge_type | 端点 | 语义 |
|---|---|---|
| `head-stem` | head ↔ stem | 符头-符干附着 |
| `stem-beam` | stem ↔ beam_segment | 符干-梁段附着 |
| `beam-group` | beam_segment ↔ beam_group | 梁组包含/同层 |
| `flag-stem` | flag ↔ stem | 符尾贴符干自由端 |
| `tab-note` | tab_block ↔ head/note | onset/弦/品/技法 |
| `rest-tab` | rest ↔ tab_block/空档 | TAB 与休止互斥/范围 |
| `dot-attach` | dot ↔ head/rest | 附点附着到宿主 |
| `tie` | 前后 head/note | tie 链 |
| `chord-member` | head ↔ chord onset | 同 onset 弦集合 |

### 1.4 关系语法与关系 GT

- **关系语法**：`edge_type` 只是类型，还必须定义允许的 class-pair（如 stem↔head、beam_segment↔stem、flag↔stem 自由端）、方向、无环约束、alternative/exclusion（同一 glyph 的竞争解释）与系统级约简顺序；不能任意两点连边。
- **状态分开**：图层的 `support/negative/neutral` 表示关系种类；决策层的 `accepted/abstained/conflict` 表示结果，两者不能混成一个 status。
- **关系 GT**：关系 P/R 不能由 note-level truth 推导；需人工标注至少 1 页/关系 ≥30 组，双人标注 + 裁决 + IAA，并按 writer-independent/来源切分。没有关系 GT 时只能报内部自洽率（如未附着头率），不得冒充 P/R。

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

先匹配节点（检测结果 vs truth，按 bbox/类别 IoU 最大权匹配），再在匹配后的边上算：

- 匹配协议：类别映射表（head/stem/beam/rest/dot/tab_block ↔ truth 类）、最大权二分（权重=class-aware IoU×检测分）、`T_match`、未匹配检测记 FP、未匹配 truth 记 FN、多对一/一对多规则；匹配误差不能算到 assembly 头上。
- edge precision/recall/F1；
- relation-specific：head-stem 未附着头率/无头符干率、beam-group 一致率/组归属 P-R、flag 钩数 P/R、TAB-note onset 命中率/弦集合/pitch 一致率、rest-TAB 冲突率、tie 链 P/R；
- 附点：宿主匹配后的 P/R、附点数 0/1/2 准确率、附着率、时长混淆矩阵；
- 休止：类别 P/R（rect/hook/squiggle/bar/unknown）、误休止率、漏休止率、休止时值混淆、多小节休止段数/计数；
- 至少报两个操作点 + PR 曲线或 risk–coverage，不只报单阈值。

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
3. 花火 v6 存在两份不一致产物（e2e audit bar=2 vs preview bar=0，gp5 大小不同），需固定 canonical metrics artifact。
4. TAB 关系无外部基线；指标必须自定并在人工核对集验证。
5. A2（模型 pitchClaim vs TAB）与 staffPitchDisagree 口径不同；机器值覆盖会掩盖关系错误，需要独立指标。
6. 校准样本量：四曲/两页只能当初始值，不能报"已校准"。
7. 关系 GT 缺位：当前只有 note-level truth，关系 P/R 无分母；需按 §1.4 标注。
8. 基线代际漂移：v6 的 stitch cache 版本与当前代码不一致；未重冻前不能跨代际比较。
9. 合成 GT 与人工复核闭环缺失：合成退化只能做压力测试；review 队列/标注回写/provenance 未定。
10. 文档冲突：`docs/plan-measure-score.md` 的 0–100 总分/A6/A8 口径需标 superseded；spec §1.1 tie 节点 vs §1.3 tie 边二义需定稿。

## 9. 验收与迁移

- 验收门见 `docs/superpowers/plans/2026-11-11-aiaomr-v3-structural-rhythm.md` G0–G4。
- **替换而非并行**：结构路径通过后直接切 class-5 并删除旧语义决策；不保留长期 fallback。
- class-3 在新路径验收前保持字节不变；迁移完成后共用同一套 primitives/关系契约。
- 本规范评审通过后并入 `docs/spec-v3.md`；`docs/detectors.md` 只登记具体数值和来源。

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

