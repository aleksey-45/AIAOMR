# BLSME 统计模板 B1 实现结果（2026-12-22）

- 状态：**BLSME B1 实现、review、收尾与 C3 修复完成；最终采用长休止共享 verify `.85/.775/.873`（task-39，无 eighth 专属门/2 常量）；C3 core 65/66（仅既有 old_man slide fail）；full pre-fix 152/156，修复后 hanabi 34/36（仅 2 旧低 DPI）、P_extra 84 0 变化（含 P_jpeg/P_contrast 48）、9 单元 kind 0 变化、quarter 0 新 FP，覆盖 135/156（余 21 个 da_shi ungated 条件未重跑）；truth 冲突审计 + P0 完成（moujiki PASS）；CLI eval dump-level 已启用；hard negatives/acquisition 待完成**
- 基线：B0 = HEAD `6357acc`（未改动、未保留运行时回退路径）
- **B1 测量 exe**：`build/ninja/src/cli/aiaomr.exe` sha256 `DB753B88D406F8BD77F81F5EE02C2B9DC20FEA38F1FE8A2A6BC99CA362A8DDB2`（21:31 shared-gate + eval dump-level）；`aiaomr_measure_tests.exe` sha256 `9918CB7F53F2133EA09025CEB7C81A25A2C73FD63279852E8B37C96F385657BA`（21:03 shared-gate）。其后 `7c9ebf1`/`7806734`/`02e4661` 三个 purify/skeleton 提交未重跑 B1/C3/truth。
- 历史 exe：B0 6357acc `DFA8F351…`（`build/tmp/b0_tree/...`，task-28 归因）；B1 初版 `68F21919…`；task-29 fixed `91A79BE0…`（18:03）；task-36 `175E6F58…`（20:16）；task-39 验证副本 `BF3F8E55…`。
- 相关：[计划](../../plan/20261222_blsme_template_b1_plan.md)、[模板生成报告](20261222_blsme_template_generation.md)、[task-30 验证记录](../../../build/tmp/b1_final_verify/README_t30.md)、[task-39 shared-gate 验证](../../../build/tmp/rest_design/shared_gate/README.md)、[task-36 eighth 修复](../../../build/tmp/rest_design/dpi_fix/README.md)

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
- 新 rest 门（**9 条**，derivation，非 measured）：proposal `.80/.62/.78`；**长休止 quarter/eighth 共享 verify `.85/.775/.873`（`kRestVerifyMinPrecisionRatio=.775`、`kRestVerifyMinScore=.873`；task-39 删除 eighth 专属门/2 常量）**；**16/32 short verify `kRestShortVerifyMinCoverage=.90`、precision `.66`、score `.80`**。task-29 短 coverage：假 16th `.851–.884` vs 真 16/32 最低 `.922`；长休止重标定：C3 hanabi `dpi-150_scale-1.40` 真 8th `.8756–.878/.779–.783` vs 旧 `.88/.78`、同网格假 8th score `.8709`、quarter 真 ≥.905 且 0 新 FP。`rest_template.cpp` 相对 task-36 净 −5（+7/−12），无逐 cell 特判。
- task-21 定位 16/32 错分为 B0 既有 / truth-glyph 冲突（详见 §4），未改 rest 逻辑、未恢复 hook；debug 已清。
- C3 归因+修复（task-28/29/30/36/39）：初版 core 3 新 fail = hanabi rot±2_scale-0.70（rest）+ old_man rot-0_scale-0.70（slide）；B0 6357acc 同输入 hanabi pass、old_man 同值 fail（6357acc 前既有；旧 `6e0b32b5` 过时）→ 短 coverage 修复（task-29）；full 唯一新回归 `V_dpi_x_scale/hanabi/dpi-150_scale-1.40` 经 task-36 eighth 专属门、task-39 合并为长休止共享 verify `.775/.873` 修复；详 §3。

## 2. 代码/数据量（相对 B0 `6357acc`）

