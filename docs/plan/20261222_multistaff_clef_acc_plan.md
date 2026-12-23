# 多谱表（staff…staff+TAB）与谱号/调号/临时记号模板计划（2026-12-22）

状态：**待评审/待执行**（未改代码/assessment）。范围：`recognition`→`writers`（到目标轨；多轨容器
另案）+ `tools/assessment`；视频/GUI 见 [20261221_video_ingest_and_sample_expansion.md]
(20261221_video_ingest_and_sample_expansion.md)；不重做 head/rest B1。

## 0. 目标

支持「任意多个 staff + TAB」：**仅紧邻 TAB 上方、低音谱号的 staff 是目标 bass 轨**；其余 staff
是其它乐器轨，默认全走完整识别/小节/装配/写出（输出别处，不混入目标 `.gp5`）；`~` 可显式丢弃。
谱号/调号/临时记号用统计模板匹配；调号/谱号入真实评估。

## 1. 调查结论

### 1.1 多 staff 布局与目标选择

- songbook 页为 vocal 高音 + bass 低音 + 4 弦 TAB；intro 常 2 行、verse/chorus 3 行 → 同页有不同
  system 行结构，全局 `rows` 不够。重复 staff 已合法（parade）；不加 `vocal`/`high_pitch` kind。
- 试跑 p7/p8：`--rows staff,staff,tab` → purify `declared_row_mismatch`、skeleton `layout_conflict`
  （purify wins）→ staff+staff、notes=0；不传 rows 时 high staff 拆成 staff-only system、
  `missing_tab_lines`（p7 14/p8 10 cell）；裁掉 high staff 后 p7 17/88/0、p8 16/89/0 → 缺多 staff
  合并与目标选择。
- `SystemBand` 只有 first/second 两槽，`detect.cpp` 固定「1 staff + 1 TAB = 1 system」；`layout_rows`
  只是 hint；measure 多 staff 走 `merge_staff_rows`，会合并两行，不能用于独立轨。

### 1.2 谱号/调号/临时记号现状

- `Clef` 仅 `kBass/kUnknown`；bass 靠 F 谱号几何（w1.2–3.2deg、h≥3.3deg+两点）；gClef 高
  7.02–7.45deg，而 header band 仅 staff±0.7deg，**会截断** → 需独立高谱号带。
- `ScoreMeta.clef/key` 全局取首 system 首 staff 行；`SystemRow` 有逐行但 `finalize_meta` 取首行 →
  多轨首行 treble 会把目标 bass 轨带错。
- 调号靠 `glyph_strokes/stroke_kinds` 数 ♯/♭，不认 ♮；key 尺寸门 1.8–3.0deg，小号比行内小。
- 临时记号：连通域候选 → size/aspect/area → 3 旧二值模板（各1）按 bbox 重采样 → 1px F1 门
  `.82/.78/.86`+margin `.02`；♭ vs 八分休止复判。旧模板为真实裁片（非 BLSME）。

### 1.3 模板与匹配口径

- 9 个 BLSME 原型（`build/tmp/font_study/clef_acc_templates/`）：K=**2/2/1/2/2**（mean，max-min）；
  闭集最差 NCC .950/.941/.961/.921/.954；♭/bass < .95，全≥.95 最少 12；LOO 约 .86/.82/.94/.79/.86
  → 仅闭集覆盖，非未见字体。
- 范围按 BLSME 五字体；**不为本书字体特调、不生成 book-derived 原型**。
- 匹配统一用 **1px 容差 F1 + 谱线 mask**，不用 raw NCC 判“像不像”。
- 旧 accidental 真实裁片 vs 新模板必须 A/B；不先验更好。

### 1.4 head/rest 的 B1 写法（照抄结构）

- 生成链 `font_templates.py` → `font_template_export.py` → `.inc`；head 6 个
  soft-nibble+tight deg，rest 11 个 ASCII@deg17；每类 proposal 首位、verify 全 bank 取 max。
- 初筛松/复核紧；每类单独门+实测依据；几何 frame/size 与模板评分分开；阈值进 C4；B1 删旧模板/
  hook、无 fallback。clef/调号在 skeleton、accidental 在 measure → 共用数据/内核放 `common`。

### 1.5 评估计量缺口

- `clef_key_time_ok` 是**二值结构门**（非准确率）：只比全局 `meta.clef`、首个 `meta.key`
  （fifths+major）、首条/条数 time；`key_changes`、`clef_changes`、后续 time、逐行/逐轨都不比。
  仅 P 硬门，V 记录。
