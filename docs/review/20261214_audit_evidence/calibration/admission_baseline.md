# C4 证据准入基线（CAL-1，2026-12-17）

> **2026-12-19 更新**：原 CAL-1 快照（444 条 / uncalibrated 420 / px legacy 61）为历史基线。
> 经同语义 constexpr 去重、单位补齐（`unrecorded` 0）、机械/布局量移入豁免与 px 分类、以及
> 聚类/结构派生 wave 1、px 台账迁移 wave 2（15 条 px 支持常量移入机械像素/运营豁免）、wave 3
> （最后 1 条 decision px 改为纯头宽比例）、seam 行投影 wave 4（`kLinePixelFraction` → 整帧观测峰值
> 相对门 `kLineRowPeakFraction`，derived 1 条；`kContentBlankRun` → 一档观测线距前导空白 + 块内首空行）
> 后，`tools/calibration_evidence_manifest.json` 已经 `--freeze` 下调为 **413 条**（decision 352 /
> pipeline_support 61；calibrated 2 / comment_only 21 / uncalibrated 390；derived 1；411 缺 measured；
> `unrecorded` unit 0；px 规则 0 + 豁免 19；px legacy 59）。本文旧计数为 CAL-1
> 当时值；当前以 `docs/spec/calibration_registry.md` 与 manifest 为准。
>
> 机器可读：`tools/calibration_evidence_manifest.json`（冻结 444 条规则的 `rule_id/section/
> status/unit/default/owner/selection_method` 与只减不增 budgets）；准入门：
> `python tools/check_calibration_registry.py --strict-evidence`（ctest
> `health_calibration_registry` 使用）。迁移后：`python tools/calibration_evidence.py --freeze`
> 下调预算（拒绝任何上调；calibrated 回退也拒绝）。
>
> **与 C1 的关系（2026-12-17 起）**：C4 证据准入只看规则自身证据（`unit`/`measured` 分布或
> 显式 `derivation` + owner + selection_method + 按风险的网格/回归），**不依赖 C1、不要求
> holdout 纯度**。C1＝扩充测试集（真实单元/GP5 truth/覆盖），不设准入门、不阻塞任何事项；
> 缺什么证据/数据就补什么，工程可继续。旧 holdout 计划已归档
> `docs/archive/review/holdout_plan.md`，不再生效。

## 1. 当前分层（真实计数，不编造分布）

来源：`tools/calibration_registry.json`（C4 快照 `2026-12-17`，`caliber_version=c4.3-2026-12-17`）
与 `tools/calibration_evidence_manifest.json`；规则总数 **444**（skeleton 阈值 114 + measure 阈值
125 + constexpr 205；组级记录/83 条 constexpr 豁免不计入 444）。

| 维度 | 数值 |
|---|---|
| status | calibrated **2** / comment_evidence **22** / uncalibrated **420** |
| evidence.status | measured **2** / comment_only **22** / none **420** |
| owner | 已认领 **4** / `unassigned` **440** |
| selection_method | 已记录 **4** / `unrecorded` **440** |
| unit | deg 213 / deg^2 14 / ratio 113 / count 9 / score 31 / unrecorded 48 / px 16 |
| section | threshold 114 / measure 125 / constexpr 205 |
| px（只减不增） | registry unit=px 规则 **16**（15 uncalibrated + 1 comment_only）；constexpr px 豁免 **4**；`px_threshold_manifest.json` legacy **61**（60 legacy_threshold + 1 legacy_fixed_kernel；另 mechanical 2 + operational 13） |

已 calibrated（measured，有分布）仅 2 条：

- `cal.ce.purify.system.detect.band_spacing.kSpacingGapToleranceRatio`（ratio 0.05；owner px-policy；
  selection_method 记录相对 gap 聚类与 16006/16051 观测）
- `cal.ce.purify.video.frame_cleanup.kSolidRunMinPageFraction`（ratio 0.10；owner px-policy；
  selection_method 记录页长边比例推导与 V rotate×scale 观测）

这 2 条在基线里，default/unit 未变；**其余 442 条没有任何 measured 分布**，不得自称已标定。

## 2. `--strict-evidence` 准入规则（健康门 fail-closed）