- `src+include` 生产逻辑（排除 tests 与 `.inc`，tracked）：**−116 行**（51,115→50,999）。
  - head：**−24 行** = `src/measure/staff/head/**`（.cpp/.hpp，1768→1747，**−21**）+ `include/aiaomr/measure/api.hpp`（857→854，−3；删除 `compact_templates`）。明细：candidate +44、head_templates.cpp −68、head_templates.hpp +8、internal.hpp +11、scan.cpp −18、hollow +1、verify +1、decision 0。
  - rest：**−103 行**（rest/** + rest_internal.hpp + internal/rest_glyph.hpp + internal/template_match.hpp + evidence/trace_json.hpp）；task-36 时 −98，task-39 删除 eighth 门后 `rest_template.cpp` −4（相对 B0 累计 +136/−140）→ −103。
  - CLI dump-level（f6ff7d9）：**+11 行**（options.cpp +6、options.hpp +1、pipeline_stages.cpp +1、pipeline_stages.hpp +3）；合计 head −24 + rest −103 + CLI +11 = **−116**。
- 数据（相对 B0 `6357acc`）：head `head_prototype_data.inc` 为**新资产 56 行 / 14,163 B**（B0 无此文件，旧合成模板在代码中生成）；rest `rest_template_data.inc` **91 行 / 2,552 B → 50 行 / 14,195 B**（+11,643 B）。合计数据 +15 行 / +25,806 B。
- 测试：tracked tests **+81 行**（17,213→17,294；含 f6ff7d9 新增 CLI review_publish_test）。全部 tracked `src+include`（含 tests/.inc，含已入库的新 head inc）**−20 行**（68,569→68,549）。
- 全部 tracked diff（当前工作树 vs B0，含 B1/后续修复、docs/registry/expected 与用户 font_* 文档整理）：**97 文件 +12,651 / −2,890**；非生产新增主要来自 `tools/font_template_export.py`/`font_templates.py`、`docs/research/figures/blsme/manifest.json`、规范/报告与 P0 expected 数据（+5,798 行仅 `duration` 字段）；未计未跟踪的 `docs/research/font_*` 新文件与 `.vscode`。

## 3. 验证结果（最终 exe，日志在 `build/tmp/b1_final_verify/`）

### 测试/门禁

- 8 个 C++ tests 全过：**251 cases / 14,129 assertions**（measure 85/11,879；cli 28/500，含 f6ff7d9 新增 review_publish_test；B0 248/14,067）。
- health **7/7 Passed**；`check_layers --strict-submodules`、`check_format`、`check_config_defaults`、`check_spec_counts`、`git diff --check` PASS。
- calibration：`--build` → **449 条**（skeleton 114 + measure 136 + constexpr 199；删除 2 条 eighth 规则，共享长休止 verify 改 `kRestVerifyMinPrecisionRatio=.775`/`kRestVerifyMinScore=.873`）；`--strict-evidence` PASS（measured 2 / derived 67 / legacy 380；raw calibrated 2 / comment_only 31 / uncalibrated 416）；`--freeze` 成功（`rules_total_baseline` 445→449；其余预算保持 uncalibrated 363 / comment_only 17 / unmeasured 380 / owner 379 / selection 379；px 0/18/58）；`check_px_thresholds --strict` PASS（73/73、legacy 58/58）。
- pytest：**82 passed**（task-32 后；默认系统 TEMP）。

### 5 truth `--until measure`（全部 pass）

| 单元 | heads | hollow | counts mismatch | tab F1 | rest F1 | 首跑 duration_ms |
|---|---:|---:|---:|---:|---:|---:|
| kletka | 480/480 | 1/1 | 0 | 1.0 | 1.0 | 3,743（B0 3,449） |
| night_dancer | 352/352 | 5/5 | 0 | 1.0 | 1.0 | 8,519（B0 8,260） |
| old_man_and_sea | 111/111 | 0/0 | 0 | 1.0 | 1.0 | 2,811（B0 2,645） |
| staff_gallery | 648/648 | 24/24 | 0 | — | — | 5,080（B0 5,249） |
| hanabi | 303/303 | 19/19 | 0 | 1.0 | 1.0 | 2,511（B0 2,367） |

- 合计 heads **1,894/1,894**、extra 0、hollow **49/49**、counts mismatch 0；deterministic pass。
- 本轮（final exe 21:31）与其它评估并行、机器负载偏高，duration 仅记录；task-30 安静值 3274/7541/2520/4628/2243 ms 见 [README_t30.md](../../../build/tmp/b1_final_verify/README_t30.md)。shared-gate 后 5 truth 指标/kind 与 task-30 逐项不变（`summary_t40.json`）。
- `tenshi` stress 仍 fail（791/829、extra 34、hollow 7/9、counts 5；measure pass F1 0.9974），与 B0 相同，非门。

### C3 core/full 归因与修复（task-28/29/30/36/39）

- **B1 初版 exe `68F21919…` 的 3 个新 gate failure**：
  - `V_rotate_x_scale/hanabi/rot-m2_scale-0.70`（rest）：`rest_glyph_f1=0.7273`（11/11，TP8 FP3 FN3）、`rest_cell_exact=0.7`（7/10）、`rest_fabrication=3`、`rest_tab_clear=0`。
  - `V_rotate_x_scale/hanabi/rot-p2_scale-0.70`（rest）：`rest_glyph_f1=0.8696`（actual 12 / expected 11，TP10 FP2 FN1）、`rest_cell_exact=0.8`（8/10）、`rest_fabrication=2`、`rest_tab_clear=1`。
  - `P_rotate_x_scale/old_man_and_sea/rot-0_scale-0.70`：`tab_slide_notes=0.6667`（matched 1 / actual 1 / expected 2，缺 `cell11/s2:8:outDownwards`）。
- **B0 6357acc 同输入复跑**（task-28，`build/tmp/b0_tree`；B0 exe `DFA8F351…`；输入 digest 与 B1 一致）：
  - hanabi 两个 cell 均 **pass**：`rest_glyph_f1=1.0`（11/11）、`rest_cell_exact=1.0`（10/10）、`rest_fabrication=0`、`rest_tab_clear=0`（rot-p2 的 `rests=11`；B1 为 12）→ **B1 引入**。
  - old_man：B0 **已 fail** `tab_slide_notes=0.6667`，失败明细与 B1 逐字相同，且全部 measured 指标差异为空集 → **6357acc 前已有，非 B1 引入**；旧归档 exe `6e0b32b5…`（12/17，早于 slide/slur/tie 与 6357acc）为过时基线。
- **B1 引入的根因**：B1 初版 16/32 short verify 共用 coverage `.85`；低 scale（0.70）+旋转下，B1 把 quarter 误读为 16th：rot-m2 的 cells 16/28/36（3 FP+3 FN）、rot-p2 的 cells 16/43（2 FP+1 FN）；B0 这些 cell 与 expected 完全一致。hanabi 的 tab_note_f1/fabrication/coverage 等不变。
- **修复（task-29）**：新增 `kRestShortVerifyMinCoverage=.90`（只作用于 16/32 short verify；quarter/eighth 仍 `.85`），`rest_template.cpp` +4/−2（净 +2）。derivation（非 measured）：假 16th winning coverage `.851–.884`；5 单元真 16/32 最低 `.922`（staff_gallery 32nd .922、plan_b .937、seiza_ni_naretara .978、moujiki_natsu .987、eternal_flame .980）；`.90` 分离两者。
- **修复后 C3 core fixed 复跑**（task-29 fixed exe `91A79BE0…`，18:03；`build/tmp/b1_c3_core_fixed/`）：**66/66 runs、crashes 0、gate_failures 1**（仅 old_man rot0 的既有 `tab_slide_notes` fail；对比 B1 初版 3 fail；exe_stable=True）。hanabi rot-m2 与 rot-p2 均 **pass**，`rest_glyph_f1=1.0`、`rest_cell_exact=1.0`、`rest_fabrication=0`、`rest_tab_clear=0`、`rests=11`（与 B0 完全同值）；V_rotate 18/18、V_noise 12/12 均 pass。**归因证据**：`build/tmp/b0_c3/README.md`、`comparison.md`、`hanabi_rest_cells.md`、`b0_results.json`、`b1_selected_records.json`；fixed 对比：`build/tmp/b1_c3_core_fixed/compare_fixed.md`。
- **C3 full 156（pre-eighth-fix，task-29 fixed exe `91A79BE0…`；`build/tmp/b1_c3_full_fixed/`）**：156 runs、0 crashes、**152/156 pass、4 gate failures** = 2 个旧低 DPI（hanabi `dpi-150_scale-0.70`、`dpi-200_scale-0.70`）+ old_man `rot-0_scale-0.70` 既有 + **hanabi `dpi-150_scale-1.40` B1 新回归**（rest_glyph_f1/rest_cell_exact）。旧归档 `6e0b32b5…` 为 154/156（仅 2 旧低 DPI）；C3 core 的 task-29 修复后，eighth 回归成为 full 唯一 B1 新失败。
- **B0 同输入 dpi 归因**（`build/tmp/b0_dpi/report_b0_dpi.md`；B0 6357acc exe `DFA8F351…`；输入 sha 与 B1 一致）：`V_dpi_x_scale/hanabi/dpi-150_scale-1.40` B0 rest_f1 **.9524**/exact **.90** pass，B1 **.8421**/**.70** fail；B0 旧 GP8 8th c28 .8848/c42 .8911 过旧门 `.88/.78`；B1 BLSME 真 8th score .878/.876、precision .783/.779 低于共享 `.88/.78` → 非 truth 问题，是模板替换后 eighth 门未重标定。
- **task-36 → task-39 修复**：task-36 曾加 eighth 专属 `.775/.873`；task-39 删除 eighth 专属门/2 常量，将 quarter/eighth 合并为**长休止共享 verify `.85/.775/.873`**（short `.90/.66/.80`、proposal `.80/.62/.78` 不变；无逐 cell/unit 特判；`rest_template.cpp` 相对 task-36 净 −5，相对 B0 净 −4）。真 8th `.8756–.878/.779–.783` vs 旧 `.88/.78`、同网格假 8th score `.8709`；quarter 真 ≥.905、无新 FP。
- **修复后验证（final exe `DB753B88…`，21:31；task-39 副本 `BF3F8E55…`）**：目标 cell rest_f1 **.9524**/exact **.90**（与 B0 同值；c28/c42 8th 恢复，逐格 kind diff=0）；**hanabi full 36 条件 34/36**（仅 2 个旧低 DPI 0.70）；**P_extra 84（P_rotate36+P_jpeg24+P_contrast24）0 条件/0 kind 变化**（仅 old_man 既有 gate fail）；C3 core **65/66**（66 runs、0 crash、仅 old_man 既有 slide）；**9 单元 kind 0 变化**（5 truth + seiza/eternal/moujiki/plan_b）；**quarter 0 新 FP**；plan_b rest_f1 **.5239→.5249**、exact **.2985→.306**（+1 TP 8th c132/+2 FP 8th c201/c225，fab 70→72；仍 fail）；da_shi 无 truth 13 条件 +270 8th（3 条件对 B0：fix-only cells=0，其余未全核）；合并覆盖 135/156 runs，3 个 fail 均为既有（old_man + 2 旧低 DPI）；**余 21 个 da_shi ungated V 条件未重跑（full 未全量重跑）**。证据 [shared_gate README](../../../build/tmp/rest_design/shared_gate/README.md)、[dpi_fix README](../../../build/tmp/rest_design/dpi_fix/README.md)、`build/tmp/rest_design/dpi_fix3/`、`build/tmp/b1_c3_full_fixed/p_extra_after_eighth/`。

