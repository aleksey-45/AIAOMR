# BLSME 统计模板 B1 实现结果（2026-12-22）

- 状态：**BLSME B1 实现、独立 review、收尾校准/验证完成；C3 core 修复后 66/66 运行、仅余 1 个 6357acc 前既有 old_man slide fail；truth 冲突审计 + P0 评估修正完成（moujiki P fail→pass）；C3 full、hard negatives、acquisition 验证待完成**
- 基线：B0 = HEAD `6357acc`（未改动、未保留运行时回退路径）
- 最终 exe：`build/ninja/src/cli/aiaomr.exe` sha256 `91A79BE0BB7AD9E7F4604C0A9ABAB10BC235A7DF58610F86A2760019C7174567`（18:03 修复版）；`aiaomr_measure_tests.exe` sha256 `68AE706A7E44108AA129BC0AEC1EFF9520A0E6A09BE8DFCB5FDB2EB166031367`。
- B0 6357acc exe（task-28）：sha256 `DFA8F3513F4CEDA1B723BEC31C7896F60BB7DEF4DA99E40690AC8B5D1A2EB0AB`（`build/tmp/b0_tree/...`）；B1 初版 exe `68F21919…`（C3 core 3 fail 的归因对象）。
- 相关：[计划](../plan/20261222_blsme_template_b1_plan.md)、[模板生成报告](20261222_blsme_template_generation.md)、[最终验证记录](../../build/tmp/b1_final_verify/README_t30.md)

## 1. 实际实现

### Head：3 proposal + 6 verifier

- `head_prototype_data.inc`（compact hex，**56 行 / 14,163 B**）：6 个 BLSME mean 原型（solid/half/whole 各 2，4-bit soft-nibble），3 个 proposal = 每类 0 号；已删除合成椭圆/环生成、`compact_templates` 分支/字段与旧扫描常量。
- 初筛只扫 3 个 proposal 模板；复核在候选中心 ±2px 内对同类 2 个原生尺寸 verifier 各做一次小 ROI `matchTemplate`，取 max 作为 `prototype_score`（`raw_ncc` 语义改为 prototype score）。
- `HeadTemplate` 拆为 matching image/weight 与 `HeadFrame`；frame 直接取资产 `blsme::kHeadClassFrames`，几何门（hole/ring/interior/whole fallback）继续使用 frame，stem 锚点/audit 的模板宽高/角度语义保持。
- frame：solid `1.32×0.84@-35°`、half `1.32×0.96@-35°`、whole `1.624×1.072@0°`。
- proposal floor 新增 3 个按类常量（derivation=入口 − .05，非 measured）：`kProposalSolidNccMin=.53`（`kSolidCheckNccMin .58`−.05）、`kProposalHalfNccMin=.50`（`kHollowNccMin .55`−.05）、`kProposalWholeNccMin=.35`（`kHollowGeometryCheckNccMin .40`−.05）；为跨 verifier / outlier 字体（Leland whole、Engraver half）留召回余量，只影响初筛、不改变接受/拒绝。
- `solid_enough` 只看 frame 椭圆内墨迹：空/低墨（无面积 >1 轮廓）→ `best_solidity=0` → 拒绝（不再默认放行）；实心度阈值沿用既有 `.62` 字面量，非新增 C4 规则。
- 阈值改动（4 条，均为 derivation，不是 measured）：`kHalfHoleRatioMax .62→.72`、`kWholeHoleRatioMax .48→.60`、`kHollowCoverageMin .80→.70`、`kHollowCoverageCheckMin .78→.68`；`kSolidNccMin=.72`、`kHollowNccMin=.55` 仍为 legacy（待 dev/C3 重标）。

### Rest：4 proposal + 11 原型（7 verifier-only），去掉 hook 派生