1. **legacy 基线内、default/unit 未变的规则**：允许保持 uncalibrated/comment_only，按预算放行；
   仍须计入 `uncalibrated`/`comment_only`/`owner_unassigned`/`selection_unrecorded` 等只减不增预算。
2. **新增规则，或 default/unit 变更的规则**（对比基线指纹）必须二选一：
   - `measured`：`evidence.status=measured` + `distribution={p25, median, n_pos, n_neg}`
     （p25≤median，n_pos/n_neg **均 >0**）+ owner（非 unassigned）+ selection_method（非
     unrecorded）；改值还须 `evidence.applies_to_default == 当前 default`（防旧分布带过门）；
   - 几何推导：非空 `derivation` + unit ∈ {deg, deg^2, ratio, score, count} + owner +
     selection_method；**不接受 px/unrecorded**。
   `comment_only`/`uncalibrated` 不能作为新/改默认门。
3. **预算只减不增**：`calibrated` 不得低于基线（2）；`uncalibrated` ≤420、`comment_only` ≤22、
   `unmeasured` ≤442、`owner_unassigned` ≤440、`selection_unrecorded` ≤440、`px_rules` ≤16、
   `px_exemptions` ≤4、`px_manifest_legacy` ≤61。`derived`（有显式推导的新门）不计入 legacy
   `uncalibrated`/`comment_only`/`unmeasured` 预算；`measured` 计入 calibrated。
4. **px 只减不增**：当前 unit=px 规则 `rule_id` 集合、px 豁免 `rule_id` 集合必须是基线子集；
   新增 px 规则/豁免、legacy 清单超过 61 即 fail。
5. **防陈旧证据**：`calibration_registry.py --build` 在 default/unit 变化时自动丢弃旧
   `measured` 证据与 `derivation`（owner/selection_method 保留供责任人替补），避免旧分布/旧推导
   静默通过准入门。改阈值后必须重新测量或重新写推导。

非 strict 模式仍以 WARN 展示 442 条缺 measured 等；health 用 `--strict-evidence`，违规即 exit 1。

## 3. 迁移清单（按优先级；完整 444 条见 manifest `rules`）

| 优先级 | 桶 | 条数 | 动作 |
|---|---|---|---|
| P0 | calibrated | 2 | 保持 measured；改 default 前重新测量并写 `applies_to_default` |
| P1 | uncalibrated_px + comment_only_px | 15 + 1 | px legacy 只减不增：相对化到 deg/ratio 或删除；不得新增 px 决策门 |
| P2 | comment_only_relative | 19 | 补 measured 分布或几何推导 + owner + selection_method |
| P2 | comment_only_unrecorded_unit | 2 | 先定 unit（deg/ratio/…），再补 measured 或 derivation |
| P3 | uncalibrated_unrecorded_unit | 46 | 由源码/语义确定 unit；再补 derivation 或 measured；禁止用于新默认门 |
| P4 | uncalibrated_relative | 359 | 存量相对单位阈值：补 measured 分布或几何推导（改阈值前必须） |

### P1 — px legacy（16 条；先相对化，再补证据）

`uncalibrated_px`（15）：
`cal.ce.measure.audit.internal.kSoftLineBandPx`、`cal.ce.measure.staff.beam.band.kStaffLineEdgeTolPx`、
`cal.ce.measure.staff.cross_measure.kAdjacencyTolPx`、`cal.ce.measure.staff.cross_measure.kMaxLineShiftPx`、
`cal.ce.measure.staff.marks.geometry.kExpandPx`、`cal.ce.measure.tab.tab_slides.kEdgeBandPx`、
`cal.ce.measure.tab.tab_slides.kEdgeTouchPx`、`cal.ce.purify.config.kPBudgetPx`、
`cal.ce.purify.config.kVSBudgetPx`、`cal.ce.purify.page_finalize_internal.kMinLineThicknessPx`、
`cal.ce.purify.page_finalize_internal.kMinStaffSpacingPx`、
`cal.ce.purify.stitch.system.seam_dedupe.kRowDupClippedPhasePx`、
`cal.ce.purify.stitch.system.seam_dedupe.kRowNoiseSmoothHalfSpanPx`、
`cal.ce.skeleton.api.header_cut.kEdgeIgnorePx`、`cal.ce.skeleton.api.row_detect.kMinStaffSpacingPx`。

