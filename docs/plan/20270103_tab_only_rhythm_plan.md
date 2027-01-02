# TAB-only 节奏读取实现计划（2027-01-03）

状态：**计划/草案，待实现**（截至 2027-01-03 未改产品代码与阈值）。类别：后续实现按 **A 类**（行为/CLI/输出变更）验收；本轮只新增评估数据、truth 修订、规范与计划文档。

依据：[TAB-only 节奏读取规范](../spec/tab_only_rhythm_spec.md)、[现状分析报告](../reports/20270103_tab_only_guitar_units_and_duration_analysis.md)、[AGENTS.md](../../AGENTS.md) §3.7、[threshold_policy.md](../architecture/threshold_policy.md)。

## 1. 规则摘要（与 spec 的 R0–R6 对齐）

- **TAB-only 即默认 TAB 有节奏层**：目标轨是 guitar/bass 且只有 TAB（无 staff 行）时，从 TAB 自身读符干/符梁/符尾/附点/连音/休止；**不做**“先检测节奏层再决定是否读”的运行时分类；读不到节奏 → lossy/abstain，**不默认四分、不回退只有品位的 TAB**。
- **否则不考虑节奏**：目标轨有 staff（staff+TAB）→ 节奏仍来自 staff；TAB 只是音高/弦位；纯 staff 不变。
- **拍号**：TAB-only 从 TAB 头/行首读（4/4、6/8），不默认；staff+TAB 从 staff 读。
- **调号**：TAB-only 不读；装配层用目标音高推断合理调号。**所有有 TAB 的目标**（TAB-only 或 staff+TAB）以推断为准；已有调号缺失/不符 → 推断覆盖；纯 TAB 只靠推理；staff-only 保持原读值。
- **谱号**：TAB-only 不读；装配层按乐器默认（bass→bass clef，guitar→treble clef）；skeleton clef 门对 TAB-only 不作硬门。staff+TAB/staff-only 的 clef 不变。
- **代码边界**：TAB 数字/列/几何共享；节奏检测独立为 `measure/tab_rhythm/`；`TabColumn`/`TabNote` 不加节奏字段；staff+TAB 路径不依赖节奏模块；调号推断独立于节奏。

## 2. 当前状态与阻塞（2027-01-03）

### 2.1 数据（已就绪）
- `P/bass/tu_ran_hao_xiang_ni`：ready；3 页 TAB-only（去简谱/水印）；truth=GP7（75 小节/282 音/4 弦标准调弦/4/4/♩=70/D 大调）；已按用户要求修订 truth：m58 整小节休止、m24 `(3,4)→(3,5)`（Slide 保持）；最终 truth sha256 `c71c0666…`；expected/measure v3（53 格/展开 75/282 音/tie 6/bar_mismatch 0）；`expected/skeleton.json`（display_model=explicit 4/8/7/2/6，`layout_pending=true`）。
- `V/guitar/haruhikage_tab`（6/8，11 图，m1–102）与 `V/guitar/tenshi_ni_fureta_yo_tab`（4/4，13 图，m1–78）仍 dev-only、truth null；本地 `check_units --strict`：ready=20 / dev-only=20（共 40 单元；旧 37 单元基线 + 3 个新 TAB-only 单元）。
- 数据事实（实现验收基准）：17 个二分（全部短符干，13 小节：m23/26/27/28/29/31/33/35/56/57/62/64/68；48 个单小节格与 truth 一致）；1 个非休止全音符= m69 tie-in（`(12)` 无干；来自 m68 half）；6 个 tie-in（m24/m38/m45/m46/m53/m69）；30 slide；37 rest beats = 27 整小节 + 8 十六分 + m60 附点二分 + 八分；5 个多小节格（4/8/7/2/6）；无和弦、无 tuplet、无 key_changes。两个吉他单元无二分（用户确认；无 truth）。
- 当前 truth 修订记录：`truth_edit.json`（m58 Beat 129 Rhythm Quarter→Whole；m24 Note 12 Fret 4→5 + pitch/Midi + slide 起点）；源 GP `E:\Bass Guitar\突然好想你\突然好想你.gp` 未动。

