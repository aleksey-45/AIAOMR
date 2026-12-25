# Rest 16/32 truth 冲突审计（2026-12-22）

- 任务：task-26（只读核对；不改 truth / src / tools）
- 后续：§10 已实现 P0 评估修复（task-32）；§5 的 in-memory 投影以 §10 正式重跑结果为准
  （plan_b 的 whole/quarter 计数见 §10.3 修正）。
- 触发：reviewer 指出 B1 rest 验收级问题：moujiki `3×32nd→16th`、moujiki cell147 `2×16th→8th`、plan_b `16th 105/117`、rest F1 `.4966` vs B0 `.5045`
- 审计对象：moujiki_natsu cells 69/70/78/147、seiza_ni_naretara cell21、plan_b cells 60/61（并延伸检查 cell167/166、cell1 及其它单元同机制）
- 产物：本报告 + [`build/tmp/b1_truth_audit/`](../../../build/tmp/b1_truth_audit/README.md)（crops / 日志 / evidence JSON / 复现脚本；`build/tmp` 不入库）

## 0. 一句话结论

**这些“16/32 错分”不是 B1 检测回归，也不是 PDF 字形与 GP truth 冲突。**
raw truth JSON 的 nominal `duration`（8=八分、16=十六分、32=三十二分）与图上字形、B1 检测一致；
错的是 **expected rest kind 由 tuplet 缩放后的 `duration_ticks` 反推**（`base_kind_from_ticks`：取“不超过 ticks 的最大基类型”），
把三连音 16th（实际 80 ticks）推成 32nd、把三连音 8th（实际 160 ticks）推成 16th、把被 grace 压缩的 16th（60 ticks）推成 32nd。

按 raw truth nominal `duration` 修正 expected 后（in-memory 投影，未改 truth 文件）：

| 单元 | 旧 expected vs B1 实际（不符 cell 数） | 修正后 vs 实际 | rest_glyph_f1 旧 → 修正投影 | rest_cell_exact 旧 → 修正投影 |
|---|---:|---:|---|---|
| moujiki_natsu | 5 → **1**（只剩 cell156 whole 未检，与 16/32 无关） | 16th **3/3**、8th **55/55**、32nd 0/0 | `.9555 → .9960` | `.9524 → .9905`（100/105 → 104/105） |
| seiza_ni_naretara | 1 → **0** | 四类全部一致（16th 99/99） | `.9924 → 1.0000` | `.9833 → 1.0000`（59/60 → 60/60） |
| plan_b | 105 → 103 | 16th **105/105**；8th 52/59；whole 0/61 仍缺（结构/对齐，另案） | `.4966 → .5239` | `.2836 → .2985`（38/134 → 40/134） |

- **moujiki 的 B0 既有输出与 B1 逐格完全一致**（156 格 0 差异；见 §2.2），不是 B1 引入。
- **检测侧不需要改**；建议由评估/truth 侧修 expected rest-kind 派生（§7）。修正前可把这些 cell 标 `truth_conflict`，不要记为检测失败。
- plan_b 的 rest F1 低（`.50`）主因是 **whole rest 0/61 + whole/多小节 1 格对齐错位**（§5.3），与 16/32 模板无关；修正后 `.5239` 已高于 B0 记录的 `.5045`。

## 1. 审计结论（判定表）

| 问题 | 判定 | 建议 |
|---|---|---|
| moujiki 69/70/78 32nd→16th | 非检测回归；**expected 派生错**（tuplet 16th，raw duration=16，ticks 80→旧映射 32nd）；图上/检测为 16th（raw truth 也是 16th） | 修 expected rest kind 派生；不修检测器 |
| moujiki cell147 2×16th→8th | 同上（tuplet 8th，raw duration=8，ticks 160→旧映射 16th）；图上/检测为 8th | 同上 |
| seiza cell21 32nd→16th | 同上（raw duration=16，ticks 60→旧映射 32nd；raw ticks 120 与 duration 16 不一致，疑 grace 邻接/alphaTab 导出） | 修 expected；顺带核该拍 raw ticks |
| plan_b 16th 105/117 | 117 中 12 个是 **tuplet 8th（raw duration=8）被旧映射记成 16th**（cells 60/61/167）；按 nominal duration 期望 16th=105 = 实际 105 | 修 expected；plan_b 剩余的 whole/对齐问题另案 |
| plan_b rest F1 .4966 vs B0 .5045 | 未找到 B1 模板/verifier 回退证据；F1 被 whole 0/61 + 对齐主导；B0 无 plan_b rest dump 可比 | 另立 whole/对齐核查；不调 rest 阈值 |
| 是否需改 rest 检测/verifier 自然尺度 | 不需要；这些位置图上本就是 16th/8th（raw duration 也是 16th/8th）：32nd 原型 coverage 仅 0.63–0.65（不应触发），plan_b 8th 字形处 16th proposal 峰值 <0.55（不应触发）；问题是 expected 标签派生不是识别 | 保持 B1（compact + band 优化）现状 |