`comment_only_px`（1）：`cal.ce.purify.p_flow.kMinMeasurableStaffSpacingPx`。

px 豁免 4 条（机械/输出，只减不增）：`cal.ex.api.common.kLineRowPadPx`、
`cal.ex.purify.warnings.kMinPageSidePx`、`cal.ex.skeleton.api.measure_cell.kMaxCropPx`、
`cal.ex.skeleton.system.preprocess.kFlattenTilePx`。
`px_threshold_manifest.json` 的 legacy 61 条（owner/derivation/expiry=2027-06-30 由
`check_px_thresholds.py --strict` 校验）同步只减不增。

### P2 — 仅注释证据（22 条；需 measured 分布或几何推导 + owner + selection_method）

`comment_only_relative`（19）：
`cal.mt.staff_symbols.noteheads.off_staff_tol_deg`、`cal.mt.staff_symbols.beams.thickness_max_deg`、
`cal.mt.staff_symbols.connectors.max_point_step_deg`、`cal.ce.measure.staff.head.internal.kHalfHoleRatioMin`、
`cal.ce.measure.staff.head.internal.kSolidNccMin`、`cal.ce.measure.staff.head.internal.kHollowCoverageRescueMin`、
`cal.ce.measure.staff.head.internal.kWholeNoteGeometryMinCoverage`、
`cal.ce.measure.staff.marks.dot_scan.kMinDotHeadSizeRatio`、
`cal.ce.measure.staff.rest.rest_candidates.kLineResidueMaxHeightDeg`、
`cal.ce.measure.staff.symbols.flag_bays.kBayThicknessMinDeg`、
`cal.ce.measure.staff.symbols.flag_scan.kFlagMinAreaDeg2`、
`cal.ce.measure.staff.symbols.staff_symbols_extra.kHollowMinWidthDeg`、
`cal.ce.measure.staff.symbols.staff_symbols_extra.kRefineMinAreaDeg2`、
`cal.ce.measure.tab.tab_glyphs.kMuteOverDigitMarginMin`、`cal.ce.measure.tab.tab_slides.kHoughMinLengthRatio`、
`cal.ce.purify.video.music_roi.kLineRowFraction`、`cal.ce.skeleton.api.ui_barline.kUiBarlineMaxWidthDeg`、
`cal.ce.skeleton.system.printed.count_bar.kBarMinThicknessLineMultiple`、
`cal.ce.skeleton.system.printed.count_bar.kUnambiguousBarThicknessDeg`。

`comment_only_unrecorded_unit`（2）：`cal.ce.measure.staff.head.internal.kSolidRescueRingHorizontalWhiteMin`、
`cal.ce.purify.video.frame_cleanup.kMinNoiseSamplePixels`（先定单位）。

### P3 — unit 未记录（46 条；先定 unit 再补证据）

