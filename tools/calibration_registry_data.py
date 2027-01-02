"""calibration_registry.py 的纯数据表（无逻辑；供 tools/calibration_registry.py 导入并重导出）。

包含 constexpr 豁免类别/详情、流程支持模块前缀、单位覆盖、分类常量与 measure 推导种子；
修改本文件等同于修改 registry 生成口径，需重跑 `python tools/calibration_registry.py --build`。
"""
from __future__ import annotations

FORMAT_INVARIANT_NAMES = frozenset(
    {
        "kPi", "kTicksPerQuarter", "kDefaultTimeBeats", "kDefaultTimeBeatType",
        "kStaffLineCount", "kCompleteStaffLines", "kCompleteTabStrings",
        "kRowCompleteStaffLines", "kRowMinTabLines",
        "kPrintedMaxDigits",
        "kCountMaxDigits", "kExitCodeOk", "kExitCodeRuntime", "kExitCodeWriteOrTool",
        "kExitCodeBadArguments", "kEventSchemaVersion", "kNeighborX", "kNeighborY",
        "kRepeatDotRows", "kMaxGlyphsPerBlock", "kWidth", "kHeight",
        "kGlyphCanvasWidth", "kGlyphCanvasHeight",
        "kMinStaffLines", "kMinTabLines", "kMaxMissingStaffLines", "kTabLineGapToDeg",
        "kMaxSingleStaffBlockLines",
        "kDegRoundScale",
        "kTemplateBlurSigma",
        "kDivisions", "kDefaultVoiceStride",
    }
)
OPERATIONAL_LIMIT_NAMES = frozenset(
    {
        "kAnalysisMaxSide", "kMaxOverlapBands", "kCoarseStep",
        "kMidStep", "kFineStep", "kFrameLabelX", "kFrameLabelY", "kFrameLabelWidth",
        "kFrameLabelHeight", "kMaxMaskRegions", "kMaxSourceIdLabel", "kRowLineThickness",
        "kFullMatrixLimit", "kOrderWindow", "kOrderSampleWidth", "kMaxCoarsePeaks",
        "kMaxCropPx", "kMaxGraphDistance", "kMaxRefineRows", "kSampleWidth",
        "kMaxVerifyCandidates", "kMaxRowShift", "kRowSampleCols", "kSegmentRows",
        "kNumberStripRows", "kMaxRows", "kMaxTokens", "kSuffixMaxChars",
        "kLowResolutionPixels", "kMaxBackfilledCount", "kPageLabelWidth",
        "kFlattenTilePx", "kFlattenMinSpread", "kFlattenTargetPaper", "kFlattenMinPaper",
        "kSamples", "kReviewPageHeightRatio", "kMinPageSidePx",
        "kAabbPad", "kShift",
        "kLabelPadX", "kLabelPadY", "kLabelUnderline", "kLabelMinGap", "kLabelThickness",
        "kLabelScaleFactor",
        "kSoftLineBandPx", "kPBudgetPx", "kVSBudgetPx", "kMinMeasurableStaffSpacingPx",
        "kMaxMeasuresShown", "kSystemFrameContextDeg",
    }
)
MECHANICAL_PIXEL_NAMES = frozenset(
    {
        "kAdjacencyTolPx", "kExpandPx", "kEdgeBandPx",
        "kEdgeTouchPx", "kRowDupClippedPhasePx", "kRowNoiseSmoothHalfSpanPx", "kEdgeIgnorePx",
    }
)
SENTINEL_OR_GUARD_NAMES = frozenset(
    {"kNoEvidence", "kInf", "kFlatVariance", "kZeroAngleDeg", "kNoKind"}
)
EXEMPT_DETAILS = {
    "kPi": "圆周率常量（数学常量）",
    "kTicksPerQuarter": "内部 measure truth 每四分音符 960 ticks（固定分辨率，非校准阈值）",
    "kMinStaffLines": "最小可识别 staff 线数 = 5−2（格式派生，非校准阈值）",
    "kMinTabLines": "最小可识别 TAB 弦数 = 4−1（格式派生，非校准阈值）",
    "kMaxMissingStaffLines": "缺失带最多 2 根 staff 线 = 5−3（格式派生，非校准阈值）",
    "kMaxSingleStaffBlockLines": "单 staff 块行数上限 = kStaffLineCount + 1（格式派生容差，非校准阈值）",
    "kTabLineGapToDeg": "TAB 弦距→staff 线距的固定换算系数 1.5（格式关系，非校准阈值）",
    "kDegRoundScale": "deg 保留 1 位小数的量化尺度 10（输出精度，非判定阈值）",
    "kDivisions": "MusicXML divisions=960（每四分音符 tick 数；格式常量）",
    "kDefaultVoiceStride": "MusicXML 每 staff 预留的 voice 编号步长 4（格式布局常量）",
    "kMaxMeasuresShown": "GP7 key 冲突 warning 最多列出的小节数 6（仅错误消息省略号阈值）",
    "kSystemFrameContextDeg": "系统条为 skeleton 读取 header/局部上下文保留的 3deg 余量（非判定阈值）",
    "kDefaultTimeBeats": "默认拍号 4/4 的分子（格式默认）",
    "kDefaultTimeBeatType": "默认拍号 4/4 的分母（格式默认）",
    "kStaffLineCount": "五线谱固定 5 条谱线（格式不变量）",
    "kCompleteStaffLines": "完整 staff 行 5 线（格式不变量）",
    "kCompleteTabStrings": "完整 TAB 行 4 弦（格式不变量）",
    "kRowCompleteStaffLines": "行配对假设的 staff 线数 5（格式不变量）",
    "kRowMinTabLines": "行配对假设的 TAB 最少 3 弦（格式不变量）",
    "kPrintedMaxDigits": "印刷小节号最多 4 位（格式限制）",
    "kCountMaxDigits": "多小节休止计数最多 2 位（格式限制）",
    "kExitCodeOk": "CLI 退出码契约",
    "kExitCodeRuntime": "CLI 退出码契约",
    "kExitCodeWriteOrTool": "CLI 退出码契约",
    "kExitCodeBadArguments": "CLI 退出码契约",
    "kEventSchemaVersion": "事件 schema 版本契约",
    "kNeighborX": "8 邻域 x 偏移表（算法定义）",
    "kNeighborY": "8 邻域 y 偏移表（算法定义）",
    "kRepeatDotRows": "反复圆点所在行位 {1.5, 2.5}deg（记谱格式）",
    "kMaxGlyphsPerBlock": "TAB 数字块最多 2 字形（记谱表示上限）",
    "kWidth": "16×24 字形画布宽（表示格式）",
    "kHeight": "16×24 字形画布高（表示格式）",
    "kGlyphCanvasWidth": "16×24 字形画布宽（GlyphCanvas::kWidth 的别名，表示格式）",
    "kGlyphCanvasHeight": "16×24 字形画布高（GlyphCanvas::kHeight 的别名，表示格式）",
    "kAnalysisMaxSide": "分析用降采样长边上限（性能限制）",
    "kMaxOverlapBands": "拼接重叠带上限（性能限制）",
    "kCoarseStep": "deskew 粗搜索步长（搜索参数，非判定阈值）",
    "kMidStep": "deskew 中搜索步长（搜索参数，非判定阈值）",
    "kFineStep": "deskew 细搜索步长（搜索参数，非判定阈值）",
    "kFrameLabelX": "evidence dump 帧标签布局",
    "kFrameLabelY": "evidence dump 帧标签布局",
    "kFrameLabelWidth": "evidence dump 帧标签布局",
    "kFrameLabelHeight": "evidence dump 帧标签布局",
    "kMaxMaskRegions": "evidence dump mask 区域上限（输出限制）",
    "kMaxSourceIdLabel": "evidence dump 标签长度上限（输出限制）",
    "kRowLineThickness": "evidence dump 行线宽（输出布局）",
    "kFullMatrixLimit": "页序全矩阵比较的页数上限（性能限制）",
    "kOrderWindow": "页序邻域窗口（性能限制）",
    "kOrderSampleWidth": "页序比较采样宽（采样/性能）",
    "kMaxCoarsePeaks": "符头粗筛候选峰值上限（性能限制）",
    "kMaxCropPx": "裁片尺寸上限（保护限制）",
    "kMaxGraphDistance": "overlap graph 搜索距离上限（搜索参数）",
    "kMaxRefineRows": "拼接精修半径（搜索范围）",
    "kSampleWidth": "拼接匹配采样宽（采样/性能）",
    "kMaxVerifyCandidates": "页序校验候选数上限（性能限制）",
    "kMaxRowShift": "去重行移搜索上限（搜索范围）",
    "kRowSampleCols": "行去重采样列数（采样/性能）",
    "kSegmentRows": "行去重分段行数（采样/性能）",
    "kNumberStripRows": "号条采样行数（采样/性能）",
    "kMaxRows": "recognition 行布局上限（输入契约）",
    "kMaxTokens": "识别请求 max tokens（运行限制）",
    "kSuffixMaxChars": "识别请求后缀字符上限（运行限制）",
    "kLowResolutionPixels": "低分辨率缩略图判定像素数（运行限制）",
    "kMaxBackfilledCount": "印刷号回填数量上限（保护限制）",
    "kPageLabelWidth": "页标签编号宽度（输出布局）",
    "kFlattenTilePx": "预平铺 tile 尺寸（性能参数）",
    "kFlattenMinSpread": "预平铺最小灰度跨度（性能/保护参数）",
    "kFlattenTargetPaper": "预平铺目标纸白灰度（性能参数）",
    "kFlattenMinPaper": "预平铺纸白灰度下限（性能参数）",
    "kSamples": "粗条测厚均匀采样数（测量协议，不是判定阈值）",
    "kReviewPageHeightRatio": "review 输出页高比例（输出布局，不参与判定）",
    "kMinPageSidePx": "输入页边长合法性下限（流程保护，不是检测阈值）",
    "kAabbPad": "review 画布 AABB ROI 外扩 2px（输出布局/抗锯齿 padding，不参与判定）",
    "kLabelPadX": "review 标签背景水平内边距 3px（输出布局，不参与判定）",
    "kLabelPadY": "review 标签背景垂直内边距 2px（输出布局，不参与判定）",
    "kLabelUnderline": "review 标签底边对象色下划线厚度 2px（输出布局，不参与判定）",
    "kLabelMinGap": "review 标签与 bbox 的最小间距 4px（输出布局，不参与判定）",
    "kLabelThickness": "review 标签文字线宽 1（输出布局，不参与判定）",
    "kLabelScaleFactor": "review 标签字号相对页面短边尺度的 0.9 系数（输出布局，不参与判定）",
    "kShift": "WZNCC 局部对齐搜索半径 ±2px（模板匹配机械搜索窗）",
    "kTemplateBlurSigma": "字形模板归一化固定高斯 σ=0.8（模板表示参数，不参与样本判定）",
    "kSoftLineBandPx": "audit 软带半径 2px（仅残差审计降权，非判定阈值）",
    "kPBudgetPx": "P 页输入尺寸预算（降采样/内存保护）",
    "kVSBudgetPx": "V/S 页输入尺寸预算（降采样/内存保护）",
    "kMinMeasurableStaffSpacingPx": "可测性 guard：线距过小直接 abort，非音符判定",
    "kAdjacencyTolPx": "相邻格边界 ±2px 坐标重叠/间隙容差（机械边界）",
    "kExpandPx": "几何检查 ROI 外扩 1px 抗锯齿 padding（机械量）",
    "kEdgeBandPx": "TAB 滑线贴边边界带 ±2px（吸收抗锯齿/取整误差）",
    "kEdgeTouchPx": "TAB 滑线 Hough 端点贴边容差 ±2px（端点取整）",
    "kRowDupClippedPhasePx": "行去重裁剪相位搜索 3px（拼接相位对齐机械量）",
    "kRowNoiseSmoothHalfSpanPx": "行样本 5×5 平滑核半宽（噪声降方差；legacy_fixed_kernel）",
    "kEdgeIgnorePx": "页边小节线宽度机械余量 5px（避免把小节线当行内容）",
    "kNoEvidence": "证据下标哨兵值",
    "kInf": "页序匹配代价哨兵值（无穷大）",
    "kFlatVariance": "数值保护 epsilon（方差≈0 判平）",
    "kZeroAngleDeg": "数值保护 epsilon（角度≈0 不旋转）",
    "kNoKind": "T22 accidental 候选 kind 哨兵 = kAccidentalCandidateKinds.size()（派生计数，非校准阈值）",
}

