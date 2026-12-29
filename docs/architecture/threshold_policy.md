# 阈值、px、具名检查与校准纪律（强制）

状态：2026-12-16 起生效；适用于 `src/`、`include/`、`tools/`、测试、C3/C4 与任务验收。
背景：C3 修复中出现 `kSolidRunMinPx=250` 这类“从当前失败样本两侧取中值”的绝对 px 阈值；它能通过当前条件，但不具尺度不变性。同类问题还包括绝对 luma/chroma、`1px` 余量、固定 `5x5` 核、固定 top-64 候选上限等。

## 1. 阈值与单位

- **决策阈值禁止绝对 px**：不得用 `px` 作为接受/拒绝/预算/具名检查门限；必须用 `deg`（谱线间距）、页宽/页高比例、线距/系统高度、模板尺度、噪声底或相对对比度。
- **同理禁止绝对 luma/chroma 阈值**：颜色/亮度门必须相对页面噪声底、对比度或背景分布；无法相对化时标 `legacy/uncalibrated` 并登记，不得当作已标定。
- **允许的 px**：坐标/rect/index、循环边界、连通性/邻域、插值半径、抗锯齿/形态学机械量。此类必须命名 `*Px` 并在注释说明“为什么不参与判定”；不得作为阈值。
- **禁止从失败样本取中值/常数**：如无几何/物理推导，必须给出跨条件分布（至少不同 scale/DPI/noise/contrast）并由 C4 `measured` 登记；否则只能是实验性/未标定，不得作为默认门。
- 存量绝对 px/luma 阈值是 **legacy**（C4 当前 px 规则 0 条 + px 豁免 17 条；PX-1 清单 69 条中 legacy 55 条、机械/运营 13 条、格式不变量 1 条）：只减不增，逐项迁移/删除；新增由 `tools/check_px_thresholds.py`（health `health_px_thresholds --strict`）拒绝或带 owner/到期日/derivation 显式登记。
- 预期例子：`250px` → 页宽比例/连通域面积/填充率；`1px` 余量 → `deg` 比例；`5×5` 核 → 随尺度/线距推导；`top-64` → 候选密度自适应或证明平台无关。

## 2. 具名检查 / placement / 模板规则

- 不新增散落检查 if 链；判定必须收敛到**单一 decision table**：`rule_id`、独立证据、`score/threshold/accepted/reason`、预算、trace 命中。
- 每条具名检查（`head.check.*`/`rest.check.*`）/placement（`head.placement.*`）/模板规则（`rest.template.*`）必须有独立贡献；零命中、与其它规则 co-pass、仅 trace-only 的合并或删除（B6-2 已删 10 条）；保留项必须有 attempts/hits/accepted 与扰动/回归证据（按变更风险补网格/新单元；不设 holdout 准入）。
- **删除有命中的规则前**：先做 disable-all 消融，列出会丢失的 accepted/门；必须有替代（并入主判定/placement/shape 模型或新主模型）与 C3/回归、按风险的网格或新单元证据；C1 只是扩充测试集，不是删规则的前置。不得为了净行数直接删 3564 次 accepted 的 offstaff 等有命中规则；原 929 次 accepted 的 `rest.template.extra_hook_gate` 在 B1（2026-12-22）由 BLSME 16/32 整字形多原型复核替代后删除（5 truth rest counts 通过，见评估/测试记录），不是无替代删除。
- 具名检查/placement/模板规则优先并入主判定/placement/shape 检查（B1 head/rest 已把决策集中；DE-RESCUE 2026-12-17 已把原 rescue/override 名称改为普通 `check`/`placement`/`template`，并删除一次性消融开关）；不得保留“第二份判定逻辑”。
- **B1（2026-12-22）规则变化**：head 改 BLSME 6 原型（3 proposal + 6 复核，frame 与匹配图分离、改用资产 `kHeadClassFrames`；`solid_enough` 空/低墨 patch 拒绝）、rest 改 BLSME 11 原型（4 proposal + 7 verifier，16/32 走整字形模板、不再 hook 派生）；删除 9 条旧 rest 模板门、`kCoarseNccMin`/`kNccMin`、`compact_templates` 与 `rest.template.extra_hook_gate`；新增 9 条 rest 模板门（proposal 3 + 长休止 verify 3 + short verify 3：task-29 短 coverage `.90`（假 16th .851–.884 vs 真 16/32 最低 .922）；task-39 长休止 quarter/eighth 共享 verify 重标定为 `.85/.775/.873`（C3 `V_dpi_x_scale/hanabi/dpi-150_scale-1.40` 真 8th .8756–.878/.779–.783、假 8th .8709；无 eighth 专属门））、改 4 个 head 阈值、新增 3 个 head proposal floor（`kProposalSolidNccMin=.53`/`kProposalHalfNccMin=.50`/`kProposalWholeNccMin=.35`，分别为入口 `.58/.55/.40` − .05 的跨 verifier 召回余量；共 16 条 B1 new/changed）。16 条全部以显式 derivation + owner + selection_method 登记（**非 measured**；长休止/短 verify 为 dev 观测分离，其余源码注释仅零散 dev 观测/“待 BLSME dev 标定”）；`kSolidNccMin=.72`/`kHollowNccMin=.55` 未改，仍是 legacy，不能宣称已按 BLSME 重标。