### 2.2 阻塞（需 P0 解决；按当前顺序）
1. **行计划/目标**：`include/aiaomr/common/row_spec.hpp` 的 `validate_row_plan` 要求 target 在 kept staff 行；`row_plan_from_instruments` 对无 staff 报 `TAB-only instrument output is not supported`。CLI `--instruments 'bass:tab*'` → `E_BAD_ARGUMENTS`；`--rows 'tab:guitar*'` → target staff 错误。`src/skeleton/api/targets.cpp`、`src/measure/internal/row_frame.hpp::target_staff_row_index` 同样只认 staff 目标。
2. **P purify 尺度**：`src/purify/p_flow.cpp::measure_page_geometry` 依赖 5 线 staff 组线距；TAB-only 无 5 线组 → `p_staff_spacing_unmeasurable`。P 类 TAB-only 必须给 TAB 线距/弦距尺度来源（或显式等价尺度），保持 20–30deg 归一化口径；具体 `deg` 语义（TAB 弦距 vs staff 等效间距）需与 skeleton/measure 统一并在参数文档记录。
3. **V purify video_row**：`src/purify/stitch/row/row_fragments.cpp::band_is_complete_row` 要求 `staff_lines>=5 && tab_lines>=3`（或纯 staff）；`row_model.hpp` 的 `kRowCompleteStaffLines/kRowMinTabLines` 无 TAB-only 分支；两首 V/guitar 用 `video_row`（`ordered_sequence` 冻结不动）。
4. **skeleton**：TAB-only header 不读 clef/key；需读初始拍号；target 行 kind=TAB；clef 默认按乐器；key 不读；`SystemRow.target`/相关注释与校验需允许 TAB 目标；`ScoreMeta` 需保留 time_signatures 与 target track/staff。
5. **measure**：`read_measure` 只出 `TabColumn`/`TabNote`，无节奏；`target_staff_row_index` 只认 staff；需 TAB-only 目标读取与节奏侧车。
6. **assemble**：`src/assemble/layout/rhythm.cpp::build_cell_rhythm` 的 events 只来自 staff symbols；TAB 列仅对齐音高；TAB-only 时 events 空 → `column_no_head` 默认四分。需 TAB 节奏源；`src/assemble/layout/tracks/model.cpp` 的 key 来自 skeleton（无推断）。
7. **评估门**：`python/aiaomr_assess/skeleton/skeleton_metrics.py::_signature_metrics` 对 P 的 `clef_ok/key_ok/time_ok` 是硬门；TAB-only/TAB 单元的 key/clef 需按 R4/R5 放宽；time 保持硬门。

## 3. 范围与非目标
- 做：guitar/bass TAB-only 的节奏读取与装配、TAB-only 拍号、装配层调号推断/覆盖、TAB-only 谱号默认、相应评估/测试/文档。
- 不做：staff 节奏算法、staff+TAB/纯 staff 的节奏来源、只有品位 TAB 的时值读取、tuplet、capo 建模、拍号推断、调号从 TAB 识别、音高准确率（m24/m58 数据修订已完成）。

## 4. 分阶段任务

### P0：规则/目标/前置贯通（先做；1–2 天量级）
**P0-1 行计划与目标（guitar/bass 的 TAB target）**
- 范围：`include/aiaomr/common/row_spec.hpp`、`src/cli/core/rows.cpp`、`src/skeleton/api/targets.cpp`、`src/measure/internal/row_frame.hpp`、相关文档（`docs/spec/row_plan_spec.md`）与单测。
- 改：`validate_row_plan` 允许 target 在 kept **TAB** 行且 instrument ∈ {guitar,bass}（`--instruments 'guitar:tab*'`/`bass:tab*`、JSON、full `--rows 'tab:guitar*'`）；不允许非 guitar/bass 把 target 放 TAB。`parse_instruments` 去掉 guitar/bass TAB-only 的拒绝；其它错误保持。`--rows` flat 简写（`tab`）保持现状/明确提示用全语法或 `--instruments`（避免无 instrument 歧义）。`assign_system_tracks`：无 staff、恰一 TAB → target=该 TAB；`target_staff_row_index`/`validate_target_rows` 接受 target 为 TAB 行。
- 验收：`--instruments 'bass:tab*'`/`'guitar:tab*'` 不再在参数期失败；`V/guitar` 两单元与 P 单元能进入 purify；非 guitar/bass 的 TAB-only target 仍拒绝；CLI/row plan 单测覆盖。