- 初筛 quarter/eighth/16th/32nd 各 1 个 proposal；复核 quarter 2、eighth/16th/32nd 各 3，候选 ROI 内取 max；16/32 不再由 `eighth + hooks` 派生。
- 删除 `find_multi_rests`、`accepts_hook`/`accepts_low_hook`、旧 rest 9 个门常量、`hook_boxes` 填写、`extra_hook_gate` trace budget 及相关死字段；保留长休止压制短候选的合并规则。
- `RestGlyphTemplate`/`eighth_rest_glyph()` 保持给 `marks/accidental_scan` 使用；数据为 compact flat row-major `#.` 串（`rest_template_data.inc`，**50 行 / 14,195 B**），`make_rest_bank` 从 `data + y*width` 构造稳定行指针。
- `scan_line` 增加垂直 band 裁剪（只对 anchor 附近 rows 建响应/精确评分）+ 只对粗筛通过的 dy 精确复算，显著降低 rest 大模板开销。
- 新 rest 门（9 条，derivation，非 measured）：proposal `.80/.62/.78`；verify `.85/.78/.88`；**16/32 short verify coverage 单列 `kRestShortVerifyMinCoverage=.90`**、precision `.66`、score `.80`（q/e 仍 `.85`）。task-29 修复说明：假 16th winning coverage `.851–.884`、5 单元真 16/32 最低 `.922`（staff_gallery 32nd .922、plan_b .937、seiza .978、moujiki .987、eternal .980）→ `.90` 分离；`rest_template.cpp` +4/−2。
- task-21 定位 16/32 错分为 B0 既有 / truth-glyph 冲突（详见 §4），未改 rest 逻辑、未恢复 hook；debug 已清。
- C3 core 归因+修复（task-28/29/30）：B1 初版 3 个新 fail = hanabi rot±2_scale-0.70（rest gates）+ old_man rot-0_scale-0.70（tab_slide_notes）。B0 6357acc 复跑同输入：hanabi 两 cell pass→B1 引入；old_man 6357acc 已 fail 且与 B1 完全相同（缺 `cell11/s2:8:outDownwards`）→ 6357acc 前已有、旧 `6e0b32b5` 过时。修复后 hanabi 两 cell 恢复 `rest_f1=1.0`、`rest_cell_exact=1.0`、`rest_fab=0`、`rest_tab_clear=0`（与 B0 同值）；old_man 仍为既有 slide fail。

## 2. 代码/数据量（相对 B0 `6357acc`）