## 3. 证据与验收

- **C3 是 dev/回归集，不是泛化证明**；C3 通过不得到“已解决”，也不能拿同一批 dev/C3 回归通过冒充泛化。证据按变更风险选择、可复跑：C3/回归、相关 scale/DPI/noise/contrast/rotate 网格，必要时补测试/新单元/覆盖；结论只按实际证据范围表述。**C1＝扩充测试集**（增加真实单元/GP truth/测试覆盖；`HOLDOUT_UNITS`/`holdout_audit.py` 只是遗留 split 与覆盖/缺口观测命名）；C1 不设准入门、不是任何事项的前置或阻塞条件，“是否参与调参”不作为准入/纯度门槛；没有事项依赖或等待 C1。
- 新阈值/改动按变更风险补可复跑的网格证据：`scale 0.7/1.4/2.0`、DPI/截图、noise/contrast/JPEG、旋转×scale；至少 baseline 5 单元 + C3 12 代表 + 新条件的 before/after。不能只验失败的那个条件，也不能用同一批 dev 回归通过宣称泛化。
- B1（2026-12-22）当前验证范围：5 truth staff/measure 通过、rest 真值 counts 通过、8 C++ tests、health 7/7；C3 core **65/66 pass**（66 runs、0 crashes、1 gate failure = old_man rot-0_scale-0.70 `tab_slide_notes`，经 B0 6357acc 同输入确认是 6357acc 前既有、非 B1）；C3 full **pre-fix 152/156**（4 fail = 2 个旧低 DPI hanabi dpi-150×0.70/dpi-200×0.70 + old_man 既有 + hanabi dpi-150×1.40 B1 回归；B0 同输入 .9524/.90 pass、B1 .8421/.70 fail）；task-36 eighth 修复 / task-39 共享长休止 verify `.85/.775/.873` 后：目标 cell 恢复 `.9524/.90`（与 B0 同值）、hanabi full **34/36**（仅 2 旧低 DPI）、P_extra **84 条件 0 变化**（含 P_jpeg/P_contrast 48）、9 单元 kind 0 变化、quarter 0 新 FP、core 65/66；C3 full 全量 156 未重跑（已覆盖 135/156；余 da_shi 21 个 ungated 条件）；hard negatives、论文 C1–C4 acquisition 尚未建立；因此 B1 规则证据只能按 `derivation`/dev 验证表述，不称 `measured`/泛化。
- C4：新规则必须有 `unit`、来源推导/observed 分布、owner、selection_method；`calibrated` 只能用于有 `measured` 分布者；`--strict-evidence` 纳入 health（C4 证据准入，不依赖 C1）；C4 的 inventory 不得冒充 calibration。
  C4 规则按 `classification` 单独分类：`decision`（直接参与识别/乐谱判定）与 `pipeline_support`（UI mask、跨帧 stitch、skeleton UI 竖线、机械/运营 px 等流程支持；仍登记并计入证据预算，不冒充决策阈值）。同语义、同默认值的 constexpr 必须共享定义，不得复制；2026-12-18 共享去重 4 条、review/模板/对齐 3 条机械量移入豁免、46 条无单位按源码语义确定单位（`luma8`/`chroma8`/`luma8^2`/`bool`；绝对光度阈值单列 photometric 桶）。px 只作机械/运营量：15 条归 support，`kMaxLineShiftPx` 以等价的 `4deg×max(2deg)` 表达，剩 1 条 `kHollowLargeCheckCentroidOffsetMax=1.3px` 仍为 decision px 待迁移。
  CAL-1 起 `--strict-evidence`（`health_calibration_registry`）以 `tools/calibration_evidence_manifest.json` 冻结的 legacy 基线为准：**基线内 default/unit 未变**的规则可继续 legacy（预算只减不增）；**新增或 default/unit 变更**的规则必须 ① `measured` 分布（`{p25, median, n_pos, n_neg}`，n_pos/n_neg>0；改值还须 `evidence.applies_to_default`）或 ② 显式 `derivation`（unit ∈ deg/deg²/ratio/score/count）+ owner + selection_method；`comment_only`/`uncalibrated` 不得作为新/改默认门；`calibrated` 不得回退；`uncalibrated`/`comment_only`/`unmeasured`/`owner_unassigned`/`selection_unrecorded`/`px_rules`/`px_exemptions`/`px_manifest_legacy` 预算超出即 fail；unit=px 规则/豁免 rule_id 集合只减不增。改阈值后 `--build` 自动丢弃旧 measured/derivation（防旧证据带过门）。迁移后用 `python tools/calibration_evidence.py --freeze` 下调预算（拒绝上调）；分层与迁移清单见 `docs/archive/review/20261214_audit_evidence/calibration/admission_baseline.md`。**C4 证据准入只看规则自身证据（unit/measured 或 derivation + owner + selection_method），不等待 C1、不要求 holdout 纯度；缺什么证据/数据就补什么，工程可继续。**