## 2. 证据链

### 2.1 输入（路径 / 关键哈希，完整见 `evidence/sources.json`）

| 证据 | 路径 | sha256 前缀 / 备注 |
|---|---|---|
| raw truth（moujiki） | [`assessment/P/bass/moujiki_natsu/truth/moujiki_natsu.json`](../../../assessment/P/bass/moujiki_natsu/truth/moujiki_natsu.json) | `83b9ddb7…`，2026-12-21 20:44 |
| expected（moujiki） | [`assessment/P/bass/moujiki_natsu/expected/measure.json`](../../../assessment/P/bass/moujiki_natsu/expected/measure.json) | `740324b0…` |
| raw truth / expected（plan_b） | [`truth/plan_b.json`](../../../assessment/P/guitar/plan_b/truth/plan_b.json) / [`expected/measure.json`](../../../assessment/P/guitar/plan_b/expected/measure.json) | `dd75d03b…` / `c4df77cc…` |
| raw truth / expected（seiza） | [`truth/seiza_ni_naretara.json`](../../../assessment/P/bass/seiza_ni_naretara/truth/seiza_ni_naretara.json) / [`expected/measure.json`](../../../assessment/P/bass/seiza_ni_naretara/expected/measure.json) | `eaa4e831…` / `b0c7ee43…` |
| B1 实际 rests（restored，task-21 恢复后跑） | `build/tmp/rest_design/restored/<P>/<unit>/dump/measure/rests.json`（副本在 `evidence/b1_restored_rests_*.json`） | moujiki `4367fbf8…`、plan_b `5dec0be8…`、seiza `ca53e9b3…`（16:53–16:54） |
| B0-era rests（moujiki） | `build/tmp/mr_fix_trim45/moujiki_natsu_det/out/P/moujiki_natsu/dump/measure/rests.json`（副本 `evidence/b0_era_moujiki_rests.json`） | `33d24671…`，2026-12-21 22:26；同 sha 亦见 `mr_fix_trim`、`mr_fix_verify` |
| 页面/检测框 crops | `build/tmp/rest_design/restored_review_<unit>/P/<unit>/page_XXX.measure.review.png` → `crops/` | review 图叠加 B1 检测框（青色），由 `gen_audit.py` 裁出 |
| 行剖面/分数日志 | `logs/moujiki_cells_69_70_78_147.log`、`logs/plan_b_cells_60_61.log`（源自 `build/tmp/rest_design/dbg_moujiki5.log`、`dbg_planb2.log`） | task-21 临时 debug 探针输出；探针已随 task-21 收尾删除，src 无残留 |
| 逐 cell 数据 | `evidence/cells.json`、`evidence/truth_mapping_summary.json`、`evidence/corrected_metrics_projection.json`、`evidence/b0_vs_b1_moujiki.json` | 由 `scripts/gen_audit.py` / `project_corrected_metrics.py` 生成 |

### 2.2 B0 vs B1：moujiki 156 格完全一致

- `build/tmp/mr_fix_trim45/moujiki_natsu_det/.../rests.json`（2026-12-21 22:26）与 B1 restored dump（2026-12-22 16:53）逐格比较：**156 格 0 差异**，总数同为 `whole 49 / 8th 55 / quarter 14 / half 2 / 16th 3`（3 个独立 `mr_fix_*` 目录的 dump sha256 相同：`33d24671…`）。
- rest 模板代码最后一次改动是 `f4ac763`（2026-12-20 23:35，`refactor(measure): unify Otsu thresholding primitives`），早于该 dump；即该 dump 与 B0 HEAD `6357acc` 使用同一套 rest 代码。
- 因此 moujiki 的 3×32nd→16th、cell147 2×16th→8th **在 B0 就存在**，B1 没有回退。（B0 报告里的 moujiki rest_f1 `.9512` 与本次 `.9555` 的差值无法用 dump 解释——dump 相同；可能来自 truth/指标加载版本差异，不影响本结论。）

