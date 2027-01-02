# 20261214 计划未完成项（抽取）

从 `20261214_architecture_algorithm_plan.md` 抽取的**未完成/未开始/残余**项；编号保持原样，不重新编号。主计划已归档，不再作为进度依据。旧条目保留 2026-12-22 当时快照；**最新口径见下方 2026-12-29 块**。

> **2026-12-29 最新口径（代码基线 `819a5362`；覆盖下文旧数字）**
> - 测试：C++ 8 套件 **480 cases / 115,214 assertions**（common 7/73、purify 65/1,389、recognition 29/360、skeleton 82/91,996、measure 130/15,255、assemble 73/1,251、writers 32/458、cli 62/4,432）；pytest **131 passed / 1 skipped**；health **7/7**；`check_units.py --strict` ready=19 / dev-only=15；`make_expected.py --check` skeleton=16 / measure=16 / failed=0。
> - 语料：P 27（17 ready / 10 dev-only）= `P/bass` 19（16 ready + 3 dev-only）+ `P/piano` 3 + `P/guitar/plan_b` + `P/clarinet` 4；V 7 本地（2 ready / 5 dev-only）= `V/bass` 6 + `V/piano/cut_your_rings`；S 暂无。
> - C4：registry **492 条**（skeleton 136 + measure 138 + constexpr 218）；status calibrated 2 / comment_evidence 37 / uncalibrated 453；准入 measured 2 / derived 113 / legacy 377、new_or_changed 3（与基线差异项，不另加总）；decision 430 / pipeline_support 62；px 规则 0、px 豁免 17；`check_calibration_registry --strict-evidence` PASS（violations=0；预算 uncalibrated 360/361、comment_only 17/17、owner 376/377、selection 376/377、px_rules 0/0）。px manifest **69 entries / legacy 55/55**，evidence `px_manifest_legacy=55/58`；`check_px_thresholds --strict` PASS。
> - 其他门禁：`check_spec_counts`（thresholds=136/8 组、config keys=24/24）、`check_format`、`git diff --check` 通过。新增“通用训练规范与首个任务”与“归档计划残余（2026-12-29 迁出）”两节；12 份旧计划、18 份 ≤2026-12-27 时点报告及 2 个证据目录已归档，活跃 `docs/plan/` 仅保留本文件；当前证据为 `docs/reports/20261228*`、`20261229_code_simplify.md`。
>
> **历史口径（2026-12-22 当时最新；保留原样，已过时）**
> - C4：**449** 条（skeleton 114 + measure 136 + constexpr 199；decision 387 / pipeline_support 62）；证据分层 measured 2 / derived 67 / legacy 380；raw calibrated 2 / comment_only 31 / uncalibrated 416；admission 预算（`--freeze` 后）uncalibrated 363、comment_only 17、unmeasured 380、owner 379、selection 379；px 规则 0 + 豁免 18、px legacy 58。B1 的 16 条 new/changed 全为 derivation、非 measured；详见 assessment §6.1。
> - 测试：**C++ 252 cases / 14,131 assertions、pytest 82 passed**（HEAD 实测；8 个套件全过：measure 85/11,879、assemble 44/442、writers 21/212；health 7/7）。
> - C3：旧 exe `6e0b32b5…`（12-17）109/109、core 66/66、full 154/156 仅作历史基线；B1 测量 core **65/66**（仅既有 old_man rot0 slide fail）、full 合并覆盖 **135/156**（3 个 fail 均既有；余 21 个 da_shi 条件未重跑，full 未全量重跑），详见 assessment §6.2。
> - C1：`bass谱.zip` 新增 11 个 ready P + 3 个 PDF-only dev-only；B0 基线 11 ready 全 FAIL，P0 nominal-duration expected 修复后 **1 PASS（`moujiki_natsu`）/ 10 FAIL**（旧 P 5 truth 仍 pass，dev-only 3/3）；S 仍缺。
> - P2-1 线程：S2 已评估 **NO-GO**（外层 8 + OpenCV 默认保持；见 `20261221_staff_perf_plan.md`）；staff 性能 S1/S3 已落地（BLSME 前快照：verified 23,534→7,249 = 1.33×、staff 墙钟 −22.0%、cross_measure −28.4%、11/11 SHA 一致）。**新基线（HEAD 02e4661）**：11 单元 total 42,972 ms；measure 28.9% / purify 26.0% / staff 21.4%；staff verified/noteheads 8,023/5,404 = 1.48×；下一热点是 measure/rest 读取，见 `docs/archive/reports/20261222_perf_baseline_02e4661.md`。下文 C4/C1/C3/测试/P2-1 旧数字均为 12-21 及更早快照。

## 通用训练规范与首个任务（印刷数字统一识别/训练）— 2026-12-29 新增

- **规范（设计稿，未实现）**：研究与训练已迁至同级 `AIAOMR-research`；训练规范见研究仓 `docs/spec/training_spec.md`，产品仓 `docs/spec/training_spec.md` 仅保留迁移指针。研究仓已建 `tools/training/printed_digits/README.md`；当前无训练代码/权重/报告，首个任务 `extract.py`/`split.json` 未建前不训练。
- **首个任务**：印刷数字统一识别/训练（除拍号外的所有印刷数字；X 为正类、单独评估、不作负类）；任务输入/类别/排除项/迁移由研究仓 `tools/training/printed_digits/README.md` 与报告定义；拍号排除，休止/符头等另属任务。印刷数字只是首个任务示例，不是唯一训练对象。
- **现状与迁移（TAB + skeleton printed/count）**：现有 TAB 数字/闷音模板与 skeleton 印刷数字/拍号/计数模板分散在 measure/skeleton 与 `common` 字形内核；按规范统一到研究仓 `tools/training/` 训练/导出（是否同任务或分任务由任务 README 定，拍号按首个任务口径排除），保留旧路径做 A/B，通过后删除旧模型/模板副本与死路径。运行时公共模型（≥2 层消费）放 `common/glyph_match`，单层模型留该层；权重嵌入源码并附 `<model>_weights.inc`，只提交脚本、标签/切分/清单、生成权重与报告，书页裁片、字体、V 帧、二进制模型不入库；产品仓旧 `tools/font_*` 保留原位按需迁移。
- **数据切分 / holdout 风险**：按 unit/page 分组并永久保留 holdout；assessment 语料参与训练必须显式 train/val/test，不能既训练又在全量上宣称泛化；V 本地语料不入库（若用须在 manifest 注明）；标签来自 truth/人工复核，禁止用旧模型预测当标签；对齐歧义/破损样本不进训练；负样本只用真实候选分布中形状可分的样本（上下文可拒的不交给分类器，难正样本不标负）；增强仅训练折、禁翻转/大角度旋转；候选分割不得由 Python 重写，训练/运行时特征逐位一致并版本化。风险：当前 truth 覆盖小（16/32 薄、字体/退化单一）、dev/C3/full 回归不是泛化证据；holdout 与合成/辅助数据须按来源/字体分组单独报告。
- **模型、拒认与阈值**：先用简单可解释模型（线性 SVM/模板统计等），重模型须单独论证体积/推理成本；保留 abstain，校准 score/margin，阈值按验证集 measured 分布与目标精度定并登记 calibration registry（不得沿用旧阈值或凭经验改、不伪造分布）；不自动训练/在线更新；若上下文不能区分的负样本先修候选几何或归 abstain，不硬训。
- **验收**：grouped holdout 上 accepted precision 不降、abstain 不明显增、目标指标改善/不回归；端到端对应层/评估门 + 同窗性能不回归；C++ 推理/归一化/拒认单测 + `export.py --check` + 8 套件 + pytest + health 7/7 + `git diff --check`；新 C++ 文件 ≤300 行无需登记，>300 行登记 `tools/file_size_tiers.py` M/L/X 或拆分；模型 manifest 记输入规格、类别顺序、超参/校准、split/数据/truth 哈希、各来源 accepted precision/abstain/混淆、权重 SHA256 与未验证项。
- **文档与归档清理**：任务 README/报告、calibration registry、架构/模块契约、本待办与 `docs/archive/README.md` 同步；完成后按归档规则归档旧计划/过时报告，历史正文不改；不得把设计稿写成已实现。