### 性能/候选（B0 → 最终；shared-gate 仅改门值，无新扫描/分配；eval dump-level）

- verified 候选（B0→最终）：kletka 480→**490**；night_dancer 702→**591**；staff_gallery 904→**907**；old_man_and_sea 357→**506**；hanabi 365→**396**（与 task-30 相同；5 truth 无新增 FN/FP）。
- 历史安静计时（task-30，18:03 exe）：head template_* 542.0→113.1 / 1834.7→413.4 / 323.6→66.3 / 1886.2→397.7 / 293.7→52.8 ms；rest sum 1877.7→864.8 / 5736.6→2087.1 / 1077.3→499.2 / 5025.3→1974.9 / 855.7→421.0 ms；当前机器负载高，未做同条件 A/B；shared-gate 仅改门值，无新增扫描/分配，5 truth 功能不退化；详见 [README_t30.md](../../../build/tmp/b1_final_verify/README_t30.md)、[shared_gate README](../../../build/tmp/rest_design/shared_gate/README.md)。
- **CLI eval dump-level（f6ff7d9）**：`core` 209 文件 / 2.70 MB → `eval` 79 文件 / 1.92 MB（少 130 个 staff/tab 子图）；78 个共享文件逐字节相同，仅 `dump/purify/report.json` 因计时字段不同；`kletka` 约 **3108→2496 ms**（另一轮 `output_perf2` run.finished 2833→2436 ms；`nodump` 1542 ms）；`dump_eval_check` kletka assessment **pass**；JSON/measure crop 校验不变；旧 exe 自动回退 `core`。证据：`build/tmp/output_perf2/{core,eval}.log`、`build/tmp/dump_eval_check/report_kletka.json`。**注意**：该 79 文件/耗时基准是 `--no-review` 直跑；assessment 默认 `--review-level full` 时仍需 staff/tab 子图，`dump_eval_check` 的 dump 实为 211 文件（skeleton 196，含 staff/tab）。

