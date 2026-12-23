# 多谱表（staff…staff+TAB）与谱号/调号/临时记号模板计划（2026-12-22）

状态：**待评审/待执行**（未改产品代码/assessment）。范围：`recognition`/`purify`/`skeleton`/`measure`/
`assemble`/`writers`（到目标轨；多轨容器另案）+ `tools/assessment`。视频采集/GUI 另见
[20261221_video_ingest_and_sample_expansion.md](20261221_video_ingest_and_sample_expansion.md)；
不重做 head/rest B1。

## 0. 目标

支持「任意多个 staff + TAB」：**仅紧邻 TAB 上方、低音谱号的 staff 是目标 bass 轨**；其余 staff
是其它乐器轨，仍走完整识别/小节/装配/写出，但输出到别处，不混入目标 `.gp5`。谱号、调号、临时
记号改用可复用统计模板匹配；调号/谱号纳入真实评估计量。

## 1. 调查结论

### 1.1 多 staff 布局与目标选择

- songbook 页为 vocal 高音谱 + bass 低音谱 + 4 弦 TAB；intro 常 2 行、verse/chorus 3 行 →
  **同一页有不同 system 行结构**，全局 `rows` 不够。`rows` 重复 staff 已合法（parade 即 staff-staff），
  不加 `vocal`/`high_pitch` kind；非目标角色可叫 `aux_staff`/`context`。
- 试跑 p7/p8：`--rows staff,staff,tab` 被解析，但 purify `declared_row_mismatch`、skeleton
  `layout_conflict`（purify wins）→ staff+staff、notes=0；不传 rows 时 high staff 被拆成独立
  staff-only system，measure 报 `missing_tab_lines`（p7 14 cell、p8 10 cell）。裁掉 high staff 后
  p7 17 cell/88 notes/0 failures、p8 16/89/0 → 下游能读 bass staff+TAB，缺多 staff 合并与目标选择。
- `SystemBand` 只有 first/second 两槽；`detect.cpp` 固定「1 staff 块 + 1 TAB 块 = 1 system」；
  `layout_rows` 只是 hint（purify wins）；measure 多 staff 走 `merge_staff_rows`（钢琴双谱表），
  会合并两行符号，不能直接用于独立轨。

### 1.2 谱号/调号/临时记号现状

- `Clef` 仅 `kBass/kUnknown`，高音无生产者。bass 靠 F 谱号几何（宽 1.2–3.2deg、高≥3.3deg + 两点）；
  gClef 宽 2.56–2.73deg、高 7.02–7.45deg，而 header band 是 staff 上下各 0.7deg，**会被截断** →
  需独立高谱号带；`find_clef_index` 找到候选后目前只认圆点 → bass。
- `ScoreMeta.clef/key` 全局一份、取首 system 首 staff 行；`SystemRow` 有逐行 clef/key，但
  `finalize_meta` 仍取首行 → 多轨首行 treble vocal 会把目标 bass 轨带成 treble。
- 调号靠 `glyph_strokes`/`stroke_kinds` 数 ♯/♭，不认 ♮；key 尺寸门 1.8–3.0deg；小号调号通常比行内小。
- 临时记号：`accidental_scan.cpp` 连通域候选 → size/aspect/area 门 → 3 个旧二值模板（各 1）按
  bbox 重采样 → coverage/precision/F1（1px 容差），门 `.82/.78/.86`、margin `.02`；♭ vs 八分休止
  复判；再按符头左侧/音高锚点关联。旧模板是真实排版裁片（非 BLSME）。

### 1.3 模板与匹配口径

- 9 个 BLSME 原型（`build/tmp/font_study/clef_acc_templates/`）：K=**高音 2、低音 2、♯ 1、♭ 2、♮ 2**
  （mean，max-min 分区）；BLSME 闭集最差 NCC：.950/.941/.961/.921/.954；♭、bass < .95，全 ≥.95
  最少 2/3/1/4/2=12；LOO 最差约 .86/.82/.94/.79/.86 → 只是闭集覆盖，不是未见字体。
- 字体范围按 BLSME 五字体（Bravura/Leland/Sebastian/Finale Maestro/Finale Engraver）；
  **不为本书字体做专门适配，不生成 book-derived 原型、不按本书字形调阈值**。
- 模板匹配统一用 **1px 容差 coverage/precision/F1 + 谱线 mask**，不用 raw NCC 判“像不像”。
- 旧 accidental 真实裁片模板 vs 新 BLSME 模板必须 A/B；不先验认为新模板更好。

### 1.4 head/rest 的 B1 写法（照抄结构）