- expected 已有 `key_changes`（go_go_maniac 9 个）却不检查；`validate_expected` 只核首个 key。

## 2. 已定决策

1. **不加新 kind**：布局仍是 `staff-staff-tab`；目标 = TAB 上方低音谱号 staff；其余 = 其它乐器轨。
2. **默认可保留所有 staff**（目标走 bass+TAB；其它 staff-only 走完整 measure/assemble/写出到别处）；
   `~` 可显式丢弃（布局/切割仍用）。
3. **模板**：2/2/1/2/2 的 9 个 BLSME 原型；资产/匹配仿 head/rest；默认不留旧模板 fallback（B1 原则），
   但先有 A/B 无回归证据；旧真实裁片若更好则保留/改预算；不以本书字体为调参依据。
4. **指标**：补 `clef_ok`/`key_ok`/`time_ok` 与 `key_changes`/`clef_changes`/逐轨比较。
5. **输出**：首版目标轨仍写单轨 `.gp5`；其它轨先写独立 per-track 结果（JSON/独立产物）；多轨 GP5
   或 MusicXML 另立项（GP5 writer 仍单轨）。
6. **行乐器**：**乐器进入 CLI**；每行有独立 instrument，与 `RowKind`/`~` disposition 分离。乐器随
   `ImageProfile` 输入，purify 可用于行归属/切割并消费丢弃 `~` 行；保留行的 instrument 一路带到
   assemble 乃至 writers。目标不由 instrument 推断（仍看 TAB+clef/显式标记）。

## 3. 设计

### 3.1 系统结构与目标/其它轨

- 数据流：recognition 的 `rows`（现状 `profile.rows`）是 **purify 输入**；per-system `system_rows`
  也须是 purify 输入；purify 产出的 `ScoreSystem`（band/rows/deg）才是输出、供 skeleton 消费。
  skeleton `layout_rows` 只是冲突提示（purify wins），不能事后修分带。
- 行语法（替代现 `--rows` 简单逗号表）：`staff|tab|number`，`~` 前缀 = 仅布局/切割用、随后丢弃
  （不进 skeleton/measure/写，不是其它轨/目标）；无 `~` 才保留。`;` 分隔允许的 system 行模式
  （purify 按带选匹配，如 `staff,tab;~staff,staff,tab`）；行数上限 8→≥16。目标：有 kept TAB 时 =
  TAB 上方 kept bass staff；无 TAB 且恰好一个 kept staff 时 = 该 staff；否则显式 target/报错。
  `~` 行仍参与分带与行切割，不能到下游才丢。
- 行乐器/丢弃：见 3.1.1；`RowKind`（布局）与 instrument（语义）/disposition 分离。
- purify：`SystemBand` 扩为 N 个 staff 块 + 1 TAB 块；`detect` 把 TAB 前连续 staff 块合成一条
  system；`match_declared_rows` 按 per-system 匹配；保留 `missing_rows`/全页 fallback；旧 1staff+1TAB
  路径保持等价。
- 行切割：band/core 整体外框不能直接当行 crop——上行的低音/下加线会落进本行 margin（p3：Gtr.1
  low hollow 至 y≈942、Bass high note 至 y≈944，默认 Bass band 顶≈929 会切进 hollow；一刀切仅
  ~2px 缝）。需 per-row **ink ownership/mask**（按行归属组件：谱线/符头/符干/梁/加线/休止）或等价
  x-dependent 折线边界；行 crop = 本行线 + 本行 owned ink；`~` 行也参与。
- skeleton：`SystemRow` 保留逐行 kind/clef/key；measure 的 rows 不再用 `merge_staff_rows` 合并独立轨；
  目标行 = 与 TAB 同 band、紧邻 TAB、clef==kBass 的 staff；其余 staff 为其它轨，每轨独立
  `MeasureInput`/`StaffSymbols`，共享同一小节网格与 barlines。
- 轨输出：每轨独立装配结果（目标→主 GP5；其它→独立产物）；拍号/调号按轨继承；`meta` 从全局
  改为 per-track（目标轨保留全局默认兼容）。

### 3.1.1 行声明、乐器与丢弃（CLI → purify → assemble/writers）