- 任务报告必须列：**新增/修改的每个阈值（rule_id/值/单位/推导或分布/是否 legacy）、C4 状态、禁 px 例外、验证覆盖与未验证项、生产净行数**。
- 生产净删只来自删除重复/死代码/无证据规则；**不得以降低准确率、删除有命中规则或放宽/收紧阈值来换净删**。

## 4. 任务模板（写入任务描述）

```
阈值/证据要求：
- 新增/修改阈值：rule_id / value / unit / 推导或分布 / C4 状态 / owner；
- px：0 个（或逐条列出机械量 + 为什么不是阈值 + C4 豁免）；
- 具名检查/placement/模板规则：keep/merge/delete 表 + attempts/hits/独立贡献；
- 验证：baseline5、C3 12 代表、相关 scale×rotate/DPI/noise/contrast 网格（按变更风险）、必要时补测试/新单元；C1 仅扩充测试集，不设前置/准入；
- 报告：列出新常数、C4 状态、未验证项、生产净 diff；不得用单一 C3 条件通过作为完成，也不以 dev 回归冒充泛化。
```

## 5. 当前待办（任务板）

- **PX-1（2026-12-16 第一批已落地）**：`tools/check_px_thresholds.py --strict` + `tools/px_threshold_manifest.json`（C4 扩展清单，inventory 非 calibration；当前 69 条中 legacy 55 条只减不增，机械/运营 13 条 + 格式不变量 1 条带 `why_not_decision`；C4 px 规则 0 + 豁免 17）；health 7 项。已迁移：`kSolidRunMinPx=250`→`kSolidRunMinPageFraction=0.10`（页长边；C4 measured）、rest 残条 `1px`→`0.05·deg`、band_spacing `±1px`→`ceil(0.05·gap)`、`kMaxLineShiftPx=8`→`4deg×max(2deg)`（与原式等价）；`kRowNoiseSmoothHalfSpanPx=2` 把既有 5×5 裸核显式化（仍 legacy_fixed_kernel）。**剩余**：tint 绝对 luma/chroma/p25/5×5、`kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096` 及 40+ 条存量绝对光度/px 门仍为 legacy（uncalibrated，清单有 owner/derivation/expiry 2027-06-30）；C1 测试集扩充进行中（现有真谱面 GP truth 单元 P4/V1，S 暂缺；不阻塞其它事项）。
- **RESCUE-1（2026-12-16 已落地；历史）**：内部 env `AIAOMR_RESCUE_ABLATION`（默认关；非 CLI/配置）
  + `tools/assessment/protocols/rescue_ablation.py` 跑 baseline5 + C3 12 代表 + holdout3
  （da_shi/stay_with_me/yuai）disable-all 与逐条消融。证据：disable-all 20 runs 下
  `tab_note_f1`/baseline5 staff truth 不变，但 rests 862→617（16th 221→0、32nd 24→0，旧 writer
  写出的 staff_gallery 变）、da_shi heads -38、C3 old_man screenshot -1 head、full_bar 44→0；
  `solid_offstaff` 0 accepted（逐条仅 trace 变），`hollow_gate` 38 accepted 全 co-pass
  whole_note_geometry，`offstaff_tolerance` 3564、`solid_interior` 765、`extra_hook_gate` 929
  有真实命中不得删。决策：delete `head.rescue.solid_offstaff`；fold `hollow_gate`→
  `whole_note_geometry`；fold `rest.override.tab_unavailable` 行为进 `evaluate_rest_glyph`
  （trace 保留）；其余 6 条 trace 规则 keep（head 4 + rest 2，head budget 6→4；B1 2026-12-22 删除
  `rest.template.extra_hook_gate` 后当前 5 条 = head 4 + rest 1）；未 trace guard
  已在 rest decision 单表（full_bar 触发 flags；其余 5 个矩阵 0 触发）。详见
  `measure_spec.md` §4.2 / `assessment.md` RESCUE-1 节。