**P0-2 purify：P 的 TAB-only 尺度 + V video_row TAB-only**
- 范围：`src/purify/p_flow.cpp`、`src/purify/stitch/row/{row_fragments.cpp,row_model.hpp,row_geometry.cpp,row_assembly.cpp,row_dedupe.cpp}`、`src/purify/system_rows.*`（如涉及）、相关参数/阈值 registry、单测。
- P：`measure_page_geometry` 在无 5 线 staff 组时识别 4–6 线 TAB 块，以 TAB 弦距推导 `source_deg`（与 20–30deg 归一化及 `deg` 口径一致；记录 derivation，不伪造 measured；若改阈值按 §2.6 建 registry 证据）。
- V：`video_row` 完整行判据加“仅 1 个 kTab 块、4–6 弦、无 staff”分支；6 线 TAB 记 `kind=tab`，不再塞进 staff 行；`declared_staff_rows`/row assembler/dedupe/system_rows 的 TAB-only 分支；`ordered_sequence` 不动。
- 验收：P 单元 3 页 purify 通过并产出 16 个系统（按页 5/6/5）与 4 线 TAB 行；V guitar 两单元 purify 通过、行 kind=tab、按页 group；现有 staff+TAB/纯 staff P/V  purify 回归不变（含 `p_staff_spacing_unmeasurable` 的既有单测语义）。

**P0-3 skeleton：TAB-only 行/目标/拍号/谱号默认/key unknown**
- 范围：`src/skeleton/api/targets.cpp`、skeleton header/row build（`src/skeleton/api/*`、`src/skeleton/system/*`，以实际为准）、`include/aiaomr/skeleton/api.hpp`、单测。
- 改：rows 只有 tab；target=tab；`SystemRow.target`/注释/校验允许 TAB；TAB-only header 读初始拍号（从 TAB 行左端/头，4/4 或 6/8；不读 clef/key）；`meta.time_signatures` 填；`meta.key`/clef=unknown；clef 默认按乐器用于输出（bass→bass，guitar→treble；skeleton 的 clef 门对 TAB-only 只记录）。
- 验收：P 单元 skeleton 目标=TAB、time 4/4、clef/key 不读、行/系统/显示格正确；V guitar（6/8、4/4）同；staff+TAB/纯 staff 不变。

### P1：TAB 节奏读取模块（measure；1–2 天量级）
- 范围：新增 `src/measure/tab_rhythm/`（或同层独立模块；遵守文件 300 行/S 档或登记 M/L；不碰 `measure/tab/` 语义） + `include/aiaomr/measure/api.hpp` 的独立侧车（如 `TabRhythmReading`，仅 TAB-only 填；不修改 `TabColumn`/`TabNote` 语义）+ `src/measure/api/cells.cpp` 接线 + dump/review 证据 + 单测。
- 实现：stem（长/短/无；短干=二分）；beam（层数/组/斜梁/partial/休止在组内）；flag（1/2/3；不含 stub）；dot（干端/梁端/休止旁；×1.5/1.75）；tie（同弦同品；tie-in 无数字/`(n)`；跨小节；不同时值；弧 vs slide/slur；继承 string/fret）；rest（TAB 线内字形；附点；梁组内；整小节；多小节 count）；每小节 tick 合计；tie 链闭合；lossy 原因码；证据/置信度。
- 几何：全部相对 TAB 弦距/`deg`（禁 px 判定）；新阈值按 threshold_policy 记 derivation/owner/selection_method；短干/长干按相对长度（当前语料 1.0× vs 2.4–2.5×弦距）并作为风格能力（两首吉他无二分不强制）。
- 不做/边界：不改 `scan_tab_digits` 语义；tie-in 无数字不由 digit 检测硬凑；staff 检测器不直接复用（可共享低层 CC/几何/模板）；staff+TAB 路径不调用此模块。
- 验收：合成单测覆盖六类符号、tie 链、短/长干、休止在梁内、附点在梁端、多小节、tick 不符 lossy；P 单元逐格输出与 truth expected 对照（P3）；V guitar dev smoke 无崩。