- `src+include` 生产逻辑（排除 tests 与 `.inc`，tracked）：**−131 行**（51,115→50,984）。
  - head：**−24 行** = `src/measure/staff/head/**`（.cpp/.hpp，1768→1747，**−21**）+ `include/aiaomr/measure/api.hpp`（857→854，−3；删除 `compact_templates`）。明细：candidate +44、head_templates.cpp −68、head_templates.hpp +8、internal.hpp +11、scan.cpp −18、hollow +1、verify +1、decision 0。
  - rest：**−107 行**（rest/** + rest_internal.hpp + internal/rest_glyph.hpp + internal/template_match.hpp + evidence/trace_json.hpp）；task-29 `rest_template.cpp` +4/−2（净 +2，原 −109）。
- 数据（相对 B0 `6357acc`）：head `head_prototype_data.inc` 为**新资产 56 行 / 14,163 B**（B0 无此文件，旧合成模板在代码中生成）；rest `rest_template_data.inc` **91 行 / 2,552 B → 50 行 / 14,195 B**（+11,643 B）。合计数据 +15 行 / +25,806 B。
- 测试：tracked tests **+63 行**（17,213→17,276；task-29 修复未改测试）。全部 tracked `src+include`（含 tests/.inc，含已入库的新 head inc）**−53 行**（68,569→68,516）。
- 全部 tracked diff（6357acc→B1+fix+truth 审计，含 `fc8f084`、`e89adfb`、`a06097f` 与 docs/tools）：**+6,569 / −1,396（净 +5,173）**；主要新增量来自 `tools/font_template_export.py`/`font_templates.py`、`docs/research/figures/blsme/manifest.json`、规范/报告等，非生产代码。P0 评估修复另加 expected 数据 +5,798 行（仅 `duration` 字段）与 Python/测试改动，不计入生产代码。

## 3. 验证结果（最终 exe，日志在 `build/tmp/b1_final_verify/`）

### 测试/门禁

- 8 个 C++ tests 全过：**250 cases / 14,123 assertions**（B0 248/14,067；measure 83→85 cases、11,823→11,879 assertions；其余套件与 B0 相同）。
- health **7/7 Passed**；`check_layers --strict-submodules`、`check_format`、`check_config_defaults`、`check_spec_counts`、`git diff --check` PASS。
- calibration：`--build` → **449 条**（skeleton 114 + measure 136 + constexpr 199；新增第 9 条 rest 门 `kRestShortVerifyMinCoverage=.90`）；`--strict-evidence` PASS（measured 2 / derived 67 / legacy 380；raw calibrated 2 / comment_only 31 / uncalibrated 416）；`--freeze` 成功（`rules_total_baseline` 445→449；其余预算保持 uncalibrated 363 / comment_only 17 / unmeasured 380 / owner 379 / selection 379；px 0/18/58）；`check_px_thresholds --strict` PASS（73/73、legacy 58/58）。
- pytest：76 passed（默认系统 TEMP；若把 TMP/TEMP 指向 `build/tmp/temp`，`test_clean_review_root_rejects_uncontrolled[root]` 会因测试根受控而失败，非回归）。

### 5 truth `--until measure`（全部 pass）

| 单元 | heads | hollow | counts mismatch | tab F1 | rest F1 | 首跑 duration_ms |
|---|---:|---:|---:|---:|---:|---:|
| kletka | 480/480 | 1/1 | 0 | 1.0 | 1.0 | 3,274（B0 3,449） |
| night_dancer | 352/352 | 5/5 | 0 | 1.0 | 1.0 | 7,541（B0 8,260） |
| old_man_and_sea | 111/111 | 0/0 | 0 | 1.0 | 1.0 | 2,520（B0 2,645） |
| staff_gallery | 648/648 | 24/24 | 0 | — | — | 4,628（B0 5,249） |
| hanabi | 303/303 | 19/19 | 0 | 1.0 | 1.0 | 2,243（B0 2,367） |

- 合计 heads **1,894/1,894**、extra 0、hollow **49/49**、counts mismatch 0；deterministic pass。
- `tenshi` stress 仍 fail（791/829、extra 34、hollow 7/9、counts 5；measure pass F1 0.9974），与 B0 相同，非门。

### C3 core 66 归因与修复（task-28/29/30）

- **B1 初版 exe `68F21919…` 的 3 个新 gate failure**：
  - `V_rotate_x_scale/hanabi/rot-m2_scale-0.70`（rest）：`rest_glyph_f1=0.7273`（11/11，TP8 FP3 FN3）、`rest_cell_exact=0.7`（7/10）、`rest_fabrication=3`、`rest_tab_clear=0`。
  - `V_rotate_x_scale/hanabi/rot-p2_scale-0.70`（rest）：`rest_glyph_f1=0.8696`（actual 12 / expected 11，TP10 FP2 FN1）、`rest_cell_exact=0.8`（8/10）、`rest_fabrication=2`、`rest_tab_clear=1`。
  - `P_rotate_x_scale/old_man_and_sea/rot-0_scale-0.70`：`tab_slide_notes=0.6667`（matched 1 / actual 1 / expected 2，缺 `cell11/s2:8:outDownwards`）。
- **B0 6357acc 同输入复跑**（task-28，`build/tmp/b0_tree`；B0 exe `DFA8F351…`；输入 digest 与 B1 一致）：
  - hanabi 两个 cell 均 **pass**：`rest_glyph_f1=1.0`（11/11）、`rest_cell_exact=1.0`（10/10）、`rest_fabrication=0`、`rest_tab_clear=0`（rot-p2 的 `rests=11`；B1 为 12）→ **B1 引入**。
  - old_man：B0 **已 fail** `tab_slide_notes=0.6667`，失败明细与 B1 逐字相同，且全部 measured 指标差异为空集 → **6357acc 前已有，非 B1 引入**；旧归档 exe `6e0b32b5…`（12/17，早于 slide/slur/tie 与 6357acc）为过时基线。
- **B1 引入的根因**：B1 初版 16/32 short verify 共用 coverage `.85`；低 scale（0.70）+旋转下，B1 把 quarter 误读为 16th：rot-m2 的 cells 16/28/36（3 FP+3 FN）、rot-p2 的 cells 16/43（2 FP+1 FN）；B0 这些 cell 与 expected 完全一致。hanabi 的 tab_note_f1/fabrication/coverage 等不变。
- **修复（task-29）**：新增 `kRestShortVerifyMinCoverage=.90`（只作用于 16/32 short verify；quarter/eighth 仍 `.85`），`rest_template.cpp` +4/−2（净 +2）。derivation（非 measured）：假 16th winning coverage `.851–.884`；5 单元真 16/32 最低 `.922`（staff_gallery 32nd .922、plan_b .937、seiza_ni_naretara .978、moujiki_natsu .987、eternal_flame .980）；`.90` 分离两者。
- **修复后 C3 core fixed 复跑**（当前 exe `91A79BE0…`，18:03；`build/tmp/b1_c3_core_fixed/`）：**66/66 runs、crashes 0、gate_failures 1**（仅 old_man rot0 的既有 `tab_slide_notes` fail；对比 B1 初版 3 fail；exe_stable=True）。hanabi rot-m2 与 rot-p2 均 **pass**，`rest_glyph_f1=1.0`、`rest_cell_exact=1.0`、`rest_fabrication=0`、`rest_tab_clear=0`、`rests=11`（与 B0 完全同值）；V_rotate 18/18、V_noise 12/12 均 pass。**归因证据**：`build/tmp/b0_c3/README.md`、`comparison.md`、`hanabi_rest_cells.md`、`b0_results.json`、`b1_selected_records.json`；fixed 对比：`build/tmp/b1_c3_core_fixed/compare_fixed.md`。

### 性能/候选（B0 → 最终 exe；`staff.done`/`run.finished` timings）

- verified 候选（B0→最终）：kletka 480→**490**；night_dancer 702→**591**；staff_gallery 904→**907**；old_man_and_sea 357→**506**；hanabi 365→**396**（最终 proposal floors 为 .53/.50/.35，仍接近 B0；均在 5 truth 无新增 FN/FP）。
- head template_* 合计 ms（B0→最终 fixed exe）：kletka 542.0→**113.1**；night 1834.7→**413.4**；old_man 323.6→**66.3**；staff_gallery 1886.2→**397.7**；hanabi 293.7→**52.8**。
- rest 阶段 `measure_rests_sum` ms（B0→最终 fixed exe）：kletka 1877.7→**864.8**；night 5736.6→**2087.1**；old_man 1077.3→**499.2**；staff_gallery 5025.3→**1974.9**；hanabi 855.7→**421.0**；`measure` ms：staff_gallery 1006.2→**640.4**、night 1156.9→**687.1**。
- `run_assessment` 墙钟（含 write/dump/review，B0→最终 fixed exe，C3 core fixed 结束后的安静复跑）：kletka 5.72→**5.37 s**；night 13.00→**11.67 s**；old_man 4.32→**4.36 s**；staff_gallery 5.54→**4.94 s**；hanabi 3.96→**3.82 s**（机器负载有 ±1–2 s 抖动）。

### Hard-negative 现有证据（acceptance-level；不是完整候选级分数集）

- 5 truth 的 accepted heads / hollow 与 B0 **逐项相同**（kletka 480/1、night 352/5、staff_gallery 648/24、old_man 345/4、hanabi 303/19），extra 0、hollow 49/49；没有新增接受级 FP/FN。
- `staff_gallery` 的 5 个已知高 coverage 负例（`hollow_analysis.md`）在 B1 下仍未被接受：B1 的 accepted head 集合与 B0 相同（648/648 truth、extra 0），若其中任一被收为头会破坏该集合；hollow 仅接受 24/24 truth。**注意：这只能证明 accepted-level 未新增 FP，不能证明候选分数分布/被拒原因逐项不变。**
- `tenshi` stress 仍 fail，与 B0 同为非门（结构/extra 等既有问题）；没有因 B1 新增通过或额外失败。
- 尚未建立：全候选池 hard-negative 分数分布、逐候选 B0/B1 对账、以及非 truth 页面的未标注 hard-negative 集；论文只能按上述 acceptance-level 证据表述。

## 4. 已知风险/未完成（必须写进论文限制）

1. B1 共 **16 条 new/changed 阈值/常量**（3 新 head proposal `kProposal*` + 9 新 rest 模板门（含 task-29 `kRestShortVerifyMinCoverage=.90`）+ 4 head 改值）均为 **derivation**，不是 measured；短 verify coverage `.90` 来自 C3 hanabi 假 16th 与 5 单元真 16/32 的 dev 分离观测（同一 C3 dev 回归用于定阈值，有 dev 过拟合风险），其余 head/rest 数值仅源码注释 dev 观测；`kSolidNccMin=.72`、`kHollowNccMin=.55` 仍是 legacy，源码注释注明待 dev/C3 measured 重标。不能声称已完成 acquisition 校准。
2. 16/32 的“错分”（moujiki 3×32nd→16th、cell147 2×16th→8th；plan_b 16th 105/117）经 task-21/26 定位为 **B0 既有 / 评估侧 expected 映射 bug**：expected rest kind 曾由 tuplet/grace 缩放后的 `duration_ticks` 反推，把 nominal 16th/8th 误标为 32nd/16th，图中字形与 B1 检测一致；**不是 B1 回归**。P0 评估修复（保留 nominal `duration`，见 [truth 审计 §10](20261222_rest_truth_conflicts.md)）后用 B1 fixed exe 复评 11 个新 ready P：**moujiki fail→PASS**（rest_f1 .9555→**.9960**、exact .9524→**.9905**、fab 5→**0**）；seiza rest_f1 .9924→**1.0**、exact→**1.0**（其余既有门仍在）；plan_b rest_f1 .4966→**.5239**、exact .2836→**.2985**（whole 0/62 与个别 cell 对齐仍是另案）；aitsura .2000→**.1905**（修正 nominal 8th×2 后轻微下降，无新 fail gate）；doukoukai 不变；其余 6 个 expected 未变单元 old=new；**无新增 fail gate**。旧 task-27 的 P 数值（`.9555/.9924/.4966/.2000`，coverage .85 旧 exe）已被取代。`plan_b` 无 B0 dump，没有同输入 B0 基线可比（旧 .5045 不能当作 B0 对照）；whole/对齐等 truth 侧残留仍待另案。
3. 候选召回尚未做“B0 全候选集 vs B1 proposal 集”的逐候选对齐表；当前证据是 verified 候选数接近 B0、5 truth accepted heads 1:1 与 fixture 回归；**C3 core 66 已按 B1 fixed exe 复跑完成：66 runs / 0 crashes / 1 gate failure（old_man rot0 slide，经 B0 6357acc 确认为 6357acc 前既有；hanabi 2 个 B1 回归已恢复，exe_stable=True；见 §3）**；C3 full、hard negatives、C1–C4 acquisition 尚未按 B1 完成/建立；5 truth 的 hard negatives 完整集仍未建立。
4. 复核 best score 只写 `StaffRest.confidence`；未新增 prototype_id/被拒候选 trace；`hook_boxes` 字段保留但恒空。
5. `tenshi` 仍 fail（与 B0 同、非门）；新 ready P 中只有 **moujiki 转 PASS**，其余仍因既有 slide/对齐/fabrication 门 fail；plan_b whole 0/62、moujiki cell156 whole、seiza tab_clear 等 truth/对齐问题仍在（另案）。
6. B1 代码已提交为 `fc8f084`（docs 标记 `897e69e`）；C3 归因后的 rest 修复为 `e89adfb`；truth 审计报告为 `a06097f`；P0 评估修复为 `75365df`（未改 truth JSON、原图；派生 expected 仅加 nominal duration）；字体仅在 `build/tmp/font_study/fonts`（OFL，未入库）。

## 5. 复现/入口

- 构建/测试记录：[build/tmp/b1_final_verify/README_t30.md](../../build/tmp/b1_final_verify/README_t30.md)（task-24 历史见同目录 `README.md`）
- 5 truth 输出：`build/tmp/b1_final_verify/assess/`
- 模板生成：`tools/font_templates.py`；产品导出：`tools/font_template_export.py`（`--check` 双目录）
- 材料留档：`docs/research/figures/blsme/`
