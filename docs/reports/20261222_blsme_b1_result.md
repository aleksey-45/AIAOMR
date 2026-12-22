# BLSME 统计模板 B1 实现结果（2026-12-22）

- 状态：**BLSME B1 首轮实现、独立 review 与收尾校准/验证完成；C3/C4、hard negatives 与 acquisition 验证待完成**
- 基线：B0 = HEAD `6357acc`（未改动、未保留运行时回退路径）
- 最终 exe：`build/ninja/src/cli/aiaomr.exe` sha256 `68F21919801C33A3A310F231EAA06740D24C719C1F9F943A471BBD8C0AAB3138`；`aiaomr_measure_tests.exe` sha256 `EFB22638030C7DD085EB1E5B229BC7890FEEF3FE018EA35FF6099A9A9A127AC3`。
- 相关：[计划](../plan/20261222_blsme_template_b1_plan.md)、[模板生成报告](20261222_blsme_template_generation.md)、[最终验证记录](../../build/tmp/b1_final_verify/README.md)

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
- 新 rest 门（8 条，derivation/tentative）：proposal `.80/.62/.78`；verify `.85/.78/.88`；short verify precision `.66`、score `.80`。
- task-21 定位 16/32 错分为 B0 既有 / truth-glyph 冲突（详见 §4），未改 rest 逻辑、未恢复 hook；debug 已清。

## 2. 代码/数据量（相对 B0 `6357acc`）