### P2：装配层接线（节奏源 + 调号推断；0.5–1 天量级）
**P2-1 节奏源**
- 范围：`src/assemble/layout/rhythm.cpp`（`build_cell_rhythm`）、`src/assemble/layout/rhythm_internal.hpp`/`tracks/model.*`（按实际）、`include/aiaomr/assemble/api.hpp`、单测。
- 改：目标 TAB-only 且 `TabRhythmReading` 存在 → 从其事件生成 `RhythmEvent`/`Beat`；tie 合并；rest/多小节展开；拍号；缺失/abstain → 显式 lossy；不回退 staff/不默认四分；staff+TAB 仍走原 staff 路径（不读 TAB 节奏）。
- 验收：P 单元逐小节 beats/duration/rest/tie 与 truth expected 一致；TAB-only 的 tick 合计=1920；旧 staff 路径输出逐字节不变（基线）。

**P2-2 调号推断（所有有 TAB 目标；独立）**
- 范围：`src/assemble/layout/tracks/model.cpp`（初始 key 注入/覆盖）、可能的 new helper（key inference）及其单测；`python/aiaomr_assess/skeleton/skeleton_metrics.py::_signature_metrics` 门调整（key 对 TAB 单元只记录；time 硬门；TAB-only clef 只记录）；不改 staff-only key 读取。
- 算法（按 spec §6）：目标音高（当前 tuning+fret）按时值 pitch class；fifths ∈ [-7,7] 大调音阶；取调外时值最小；tie-break |fifths| → fifths≥0 → fifths；纯 TAB 写推断；staff+TAB 缺失/不符则覆盖；记录推断/覆盖证据；无音高证据 → 不推断并记原因。
- 验收：P 单元推断 D 大调（6.3% vs G 大调 7.5%）且输出 key D 大调；`key_ok` 对 TAB 单元只记录；staff-only 单元 key/门不变；全量 TAB 单元 key 输出/覆盖逐项记录；`key_changes` 保持现状策略。capo 当前未建模（written pitch 口径）。

### P3：评估、回归与文档（1 天量级）
- **合成单测**：六类符号+负例/混淆（短干 vs flag 碎片、rest 形近数字、tie vs slide、dot 在梁端、休止在梁组、多小节计数）；tick mismatch/lossy；tie 不同时值/跨小节；无干非 tie 拒；无短干不强制二分。
- **P 单元 truth 对账**：读 events 与 `expected/measure.json` 的 beats/duration/rest/tie 逐格比较（先 record-only，稳定后评估是否开硬门；不把 truth 当输入）；key 推断=D；time=4/4；282 音/17 二分/1 全音符/6 tie-in/37 rest/5 多小节与 truth 一致；`tab_rhythm` dump/review 证据。
- **V/guitar**：两单元 dev smoke pass（6/8、4/4；无二分/无 truth）；人工抽检若干格；6/8 分组、16 分梁、rest（如有）；不要求准确率门。
- **回归**：本地 40 单元（ready=20/dev-only=20；旧 37 单元基线保持）；staff+TAB（`V/bass/*`、`P/bass` staff+TAB 等）的**节奏来源/旧读取路径**不变（key 输出按 R4 推断/覆盖，逐项记录）、staff-only 完全不变；`check_units --strict`、`make_expected --check`（当前 skeleton=17/measure=17）、8 套件、health 7/7、layers(默认+strict)、format、config、spec、px、calibration、git diff --check；阈值/px/C4 按跨类要求列证据；报告含生产净行数与未验证项。
- **文档**：`module_contracts.md`（measure/skeleton/assemble/purify 契约）、`outline.md`（节奏来源/调号推断）、`assessment.md`（TAB-only 单元/门）、`row_plan_spec.md`（TAB target）、参数/阈值文档、本 spec/计划更新状态；报告结论。