## 已完成（2026-12-17 起，含后续清理）

- 过时文档归档（已经完成）：旧计划、旧审计/评审、旧 Python v0 调研、旧 manual_review 计划、旧 C1 holdout 计划移入 `docs/archive/`；当前权威架构/规范/评估证据保留；`20261214` 主计划已归档至 `docs/archive/plan/`（仅作历史主计划）。归档说明见 `docs/archive/README.md`。
- A6 config 单源（已经完成）：`recognition_spec.md` 补 `recognition.toml` 默认值表，`string_count` optional-hint 语义有 spec 覆盖，`spec_covered 53/53`；行为由 recognition config_test（0/4..12/1..3）覆盖。
- 多尺度 core 6 格（已经完成）：核心 66/66 全过、0 gate。
  - hanabi `m2×0.70` rest 2 门、`m2×1.00` 1 FN：rest 模板按 confidence 降序合并；6/8 字形用既有判别性覆盖率口径消歧；rest 残条加 1 行光栅底。
  - kletka `±2°×0.70` 2 格：purify 线距估计按相对容差并组选 base；rest 残条 1 行光栅底；65/65、F1 1.0、rest 4/4。
  - hanabi `noise σ15` 3 格：skeleton 右缘改用系统自身竖线右端；purify 内部离群 staff 线修剪；69/69、F1 1.0、staff 303/303；σ15@1.40 的 rest 门随之清零。
  - V-M2 残余（已经完成）：`rotate_m2deg` 1 FN 与 rest 侧门由上述 6/8 判别/rest 排序消除；hanabi 15 个 core 格全过，C3 109 中 hanabi 20/20 F1 1.0。