- **DE-RESCUE（2026-12-17 已落地）**：RESCUE-1 的消融开关已完成使命，`rescue_ablation.hpp`/
  `test_rescue_ablation.cpp`/`tools/assessment/protocols/rescue_ablation.py` 与
  `AIAOMR_RESCUE_ABLATION`/`env_extra` 分支全部删除；6 条保留规则（B1 后 5 条，见上）改名为
  `head.check.solid_interior`/`head.check.hollow_coverage_narrow`/
  `head.check.whole_note_geometry`/`head.placement.offstaff_tolerance`/
  `rest.check.tab_unavailable`/`rest.template.extra_hook_gate`，trace `schema_version 1→2`、
  `rescue_kind`→`check_kind`、`rescued`→`extended`；判定逻辑/阈值/命中不变，C6/measure
  的 `rescue` 统计段改 `checks`。历史 before `ablation*.json` 仅存档；C4 registry 由 root 重建。
- **CAL-1（2026-12-17 第一批已落地）**：
  - **C4 证据准入**：新增 `tools/calibration_evidence.py` + `tools/calibration_evidence_manifest.json`（**2026-12-18 wave 3 后 414 条**：decision 352 / pipeline_support 62；calibrated 2 / comment_only 21 / uncalibrated 391；owner unassigned 411；selection unrecorded 411；unrecorded unit 0；px 规则 0 + 豁免 19、px 清单 legacy 59；**2026-12-19 Wave 2 后 413 条**：decision 351 / pipeline_support 62、uncalibrated 390、owner/selection 410、411 条缺 measured；**Wave 3 后 412 条**：decision 350 / pipeline_support 62、uncalibrated 389、owner/selection 409、410 条缺 measured；**Wave 4 后 419 条**：decision 357 / pipeline_support 62、raw calibrated 2 / comment 19 / uncalibrated 398（其中 derived 17；admission 预算 uncalibrated 381 / unmeasured 400 / owner/selection 399））；`check_calibration_registry.py --strict-evidence` 实装上述 C4 证据准入并接入 `health_calibration_registry`（`ARGS --strict-evidence`）；`--build` 在 default/unit 变化时丢弃旧 measured/derivation。分层/迁移清单见 `calibration/admission_baseline.md`；**未编造任何分布**（2026-12-18 时 412 条缺 measured；Wave 4 后 admission 400 条缺 measured；17 条为 derivation）。该项不依赖 C1，缺证据的规则按迁移清单继续补即可。
  - **C4 聚类/结构派生 wave 1（2026-12-18）**：删除 `kLineClusterGap=3px`，线行断口容差改为观测线厚中位数（新增校准参数 0）；`kMinStaffLines`/`kMinTabLines`/`kStripMaxLines` 改由 `kStaffLineCount=5`/`kCompleteTabStrings=4` 派生；`kTabLineGapToDeg`/`kDegRoundScale` 转格式不变量（豁免）。UI/luma Otsu 自适应试验因 dev 质量混合已回退；不把“参数少”当更优。
  - **C4 px 台账迁移 wave 2（2026-12-18）**：15 条 `pipeline_support` px 常量（预算/告警 guard/机械边界/平滑/相位）移入 constexpr 豁免（机械像素 8 + 运营 7）；px 规则 16→1（仅余 decision 的 `kHollowLargeCheckCentroidOffsetMax`），px 豁免 4→19，总 px 20 不变；px 清单 74 条/legacy 59 仍保留；`--freeze` 仅允许总 px 不增的 px_rules→px_exemptions 转移。
  - **C4 wave 3（2026-12-18）**：删除最后 1 条 decision px `kHollowLargeCheckCentroidOffsetMax=1.3px`，`whole_note_geometry` 洞心偏移改为纯 `0.10×measured_width`（新增校准参数 0）；px 规则 0、px 豁免 19、总 px 19，px 清单 legacy 59 仍保留。`kSpacingGapToleranceRatio` 邻居差自适应测通但因其为仅 2 条 calibrated 之一，删除会让 calibrated 2→1、`--freeze` 拒绝，已回退保留；要替换须先补 measured。
  - **C1 测试集扩充（原“holdout”口径已废止）**：现状覆盖观察 P 0/2、V 0/1、S 0/1（5 个 GP truth 单元全在 dev：P 4 / V 1；`HOLDOUT_UNITS` 的 da_shi/stay/yuai `truth=null`（旧 audit/stitch truth 文件仍在，评分代码已删除）；S 暂缺）；旧 `holdout_audit.py` 只作覆盖/缺口观测、已于 2026-12-19 删除，`--strict` 从未接入 health、不作为任何事项的前置；旧采集计划已归档 `docs/archive/review/holdout_plan.md`，不再生效；**未新增/伪造 truth**、未改 `HOLDOUT_UNITS`。C1＝扩充测试集（真实单元/GP truth/测试覆盖），不阻塞任何事项。
  - **多尺度网格**：`tools/assessment/protocols/multiscale_grid.py` 固定 `V_rotate_x_scale`（±2°×0.70/1.00/1.40）、`P_rotate_x_scale`、`V_noise_x_scale`（core 66 runs）+ contrast/JPEG/screenshot/DPI/P 光度（full 156 runs）；离线 stub、原图派生、结果只写 `build/tmp/`，单行摘要 `calibration/multiscale_grid.json`，解读 `calibration/multiscale_grid.md`；不调默认阈值。结果与失败项见该摘要（仍只是 C3 回归，不能据此宣称泛化；C1 仅扩充测试集，不构成前置/准入）。
    CAL-1 当时 core 实跑 8 gate fail；2026-12-17 晚修复后最终 exe core 66/66、full 154/156（余 2 个低 DPI 格），详见 `remaining_items` 与 `calibration/multiscale_grid.md`。
  - **残余**：**admission 预算 400 条缺 measured、owner_unassigned 399、selection_method_unrecorded 399、uncalibrated 381**（含 support 62；Wave 4 后；raw uncalibrated 398 含 17 derived）；22 条绝对光度阈值（`luma8`/`chroma8`/`luma8^2`）已标单位但未标定/未相对化；59 条 px legacy（px 规则 0、px 豁免 19、总 px 19）；`kSpacingGapToleranceRatio` 仍是旧 5% measured 规则，替换需重新 measured；`derivation` 只校验存在/单位/owner/selection，不验证推导语义；C1 测试集尚未补齐真 GP truth 单元、S 类评估单元暂缺（测试集覆盖缺口，各自补证据/数据即可，不阻塞其它事项；旧 holdout 计划已归档）；V 语料不入库；多尺度 full 余 2 个低 DPI 格（未修、未调阈值掩盖）。