# 流程支持（非乐谱判定）常量：仍登记/进证据预算以便追踪，但不冒充决策阈值。
# 按模块前缀匹配（同一常量名可能跨模块语义不同，不能按名字豁免）。
PIPELINE_SUPPORT_MODULE_PREFIXES = {
    "purify.mask.ui": "UI 蒙层/滚动条掩码启发式（预处理 UI 区域，不判定乐谱符号）",
    "purify.stitch": "跨帧拼接/去重/配对的版面支持（不判定乐谱符号）",
    "skeleton.api.ui_barline": "UI 细竖线识别与剔除（不判定乐谱小节线本身）",
    "common.review.canvas": "review 画布 AABB padding（仅审核图渲染布局）",
    "common.review.internal": "review 低置信虚线样式阈值（仅审核图视觉提示，不参与识别/判分）",
}
# 无后缀/命名无法自动推断的 constexpr：逐项按源码语义定单位（不按数值猜）。
CONSTEXPR_UNIT_OVERRIDES = {
    "kDarkGray": "luma8",
    "kUniformStd": "luma8",
    "kUniformDarkMean": "luma8",
    "kColoredSpread": "chroma8",
    "kColoredMean": "luma8",
    "kEdgeDarkMean": "luma8",
    "kScrollbarStd": "luma8",
    "kScrollbarColorDelta": "chroma8",
    "kOvermaskGuard": "ratio",
    "kGeometryThresholds": "luma8",
    "kFallbackSkewThresholds": "luma8",
    "kBlankVariance": "luma8^2",
    "kMinReorderGain": "score",
    "kDuplicateCandidate": "ratio",
    "kPartialBarlineMinMatch": "score",
    "kMergePixelFloor": "score",
    "kDarkThreshold": "luma8",
    "kContentInkCut": "luma8",
    "kContentBlankRun": "count",
    "kMinChroma": "chroma8",
    "kMinBright": "luma8",
    "kStrongChroma": "chroma8",
    "kMinNoiseSamplePixels": "count",
    "kUiBarlineChromaMin": "chroma8",
    "kUiBarlineLuminanceMax": "luma8",
    "kUiBarlineGlyphChromaMax": "chroma8",
    "kUiBarlineGlyphLuminanceMax": "luma8",
    "kUiMaskBoundaryMin": "ratio",
    "kMinGraySpan": "luma8",
    "kPeak": "score",
    "kValley": "score",
    "kHollowShapeCircularityMin": "ratio",
    "kSolidInteriorInkMin": "ratio",
    "kSolidCheckRingWhiteMin": "ratio",
    "kSolidCheckRingHorizontalWhiteMin": "ratio",
    "kSolidCheckRingOverlapSideWhiteMin": "ratio",
    "kLineSnap": "deg",
    "kTemplateOverlapBlockMin": "ratio",
    "kMinScoreGain": "ratio",
    "kLedgerMaxSpaces": "count",
    "kMinComponentArea": "count",
    "kAccidentalProposalMinPrecision": "ratio",
    "kAccidentalVerifyMinPrecision": "ratio",
    "kRestAltVerifyMinPrecision": "ratio",
    "kReviewLowConfidenceThreshold": "score",
}
CLASSIFICATION_DECISION = "decision"
CLASSIFICATION_PIPELINE_SUPPORT = "pipeline_support"