`cal.mt.staff_symbols.noteheads.compact_templates`、`cal.mt.staff_symbols.accidentals.precision_min`、
`cal.ce.common.review.canvas.kAabbPad`、`cal.ce.common.review.canvas.kAabbPad.occ2`、
`cal.ce.measure.staff.beam.scan.kPeak`、`cal.ce.measure.staff.beam.scan.kValley`、
`cal.ce.measure.staff.head.internal.kHollowShapeCircularityMin`、
`cal.ce.measure.staff.head.internal.kSolidInteriorInkMin`、
`cal.ce.measure.staff.head.internal.kSolidRescueRingWhiteMin`、
`cal.ce.measure.staff.head.internal.kHollowLargeRescueCentroidOffsetMax`、
`cal.ce.measure.staff.head.verify.kShift`、`cal.ce.measure.staff.rest.rest_candidates.kLineSnap`、
`cal.ce.measure.staff.rest.rest_decision.kTemplateOverlapBlockMin`、
`cal.ce.measure.tab.digits.band.kMinGraySpan`、`cal.ce.measure.tab.tab_slides.kMinGraySpan`、
`cal.ce.purify.deskew.estimate.kMinScoreGain`、`cal.ce.purify.mask.ui.kDarkGray`、
`cal.ce.purify.mask.ui.kUniformStd`、`cal.ce.purify.mask.ui.kUniformDarkMean`、
`cal.ce.purify.mask.ui.kColoredSpread`、`cal.ce.purify.mask.ui.kColoredMean`、
`cal.ce.purify.mask.ui.kEdgeDarkMean`、`cal.ce.purify.mask.ui.kScrollbarStd`、
`cal.ce.purify.mask.ui.kScrollbarColorDelta`、`cal.ce.purify.mask.ui.kOvermaskGuard`、
`cal.ce.purify.p_flow.kGeometryThresholds`、`cal.ce.purify.stitch.match.kBlankVariance`、
`cal.ce.purify.stitch.order.kMinReorderGain`、`cal.ce.purify.stitch.order.kDuplicateCandidate`、
`cal.ce.purify.stitch.row.row_geometry.kPartialBarlineMinMatch`、
`cal.ce.purify.stitch.system.merge.kMergePixelFloor`、
`cal.ce.purify.stitch.system.seam_projection.kDarkThreshold`、
`cal.ce.purify.stitch.system.seam_projection.kContentInkCut`、
`cal.ce.purify.stitch.system.seam_projection.kContentBlankRun`、
`cal.ce.purify.stitch.system.seam_projection.kLineClusterGap`、
`cal.ce.purify.system.detect.internal.kDarkThreshold`、
`cal.ce.purify.video.frame_cleanup.kMinChroma`、`cal.ce.purify.video.frame_cleanup.kMinBright`、
`cal.ce.purify.video.frame_cleanup.kStrongChroma`、`cal.ce.purify.warnings.kRescueSkewThresholds`、
`cal.ce.skeleton.api.ui_barline.kUiBarlineChromaMin`、
`cal.ce.skeleton.api.ui_barline.kUiBarlineLuminanceMax`、
`cal.ce.skeleton.api.ui_barline.kUiBarlineGlyphChromaMax`、
`cal.ce.skeleton.api.ui_barline.kUiBarlineGlyphLuminanceMax`、
`cal.ce.skeleton.api.ui_barline.kUiMaskBoundaryMin`、
`cal.ce.skeleton.system.printed.glyph.kTemplateBlurSigma`。

### P4 — 相对单位但未标定（359 条；按 section/module 分组）

- skeleton thresholds：114 条（`cal.th.*`，8 组；unit 全为 deg/deg²/ratio/score/count）
- measure 阈值：120 条（`cal.mt.*`；另 3 条 comment_only + 2 条 unit 未记录已列 P2/P3）
- constexpr：125 条 = measure 57 + purify 53 + skeleton 15
- 完整 `rule_id` 清单见 `tools/calibration_evidence_manifest.json` 的 `rules` 数组（按
  `check_calibration_registry.py` 的 `bucket_of` 规则可复算；`python tools/calibration_evidence.py`
  打印 bucket 计数与前 8 样例；`python tools/calibration_evidence.py --migration` 输出完整
  444 条 bucket→rule_id 清单，`--migration --json` 给机器可读映射）。

## 4. 未做 / 风险

- 未对 442 条 legacy 补任何分布/owner；migration 仅是清单，不冒充已标定。
- `derivation` 是字符串声明，checker 只能校验“有、单位相对、owner/selection 齐全”，不能验证
  数学/几何推导是否成立（需评审）；`measured` 分布也只校验形状/正负样本与锚定，不校验样本
  是否独立/是否来自未见来源（分布独立性由评审与后续 C1 测试集扩充覆盖；C1 是测试集扩充，
  不是准入门，不阻塞 C4 证据准入）。
- 预算只约束计数/集合，不能阻止“改一条 legacy 的 default + 写一句推导”的语义性放宽；
  改默认判定须按 threshold_policy §3 补齐该变更所需证据（unit/measured 或 derivation +
  owner/selection，按风险补网格/回归/新单元，如实标注未验证范围）；C1 仅扩充测试集，
  不是前置、不阻塞，也不能拿同一批 dev 回归通过冒充泛化。
- `px_threshold_manifest.json` 的 expiry/owner/derivation 仍由 `check_px_thresholds.py --strict`
  负责；本准入门只核对 legacy 数量（61）与 registry px 集合。
- 新增规则若带 `derivation` 会以 status=`uncalibrated` 出现在 registry，但准入统计归 `derived`；
  `status` 词表未新增 `derived`（避免破坏 C4 既有消费方与 `calibrated=measured` 语义）。