**现状缺口**：`ImageProfile.instrument` 是页级单值（`kBass/kGuitar/kUnknown`），recognition 之后
没有下传；`rows`/`RowLine`/`SystemRow`/`MeasureRow` 只有 `RowKind` 和几何；`--rows` 只含 kind，
没有每行乐器/角色；`ScoreDocument` 与 GP5 writer 单轨且无 track 名。所以目前无法说“这一行是
Bass / Gtr.1 / vocal”，也无法在 Hello 这类 11 行乐队谱里按乐器标识目标或其它轨。

**公共值类型（`common`，避免各层枚举漂移）**：

- `RowKind` 不动：只表达布局（staff/tab/number），不加 vocal/guitar 等 kind。
- `Instrument` 从 recognition 上移 `common` 并扩充：至少 `vocal, trumpet, sax, trombone, keys,
  piano, guitar, bass, drums, other, unknown`；CLI 用 canonical 名（可加常见别名），未知=`unknown`。
- `RowDisposition { kKeep, kDrop }`；CLI `~` 解析为 `kDrop`。
- `RowSpec { RowKind kind; Instrument instrument; RowDisposition disposition; }`；可再加 `target` 标记。
- `ImageProfile` 增 `row_specs`（或 `row_instruments`/`row_dispositions` 平行表，与 `rows` 等长）；
  旧 `rows` 保留兼容读取；recognition JSON schema 升版。AI 可填 instrument，未填 unknown；CLI 覆盖。

**CLI 语法**（`--rows` 扩 parser，取代纯逗号 kind 表；行数上限 8→≥16）：

- token：`[~]kind[:instrument][*]`；`*` 可选显式 target；`;` 分隔允许的 system 行模式。
- 本书（intro 为 bass+TAB，verse 为 vocal+bass+TAB）：保留 vocal 作其它轨
  `--rows "staff:bass,tab;staff:vocal,staff:bass,tab"`；只读目标（丢弃 vocal）
  `--rows "staff:bass,tab;~staff:vocal,staff:bass,tab"`。
- Hello（只留 Bass）：`--rows "~staff:vocal,~staff:trumpet,~staff:sax,~staff:trombone,~staff:keys,~staff:keys,~staff:piano,~staff:piano,~staff:guitar,staff:bass,~staff:drums"`
  （11 行；Keys/Pno 各双谱表两行同 instrument；drums 本期只 `~` 丢弃，不读）。
- 目标规则：有 kept TAB → TAB 上方 kept bass-clef staff；无 TAB → 唯一 kept staff，或 `*`/显式
  target；否则报错。instrument 只作声明/元数据，不用于猜目标；与几何/clef 冲突时以几何为准并 warn。
- 旧 `--rows staff,tab` 等无 `:`/`~`/`;` 形式继续兼容，等价 `kKeep/unknown`。

**purify（消费/丢弃在这里落地）**：

- purify 收完整 row specs（含 `~`）；`SystemBand`/`match_declared_rows` 按 `kind` + **检测块类型证据**
  配对；`RowLine` 带 instrument/disposition，供内部行归属/切割；`ScoreSystem.rows` 输出只留 kept 行。
- `~` 行仍参与分带、行匹配、行归属/切割；`~` 行缺失只 warning（布局提示可缺），kept 行缺失仍
  `declared_row_mismatch`。`~` 行在 purify 切割后丢弃（不进 `ScoreSystem.rows` 输出）；内部临时
  保留时只带 `disposition=kDrop`，不得进入 measure/track。即“净化消费后丢弃”。
- 行归属/切割（见上）：per-row ink ownership 或等价 x-dependent 折线；行 crop = 本行 staff lines +
  本行 owned ink；先切后丢，避免上行 hollow 进入下行 crop。

**skeleton / measure / assemble / writers（留在链路里的乐器）**：

- `SystemRow` 增 `instrument`（kept 行）；`MeasureInput`/`MeasureRow` 增 `instrument`/track 关联；
  目标轨 = target row(s)，其它 kept staff 各一轨；`~` 不会出现。
- 每轨独立 `StaffSymbols`/measure/rhythm/pitch；`assemble` 产 per-track `ScoreDocument`/`ScoreHeader`，
  带 track 名与 instrument；目标轨仍写主 `.gp5`，其它轨先独立产物；多轨 GP5/MusicXML 另案。
- 若进入 writers：instrument 由 assemble 的 track/header 传入，用于 track 名/part/program；writer
  不反查 recognition，也不硬编码 bass。单轨 GP5 当前行为不变（instrument 可仅作 metadata）。