### 2.3 关键对照：raw truth `duration` 与图上字形一致

| cell | raw truth（duration / raw ticks / tuplet） | expected duration_ticks（=raw/2） | 旧映射 -> kind | nominal duration -> kind | B1 实际 | 图上字形（行剖面/裁片） |
|---|---|---|---|---|---|---|
| moujiki 69 | 8th: `d8 tt480`；16th: `d16 tt160 tuplet3:2` | 240；80 | 8th；**32nd** | 8th；**16th** | 8th(0.922) + **16th(0.916)** | 16th：2 个 hook 墨团 y201–220、y224–247 + 干到最低线 y281；y162–200 除谱线外无墨 |
| moujiki 70 | 16th: `d16 tt160 tuplet3:2` | 80 | **32nd** | **16th** | **16th(0.923)** | 16th：2 个 hook 墨团 y196–215、y226–245 + 干到最低线 y276 |
| moujiki 78 | 16th: `d16 tt160 tuplet3:2` | 80 | **32nd** | **16th** | **16th(0.927)** | 16th：2 个 hook 墨团 y223–242、y253–272 + 干到最低线 y303 |
| moujiki 147 | 8th×2: `d8 tt320 tuplet3:2` | 160×2 | **16th×2** | **8th×2** | **8th×2**(0.934/0.940) | 8th：1 个 hook 墨团 y243–262 + 干到第二低线 y293；y294–321 无墨 |
| seiza 21 | 16th: `d16 tt120`；16th: `d16 tt240` | 60；120 | **32nd**；16th | **16th**；16th | **16th×2**(0.927/0.929) | 16th（裁片；该单元未做行剖面日志）；raw `ticks` 120 与 `duration` 16 不一致，建议核 alphaTab/GP5 导出 |
| plan_b 60 | 5×16th `d16 tt240`；3×8th `d8 tt320 tuplet3:2` | 120×5；160×3 | **16th×8** | **16th×5 + 8th×3** | **16th×5 + 8th×3** | 16th：2 hook + 干到最低线 y236；8th：1 hook + 干到第二低线 y205（无墨 y208–234） |
| plan_b 61 | 3×8th `d8 tt320 tuplet3:2` | 160×3 | **16th×3** | **8th×3** | **8th×3**(0.882–0.902) | 8th：1 hook + 干到第二低线 y206；裁片可见三连音 “3” 括号 |
| plan_b 167 | 6×8th `d8 tt320 tuplet3:2` | 160×6 | **16th×6** | **8th×6** | cell167 无；cell166 有 6×8th | 6×8th（见 `plan_b_cell166_8th_g0.png`）；属 1 格对齐错位（cell166 本应 whole） |

- 逐拍 mismatch 全量见 `evidence/truth_mapping_summary.json`（moujiki 5 拍、seiza 1 拍、plan_b 13 拍其中 12 拍为 16th→8th、1 拍为 pickup cell1 的 `duration=1/raw ticks 960` 异常）。
- 裁片：`crops/contact_sheet.png`（总览）+ `crops/<unit>/...png`；每张带 unit/cell/raw truth/old expected/corrected/glyph 说明与青色检测框（`review` 图坐标≈skeleton 页坐标，裁片非原图无叠加）。

## 3. 根因（代码定位）