- 生成链：`font_templates.py` → `font_template_export.py` → `.inc`（运行时无字体/Python）；head 6 个
  soft-nibble + tight deg 尺寸（`head_prototype_data.inc`）；rest 11 个 ASCII、deg=17 基准
  （`rest_template_data.inc`）；每类 proposal 首位、verify 全 bank 取 max。
- 初筛松/复核紧；每类单独门 + 实测依据；几何 frame/size 门与模板评分分开；阈值进 C4；B1 删旧
  模板/hook，无运行时 fallback。clef/调号在 skeleton、accidental 在 measure → 共用数据/匹配内核
  放 `common`，避免跨层内部头。

### 1.5 评估计量缺口

- `clef_key_time_ok` 是**二值结构门**（非准确率）：只比全局 `meta.clef`、首个 `meta.key`
  （fifths+major）、首条/条数 time；`key_changes`、`clef_changes`、后续 time 内容、逐行/逐轨
  key/clef 都不比。仅 P 进硬门，V 只记录；`--formal` 降级易被 `gate_summary` 掩盖。
- expected 已有 `key_changes`（如 go_go_maniac 9 个）却不检查；`validate_expected` 只核首个 key。
  改调号前先补计量，否则收益不可见。

## 2. 已定决策

1. **不加新 kind**：布局仍是 `staff-staff-tab`；目标 = TAB 上方低音谱号 staff；其余 = 其它乐器轨。
2. **所有 staff 都读**，不丢弃：目标轨走 bass+TAB 主链；其它轨 staff-only，走完整 measure/assemble/
   写出，输出到别处。
3. **模板**：2/2/1/2/2 的 9 个 BLSME 原型；资产/匹配仿 head/rest；默认不留旧模板 fallback（B1 原则），
   但先有 A/B 无回归证据；旧真实裁片若更好则保留/改预算；不以本书字体为调参依据。
4. **指标**：补 `clef_ok`/`key_ok`/`time_ok` 与 `key_changes`/`clef_changes`/逐轨比较。
5. **输出**：首版目标轨仍写单轨 `.gp5`；其它轨先写独立 per-track 结果（JSON/独立产物）；多轨 GP5
   或 MusicXML 另立项（GP5 writer 仍单轨）。

## 3. 设计

### 3.1 系统结构与目标/其它轨

- 数据流：recognition 的 `rows`（现状 `profile.rows`）是 **purify 输入**；新增的 per-system
  `system_rows` 也必须是 purify 输入；purify 产出的
  `ScoreSystem`（band/rows/deg）才是输出、供 skeleton 消费。skeleton `layout_rows` 只是冲突提示
  （purify wins），不能事后修正分带；`--rows` 单列表仅作旧单布局快捷。
- purify：`SystemBand` 扩为 N 个 staff 块 + 1 TAB 块；`detect` 把 TAB 前连续 staff 块合成一条
  system；`match_declared_rows` 按 per-system 匹配；保留 `missing_rows`/全页 fallback；旧 1staff+1TAB
  路径保持等价。
- skeleton：`SystemRow` 保留逐行 kind/clef/key；measure 的 rows 不再用 `merge_staff_rows` 合并独立轨；
  目标行 = 与 TAB 同 band、紧邻 TAB、clef==kBass 的 staff；其余 staff 为其它轨，每轨独立
  `MeasureInput`/`StaffSymbols`，共享同一小节网格与 barlines。
- 轨输出：每轨独立装配结果（目标→主 GP5；其它→独立产物）；拍号/调号按轨继承；`meta` 从全局
  改为 per-track（目标轨保留全局默认兼容）。

### 3.2 谱号

- `Clef` 增 `kTreble`；更新 JSON/assemble/measure/CLI switch 与测试。
- 先做**高谱号带**（按 clef_max_height 推导，仅用于找谱号候选）；key/time 仍用窄带。候选 = 宽
  1.2–3.2deg、高≥3.3deg 的 ink 块；gClef 2/fClef 2 按 deg 重采样匹配，proposal→verify 取 max；
  几何（宽高/aspect/位置）硬门；`kBass` 仍要圆点对；`kTreble` 用 gClef 高分+margin；模糊 → unknown。
  谱号变化用同一分类器，bass box 包住圆点。
- 目标选择：每 system 找 TAB 上方相邻 staff，clef==kBass 才是目标；否则 `target_unknown`，不猜。
  `SystemRow.clef` 作逐行证据；`ScoreMeta` 不再用首行覆盖目标。

### 3.3 调号

- header/measure signature 候选沿用几何扫描；每个候选（key 尺寸带内）用 ♯/♭/♮ 模板分类（max；
  shape gates）；`stroke_kinds` 作几何证据/fallback，不先删。