- **B1 C4/registry 冻结（2026-12-22）**：registry **449 条**（skeleton 114 + measure 136 + constexpr 199；`StaffSymbolOptions` 107→106 字段）；删除旧 rest 9 条 + `kCoarseNccMin`/`kNccMin` + `compact_templates`，新增 rest 9 条模板门（proposal 3 + 长休止 verify `.85/.775/.873`（task-39 共享重标定，无 eighth 专属）+ short `.90/.66/.80`（task-29））、改 4 个 head 阈值、加 3 个 head proposal floor（B1 总 new/changed=16；相对 task-17 冻结基线 rules_total 445→449（+4 条））；`--build` 后 `check_calibration_registry --strict-evidence` PASS，`calibration_evidence.py --freeze` 预算定为 calibrated 2 / uncalibrated 363 / comment_only 17 / unmeasured 380 / owner_unassigned 379 / selection_unrecorded 379 / px_rules 0 / px_exemptions 18 / px_manifest_legacy 58 / rules_total_baseline 449（task-17 冻结时 rules_total 445）；证据分层：measured 2 / derived 67 / legacy 380（raw evidence：calibrated 2 / comment_only 31 / uncalibrated 416）。**未验证/风险**：16 条 B1 new/changed 全为 derivation、非 measured（短 `.90` 与长休止 `.775/.873` 为 C3 dev 分离观测，eighth margin .0026/.0021；其余 rest/head 仅源码注释 dev 观测）；`kSolidNccMin=.72`/`kHollowNccMin=.55` 仍 legacy；C3 core 65/66、full pre-fix 152/156（2 旧低 DPI + old_man 既有 + dpi-150×1.40 B1 回归；task-36/39 后 hanabi 34/36、P_extra 84 0 变化、目标 .9524/.90；full 全量 156 未重跑，已覆盖 135/156，余 da_shi 21 ungated 条件）、hard negatives、C1–C4 acquisition 尚未按 B1 建立；22 条绝对光度阈值仍 legacy；`derivation` 只校验存在/单位/owner/selection，不验证语义。px `--strict` 当前 73/73、legacy 58/58、RESULT PASS。
- **V ±2° raw-deskew-before-clean（task-82，2026-12-17 已落地）**：无新增/修改阈值或参数；
  复用 `kSolidRunMinPageFraction`（0.10×长边）、既有 strip luma<128/220、`ink_bounds` luma<210
  （clean 既有 legacy 机械裁边）、`kFallbackSkewThresholds`（215/205/190/170/150）、
  `max_deskew_deg`；新 `rotate_to_level_in_place` 只改画布/相位不参与判定；新增测试的
  “页顶墨迹 ≥ 基线 30%”仅为测试回归绊线（非生产判定阈值）。C4 registry 因注释样本引用
  （purify 27→28）与 constexpr 行号漂移需 root `--build` 重建；`check_px_thresholds --strict`
  当时 76/76、legacy 61/61；2026-12-18 去重后为 75/75、legacy 60/60；单位/px 清理后为 74/74、legacy 59/59。
