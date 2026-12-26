#!/usr/bin/env python3
"""C4 第一/二阶段：冻结阈值/constexpr/样本引用口径，生成机器可读 + 人读 calibration registry。

只读代码、不构建、不跑流水线、不访问网络；登记不改变任何阈值/算法/判定。

统一口径（c4.4-2026-12-23：C4 快照 + CAL-1 证据准入；该准入是 C4 证据门槛、不依赖 C1，
C1＝扩充测试集，见 docs/spec/calibration_registry.md）：
- thresholds：`include/aiaomr/skeleton/api.hpp::SkeletonThresholds` 的全部阈值键（当前计数见 §1 与 `check_spec_counts.py`），
  与 `tools/check_spec_counts.py::count_threshold_fields` 完全同口径（4 空格 struct 组 +
  8 空格 `type key{value};` 字段）。
- measure_thresholds（第二阶段）：`include/aiaomr/measure/api.hpp` 的 4 个阈值型结构
  AuditOptions / StaffSymbolOptions / RestThresholds / MeasureThresholds 中可解析的标量
  默认值（14 组 / 136 字段）。RestThresholds 只有 global 9 字段；原按类型展开的
  7×RestTypeSpec 84 槽位已删除，whole/half 改小矩形结构常量、模板接受门为 constexpr，
  全部进入本 registry。与 skeleton thresholds 分开计数，
  不改 `check_spec_counts.py` 的 SkeletonThresholds 口径。
- constexpr：`src/{cli,common,measure,purify,recognition,skeleton,assemble,writers}` 非测试、非生成模板
  的 `.cpp/.hpp/.h`，加上 `include/aiaomr/*/api.hpp`；非 `//` 注释行匹配
  `constexpr (double|float|int|std::size_t|int64_t|auto[ type]) k*` 的声明行
  （沿用 2026-12-14 算法审计 metrics.md 定义，并扩展到公共 api 头）；`int kX[]{...}`
  整型数组字面量同样登记，`default` 为数组（如 purify 的灰度阈值梯）。
- 样本引用：同一扫描范围内匹配
  `gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cell\\d+|bar\\d+|task-\\d+|M-\\d+`
  的行（同上口径；审计 metrics.md 的旧数字只覆盖 src，本 registry 额外含 api 头）。

自动分类 constexpr：显式豁免表（格式/几何不变量、运行限制、哨兵/数值保护）之外的数值型
`k*` 常量一律登记为阈值候选；每条豁免带原因。样本引用只在“注释块紧贴已登记 constexpr 声明
或 measure 阈值字段/组声明”或“行内注释”时自动映射 rule_id，其余明确标 unmapped 并给原因；
证据只记录源码注释里已有的样本名，不编造分布（p25/median 等留待 C4 后续实测）。

用法（在仓库根目录）：
  python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json
  python tools/calibration_registry.py --build      # 重写 registry JSON + md
  python tools/calibration_registry.py --render     # 仅由 JSON 重生成 md
  python tools/check_calibration_registry.py        # 机器校验（另见该脚本）
`--build` 会保留既有 registry 的人工字段（measured 证据、owner、selection_method、
effective_date、code_introduced_date、notes）；comment_only/none 证据按源码重算。
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from collections import Counter
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]

SCHEMA_VERSION = 2
CALIBER_VERSION = "c4.4-2026-12-23"
SNAPSHOT_DATE = "2026-12-23"
REGISTRY_ID = "calibration_registry"
REGISTERED_AT = SNAPSHOT_DATE
EFFECTIVE_DATE = SNAPSHOT_DATE
CODE_INTRODUCED_DATE = "unrecorded"
SELECTION_METHOD_UNRECORDED = "unrecorded"
OWNER_UNASSIGNED = "unassigned"
REPRO_CHECK = "python tools/check_calibration_registry.py"
UNIT_UNRECORDED = "unrecorded"
UNITS = (
    "deg",
    "deg^2",
    "px",
    "luma8",
    "chroma8",
    "luma8^2",
    "ratio",
    "score",
    "count",
    "bool",
    UNIT_UNRECORDED,
)

THRESHOLD_SOURCE = "include/aiaomr/skeleton/api.hpp"
THRESHOLD_SYMBOL = "SkeletonThresholds"
CONFIG_REL = "configs/skeleton.toml"
MEASURE_SOURCE = "include/aiaomr/measure/api.hpp"
MEASURE_CONFIG_REL = "configs/measure.toml"
# (结构名, rule_id/符号用的短名, 类型)：与 measure/api.hpp 的声明顺序一致。
MEASURE_STRUCTURE_SPECS = (
    ("AuditOptions", "audit_options", "options_with_thresholds"),
    ("StaffSymbolOptions", "staff_symbols", "options_with_thresholds"),
    ("RestThresholds", "rest_thresholds", "thresholds"),
    ("MeasureThresholds", "measure_thresholds", "thresholds"),
)
SRC_LAYERS = (
    "cli", "common", "measure", "purify", "recognition", "skeleton", "assemble", "writers"
)
BASELINE_20261214 = {
    "date": "2026-12-14",
    "source": "docs/archive/review/20261214_audit_evidence/metrics.md",
    "scope_note": "审计为 src-only 口径；thresholds 未在 metrics.md 单列，当前计数见 caliber.thresholds / check_spec_counts",
    "constexpr_lines": 265,
    "sample_reference_lines": 120,
}

STATUS_BY_EVIDENCE = {
    "none": "uncalibrated",
    "comment_only": "comment_evidence",
    "measured": "calibrated",
}
EVIDENCE_STATUSES = tuple(STATUS_BY_EVIDENCE)

EVIDENCE_REASON_NONE_THRESHOLD = "源码注释无样本引用；C4 第一阶段未做分布标定（沿用 api.hpp 默认值）"
EVIDENCE_REASON_NONE_GROUP = "组级汇总；证据见该组各键"
EVIDENCE_REASON_NONE_CONSTEXPR = "源码无样本引用；C4 第一阶段未做分布标定（沿用存量常量）"
EVIDENCE_REASON_NONE_MEASURE = (
    "源码注释无样本引用；C4 第二阶段仅登记结构默认值，未做分布标定"
)
EVIDENCE_REASON_NONE_MEASURE_GROUP = "组级汇总；证据见该组各字段（或组声明注释）"
EVIDENCE_REASON_COMMENT_CONSTEXPR = (
    "仅源码注释引用样本/实测；未记录正负样本分布与选择方法（C4 不补造分布）"
)

GROUP_RE = re.compile(r"^    struct (\w+) \{")
FIELD_RE = re.compile(r"^        (double|int|bool)\s+(\w+)\s*\{([^}]*)\};\s*(?://\s*(.*))?$")
CONSTEXPR_RE = re.compile(
    r"constexpr\s+(double|float|int|std::size_t|int64_t|auto(?:\s+\w+)?)\s+(k\w*)"
)
SAMPLE_REF_RE = re.compile(
    r"gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cell\d+|bar\d+|task-\d+|M-\d+"
)
SAMPLE_NAME_PATTERNS = (
    (re.compile(r"staff_gallery|gallery"), "staff_gallery"),
    (re.compile(r"old_man_and_sea|old_man"), "old_man_and_sea"),
    (re.compile(r"night_dancer|night"), "night_dancer"),
    (re.compile(r"stay_with_me|stay"), "stay_with_me"),
    (re.compile(r"da_shi"), "da_shi"),
    (re.compile(r"hanabi"), "hanabi"),
    (re.compile(r"kletka"), "kletka"),
    (re.compile(r"yuai"), "yuai"),
    (re.compile(r"parade"), "parade"),
)
TAG_PATTERNS = {
    "measured": re.compile(r"实测"),
    "cell_bar": re.compile(r"cell\s*\d+|bar\s*\d+|bar\d+"),
    "task_ref": re.compile(r"task-\d+"),
    "m_ref": re.compile(r"M-\d+"),
}

# ---------------------------------------------------------------------------
# constexpr 自动分类：显式豁免表（按名字）；其余数值型 k* 常量登记为阈值候选。
# ---------------------------------------------------------------------------
EXEMPT_CATEGORY_REASONS = {
    "format_invariant": "格式/几何/表示不变量（非校准阈值）",
    "operational_limit": "容量/性能/采样/搜索步长/输出布局限制（非判定阈值）",
    "mechanical_pixel": "机械像素容差（坐标/抗锯齿/边界/平滑/裁剪相位；非判定阈值）",
    "sentinel_or_guard": "哨兵值或数值保护常量（非校准阈值）",
}
FORMAT_INVARIANT_NAMES = frozenset(
    {
        "kPi", "kTicksPerQuarter", "kDefaultTimeBeats", "kDefaultTimeBeatType",
        "kStaffLineCount", "kCompleteStaffLines", "kCompleteTabStrings",
        "kRowCompleteStaffLines", "kRowMinTabLines", "kCanonicalWidth", "kCanonicalHeight",
        "kGlyphCanvasWidth", "kGlyphCanvasHeight", "kCanvasWidth", "kCanvasHeight",
        "kCanvasPixels", "kGlyphClassCount", "kMuteLabel", "kPrintedMaxDigits",
        "kCountMaxDigits", "kExitCodeOk", "kExitCodeRuntime", "kExitCodeWriteOrTool",
        "kExitCodeBadArguments", "kEventSchemaVersion", "kNeighborX", "kNeighborY",
        "kRepeatDotRows", "kSoftLevels", "kMaxGlyphsPerBlock", "kWidth", "kHeight",
        "kMinStaffLines", "kMinTabLines", "kMaxMissingStaffLines", "kTabLineGapToDeg",
        "kMaxSingleStaffBlockLines",
        "kDegRoundScale",
        "kTemplateBlurSigma",
        "kDivisions", "kDefaultVoiceStride",
    }
)
OPERATIONAL_LIMIT_NAMES = frozenset(
    {
        "kAnalysisMaxSide", "kBandSampleWidth", "kMaxOverlapBands", "kCoarseStep",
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
        "kSoftLineBandPx", "kPBudgetPx", "kVSBudgetPx", "kMinMeasurableStaffSpacingPx",
        "kMinLineThicknessPx", "kMinStaffSpacingPx",
        "kMaxMeasuresShown",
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
    "kDefaultTimeBeats": "默认拍号 4/4 的分子（格式默认）",
    "kDefaultTimeBeatType": "默认拍号 4/4 的分母（格式默认）",
    "kStaffLineCount": "五线谱固定 5 条谱线（格式不变量）",
    "kCompleteStaffLines": "完整 staff 行 5 线（格式不变量）",
    "kCompleteTabStrings": "完整 TAB 行 4 弦（格式不变量）",
    "kRowCompleteStaffLines": "行配对假设的 staff 线数 5（格式不变量）",
    "kRowMinTabLines": "行配对假设的 TAB 最少 3 弦（格式不变量）",
    "kCanonicalWidth": "字形归一化画布 16×24（表示格式）",
    "kCanonicalHeight": "字形归一化画布 16×24（表示格式）",
    "kGlyphCanvasWidth": "TAB 字形画布 16×24（表示格式）",
    "kGlyphCanvasHeight": "TAB 字形画布 16×24（表示格式）",
    "kCanvasWidth": "印刷号画布 16×24（表示格式）",
    "kCanvasHeight": "印刷号画布 16×24（表示格式）",
    "kCanvasPixels": "字形画布像素数 = 宽×高（表示格式）",
    "kGlyphClassCount": "TAB 字形类别数 11（表示格式）",
    "kMuteLabel": "TAB 闷音标签 10（表示格式）",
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
    "kSoftLevels": "软模板 6-bit 量化满量程 63（表示格式）",
    "kMaxGlyphsPerBlock": "TAB 数字块最多 2 字形（记谱表示上限）",
    "kWidth": "16×24 字形画布宽（表示格式）",
    "kHeight": "16×24 字形画布高（表示格式）",
    "kAnalysisMaxSide": "分析用降采样长边上限（性能限制）",
    "kBandSampleWidth": "拼接带采样宽（性能/采样）",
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
    "kShift": "WZNCC 局部对齐搜索半径 ±2px（模板匹配机械搜索窗）",
    "kTemplateBlurSigma": "字形模板归一化固定高斯 σ=0.8（模板表示参数，不参与样本判定）",
    "kSoftLineBandPx": "audit 软带半径 2px（仅残差审计降权，非判定阈值）",
    "kPBudgetPx": "P 页输入尺寸预算（降采样/内存保护）",
    "kVSBudgetPx": "V/S 页输入尺寸预算（降采样/内存保护）",
    "kMinMeasurableStaffSpacingPx": "可测性 guard：线距过小直接 abort，非音符判定",
    "kMinLineThicknessPx": "缩放后可检测性 warning 下限（仅 degraded 告警，不改判定）",
    "kMinStaffSpacingPx": "最小可处理/告警线距 guard（防串行/标 degraded，不改音符判定）",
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
}
# 个别非判定 px 常量按名字收进 support（不按名字豁免：只影响 classification，不改登记/预算）。
PIPELINE_SUPPORT_CONSTEXPR_NAMES = {
    "kSoftLineBandPx": "audit 软带半径 2px（仅残差审计降权，不参与判定）",
    "kAdjacencyTolPx": "相邻格边界 ±2px 坐标重叠/间隙容差（机械边界）",
    "kExpandPx": "几何检查 ROI 外扩 1px 抗锯齿 padding（机械量）",
    "kEdgeBandPx": "TAB 滑线贴边边界带 ±2px（吸收抗锯齿/取整误差）",
    "kEdgeTouchPx": "TAB 滑线 Hough 端点贴边容差 ±2px（端点取整）",
    "kPBudgetPx": "P 页输入尺寸预算（降采样/内存保护）",
    "kVSBudgetPx": "V/S 页输入尺寸预算（降采样/内存保护）",
    "kMinMeasurableStaffSpacingPx": "可测性 guard：线距过小直接 abort，非音符判定",
    "kMinLineThicknessPx": "缩放后可检测性 warning 下限（仅 degraded 告警，不改判定）",
    "kMinStaffSpacingPx": "最小可处理线距 guard/warning 下限（防串行/标 degraded，不改音符判定）",
    "kEdgeIgnorePx": "页边小节线宽度机械余量 5px（避免把小节线当行内容）",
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
    "kLineClusterGap": "count",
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
    "kHollowLargeCheckCentroidOffsetMax": "px",
    "kLineSnap": "deg",
    "kTemplateOverlapBlockMin": "ratio",
    "kMinScoreGain": "ratio",
    "kLedgerMaxSpaces": "count",
    "kMinComponentArea": "count",
    "kAccidentalProposalMinPrecision": "ratio",
    "kAccidentalVerifyMinPrecision": "ratio",
    "kRestAltVerifyMinPrecision": "ratio",
}
CLASSIFICATION_DECISION = "decision"
CLASSIFICATION_PIPELINE_SUPPORT = "pipeline_support"


def classify_rule(rule: dict[str, Any]) -> tuple[str, str]:
    """返回 (classification, reason)；模块前缀命中的常量归为 pipeline_support。"""
    module = str(rule.get("module") or "")
    for prefix, reason in PIPELINE_SUPPORT_MODULE_PREFIXES.items():
        if module == prefix or module.startswith(prefix + "."):
            return CLASSIFICATION_PIPELINE_SUPPORT, reason
    key = str(rule.get("key") or "")
    if key in PIPELINE_SUPPORT_CONSTEXPR_NAMES:
        return CLASSIFICATION_PIPELINE_SUPPORT, PIPELINE_SUPPORT_CONSTEXPR_NAMES[key]
    return CLASSIFICATION_DECISION, ""


def _all_exempt_names() -> dict[str, str]:
    """名字 -> 豁免类别；重复归类直接报错，避免分类歧义。"""
    mapping: dict[str, str] = {}
    for category, names in (
        ("format_invariant", FORMAT_INVARIANT_NAMES),
        ("operational_limit", OPERATIONAL_LIMIT_NAMES),
        ("mechanical_pixel", MECHANICAL_PIXEL_NAMES),
        ("sentinel_or_guard", SENTINEL_OR_GUARD_NAMES),
    ):
        for name in names:
            if name in mapping:
                raise ValueError(f"constexpr 豁免表重复归类: {name} -> {mapping[name]}/{category}")
            mapping[name] = category
    return mapping


def rel_path(root: Path, path: Path) -> str:
    return path.relative_to(root).as_posix()


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


# ---------------------------------------------------------------------------
# thresholds（与 tools/check_spec_counts.py 同口径）
# ---------------------------------------------------------------------------
def infer_threshold_unit(key: str) -> str | None:
    """由阈值键名后缀推断单位；返回 None 表示需人工指定（当前 thresholds 键均有后缀依据）。"""
    if key.endswith("_deg2"):
        return "deg^2"
    if key.endswith("_deg"):
        return "deg"
    if key.endswith("_px"):
        return "px"
    if key.endswith(("_ratio", "_coverage", "_aspect", "_tol")):
        return "ratio"
    if key.endswith(("_accept", "_margin")):
        return "score"
    if key.endswith(("_glyphs", "_accidentals")):
        return "count"
    return None


def _parse_threshold_value(raw: str, type_name: str) -> int | float:
    text = raw.strip()
    if type_name == "int":
        return int(text)
    return float(text)


def parse_threshold_groups(root: Path) -> list[dict[str, Any]]:
    """解析 SkeletonThresholds 的组与键（行序 = 源码顺序，与 check_spec_counts 对齐）。"""
    path = root / THRESHOLD_SOURCE
    lines = read_text(path).splitlines()
    try:
        start = lines.index(f"struct {THRESHOLD_SYMBOL} {{")
    except ValueError as error:
        raise ValueError(f"找不到 struct {THRESHOLD_SYMBOL}: {path}") from error
    groups: list[dict[str, Any]] = []
    current: dict[str, Any] | None = None
    for index in range(start + 1, len(lines)):
        line = lines[index]
        if line == "};":
            break
        group_match = GROUP_RE.match(line)
        if group_match:
            current = {
                "name": group_match.group(1),
                "field": group_match.group(1)[0].lower() + group_match.group(1)[1:],
                "line": index + 1,
                "keys": [],
            }
            current["comment"] = _comment_block_above(lines, index)
            groups.append(current)
            continue
        if current is not None and line.startswith("    }"):
            current = None
            continue
        if current is None:
            continue
        field_match = FIELD_RE.match(line)
        # 字段声明允许跨行（clang-format 会把 `double left_run_min_deg{` 与 `1.2};`
        # 拆开）；按 check_spec_counts 的同口径（首行缩进 8 空格即计数）拼回整句再解析。
        if not field_match and re.match(r"^        (double|int|bool)\s+\w+\s*\{", line):
            combined = line
            end = index
            while "};" not in combined and end + 1 < len(lines):
                end += 1
                combined += " " + lines[end].strip()
            field_match = FIELD_RE.match(combined)
        if not field_match:
            continue
        type_name, key, raw_value, comment = field_match.groups()
        unit = infer_threshold_unit(key)
        if unit is None:
            raise ValueError(f"SkeletonThresholds.{current['field']}.{key} 无法由后缀推断单位")
        current["keys"].append(
            {
                "key": key,
                "type": type_name,
                "value": _parse_threshold_value(raw_value, type_name),
                "raw_value": raw_value.strip(),
                "unit": unit,
                "line": index + 1,
                "comment": (comment or "").strip(),
            }
        )
    if not groups:
        raise ValueError(f"{THRESHOLD_SYMBOL} 未解析到组")
    return groups


def parse_config_groups(root: Path) -> tuple[dict[str, list[str]], list[str]]:
    """configs/skeleton.toml 的 [skeleton.<group>] 键与 [skeleton] 顶层 options 键。"""
    path = root / CONFIG_REL
    groups: dict[str, list[str]] = {}
    options: list[str] = []
    section: str | None = None
    for raw in read_text(path).splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        header = re.fullmatch(r"\[([^\]]+)\]", line)
        if header:
            section = header.group(1)
            continue
        if section is None or "=" not in line:
            continue
        key = line.split("=", 1)[0].strip()
        if section == "skeleton":
            options.append(key)
        elif section.startswith("skeleton."):
            groups.setdefault(section.split(".", 1)[1], []).append(key)
    return groups, options


def _comment_block_above(lines: list[str], index: int) -> str:
    """index 为 0-based 代码行号；返回紧邻其上的连续 // 注释块（原序、去 //、拼成一行）。"""
    block: list[str] = []
    cursor = index - 1
    while cursor >= 0 and lines[cursor].lstrip().startswith("//"):
        block.append(lines[cursor].strip()[2:].strip())
        cursor -= 1
    block.reverse()
    return " ".join(part for part in block if part)