- 数 sharp/flat 得 `fifths`；♮ 用于换调取消：先算取消再计新号，解析不了记 uncertain/0；
  `key_cluster_glyph` 每 component 也走模板；`accidental_has_following_notehead` 保留。
- 调号小号按 bbox 归一化；`key_min/max_height_deg` 等尺寸门按实际小号分布检查（不拍 px 常数）。

### 3.4 临时记号

- 保留旧候选/尺寸/关联/♭ vs 八分休止复判；模板改 5 个新原型（♯1、♭2、♮2）：每类 proposal
  （首原型）初筛 → 候选框内全部原型复核取 max；类别 margin 用 top vs second kind。
- 门：proposal/verify 两级具名常量（仿 `kRest*`），按新模板 TP/FP 分布重测；不照搬旧
  `.82/.78/.86/.02`；新常量进 C4 registry/evidence。bass 全页/现有 staff truth 回归。
- 数据：`clef_acc_template_data.inc` 由导出器从 9 个 manifest 生成；clef 可 soft-nibble+加权 ZNCC
  或 binary F1（先 A/B），accidental/key 用 binary F1；共用解码/匹配内核放 common。

### 3.5 评估

- `_clef_key_time_ok` 拆子项（保留合并 gate 兼容）：clef 比 `ScoreMeta.clef` + `clef_changes`；key 比
  `meta.key` + 全部 `key_changes`；time 比全部条目；逐行/逐轨比较。P 硬门/V 记录语义不变；报告与
  `gate_summary` 同步展示；修 `validate_expected` 对 `key_changes` 的校验。
- 为 songbook 结构建本地 dev-only 页（不提交），只检布局/谱号/调号/临时记号回归，不用于模板/字体
  选型；不以检测器输出为 truth。

## 4. 分阶段与验收

- **P0 基线/资产**：冻结现有 P/V/S 基线与 staff truth（含新增 ready/dev-only）；9 原型导出为产品
  `.inc`（或 common bank）；记录 BLSME 闭集/LOO 覆盖；不改判定。
- **P1 per-system 布局 + 多 staff 不合并**：recognition/manifest per-system rows；purify N-staff band；
  skeleton layout；`--rows staff,staff,tab` 不再 `layout_conflict`/丢 TAB；目标/其它行可区分。
  验收：p7/p8 整页读到 staff+staff+tab，目标 notes 与 bass-only 裁片一致或差异可解释，failures=0；
  旧 P/V 不回归。
- **P2 谱号**：高谱号带 + g/f 模板 + `kTreble` + 逐行/每轨 clef + 目标选择（TAB 上方 bass）；
  p7/p12 的 treble vocal/bass 均识别；低音现有规则不回退。
- **P3 其它轨完整流程**：按轨 `StaffSymbols`/measure；非目标 staff-only 轨道需新增无 TAB 的节奏/
  时值读取路径（当前 `read_measure` 依赖 TAB）；per-track assemble/写出到独立产物；
  `merge_staff_rows` 只留钢琴兼容路径。验收：目标主 `.gp5` 不变；其它轨有完整结果；整页无失败。
- **P4 调号/临时记号模板**：9 原型的 key/acc 分类、proposal/verify、♮/换调、阈值重测、C4；
  old/new A/B，回归 staff truth（符头/符干/横梁/附点/临时记号）与现有单元。
- **P5 评估度量 + 回归**：clef/key/time 子项、key_changes、逐轨比较、expected 校验；新 dev-only 页。
  门禁：C++ 测试（含 assemble 等）、pytest、health 7/7、`check_layers`（默认+strict）、
  `check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、
  `check_calibration_registry --strict-evidence`、`git diff --check`。

## 5. 风险 / 未决

- 9 模板闭集 ♭ .921、bass .941 < .95；全 ≥.95 需 12；LOO 明显更低，不能称 open-set 泛化；
  不为本书字体特调；旧真实裁片模板 A/B 决定保留/预算。
- staff-only 其它轨的节奏/时值读取是新能力，范围可能膨胀；先做“全部读+每轨产物”，多轨 GP5/
  MusicXML 容器后置；是否写入主 GP5 多轨需确认。
- per-system recognition 的 AI 可靠性（`--class` 跳过 AI 时靠 `--rows`/manifest）；混合 intro/verse
  需人工/几何兜底。
- `ScoreMeta` 全局改 per-track 触及 assemble/writers/评估；保留旧单轨行为。
- 本书是出版曲集：只用本地 dev-only 样本，不入库、不公开；论文/公开数据需授权。
- 旧 `clef_key_time_ok` 的 P/V 语义与 formal 降级不变；gate_summary 需同步。