- **2026-12-24 Guitar Pro 7 迁移后 C4 / 健康门**：registry 由 `tools/calibration_registry.py --build` 重建为 **494 条**（skeleton 136 + measure 136 + constexpr 222；calibrated 2 / comment_only 36 / uncalibrated 456），删除已删 writer 的旧 constexpr 豁免/文案；`check_format`、`check_layers --strict-submodules`、`check_config_defaults`、`check_spec_counts` 通过。上列 2026-12-22 及更早数字为当时快照。
- **2026-12-25 发布前健康门 7/7**：`tools/px_threshold_manifest.json` 增 1 条 `format_invariant`（`src/skeleton/system/marks/marks.cpp:40` tempo BPM 数值域 40–400，非图像阈值；74 条：legacy 58/58、mechanical 2、operational 13、invariant 1）；`MEASURE_DERIVED_SEEDS` 为 `kRestAltVerifyMinScore`/`kRestAltVerifyMinPrecision`（+ ratio 单位）与 `kBarlineStrokeMinWidthDeg`/`kBarlineStrokeMaxWidthDeg` 补 owner/selection_method/derivation，`--build` 重建后 `check_calibration_registry --strict-evidence` 通过（494 条；预算不再超出）。完整命令见 AGENTS §4。
- **2026-12-29 当前 C4 / px 快照（代码基线 `819a5362`）**：registry **492 条**（skeleton 136 + measure 138 + constexpr 218；status calibrated 2 / comment_evidence 37 / uncalibrated 453；准入 measured 2 / derived 113 / legacy 377、new_or_changed 3；decision 430 / pipeline_support 62）；`check_calibration_registry --strict-evidence` PASS（violations=0；证据预算 uncalibrated 360/361、comment_only 17/17、owner_unassigned 376/377、selection_unrecorded 376/377、px_rules 0/0、px_manifest_legacy 55/58）。`tools/px_threshold_manifest.json` **69 entries**（legacy 55/55、mechanical 1、operational 12、invariant 1；calibrated 0/uncalibrated 55），`check_px_thresholds --strict` PASS；C4 px 规则 0 + 豁免 17。上列 2026-12-24/25 及更早数字保留为历史快照；当前计数另见 [assessment.md](assessment.md) §2 与 `AGENTS.md` §1。