# ---------------------------------------------------------------------------
# measure 阈值结构（C4 第二阶段）：AuditOptions / StaffSymbolOptions /
# RestThresholds / MeasureThresholds 的标量默认值。仅数据登记，不改判定。
# ---------------------------------------------------------------------------
MEASURE_GROUP_RE = re.compile(r"^    struct (\w+) \{")
MEASURE_GROUP_END_RE = re.compile(r"^    \} (\w+);")
MEASURE_FIELD_RE = re.compile(
    r"^        (double|int|bool|float)\s+(\w+)\s*\{([^}]*)\}\s*;\s*(?://\s*(.*))?$"
)
MEASURE_ROOT_FIELD_RE = re.compile(
    r"^    (double|int|bool|float)\s+(\w+)\s*\{([^}]*)\}\s*;\s*(?://\s*(.*))?$"
)
MEASURE_UNIT_RATIO_TOKENS = ("overlap", "coverage", "aspect", "fill", "fraction", "tolerance")
MEASURE_UNIT_SCORE_KEYS = ("accept_min", "margin_min", "score_min", "precision_min")
MEASURE_UNIT_COUNT_KEYS = ("max_layers", "max_dots_per_note", "bay_min_barrier_count")
MEASURE_UNIT_RATIO_KEYS = (
    "slope_tol",
    "outer_ring_scale",
    "outer_ring_white_min",
    "off_staff_min_evidence",
)
# 单位推断：后缀优先；无后缀时只用字段名明确语义 + 源码注释已写明的比例/计数。
# 仍无依据的记 unrecorded，不编造；bool 开关单列 bool 单位。
MEASURE_UNIT_SUFFIXES = (
    ("_deg2", "deg^2"),
    ("_deg", "deg"),
    ("_px", "px"),
    ("_ratio", "ratio"),
    ("_tol", "ratio"),
)


def infer_measure_unit(key: str, type_name: str) -> str:
    """由类型/字段名推断 measure 阈值单位；无依据返回 unrecorded（不编造）。"""
    if type_name == "bool":
        return "bool"
    for suffix, unit in MEASURE_UNIT_SUFFIXES:
        if key.endswith(suffix):
            return unit
    if key in MEASURE_UNIT_COUNT_KEYS:
        return "count"
    if any(token in key for token in MEASURE_UNIT_RATIO_TOKENS):
        return "ratio"
    if key in MEASURE_UNIT_RATIO_KEYS:
        return "ratio"
    if key in MEASURE_UNIT_SCORE_KEYS:
        return "score"
    return UNIT_UNRECORDED


def _parse_measure_value(raw: str, type_name: str) -> Any:
    text = raw.strip()
    if type_name == "bool":
        if text == "true":
            return True
        if text == "false":
            return False
        raise ValueError(f"无法解析 bool 默认值: {raw!r}")
    if type_name == "int":
        return int(text, 0)
    return float(text)


def _measure_field_entry(
    lines: list[str], index: int, regex: re.Pattern[str]
) -> dict[str, Any]:
    match = regex.match(lines[index])
    assert match is not None
    type_name, key, raw_value, inline = match.groups()
    block = _comment_block_above(lines, index)
    inline_text = (inline or "").strip()
    comment = " ".join(part for part in (block, inline_text) if part)
    return {
        "key": key,
        "type": type_name,
        "value": _parse_measure_value(raw_value, type_name),
        "raw_value": raw_value.strip(),
        "unit": infer_measure_unit(key, type_name),
        "line": index + 1,
        "comment": comment,
    }


def _is_measure_member_line(line: str) -> bool:
    """判断一行是否为未登记的非标量成员（注释/operator==/结束符除外）。"""
    text = line.strip()
    if not text or text.startswith("//") or text in {"};", "{", "}"}:
        return False
    return not (text.startswith(("struct ", "}")) or "operator==" in text)


def _measure_member_entry(
    structure: str,
    structure_id: str,
    member: str,
    line: str,
    index: int,
    group: str | None = None,
) -> dict[str, Any]:
    symbol = f"measure::{structure}::{member}"
    if group is not None:
        symbol = f"measure::{structure}::{group}::{member}"
    return {
        "structure": structure,
        "structure_id": structure_id,
        "member": member,
        "kind": "unregistered_member",
        "symbol": symbol,
        "source": f"{MEASURE_SOURCE}:{index + 1}",
        "type": None,
        "rows": None,
        "row_fields": None,
        "values": None,
        "spec": None,
        "spec_fields": [],
        "text": line.strip(),
        "reason": "未登记的非标量/未知成员声明；本轮不解析其默认值（需扩展 parser 或人工登记）",
    }