### P4：清理/上线
- 清理临时 debug/dump（只写 build/tmp；不入库）；确认 dump/review 旧字段不变；提交分阶段（P0/P1/P2/P3 分开 commit；每阶段前向验证）；push 两远程并核对 `git ls-remote`。

## 5. 验收清单（Definition of Done）
- [ ] `guitar:tab*` / `bass:tab*` 在 `--instruments`（及 full `--rows`/JSON）被接受；非 guitar/bass 仍拒；P/V/guitar 目标贯通。
- [ ] P 单元端到端 `run_assessment --case tu_ran_hao_xiang_ni --until measure` 从 error/exit 3 变为 pass（或明确只剩可解释项）；truth 对账 events/durations 全部一致。
- [ ] 拍号读对（4/4、6/8、4/4）；调号在所有 TAB 单元按推断策略输出/覆盖并有记录；staff-only 不变。
- [ ] 纯 staff 输出/JSON 全部不变；staff+TAB 的节奏/旧读取路径不变（仅 R4 调号输出可能变化，逐项记录）；40 单元 sweep 结果记录；V/guitar dev smoke pass。
- [ ] 新阈值有 relative/deg 证据与 registry；无 px 判定；8 套件/health 7/7/各门禁通过；文档同步；报告含生产净行数与未验证项。

## 6. 风险与待定
- **P purify 尺度口径**：TAB 弦距 vs staff 等效间距与 `deg` 语义/参数文档需统一；影响 normalize/阈值；需先实测两 P TAB-only 单元（P 4/4）与 V（6/8、4/4）。
- **短符干=二分是风格能力**：当前只在《突然好想你》验证（17/17；48 格）；两首吉他无二分。其它渲染风格若不用短干，不能强制；如出现“有二分但无短干”的 TAB → 读不出则 lossy（不能猜）。
- **tie-in 无数字**：m38 确认，m24/m45/m46/m53 需逐格钉死；tie 两端时值不等；`(n)` 跨小节（m69）是另一种形式；note F1 不计 tie-in。“休止在梁内”“附点在梁端”需专门单测。
- **调号推断**：只有大调音阶+调外时值最小；可能有歧义（P 单元 D 6.3% vs G 7.5% 尚算清楚）；capo 未建模；`key_changes` 未推断；`major` default true；staff+TAB 覆盖可能改变既有输出 key（全量对比后决定是否只记录不硬改）。
- **谱号**：TAB-only 无谱号；本计划默认按乐器（bass/guitar）；如你要求另有规则需先改 spec。
- **评估指标**：节奏 duration 的 truth 对照先 record-only 还是直接硬门需定；新增评估 schema/字段会改 dump/review；建议先 record-only 一轮。
- **无 truth 的吉他单元**：只能 smoke+人工；不能声称准确率。
- **只有品位 TAB-only**：不支持；按 R0 读不到即 lossy；不要偷偷走默认四分。

## 7. 现在本轮已做（2027-01-03，不改变上述待实现状态）
- truth 修订（P/bass/tu_ran_hao_xiang_ni）：m58 整小节休止、m24 `(3,4)→(3,5)`（Slide 保持）；最终 truth sha256 `c71c0666…`；`truth_edit.json`；expected/measure v3；m18 未动；源 GP 未动。
- 新增评估单元与去简谱/水印：`P/bass/tu_ran_hao_xiang_ni`（3 页）、`V/guitar/haruhikage_tab`（11 页）、`V/guitar/tenshi_ni_fureta_yo_tab`（13 页）；本地 `check_units` ready=20/dev-only=20。
- 文档：现状分析报告 §7、本计划、[tab-only 节奏规范](../spec/tab_only_rhythm_spec.md)。
- **未改产品代码/阈值；P 单元当前仍会因 P0 前置失败（CLI 参数/ P purify）**。