### Hard-negative 现有证据（acceptance-level；不是完整候选级分数集）

- 5 truth 的 accepted heads / hollow 与 B0 **逐项相同**（kletka 480/1、night 352/5、staff_gallery 648/24、old_man 111/0、hanabi 303/19），extra 0、hollow 49/49；没有新增接受级 FP/FN。
- `staff_gallery` 的 5 个已知高 coverage 负例（[`hollow_analysis.md`](../../research/hollow_analysis.md)）在 B1 下仍未被接受：B1 的 accepted head 集合与 B0 相同（648/648 truth、extra 0），若其中任一被收为头会破坏该集合；hollow 仅接受 24/24 truth。**注意：这只能证明 accepted-level 未新增 FP，不能证明候选分数分布/被拒原因逐项不变。**
- `tenshi` stress 仍 fail，与 B0 同为非门（结构/extra 等既有问题）；没有因 B1 新增通过或额外失败。
- 尚未建立：全候选池 hard-negative 分数分布、逐候选 B0/B1 对账、以及非 truth 页面的未标注 hard-negative 集；论文只能按上述 acceptance-level 证据表述。

## 4. 已知风险/未完成（必须写进论文限制）

1. B1 共 **16 条 new/changed 阈值/常量**（3 新 head proposal `kProposal*` + 9 新 rest 模板门（proposal 3 + 长休止 quarter/eighth 共享 verify `.85/.775/.873`（task-39）+ 16/32 short `.90/.66/.80`（task-29））+ 4 head 改值）均为 **derivation**，不是 measured；short `.90` 与长休止 `.775/.873` 来自 C3 hanabi 低 scale/低 DPI 的 dev 分离观测（同一 C3 dev 回归用于定阈值，有 dev 过拟合风险；`.873/.775` 距真下界 .0026/.004、距假 .0021/.004，低 DPI 真 8th 样本少；共享门同时放宽 quarter，实测 36+84+66+9 单元 0 新 quarter FP），其余 head/rest 数值仅源码注释 dev 观测；`kSolidNccMin=.72`、`kHollowNccMin=.55` 仍是 legacy，源码注释注明待 dev/C3 measured 重标。不能声称已完成 acquisition 校准。
2. 16/32 的“错分”（moujiki 3×32nd→16th、cell147 2×16th→8th；plan_b 16th 105/117）经 task-21/26 定位为 **B0 既有 / 评估侧 expected 映射 bug**：expected rest kind 曾由 tuplet/grace 缩放后的 `duration_ticks` 反推，把 nominal 16th/8th 误标为 32nd/16th，图中字形与 B1 检测一致；**不是 B1 回归**。P0 评估修复（保留 nominal `duration`，见 [truth 审计 §10](20261222_rest_truth_conflicts.md)）后用 B1 fixed exe 复评 11 个新 ready P：**moujiki fail→PASS**（rest_f1 .9555→**.9960**、exact .9524→**.9905**、fab 5→**0**）；seiza rest_f1 .9924→**1.0**、exact→**1.0**（其余既有门仍在）；plan_b rest_f1 .4966→**.5239**、exact .2836→**.2985**（whole 0/62 与个别 cell 对齐仍是另案）；aitsura .2000→**.1905**；doukoukai 不变；其余 6 个 expected 未变单元 old=new；**无新增 fail gate**。task-36/39 后 plan_b **rest_f1 .5239→.5249、exact .2985→.306**（+1 TP 8th c132 / +2 FP 8th c201/c225；fab 70→72；仍 fail），seiza/eternal/moujiki 不变；P_extra 84（含 P_jpeg/P_contrast 48）0 条件/0 kind 变化；da_shi 仅 3/13 条件对 B0 核过。`plan_b` 无 B0 dump，没有同输入 B0 基线可比（旧 .5045 不能当作 B0 对照）；whole/对齐等 truth 侧残留仍待另案。
3. 候选召回尚未做“B0 全候选集 vs B1 proposal 集”的逐候选对齐表；当前证据是 verified 候选数接近 B0、5 truth accepted heads 1:1 与 fixture 回归；**C3 core 65/66**（66 runs、0 crash、仅 old_man rot0 slide 既有）；**C3 full pre-fix 152/156**（4 fail=2 旧低 DPI + old_man 既有 + dpi-150_scale-1.40 B1 回归）；task-36/39 后 hanabi 34/36（仅 2 旧低 DPI）、P_extra 84 全 0 变化、9 单元 kind 0 变化、quarter 0 新 FP，合并覆盖 **135/156**（3 个 fail 均既有；**余 21 个无门 da_shi V 条件未重跑，full 未全量重跑**）；hard negatives、C1–C4 acquisition 尚未按 B1 建立；5 truth 的 hard negatives 完整集仍未建立。
4. 复核 best score 只写 `StaffRest.confidence`；未新增 prototype_id/被拒候选 trace；`hook_boxes` 字段保留但恒空。
5. `tenshi` 仍 fail（与 B0 同、非门）；新 ready P 中只有 **moujiki 转 PASS**，其余仍因既有 slide/对齐/fabrication 门 fail；plan_b whole 0/62、moujiki cell156 whole、seiza tab_clear 等 truth/对齐问题仍在（另案）。
6. 已提交：B1 `fc8f084`（docs `897e69e`）；short coverage `e89adfb`；truth 审计 `a06097f`；P0 `75365df`；assessment 压缩 `48d2a07`；eighth 门 `b557ab6`；P_extra 复跑文档 `e1f1299`；CLI eval dump-level `f6ff7d9`；**task-39 shared-gate 源码与 task-40 registry/docs 已随 `36e45e1` 提交**；字体内存 `build/tmp/font_study/fonts`（OFL，未入库）。

## 5. 复现/入口

- 构建/测试记录：[build/tmp/b1_final_verify/README_t30.md](../../../build/tmp/b1_final_verify/README_t30.md)（task-24 历史见同目录 `README.md`）
- C3 归因/修复证据：[task-39 shared-gate 验证](../../../build/tmp/rest_design/shared_gate/README.md)、[task-36 eighth 修复](../../../build/tmp/rest_design/dpi_fix/README.md)、[B0 dpi 归因](../../../build/tmp/b0_dpi/report_b0_dpi.md)、[C3 full pre-eighth](../../../build/tmp/b1_c3_full_fixed/compare_full.md)、[C3 core fixed](../../../build/tmp/b1_c3_core_fixed/compare_fixed.md)、[B0 core 归因](../../../build/tmp/b0_c3/README.md)
- 5 truth 输出：`build/tmp/b1_final_verify/assess/`
- 模板生成：`tools/font_templates.py`；产品导出：`tools/font_template_export.py`（`--check` 双目录）
- 材料留档：`docs/research/figures/blsme/`