def parse_measure_structures(root: Path) -> list[dict[str, Any]]:
    """解析 measure/api.hpp 的 4 个阈值型结构；无法解析的成员进 unregistered 而非丢弃。"""
    path = root / MEASURE_SOURCE
    lines = read_text(path).splitlines()
    structures: list[dict[str, Any]] = []
    for name, sid, kind in MEASURE_STRUCTURE_SPECS:
        try:
            start = lines.index(f"struct {name} {{")
        except ValueError as error:
            raise ValueError(f"找不到 struct {name}: {path}") from error
        end = next((i for i in range(start + 1, len(lines)) if lines[i] == "};"), None)
        if end is None:
            raise ValueError(f"struct {name} 缺少顶层结束 }};")
        structure_id = f"cal.mst.{sid}"
        struct_comment = _comment_block_above(lines, start)
        groups: list[dict[str, Any]] = []
        root_fields: list[dict[str, Any]] = []
        unregistered: list[dict[str, Any]] = []
        index = start + 1
        while index < end:
            line = lines[index]
            group_match = MEASURE_GROUP_RE.match(line)
            if group_match:
                group_name = group_match.group(1)
                group_start = index
                group_comment = _comment_block_above(lines, group_start)
                fields: list[dict[str, Any]] = []
                index += 1
                while index < end and not MEASURE_GROUP_END_RE.match(lines[index]):
                    if MEASURE_FIELD_RE.match(lines[index]):
                        fields.append(_measure_field_entry(lines, index, MEASURE_FIELD_RE))
                    elif _is_measure_member_line(lines[index]):
                        text = lines[index].strip()
                        member = re.findall(r"\w+", text)[-1] if re.findall(r"\w+", text) else text
                        unregistered.append(
                            _measure_member_entry(name, structure_id, member, lines[index],
                                                  index, group_name)
                        )
                    index += 1
                if index >= end:
                    raise ValueError(f"{name}::{group_name} 组未闭合")
                close_match = MEASURE_GROUP_END_RE.match(lines[index])
                assert close_match is not None
                # 组用成员字段名（noteheads 等）寻址；struct 名可以是 PascalCase（NoteHeads）。
                group_field = close_match.group(1)
                if not fields:
                    raise ValueError(f"{name}::{group_name} 未解析到字段")
                groups.append(
                    {
                        "group": group_field,
                        "group_struct": group_name,
                        "line": group_start + 1,
                        "comment": group_comment,
                        "keys": fields,
                        "root": False,
                    }
                )
                index += 1
                continue
            if MEASURE_ROOT_FIELD_RE.match(line):
                root_fields.append(_measure_field_entry(lines, index, MEASURE_ROOT_FIELD_RE))
                index += 1
                continue
            if _is_measure_member_line(line):
                text = line.strip()
                member = re.findall(r"\w+", text)[-1] if re.findall(r"\w+", text) else text
                unregistered.append(
                    _measure_member_entry(name, structure_id, member, line, index)
                )
            index += 1
        if root_fields:
            if groups:
                raise ValueError(
                    f"{name} 同时含根级标量与嵌套组；当前解析器未定义该形态的命名，需扩展"
                )
            groups.append(
                {
                    "group": sid,
                    "line": start + 1,
                    "comment": struct_comment,
                    "keys": root_fields,
                    "root": True,
                }
            )
        if not groups:
            raise ValueError(f"{name} 未解析到任何阈值组/标量字段")
        structures.append(
            {
                "structure": name,
                "id": sid,
                "kind": kind,
                "start_line": start + 1,
                "comment": struct_comment,
                "groups": groups,
                "unregistered": unregistered,
            }
        )
    return structures


def parse_measure_config_keys(root: Path) -> list[str]:
    """configs/measure.toml 中 [measure.rests] 的直接键（对应 RestThresholds::global）。"""
    path = root / MEASURE_CONFIG_REL
    keys: list[str] = []
    section: str | None = None
    for raw in read_text(path).splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        header = re.fullmatch(r"\[([^\]]+)\]", line)
        if header:
            section = header.group(1)
            continue
        if section == "measure.rests" and "=" in line:
            keys.append(line.split("=", 1)[0].strip())
    return keys


def measure_records(root: Path) -> dict[str, Any]:
    """构造 measure 阈值结构/组/字段记录（不含 evidence/owner 等人工/派生字段）。"""
    parsed = parse_measure_structures(root)
    rest_config_keys = parse_measure_config_keys(root)
    rest_global_keys = {
        key["key"]
        for structure in parsed
        if structure["structure"] == "RestThresholds"
        for group in structure["groups"]
        if group["group"] == "global"
        for key in group["keys"]
    }
    unknown_config = sorted(set(rest_config_keys) - rest_global_keys)
    if unknown_config:
        raise ValueError(f"{MEASURE_CONFIG_REL} [measure.rests] 含未知键: {unknown_config}")
    missing_config = sorted(rest_global_keys - set(rest_config_keys))
    if missing_config:
        raise ValueError(
            f"{MEASURE_CONFIG_REL} [measure.rests] 缺 RestThresholds::global 键: {missing_config}"
        )
    structures_out: list[dict[str, Any]] = []
    groups_out: list[dict[str, Any]] = []
    rules_out: list[dict[str, Any]] = []
    unregistered_out: list[dict[str, Any]] = []
    per_structure: dict[str, dict[str, int]] = {}
    per_group: dict[str, int] = {}
    for structure in parsed:
        name = structure["structure"]
        sid = structure["id"]
        structure_id = f"cal.mst.{sid}"
        structure_rules = 0
        structure_exposed = 0
        unregistered_out.extend(structure["unregistered"])
        for group in structure["groups"]:
            gid = group["group"]
            is_root = bool(group["root"])
            group_rule_id = (
                f"cal.mt.group.{sid}" if is_root else f"cal.mt.group.{sid}.{gid}"
            )
            group_symbol = (
                f"measure::{name}" if is_root else f"measure::{name}::{gid}"
            )
            group_keys = group["keys"]
            group_exposed = 0
            for key in group_keys:
                config_key = None
                if (
                    name == "RestThresholds"
                    and gid == "global"
                    and key["key"] in rest_config_keys
                ):
                    config_key = f"measure.rests.{key['key']}"
                rule_id = (
                    f"cal.mt.{sid}.{key['key']}"
                    if is_root
                    else f"cal.mt.{sid}.{gid}.{key['key']}"
                )
                rule_symbol = (
                    f"measure::{name}::{key['key']}"
                    if is_root
                    else f"measure::{name}::{gid}::{key['key']}"
                )
                if config_key is not None:
                    group_exposed += 1
                rules_out.append(
                    {
                        "rule_id": rule_id,
                        "kind": "measure_threshold_key",
                        "layer": "measure",
                        "structure": name,
                        "structure_id": structure_id,
                        "group": gid,
                        "group_rule_id": group_rule_id,
                        "key": key["key"],
                        "symbol": rule_symbol,
                        "source": f"{MEASURE_SOURCE}:{key['line']}",
                        "type": key["type"],
                        "default": key["value"],
                        "unit": key["unit"],
                        "config_key": config_key,
                        "comment": key["comment"],
                    }
                )
                structure_rules += 1
            structure_exposed += group_exposed
            groups_out.append(
                {
                    "rule_id": group_rule_id,
                    "kind": "measure_threshold_group",
                    "layer": "measure",
                    "structure": name,
                    "structure_id": structure_id,
                    "group": gid,
                    "key_count": len(group_keys),
                    "config_exposed": group_exposed > 0,
                    "symbol": group_symbol,
                    "source": f"{MEASURE_SOURCE}:{group['line']}",
                    "comment": group["comment"],
                }
            )
            group_key = sid if is_root else f"{sid}.{gid}"
            per_group[group_key] = per_group.get(group_key, 0) + len(group_keys)
        per_structure[name] = {"groups": len(structure["groups"]), "keys": structure_rules}
        structures_out.append(
            {
                "structure_id": structure_id,
                "structure": name,
                "symbol": f"measure::{name}",
                "layer": "measure",
                "kind": structure["kind"],
                "source": f"{MEASURE_SOURCE}:{structure['start_line']}",
                "comment": structure["comment"],
                "group_count": len(structure["groups"]),
                "field_count": structure_rules,
                "config_exposed_keys": structure_exposed,
                "unregistered_members": len(structure["unregistered"]),
            }
        )
    caliber = {
        "source": f"{MEASURE_SOURCE}（AuditOptions/StaffSymbolOptions/RestThresholds/MeasureThresholds）",
        "parser": (
            "4 空格嵌套 `struct Group {` 内 8 空格 `type key{value};` 标量字段；"
            "AuditOptions 根级 4 空格标量单键成组；默认值解析 double/int/bool"
        ),
        "structures": len(structures_out),
        "groups": len(groups_out),
        "keys": len(rules_out),
        "config_exposed_keys": len(rest_config_keys),
        "config_source": f"{MEASURE_CONFIG_REL} [measure.rests]",
        "per_structure": per_structure,
        "per_group": per_group,
        "unregistered_members": len(unregistered_out),
        "unregistered_values": sum(
            int(item["values"])
            for item in unregistered_out
            if isinstance(item.get("values"), int)
        ),
        "unit_unrecorded": sum(
            1 for rule in rules_out if rule["unit"] == UNIT_UNRECORDED
        ),
    }
    return {
        "structures": structures_out,
        "groups": groups_out,
        "rules": rules_out,
        "unregistered": unregistered_out,
        "caliber": caliber,
    }


def measure_rule_lines(measure: dict[str, Any]) -> dict[str, dict[int, list[str]]]:
    """measure 阈值字段/组声明行 → rule_id（供样本引用保守映射）。"""
    mapping: dict[str, dict[int, list[str]]] = {}
    for entry in list(measure["groups"]) + list(measure["rules"]):
        file_part, line_part = entry["source"].rsplit(":", 1)
        mapping.setdefault(file_part, {}).setdefault(int(line_part), []).append(entry["rule_id"])
    return mapping


# ---------------------------------------------------------------------------
# 扫描范围、constexpr 与样本引用
# ---------------------------------------------------------------------------
def scan_files(root: Path) -> list[Path]:
    """统一扫描范围：src 生产源码（非 tests、非生成模板）+ include/aiaomr/*/api.hpp。"""
    files: list[Path] = []
    src = root / "src"
    for layer in SRC_LAYERS:
        layer_dir = src / layer
        if not layer_dir.is_dir():
            continue
        for path in layer_dir.rglob("*"):
            if path.suffix not in {".cpp", ".hpp", ".h"} or not path.is_file():
                continue
            if "tests" in path.parts:
                continue
            name = path.name
            if "templates" in name or "template_data" in name:
                continue
            files.append(path)
    files.extend(sorted((root / "include" / "aiaomr").glob("*/api.hpp")))
    return sorted(files, key=lambda p: rel_path(root, p))


def _layer_and_module(root: Path, path: Path) -> tuple[str, str]:
    rel = rel_path(root, path)
    if rel.startswith("include/"):
        return "api", f"api.{path.parent.name}"
    parts = Path(rel).with_suffix("").parts
    return parts[1], ".".join(parts[1:])


def _constexpr_value(
    lines: list[str], index: int, name: str
) -> tuple[str, int, str]:
    """返回 (value_raw, 结束行 0-based, 行内注释)；支持声明跨行（直到分号）。"""
    line = lines[index]
    after = line[line.index(name) + len(name):]
    after = re.sub(r"^\s*\[[^\]]*\]", "", after)
    if "=" in after:
        value = after.split("=", 1)[1]
    else:
        value = after
    end = index
    while ";" not in value and end + 1 < len(lines):
        end += 1
        value += " " + lines[end].strip()
    value = value.split(";", 1)[0].strip()
    comment = ""
    if "//" in line:
        candidate = line.split("//", 1)[1].strip()
        inline_after_decl = ";" not in line or line.index("//") > line.index(";")
        if inline_after_decl:
            comment = candidate
    return value, end, comment


def _numeric_value(raw: str, type_name: str) -> Any:
    text = raw.strip()
    if text.startswith("{") and text.endswith("}"):
        inner = text[1:-1].strip()
        if not inner:
            return []
        return [_numeric_value(part, type_name) for part in inner.split(",")]
    if type_name in {"int", "int64_t", "std::size_t"}:
        return int(text, 0)
    if re.fullmatch(r"[-+]?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?[fFlL]?", text):
        return float(text.rstrip("fFlL"))
    raise ValueError(f"非数值 constexpr 值: {raw!r} (type={type_name})")


def infer_constexpr_unit(name: str) -> str:
    """由 constexpr 名推断单位；无后缀依据时记 unrecorded（不编造单位）。"""
    if name in CONSTEXPR_UNIT_OVERRIDES:
        return CONSTEXPR_UNIT_OVERRIDES[name]
    if name.endswith("Deg2"):
        return "deg^2"
    if name.endswith("Deg"):
        return "deg"
    if name.endswith("Px"):
        return "px"
    if name.endswith("Spacings"):
        return "deg"
    if name.endswith(("Ratio", "Fraction", "Coverage", "Aspect", "Circularity", "Rate",
                      "Weight", "Overlap", "Multiple")):
        return "ratio"
    if name.endswith(("Tol", "Tolerance")):
        return "ratio"
    if name.endswith(("Accept", "Ncc", "Score", "Confidence", "Margin")):
        return "score"
    if name.endswith(("Samples", "Votes", "Peaks", "Glyphs", "Candidates", "Count", "Lines",
                      "Rows")):
        return "count"
    if "Deg" in name:
        return "deg"
    if "Px" in name:
        return "px"
    if "Ratio" in name or "Fraction" in name or "Coverage" in name or "Aspect" in name:
        return "ratio"
    if "Ncc" in name or "Margin" in name:
        return "score"
    if "Samples" in name:
        return "count"
    return UNIT_UNRECORDED