- full 156 新增 5 格（已经完成）：`V_contrast/hanabi/contrast-0.90×0.70` 与 `dpi-200×1.40` 由 skeleton 2px 细右端线候选修复；`dpi-200×1.00` 由线距并组修复；`P_jpeg/kletka/jpeg-q80×1.40` 与 `P_contrast/kletka/contrast-1.10×0.70` 的假滑音由 Hough 段沿线墨迹连续性门清除。
- C3 109 最终 exe 全量重跑（已经完成）：109/109 records，`exit≠0=0`、崩溃 0、超时 0、`gate_failures=0`；dev measure 80/80 F1 1.0（TAB micro TP 23660 / FP 0 / FN 0），staff truth 45/45；旧 exe 4 崩溃 + 13 门失败共 17 cell 全部转 pass，92 个保持 pass，**0 回归**；`exe_stable=true`、`baseline_consistent=true`。证据 `build/tmp/c3/final/`（旧 `perturbation_full.json` 未覆盖）。
- 收尾（已经完成）：C++ **593 cases / 20,463 assertions** 全过；pytest **482 passed / 5 skipped**；health **7/7**；`check_px_thresholds.py`/tests 的 8 项 ruff 已清；C4 registry 重建后 `--strict-evidence` 通过。
- C4 台账去重/分类（已经完成）：同语义 constexpr 共享定义 4 条（`kAabbPad`、`kRowDupContentNcc`、`kRowDupNumberNcc`、`kMinGraySpan`；仅去重，默认值未改）；registry **444→440**，其中 **decision 373 / pipeline_support 67**（UI mask 14、stitch 42、skeleton UI 竖线 10、review 画布 1；单独分类、仍计入证据预算）。证据 **calibrated 2 / comment 22 / uncalibrated 416**（438 缺 measured、owner/selection 各 436）；px 清单 **76→75 条、legacy 61→60**；manifest 经 `--freeze` 下调，`--strict-evidence` PASS。行为回归：C++ 全过、三首 dev-only 的 measure/skeleton/staff/audit/dump 与 GP5 逐字节不变。
- C4 单位/px 清理（已经完成）：46 条 `unrecorded`→**0**（新增 `luma8`/`chroma8`/`luma8^2`/`bool` 单位 + 逐项语义 override；measure `unit_unrecorded` 2→0）；`kAabbPad`/`kShift`/`kTemplateBlurSigma` 3 条机械/布局常量移入 constexpr 豁免；`kMaxLineShiftPx` 迁移为 `4deg × max(2deg, 原 deg)`（与原 `max(8px, 4deg)` 等价，无 px 决策门）；剩余 16 条 px 中 **15 条归 pipeline_support**（审计软带、ROI/边界容差、输入预算、告警 guard 等），**1 条仍为 decision px**（`kHollowLargeCheckCentroidOffsetMax=1.3px`，与 0.10×width 取 max）。registry 440→**436**（**decision 357 / pipeline_support 79**；calibrated 2 / comment 22 / uncalibrated 412）；px manifest 75→**74** 条、legacy 60→**59**；行为回归：C++ 593/20,463 与三首 dev-only dumps/GP5 逐字节不变。
- C4 聚类/结构派生 wave 1（已经完成）：删除 `kLineClusterGap=3px`，改为**线行断口容差 = 观测线行厚度中位数**（新增校准参数 **0**）；`kMinStaffLines`/`kMinTabLines`/`kStripMaxLines` 改为格式派生（staff 5−2、TAB 4−1、5−3）；`kTabLineGapToDeg`/`kDegRoundScale` 转为格式不变量/豁免（代码值不变，不再计阈值）。新增格式常量（全部豁免、不进规则）：`kStaffLineCount=5`、`kCompleteTabStrings=4`、`kMinStaffLines=3`、`kMinTabLines=3`、`kMaxMissingStaffLines=2`。registry 436→**430**（decision 353 / pipeline_support 77；uncalibrated 412→406；缺 measured 428；owner/selection 426）；新增可调/校准阈值 **0**。验证：C++ purify 133 cases/1724 assertions；三首 V dev-only 的 dump/GP5 与 `f906a51` 逐字节一致。**未入库试验**：seam 投影 Otsu luma 自适应（删 3 条加 `kMinOtsuSeparability`）导致 stay unexplained 0.0583→0.0609、yuai 0.0718→0.0705、若干 band 几何变动，质量混合，已回退；不宣称更优。
- C4 px 台账迁移 wave 2（已经完成）：15 条已归 `pipeline_support` 的机械/运营 px（`kPBudgetPx`/`kVSBudgetPx`、`kMinStaffSpacingPx`×2、`kMinLineThicknessPx`、`kMinMeasurableStaffSpacingPx`、`kSoftLineBandPx`、`kEdgeIgnorePx`、`kStaffLineEdgeTolPx`、`kAdjacencyTolPx`、`kExpandPx`、`kEdgeBandPx`、`kEdgeTouchPx`、`kRowDupClippedPhasePx`、`kRowNoiseSmoothHalfSpanPx`）从 C4 规则移入 `constexpr_exemptions`（机械像素 8 条 + 运营 7 条，逐条 reason）；`px_threshold_manifest` 的 74 条/legacy 59 仍保留追踪、仅更新 `c4_rule_id` 到 `cal.ex.*`。新增校准参数 **0**。registry 430→**415**（decision 353 / pipeline_support 62；calibrated 2 / comment 21 / uncalibrated 392；缺 measured 413；owner/selection 412）；**px 规则 16→1（仅剩 decision `kHollowLargeCheckCentroidOffsetMax`），px 豁免 4→19，总 px 暴露 20 不变**；`--freeze` 新增“px_rules 只减且 px_rules+px_exemptions 总暴露不增”的转移校验。行为不变（纯台账/工具/文档改动，C++ 未改）。
- C4 wave 3（已经完成）：删除最后一条 decision px `kHollowLargeCheckCentroidOffsetMax=1.3px`，`whole_note_geometry` 的洞心偏移门改为**纯 `0.10 × measured_width`**（无 px 垫底）；窄符头（width=10 → 阈值 1.0）新增单测 0.9 过 / 1.1 拒。registry 415→**414**（decision 352 / pipeline_support 62；calibrated 2 / comment 21 / uncalibrated 391；缺 measured 412；owner/selection 411）；**px 规则 1→0，px 豁免 19，总 px 19；px 清单 legacy 59 仍保留**。新增校准参数 **0**；三首 V dev-only dumps/GP5 逐字节不变；C++ measure 15566/142、purify 1724/133。**未采纳**：`kSpacingGapToleranceRatio` 的邻居差自适应（测试可通过）因它是现有 2 条 calibrated 之一，删除会使 calibrated 2→1、`--freeze` 拒绝；已回退，保留原 measured 规则，后续要替换须先重新 measured。
- TEST-DELETE 测试/Python 瘦身（2026-12-19 已完成；按用户“删除而不是压缩测试”）：C++ 测试 **594→566 cases、20,468→20,102 assertions（−28 cases）**；删除整文件 `purify_v_rotation_test.cpp`（4 例，依赖不入库 V 语料、clean checkout 全部 SKIP）、`system_merge_cut_plan_test.cpp`（3 例；含全仓不存在的 `cut_plan_mismatch` 恒真断言/重复页序）、`src/measure/tests/diagnostics/tab_assessment_test.cpp` + `aiaomr_measure_diagnostics` CMake 诊断 target（env 未设即 SUCCEED、无有效断言，不计入 594 的独立诊断 target），以及 21 个重复/死路径/过时 CASE（`system_detect_test` 5、`printed_number_test` 2、`write_stage_test` 4，另有 10 个文件各 1）；保留关键决策边界/真实 fixture/env-gated 真断言。Python：删除 10 个失去入口的工具脚本/生成器/一次性迁移（`reanchor_audit_truth.py`、`pilot.py`、`holdout_audit.py`、`run_perf.py`、`mem_timeline.py`、`gen_*_templates.py` 等）与 `beam_truth.py`/`flag_truth.py` 等死模块/死函数（含 audit truth 旧评分校验、7 个未用 measure_expected 辅助、无消费者常量/方法）；删除 `tools/tests/{test_calibration_registry,test_check_config_defaults,test_check_format}.py` 等 3 个自测文件、`test_beam_truth.py`/`test_flag_truth.py`/`test_eval_anchor.py`，以及 5 个 always-skip 旧 dump 用例、6 个 spec↔源码镜像测试、1 个 holdout 单测和 4 个重复 review/trust 用例。pytest **483 passed/5 skipped → 391 passed/0 skipped**；`beams/flags` 孤儿 expected 数据与 `beam_truth_spec.md` 一并删除。C++ 全量 566/20,102、pytest 391、health 7/7 通过；生产 `src+include` 非测试净 0。删除清单与保留理由见 `docs/architecture/assessment.md` §2。
- TEST-DELETE 第二轮（2026-12-19 续，用户当天继续指出“还有愚蠢的测试”）：把“平凡工具/常量表/名称映射/help 文案/默认值表/纯内部 helper 步骤/旧兼容/重复场景/源码扫描/硬编码规则-预算表”等再删一轮。C++ **566→354 cases、20,102→15,328 assertions（−212 cases）**：整文件删除 34 个（common 5：`rect/result/json_io/image_gray/sha256`；recognition 2：`config/rows`；purify 8：`config/class_profile/side_split/barline_centers/cut_plan/deskew_in_place/page_finalize_stages/page_mask`；skeleton 8：`config/dump_schema/time_signature_propagation/detect_band_header/measure_frame/meta_key_major/system_sort/tab_clef_crop`；measure 8：`config/marks_geometry/staff_timing/symbols_merge/staff_line_thickness/audit_mask_stats/rest_response/wzncc`；writers 1：`ticks`；cli 2：`timing/config_defaults`），另删约 97 个文件内 CASE（含系统布局/切分/编码/decision trace/help/名称表等）。Python：删除 `tools/tests/**`（`test_check_layers.py` 62、`test_check_px_thresholds.py` 11）与 `tools/assessment/protocols/tests/**`（29）全部测试；assessment 包测试 **289→112 cases**（整文件删 13 个：eval harness/stitch、tie arcs、truth/measure truth、trace、review inspect/index、thresholds、exe 默认、event helper 等；再裁 ~90 个低价值 CASE）。最终 **C++ 354 cases/15,328 assertions、pytest 112 passed/0 skipped、health 7/7**；生产 C++ 判定未改（`src` 非测试仅删禁用诊断 CMake target + 注释/冻结数据头）。清单见 `docs/architecture/assessment.md` §2。
- TEST-DELETE 第三轮（2026-12-19 续，用户“可以，接下来继续删测试”）：只留真实行为/关键契约。C++ **354→223 cases、15,328→14,215 assertions（−131 cases）**：再删 20 个整文件（purify 9、skeleton 4、measure 3、writers 3、cli 1：内部 helper/合成微场景/阈值表/错误文案表/坐标 frame 等）和约 90 个文件内 CASE（参数化重复/记录字段/阈值表/错误顺序/内部 helper）。Python assessment 测试 **112→64 cases（−48）**：删 `test_expected.py` 整文件（7 例）+ 13 个文件中 41 个 fixture 自检/参数化/记录型 CASE；剩 14 文件/64 cases（score/gate、CLI 安全与门控、C6 报告主链、核心 staff/rest/measure/skeleton 行为）。最终 **C++ 223 cases/14,215 assertions、pytest 64 passed/0 skipped、health 7/7**；生产 C++ 判定仍未改。清单见 `docs/architecture/assessment.md` §2。
- TEST-DELETE 收尾（2026-12-19，用户“只删除高的，然后补”）：只删高置信度 7 例——C++ 5（`test_staff_fixture` skeleton truth 元数据自检、`test_cells.cpp` 整文件旧键 dump 结构、`event_contract` 退出码常量表、`serialize` 重复字段、`prompt` sha 快照）；Python 2（`test_measure_expected_matches_truth`、`test_perfect_rest_metrics_gated`）。补回最小行为回归：writers 非法头部 `E_WRITE` 不落盘（1）、staff 音高调号/还原号/加线/未知谱号 + `locate_fret` 最低把位（2）、阈值 TOML 缺失/坏/缺键/坏类型 fail-loud（2）；同步 `paths_test` 的 exit 3 注释。最终 **C++ 221 cases/13,948 assertions、pytest 64 passed、health 7/7**。不再继续整文件删除；剩余缺口（writer 其他坏输入、skeleton 调号/拍号传播、review 坐标帧、CLI exit 3、Python harness audit/stitch、trace/audit→C6）登记为已知风险，后续按需补最小回归。
- TEMPLATE-UNIFY（2026-12-19）：**16×24 归一化字形模板**统一为 `common::GlyphTemplate` 记录 + `common::decode_glyph_template`（`include/aiaomr/common/glyph_template.hpp`）；覆盖 skeleton 印刷数字/拍号主/拍号补充/计数软模板与 measure TAB 数字/闷音，模板编码只描述存储（binary packed / soft nibble / soft 6bit），各域保留自己的归一化、cosine、签名与阈值。TAB 逐字节重复模板去重（33→31）；staff 符头（参数化几何 16 模板/compact 8）、rest（ASCII 二值 quarter/eighth）、accidental（ASCII 二值 3 张）属于不同匹配语义，不强行统一。**“一种字体”≠“一个模板”**：除字形外还有尺寸/粗细/退化与 5/6、6/8 签名；除 2 张重复外未按字体数量删模板，后续删减需 A/B。详见 `docs/spec/measure_spec.md` §3.2.1。
- REST-TYPESPEC 清理（2026-12-20，已完成）：删除 `RestThresholds::types`、`RestTypeSpec` 与 `[measure.rests.types.*]` 84 个槽位（loader 不再接受 types，按未知键报错）；whole/half 改为线位锚定的小矩形结构门（9 个 `kRect*` constexpr），quarter/eighth/16th/32nd 模板接受门显式化为 9 个 `kRest*` constexpr（普通/额外钩/最底钩三档），64th 当前无产出；`RestThresholds` 只剩 global 9 键。18 个新 constexpr 均登记 C4 derived（owner=`measure.staff.rest`）；C4 **419→437**（measure 字段仍 138；constexpr 167→185；derived 17→35；admission 预算 uncalibrated 381 / unmeasured 400 / owner/selection 399 不变）；exemptions 305→221（7 surfaces）。10 dev 单元 A/B 5 JSON 50/50 逐字节一致（`build/tmp/rest_cleanup/`）；C++ **222 cases / 13,948 assertions**、pytest 64、health 7/7。详见 `docs/archive/plan/20261220_rest_type_slot_cleanup.md`。
- REST 死代码清理（2026-12-20 续，已完成）：删除 `RestGlyphDecision` 写后不读的 `rule_id`/`reason` 及全部 `rest.gate.*` 字符串；删除 `merge_template_rests` 的 `local_trace` 死回退；`rest_config.cpp` 的 `KeySpec`/`find_key` 折叠为 `std::array<std::string_view, 9>`；删 3 个未用 include；修正 rest 候选/输出/钩框/附点/64th 等失实注释与 `manual_review_spec` 钩色说明；参数表删已不存在的 `kCanvasPixels` 并同步行号。保留 `RestKind::kSixtyFourth`（公开数据模型 + writer/review 兼容，无检测器）。生产净 **−26 行**（累计 −116）；C++ **222 cases / 13,931 assertions**（删 17 条死字段断言）；pytest 64、health 7/7；10 单元 A/B 50/50 一致（`candidate_deadclean_final`，exe sha `8187c1c1…`）。
- 悬空符干救援删除（2026-12-20，已完成）：删除 `synthesize_dangling_beam_stems` 与 `Stems::rescue_x_tol_deg`/`rescue_min_len_deg`。真实谱验证：Otsu 对 V/hanabi bar71 的 x=154 真符干只保留 26/57 行，且起点探测窗内无暗点，现有 9 个 `Stems` 参数无任何取值能补回；改用已算好的 hysteresis 二值图重试同一套 Stems 门（不合成几何、不改默认阈值；`ink_rich` 同步遵守 `glyph_exclusions`）。A/B：8/10 单元核心 JSON 逐字节一致；V/hanabi cell44 的合成干（x=149.46）改为真实干 x=154；V/tenshi cell65 新增一根真干；staff truth 5/5 pass。C4 **437→435**（measure 138→136、derived 35→33），exemptions 221→219；C++ **223 cases / 13,947 assertions**；详见 `docs/archive/plan/20261220_stem_rescue_cleanup.md`。