# 新增 measure 参数的几何推导种子（不编造 measured 分布；--build 写入后由准入检查验证）。
MEASURE_DERIVED_SEEDS: dict[str, dict[str, str]] = {
    # 2027-01-02 cut_your_rings_stitched：实心符头内部墨救援的 raw 下限 + 二音重叠侧白放宽。
    "cal.ce.measure.staff.head.internal.kSolidCheckNccMin": {
        "owner": "measure.staff.head",
        "selection_method": "stitched_head_trace_2027_01_02",
        "derivation": (
            "cut_your_rings_stitched target-row head trace: real filled heads on a line/with "
            "stem overlap rejected at raw .560-.573 / interior .877-.978 (m40/m46/m48 and "
            "duplicate placements), while false proposals (beams/ledger) have interior "
            ".61-.69. 0.55 sits below the lowest observed real raw floor (.560) and above the "
            "solid proposal floor .53; interior>=.85 + shape/ring gates still reject beam "
            "fragments. Derived from stitched trace, not independently measured."
        ),
    },
    "cal.ce.measure.staff.head.internal.kSolidCheckRingOverlapSideWhiteMin": {
        "owner": "measure.staff.head",
        "selection_method": "stitched_head_trace_2027_01_02",
        "derivation": (
            "Two-note overlap (same-column adjacent accepted head) relaxes only the "
            "solid_extended horizontal side-white gate: dyad candidates failing it have "
            "sideMax .613-.667 at interior .986-.997 (stitched cell 23 upper head); the "
            "beam-end false candidate has sideMax .67 but is not adjacent to an accepted "
            "head. 0.50 sits below observed dyad sideMax and above the beam-end sideMin .52; "
            "sandwiched chord_member still exempts the side gate entirely. Derived from "
            "stitched trace + yuai M44 beam-end audit, not independently measured."
        ),
    },
    # review 低置信虚线阈值：仅审核图视觉提示，不参与识别/评分/写出判定。
    "cal.ce.common.review.internal.kReviewLowConfidenceThreshold": {
        "owner": "common.review.internal",
        "selection_method": "visual_only_below_dev_accepted_confidence_minima",
        "derivation": (
            "Review visual-only low-confidence threshold 0.60: dev dumps across "
            "kletka/hanabi/plan_b/old_man_and_sea show accepted confidence minima rest/stem "
            "0.80, head 0.854, accidental 0.871, tab_digit >0.90 (rests median .887, heads "
            ".935); 0.60 lies below all accepted floors and above the 0.5 signature-known "
            "midpoint, so only abnormal/fallback scores get the yellow dashed box. Annotation "
            "style only; never used for recognition, scoring, or pruning."
        ),
    },
    # 2026-12-23 T14/T20/T22/T02：derived 种子（非 measured 分布；T24 重建/准入用）。
    # T14 行归属系数来自 T14E 6 页人工审计原型（不是独立 measured）；C++ 仅移植。
    # 2027-01-02 cut_your_rings_stitched：小节框宽下限（旧 0.15deg≈3px 放进了页缘/大括号伪框）。
    "cal.th.split.min_measure_width_deg": {
        "owner": "skeleton.measure_split",
        "selection_method": "corpus_measure_width_distribution_2027_01_02",
        "derivation": (
            "35-unit class-hint sweep 4,476 detected measure boxes: 18 truth-bearing units "
            "have 0 boxes <5deg; smallest real measure 6.43deg (plan_b), then 7.23 "
            "(go_go_maniac), 7.89 (tenshi); 15deg would drop 171 truth-bearing and 529/4,476 "
            "boxes overall. Sub-5deg boxes are 13, all artifacts: 3px page-edge/brace slivers "
            "(<0.2deg), 8va/rehearsal splits 2.1-4.1deg. 5deg sits 1.43deg below the smallest "
            "truth-bearing measure and leaves every truth unit unchanged."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kTouchBandDeg": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "t14e_audited_ownership_prototype_ported",
        "derivation": (
            "T14E O prototype staff-anchored rule: detached low/high notehead/rest/stem "
            "fragments attach to adjacent row when ink edge is within 0.45deg of the row "
            "band; audited on 6 real pages (63 rows / 493,258 own px) with 48 manual "
            "overrides; C++ port. Derived from audit, not independently measured."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kNearSideDeg": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "t14e_audited_ownership_prototype_ported",
        "derivation": (
            "T14E O fallback: unanchored gap ink within 0.80deg of the nearer row goes to "
            "that row (only when not text/articulation/arc); T14E audit rules ported to C++. "
            "Derived, not measured."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kLedgerResidualDeg": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "t14e_audited_ownership_prototype_ported",
        "derivation": (
            "T14E ledger-line residual: a short horizontal run at k=1..6 staff spaces from "
            "the row band is a ledger when |delta-k*deg|/deg <= 0.16; audited prototype rule "
            "ported to C++; derived, not measured."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kLedgerMaxSpaces": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "t14e_audited_ownership_prototype_ported",
        "derivation": (
            "T14E ledger search range k=1..6 staff spaces above/below the row band; audited "
            "prototype rule ported to C++; derived, not measured."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kLineBandDeg": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "geometric_line_halfwidth_plus_antialias",
        "derivation": (
            "Staff/TAB line band half-width 0.16deg: line thickness ~0.09deg + anti-alias "
            "margin, only used to find long horizontal line runs to mask; not a music "
            "decision gate and not a px constant."
        ),
    },
    "cal.ce.purify.crop.row_ownership.kMinComponentArea": {
        "owner": "purify.crop.row_ownership",
        "selection_method": "mechanical_connectivity_noise_floor",
        "derivation": (
            "Connected-component noise floor: components with area <3 px are discarded as "
            "speckle/anti-alias residue; mechanical connectivity quantity (unit=count, not "
            "a score/curve decision); T14E prototype area>=3 ported to C++."
        ),
    },
    # T20 treble clef（T20 报告 §2.3/§6；T01 合成集推导，真实页未 measured）
    "cal.th.header.clef_max_height_deg": {
        "owner": "skeleton.meta",
        "selection_method": "t01_gclef_extent_plus_hello_treble8_band",
        "derivation": (
            "T01 BLSME gClef max prototype height 7.198deg x raster/AA/scale envelope 1.09 "
            "= 7.85 -> 8.0deg; 8.0 now only sizes the treble search band half-height "
            "(mid +/- (8.0/2 + band_pad)deg), NOT a candidate height cap (removed in CP8 "
            "follow-up). Hello page01 treble-8 cluster 2.70x8.27deg (octave 8 + tail) fits "
            "in the band; candidate height is bounded only by the lower gate plus width/"
            "shape/score. T20 report; Hello page01 measured."
        ),
    },
    "cal.th.header.clef_match_accept": {
        "owner": "skeleton.meta",
        "selection_method": "t01_soft_ncc_plus_hello_treble8_candidates",
        "derivation": (
            "T01 synthetic T02 soft-NCC LOO mild positive min .716, stress min .429, negative "
            "max -.034. Clefs are only treble/bass; Hello page01 real candidates: true treble "
            ".934-.946, treble with octave-8 .427, geometry-valid non-clef candidates "
            ".038-.166 (max .166). Accept 0.40 = .427-.027, still well above false max .166 "
            "and above T01 negative max; 8.27deg treble-8 accepted. T20/T24 derivation relaxed "
            "from .65 on 2026-12-24 CP8 follow-up."
        ),
    },
    "cal.th.header.clef_match_min_margin": {
        "owner": "skeleton.meta",
        "selection_method": "t01_soft_ncc_plus_hello_treble8_candidates",
        "derivation": (
            "T01 synthetic soft-NCC mild positive margin min .763/.789, stress .383/.423. "
            "Hello page01 real: true treble margin .934-.946, treble-8 .350, geometry-valid "
            "non-clef candidates <=.166. Margin 0.30 = .350-.050 and remains above false "
            "max .166; relaxed from .45 on 2026-12-24 CP8 follow-up (clefs only two kinds)."
        ),
    },
    # T21 key BLSME/T02 binary F1 新门（T01 clef_acc_validation acc 组 900 样本；非 measured）
    "cal.th.header.key_match_accept": {
        "owner": "skeleton.meta",
        "selection_method": "t01_synthetic_binary_f1_envelope",
        "derivation": (
            "T01 clef_acc_validation acc group (sharp/flat/natural, 900 samples) scored with "
            "T02 binary F1 (1px tolerance): LOO mild own min .874 (closed .932), clean 75/75, "
            "mild 600/600 both banks, moderate 748/750, stress 82-84/150; .80 = LOO mild min "
            "- .074 for staff-line-masked real-page raster, above stress p5 .356. Real-page "
            "dev regression only: flats .979-1.000 vs content stems .437-.503. T21 handoff."
        ),
    },
    "cal.th.header.key_match_min_margin": {
        "owner": "skeleton.meta",
        "selection_method": "t01_synthetic_binary_f1_envelope",
        "derivation": (
            "T01 acc LOO mild top-vs-next-kind margin min .031 (closed .061); 0.03 keeps all "
            "mild; stress margin p5 is negative so the score gate does the rejection. "
            "T21 handoff."
        ),
    },
    "cal.th.header.key_match_min_width_deg": {
        "owner": "skeleton.meta",
        "selection_method": "t01_synthetic_acc_width_envelope",
        "derivation": (
            "T01 acc prototype widths natural 0.668 / flat 0.865 / sharp 0.984deg; T01 "
            "validation render scales 0.70-1.50 -> min rendered width 0.668 x 0.70 = "
            "0.468deg; gate 0.45 = floor below that. Excludes narrow single stems "
            "0.21-0.35deg because T02 binary F1 on 4-5px solid bars falsely matches "
            "sharp/flat; real-page key flats measured 0.92-0.97deg "
            "(p12/tenshi/night_dancer, dev-only). Gate only in template classifier; "
            "key_run_min_width_deg stays 0.2."
        ),
    },
    "cal.ce.skeleton.api.finalize.kKnownGlyphMinConfidence": {
        "owner": "skeleton.api",
        "selection_method": "signature_confidence_semantics",
        "derivation": (
            "T21 SignatureGlyph confidence contract: 1.0 = read/known (including natural-"
            "cancel fifths=0 kKey changes), 0.4 = geometry hit but uncertain; 0.5 = midpoint "
            "semantic discriminator that only decides whether a change glyph enters "
            "effective meta; not a sample-tuned detection threshold and not measured."
        ),
    },
    # T02：kResponseMargin 从 measure.staff.rest.rest_template_match 迁到
    # common.glyph_match.binary_f1（值/行为不变；只作 SIMD 预筛余量，最终 hit 用精确 score）。
    "cal.ce.common.glyph_match.binary_f1.kResponseMargin": {
        "owner": "common.glyph_match",
        "selection_method": "relative_numeric_response_margin_preserved",
        "derivation": (
            "Preserved old 1e-4: response map is a SIMD integer-sum approximation differing "
            "from exact accumulation only by float error; margin only prefilters impossible "
            "x, final hit is recomputed with exact score_at. No threshold/behavior change "
            "from the T02 move (T22 report §5)."
        ),
    },
    # T22 accidental BLSME 新门（T01 clef_acc_validation 合成推导；非 measured）
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinCoverage": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_moderate_proposal_envelope",
        "derivation": (
            "T01 clef_acc_validation proposal-only (prototype 0): closed moderate positive "
            "min coverage .660 (flat) - .06 = 0.60; synthetic 5 fonts x 5 scales, not real "
            "pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinPrecision": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_moderate_proposal_envelope",
        "derivation": (
            "T01 clef_acc_validation proposal-only: closed moderate positive min precision "
            ".734 (natural) - .084 = 0.65; synthetic, not real pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalProposalMinScore": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_moderate_proposal_envelope",
        "derivation": (
            "T01 clef_acc_validation proposal-only: closed moderate positive min F1 .714 "
            "(natural) - .034 = 0.68; synthetic, not real pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinCoverage": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_loomean_verify_envelope",
        "derivation": (
            "T01 clef_acc_validation verify (all prototypes max, then top): LOO mild "
            "positive min coverage .811 (flat) - .011 = 0.80; synthetic, not real pages; "
            "T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinPrecision": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_loomean_verify_envelope",
        "derivation": (
            "T01 clef_acc_validation verify: LOO mild positive min precision .858 "
            "(natural) - .058 = 0.80; synthetic, not real pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinScore": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_loomean_verify_envelope",
        "derivation": (
            "T01 clef_acc_validation verify: LOO mild positive min F1 .874 (flat) - .024 "
            "= 0.85; synthetic, not real pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalVerifyMinMargin": {
        "owner": "measure.staff.marks",
        "selection_method": "t01_synthetic_loomean_verify_envelope",
        "derivation": (
            "T01 clef_acc_validation verify: LOO mild positive min top-vs-second-kind "
            "margin .031 (natural) - .006 = 0.025; synthetic, not real pages; T22 report §2."
        ),
    },
    "cal.ce.measure.staff.marks.accidental_scan.kAccidentalRestOutscoreMargin": {
        "owner": "measure.staff.marks",
        "selection_method": "legacy_rest_guard_preserved",
        "derivation": (
            "Kept old flat-vs-eighth-rest recheck margin 0.02 (value/behavior unchanged): "
            "T01 synthetic hard-negative flat F1 .368-.525 vs positive .940-1.0; rest "
            "recheck is a shape guard; T22 report §2."
        ),
    },
    # 2026-12-21 slide/slur/tie：角度 10–75° 为计划硬约束；长弧/长滑线的跨度、高度、
    # 端点纵向容差与 pair 最小长度按 v4 stress / V tenshi / P night 实测几何推导（非 px）。
    "cal.mt.staff_symbols.slides.min_angle_deg": {
        "owner": "measure.staff.marks",
        "selection_method": "plan_constraint_plus_boundary_unit_test",
        "derivation": (
            "plan §0.1 hard constraint unifies staff/TAB slide angle 10–75deg (old 20deg "
            "lower bound); shallow line-like ink is separated from shallow arcs by the "
            "linear-residual gate (p90 <= max_residual_deg), not by a larger angle floor. "
            "Unit boundary tests pin 10.6deg accepted, 9.2deg/76deg rejected; real slashes "
            "in v4/tenshi are steeper, so 10deg is a lower bound not a measured median. "
            "Risk: 10–20deg adds shallow straw candidates; residual gates reject "
            "arc caps (v4 bar25 p90=3.6px > 2.88px)."
        ),
    },
    "cal.mt.measure_thresholds.tab_slides.min_angle_deg": {
        "owner": "measure.tab.slides",
        "selection_method": "plan_constraint_plus_boundary_unit_test",
        "derivation": (
            "plan §0.1 hard constraint: TAB slide min_angle 20→10deg to detect shallow "
            "single-side slashes; night bar51/bar11 between-digit 3—6 lines measure ~11deg "
            "and are rejected by ink-continuation/other-side-digit validation (both sides "
            "have digits), not by angle; 9deg/76deg rejected by boundary test."
        ),
    },
    "cal.mt.staff_symbols.connectors.max_span_deg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_arc_span_v4_bar_width_bound",
        "derivation": (
            "v4 stress measured GP8 arcs: legato run arcs span 13.8deg (4 heads), whole-bar "
            "slurs span ~28deg (8 notes); old 8deg cap only allowed clipped fragments. 40deg "
            "is above one v4 bar width (~35deg) and still bounded by endpoint-touch + "
            "bow/thickness/step/complete-ink gates."
        ),
    },
    "cal.mt.staff_symbols.connectors.max_height_deg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_arc_height_v4",
        "derivation": (
            "v4 stress measured arc bbox height: legato run arcs ~4.4deg (77px at deg~23.5), "
            "whole-bar slurs ~5–6deg; 6.0deg admits them (old 2.2deg rejected real arcs) "
            "while height*1.2<=width, bow, thickness, trajectory-step and endpoint gates "
            "keep tall blobs/plain diagonals out."
        ),
    },
    "cal.mt.staff_symbols.connectors.head_y_tol_deg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_endpoint_offset_v4",
        "derivation": (
            "GP8 draws long slurs/legato arcs above stems/beams; v4 bar25 arc endpoint sits "
            "~5.7deg above the head center (old 3deg rejected the whole arc). 6.0deg covers "
            "the measured max; horizontal center/edge tolerance still pins the endpoint to "
            "the same head column."
        ),
    },
    "cal.mt.staff_symbols.slides.pair_min_length_deg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_pair_slide_length_distribution_v4_tenshi",
        "derivation": (
            "measured real pair slides: v4 clean 1.9–2.2deg, tenshi V cell98 2.5deg; "
            "false arc-tail/accidental fragments accepted at 10–20deg measured 1.05–1.3deg; "
            "1.5deg separates them. Slash fragments truncated by a detected accidental box "
            "(gap<=0.5deg) are exempt; single-sided slides keep min_length_deg=0.45."
        ),
    },
    "cal.ce.measure.staff.marks.slide_scan.kPairFaceGapDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_pair_endpoint_gap_v4_night",
        "derivation": (
            "true pair slide endpoints sit 0–0.7deg from the facing head-box edges in "
            "v4/night; v4 bar11's slash truncated by a detected sharp leaves a 1.33deg gap; "
            "false fragments touching only one head have >=2.7deg gaps. 2.0deg separates."
        ),
    },
    "cal.ce.measure.staff.marks.slide_scan.kAccidentalGapDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_bar23_truncated_slash_gap",
        "derivation": (
            "v4 bar23 natural box [344,93,16,64] truncates the 4→5 slide leaving a 10x32 "
            "fragment ending 3px from the accidental (0.13deg); a 0.5deg adjacency band "
            "exempts only accidental-truncated short fragments from pair_min_length_deg."
        ),
    },
    "cal.ce.measure.staff.marks.slide_scan.kSlideResidualPercentileRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_residual_percentile_separation_v4",
        "derivation": (
            "v4 deg~24 fit residuals: straight slashes / sharp-truncated fragments have "
            "p90 1.8–2.1px (a 1-2px end spur makes max 5-6px), while shallow arc caps "
            "(90x22, 14deg-looking) have p90 3.6px; 0.90 percentile keeps max_residual_deg "
            "(2.88px) as the gate without spur false rejects."
        ),
    },
    "cal.ce.measure.staff.marks.slide_scan.kSingleExtendDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_single_slide_extension_v4",
        "derivation": (
            "genuine v4 single-sided slides extend <=3px beyond the detected component "
            "(0.13deg); old 4deg walk turned 10px arc-tip fragments into 60–160px false "
            "slashes. 1.0deg bounds endpoint gap closing without walking along arcs."
        ),
    },
    "cal.ce.measure.staff.marks.slide_fusion.kSameInkOverlapRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_slide_arc_box_separation",
        "derivation": (
            "v4/tenshi true slide boxes overlap the arc bbox by <=0.15 (rect intersection / "
            "min area); a slide misdetected on arc ink shares the same box (ratio 1.0); "
            "0.6 separates same-ink from distinct-ink pairs."
        ),
    },
    "cal.ce.measure.staff.marks.slide_fusion.kSameInkToleranceDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_arc_tail_fragment_distance_v4",
        "derivation": (
            "v4 bar25/26 arc-tail fragments misdetected as single slides have endpoints "
            "3.6–5.0px from the arc polyline (0.15–0.21deg at deg~24); true single slides "
            "sit >10px away from any arc; 0.25deg (=6px at deg24) covers the error band."
        ),
    },
    "cal.ce.measure.staff.marks.connector_scan.kEndpointCostTieRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "relative_endpoint_tie_epsilon",
        "derivation": (
            "endpoint-cost tie tolerance for 'same arc, two head pairs' ambiguity: "
            "0.01deg (~0.24px at deg24) is sub-pixel and only flags exact symmetric ties; "
            "scaled by deg so it is not a fixed px threshold."
        ),
    },
    "cal.ce.measure.staff.marks.mark_ink.kStemBridgeDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "relative_bridge_radius_from_stem_gap",
        "derivation": (
            "a blanked stem box is ~stem width+2px (~5px at deg~23.5 = 0.21deg); bridging "
            "ink that resumes within 0.15deg on both sides reconnects arcs/long slurs cut "
            "by the stem (v4 bar28 whole-bar slur) without joining unrelated ink; scaled by "
            "deg so it is not a fixed px threshold."
        ),
    },
    "cal.ce.measure.staff.marks.slide_fusion.kChainXEpsilonDeg": {
        "owner": "measure.staff.marks",
        "selection_method": "relative_x_order_epsilon",
        "derivation": (
            "x-order epsilon for walking slide chains left→right: 0.05deg (~1.2px at "
            "deg24) is smaller than any note spacing (>=0.5deg) and only prevents a tiny "
            "rounding reorder; scaled by deg, not fixed px."
        ),
    },
    "cal.ce.measure.staff.marks.slide_scan.kPairDuplicateOverlapRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_slide_box_overlap_dedup",
        "derivation": (
            "a pair slide candidate can fall inside the head-gap tolerance of more than one "
            "head pair (chords/neighbouring heads); candidates whose boxes overlap this "
            "ratio (0.6 of min area) are the same ink and only the lowest endpoint-cost one "
            "is kept; distinct parallel slides in v4 are side-by-side with zero box overlap."
        ),
    },
    "cal.ce.measure.staff.marks.connector_scan.kMinCenterlineHeightRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_centerline_range_vs_triplet_bracket",
        "derivation": (
            "候选优先后整格连通域把三连音括线也收进来：moujiki 实测 23 个假 tie 的 "
            "中心线 y 范围 / 墨迹框高为 0.34–0.44（高度来自两端竖钩，内部 y 恒定）；"
            "night/tenshi/hanabi/kletka/staff_gallery/eternal/old_man 已接受 connector "
            "为 0.56–0.97。0.5 分界；连音弧的 sag 分布在整条轨迹上，括线则集中在端部。"
        ),
    },
    "cal.ce.measure.staff.marks.connector_scan.kMaxTrajectoryVariationRatio": {
        "owner": "measure.staff.marks",
        "selection_method": "measured_trajectory_variation_vs_wavy_vibrato",
        "derivation": (
            "候选优先后整格连通域把颤音波浪线也收进来：doukoukai cell54 的 23 段起伏"
            "中心线总纵向行程/纵向范围=10.1；night/tenshi/hanabi/kletka/old_man/"
            "eternal/doukoukai/black_shout/tenkyuu/seiza/go_go 已接受 connector 最大 3.0；"
            "5.0 分界。单拱弧总行程≈范围×2；多次往返的波浪线显著更高。"
        ),
    },
    "cal.ce.measure.tab.digits.candidates.kParenMinHeightDeg": {
        "owner": "measure.tab.digits",
        "selection_method": "legacy_paren_geometry_envelope_preserved",
        "derivation": (
            "existing TAB glyph shape gate: candidate parentheses must be tall relative to "
            "TAB string spacing (>=0.80 spacing), regardless of P/V class; this lower bound "
            "is the old tab_shapes envelope preserved while the file is merged into "
            "digits/candidates.cpp. No new calibration distribution."
        ),
    },
    "cal.ce.measure.tab.digits.candidates.kParenMaxHeightDeg": {
        "owner": "measure.tab.digits",
        "selection_method": "legacy_paren_geometry_envelope_preserved",
        "derivation": (
            "existing TAB glyph shape gate: candidate parentheses are limited to <=1.60 "
            "string spacing tall, and combined with the >=0.80 envelope and narrow width "
            "to separate parentheses from digits. Existing geometry rationale preserved "
            "from tab_shapes.cpp; no new calibration distribution."
        ),
    },
    "cal.ce.measure.tab.digits.candidates.kParenMaxWidthDeg": {
        "owner": "measure.tab.digits",
        "selection_method": "legacy_paren_geometry_envelope_preserved",
        "derivation": (
            "existing TAB glyph shape gate: parentheses are narrow glyphs, width <=0.35 "
            "string spacing. The source comment notes da_shi video digits can also be "
            "narrow (w=0.345 spacing, h=0.86 spacing), so width alone is insufficient "
            "and the column-ink ratio gate below removes the digit stem. Existing "
            "geometry rationale preserved; no new calibration distribution."
        ),
    },
    "cal.ce.measure.tab.digits.candidates.kParenMaxColumnInkRatio": {
        "owner": "measure.tab.digits",
        "selection_method": "legacy_paren_arc_vs_digit_stem_observation",
        "derivation": (
            "the source comment records parenthesis arcs having a maximum single-column "
            "ink height of about 0.75-0.88 of the glyph height, while a digit '1' stem is "
            "about full height; 0.92 is the preserved separator between those observed "
            "shapes. Existing geometry rationale preserved; no new calibration distribution."
        ),
    },
    "cal.ce.measure.tab.tab_slides.kInkTrackHalfWidthDeg": {
        "owner": "measure.tab.slides",
        "selection_method": "legacy_track_band_preserved_plus_continuation_validation",
        "derivation": (
            "existing TAB slide ink-polyline tracking band (0.18 spacing) is preserved for "
            "ink_points_of/ink_is_continuous and reused by the new continuation tracker; "
            "wide enough for video blur (~2-3px at spacing~40px) and narrow enough not to "
            "follow adjacent strings."
        ),
    },
    "cal.ce.measure.tab.tab_slides.kSlideContinuationMaxDeg": {
        "owner": "measure.tab.slides",
        "selection_method": "measured_night_3to6_continuation_length",
        "derivation": (
            "night TAB 3—6 between-digit lines are detected by Hough as a ~55px piece but "
            "the actual ink continues ~86px (1.95 spacing at spacing=44px) to the other "
            "digit; 2.5 spacing tracks the continuation so the other-side-digit check "
            "rejects misclassified single slides. Single-sided slashes end with no ink."
        ),
    },
    "cal.ce.measure.staff.cross_measure.kCrossSpanFactorRatio": {
        "owner": "measure.staff.cross_measure",
        "selection_method": "bar_width_bound_cross_two_cells",
        "derivation": (
            "single-cell connectors.max_span_deg=40deg covers one bar width (~35deg in v4); "
            "a cross-measure arc in the concatenated two-cell image can span up to two bars, "
            "so the cross-measure 补检 uses 2x the same limit (80deg) instead of the old fixed "
            "20deg (which became smaller than the single-cell limit)."
        ),
    },
    "cal.ce.measure.staff.symbols.stems_marks.kSlideEraseHalfWidthDeg": {
        "owner": "measure.staff.symbols",
        "selection_method": "measured_slide_stroke_thickness",
        "derivation": (
            "v4 slide stroke area/span thickness ~4px at deg~23.5 (~0.17deg); erasing a "
            "centerline band of 0.5deg removes the slash ink while preserving legato arcs "
            "that cross the slide bbox (old whole-bbox erase deleted tenshi cell15 arcs)."
        ),
    },
    "cal.mt.staff_symbols.beams.orphan_tol_deg": {
        "owner": "measure.staff.beam",
        "selection_method": "geometric_derivation_from_beam_start_shift",
        "derivation": (
            "beam ink starts at the stem's right edge; observed x0 shifts 3-4px from the "
            "stem center (0.18-0.24deg at deg17); 0.25deg (~4.25px at deg17) is the "
            "source-stem x tolerance floor and orphan-band rescue radius; non-source x "
            "tolerance stays attach_tol_deg and source uses max(attach_tol_deg, orphan_tol_deg)"
        ),
    },
    "cal.mt.staff_symbols.flags.min_root_area_deg2": {
        "owner": "measure.staff.flags",
        "selection_method": "area_normalization_from_deg17_px_floor",
        "derivation": (
            "old max(4px^2) raster floor at deg17 normalized by deg^2: 0.015*17^2~4.3px^2; "
            "rejects root AA specks, true flag roots are larger"
        ),
    },
    "cal.mt.staff_symbols.flags.min_ink_area_deg2": {
        "owner": "measure.staff.flags",
        "selection_method": "area_normalization_from_deg17_px_floor",
        "derivation": (
            "old 12px^2 total-ink floor at deg17 normalized by deg^2: "
            "0.042*17^2~12.1px^2 (M-74 area units); used before bay counting / hook split"
        ),
    },
    "cal.mt.staff_symbols.flags.min_group_area_deg2": {
        "owner": "measure.staff.flags",
        "selection_method": "area_normalization_from_deg17_px_floor",
        "derivation": (
            "old 8px^2 at deg17 normalized by deg^2: 0.028*17^2~8.1px^2; cleaned-ink and "
            "post-split per-hook group floor"
        ),
    },
    "cal.mt.staff_symbols.flags.min_box_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "linear_normalization_from_deg17_px_floor",
        "derivation": (
            "old 4px side at deg17: 0.24*17~4.1px; applies to ROI, root and bay boxes; "
            "2-3px raster floors remain internal"
        ),
    },
    "cal.mt.staff_symbols.flags.min_glyph_width_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "gallery_range_margin",
        "derivation": (
            "gallery deg17 true flags are 17-27px wide; 0.55*17~9.4px is below true flags "
            "and above stem AA streak (5px); the partial-beam stub is excluded by height "
            "(0.90*17~15.3>12px), not by this width gate; 3px floor internal"
        ),
    },
    "cal.mt.staff_symbols.flags.min_glyph_height_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "gallery_range_margin",
        "derivation": (
            "gallery deg17 true flags are 22-69px high; 0.90*17~15.3px is below true flags "
            "and above partial-beam stub (12px high); 3px floor internal"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_thickness_min_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "bay_thickness_range_margin",
        "derivation": (
            "existing measured comment: true hook-to-hook white bay 0.33-0.42deg at deg17/30; "
            "0.18~0.55*0.33 lower margin excludes AA seams; white/dark ratio not used"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_thickness_max_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "bay_thickness_range_margin",
        "derivation": (
            "existing measured comment: true bay 0.33-0.42deg at deg17/30; "
            "0.60~1.43*0.42 upper margin excludes background cavities/rest whitespace"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_mask_max_thickness_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "geometric_derivation_from_thin_line_thickness",
        "derivation": (
            "staff/ledger vertical raster 2-3px at deg17 -> 0.18deg; only decides which "
            "thin horizontal lines are passable in bay white-space connectivity, no ink deletion"
        ),
    },
    "cal.mt.staff_symbols.flags.min_barrier_thickness_deg": {
        "owner": "measure.staff.flags",
        "selection_method": "raster_floor_normalized_to_deg",
        "derivation": (
            "1px raster at deg17 -> 0.0588deg, rounded to 0.06deg; combined with max(1px, ...) "
            "so barrier thickness is measurable"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_min_area_deg2": {
        "owner": "measure.staff.flags",
        "selection_method": "geometric_derivation_from_bay_diameter",
        "derivation": (
            "minimum bay thickness 0.18deg as inscribed diameter gives pi*(0.09)^2~0.0254deg^2; "
            "0.04deg^2 is ~1.57x that and keeps the 4px raster floor"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_max_area_fraction": {
        "owner": "measure.staff.flags",
        "selection_method": "geometric_derivation_from_bbox_fill",
        "derivation": (
            "bay area above 55% of its local bbox means most of the box is open space "
            "(background/rest cavity), not a stroke-enclosed hook bay (old plan 3.4.1)"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_min_contact_ratio": {
        "owner": "measure.staff.flags",
        "selection_method": "geometric_derivation_from_contact_perimeter",
        "derivation": (
            "contact pixels / bbox perimeter >= 0.10 means the bay is enclosed by strokes "
            "rather than a freestanding white region (old plan 3.4)"
        ),
    },
    "cal.mt.staff_symbols.flags.bay_min_barrier_count": {
        "owner": "measure.staff.flags",
        "selection_method": "geometric_derivation_for_barrier_mean",
        "derivation": (
            "barrier thickness is the mean over contact points; at least 3 contact points "
            "are required for a stable mean (old implementation)"
        ),
    },
    # Rest 小矩形结构门：原 RestTypeSpec whole/half 两行默认值相同，删槽位后逐项保留。
    "cal.ce.measure.staff.rest.rest_decision.kRectMinWidthDeg": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half are small filled horizontal rectangles anchored to staff lines; the "
            "removed whole/half RestTypeSpec rows both had width_min_deg=0.8 (~13.6px at "
            "deg17); value preserved verbatim"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMaxWidthDeg": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half horizontal rectangle upper width; both removed RestTypeSpec rows had "
            "width_max_deg=1.6 (~27.2px at deg17); value preserved verbatim"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMinHeightDeg": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half small rectangle lower height; both removed RestTypeSpec rows had "
            "height_min_deg=0.18 (~3.1px at deg17); value preserved verbatim"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMaxHeightDeg": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half are shallow bars, taller candidates stay with q/8/16/32 templates; "
            "both removed RestTypeSpec rows had height_max_deg=0.60 (~10.2px at deg17)"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMinFillRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "filled-rectangle gate: ink area / bbox >=0.82; both removed whole/half "
            "RestTypeSpec rows used fill_min=0.82; fill_max=1.0 is inherent"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMinAspectRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "horizontal bar aspect lower bound; both removed whole/half RestTypeSpec rows "
            "used aspect_min=1.8"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMaxAspectRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half aspect upper bound; both removed RestTypeSpec rows used "
            "aspect_max=8.0"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMinAreaDeg2": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half rectangle area lower bound; both removed RestTypeSpec rows used "
            "area_min_deg2=0.10 (~28.9px^2 at deg17)"
        ),
    },
    "cal.ce.measure.staff.rest.rest_decision.kRectMaxAreaDeg2": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_rectangle_signature_preserved",
        "derivation": (
            "whole/half rectangle area upper bound; both removed RestTypeSpec rows used "
            "area_max_deg2=0.95 (~274.6px^2 at deg17)"
        ),
    },
    # B1 head BLSME（2026-12-22）：新 6 原型（3 proposal + 6 verifier）替换旧合成椭圆/环，
    # frame 与匹配图分离。下面 4 个阈值随 BLSME frame/覆盖率源码实测注释改动；3 个 proposal
    # floor 为“入口 − .05”的召回余量（只影响初筛、不改变接受/拒绝）。只有零散 dev 观测（源码
    # 注释），没有 p25/median/n_pos/n_neg 分布，故全部用显式 derivation，不标 measured。
    # kSolidNccMin=0.72 / kHollowNccMin=0.55 未改：仍是 legacy，待 C3/dev measured 重标。
    "cal.ce.measure.staff.head.internal.kHalfHoleRatioMax": {
        "owner": "measure.staff.head",
        "selection_method": "blsme_frame_hole_ratio_upper_bound",
        "derivation": (
            "BLSME half frame (1.32x0.96) dev observation in internal.hpp comment: half "
            "prototype hole ratio .41-.67, real-page half .32-.41; old .62 was fitted to the "
            "removed synthetic frame. .72 leaves margin above the prototype max. Not a C4 "
            "measured distribution (only source comment observation)"
        ),
    },
    "cal.ce.measure.staff.head.internal.kWholeHoleRatioMax": {
        "owner": "measure.staff.head",
        "selection_method": "blsme_frame_hole_ratio_upper_bound",
        "derivation": (
            "BLSME whole frame dev observation in internal.hpp comment: whole prototype hole "
            "ratio .41-.55, real-page whole .38; old .48 was fitted to the removed synthetic "
            "frame. .60 leaves margin above the prototype max. Not a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.head.internal.kHollowCoverageMin": {
        "owner": "measure.staff.head",
        "selection_method": "blsme_frame_coverage_lower_bound",
        "derivation": (
            "BLSME half frame (1.32x0.96) dev observation in internal.hpp comment: real-page "
            "half filled-hole coverage .72-.87; old frame (1.419x.985) gave .74-.78 and old .80 "
            "missed most half heads. Hard gate set to .70. Not a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.head.internal.kHollowCoverageCheckMin": {
        "owner": "measure.staff.head",
        "selection_method": "blsme_frame_coverage_narrow_band_lower",
        "derivation": (
            "narrow-band check lower bound under the B1 hard gate kHollowCoverageMin=.70; "
            "current source comment says measured coverage can fall to .72-.79 and [0.68,0.70) "
            "is a conservative fallback band (no observed samples in it); requires clean "
            "ring-hole shape (aspect 1.31-2.00, circularity .66-.73). Old .78 belonged to the "
            "removed synthetic frame; not measured"
        ),
    },
    "cal.ce.measure.staff.head.internal.kProposalSolidNccMin": {
        "owner": "measure.staff.head",
        "selection_method": "proposal_entry_minus_005_margin",
        "derivation": (
            "proposal recall floor = solid interior-check entry kSolidCheckNccMin .58 - .05 = "
            ".53; leaves cross-verifier headroom when proposal0 is weaker than verifier1 "
            "(outlier fonts: Leland whole / Engraver half). Proposal only recalls; acceptance "
            "is unchanged. Not a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.head.internal.kProposalHalfNccMin": {
        "owner": "measure.staff.head",
        "selection_method": "proposal_entry_minus_005_margin",
        "derivation": (
            "proposal recall floor = hollow family entry kHollowNccMin .55 - .05 = .50; leaves "
            "cross-verifier headroom when proposal0 is weaker than verifier1 (outlier fonts: "
            "Leland whole / Engraver half). Proposal only recalls; acceptance unchanged. Not "
            "a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.head.internal.kProposalWholeNccMin": {
        "owner": "measure.staff.head",
        "selection_method": "proposal_entry_minus_005_margin",
        "derivation": (
            "proposal recall floor = whole geometry entry kHollowGeometryCheckNccMin .40 - .05 "
            "= .35; leaves cross-verifier headroom when proposal0 is weaker than verifier1 "
            "(outlier fonts: Leland whole / Engraver half). Proposal only recalls; acceptance "
            "unchanged. Not a C4 measured distribution"
        ),
    },
    # B1 rest BLSME（2026-12-22）：旧 accepts()/accepts_hook()/accepts_low_hook() 9 条规则删除；
    # 新 11 原型（4 proposal + 7 verifier，16/32 走整字形模板、无 hook 派生）用 9 条显式门：
    # 长休止（quarter/eighth）共用 verify .85/.775/.873（低 DPI×1.40 真 8th 重标定），
    # 16/32 short 用 .90/.66/.80（C3 hanabi 低 scale 修复）；proposal 放宽作初筛。
    # 没有 p25/median/n_pos/n_neg 分布，故全部为 derivation、不标 measured。
    "cal.ce.measure.staff.rest.rest_template.kRestVerifyMinCoverage": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_verify_gate_preserved",
        "derivation": (
            "BLSME multi-prototype verifier gate preserves the legacy strict template "
            "coverage >=0.85 (old kRestGlyphMinCoverage) for long rests (quarter/eighth); "
            "16th/32nd short verify uses the separate kRestShortVerifyMinCoverage .90. "
            "Not a new measured fit"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestVerifyMinPrecisionRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "measured_separation_low_dpi_long_rest",
        "derivation": (
            "long-rest (quarter/eighth shared) verify precision re-calibrated .78 -> .775: "
            "C3 V_dpi_x_scale/hanabi/dpi-150_scale-1.40 (deg20) true 8th precision .779-.783 "
            "below .78; same-grid false 8th precision ~.771 and score .8709; quarter true "
            "hits >=.905 and no new quarter FP across 36+84+66+9-unit checks. Dev observation, "
            "not a C4 measured distribution (no p25/median/n_pos/n_neg)"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestVerifyMinScore": {
        "owner": "measure.staff.rest",
        "selection_method": "measured_separation_low_dpi_long_rest",
        "derivation": (
            "long-rest (quarter/eighth shared) verify score re-calibrated .88 -> .873: "
            "C3 V_dpi_x_scale/hanabi/dpi-150_scale-1.40 true 8th .8756-.878 and precision "
            ".779-.783 below .88/.78; same-grid false 8th .8709; .873 sits between them "
            "(margin .0026 below true, .0021 above false). Quarter true >=.905 and no new "
            "quarter FP across 36+84+66+9-unit checks. Dev observation, not a C4 measured "
            "distribution (no p25/median/n_pos/n_neg)"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinCoverage": {
        "owner": "measure.staff.rest",
        "selection_method": "measured_separation_short_coverage",
        "derivation": (
            "16th/32nd short-verify coverage gate, separate from quarter/eighth verify .85. "
            "B1 C3 hanabi rot±2 scale0.70 false 16th winning coverage .851-.884; true 16/32 "
            "minimum across 5 units is .922 (staff_gallery 32nd .922, plan_b .937, "
            "seiza_ni_naretara .978, moujiki_natsu .987, eternal_flame .980); .90 separates "
            "them. Dev observation, not a C4 measured distribution (no p25/median/n_pos/n_neg)"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinPrecisionRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_short_verify_gate_preserved",
        "derivation": (
            "16th/32nd whole-glyph verify preserves legacy accepts_hook() precision >=0.66 "
            "(old kRestExtraHookMinPrecisionRatio); coverage is separately gated by "
            "kRestShortVerifyMinCoverage .90. Not a new measured fit"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestShortVerifyMinScore": {
        "owner": "measure.staff.rest",
        "selection_method": "legacy_short_verify_gate_preserved",
        "derivation": (
            "16th/32nd whole-glyph verify preserves legacy accepts_hook() score >=0.80 "
            "(old kRestExtraHookMinScore); not a new measured fit"
        ),
    },
    # 2026-12-25：锚线 rest 的放宽门与纯 staff 小节线宽度带补齐 derivation/owner/unit
    # （source 注释里的 dev 实测，不是完整 measured 分布；用于 release health 7/7）。
    "cal.ce.measure.staff.rest.rest_template.kRestAltVerifyMinScore": {
        "owner": "measure.staff.rest",
        "selection_method": "dev_relaxed_anchor_gate_from_observed_hits",
        "derivation": (
            "anchor-path relaxed gate for rests overlapping stems: rest_template.cpp comment "
            "records dev observations true hits score .850-.867 and precision min .762. "
            "score floor .85 equals the observed lower bound; strict long-rest gate .873 "
            "still applies first. Dev observation, not a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestAltVerifyMinPrecision": {
        "owner": "measure.staff.rest",
        "selection_method": "dev_relaxed_anchor_gate_from_observed_hits",
        "derivation": (
            "anchor-path relaxed precision floor .75 sits .012 below the observed dev "
            "minimum precision .762 (rest_template.cpp comment); score floor .85 equals "
            "the observed lower bound. Dev observation, not a C4 measured distribution"
        ),
    },
    "cal.ce.skeleton.measure_split.kBarlineStrokeMinWidthDeg": {
        "owner": "skeleton.measure_split",
        "selection_method": "measured_gallery_barline_vs_stem_width_band",
        "derivation": (
            "single-staff pure-staff solid barline strokes measured 5-6px @deg30 = "
            "0.17-0.20deg; stems admitted by coverage .90 are 3px = 0.10deg. Width band "
            ".15-.21deg brackets true barline widths and excludes stems; runs in the band "
            "are not vetoed by hairpin/slur arms. Dev gallery observation, not a full "
            "C4 measured distribution"
        ),
    },
    "cal.ce.skeleton.measure_split.kBarlineStrokeMaxWidthDeg": {
        "owner": "skeleton.measure_split",
        "selection_method": "measured_gallery_barline_vs_stem_width_band",
        "derivation": (
            "upper bound .21deg leaves .01deg margin above measured true barline stroke "
            "widths .17-.20deg (5-6px @deg30), while still excluding 3px stems (.10deg); "
            "paired with lower bound .15deg. Dev gallery observation, not a full C4 "
            "measured distribution"
        ),
    },
    "cal.ce.skeleton.measure_split.kMaxArmDeg": {
        "owner": "skeleton.measure_split",
        "selection_method": "measured_gallery_barline_arm_vs_stem",
        "derivation": (
            "staff_gallery pure-staff full-page check (23 systems, deg~30): true barlines "
            "have lateral arm 0-2px (0-0.07deg), stems/beams 23px+ (0.77deg+); 0.60deg~18px "
            "leaves margin for repeat dots/edge ink while rejecting stems (existing constant, "
            "now explicitly cited as gallery derivation)"
        ),
    },
    "cal.ce.skeleton.measure_split.kNeighborRowsDeg": {
        "owner": "skeleton.measure_split",
        "selection_method": "geometric_staff_extension_for_stem_search",
        "derivation": (
            "single-staff barline attachment search extends 2.0 staff spacings above/below "
            "the five-line staff so stems/beams/ledger lines attached to a bar can be seen; "
            "derived from staff geometry, not an empirical fit"
        ),
    },
    "cal.ce.skeleton.measure_split.kAboveStaffMinArmDeg": {
        "owner": "skeleton.measure_split",
        "selection_method": "measured_gallery_bar_number_vs_above_staff_beam",
        "derivation": (
            "staff_gallery pure-staff pages: printed bar-number horizontal arms above the "
            "staff are 19-36px (0.64-1.22deg at deg~30); real beams/ledger lines above staff "
            "start at 49px (1.66deg); 1.5deg sits between the observed maxima with margin"
        ),
    },
    # CP5-B (2026-12-24): CP5-C real-page key/head/time gates (eval-metrics measurements).
    "cal.th.header.key_slot_tolerance_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_real_key_position_distribution",
        "derivation": (
            "CP5-C measured real pages: true sharp bbox centers track staff slots "
            "(go_go F# 1.02 / C# 2.52; bass sharp offsets 1.0,2.5,0.5,2.0,3.5,1.5,3.0), "
            "flat bbox center = slot - 0.52 (go_go 2.47/0.98/2.98/1.47); 48/58 false "
            "head-attached candidates sit outside the standard first slot; tolerance 0.35deg "
            "around slots accepts measured true positions with rounding margin and leaves "
            "the 10 legal-slot false candidates to the gap gate"
        ),
    },
    "cal.th.header.key_head_gap_max_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5b_cp5c_gap_distribution",
        "derivation": (
            "CP5-C: 58 false attached key-candidate to head gaps 0.200-0.567deg "
            "(gap/width 0.20-0.608); true key cluster to first head minimum 2.367deg "
            "(night) / 2.432deg (tenshi); 0.90deg lies 0.333deg above the false maximum "
            "and 1.467deg below the true minimum (margin both sides)"
        ),
    },
    "cal.th.header.key_head_min_width_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_shape_distribution",
        "derivation": (
            "CP5-C real false attached heads: width 1.07-1.23deg (58 samples, hollow+solid+"
            "beamed); lower bound 0.75deg leaves margin below observed min; rejects stems/"
            "dots; time digits are excluded first by next-time lookahead"
        ),
    },
    "cal.th.header.key_head_max_width_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_shape_distribution",
        "derivation": (
            "CP5-C real false attached heads width 1.07-1.23deg; upper bound 1.40deg leaves "
            "0.17deg margin and excludes time-signature half digits (~1.7deg) which can look "
            "head-like"
        ),
    },
    "cal.th.header.key_head_wide_max_width_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5b_wide_hollow_head_geometry",
        "derivation": (
            "CP5-B eternal_flame m10: C-major first note has a tight sharp accidental "
            "followed by a wide hollow head (x325..374, y2589..2618 at deg30 = 1.67x1.00deg, "
            "gap 0.27deg, dy 0, fill 0.45); narrow head max 1.40deg misses it and lets the "
            "sharp become a false +1 key. Wide hollow max 2.0deg leaves 0.33deg margin; "
            "true key->head min gap 2.37deg still excluded by the gap gate; time next items "
            "are skipped by lookahead"
        ),
    },
    "cal.th.header.key_head_min_height_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_shape_distribution",
        "derivation": (
            "CP5-C real false attached heads height 0.40-0.90deg (hollow 31 / solid 27); "
            "lower bound 0.40deg at observed minimum includes hollow heads"
        ),
    },
    "cal.th.header.key_head_max_height_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_shape_distribution",
        "derivation": (
            "CP5-C real false attached heads height 0.40-0.90deg; upper bound 1.10deg leaves "
            "0.20deg margin above observed max"
        ),
    },
    "cal.th.header.key_head_min_dy_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_center_offset",
        "derivation": (
            "CP5-C false attached head center offset dy -0.03..+0.50deg; lower bound -0.15deg "
            "allows slight above-center; dy alone is not discriminative (true min -0.24, false "
            "+0.53 overlap) and is only used inside the gap+shape gate"
        ),
    },
    "cal.th.header.key_head_max_dy_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_center_offset",
        "derivation": (
            "CP5-C false attached head dy -0.03..+0.50deg; upper bound 0.60deg leaves 0.10deg "
            "margin; true key->head dy is not used for position decision"
        ),
    },
    "cal.th.header.key_head_min_fill_ratio": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_false_head_fill_distribution",
        "derivation": (
            "CP5-C false attached head fill ratio 0.33-0.84 (hollow/solid/beamed); lower "
            "bound 0.25 leaves 0.08 margin; thin stems/dots below"
        ),
    },
    "cal.th.header.key_cluster_min_width_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_true_sharp_cluster_widths",
        "derivation": (
            "CP5-C measured true sharp key clusters: go_go 2# w2.03, parade 2# w2.03, "
            "hanabi 5# w5.06, go_go 4b w3.57; 1.5deg triggers wide-cluster decomposition with "
            "0.53deg margin below observed minimum; also now the header chain barline upper "
            "bound (<1.5)"
        ),
    },
    "cal.th.header.key_cluster_stem_min_span_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5c_cluster_stem_span",
        "derivation": (
            "CP5-C sharp cluster two-stem pairs: true sharp glyph height ~2.772deg (T01 "
            "prototype; flat 2.484); require per-column vertical ink span >=1.9deg to call a "
            "stem (dots/short halves below); false seiza m98 cluster has odd stems and is "
            "rejected as uncertain"
        ),
    },
    "cal.th.header.timesig_half_min_width_deg": {
        "owner": "skeleton.meta.timesig",
        "selection_method": "cp5c_time_half_width_distribution",
        "derivation": (
            "CP5-C: true 4/4 and 2/4 digit halves ink width 0.8-1.1deg (aitsura 4/4 run "
            "w1.73,h3.80 at deg30); false note+stem half width 0.13deg (go_go m43 / seiza "
            "m61 content); 0.45deg sits between with margin. P0 (2026-12-26) also applies "
            "the same floor to each multi-digit run: contributing runs of old-accepted reads "
            "are >=1.15deg (12/8 \"1\" 34px@29.5; plan_b 1/4 \"1\" 33px@36=.92deg), while "
            "the 1px sliver (0.028deg) is filtered so 1/4 is not split into 11/4"
        ),
    },
    "cal.th.marks.beat_type_digit_accept": {
        "owner": "skeleton.meta.timesig",
        "selection_method": "p0_real_candidate_verify_score_separation",
        "derivation": (
            "P0 BLSME timesig bank (2026-12-26; 16 base_dump units, 92,958 calls, 78,046 "
            "unique canvases): product-space K=2 bank; 86 labeled true-digit canvases "
            "(70 GP truth + 16 known-explicit; 4 units have no GP truth) have min verify "
            "score 0.87004, median 0.9726; 30,865 hard negatives (old best>=0.60) accept "
            "at 0.87 = 434 best-only (441 full-scan; 1.4%) vs old 19-template @0.75 = 3,372 "
            "(10.9%); 0.86 -> 830 best-only FP, 0.88 -> 270 best-only FP but drops 8 positives "
            "and truth coverage 34->30. 0.87 is the max threshold keeping 86/86 positives; read "
            "replay preserves 110/110 old accepted reads (113 with 0.45deg run gate, "
            "plan_b sys1 1/4 recovered, truth 35/35). P0 report: "
            "build/tmp/perf_opt/timesig_bank/p0/report.md. Real-candidate derived, not an "
            "independent multiscale measured calibration."
        ),
    },
    "cal.th.header.key_cluster_stem_min_width_deg": {
        "owner": "skeleton.meta.key",
        "selection_method": "cp5b_real_cluster_stem_widths",
        "derivation": (
            "CP5-B real sharp clusters: true vertical stems 0.13-0.21deg (parade .14, "
            "hanabi .18, go_go 2# ~.13); parade sys12 adjacent crossbars join into a 2px "
            "false stem at .068deg (2/29.5); 0.10deg sits between .068 and true .13 "
            "with ~0.03deg margin each side"
        ),
    },
    "cal.th.header.timesig_event_top_pad_deg": {
        "owner": "skeleton.meta.timesig",
        "selection_method": "cp5b_seiza_mid_system_2_4_extent",
        "derivation": (
            "CP5-B seiza m108 mid-system 2/4: digit top y4226 vs staff top line y4258 at "
            "deg29 => extends 1.09deg above the top line; old event band pad .7deg clipped "
            "the top 12px and lost the event. 1.25deg leaves .16deg margin above measured "
            "top extent"
        ),
    },
    "cal.th.header.timesig_event_bottom_pad_deg": {
        "owner": "skeleton.meta.timesig",
        "selection_method": "cp5b_mid_system_timesig_band_extent",
        "derivation": (
            "CP5-B mid-system time-event band must not clip the lower digit/anti-aliasing: "
            "seiza m108 2/4 lower stroke reaches y4341 (inside staff bottom y4376); real "
            "4/4/2/4 halves are ~0.8-1.1deg wide and ~2-4deg tall (CP5-C); bottom pad "
            "1.0deg >= previous header pad .7deg and covers descender strokes with margin"
        ),
    },
    # 2026-12-26 T35（S17）：beam 贴谱线细 run 门从内联字面量提升为具名 options，值不变。
    # 实测见 build/tmp/measure_thresholds/report.md §4-5（5 单元 / 361 格 / 869 梁）。
    "cal.mt.staff_symbols.beams.on_staff_line_tol_deg": {
        "owner": "measure.staff.beam",
        "selection_method": "geometric_staff_line_raster_band_plus_measured_beam_run_separation",
        "derivation": (
            "T35 on-staff-line tolerance: beam scan treats a run as staff-line ink when "
            "|run center y - staff line y| <= 0.10deg (was an inline literal). Measured 5 "
            "bass units / 361 cells / 869 beams (staff_gallery, kletka, night_dancer, "
            "old_man_and_sea, hanabi; deg 17-30.5): raster staff line row thickness median "
            "0.050deg, p95 0.118deg -> 0.10deg is ~2x median line thickness and covers "
            "anti-aliasing. Only gates the on-line thin-run check, not the thickness gate."
        ),
    },
    "cal.mt.staff_symbols.beams.on_staff_line_thin_ratio": {
        "owner": "measure.staff.beam",
        "selection_method": (
            "measured_beam_thickness_vs_on_line_thin_run_separation_plus_m27_regression"
        ),
        "derivation": (
            "T35 on-staff-line thin-run gate: a run thinner than ratio*thickness_min_deg "
            "(x slope_factor) lying on a staff line is skipped. 1.0x (was inline) keeps the "
            "0.5-1.0x band discarded. Measured 5 units / 361 cells / 869 beams: real beam "
            "thickness 1.08-2.35x thickness_min (p50 2.0x), 0 on-line accepted columns "
            "<1.0x; skipped 0.5-1.0x runs are 124 columns / 92 segments of 1-14px "
            "(<=0.475deg) vertical slivers vs shortest beam length 0.765deg; gate-off "
            "changes 0 of 869 beams (3 hanabi beams +1px only); synthetic M27 test loses "
            "the second beam layer when the gate is off or at 0.5x. 0.75x-1.0x is not "
            "distinguishable on the sample; 1.0x kept (same anchor as thickness_min_deg)."
        ),
    },
    # 2026-12-26 T36（S18）：crop 分离长横线门 50% 命名（整数 floor 语义不变）。
    # 实测见 build/tmp/measure_thresholds/report.md §6（10 单元 / 42 页 / 794 格）。
    "cal.ce.skeleton.crop.kDetachedLineMinRunRatio": {
        "owner": "skeleton.crop",
        "selection_method": "measured_bracket_vs_detached_run_ratio_separation",
        "derivation": (
            "T36 detached bottom-bracket line gate: after the gap exceeds kGapRows, a row is "
            "accepted only when its longest dark run >= cell width * ratio (was inline "
            "(x1-x0)/2; int truncation identical). Measured 10 units / 42 pages / 794 cells "
            "(deg 17-30.5): 44,519 gap-exceeded rows -> 609 detached objects; 54 accepted "
            "objects are all tick-ended horizontal brackets (3-4px thick; ratio 0.573-0.932, "
            "p25 0.715, p50 0.861), non-bracket max 0.385 (wide slur arc, plan_b p11 c168), "
            "next 0.264 (viii p1 c58), nothing in [0.4, 0.57) -> 0.50 lies in the separation "
            "band (0.385..0.573). Clean pages only (dump review footer excluded); thick "
            "solid bars also exceed 0.5 and are not separated by ratio alone (future "
            "structural guard, not implemented). Not a pure geometric derivation; empirical "
            "separation."
        ),
    },
    # 2026-12-30 印刷号候选修复（band 边缘连通域恢复 + 大号粘连两位号候选拆分；只影响
    # --dump-training-glyphs 候选，不改读数路径）。实测见研究仓 recovery/ab_full_fix_report.txt、
    # eval_split97.txt / eval_split_margin.txt / eval_child_margins.txt。
    "cal.ce.skeleton.system.printed.glyph_window.kRecoverAreaRatio": {
        "owner": "skeleton.printed",
        "selection_method": "band_edge_recovery_area_guard",
        "derivation": (
            "Band-edge CC recovery cap 16x: a seed touching the number-band left/right edge is "
            "expanded to the page connected component only when recovered area <= 16x seed "
            "area and width/height <= 8x span; larger merges fall back to the seed (guard against "
            "swallowing lyrics/notes/slurs). 36-unit HEAD-vs-fix A/B: accepted recoveries are "
            "the clipped system-start/count digits only (plan_b '4' 8x27 -> 19x27, "
            "black_shout/tenkyuu 11x33 -> 18x33, ishizue count 9x29 -> 16x29); no reading "
            "changed anywhere in the 36 units, so the cap is a protection guard, not a tuned "
            "decision threshold."
        ),
    },
    "cal.ce.skeleton.system.printed.glyph_split.kSplitMinScore": {
        "owner": "skeleton.printed",
        "selection_method": "measured_wide_twohole_split_score_floor",
        "derivation": (
            "Per-half digit template score floor 0.60 for candidate-only split of big touching "
            "glyphs (height > glyph_max_height_deg+0.01). Measured on the 97 wide (>=2 holes) "
            "system-start candidates (deg 29-30): 74 true two-digit pairs (148 halves) have "
            "per-half score 0.87-0.95; 18 non-digit wide glyphs and 43 wide in-gate text/"
            "noteheads score 0.70-0.92. Score alone does not separate (notehead halves reach "
            "0.92), so 0.60 is kept as a permissive floor below the true minimum 0.87; the "
            "margin gate below does the rejection."
        ),
    },
    "cal.ce.skeleton.system.printed.glyph_split.kSplitMinMargin": {
        "owner": "skeleton.printed",
        "selection_method": "measured_wide_twohole_split_margin_separation",
        "derivation": (
            "Per-half top1-vs-runner-up template margin floor 0.10. Measured on the 97 wide "
            "system-start candidates: 74 true two-digit pairs (148 halves) have min margin "
            "0.11-0.19; 18 non-digit wide parents max 0.09 and 43 extra in-gate text/noteheads "
            "0.00-0.16 (only two >=0.10: the real tenkyuu '64' and a rosen letter). 0.10 lies "
            "in the 0.09..0.11 gap; on the final binary 4-unit check split children dropped "
            "from 1901 to 312 with H-like slivers 27 -> 0 and all 9 seiza targets kept; 2-unit "
            "final extraction adds only the target 9 pairs (+18 pm, -9 re) and 3 recovered "
            "glyphs; readings identical to HEAD."
        ),
    },
    "cal.ce.skeleton.system.printed.glyph_split.kSplitMinHeightRatio": {
        "owner": "skeleton.printed",
        "selection_method": "geometric_digit_half_height_ratio",
        "derivation": (
            "Each split half must keep >= 0.70 of the full glyph height: digits of a touching "
            "two-digit number share one font height/baseline; measured true pair halves are "
            "0.94-1.00 of parent height (e.g. 32/33 vs 32, 20/21 vs 32). 0.70 rejects thin "
            "fragments (letter stems, notehead arms); geometry guard, not tuned on samples."
        ),
    },
    "cal.ce.skeleton.system.printed.glyph_split.kSplitMinAspect": {
        "owner": "skeleton.printed",
        "selection_method": "geometric_digit_half_aspect_bounds",
        "derivation": (
            "Each split half must have width/height >= 0.12: 16x24 digit templates span "
            "aspect 0.33 ('1') to 0.67 (0/4/6/8/9); measured true halves 0.45-0.72. Lower "
            "bound only rejects vertical slivers/stems."
        ),
    },
    "cal.ce.skeleton.system.printed.glyph_split.kSplitMaxAspect": {
        "owner": "skeleton.printed",
        "selection_method": "geometric_digit_half_aspect_bounds",
        "derivation": (
            "Each split half must have width/height <= 1.0 (no wider than tall): a digit half "
            "is narrow (0.45-0.72 measured); wider pieces mean the cut left two digits merged "
            "or cut a wide graphic, so the split is rejected. Whole-glyph aspect gate 1.15-2.1 "
            "came from the same 97-candidate measurements: true two-digit pairs 1.24-1.50, "
            "H/B/8-slur wide letters 1.00-1.10."
        ),
    },
}