def collect_constexpr(root: Path) -> dict[str, Any]:
    """扫描并自动分类全部 constexpr 声明；返回 rules / exemptions / counts。"""
    exempt_names = _all_exempt_names()
    seen_names: set[str] = set()
    rules: list[dict[str, Any]] = []
    exemptions: list[dict[str, Any]] = []
    per_layer_occ: Counter[str] = Counter()
    per_layer_registered: Counter[str] = Counter()
    per_layer_exempt: Counter[str] = Counter()
    per_category: Counter[str] = Counter()
    src_occ = 0
    src_names: set[str] = set()
    api_occ = 0
    api_names: set[str] = set()
    excluded_non_numeric = 0
    for path in scan_files(root):
        rel = rel_path(root, path)
        layer, module = _layer_and_module(root, path)
        lines = read_text(path).splitlines()
        occurrence_counter: Counter[str] = Counter()
        for index, line in enumerate(lines):
            if line.lstrip().startswith("//"):
                continue
            match = CONSTEXPR_RE.search(line)
            if not match:
                if re.search(r"\bconstexpr\b", line) and not re.search(
                    r"\bif\s+constexpr\b", line
                ):
                    excluded_non_numeric += 1
                continue
            type_name = match.group(1)
            name = match.group(2)
            value_raw, _end, comment = _constexpr_value(lines, index, name)
            occurrence_counter[name] += 1
            occurrence = occurrence_counter[name]
            suffix = "" if occurrence == 1 else f".occ{occurrence}"
            source = f"{rel}:{index + 1}"
            per_layer_occ[layer] += 1
            seen_names.add(name)
            if layer == "api":
                api_occ += 1
                api_names.add(name)
            else:
                src_occ += 1
                src_names.add(name)
            if name in exempt_names:
                category = exempt_names[name]
                per_category[category] += 1
                per_layer_exempt[layer] += 1
                reason = EXEMPT_DETAILS.get(name) or EXEMPT_CATEGORY_REASONS[category]
                exemptions.append(
                    {
                        "rule_id": f"cal.ex.{module}.{name}{suffix}",
                        "kind": "constexpr_exempt",
                        "category": category,
                        "reason": reason,
                        "layer": layer,
                        "module": module,
                        "name": name,
                        "source": source,
                        "type": type_name,
                        "value": value_raw,
                        "unit": infer_constexpr_unit(name),
                    }
                )
                continue
            numeric = _numeric_value(value_raw, type_name)
            per_layer_registered[layer] += 1
            rules.append(
                {
                    "rule_id": f"cal.ce.{module}.{name}{suffix}",
                    "kind": "constexpr",
                    "layer": layer,
                    "module": module,
                    "key": name,
                    "symbol": name,
                    "source": source,
                    "type": type_name,
                    "default": numeric,
                    "unit": infer_constexpr_unit(name),
                    "config_key": None,
                    "comment": comment,
                    "evidence": None,
                    "selection_method": SELECTION_METHOD_UNRECORDED,
                    "owner": OWNER_UNASSIGNED,
                    "effective_date": EFFECTIVE_DATE,
                    "code_introduced_date": CODE_INTRODUCED_DATE,
                    "status": None,
                    "repro": REPRO_CHECK,
                }
            )
    unused = sorted(set(exempt_names) - seen_names)
    if unused:
        raise ValueError(f"constexpr 豁免表含源码中不存在的名字（需同步清理）: {unused}")
    registered_names = {rule["key"] for rule in rules}
    return {
        "rules": rules,
        "exemptions": exemptions,
        "counts": {
            "occurrences": len(rules) + len(exemptions),
            "unique_names": len(seen_names),
            "registered_occurrences": len(rules),
            "registered_unique_names": len(registered_names),
            "exempt_occurrences": len(exemptions),
            "exempt_unique_names": len(seen_names - registered_names),
            "exempt_by_category": dict(sorted(per_category.items())),
            "registered_by_layer": dict(sorted(per_layer_registered.items())),
            "exempt_by_layer": dict(sorted(per_layer_exempt.items())),
            "occurrences_by_layer": dict(sorted(per_layer_occ.items())),
            "src_only": {"occurrences": src_occ, "unique_names": len(src_names)},
            "api_only": {"occurrences": api_occ, "unique_names": len(api_names)},
            "excluded_non_numeric_lines": excluded_non_numeric,
        },
    }


def _extract_sample_names(line: str) -> list[str]:
    names: set[str] = set()
    for pattern, canonical in SAMPLE_NAME_PATTERNS:
        if pattern.search(line):
            names.add(canonical)
    return sorted(names)


def _extract_tags(line: str) -> list[str]:
    tags: list[str] = []
    if _extract_sample_names(line):
        tags.append("sample_name")
    for tag, pattern in TAG_PATTERNS.items():
        if pattern.search(line):
            tags.append(tag)
    return sorted(tags)


def _map_sample_line(
    rel: str,
    index: int,
    lines: list[str],
    rule_lines: dict[str, dict[int, list[str]]],
    exempt_lines: dict[str, dict[int, list[str]]],
) -> tuple[list[str], str, str | None]:
    """返回 (mapped_rule_ids, mapping, unmapped_reason)。仅保守映射：行内 constexpr 或紧邻注释块。"""
    file_rules = rule_lines.get(rel, {})
    file_exempt = exempt_lines.get(rel, {})
    if index in file_rules:
        return list(file_rules[index]), "inline_constexpr", None
    if index in file_exempt:
        return [], "unmapped", "紧邻 constexpr 为豁免项（非阈值候选）"
    line = lines[index - 1]
    if line.lstrip().startswith("//"):
        end = index
        while end + 1 <= len(lines) and lines[end].lstrip().startswith("//"):
            end += 1
        following = end + 1
        if following in file_rules:
            return list(file_rules[following]), "attached_comment", None
        if following in file_exempt:
            return [], "unmapped", "注释块紧随 constexpr 豁免项（非阈值候选）"
        if rel.startswith("include/"):
            return [], "unmapped", "api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明）"
        if not file_rules:
            return [], "unmapped", "所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量）"
        return [], "unmapped", "注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明）"
    if rel.startswith("include/"):
        return [], "unmapped", "api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明）"
    if not file_rules:
        return [], "unmapped", "所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量）"
    return [], "unmapped", "样本引用位于函数体/结构体字段注释，未绑定 constexpr 规则"


def collect_sample_references(
    root: Path,
    rules: list[dict[str, Any]],
    exemptions: list[dict[str, Any]],
    extra_rule_lines: dict[str, dict[int, list[str]]] | None = None,
) -> dict[str, Any]:
    rule_lines: dict[str, dict[int, list[str]]] = {}
    exempt_lines: dict[str, dict[int, list[str]]] = {}
    for rule in rules:
        file_part, line_part = rule["source"].rsplit(":", 1)
        rule_lines.setdefault(file_part, {}).setdefault(int(line_part), []).append(rule["rule_id"])
    for exemption in exemptions:
        file_part, line_part = exemption["source"].rsplit(":", 1)
        exempt_lines.setdefault(file_part, {}).setdefault(int(line_part), []).append(
            exemption["rule_id"]
        )
    if extra_rule_lines:
        for file_part, per_line in extra_rule_lines.items():
            for line_no, rule_ids in per_line.items():
                rule_lines.setdefault(file_part, {}).setdefault(line_no, []).extend(rule_ids)
    references: list[dict[str, Any]] = []
    per_layer: Counter[str] = Counter()
    unmapped_reasons: Counter[str] = Counter()
    for path in scan_files(root):
        rel = rel_path(root, path)
        layer, _module = _layer_and_module(root, path)
        lines = read_text(path).splitlines()
        for index, line in enumerate(lines, 1):
            if not SAMPLE_REF_RE.search(line):
                continue
            names = _extract_sample_names(line)
            tags = _extract_tags(line)
            mapped, mapping, reason = _map_sample_line(
                rel, index, lines, rule_lines, exempt_lines
            )
            per_layer[layer] += 1
            if mapping == "unmapped":
                assert reason is not None
                unmapped_reasons[reason] += 1
            references.append(
                {
                    "id": "",
                    "file": rel,
                    "line": index,
                    "layer": layer,
                    "text": line.strip(),
                    "sample_names": names,
                    "tags": tags,
                    "mapped_rule_ids": mapped,
                    "mapping": mapping,
                    "unmapped_reason": reason,
                }
            )
    for number, reference in enumerate(references, 1):
        reference["id"] = f"sr-{number:03d}"
    mapped_lines = sum(1 for reference in references if reference["mapping"] != "unmapped")
    sample_name_lines = [
        reference for reference in references if "sample_name" in reference["tags"]
    ]
    mapped_ids = sorted(
        {
            rule_id
            for reference in references
            for rule_id in reference["mapped_rule_ids"]
        }
    )
    return {
        "references": references,
        "counts": {
            "lines": len(references),
            "mapped_lines": mapped_lines,
            "unmapped_lines": len(references) - mapped_lines,
            "mapped_rule_count": len(mapped_ids),
            "sample_name_lines": len(sample_name_lines),
            "sample_name_src_only_lines": sum(
                1 for reference in sample_name_lines
                if not reference["file"].startswith("include/")
            ),
            "sample_name_api_only_lines": sum(
                1 for reference in sample_name_lines
                if reference["file"].startswith("include/")
            ),
            "measured_lines": sum(
                1 for reference in references if "measured" in reference["tags"]
            ),
            "by_layer": dict(sorted(per_layer.items())),
            "unmapped_reason_counts": dict(sorted(unmapped_reasons.items())),
        },
        "mapped_rule_ids": mapped_ids,
    }


# ---------------------------------------------------------------------------
# out-of-scope：仍未纳入可校验阈值规则的项（C4 第二阶段后只剩明确部分覆盖项）
# ---------------------------------------------------------------------------
def parse_out_of_scope(
    root: Path, measure: dict[str, Any] | None = None
) -> dict[str, Any]:
    measure = measure if measure is not None else measure_records(root)
    items: list[dict[str, Any]] = []
    for entry in measure["unregistered"]:
        items.append(
            {
                "symbol": entry["symbol"],
                "kind": entry["kind"],
                "source": entry["source"],
                "rows": entry.get("rows"),
                "row_fields": entry.get("row_fields"),
                "values": entry.get("values"),
                "detail": entry["reason"],
            }
        )
    return {
        "reason": (
            "C4 第二阶段已把 measure 的 4 个阈值型结构可解析标量默认值纳入 registry"
        "（§5；skeleton thresholds 口径仍独立，不改 check_spec_counts 的 SkeletonThresholds 口径）。"
            "以下项仍不在可校验阈值规则覆盖内或为部分覆盖，如实列出："
        ),
        "items": items,
        "not_covered": [
            "B6 rescue budget / 决策 trace 的命中统计与消融（由 B6 产出，本阶段不登记）",
            (
                "正负样本分布 p25/median、选择方法、owner 未填：源码注释只有零散实测数字"
                "（样本集/正负定义/计算脚本未固定），未整理成可复核分布，不编造"
            ),
            (
                "ctest health：已接入 `health_calibration_registry --strict-evidence`"
                "（CAL-1 C4 证据准入（不依赖 C1）：基线内 default/unit 未变的 legacy 规则放行；新/改规则须 "
                "measured 分布或显式 derivation + owner + selection_method；calibrated 不得回退，"
                "uncalibrated/comment_only/owner/selection/px/legacy 预算只减不增；"
                "迁移后用 `python tools/calibration_evidence.py --freeze` 下调基线，拒绝上调）"
            ),
        ],
    }


# ---------------------------------------------------------------------------
# registry 构建
# ---------------------------------------------------------------------------
def _empty_evidence(reason: str) -> dict[str, Any]:
    return {"status": "none", "samples": [], "distribution": None, "reason": reason}


def _comment_evidence(samples: list[str]) -> dict[str, Any]:
    return {
        "status": "comment_only",
        "samples": list(samples),
        "distribution": None,
        "reason": EVIDENCE_REASON_COMMENT_CONSTEXPR,
    }


def _with_evidence(rule: dict[str, Any], evidence: dict[str, Any]) -> None:
    rule["evidence"] = evidence
    rule["status"] = STATUS_BY_EVIDENCE[evidence["status"]]