> **C1 口径（2026-12-17 用户确认）**：C1 就是**扩充测试集**（增加真实单元/GP5 truth/测试覆盖），不再要求“未参与调参的 holdout”，也**不作为任何事项的前置或准入门**；C3/C4/P0 等都不等待 C1。是否具备泛化证据只按实际测试覆盖表述。
>
> **多尺度证据边界**：以下 core/full 与 C3 109 都只是 dev/回归网格，**不能据此宣称泛化**；exe 为最终 `6e0b32b5…`。final 结果在 `build/tmp/grid_final/`（基线 `build/tmp/grid_full_baseline/`、`build/tmp/calibration/multiscale/` 保留），摘要见 `docs/archive/review/20261214_audit_evidence/calibration/multiscale_grid.{json,md}`。

## A

### A6 — config 单源（已经完成）
- 完成：`recognition_spec.md` 补 `recognition.toml` 默认值表；`string_count` 的 optional-hint 语义有 spec 覆盖（`spec_covered 53/53`）；三方值比较仍显式 skip（optional hint 无 struct 标量默认值），行为由 recognition `config_test` 的 0/4..12/1..3 用例覆盖。
- 无其它 A6 行为项。

### A12 — 二级模块契约（残余）
- 现状：measure 契约/依赖已收口（`MeasureInput`、strict-submodules 0 legacy）。
- 未完成：其它层二级契约仍以文档为主，未接统一检查器（原 `A12 其它层契约未接检查器`）。