- 评估：truth/expected 按 track/instrument 对齐；clef/key 逐轨比较；`~` 不计入目标或其它轨。

**原则**：instrument 是 caller 声明/元数据，不是布局 kind，也不是目标推断依据；`RowKind` 驱动
分带/行匹配，clef/geometry 驱动目标，instrument 驱动命名/输出/未来多轨；`~` 是 disposition。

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
- 数据：`clef_acc_template_data.inc` 由 9 manifest 导出；clef soft-nibble+加权 ZNCC 或 binary F1
  （先 A/B），acc/key 用 binary F1；共用内核放 common。

### 3.5 评估

- `_clef_key_time_ok` 拆子项（保留合并 gate 兼容）：clef 比 `ScoreMeta.clef` + `clef_changes`；key 比
  `meta.key` + 全部 `key_changes`；time 比全部条目；逐行/逐轨比较。P 硬门/V 记录语义不变；报告与
  `gate_summary` 同步展示；修 `validate_expected` 对 `key_changes` 的校验。
- 为 songbook 结构建本地 dev-only 页（不提交），只检布局/谱号/调号/临时记号回归，不用于模板/字体
  选型；不以检测器输出为 truth。

## 4. 分阶段与验收

- **P0 基线/资产**：冻结现有 P/V/S 与 staff truth 基线；9 原型导出 `.inc`；记 BLSME 闭集/LOO。
- **P1 行声明 + per-system 布局 + 多 staff 不合并**：CLI/ImageProfile `RowSpec`（kind/instrument/`~`），
  行数上限、`;` 模式；recognition/manifest per-system rows；purify N-staff band；skeleton layout；
  `--rows staff,staff,tab` 不再 `layout_conflict`/丢 TAB；目标/其它行可区分。
  验收：p7/p8 整页读到 staff+staff+tab，目标 notes 与 bass-only 裁片一致或差异可解释，failures=0；
  旧 P/V 不回归。
- **P2 谱号**：高谱号带 + g/f 模板 + `kTreble` + 逐行/每轨 clef + 目标选择（TAB 上方 bass）；
  p7/p12 的 treble vocal/bass 均识别；低音现有规则不回退。
- **P3 其它轨完整流程**：instrument 贯穿 `SystemRow`/`MeasureRow`/assemble/writers；按轨
  `StaffSymbols`/measure；非目标 staff-only 轨道需新增无 TAB 的节奏/时值读取路径（当前
  `read_measure` 依赖 TAB）；per-track assemble/写出到独立产物；`merge_staff_rows` 只留钢琴兼容路径。
  验收：目标主 `.gp5` 不变；其它轨有完整结果；整页无失败。
- **P4 调号/临时记号模板**：9 原型的 key/acc 分类、proposal/verify、♮/换调、阈值重测、C4；
  old/new A/B；回归 staff truth 与现有单元。
- **P5 评估度量 + 回归**：clef/key/time 子项、key_changes、逐轨比较、expected 校验；新 dev-only 页。
  门禁：C++ 测试、pytest、health 7/7、`check_layers`（默认+strict）、
  `check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、
  `check_calibration_registry --strict-evidence`、`git diff --check`。

## 5. 风险 / 未决

- 9 模板闭集 ♭ .921、bass .941 < .95；全 ≥.95 需 12；LOO 明显更低，不能称 open-set 泛化；
  不为本书字体特调；旧真实裁片模板 A/B 决定保留/预算。
- Hello 乐队谱（22 页 landscape、11 staves/system、1–2 system/页、无 TAB、Bass/Gtr.1 为 8vb 谱号）
  不能只靠改 `--rows` 合法：还需 N-staff band、`~`、无 TAB 目标、staff-only 节奏/八度谱号、行归属
  切割；超出本期 bass+TAB 主链，仅作行声明/切割压力样本。staff-only 其它轨与多轨容器后置。
- per-system recognition 的 AI 可靠性（`--class` 时靠 `--rows`/manifest）；混合 intro/verse
  需人工/几何兜底。
- `ScoreMeta` 全局改 per-track 触及 assemble/writers/评估；保留旧单轨行为。
- 本书是出版曲集：只用本地 dev-only 样本，不入库/公开；论文/公开数据需授权。
- 旧 `clef_key_time_ok` 的 P/V 语义与 formal 降级不变；gate_summary 需同步。