def _merge_existing(new: dict[str, Any], old: dict[str, Any] | None) -> dict[str, Any]:
    """保留人工字段：measured 证据、derivation、owner、selection_method 等。

    CAL-1：measured 证据与 derivation 只在 default/unit 未变时保留；改阈值后旧证据
    自动失效（需重新测量或重新写推导），避免 --build 把旧分布/旧推导带过 C4 证据准入门。
    """
    if not old:
        return new
    default_changed = (
        _value_fingerprint(new.get("default")) != _value_fingerprint(old.get("default"))
        or new.get("unit") != old.get("unit")
    )
    evidence = old.get("evidence")
    if not default_changed and isinstance(evidence, dict) and evidence.get("status") == "measured":
        new["evidence"] = evidence
        new["status"] = STATUS_BY_EVIDENCE["measured"]
    fields = ["selection_method", "owner", "effective_date", "code_introduced_date", "notes"]
    if not default_changed:
        fields.append("derivation")
    for field in fields:
        value = old.get(field)
        if field == "selection_method" and value in (None, "", SELECTION_METHOD_UNRECORDED):
            continue
        if field == "owner" and value in (None, "", OWNER_UNASSIGNED):
            continue
        if field == "code_introduced_date" and value in (None, "", CODE_INTRODUCED_DATE):
            continue
        if value not in (None, ""):
            new[field] = value
    return new