> 其余 A1–A5、A7–A11 已完成。

## B

无未完成项：B1–B7 已完成/落地（B7 是持续验收纪律；B6 保留的 5 个 0 触发 guard 是保留项，不是未完成）。

## C

### C1 — 扩充测试集（未开始，缺数据；S 暂缺）
- 口径：C1 是增加真实测试单元与 GP5 truth/覆盖，不是 holdout 准入门；不阻塞其它任何事项（包括 C3、C4、规则删除、P0-8/P0-16）。
- 现状：5 个有 GP5 truth 的单元（P4 + V1）已在测试集内；`HOLDOUT_UNITS`（da_shi/stay_with_me/yuai）只有 audit/stitch 观测，无完整 GP5/staff/expected truth；S 仍暂缺（无评估单元）；V 语料/truth 只在本地、不入库。
- 未完成：补充新的真实 P/V/S 单元与完整 truth（优先补 S 与未见来源）；truth 来自权威 GP5/谱面或人工核对，不由流水线输出反推；来源/许可/核对记录如实登记。原 P≥2、V≥1、S≥1 只作覆盖率目标参考，不是门禁。
- 覆盖观测：旧 `holdout_audit.py` 的 P=0/2、V=0/1、S=0/1 只作现有 split 的缺口记录（脚本已随 2026-12-19 清理删除）；`--strict` 从未接入 health，不作为任何事项的前置。

### C3 — LOO/扰动/OOD/消融/敏感性（部分完成）
- 已完成：扰动协议、旧树 109 条件全量、rescue/check 消融、多尺度 core 66 与 full 156（最终 exe：core 66/66、full 154/156 通过）、最终 exe C3 109 全量（109/109、0 崩溃/0 门失败，17 个旧失败全修复、0 回归）。
- 未完成：现有/新增测试单元上的 OOD/LOO 未做（不依赖 C1）；敏感性/消融未在最终 exe/扩充后的测试集上复核；多尺度 full 余 2 个低 DPI 格（见下）。

### C4 — 决策 trace + 阈值校准 registry（部分完成）
- 已完成：**435 条 registry**（decision 373 / pipeline_support 62；`unrecorded` 0；参数整理 Wave 2/3 删除 `Stems::aspect_min`/`Beams::thickness_cv_max`，Wave 4 迁入 Flags 14 项 + `Beams::orphan_tol_deg` + 2 个 rescue 字段，共 17 条 derived；旧 8 个 flag constexpr 删除；Wave 4-B 删除 `min_column_coverage`/`min_column_fraction` 两列门（保留整体 `min_ink_coverage`）；2026-12-20 REST-TYPESPEC 删除 84 槽位，新增 18 个 rest constexpr derived；同日删除悬空符干合成救援与 2 个 stem rescue derived，共 33 条 derived）、trace schema v2、`--strict-evidence` 入 health、px manifest（74 条，legacy 59）、evidence/manifest 基线；`kSpacingGapToleranceRatio`/`kLineResidueMaxHeightDeg` 证据/选择说明已同步；同语义 constexpr 去重 4 条；46 条无单位全部按源码语义定单位（新增 `luma8`/`chroma8`/`luma8^2`/`bool`，绝对光度单列 photometric 迁移桶）；3 条机械/布局常量移入豁免；`kMaxLineShiftPx` 相对化为 deg 等价式；**wave 1**：`kLineClusterGap` → 观测线厚中位数（自适应），`kMinStaffLines`/`kMinTabLines`/`kStripMaxLines` → 格式派生，`kTabLineGapToDeg`/`kDegRoundScale` → 格式不变量；**wave 2**：15 条 px 支持常量移入机械像素/运营豁免；**wave 3**：最后 1 条 decision px 按头宽比例化；px 规则 0、px 豁免 19、总 px 19、px 清单 legacy 59；`pipeline_support` 仍计入证据预算，不冒充决策阈值。
- 未完成：435 条中 raw **calibrated 2 / comment_only 19 / uncalibrated 414**（其中 derived 33；admission 预算 **uncalibrated 381 / unmeasured 400 / owner_unassigned 399 / selection_method_unrecorded 399**）；decision 373 中 2 calibrated / 18 comment_only / 353 uncalibrated（33 derived；legacy 320；support 62 中 61 uncalibrated + 1 comment_only）；59 条 px legacy 存量（px 规则 0 + px 豁免 19，总 px 19）；22 条 `uncalibrated_photometric`（luma/chroma）仍为绝对阈值；`derivation` 只查存在/单位/owner/selection，不验证推导语义；`kSpacingGapToleranceRatio` 仍保留旧 5% measured 规则（2 条 calibrated 之一）。原 `RestThresholds.types` 84 值已删除（不再 out_of_scope）。
- 需要：逐项 measured/derivation/owner/selection；可用现有测试/网格/新增单元的数据并记录来源与口径，不编造分布；不依赖 C1。若要求把 pipeline_support 彻底移出证据预算，需要另改 strict-evidence 口径与基线（本轮只做单独分类，避免用分类规避证据）。

> C2/C5/C6 已完成。

## P2（性能/门禁/工具/文档/拆分）

### P2-1 — 线程嵌套（未做）
- `cv::setNumThreads` 线程策略/worker 嵌套评估；kletka timings A/B，稳定字段/GP5 一致。
- 2026-12-27（round 3）：**OpenCV 内部线程池预算已落地**（`src/common/image.cpp`）：默认
  `min(hw, 8)`；显式 `AIAOMR_THREADS=n` 时 n≤1 → 1、否则 `min(hw, 8, 2n)`（评估 jobs=4 → n=2 → cv4）。
  34 单元 sweep（jobs=4）29 组对比：wall 110.4→99.7 s、CPU 1202→637 s；单进程墙钟不回归、CPU −41%。
  measure/staff 单元格并行原语改为调用线程参与（少建一个 worker）。旧 S2「OpenCV 默认保持」的结论
  仅指外层 8 + 当时未限 OpenCV 池；详见 [时间性能 round 3 报告](../archive/reports/20261227_perf_time_round3.md)。