1. **truth JSON → expected**：[`python/aiaomr_assess/measure/measure_truth_load.py:154`](../../../python/aiaomr_assess/measure/measure_truth_load.py#L154)
   `ticks = round(int(beat.get("ticks",0))*scale)`（scale=480/960）；[L186](../../../python/aiaomr_assess/measure/measure_truth_load.py#L186) 写 `"duration_ticks": ticks, "rest": is_rest`
   —— **没有携带 raw `duration`（nominal 时值）或 `tuplet`**。
2. **expected cell → expected rest kind**：[`python/aiaomr_assess/staff/rests_metrics.py:34-39`](../../../python/aiaomr_assess/staff/rests_metrics.py#L34-L39) 取 `duration_ticks` → [`python/aiaomr_assess/staff/rests_dump.py:92-107`](../../../python/aiaomr_assess/staff/rests_dump.py#L92-L107) `base_kind_from_ticks`：`if base <= ticks: best = kind`（“不超过 ticks 的最大基类型”）。
3. tuplet/grace 让 `ticks` 小于 nominal 时值：`3:2` 的 16th 实际 80 ticks（nominal 120）→ 命中 `32nd(60≤80<120)`；`3:2` 的 8th 实际 160（nominal 240）→ 命中 `16th(120≤160<240)`；grace 邻接的 16th 60 ticks → 命中 `32nd`。
4. **raw truth 是对的**：`truth/<unit>.json` 每拍有 `duration`（GP duration enum：8=8th、16=16th、32=32nd）与 `tuplet`；`duration` 决定画出的 glyph 类型，tuplet 只加括号/缩放时值。图上的 hook 数（16th=2、8th=1）与 `duration` 完全一致。
   - 例：moujiki 69 第 2 个休止 `{"duration":16,"ticks":160,"rest":true,"tuplet":"3:2"}` → nominal 16th；旧 expected 仅凭 80 ticks 记 32nd。
   - 例：seiza 21 的 `{"duration":16,"ticks":120,"rest":true}`（下一拍 `grace:"BeforeBeat"`）；`ticks` 与 duration 不一致，但 glyph 仍是 16th（裁片与 B1 均 16th），`duration` 能给出正确 kind。

**结论：这是 expected rest kind 的派生规则对 tuplet/grace 不成立，而不是字形识别问题。**

## 4. 逐 cell 证据与建议（核心表）

| 单元 | cell | raw truth → nominal kind | 旧 expected | B1 实际 | 证据文件 | 建议 |
|---|---:|---|---|---|---|---|
| moujiki_natsu | 69 | 8th + 16th(3:2) | 8th + 32nd | 8th + 16th | `crops/moujiki_natsu/...cell69...`、`logs/moujiki...` | expected→16th；检测保留 |
| moujiki_natsu | 70 | 16th(3:2) | 32nd | 16th | crop cell70、log | expected→16th |
| moujiki_natsu | 78 | 16th(3:2) | 32nd | 16th | crop cell78、log | expected→16th |
| moujiki_natsu | 147 | 2×8th(3:2) | 2×16th | 2×8th | crops cell147 g0/g1、log | expected→2×8th |
| seiza_ni_naretara | 21 | 2×16th（第 1 拍 ticks=120 与 duration=16 不一致） | 32nd + 16th | 2×16th | crops cell21 g0/g1 | expected→2×16th；顺带核 raw ticks |
| plan_b | 60 | 5×16th + 3×8th(3:2) | 8×16th | 5×16th + 3×8th | crops cell60 16th/8th、log | expected→5×16th+3×8th |
| plan_b | 61 | 3×8th(3:2) | 3×16th | 3×8th | crops cell61 g0–g2、log | expected→3×8th |
| plan_b | 167 | 6×8th(3:2) | 6×16th | cell167 无；cell166 6×8th | crop cell166 | expected→6×8th；cell166/167 对齐另案 |
| plan_b | 1 | pickup 1/4：`duration=1(whole), ticks=960` | quarter | 无（对齐到别格） | — | 另案：anacrusis whole-rest 编码（`duration=1` 而小节仅 1 拍）需单核，勿混入 16/32 |

## 5. 量化影响（in-memory 修正，未改 truth）

方法：`scripts/project_corrected_metrics.py` 只对 `duration∈{8,16,32}` 且 tuplet/grace 导致 `base_kind_from_ticks(duration_ticks) != raw duration` 的 rest 拍，把 expected 的 `duration_ticks` 替换为 nominal base ticks（4/8/16/32→480/240/120/60），其余（含 whole/pickup、对齐）不动；用现有 `evaluate_rests` 跑 B1 restored rest dump。**这是投影，不是修改后正式结果**。

### 5.1 counts 与 cell 差异

| 单元 | 模型 | whole | half | quarter | 8th | 16th | 32nd | 旧→修正后 与 B1 不符 cell 数 |
|---|---|---:|---:|---:|---:|---:|---:|---|
| moujiki | 旧 expected | 50 | 2 | 14 | 53 | 2 | 3 | 5（69,70,78,147,156） |
|  | **修正 expected** | 50 | 2 | 14 | **55** | **3** | **0** | **1（只剩 156 whole）** |
|  | B1 实际 | 49 | 2 | 14 | 55 | 3 | 0 | — |
| seiza | 旧 expected | 3 | 3 | 1 | 26 | 98 | 1 | 1（21） |
|  | **修正 expected** | 3 | 3 | 1 | 26 | **99** | **0** | **0** |
|  | B1 实际 | 3 | 3 | 1 | 26 | 99 | 0 | — |
| plan_b | 旧 expected | 61 | 5 | 20 | 47 | 117 | 4 | 105 |
|  | **修正 expected** | 61 | 5 | 20 | **59** | **105** | 4 | **103** |
|  | B1 实际 | 0 | 5 | 19 | 52 | 105 | 4 | — |

> 修正只应用于 sub-beat rest（nominal 8th/16th/32nd；plan_b 共 12 拍）；pickup cell1 的 `duration=1(whole)/ticks=960`
> 与大时值异常未套用（若强行用 raw duration=whole，则 expected 变 whole 62 / quarter 19，属另一问题，见 §5.3）。

### 5.2 投影指标（`evaluate_rests`，B1 restored dump）

| 单元 | rest_glyph_f1 旧 → 修正投影 | rest_cell_exact 旧 → 修正投影 | cell exact |
|---|---|---|---|
| moujiki_natsu | `.9555 → .9960` | `.9524 → .9905` | 100/105 → 104/105 |
| seiza_ni_naretara | `.9924 → 1.0000` | `.9833 → 1.0000` | 59/60 → 60/60 |
| plan_b | `.4966 → .5239` | `.2836 → .2985` | 38/134 → 40/134 |

> plan_b 的 `.5239` 已高于 B0 记录的 `.5045`；其 F1 仍低的原因是 §5.3 的 whole/对齐，不是 16/32。

### 5.3 修正后仍存在的差异（与 16/32 无关，另案）

- **moujiki cell156**：expected whole×1，B1 无输出（1 格 whole rest 漏检/结构路径，非模板；B0-era 同样无）。
- **plan_b whole rest 0/61**：expected whole 61，实际 0；大量 whole 休止落在相邻 cell（如 expected whole@96→实际 97 等），是 whole/多小节/对齐问题（rest 的结构小矩形路径 + skeleton 对齐）。
- **plan_b 8th 52/59**：7 个差为 cell 对齐（如 cell166 的 6×8th 来自 truth cell167；cell167 期望修正后 6×8th；cell1 pickup 等）。
- **plan_b cell1**：pickup 1/4 小节，raw `duration=1(whole), ticks=960` → expected `duration_ticks=480` → quarter；actual 无。属 anacrusis whole-rest 编码，另核。
- **moujiki 156 / plan_b 103 个 diff cells** 主要是 whole/对齐；不在本次 16/32 模板审计范围。

## 6. 同机制其它单元（未纳入本次逐格审计，建议另核）

- **tuplet 16th/8th → 旧映射错位（与本次同类，低风险可一起修）**：
  - `aitsura_zenin_dousoukai` cell 120：1× `d8 tt320 tuplet3:2`（旧 16th → nominal 8th）；`doukoukai` cell 120 同（1×）。B1 本次未复测，修正 expected 后再看。
- **whole 与短时值不一致（疑多小节/压缩/对齐，勿直接套用 nominal 修正）**：
  - `black_shout` 8 处（cells 9,11,13,15,17,20,21,157）：raw `duration=1(whole), ticks=3840`，expected `duration_ticks=240`（8th）。
  - `yuushinron` 14 处（cells 4,12,13,14,15,18,20,21,22,34,36,44,45,101）：同类。
  - 这些更可能是多小节休止/显示格压缩或对齐造成的 tick 改写，建议另立任务核对，不与 16/32 修复混在一起。
- **plan_b cell1 / seiza cell21 的 ticks vs duration 不一致**：分别见 §5.3 / §2.3；建议 truth 采集侧核 alphaTab/GP5 导出。

## 7. 建议（分派）

1. **P0（推荐，评估侧，低风险）**：修 expected rest-kind 派生，不碰检测器：
   - 在 `measure_truth_load.py` 的 JSON→expected 路径保留 nominal 信息：`beats[]` 增 `duration`（raw）、或直接存 `rest_kind`（由 duration 映射：1/2/4/8/16/32/64 → whole/half/quarter/8th/16th/32nd/64th；附点仍是基 type）；`expected/measure.json` 可比对 `measure_expected.py` 允许字段。
   - `staff/rests_metrics.py::expected_rest_cells`（经 `rests_dump.py::base_kind_from_ticks`）改用 nominal `rest_kind`/`duration`；`duration_ticks` 继续用于拍位/时长/全小节 `full_bar` 判定。
   - 或最小侵入：仅 rest 指标侧从 raw truth 读 `duration` 映射 expected rest kind（但 expected/measure.json 仍是真源更一致）。
   - 加回归：tuplet 16th（80 ticks→16th）、tuplet 8th（160→8th）、grace-邻接 16th（60→16th）、dotted（720→quarter）与普通 straight 不变；重跑 5 truth/`moujiki`/`plan_b`/`seiza` 的 rest gates。投影值见 §5.2（以正式重跑为准）。
2. **P0（不改检测）**：B1 rest 保持现状（compact data + band 优化；task-19/21）；不要为这些 cell 调 16/32 阈值/模板/加第 2 proposal——那会把 8th 判成 16th 或过拟合 truth。
3. **P1（另案）**：plan_b whole rest 0/61 与 1 格对齐（skeleton/measure/多小节）；moujiki cell156 whole。
4. **P2（truth 卫生）**：核 plan_b cell1 pickup 的 `duration=1` 编码；核 seiza 21 拍 `ticks=120, duration=16`；`black_shout`/`yuushinron` 的 whole vs 短 ticks。
5. 在正式修 expected 前，若评估报告需要过门：建议把受影响 cell 记 `truth_conflicts`（`excluded_cells` 机制已有）或标注为 truth 待修，而不是记检测失败；本次审计**未改** truth/expected。

## 8. 限制与未验证

- 本任务只读：未改 truth/expected/src/tools；§5 的 f1/cell_exact 是 **in-memory 投影**，不是正式 gate 结果；正式修复后需重跑 `evaluate_rests`/评估门禁。
- `crops/` 来自 B1 review PNG 裁剪（含青色检测框叠加；review 图与 skeleton 页坐标约 0.98 缩放），不是原图无叠加裁片；用于目视确认 hook 数与字形类型。
- 行剖面日志来自 task-21 临时 debug 探针（已移除）；未对每个 cell 重做原图逐像素复核；seiza 21 只有 crop + 分值，无行剖面。
- B0-era dump 仅 moujiki 有；plan_b 无 B0 rest dump（B0 `.5045` vs B1 `.4966` 未能逐格归因）。
- 其它单元扫描（§6）仅基于 raw truth vs expected 的 tick/duration 对比，未跑 B1 实际；`black_shout`/`yuushinron` 的 whole 差异未定性。
- 未审计 `truth` 中非 rest 字段；未对 16/32 之外的 rest 类型（whole/half/quarter/8th 的漂移）做全量归因。
- `build/tmp/b1_truth_audit/` 不入库；论文归档如需附带 crops/日志，由 lead 决定复制到 `docs/research/figures/...`。

## 9. 复现与产物

```powershell
cd E:\Workspace\AIAOMR
.\.venv\Scripts\python.exe build\tmp\b1_truth_audit\scripts\gen_audit.py
$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe build\tmp\b1_truth_audit\scripts\project_corrected_metrics.py
```

- 主报告：本文件
- 审计目录：[`build/tmp/b1_truth_audit/README.md`](../../../build/tmp/b1_truth_audit/README.md)
- 总览图：[`crops/contact_sheet.png`](../../../build/tmp/b1_truth_audit/crops/contact_sheet.png)
- 关键数据：[`evidence/cells.json`](../../../build/tmp/b1_truth_audit/evidence/cells.json)、[`evidence/truth_mapping_summary.json`](../../../build/tmp/b1_truth_audit/evidence/truth_mapping_summary.json)、[`evidence/corrected_metrics_projection.json`](../../../build/tmp/b1_truth_audit/evidence/corrected_metrics_projection.json)、[`evidence/b0_vs_b1_moujiki.json`](../../../build/tmp/b1_truth_audit/evidence/b0_vs_b1_moujiki.json)
- 原始日志：[`logs/moujiki_cells_69_70_78_147.log`](../../../build/tmp/b1_truth_audit/logs/moujiki_cells_69_70_78_147.log)、[`logs/plan_b_cells_60_61.log`](../../../build/tmp/b1_truth_audit/logs/plan_b_cells_60_61.log)

## 附录 A：逐拍 mismatch（raw truth vs 旧 expected 派生）

- moujiki_natsu（5）：cell69 `d16 tt160 3:2` 80→32nd (nominal 16th)；cell70 同；cell78 同；cell147 ×2 `d8 tt320 3:2` 160→16th (nominal 8th)。
- seiza_ni_naretara（1）：cell21 `d16 tt120` 60→32nd (nominal 16th)。
- plan_b（13）：cell1 `d1 tt960` 480→quarter（pickup 异常，未套用修正，另核）；cell60 ×3 `d8 tt320 3:2` 160→16th；cell61 ×3 同；cell167 ×6 同（nominal 8th）；共 12 拍套用修正。
- 其它：aitsura cell120 ×1、doukoukai cell120 ×1 同类 tuplet 8th；black_shout 8 处、yuushinron 14 处为 whole↔短时值（另核）。

## 附录 B：接触表阅读方法

`crops/contact_sheet.png` 每张裁片上方 5 行：`unit cell page detected` / `raw truth`（d=duration, rawtt=raw ticks, tuplet） / `old expected (tick heuristic)` / `corrected (raw duration)` / `glyph` 行剖面摘要；下方为 review PNG 裁片：青色框即 B1 检测框（框内 label 如 `r16@L3` = 16th、`r8@L2` = 8th），可见 16th 为 2 个钩、8th 为 1 个钩；plan_b 60/61 的 tuplet 8th 裁片可见三连音 “3” 括号。

## 10. 已实现（P0 评估修复，task-32，2026-12-22）

按本报告 §3/§7 实现评估侧修复，**未改 truth JSON、检测器/src/tools/registry**；证据见
[`build/tmp/rest_truth_fix/README.md`](../../../build/tmp/rest_truth_fix/README.md) 与 `comparison.md`。

### 10.1 实现

- `measure_truth_load.py`：JSON truth 与 GP5 truth 的 beat 保留 nominal `duration`（GP duration
  enum 1/2/4/8/16/32/64；PyGuitarPro `Duration.value`）；`duration_ticks` 仍是 tuplet/附点缩放后
  的拍位时值。implicit rest 无 duration，走 fallback。
- `rests_dump.py` / `rests_metrics.py::expected_rest_cells`：full-bar 判定仍用
  `duration_ticks == bar_ticks`（whole/full_bar）；否则优先 nominal `duration` 映射基类型
  （whole/half/quarter/8th/16th/32nd/64th）；旧 expected 无 `duration` 时回退原
  `base_kind_from_ticks(duration_ticks)` 逻辑。
- `measure_expected.py`：expected beat 允许可选 `duration`；`_beats_equal` 仅在双方都有
  duration 时对账，旧 expected 仍合法。
- 派生 expected 重生成（`make_expected.py --freeze-measure --unit <id>`）：仅
  `aitsura_zenin_dousoukai`、`doukoukai`、`moujiki_natsu`、`plan_b`、`seiza_ni_naretara` 5 个
  单元；语义 diff 只新增 beat 的 `duration`（5,798 beat）并更新 `expected/manifest.json` 的
  measure sha，无其它字段变化。5 truth 的 expected 无 nominal 差异，未重写（走 fallback）。
- 回归测试 `python/aiaomr_assess/tests/test_rest_nominal_duration.py`（6 tests）：JSON loader
  保留 duration、tuplet 16th（80 ticks→16th）、tuplet 8th（160→8th）、grace 16th（60→16th）、
  dotted（720→quarter、1440→half）、旧 expected ticks fallback、full-bar ticks 规则、
  `evaluate_rests` 新旧 expected 对照、`_beats_equal` duration 对账。

### 10.2 复评结果（B1 fixed exe `91A79BE0…`，old expected vs new expected）

- old 阶段：11 个 new-ready P 全部 fail（`--no-deterministic` 报告，与 task-27 相同），5 truth
  全部 pass（deterministic 默认）。new 表为 deterministic 默认复评（`new_det/`）；moujiki 在 old
  expected 下因 `rest_fabrication` 硬门必 fail，其它 P 单元本就因其它门 fail。
- new 阶段：**无新增 fail gate**；5 truth 仍全部 pass（expected 未变）。

| 单元 | status old→new | rest_f1 | cell_exact | fab | 说明 |
|---|---|---|---:|---|---|
| aitsura_zenin_dousoukai | fail→fail | .2000→.1905 | .0533 | 76→77 | cell120 nominal 8th×2 vs actual 16th×2（既有对齐/识别，cell121 还有额外 16th×2）；无新 gate |
| doukoukai | fail→fail | .8125→.8125 | .75 | 18→18 | cell120 expected 8th×3、actual 在 cell119（既有 1 格对齐）；无变化 |
| moujiki_natsu | fail→**pass** | .9555→**.9960** | .9524→**.9905** | 5→**0** | 清掉唯一 fail gate `rest_fabrication`；仅余 cell156 whole 0/1 |
| plan_b | fail→fail | .4966→.5239 | .2836→.2985 | 76→70 | 16th 105/105；新增 exact cell 60/61；whole 0/62、cell167 对齐仍在 |
| seiza_ni_naretara | fail→fail | .9924→**1.0000** | .9833→**1.0000** | 1→**0** | rest 门全清；余 tab_slide_notes / fabrication / rest_tab_clear |

- **moujiki_natsu 由 fail 转 pass**（deterministic 默认，exit 0）；seiza/plan_b/aitsura/doukoukai
  仍因其它既有门 fail，但无新增 fail gate。
- 其余 6 个 new-ready P（expected 未重写）fixed exe 复评仍全 fail、old=new：go_go_maniac
  rest_f1 .8225；yuushinron .4037；black_shout .4058；eternal_flame .9245；parade_yorushika 1.0
  （仅 tab_slide_notes fail）；tenkyuu .8。
- 5 truth：kletka/night_dancer/old_man_and_sea/hanabi rest_f1 1.0、cell_exact 1.0、fab 0；
  staff_gallery staff-only pass（无 measure/rest）。

### 10.3 与 §5 投影的差异 / 剩余问题

- 正式结果与 §5.2 投影一致：moujiki .9960/.9905、seiza 1.0/1.0、plan_b .5239/.2985。plan_b
  fabrication 另由 76→70。
- **计数修正**：§5.1 投影把 plan_b pickup cell1 记作 quarter（旧/修正 whole 61、quarter 20）；
  真实 `expected_rest_cells` 对 1/4 弱起 sole rest 应用 full-bar 规则 → 旧/新 whole 均为 62、
  quarter 均为 19。实际 B1 在 cell1 无 rest，故不影响 rest 指标。其余 kind 计数与投影一致。
- aitsura cell120（tuplet 8th 实际被检为 16th，叠加既有 −6 格错位）使 rest_f1 轻微下降
  .2000→.1905、fab 76→77；无新 fail gate。doukoukai cell120 的 rests 落在 cell119（对齐偏移），
  指标不变。两者均在既有对齐/识别问题内，不是本次 expected 修正引入的新 fail。
- 其余问题（plan_b whole 0/62 + cell166/167 对齐、moujiki cell156 whole、seiza cell21 raw
  ticks=120 vs duration=16、black_shout/yuushinron whole↔短 ticks 仅出现在多小节休止压缩格
  beats=[] 故无 expected rest）仍按 §5.3/§6 另案，本次未改 truth。

### 10.4 门禁

- `pytest python\aiaomr_assess\tests -q` → **82 passed in 1.16s**；`ruff check
  python\aiaomr_assess` → All checks passed；`make_expected.py --check` → skeleton=16
  measure=16 failed=0；`check_units.py --strict` → ready=18/dev-only=7 exit 0；
  `git diff --check` clean。