# 新增 measure 参数的几何推导种子（不编造 measured 分布；--build 写入后由准入检查验证）。
MEASURE_DERIVED_SEEDS: dict[str, dict[str, str]] = {
    # 2026-12-23 T14/T20/T22/T02：derived 种子（非 measured 分布；T24 重建/准入用）。
    # T14 行归属系数来自 T14E 6 页人工审计原型（不是独立 measured）；C++ 仅移植。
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
    "cal.ce.measure.staff.marks.slide_lines.kSlideResidualPercentileRatio": {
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
    "cal.ce.measure.staff.rest.rest_template.kRestProposalMinCoverage": {
        "owner": "measure.staff.rest",
        "selection_method": "b1_proposal_margin_from_verify",
        "derivation": (
            "proposal-stage recall floor, intentionally looser than verify. coverage .80 = "
            "verify .85 - .05 margin. Source comment says values await BLSME dev calibration; "
            "not a C4 measured distribution"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestProposalMinPrecisionRatio": {
        "owner": "measure.staff.rest",
        "selection_method": "b1_proposal_margin_from_verify",
        "derivation": (
            "proposal-stage precision floor, loose recall gate; .62 is below long-rest verify .775 so "
            "16th/32nd multi-line glyphs are not dropped before verifier scoring. Provisional "
            "BLSME value, not measured"
        ),
    },
    "cal.ce.measure.staff.rest.rest_template.kRestProposalMinScore": {
        "owner": "measure.staff.rest",
        "selection_method": "b1_proposal_margin_from_verify",
        "derivation": (
            "proposal-stage score floor .78, below long-rest verify .873. Provisional BLSME "
            "value, not a C4 measured distribution"
        ),
    },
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
    "cal.ce.skeleton.meta.meta.kTrebleKeyBandPadDeg": {
        "owner": "skeleton.meta",
        "selection_method": "treble_key_extent_vs_printed_number",
        "derivation": (
            "treble 5-sharp G# slot sits at -0.5deg above the top line with bbox half-height "
            "~1.0deg => glyph reaches ~1.5deg above staff top; header band_pad_deg .7 clips "
            "it to h~1.57deg below key_min_height 1.8 so only the first two sharps are read. "
            "1.7deg covers the measured 1.5deg extent with margin and stays below printed "
            "bar numbers whose bottom edge is ~1.9deg above the top line (p12/Hello treble "
            "rows); bass/other rows keep the wider-of-.7/1.7 top padding"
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
}


def _seed_measure_derivation(rule: dict[str, Any]) -> None:
    seed = MEASURE_DERIVED_SEEDS.get(str(rule.get("rule_id")))
    if not seed:
        return
    if (rule.get("evidence") or {}).get("status") == "measured":
        return
    # Seed is authoritative for our derived rules (keeps selection_method names and
    # derivations in sync with the generator's single source of truth).
    rule["derivation"] = seed["derivation"]
    rule["owner"] = seed["owner"]
    rule["selection_method"] = seed["selection_method"]


def _value_fingerprint(value: Any) -> tuple[str, Any]:
    """default/unit 变更比较用的稳定指纹（数字容差、数组逐项、bool 区分）。"""
    if isinstance(value, bool):
        return ("bool", value)
    if isinstance(value, (int, float)):
        return ("num", round(float(value), 12))
    if isinstance(value, list):
        return ("list", tuple(_value_fingerprint(item) for item in value))
    return ("other", value)


def build_registry(root: Path, existing: dict[str, Any] | None = None) -> dict[str, Any]:
    """从当前树生成完整 registry；existing 仅用于保留人工字段（见文件头）。"""
    old_rules: dict[str, dict[str, Any]] = {}
    if existing:
        for section in (
            "threshold_groups",
            "threshold_rules",
            "measure_threshold_groups",
            "measure_threshold_rules",
            "constexpr_rules",
        ):
            for old in existing.get(section, []):
                if isinstance(old, dict) and old.get("rule_id"):
                    old_rules[old["rule_id"]] = old

    config_groups, config_options = parse_config_groups(root)
    groups = parse_threshold_groups(root)
    exposed_count = 0
    threshold_groups: list[dict[str, Any]] = []
    threshold_rules: list[dict[str, Any]] = []
    per_group_counts: dict[str, int] = {}
    for group in groups:
        field = group["field"]
        group_rule_id = f"cal.th.group.{field}"
        exposed_keys = list(config_groups.get(field, []))
        group_keys = group["keys"]
        per_group_counts[field] = len(group_keys)
        exposed_count += len(exposed_keys)
        group_rule = {
            "rule_id": group_rule_id,
            "kind": "threshold_group",
            "layer": "skeleton",
            "group": field,
            "group_rule_id": None,
            "key": None,
            "key_count": len(group_keys),
            "config_exposed": bool(exposed_keys),
            "symbol": f"{THRESHOLD_SYMBOL}::{field}",
            "source": f"{THRESHOLD_SOURCE}:{group['line']}",
            "type": None,
            "default": None,
            "unit": None,
            "config_key": None,
            "comment": group["comment"],
            "evidence": _empty_evidence(EVIDENCE_REASON_NONE_GROUP),
            "selection_method": SELECTION_METHOD_UNRECORDED,
            "owner": OWNER_UNASSIGNED,
            "effective_date": EFFECTIVE_DATE,
            "code_introduced_date": CODE_INTRODUCED_DATE,
            "status": "uncalibrated",
            "repro": REPRO_CHECK,
        }
        threshold_groups.append(group_rule)
        for key in group_keys:
            config_key = (
                f"skeleton.{field}.{key['key']}" if key["key"] in exposed_keys else None
            )
            rule_id = f"cal.th.{field}.{key['key']}"
            rule = {
                "rule_id": rule_id,
                "kind": "threshold_key",
                "layer": "skeleton",
                "group": field,
                "group_rule_id": group_rule_id,
                "key": key["key"],
                "symbol": f"{THRESHOLD_SYMBOL}::{field}::{key['key']}",
                "source": f"{THRESHOLD_SOURCE}:{key['line']}",
                "type": key["type"],
                "default": key["value"],
                "unit": key["unit"],
                "config_key": config_key,
                "comment": key["comment"],
                "evidence": _empty_evidence(EVIDENCE_REASON_NONE_THRESHOLD),
                "selection_method": SELECTION_METHOD_UNRECORDED,
                "owner": OWNER_UNASSIGNED,
                "effective_date": EFFECTIVE_DATE,
                "code_introduced_date": CODE_INTRODUCED_DATE,
                "status": "uncalibrated",
                "repro": REPRO_CHECK,
            }
            threshold_rules.append(rule)

    all_threshold_keys = {rule["key"] for rule in threshold_rules}
    missing_config = sorted(set(config_groups) - {group["field"] for group in groups})
    if missing_config:
        raise ValueError(f"configs/skeleton.toml 含未知阈值组: {missing_config}")
    for group, keys in config_groups.items():
        unknown = sorted(set(keys) - all_threshold_keys)
        if unknown:
            raise ValueError(f"configs/skeleton.toml [{group}] 含未知阈值键: {unknown}")
    constexpr_result = collect_constexpr(root)
    constexpr_rules = constexpr_result["rules"]
    exemptions = constexpr_result["exemptions"]
    measure = measure_records(root)
    measure_groups = measure["groups"]
    measure_rules = measure["rules"]
    sample_result = collect_sample_references(
        root, constexpr_rules, exemptions, measure_rule_lines(measure)
    )
    references = sample_result["references"]

    references_by_rule: dict[str, list[dict[str, Any]]] = {}
    for reference in references:
        for rule_id in reference["mapped_rule_ids"]:
            references_by_rule.setdefault(rule_id, []).append(reference)
    for rule in constexpr_rules:
        mapped = references_by_rule.get(rule["rule_id"], [])
        if mapped:
            samples = sorted(
                {name for reference in mapped for name in reference["sample_names"]}
            )
            evidence = _comment_evidence(samples)
        else:
            evidence = _empty_evidence(EVIDENCE_REASON_NONE_CONSTEXPR)
        _with_evidence(rule, evidence)
        _merge_existing(rule, old_rules.get(rule["rule_id"]))
        _seed_measure_derivation(rule)
        rule["status"] = STATUS_BY_EVIDENCE[rule["evidence"]["status"]]
    for rule in measure_rules + measure_groups:
        mapped = references_by_rule.get(rule["rule_id"], [])
        is_group = rule["kind"] == "measure_threshold_group"
        if mapped:
            samples = sorted(
                {name for reference in mapped for name in reference["sample_names"]}
            )
            evidence = _comment_evidence(samples)
        else:
            evidence = _empty_evidence(
                EVIDENCE_REASON_NONE_MEASURE_GROUP
                if is_group
                else EVIDENCE_REASON_NONE_MEASURE
            )
        rule["evidence"] = evidence
        rule["selection_method"] = SELECTION_METHOD_UNRECORDED
        rule["owner"] = OWNER_UNASSIGNED
        rule["effective_date"] = EFFECTIVE_DATE
        rule["code_introduced_date"] = CODE_INTRODUCED_DATE
        rule["repro"] = REPRO_CHECK
        rule["status"] = STATUS_BY_EVIDENCE[evidence["status"]]
        _merge_existing(rule, old_rules.get(rule["rule_id"]))
        _seed_measure_derivation(rule)
        rule["status"] = STATUS_BY_EVIDENCE[rule["evidence"]["status"]]
    for rule in threshold_rules + threshold_groups:
        _merge_existing(rule, old_rules.get(rule["rule_id"]))
        _seed_measure_derivation(rule)
        rule["status"] = STATUS_BY_EVIDENCE[rule["evidence"]["status"]]
    # 分类在合并人工字段之后写入，避免旧 registry 的 classification 覆盖当前模块归属。
    for rule in threshold_rules + measure_rules + constexpr_rules:
        classification, reason = classify_rule(rule)
        rule["classification"] = classification
        if reason:
            rule["classification_reason"] = reason

    counts = constexpr_result["counts"]
    sample_counts = sample_result["counts"]
    out_of_scope = parse_out_of_scope(root, measure)
    caliber = {
        "caliber_version": CALIBER_VERSION,
        "snapshot_date": SNAPSHOT_DATE,
        "baseline_20261214": {
            **BASELINE_20261214,
            "current_src_only_recalc": {
                "constexpr_lines": counts["src_only"]["occurrences"],
                "sample_reference_lines": sum(
                    1 for reference in references if not reference["file"].startswith("include/")
                ),
            },
        },
        "thresholds": {
            "source": f"{THRESHOLD_SOURCE}::{THRESHOLD_SYMBOL}",
            "parser_equivalence": (
                "tools/check_spec_counts.py::count_threshold_fields"
                "（4 空格 struct 组 + 8 空格 type key{value}; 字段，行序一致）"
            ),
            "groups": len(groups),
            "keys": len(threshold_rules),
            "config_exposed_keys": exposed_count,
            "internal_keys": len(threshold_rules) - exposed_count,
            "per_group": per_group_counts,
            "config_options": len(config_options),
            "config_keys_total": len(config_options) + exposed_count,
        },
        "measure_thresholds": measure["caliber"],
        "constexpr": {
            "scope": (
                "src/{cli,common,measure,purify,recognition,skeleton,assemble,writers} 非 tests、"
                "非生成模板 .cpp/.hpp/.h + include/aiaomr/*/api.hpp；非 `//` 注释行"
            ),
            "pattern": CONSTEXPR_RE.pattern,
            **counts,
            "unclassified": 0,
        },
        "sample_references": {
            "scope": "同 constexpr 扫描范围",
            "pattern": SAMPLE_REF_RE.pattern,
            "src_only_lines": sum(
                1 for reference in references if not reference["file"].startswith("include/")
            ),
            "api_only_lines": sum(
                1 for reference in references if reference["file"].startswith("include/")
            ),
            **sample_counts,
        },
    }
    registry = {
        "schema_version": SCHEMA_VERSION,
        "registry_id": REGISTRY_ID,
        "caliber_version": CALIBER_VERSION,
        "snapshot_date": SNAPSHOT_DATE,
        "description": (
            "C4 第一/二阶段阈值/constexpr/样本引用校准 registry（含 measure 系 "
            "AuditOptions/StaffSymbolOptions/RestThresholds/MeasureThresholds 的 136 个"
            "可解析标量默认值）。数据/文档，不参与判定；阈值数值与算法未改动。"
            "机器校验：tools/check_calibration_registry.py。"
            "CAL-1 C4 证据准入（不依赖 C1）：--strict-evidence（health）按 "
            "tools/calibration_evidence_manifest.json 基线只减不增放行 legacy，新/改阈值须 "
            "measured 或 derivation。"
        ),
        "source_of_truth": {
            "thresholds": f"{THRESHOLD_SOURCE}::{THRESHOLD_SYMBOL}",
            "measure_thresholds": f"{MEASURE_SOURCE}（4 个阈值型结构）",
            "measure_config": f"{MEASURE_CONFIG_REL} [measure.rests]",
            "constexpr": "src 生产源码 + include/aiaomr/*/api.hpp",
            "sample_references": "src 生产源码 + include/aiaomr/*/api.hpp 注释/常量行",
            "spec_numbers": "docs/spec/skeleton_spec.md + tools/check_spec_counts.py",
            "human_doc": "docs/spec/calibration_registry.md",
        },
        "field_notes": {
            "rule_id": "全局唯一；threshold 组=cal.th.group.<g>，键=cal.th.<g>.<key>；measure 结构=cal.mst.<sid>，组=cal.mt.group.<sid>[.<group>]，字段=cal.mt.<sid>[.<group>].<key>；constexpr=cal.ce.<module>.<name>；豁免=cal.ex.<module>.<name>（同文件重名加 .occN）",
            "effective_date": "本条 registry 记录登记生效日期（首次登记日）；不是阈值首次引入日期",
            "code_introduced_date": "阈值/常量在代码中的首次引入日期；未考据时 unrecorded",
            "unit": "deg=谱线间距像素；deg^2=deg 平方；px=页/裁片像素；luma8=0..255 灰度；chroma8=0..255 通道差（色度）；luma8^2=灰度方差；ratio=无量纲比例；score=0..1 分数；count=计数（个/行/列）；bool=布尔开关；unrecorded=源码未标明、未推断",
            "evidence.status": "none=无证据；comment_only=仅源码注释/实测描述，无分布；measured=有可复核分布（p25/median 等）",
            "evidence.distribution": "measured 时填 {p25, median, n_pos, n_neg}（均为数值）；其余为 null",
            "status": "uncalibrated（无证据）；comment_evidence（仅注释证据）；calibrated（measured 分布）；豁免项不设 status",
            "classification": "decision=直接参与识别/乐谱判定；pipeline_support=UI mask、跨帧 stitch、UI 竖线、机械/运营 px 等流程/机械支持（不直接判定；仍登记并计入证据预算）",
            "selection_method": "选择方法/协议；unrecorded 表示未记录",
            "owner": "规则责任人；unassigned 表示待认领",
            "repro": "复现/校验命令",
        },
        "caliber": caliber,
        "threshold_groups": threshold_groups,
        "threshold_rules": threshold_rules,
        "measure_structures": measure["structures"],
        "measure_threshold_groups": measure_groups,
        "measure_threshold_rules": measure_rules,
        "measure_unregistered": measure["unregistered"],
        "constexpr_rules": constexpr_rules,
        "constexpr_exemptions": exemptions,
        "sample_references": references,
        "out_of_scope": out_of_scope,
        "repro": {
            "inventory": "python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json",
            "build": "python tools/calibration_registry.py --build",
            "render": "python tools/calibration_registry.py --render",
            "check": REPRO_CHECK,
            "evidence_baseline": "python tools/calibration_evidence.py",
            "tests": ".venv\\Scripts\\python.exe -m pytest python/aiaomr_assess/tests -q",
            "spec_counts": "python tools/check_spec_counts.py",
        },
    }
    return registry


def build_inventory(root: Path) -> dict[str, Any]:
    """可复现 inventory（口径计数 + 分布摘要）；不依赖既有 registry。"""
    registry = build_registry(root)
    return {
        "schema_version": SCHEMA_VERSION,
        "caliber_version": CALIBER_VERSION,
        "snapshot_date": SNAPSHOT_DATE,
        "baseline_20261214": registry["caliber"]["baseline_20261214"],
        "thresholds": registry["caliber"]["thresholds"],
        "measure_thresholds": registry["caliber"]["measure_thresholds"],
        "measure_structures": registry["measure_structures"],
        "measure_unregistered": registry["measure_unregistered"],
        "constexpr": registry["caliber"]["constexpr"],
        "sample_references": registry["caliber"]["sample_references"],
        "out_of_scope": registry["out_of_scope"],
    }


# ---------------------------------------------------------------------------
# 人读文档渲染
# ---------------------------------------------------------------------------
def _md_cell(value: Any) -> str:
    text = "" if value is None else str(value)
    return text.replace("|", "\\|").replace("\n", " ")


def _fmt_number(value: Any) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (list, tuple)):
        return "[" + ", ".join(_fmt_number(item) for item in value) + "]"
    if isinstance(value, float):
        return repr(value)
    return str(value)


def _fmt_evidence(evidence: dict[str, Any]) -> str:
    status = evidence["status"]
    samples = evidence.get("samples") or []
    if status == "measured":
        return "measured"
    if samples:
        return f"{status}: {', '.join(samples)}"
    return status


def _table(headers: list[str], rows: list[list[Any]]) -> list[str]:
    lines = [
        "| " + " | ".join(headers) + " |",
        "|" + "|".join("---" for _ in headers) + "|",
    ]
    for row in rows:
        lines.append("| " + " | ".join(_md_cell(cell) for cell in row) + " |")
    return lines


def render_markdown(registry: dict[str, Any]) -> str:
    caliber = registry["caliber"]
    thr = caliber["thresholds"]
    mthr = caliber["measure_thresholds"]
    ce = caliber["constexpr"]
    samples = caliber["sample_references"]
    groups = registry["threshold_groups"]
    rules = registry["threshold_rules"]
    mstructures = registry["measure_structures"]
    mgroups = registry["measure_threshold_groups"]
    mrules = registry["measure_threshold_rules"]
    munregistered = registry["measure_unregistered"]
    ce_rules = registry["constexpr_rules"]
    exemptions = registry["constexpr_exemptions"]
    references = registry["sample_references"]
    out = registry["out_of_scope"]
    evidence_rules = rules + mrules + ce_rules
    status_counts = Counter(rule["status"] for rule in evidence_rules)
    evidence_counts = Counter(rule["evidence"]["status"] for rule in evidence_rules)
    owners_assigned = sum(
        1 for rule in evidence_rules
        if rule.get("owner") not in (None, "", OWNER_UNASSIGNED)
    )
    px_rule_count = sum(1 for rule in evidence_rules if rule.get("unit") == "px")
    px_exemption_count = sum(1 for item in exemptions if item.get("unit") == "px")
    px_manifest_path = ROOT / "tools" / "px_threshold_manifest.json"
    px_manifest_legacy = 0
    if px_manifest_path.is_file():
        px_manifest = json.loads(px_manifest_path.read_text(encoding="utf-8"))
        px_manifest_legacy = sum(
            1 for item in px_manifest.get("entries", [])
            if isinstance(item, dict)
            and item.get("category") in ("legacy_threshold", "legacy_fixed_kernel")
        )
    units_unrecorded = sum(1 for rule in ce_rules if rule["unit"] == UNIT_UNRECORDED)
    measure_unrecorded = sum(1 for rule in mrules if rule["unit"] == UNIT_UNRECORDED)
    decision_count = sum(
        1 for rule in evidence_rules
        if rule.get("classification") == CLASSIFICATION_DECISION
    )
    support_count = sum(
        1 for rule in evidence_rules
        if rule.get("classification") == CLASSIFICATION_PIPELINE_SUPPORT
    )
    lines: list[str] = []
    add = lines.append

    add("# 阈值校准 registry（C4 第一阶段 + measure 系第二阶段）")
    add("")
    add("> 机器可读：`tools/calibration_registry.json`；本文件由 "
        "`python tools/calibration_registry.py --render` 生成，请勿手改。")
    add(f"> 口径版本 `{registry['caliber_version']}`，快照 `{registry['snapshot_date']}`。"
        "registry 是数据/文档，不参与判定；本轮新增 T14/T20/T21/T22/T02/T23 规则以 derivation "
        "记录（非 measured），存量阈值数值与算法未因 T24 改动。")
    add("")
    add("## 1. 当前覆盖（真实计数）")
    add("")
    add(f"- thresholds（skeleton）：{thr['groups']}/{thr['groups']} 组、{thr['keys']}/{thr['keys']} "
        f"键已登记（与 `tools/check_spec_counts.py` 同口径；{thr['config_exposed_keys']} 键在 "
        f"`configs/skeleton.toml` 可配，{thr['internal_keys']} 键为层内常量）。")
    add(f"- measure 阈值结构（第二阶段）：{mthr['structures']}/{mthr['structures']} 结构、"
        f"{mthr['groups']}/{mthr['groups']} 组、{mthr['keys']}/{mthr['keys']} 字段已登记"
        f"（可解析标量默认值；{mthr['config_exposed_keys']} 键经 `configs/measure.toml` "
        f"`[measure.rests]` 可配，{mthr['keys'] - mthr['config_exposed_keys']} 键为结构默认值）；"
        f"unit=`unrecorded` {measure_unrecorded} 键（不编造单位，§2.2）。")
    add(f"- constexpr：扫描 {ce['occurrences']} 条声明 / {ce['unique_names']} 个唯一名；"
        f"登记阈值候选 {ce['registered_occurrences']} 条（{ce['registered_unique_names']} 名），"
        f"豁免 {ce['exempt_occurrences']} 条（格式不变量 "
        f"{ce['exempt_by_category'].get('format_invariant', 0)}、运行限制 "
        f"{ce['exempt_by_category'].get('operational_limit', 0)}、机械像素 "
        f"{ce['exempt_by_category'].get('mechanical_pixel', 0)}、哨兵/保护 "
        f"{ce['exempt_by_category'].get('sentinel_or_guard', 0)}），未分类 "
        f"{ce['unclassified']}。")
    add(f"- 样本引用：{samples['lines']} 行（src {samples['src_only_lines']} + include api "
        f"{samples['api_only_lines']}；含样本名 {samples['sample_name_lines']} 行 = src "
        f"{samples['sample_name_src_only_lines']} + api "
        f"{samples['sample_name_api_only_lines']}）；"
        f"映射 {samples['mapped_lines']} 行 → {samples['mapped_rule_count']} 条规则"
        "（constexpr + measure 阈值字段/组）；未映射 "
        f"{samples['unmapped_lines']} 行（原因见 §7）。")
    add(f"- 证据：measured {evidence_counts.get('measured', 0)} / comment_only "
        f"{evidence_counts.get('comment_only', 0)} / none {evidence_counts.get('none', 0)}"
        f"（skeleton {thr['keys']} + measure {mthr['keys']} + constexpr "
        f"{ce['registered_occurrences']} = {len(evidence_rules)} 条规则；组级记录不计入）；"
        "结构化分布（p25/median 等）未填——源码注释只有零散实测数字（样本集/正负定义/"
        "计算脚本未固定），未整理成可复核分布，不编造。")
    add(f"- 规则分类（{len(evidence_rules)} 条：**decision {decision_count}** / "
        f"pipeline_support {support_count}）：pipeline_support 覆盖 UI mask、跨帧 stitch、"
        "skeleton UI 竖线，以及机械/运营 px（审计软带、ROI/边界容差、输入预算、告警 guard 等）；"
        "它们仍登记并计入证据预算以便追踪，但不直接判定音符/休止/时值/弦品，不冒充决策阈值。"
        "review 画布 `kAabbPad` 等纯布局量已移入 constexpr 豁免，不在规则计数内。")
    add(f"- status：calibrated {status_counts.get('calibrated', 0)} / comment_evidence "
        f"{status_counts.get('comment_evidence', 0)} / uncalibrated "
        f"{status_counts.get('uncalibrated', 0)}；owner 已认领 {owners_assigned} / "
        f"{OWNER_UNASSIGNED} {len(evidence_rules) - owners_assigned}；"
        f"`effective_date` 为登记生效日，阈值最初引入日期未考据"
        f"（`code_introduced_date={CODE_INTRODUCED_DATE}`）。")
    add(f"- 证据准入（CAL-1，C4 证据门槛，不依赖 C1；`tools/calibration_evidence_manifest.json`）：当前 {len(evidence_rules)} 条中 "
        f"calibrated {status_counts.get('calibrated', 0)} / comment_only "
        f"{evidence_counts.get('comment_only', 0)} / uncalibrated "
        f"{status_counts.get('uncalibrated', 0)}；legacy 预算只减不增。新/改默认门必须 "
        "`measured` 分布（改值须 `evidence.applies_to_default`）或显式 `derivation`"
        "（unit ∈ deg/deg^2/ratio/score/count）+ owner + selection_method；"
        "`comment_only`/`uncalibrated` 不得作为新默认门。unit=px 规则 "
        f"{px_rule_count} 条（其中 decision px {sum(1 for rule in evidence_rules if rule.get('unit') == 'px' and rule.get('classification') == CLASSIFICATION_DECISION)} 条）+ px 豁免 {px_exemption_count} 条、`px_threshold_manifest.json` "
        f"legacy {px_manifest_legacy} 条均只减不增。checker 由 `health_calibration_registry --strict-evidence` "
        "执行准入；迁移后用 `python tools/calibration_evidence.py --freeze` 下调基线（拒绝上调）。")
    add("- 未覆盖 / 下一阶段：B6 rescue budget/trace、legacy 证据补齐（见 "
        "`docs/archive/review/20261214_audit_evidence/calibration/"
        "admission_baseline.md` 迁移清单）；C1 测试集扩充进行中（现有真谱面单元 P4/V1，S 暂缺；"
        "遗留 split 覆盖观察已作历史记录，不是准入门/前置，不阻塞任何事项；旧 holdout "
        "计划已归档 `docs/archive/review/holdout_plan.md`，不再生效）。")
    add("")
    add("## 2. 冻结口径")
    add("")
    add("### 2.1 thresholds（SkeletonThresholds）")
    add("")
    add(f"`{THRESHOLD_SOURCE}::{THRESHOLD_SYMBOL}` 内 4 空格缩进 `struct Group {{` 与 8 空格缩进 "
        "`type key{value};` 字段；与 `tools/check_spec_counts.py::count_threshold_fields` 同"
        f"正则/同缩进/同行序（{thr['groups']} 组 / {thr['keys']} 键）。单位由键名后缀推断：`_deg`→deg、`_deg2`→deg^2、"
        "`_px`→px、`_ratio/_coverage/_aspect/_tol`→ratio、`_accept/_margin`→score、"
        f"`_glyphs/_accidentals`→count；当前 {thr['keys']} 键全部可推断。")
    add("")
    add(f"阈值归属按计划 §8 D6：算法阈值保留 `api.hpp` 默认值（仅 {thr['config_exposed_keys']} 键经 `configs/skeleton.toml` "
        "暴露），registry 只登记/校验 provenance，不承载运行值、不改配置面。`check_spec_counts.py` "
        f"仍只统计 SkeletonThresholds 的 {thr['keys']}/{thr['groups']}，不混入 measure 结构。")
    add("")
    add("### 2.2 measure 阈值结构（C4 第二阶段）")
    add("")
    add(f"源码：`{MEASURE_SOURCE}` 的 4 个阈值型结构——`AuditOptions`（根级 1 标量，单键成组）、"
        "`StaffSymbolOptions`（8 嵌套组 / 106 字段）、`RestThresholds`（global 1 组 / 9 字段）、"
        "`MeasureThresholds`（4 组 / 20 字段）。解析规则：4 空格嵌套 `struct Group {` 内 8 空格 "
        "`type key{value};` 标量字段；根级 4 空格标量单键成组；只解析 `double/int/bool` 默认值"
        "（`{...}` 内字面量），不执行 C++ 表达式。")
    add("")
    add("单位推断（不编造）：先按后缀 `_deg2`→deg^2、`_deg`→deg、`_px`→px、`_ratio/_tol`→ratio；"
        "无后缀时按字段名明确语义或源码注释已写明的比例/计数——`overlap/coverage/aspect/fill/"
        "fraction/tolerance`→ratio；`accept_min/margin_min/score_min`→score；`max_layers/"
        "max_dots_per_note`→count；`slope_tol/outer_ring_scale/"
        "outer_ring_white_min/off_staff_min_evidence`→ratio（注释：放大倍数/白像素比例/实心墨"
        "占比）。仍无依据的 `precision_min` 记 `unrecorded`（M4 的 `compact_templates` 已在 "
        "B1 删除，不再登记）。")
    add("")
    add("资产边界：`src/measure/staff/head/head_prototype_data.inc`（BLSME head 6 原型 + "
        "产品 `kHeadClassFrames`）与 `src/measure/staff/rest/rest_template_data.inc`（BLSME rest 11 原型）"
        "是 `tools/font_template_export.py` 生成的 `.inc` 模板数据，不在 constexpr/px 阈值"
        "扫描范围；原型选择与 frame 是资产/几何数据，不登记为可调阈值规则。运行期阈值仍是 "
        "`head/internal.hpp`、`rest_template.cpp` 等处的 constexpr（已登记）。")
    add("")
    add("配置：仅 `RestThresholds::global` 的 9 键由 `configs/measure.toml` `[measure.rests]` 读取"
        "（`load_rest_options`），`config_key=measure.rests.<key>` 并逐键校验；其余 127 键为结构"
        "默认值，当前不由 TOML 覆盖。原按类型的 84 个配置槽位已删除。")
    add("")
    add("### 2.3 constexpr")
    add("")
    add(f"扫描范围：{ce['scope']}。")
    add("")
    add(f"模式：`{ce['pattern']}`。共 {ce['occurrences']} 条声明 / {ce['unique_names']} 个唯一名"
        f"（其中 src-only {ce['src_only']['occurrences']} 条 / "
        f"{ce['src_only']['unique_names']} 名，api-only {ce['api_only']['occurrences']} 条 / "
        f"{ce['api_only']['unique_names']} 名；另有 {ce['excluded_non_numeric_lines']} 行"
        "非数值 constexpr（如 `const char*` rule_id、`std::array`/`string_view`）不在本"
        "数值口径内，未登记）。自动分类：先按显式豁免表排除"
        "格式/几何不变量、运行限制与哨兵/数值保护常量（§6.2），其余数值型 `k*` 常量（含 "
        "`int kX[]{...}` 数组字面量，`default` 为数组）一律登记为"
        "阈值候选（§6.1）；数值类型但值不可解析会报错而非静默跳过。"
        f"登记规则中 unit 可推断 {len(ce_rules) - units_unrecorded} 条、"
        f"`unrecorded` {units_unrecorded} 条（不编造单位）。")
    add("")
    add("### 2.4 样本引用")
    add("")
    add(f"同一扫描范围匹配 `{samples['pattern']}` 的行，共 {samples['lines']} 行。"
        "映射只做保守规则：constexpr 行内注释 → 该规则；注释块紧贴已登记 constexpr 声明或 "
        "measure 阈值字段/组声明 → 其后第一条规则（`include/aiaomr/measure/api.hpp` 的字段/组"
        "注释映射到 `cal.mt.*`，共 6 行 → 4 条规则）；其余标 unmapped 并给原因（不猜测关联，"
        "不强行全量迁注释；未紧贴的 11 行 api 注释保持 unmapped）。")
    add("")
    add("### 2.5 与 2026-12-14 审计快照对比")
    add("")
    baseline = caliber["baseline_20261214"]
    recalculation = baseline["current_src_only_recalc"]
    add(f"`{baseline['source']}`（{baseline['date']}，src 口径）记 constexpr "
        f"{baseline['constexpr_lines']}、样本引用 {baseline['sample_reference_lines']}；"
        "当前树同口径（src-only）复算为 constexpr "
        f"{recalculation['constexpr_lines']}、样本引用 "
        f"{recalculation['sample_reference_lines']}"
        "（期间有算法/文档提交）。本 registry 统一口径额外纳入 `include/aiaomr/*/api.hpp`"
        f"（+{ce['api_only']['occurrences']} constexpr、+{samples['api_only_lines']} 样本引用），"
        "故为 " + f"{ce['occurrences']}/{samples['lines']}；thresholds 沿用 "
        f"`check_spec_counts.py` 的 SkeletonThresholds 口径（{thr['keys']}/{thr['groups']}），measure 阈值结构另列 §5"
        f"（{mthr['structures']} 结构 / {mthr['groups']} 组 / {mthr['keys']} 字段），不混入 {thr['keys']}/{thr['groups']}。")
    add("")
    add("## 3. 字段与状态")
    add("")
    add("字段语义以 registry 顶层 `field_notes` 为准；要点：")
    add("")
    add("- `rule_id` 全局唯一；threshold 组 `cal.th.group.<g>`、键 `cal.th.<g>.<key>`；measure "
        "结构 `cal.mst.<sid>`、组 `cal.mt.group.<sid>[.<group>]`、字段 "
        "`cal.mt.<sid>[.<group>].<key>`；constexpr `cal.ce.<module>.<name>`、豁免 "
        "`cal.ex.<module>.<name>`（同文件重名追加 `.occN`）。")
    add("- `source` 是生成快照的 `文件:行`；`default` 由代码现行默认值解析（不是从 registry "
        "回写代码）。")
    add("- `evidence.status`：`none` / `comment_only`（仅源码注释引用，`distribution=null`，"
        "必须给 `reason`）/ `measured`（必须有 `{p25, median, n_pos, n_neg}` 分布）。"
        "`status` 由 evidence 派生：`uncalibrated` / `comment_evidence` / `calibrated`。")
    add(f"- `selection_method`：`unrecorded` {sum(1 for rule in evidence_rules if rule.get('selection_method') == SELECTION_METHOD_UNRECORDED)} / "
        f"已记录 {sum(1 for rule in evidence_rules if rule.get('selection_method') not in (None, '', SELECTION_METHOD_UNRECORDED))}；"
        f"`owner`：`{OWNER_UNASSIGNED}` {len(evidence_rules) - owners_assigned} / 已认领 {owners_assigned}；"
        "`effective_date` 为 registry 登记生效日，`code_introduced_date=unrecorded`。"
        "新/改阈值必须在 `derivation`（几何推导）或 `evidence`（measured）里给可复核依据。")
    add("- `repro`：`python tools/check_calibration_registry.py`（校验命令）。")
    add("")
    add(f"## 4. thresholds（SkeletonThresholds，{thr['groups']} 组 / {thr['keys']} 键）")
    add("")
    add(f"源码：`{THRESHOLD_SOURCE}`。全部 {thr['keys']} 键 `evidence.status=none`、"
        f"`status=uncalibrated`（未做 measured 分布标定；本轮 T20/T21 新增 derived 规则由 derivation/"
        f"owner/selection_method 记录，不冒充 measured）；组级规则同。`config_key` 为 "
        f"`configs/skeleton.toml` 实际键（{thr['config_exposed_keys']} 键可配）。")
    add("")
    group_rule_by_field = {group["group"]: group for group in groups}
    for number, group in enumerate(groups, 1):
        field = group["group"]
        group_rule = group_rule_by_field[field]
        group_rules = [rule for rule in rules if rule["group"] == field]
        add(f"### 4.{number} {field}（{group_rule['key_count']} 键，"
            f"{'TOML 可配' if group_rule['config_exposed'] else '层内常量'}）")
        add("")
        add(f"组规则 `{group_rule['rule_id']}`（{group_rule['source']}；"
            f"evidence={_fmt_evidence(group_rule['evidence'])}）。"
            + (f"说明：{group_rule['comment']}" if group_rule["comment"] else ""))
        add("")
        rows = [
            [
                f"`{rule['rule_id']}`",
                f"`{rule['key']}`",
                _fmt_number(rule["default"]),
                rule["unit"],
                f"`{rule['config_key']}`" if rule["config_key"] else "—",
                rule["source"].rsplit("/", 1)[-1],
                rule["comment"] or "—",
            ]
            for rule in group_rules
        ]
        lines.extend(_table(["rule_id", "key", "default", "unit", "config_key", "source", "说明"],
                            rows))
        add("")
    add(f"## 5. measure 阈值结构（C4 第二阶段：{mthr['structures']} 结构 / {mthr['groups']} 组 / {mthr['keys']} 字段）")
    add("")
    add(f"源码：`{MEASURE_SOURCE}`。只登记可解析标量默认值与 `RestThresholds::global` 的 9 个 "
        "`[measure.rests]` 配置键；`RestThresholds` 无按类型槽位。"
        "组级规则不计入证据计数（§1）；字段级与组级 `evidence` 均如实记录注释映射。")
    add("")
    structure_rows = [
        [
            f"`measure::{item['structure']}`",
            item["kind"],
            item["group_count"],
            item["field_count"],
            item["config_exposed_keys"],
            item["unregistered_members"],
            item["source"].rsplit("/", 1)[-1],
        ]
        for item in mstructures
    ]
    lines.extend(_table(["structure", "kind", "groups", "fields", "config_exposed", "unregistered",
                         "source"], structure_rows))
    add("")
    for section_index, structure in enumerate(mstructures, 1):
        structure_id = structure["structure_id"]
        structure_groups = [g for g in mgroups if g["structure_id"] == structure_id]
        structure_rules = [r for r in mrules if r["structure_id"] == structure_id]
        add(f"### 5.{section_index} {structure['structure']}（{structure['group_count']} 组 / "
            f"{structure['field_count']} 字段）")
        add("")
        add(f"结构记录 `{structure['structure_id']}`（{structure['source']}；"
            f"kind={structure['kind']}）。"
            + (f"说明：{structure['comment']}" if structure["comment"] else ""))
        add("")
        for group_index, group in enumerate(structure_groups, 1):
            add(f"#### 5.{section_index}.{group_index} {group['group']}（{group['key_count']} 键，"
                f"{'TOML 可配' if group['config_exposed'] else '层内常量'}）")
            add("")
            add(f"组规则 `{group['rule_id']}`（{group['source']}；"
                f"evidence={_fmt_evidence(group['evidence'])}）。"
                + (f"说明：{group['comment']}" if group["comment"] else ""))
            add("")
            group_rules = [r for r in structure_rules if r["group_rule_id"] == group["rule_id"]]
            rows = [
                [
                    f"`{rule['rule_id']}`",
                    f"`{rule['key']}`",
                    _fmt_number(rule["default"]),
                    rule["unit"],
                    f"`{rule['config_key']}`" if rule["config_key"] else "—",
                    rule["source"].rsplit("/", 1)[-1],
                    rule["comment"] or "—",
                ]
                for rule in group_rules
            ]
            lines.extend(_table(["rule_id", "key", "default", "unit", "config_key", "source", "说明"],
                                rows))
            add("")
        extra_unregistered = [
            item for item in munregistered if item["structure_id"] == structure_id
        ]
        if extra_unregistered:
            symbols = ", ".join(f"`{item['symbol']}`" for item in extra_unregistered)
            add(f"> {structure['structure']} 另有 {len(extra_unregistered)} 个未登记成员（{symbols}），"
                "原因与位置值见 §5.5。")
            add("")
    if munregistered:
        add("### 5.5 未登记的成员")
        add("")
        for item in munregistered:
            detail = f"源码：`{item.get('text') or '—'}`"
            add(f"- `{item['symbol']}`（{item['kind']}，{item['source']}）：{detail}。"
                f"原因：{item['reason']}")
        add("")
    add("## 6. constexpr 自动分类")
    add("")
    by_layer_occ = ce["occurrences_by_layer"]
    layer_rows = []
    for layer in sorted(by_layer_occ):
        layer_rows.append(
            [
                layer,
                by_layer_occ.get(layer, 0),
                ce["registered_by_layer"].get(layer, 0),
                ce["exempt_by_layer"].get(layer, 0),
            ]
        )
    lines.extend(_table(["layer", "声明数", "登记阈值候选", "豁免"], layer_rows))
    add("")
    add("> `api` = `include/aiaomr/*/api.hpp`（本阶段只纳入 2 条 constexpr，均为豁免项）。")
    add("")
    add(f"### 6.1 已登记阈值候选（{len(ce_rules)} 条）")
    add("")
    add("默认单位按名字后缀推断；`unrecorded` 表示源码未标明单位（未编造）。"
        "证据只来自 §7 的注释映射。")
    add("")
    for layer in [name for name in SRC_LAYERS] + ["api"]:
        layer_rules = [rule for rule in ce_rules if rule["layer"] == layer]
        if not layer_rules:
            continue
        add(f"#### 6.1 {layer}（{len(layer_rules)} 条）")
        add("")
        rows = [
            [
                f"`{rule['rule_id']}`",
                _fmt_number(rule["default"]),
                rule["unit"],
                rule["source"],
                _fmt_evidence(rule["evidence"]),
            ]
            for rule in layer_rules
        ]
        lines.extend(_table(["rule_id", "default", "unit", "source", "evidence"], rows))
        add("")
    add(f"### 6.2 豁免（{len(exemptions)} 条）")
    add("")
    add("豁免由脚本内显式名字表分类；`reason` 逐条记录（未登记为阈值候选，不参与阈值校验）。")
    add("")
    exempt_categories = ("format_invariant", "operational_limit", "mechanical_pixel",
                         "sentinel_or_guard")
    for category in exempt_categories:
        category_rules = [item for item in exemptions if item["category"] == category]
        add(f"#### 6.2.{exempt_categories.index(category) + 1} "
            f"{category}（{len(category_rules)} 条）")
        add("")
        rows = [
            [
                f"`{item['rule_id']}`",
                f"`{item['value']}`",
                item["source"],
                item["reason"],
            ]
            for item in category_rules
        ]
        lines.extend(_table(["rule_id", "value", "source", "reason"], rows))
        add("")
    add(f"## 7. 样本引用映射（{len(references)} 行）")
    add("")
    reason_rows = [
        [reason, count] for reason, count in samples["unmapped_reason_counts"].items()
    ]
    if reason_rows:
        add("未映射原因分布：")
        add("")
        lines.extend(_table(["reason", "行数"], reason_rows))
        add("")
    rows = []
    for reference in references:
        mapped = ", ".join(f"`{rule_id}`" for rule_id in reference["mapped_rule_ids"])
        if reference["mapping"] == "unmapped":
            mapping = f"unmapped: {reference['unmapped_reason']}"
        else:
            mapping = f"{reference['mapping']}: {mapped}"
        rows.append(
            [
                reference["id"],
                f"{reference['file']}:{reference['line']}",
                ", ".join(reference["sample_names"]) or "—",
                ", ".join(reference["tags"]) or "—",
                mapping,
            ]
        )
    lines.extend(_table(["id", "source", "sample_names", "tags", "mapping / reason"], rows))
    add("")
    add("## 8. 未覆盖 / 豁免 / 风险")
    add("")
    add(out["reason"])
    add("")
    item_rows = []
    for item in out["items"]:
        extra = "—"
        if item.get("values") is not None:
            extra = f"{item['rows']}×{item['row_fields']}={item['values']}"
        item_rows.append(
            [f"`{item['symbol']}`", item["kind"], extra, item["detail"], item["source"]]
        )
    if item_rows:
        lines.extend(_table(["symbol", "kind", "值", "说明", "source"], item_rows))
        add("")
    add("未覆盖/限制：")
    add("")
    for note in out["not_covered"]:
        add(f"- {note}")
    add(f"- registry 是 {registry['snapshot_date']} 快照：`include/aiaomr/skeleton/api.hpp`、"
        "`include/aiaomr/measure/api.hpp`、`configs/measure.toml`、constexpr 或源码样本引用变化"
        "都会让 checker 报 drift，需重跑 `--build`；并行改动期间以合并后的树重建为准。")
    add("- 自动分类只按名字与显式豁免表，不判断规则语义；measure 单位按后缀/字段名/注释推断，"
        "`unrecorded` 不编造；`comment_only` 证据不等于标定成立。")
    add("- 回滚：registry/脚本/文档均为离线数据与工具，不参与运行判定；删除本组文件不影响运行时。")
    add("")
    add("## 9. 复现与校验")
    add("")
    add("```powershell")
    add("python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json")
    add("python tools/calibration_registry.py --build")
    add("python tools/calibration_registry.py --render")
    add("python tools/check_calibration_registry.py --verbose")
    add("python tools/check_calibration_registry.py --strict-evidence")
    add("python tools/calibration_evidence.py")
    add(".venv\\Scripts\\python.exe -m pytest python/aiaomr_assess/tests -q")
    add("python tools/check_spec_counts.py")
    add("```")
    add("")
    add("`check_calibration_registry.py` 退出码：0 通过（非 strict 模式缺 measured/owner/"
        "selection 只 warn）；1 校验失败；2 环境/解析错误。`--strict-evidence` 是 C4 证据准入门（与 C1 无关）："
        "基线（`tools/calibration_evidence_manifest.json`）内 default/unit 未变的 legacy 规则"
        "按只减不增预算放行；新/改规则必须 measured 分布或显式几何推导 + owner + "
        "selection_method；`comment_only`/`uncalibrated` 不得作为新默认门；unit=px 规则/豁免、"
        "px 清单 legacy 预算超出即 fail。已接入 ctest health："
        "`aiaomr_add_health_test(health_calibration_registry tools/check_calibration_registry.py "
        "ARGS --strict-evidence)`。")
    add("")
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# JSON 读写与 CLI
# ---------------------------------------------------------------------------
def load_json(path: Path) -> dict[str, Any]:
    return json.loads(read_text(path))


def dump_json(data: dict[str, Any]) -> str:
    # Generated artifact: keep it single-line so registry diffs do not dominate
    # line counts; docs/spec/calibration_registry.md is the human-readable view.
    return json.dumps(data, ensure_ascii=False, separators=(",", ":")) + "\n"


def inventory_summary(inventory: dict[str, Any]) -> str:
    thr = inventory["thresholds"]
    mthr = inventory["measure_thresholds"]
    ce = inventory["constexpr"]
    samples = inventory["sample_references"]
    out = inventory["out_of_scope"]
    oos = ", ".join(
        f"{item['symbol'].split('::')[-1]} kind={item['kind']} "
        f"rows={item.get('rows')} values={item.get('values')}"
        for item in out["items"]
    )
    return "\n".join(
        [
            (
                f"thresholds: groups={thr['groups']} keys={thr['keys']} "
                f"config_exposed={thr['config_exposed_keys']} internal={thr['internal_keys']}"
            ),
            (
                f"measure_thresholds: structures={mthr['structures']} groups={mthr['groups']} "
                f"keys={mthr['keys']} config_exposed={mthr['config_exposed_keys']} "
                f"unregistered_members={mthr['unregistered_members']} "
                f"unregistered_values={mthr['unregistered_values']} "
                f"unit_unrecorded={mthr['unit_unrecorded']}"
            ),
            (
                f"constexpr: occurrences={ce['occurrences']} unique_names={ce['unique_names']} "
                f"registered={ce['registered_occurrences']} exempt={ce['exempt_occurrences']} "
                f"unclassified={ce['unclassified']} "
                f"(src_only={ce['src_only']['occurrences']} "
                f"api_only={ce['api_only']['occurrences']})"
            ),
            (
                f"sample_refs: lines={samples['lines']} mapped={samples['mapped_lines']} "
                f"unmapped={samples['unmapped_lines']} "
                f"mapped_rules={samples['mapped_rule_count']} "
                f"sample_name_lines={samples['sample_name_lines']} "
                f"(src_only={samples['src_only_lines']} api_only={samples['api_only_lines']})"
            ),
            f"out_of_scope: {oos}",
        ]
    )


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(
        description="C4 阈值/样本引用校准 registry：inventory / build / render（只读代码，不构建）"
    )
    parser.add_argument("--root", default=str(ROOT), help="仓库根（默认本脚本上级目录）")
    parser.add_argument("--registry", default=None, help="registry JSON 路径")
    parser.add_argument("--md", default=None, help="人读 registry md 路径")
    parser.add_argument("--inventory", default=None, help="写出 inventory JSON 的路径")
    parser.add_argument("--build", action="store_true", help="由当前树重建 registry JSON + md")
    parser.add_argument("--render", action="store_true", help="仅由 registry JSON 重生成 md")
    args = parser.parse_args(argv)
    root = Path(args.root).resolve()
    registry_path = Path(args.registry) if args.registry else root / "tools" / "calibration_registry.json"
    md_path = (
        Path(args.md) if args.md else root / "docs" / "spec" / "calibration_registry.md"
    )
    try:
        if args.render:
            registry = load_json(registry_path)
            write_text(md_path, render_markdown(registry))
            print(f"rendered {md_path}")
            return 0
        if args.build:
            existing = load_json(registry_path) if registry_path.is_file() else None
            registry = build_registry(root, existing)
            write_text(registry_path, dump_json(registry))
            write_text(md_path, render_markdown(registry))
            print(f"wrote {registry_path} and {md_path}")
            inventory = {
                "thresholds": registry["caliber"]["thresholds"],
                "measure_thresholds": registry["caliber"]["measure_thresholds"],
                "constexpr": registry["caliber"]["constexpr"],
                "sample_references": registry["caliber"]["sample_references"],
                "out_of_scope": registry["out_of_scope"],
            }
            print(inventory_summary(inventory))
            return 0
        inventory = build_inventory(root)
        if args.inventory:
            write_text(Path(args.inventory), dump_json(inventory))
            print(f"wrote {args.inventory}")
        print(inventory_summary(inventory))
        return 0
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        print(f"calibration_registry: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