- 2026-12-27 22:16–22:50 干净窗口复测（用户放行；游戏退出后）：base clean 3 reps 125.16 s / CPU 1300.26 s；
  new T=2 83.70 s/636（wall −33.1%、CPU −51.1%）；new T=3 **72.63 s/713（wall −42.0%、CPU −45.2%）**；
  new T=4 72.84 s/813（wall 与 T=3 持平、CPU +14.0%）；相邻 clean 对 baseF→newF −30.8% wall/−48.8% CPU。
  **评估 harness `jobs=4` 的 `AIAOMR_THREADS` 由 `8//jobs=2` 调为 3**（`python/aiaomr_assess/cli/cli.py`；
  仅未显式设 env 时生效；其它 jobs 未实测，保持 `8//jobs`）；改后默认实测 70.91 s/697 s CPU。clean direct
  16 配置均值 wall −27.4% / CPU −46.3%；default-env 峰值较 base default-env −17.7~−22.4%。详见报告 §3.7。
- 2026-12-28（round 4，被否决/搁置方案复审）：**phase-aware OpenCV 线程预算**落地（`common/review/
  internal.hpp`、`measure/api/parallel_cells.hpp`、`measure/staff/staff_common.cpp`、`skeleton/api/json.cpp`）：
  外层并行区内（measure cell/pair、review/dump 输出并行）临时 `cv::setNumThreads(1)`，join 后恢复；串行段
  （decode/purify/skeleton/cross-measure tail）保持 `min(hw,8,2n)`。相对 `5EE083CB`：34 单元 sweep
  **CPU −12.6%（窗口 2）/ −17.4%（窗口 1）、wall 中性/不确定**（两窗口 −8.7%/+4.4%，环境漂移）；分阶段
  measure −9.9%、audit −11.5%、rests −6.7%、dump −6.4%（窗口 1）；direct plan_b CPU −15.1%、wall −0.6%
  （rep2/3）；等价性 34 单元 review 树 data 0、direct PASS、8 套件 470/110,919、pytest 131/1、health 7/7。
  同时：TAB slide 扩展视图去重（12-25 建议 #4）重试→等价但 wall −0.37%/measure −0.69%（噪声）→**回退**；
  staff T4 8U ink 重开条件核对→template_* 24.2% <40% →**不重开**；harness `\\?\` 清理路径修复
  （`892651ef`，pytest 131/1）；串行 cv 扫描 cv8/12 更差→保持 2n。详见
  [round 4 报告](../reports/20261228_perf_time_round4.md)。仍未做：skeleton/purify 页级并行、
  rest_dots/scan_line、rows.symbols、灰度/量化、AVX2/LTCG、T=1、jobs≠4、soak/故障注入/C3/C4。
- 2026-12-28（round 5，system-direct/T4 复审）：**P 流程释放缩放前死整页缓冲 + 裁片去零填充 +
  skeleton 页级灰度直接写入/整块窗口拷贝 + compose_pages 少拷贝**（`p_flow.cpp`、`common/image.cpp`、
  `skeleton/api/build.cpp`、`purify/system/strip.cpp`；生产净 +14 行，无新 API/阈值/config/env）。
  kletka 8 对 ABBA：skeleton −2.1%、purify −2.7%、wall −2.1%；plan_b `--until skeleton` 3 对：峰值
  380.5→340.3 MB（**−10.6%**）、wall −1.9%、skeleton −2.5%。plan_b 完整 measure/write/full 在噪声内
  （measure wall −0.2%、write +1.5%、full +2.6%，不声明收益）；完整路径峰值由 staff+下一帧预解码重叠
  与 review 页图拷贝主导。**Gray view 共享页灰度**（省约 15 MB/页）等价但 kletka skeleton +11.3%
  → **回退**。等价性：plan_b/kletka/hanabi 对 T4/T0 除 `purify/report.json` duration_ms 外 0 diff；
  481 cases/115,276 assertions、pytest 131/1、health 7/7。未做：系统条重叠 12.3%、full 页 PNG 逐页
  dump、staff 每格深拷贝、review 页图所有权。详见
  [round 5 报告](../reports/20261228_perf_system_direct_round5.md)。

### P2-2 — per-cell 预处理/线 mask 复用（部分完成：Otsu 单源；跨 reader `CellInk` 未做）
- 2026-12-20：measure Otsu 收成 `otsu_threshold`/`make_ink_masks` 一套；staff 单行一次 Otsu
  生成 `ink_full`/`ink_rich`；rest 单行一次全图 Otsu 供模板/附点，结构复用 gray；rest 带内
  历史 `+1` 包含边界保留；audit 改用同一 helper。A/B 10/10 核心 JSON 逐字节一致；有休止+
  audit 时每格 Otsu 6→4；生产净 −6 行。详见 `20261220_otsu_consolidation.md`。
- **跨 reader `CellInk` 缓存试验未采用**：输出也 10/10 一致、每格 Otsu 6→3，但生产净 +46 行，
  3 单元墙钟只快约 0.1–0.2s；回退。head/TAB/rest/audit 的 cells 级共享仍未做。

### P2-3 — rest 热点与 S/V 回退性能（未做）
- rest 粗筛/早拒/响应复用、`find_multi_rests` 复算；V `match_vertical`/`stitch_sequence`/row assembly 按需化；S/整帧/多行基线。
- 2026-12-27（round 3 部分完成）：rest/audit 共享一次 Otsu+ink（legacy 单行）；audit 去掉 cvtColor/split/双阈值/
  全帧 CC，改整数 S/V 公式 + seed flood fill + 融合 residual pass（audit 桶 −37~−49%）；rest_dots 复用共享
  dot 候选；`read_measure_rows` 首循环按 cell 并行；row_cells 跨 measure 拷贝缩减。仍未做：rest 模板
  `scan_line`（common/glyph_match）、TAB slide Hough/Hough2 优化、`rows.symbols` 重复 staff 读（需 API 改动）、
   V `match_vertical`/row assembly 等；详见 [时间性能 round 3 报告](../archive/reports/20261227_perf_time_round3.md)。

### P2-5 — 测试拓扑（未做）
- 跨层 golden / env-gated fixture / CLI 参数/退出码表驱动 / 多行、窄尾 6/8、窄首格、TAB-only、单 TAB 线、休止后/dead tie、跨小节 tie 金丝雀；非 env-gated 小静态 fixture。

### P2-7 — 文档漂移（部分）
- 批改部分完成；未逐项关闭的漂移清单（outline/旧事件表/spec 计数、旧审计结论标注等）仍在原计划 §P2-7。

### P2-8 — 死代码/大函数/TU 拆分（基本完成，残余）
- 主要拆分已完成（page_finalize、gp5 encode、assemble/rhythm、header、validate 等），dead code sweep 两轮已做。
- 残余：大文件/长函数仍可逐项审计；2026-12-19 三轮 TEST-DELETE 与收尾后 C++ 测试约 1.17 万行、Python 测试约 0.20 万行；`tools/tests` 与 `tools/assessment/protocols/tests` 已整体删除，仅保留 assessment 包内 15 个测试文件/64 cases。
- 2026-12-21：staff 几何规则 P0/P1/P2 整理完成（见 `20261221_staff_simplify.md`）：beam 拆
  thresholds/diagnostics/context、收拢 build+retry 与层计数（−26 行）；stem 和弦分组改线性扫描、
  抽 attachment/column helper（−25 行）；dot 候选接受/按头匹配 helper + x 索引（−6 行）。
  C++ 223/13,947、pytest 64、health 7/7；按用户要求未跑 A/B。
- 2026-12-21：横梁模型重写（见 `20261221_beam_redesign.md`）：单文件 stem 自由端锚定暗带模型，
  删除自适应阈值、staffline retry、merge 重建链、诊断计数；beam 1,220→743 行（−39.1%），
  拆成 scan/layers 两个职责清楚的 TU。
  5 truth beam/flags/hooks counts 全过；10 单元核心 JSON 与基线逐字节一致；测试全过。
- 2026-12-28（system-direct/T4 后死代码精简，见
  [报告](../reports/20261228_dead_code_cleanup.md)）：**48 文件 +113/−508 行；生产 `src+include`
  +48/−278（净 −230 行）**。删：page 级 restack 流式 `restack_systems_each`+模板+`restack_each_test.cpp`
  （2 cases/161 行；坏带用例移入 `restack_test`）；无调用者 `rebuild/append_system_records`、
  `detect_music_roi` 包装、`estimate_skew_deg`、`band_sample_ncc`(+`kBandSampleWidth`)、`mask_coverage`；
  测试专用的 skeleton `to_gray`/`flatten_illumination`/`adaptive_cut`（测试改走 `flatten_and_adaptive_cut`）；
  `ConsumedSystem::from_purify` 不可达分支、`systems_reorder_failed` 防御、重复窗口校验、
  `SkeletonOptions::input_class`（只写不读）、`PPageGeometry` 只写诊断字段、3 个未用参数、未用 include。
  px manifest 70→69（operational，legacy 仍 55/55）、registry 重建；文档同步。保留 `write_page_review`、
  `restack_systems`（测试入口）、`degraded`/`source_frames`（公开契约）、`detect_systems`（CLI 兼容位）。
  等价性：plan_b/kletka/hanabi 对删减前 exe 除 `purify/report.json` duration_ms 外 0 diff；
  8 套件 480 cases/115,214 assertions、pytest 131/1、health 7/7。
- 2026-12-29（omp 三轮精简收尾，见 [报告](../reports/20261229_code_simplify.md)）：**25 文件
  +387/−691 行（净 −304）；生产 `src+include` +338/−599（净 −261 行）**。精简：`AGENTS.md`
  16,033→8,011 B；assemble 校验 `valid_duration`/lossy 聚合共用、dump v2/legacy 解析抽 helper；
  `options.hpp` 重复声明删除；CLI `finish_review_stage`；`template_match` 4 个无调用包装删除；
  glyph_match bank 遍历/汇总共用；config `json_type_name` 收进 common；flag bbox `point_bounds`；
  review 折线 helper；`row_ownership` 删 `Feat` + ledger 单遍扫描；Python staff/signature_validation
  去重复计算。calibration registry 仅两处样本注释行号漂移（sr-080/sr-082），未改阈值/证据/px
  （legacy 55/55）。验证：8 套件 480/115,214、pytest 131/1、health 7/7；5 单元 out 1,474 +
  review 100 文件对旧 HEAD 除 duration_ms 外 0 diff；同窗性能相对 `13d9d72f` 基本持平、无回退。

## P0 残余

### P0-5 — 加线 ledger mask
- 仍 TODO（accepted/rejected evidence + slides mask/计数中的 ledger mask 部分）。

### P0-16 — 窄首格
- 目前只有结构测试，缺真实样本级覆盖。

### P0-8 — S 页映射（验证残余）
- 映射修复/测试已有；但无真实 S 语料验证（S 仍暂缺；属测试数据缺口，不依赖 C1）。

### P0 验证收尾（无独立编号）
- audit golden 需重冻；未跑全量 `run_assessment`/真实 VLM。

## 未编号的当前残余（后续波次产生，非原计划编号）

- **多尺度 full 156 残余 2 格（仅低 DPI，已诊断）**：full 156/156 exit0、crashes 0、timeout 0，**2 个 gate-failing cells / 14 条 gate**（基线 13 格 / 71 条，11 格修复、0 新失败）。
  - `V_dpi/hanabi/dpi-150×0.70`：F1 0.0、coverage 0.0145，6 门失败（tab_note_f1/measure_coverage/crop_ok/rest_glyph_f1/rest_cell_exact/rest_coverage）。首退化在 purify `estimate_staff_spacing_px`：低分辨率线心并/漏把 27/18 等倍数选成众数（应约 9），各帧尺度不一致→stitch fallback→单页 1 系统/1 小节。建议按 fundamental/约数+跨帧一致性重估，勿按样本取 px；未实现。
  - `V_dpi/hanabi/dpi-200×0.70`：F1 0.2111、coverage 0.5652，8 门失败（多 fabrication/rest_coverage）；首退化在 purify 逐帧系统带/线心：低分辨率 + `max_input_upscale=2.0` 截断（有效 deg 16）使线心碎裂，只有 8/13 系统。建议评估相对音区列跨度的覆盖率/允许足够上采样；未实现。
  - 诊断证据：`build/tmp/diag/full-v/report.md`（基线）；final 结果 `build/tmp/grid_final/`。**只作 C3 回归，不是泛化证明。**
- **dev 拟合/校准风险（不能写成已校准/泛化）**：本轮全部改动来自 dev/C3/full 失败观察；以下 4 处应优先复核：① skeleton 细右端线候选 `run.width() >= 2`（新形态下限，无 C4 measured/derived；仅失败格+对照+合成测试）；② purify 内部离群 staff 修剪（沿用既有 1.6× 中位 gap，但用于内部 gap 是新用法；C4 无 derived 记录，真非均匀 6/7 线块有误裁风险）；③ rest `max(1 行, 0.05·deg)` 的 1.0 仅光栅量化底（deg<20 新行为；`kLineResidueMaxHeightDeg` 仍 comment_evidence/uncalibrated）；④ measure 6/8 分支复用 5/6 的覆盖率阈值数值且未改 `accept_min`/`margin_min`，但为新增数字对分支，P/未见来源无独立验证。相对更稳：rest 按 score 排序、skeleton 右缘用系统自身 run、purify 线距并组、slide 沿线墨迹连续性（无新数值阈值）。C4 仍只有 2 条 calibrated。
- **`stay_with_me`**：旧 exe 报 `E_WRITE: measure 93 beat 5: 同拍同弦重复`（exit 2）；新 exe 未复核（V 无完整 truth），数据约定还是产品问题待定位。
- **阈值/px 存量**：tint 绝对 `kMinChroma 8`/`kMinBright 120`/`kStrongChroma 60`/p25≥4/5×5、`kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096`、40+ 条绝对光度/px 门仍 legacy/uncalibrated；`check_px_thresholds.py`/tests 的 8 项 ruff **已经完成**；内联几何谓词无 AST 硬门。
- **测试**：2026-12-19 按“删除而非压缩”完成三轮并收尾：C++ 594→221 cases、pytest 488→64 collected；`tools/tests`/协议自测/tooling 自测与大量内部 helper/常量表/重复 CASE 已删除，收尾补回 writer 坏头部、staff 音高、阈值 fail-loud 3 项最小回归。剩余 `test_staff_fixture`、`test_report_c6`、`test_cli` 等为当前评估主链回归；清单见 `assessment.md` §2。
- **组级删除/参数迁移**：尚未执行（参数事实见 `docs/spec/{purify,skeleton,measure}_parameters.md`；原清理分组计划已撤回）。

## 归档计划残余（2026-12-29 从 docs/plan 迁出；不得丢）

> 12 份已完成/被取代/暂缓的旧计划已移入 `docs/archive/plan/`（正文保留当时表述，不作当前指令）；以下只登记仍未被现行待办覆盖的剩余项，细节见各归档计划与 `docs/archive/README.md`。已由现行条目覆盖的残余不重复：性能/内存残余见 P2-1/P2-3/P2-8，C3/C4 见 §C3/§C4 与 `assessment.md` §2/§6。

- **slide/slur/tie**（[20261221_slide_slur_tie_plan.md](../archive/plan/20261221_slide_slur_tie_plan.md)）：10–20° 浅斜线的多尺度/DPI/JPEG/旋转分布未测；v4 bar23（♯漏检 → legato 77/80、shift 2、bar23 slur 1）与 bar48（skeleton 缺格）；tenshi 结构门（heads 791/829、hollow 7/9、counts 5 bars、tie bar49）为既有检出缺口；`sl.`/H/P 文本识别、跨小节 SlideTo 未做（`from_head=-1` 不融合、不计 0）；TAB 只产出单侧 in/out，pair SlideTo 由 staff 驱动；da_shi 新 2 条 shift 待 truth 判真伪。
- **BLSME B1**（[20261222_blsme_template_b1_plan.md](../archive/plan/20261222_blsme_template_b1_plan.md)）：C3 full 余 21 个 da_shi 条件未重跑；hard negatives 未按 B1 版补；16/32 truth 薄（5 truth 无 16/32）；真实新字体/新退化未验证；论文口径的 C1–C4 acquisition/多尺度后续未做（若重启需按当前语料与 C4/px 口径重排）。
- **多谱表 / 谱号 / 调号 / 临时记号**（[20261222_multistaff_clef_acc_plan.md](../archive/plan/20261222_multistaff_clef_acc_plan.md)）：p7/p8 整页来源未定位；p12/parade 多 staff ownership 无 C++ 真实页像素级实测，`detect_structure_marks` 未消费 shared_barlines；非目标轨无 truth（真实准确率未验证）；guitar treble-8 仍判 bass；`go_go_maniac` `key_changes` 残留 27 条；plan_b 因 `target=bass` 报 `target_unknown`（若支持非 bass 目标需另评规则）；多轨性能无 measured 预算；真实客户端大谱表渲染/归属、跨 staff 读取未验证。
- **GP7 迁移**（[20261224_guitarpro_gp7_migration.md](../archive/plan/20261224_guitarpro_gp7_migration.md)）：Guitar Pro 本体未测；真实 GP7/8 pitched-only 未见（oracle 级通过）；Hebrides 因源超满小节在 MuseScore 崩溃；GP7 写层 repeat/ending/barline/navigation/ghost/slide/dead 仍 lossy（MusicXML 已覆盖结构）；完整 MusicXML XSD 校验未做（当时按内容模型核对）。
- **模块审计修复**（[20261225_module_audit_fix_plan.md](../archive/plan/20261225_module_audit_fix_plan.md)）：T18（S11 thin 门颜色判据）实测否定 color-only，建议改 deg 相对宽度守卫，待用户决策；覆盖缺口待补：T15 偏移 staff 专用回归、T17 trace 身份断言（M74 紧邻和弦 fixture）、T22 更便宜非 tie 读法合成回归 + 真实语料 connector 计数前后对比、T23「合并碎片后 bbox 大于模板」用例；T10/T11 只改批量入口 `purify_pages`，CLI 流式 `purify_append` 限页未做（如需要）。
- **purify 算法优化**（[20261223_purify_algorithm_plan.md](../archive/plan/20261223_purify_algorithm_plan.md)；未执行，原基线已过时）：P0 V 共享帧分析（UI mask / 内容框 / ink_bounds / tint 候选带复用缩略图与投影）、P1 V stitch 行匹配（重复 pair 缓存、粗到细搜索、帧级预对齐）、P2 系统带几何/内容框/共享灰度复用、P3 P 页多阈值与去斜搜索；重启时按 GP7/系统直供后的实现重新测量基线，验收改为现行单元集（当前 34 单元）purify dump 等价 + 现行性能口径（原计划写的是 GP5 哈希/页窗口）。
- **视频采集与样本扩充 / GUI**（[20261221_video_ingest_and_sample_expansion.md](../archive/plan/20261221_video_ingest_and_sample_expansion.md)；暂缓）：启动条件为需要补 S/V 真值单元、桌面端入口或自动采集成瓶颈；范围含 WebView2 桌面 GUI 基线 + 视频 ingest、自动 V/S 采集与 S 单元；启动前按当时规范重审（原稿写于 GP7 迁移/系统直供之前，含 GP5 与旧 WebUI 口径）。
- **性能 / 系统直供收尾**：`20261227_perf_time_round3_plan` 的 `rows.symbols` 复用、TAB slide Hough/Hough2、V `match_vertical`/row assembly 等残余已见 P2-1/P2-3；`20261228_perf_time_round4_plan`/`20261228_perf_system_direct_round5_plan` 的残余已见 P2-1/P2-8；`20261228_system_direct_handoff_plan` 之后 4/5/6 系统拼接 partial/去重/合并/融合与两版融合研究另开，S 仍无真实单元；`20261227_page_window_streaming_plan` 已被系统直供取代，无新增残余。