- `src+include` 生产逻辑（排除 tests 与 `.inc`，tracked）：**−133 行**（51,115→50,982）。
  - head：**−24 行** = `src/measure/staff/head/**`（.cpp/.hpp，1768→1747，**−21**）+ `include/aiaomr/measure/api.hpp`（857→854，−3；删除 `compact_templates`）。明细：candidate +44、head_templates.cpp −68、head_templates.hpp +8、internal.hpp +11、scan.cpp −18、hollow +1、verify +1、decision 0。
  - rest：**−109 行**（rest/** + rest_internal.hpp + internal/rest_glyph.hpp + internal/template_match.hpp + evidence/trace_json.hpp）。
- 数据（相对 B0 `6357acc`）：head `head_prototype_data.inc` 为**新资产 56 行 / 14,163 B**（B0 无此文件，旧合成模板在代码中生成）；rest `rest_template_data.inc` **91 行 / 2,552 B → 50 行 / 14,195 B**（+11,643 B）。合计数据 +15 行 / +25,806 B。
- 测试：tracked tests **+63 行**（17,213→17,276）。全部 tracked `src+include`（含 tests/.inc）**−111 行**（68,569→68,458）；把未跟踪的新 head inc 计入（+56）为 **−55 行**（68,569→68,514）。
- 全部 tracked diff（含 docs/registry/tools/source/tests）：**+1,417 / −1,394（净 +23）**；未计未跟踪的新 head inc 与新增 docs/工具。

## 3. 验证结果（最终 exe，日志在 `build/tmp/b1_final_verify/`）

### 测试/门禁

- 8 个 C++ tests 全过：**250 cases / 14,123 assertions**（B0 248/14,067；measure 83→85 cases、11,823→11,879 assertions；其余套件与 B0 相同）。
- health **7/7 Passed**；`check_layers --strict-submodules`、`check_format`、`check_config_defaults`、`check_spec_counts`、`git diff --check` PASS。
- calibration：`--build` → **448 条**（skeleton 114 + measure 136 + constexpr 198）；`--strict-evidence` PASS；`--freeze` 成功（`rules_total_baseline` 445→448；其余预算保持 uncalibrated 363 / comment_only 17 / unmeasured 380 / owner 379 / selection 379；px 0/18/58）；`check_px_thresholds --strict` PASS（73/73、legacy 58/58）。
- pytest：76 passed（默认系统 TEMP；若把 TMP/TEMP 指向 `build/tmp/temp`，`test_clean_review_root_rejects_uncontrolled[root]` 会因测试根受控而失败，非回归）。

### 5 truth `--until measure`（全部 pass）

| 单元 | heads | hollow | counts mismatch | tab F1 | rest F1 | 首跑 duration_ms |
|---|---:|---:|---:|---:|---:|---:|
| kletka | 480/480 | 1/1 | 0 | 1.0 | 1.0 | 3,407（B0 3,449） |
| night_dancer | 352/352 | 5/5 | 0 | 1.0 | 1.0 | 7,728（B0 8,260） |
| old_man_and_sea | 111/111 | 0/0 | 0 | 1.0 | 1.0 | 2,588（B0 2,645） |
| staff_gallery | 648/648 | 24/24 | 0 | — | — | 4,735（B0 5,249） |
| hanabi | 303/303 | 19/19 | 0 | 1.0 | 1.0 | 2,311（B0 2,367） |

- 合计 heads **1,894/1,894**、extra 0、hollow **49/49**、counts mismatch 0；deterministic pass。
- `tenshi` stress 仍 fail（791/829、extra 34、hollow 7/9、counts 5；measure pass F1 0.9974），与 B0 相同，非门。

### 性能/候选（B0 → 最终 exe；`staff.done`/`run.finished` timings）

- verified 候选（B0→最终）：kletka 480→**490**；night_dancer 702→**591**；staff_gallery 904→**907**；old_man_and_sea 357→**506**；hanabi 365→**396**（最终 proposal floors 为 .53/.50/.35，仍接近 B0；均在 5 truth 无新增 FN/FP）。
- head template_* 合计 ms（B0→最终）：kletka 542.0→**110.8**；night 1834.7→**404.2**；old_man 323.6→**67.8**；staff_gallery 1886.2→**399.0**；hanabi 293.7→**46.9**。
- rest 阶段 `measure_rests_sum` ms（B0→最终）：kletka 1877.7→**913.2**；night 5736.6→**2197.3**；old_man 1077.3→**491.0**；staff_gallery 5025.3→**2053.7**；hanabi 855.7→**446.1**；`measure` ms：staff_gallery 1006.2→**669.8**、night 1156.9→**746.1**。
- `run_assessment` 墙钟（含 write/dump/review，B0→最终）：kletka 5.72→**5.67 s**；night 13.00→**11.99 s**；old_man 4.32→**4.34 s**；staff_gallery 5.54→**5.06 s**；hanabi 3.96→**3.96 s**（机器负载有 ±1–2 s 抖动）。

## 4. 已知风险/未完成（必须写进论文限制）

1. B1 共 **15 条 new/changed 阈值/常量**（3 新 head proposal `kProposal*` + 8 新 rest 模板门 + 4 head 改值）均为 **derivation**，不是 measured；`kSolidNccMin=.72`、`kHollowNccMin=.55` 仍是 legacy，源码注释注明待 dev/C3 measured 重标。不能声称已完成 acquisition 校准。
2. 16/32 直接模板的已知错分（moujiki 3×32nd→16th、cell147 2×16th→8th；plan_b 16th 105/117、rest F1 .4966）经 task-21 定位为 **B0 既有 / truth-glyph 冲突，无合法检测修复**；**不是 B1 回归**。**`plan_b` 无 B0 dump，没有同输入 B0 基线可比**（先前口径中的 .5045 不能当作 plan_b 的 B0 对照）。task-21 未改 rest 逻辑、未恢复 hook，debug 已清；16/32 hard gate 仍薄，后续需 truth 核对/第 2 short proposal 等方向。
3. 候选召回尚未做“B0 全候选集 vs B1 proposal 集”的逐候选对齐表；当前证据是 verified 候选数接近 B0、5 truth accepted heads 1:1 与 fixture 回归；C3 网格、hard negatives、C1–C4 acquisition 尚未按 B1 重跑；5 truth 的 hard negatives 完整集仍未建立。
4. 复核 best score 只写 `StaffRest.confidence`；未新增 prototype_id/被拒候选 trace；`hook_boxes` 字段保留但恒空。
5. 仍无 `tenshi`/新 P 达标；`moujiki`/`plan_b` 的 16/32 错分按上文风险 2 为既有/truth 缺口，后续按 truth 核对/第 2 short proposal 方向处理，不是本轮已完成项。
6. B1 已提交为 `fc8f084`；未改 `archive/`、truth、原图；字体仅在 `build/tmp/font_study/fonts`（OFL，未入库）。

## 5. 复现/入口

- 构建/测试记录：[build/tmp/b1_final_verify/README.md](../../build/tmp/b1_final_verify/README.md)
- 5 truth 输出：`build/tmp/b1_final_verify/assess/`
- 模板生成：`tools/font_templates.py`；产品导出：`tools/font_template_export.py`（`--check` 双目录）
- 材料留档：`docs/research/figures/blsme/`
