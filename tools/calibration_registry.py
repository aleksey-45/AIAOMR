#!/usr/bin/env python3
"""C4 第一阶段：冻结阈值/constexpr/样本引用口径，生成机器可读 + 人读 calibration registry。

只读代码、不构建、不跑流水线、不访问网络；登记不改变任何阈值/算法/判定。

统一口径（c4.1-2026-12-16，见 docs/spec/calibration_registry.md）：
- thresholds：`include/aiaomr/skeleton/api.hpp::SkeletonThresholds` 的 8 组 / 114 键，
  与 `tools/check_spec_counts.py::count_threshold_fields` 完全同口径（4 空格 struct 组 +
  8 空格 `type key{value};` 字段）。
- constexpr：`src/{cli,common,measure,purify,recognition,skeleton,writers}` 非测试、非生成模板
  的 `.cpp/.hpp/.h`，加上 `include/aiaomr/*/api.hpp`；非 `//` 注释行匹配
  `constexpr (double|float|int|std::size_t|int64_t|auto[ type]) k*` 的声明行
  （沿用 2026-12-14 算法审计 metrics.md 定义，并扩展到公共 api 头）。
- 样本引用：同一扫描范围内匹配
  `gallery|da_shi|hanabi|stay|yuai|kletka|night|old_man|parade|实测|cell\\d+|bar\\d+|task-\\d+|M-\\d+`
  的行（同上口径；审计 metrics.md 的旧数字只覆盖 src，本 registry 额外含 api 头）。

自动分类 constexpr：显式豁免表（格式/几何不变量、运行限制、哨兵/数值保护）之外的数值型
`k*` 常量一律登记为阈值候选；每条豁免带原因。样本引用只在“注释块紧贴已登记 constexpr 声明”
或“constexpr 行内注释”时自动映射 rule_id，其余明确标 unmapped 并给原因；证据只记录源码
注释里已有的样本名，不编造分布（p25/median 等留待 C4 后续实测）。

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

SCHEMA_VERSION = 1
CALIBER_VERSION = "c4.1-2026-12-16"
SNAPSHOT_DATE = "2026-12-16"
REGISTRY_ID = "calibration_registry"
REGISTERED_AT = SNAPSHOT_DATE
EFFECTIVE_DATE = SNAPSHOT_DATE
CODE_INTRODUCED_DATE = "unrecorded"
SELECTION_METHOD_UNRECORDED = "unrecorded"
OWNER_UNASSIGNED = "unassigned"
REPRO_CHECK = "python tools/check_calibration_registry.py"
UNIT_UNRECORDED = "unrecorded"
UNITS = ("deg", "deg^2", "px", "ratio", "score", "count", UNIT_UNRECORDED)

THRESHOLD_SOURCE = "include/aiaomr/skeleton/api.hpp"
THRESHOLD_SYMBOL = "SkeletonThresholds"
CONFIG_REL = "configs/skeleton.toml"

SRC_LAYERS = ("cli", "common", "measure", "purify", "recognition", "skeleton", "writers")
BASELINE_20261214 = {
    "date": "2026-12-14",
    "source": "docs/review/20261214_audit_evidence/metrics.md",
    "scope_note": "审计为 src-only 口径；thresholds 未在 metrics.md 单列，当前 check_spec_counts 仍为 114/8",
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
EVIDENCE_REASON_COMMENT_CONSTEXPR = (
    "仅源码注释引用样本/实测；未记录正负样本分布与选择方法（C4 第一阶段不补造分布）"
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
        "kSamples", "kReviewPageHeightRatio", "kMinPageSidePx", "kLineRowPadPx",
    }
)
SENTINEL_OR_GUARD_NAMES = frozenset(
    {"kNoEvidence", "kInf", "kFlatVariance", "kZeroAngleDeg"}
)
EXEMPT_DETAILS = {
    "kPi": "圆周率常量（数学常量）",
    "kTicksPerQuarter": "GP5 四分音符 960 ticks（格式常量）",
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
    "kLineRowPadPx": "review 行线 padding 像素（输出布局）",
    "kNoEvidence": "证据下标哨兵值",
    "kInf": "页序匹配代价哨兵值（无穷大）",
    "kFlatVariance": "数值保护 epsilon（方差≈0 判平）",
    "kZeroAngleDeg": "数值保护 epsilon（角度≈0 不旋转）",
}


def _all_exempt_names() -> dict[str, str]:
    """名字 -> 豁免类别；重复归类直接报错，避免分类歧义。"""
    mapping: dict[str, str] = {}
    for category, names in (
        ("format_invariant", FORMAT_INVARIANT_NAMES),
        ("operational_limit", OPERATIONAL_LIMIT_NAMES),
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
    """由阈值键名后缀推断单位；返回 None 表示需人工指定（当前 114 键均有后缀依据）。"""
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


def _numeric_value(raw: str, type_name: str) -> int | float:
    text = raw.strip()
    if type_name in {"int", "int64_t", "std::size_t"}:
        return int(text, 0)
    if re.fullmatch(r"[-+]?(?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?[fFlL]?", text):
        return float(text.rstrip("fFlL"))
    raise ValueError(f"非数值 constexpr 值: {raw!r} (type={type_name})")


def infer_constexpr_unit(name: str) -> str:
    """由 constexpr 名推断单位；无后缀依据时记 unrecorded（不编造单位）。"""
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
            return [], "unmapped", "api.hpp 注释：非阈值键或 out-of-scope Options 字段"
        if not file_rules:
            return [], "unmapped", "所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量）"
        return [], "unmapped", "注释块后未紧跟已登记 constexpr 声明（函数体/文件级说明）"
    if rel.startswith("include/"):
        return [], "unmapped", "api.hpp 注释：非阈值键或 out-of-scope Options 字段"
    if not file_rules:
        return [], "unmapped", "所在文件无已登记 constexpr 规则（函数体/文件级注释或内联字面量）"
    return [], "unmapped", "样本引用位于函数体/结构体字段注释，未绑定 constexpr 规则"


def collect_sample_references(
    root: Path, rules: list[dict[str, Any]], exemptions: list[dict[str, Any]]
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
# out-of-scope：measure 层的阈值型结构（已盘点、未登记）
# ---------------------------------------------------------------------------
def _struct_shape(lines: list[str], name: str) -> dict[str, Any]:
    start = lines.index(f"struct {name} {{")
    end = next(i for i in range(start + 1, len(lines)) if lines[i] == "};")
    groups: list[tuple[str, int]] = []
    for index in range(start + 1, end):
        match = re.match(r"^    struct (\w+) \{", lines[index])
        if not match:
            continue
        cursor = index + 1
        count = 0
        while not lines[cursor].startswith("    }"):
            if re.match(r"^        (?:double|int|bool|float)\s+\w+\s*\{", lines[cursor]):
                count += 1
            cursor += 1
        groups.append((match.group(1), count))
    scalar = sum(
        1
        for index in range(start + 1, end)
        if re.match(r"^    (?:double|int|bool|float)\s+\w+\s*\{", lines[index])
    )
    return {"start": start + 1, "end": end + 1, "groups": groups, "scalar_fields": scalar}


def parse_out_of_scope(root: Path) -> dict[str, Any]:
    rel = "include/aiaomr/measure/api.hpp"
    lines = read_text(root / rel).splitlines()
    items: list[dict[str, Any]] = []
    for name, kind in (
        ("AuditOptions", "options_with_thresholds"),
        ("StaffSymbolOptions", "options_with_thresholds"),
        ("RestThresholds", "thresholds"),
        ("MeasureThresholds", "thresholds"),
    ):
        shape = _struct_shape(lines, name)
        item: dict[str, Any] = {
            "symbol": f"measure::{name}",
            "kind": kind,
            "source": f"{rel}:{shape['start']}",
            "groups": len(shape["groups"]),
            "fields": shape["scalar_fields"] + sum(count for _g, count in shape["groups"]),
            "group_keys": {group: count for group, count in shape["groups"]},
        }
        if name == "RestThresholds":
            spec = _struct_shape(lines, "RestTypeSpec")
            body = lines[shape["start"] - 1:shape["end"]]
            rows = sum(1 for line in body if "RestTypeSpec{" in line)
            item["type_spec_rows"] = rows
            item["type_spec_fields"] = spec["scalar_fields"]
            item["type_spec_values"] = rows * spec["scalar_fields"]
        items.append(item)
    return {
        "reason": (
            "本阶段 thresholds 口径冻结为 SkeletonThresholds（与 tools/check_spec_counts.py 一致）；"
            "以下 measure 阈值型结构已盘点但未登记/未校验，留待 C4 第二阶段扩展口径。"
        ),
        "items": items,
        "not_covered": [
            "measure 阈值型结构（见 items；含 StaffSymbolOptions 的样本引用，未映射 rule_id）",
            "B6 rescue budget / 决策 trace 的命中统计与消融（由 B6 产出，本阶段不登记）",
            (
                "正负样本分布 p25/median、选择方法、owner 未填：源码注释只有零散实测数字"
                "（样本集/正负定义/计算脚本未固定），未整理成可复核分布，不编造"
            ),
            "ctest health 接入：cmake/Health.cmake 由 root 决定，本阶段未改",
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
    """保留人工字段：measured 证据、owner、selection_method、effective_date 等。"""
    if not old:
        return new
    evidence = old.get("evidence")
    if isinstance(evidence, dict) and evidence.get("status") == "measured":
        new["evidence"] = evidence
        new["status"] = STATUS_BY_EVIDENCE["measured"]
    for field in ("selection_method", "owner", "effective_date", "code_introduced_date",
                  "notes"):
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


def build_registry(root: Path, existing: dict[str, Any] | None = None) -> dict[str, Any]:
    """从当前树生成完整 registry；existing 仅用于保留人工字段（见文件头）。"""
    old_rules: dict[str, dict[str, Any]] = {}
    if existing:
        for section in ("threshold_groups", "threshold_rules", "constexpr_rules"):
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
    sample_result = collect_sample_references(root, constexpr_rules, exemptions)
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
        rule["status"] = STATUS_BY_EVIDENCE[rule["evidence"]["status"]]
    for rule in threshold_rules + threshold_groups:
        _merge_existing(rule, old_rules.get(rule["rule_id"]))
        rule["status"] = STATUS_BY_EVIDENCE[rule["evidence"]["status"]]

    counts = constexpr_result["counts"]
    sample_counts = sample_result["counts"]
    out_of_scope = parse_out_of_scope(root)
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
        "constexpr": {
            "scope": (
                "src/{cli,common,measure,purify,recognition,skeleton,writers} 非 tests、"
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
            "C4 第一阶段阈值/constexpr/样本引用校准 registry。数据/文档，不参与判定；"
            "阈值数值与算法未改动。机器校验：tools/check_calibration_registry.py。"
        ),
        "source_of_truth": {
            "thresholds": f"{THRESHOLD_SOURCE}::{THRESHOLD_SYMBOL}",
            "constexpr": "src 生产源码 + include/aiaomr/*/api.hpp",
            "sample_references": "src 生产源码 + include/aiaomr/*/api.hpp 注释/常量行",
            "spec_numbers": "docs/spec/skeleton_spec.md + tools/check_spec_counts.py",
            "human_doc": "docs/spec/calibration_registry.md",
        },
        "field_notes": {
            "rule_id": "全局唯一；threshold 组=cal.th.group.<g>，键=cal.th.<g>.<key>，constexpr=cal.ce.<module>.<name>，豁免=cal.ex.<module>.<name>（同文件重名加 .occN）",
            "effective_date": "本条 registry 记录登记生效日期（首次登记日）；不是阈值首次引入日期",
            "code_introduced_date": "阈值/常量在代码中的首次引入日期；未考据时 unrecorded",
            "unit": "deg=谱线间距像素；deg^2=deg 平方；px=页/裁片像素；ratio=无量纲比例；score=0..1 分数；count=个；unrecorded=源码未标明、未推断",
            "evidence.status": "none=无证据；comment_only=仅源码注释/实测描述，无分布；measured=有可复核分布（p25/median 等）",
            "evidence.distribution": "measured 时填 {p25, median, n_pos, n_neg}（均为数值）；其余为 null",
            "status": "uncalibrated（无证据）；comment_evidence（仅注释证据）；calibrated（measured 分布）；豁免项不设 status",
            "selection_method": "选择方法/协议；unrecorded 表示未记录",
            "owner": "规则责任人；unassigned 表示待认领",
            "repro": "复现/校验命令",
        },
        "caliber": caliber,
        "threshold_groups": threshold_groups,
        "threshold_rules": threshold_rules,
        "constexpr_rules": constexpr_rules,
        "constexpr_exemptions": exemptions,
        "sample_references": references,
        "out_of_scope": out_of_scope,
        "repro": {
            "inventory": "python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json",
            "build": "python tools/calibration_registry.py --build",
            "render": "python tools/calibration_registry.py --render",
            "check": REPRO_CHECK,
            "tests": ".venv\\Scripts\\python.exe -m pytest tools/tests -q",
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
    ce = caliber["constexpr"]
    samples = caliber["sample_references"]
    groups = registry["threshold_groups"]
    rules = registry["threshold_rules"]
    ce_rules = registry["constexpr_rules"]
    exemptions = registry["constexpr_exemptions"]
    references = registry["sample_references"]
    out = registry["out_of_scope"]
    status_counts = Counter(rule["status"] for rule in rules + ce_rules)
    evidence_counts = Counter(rule["evidence"]["status"] for rule in rules + ce_rules)
    units_unrecorded = sum(1 for rule in ce_rules if rule["unit"] == UNIT_UNRECORDED)
    lines: list[str] = []
    add = lines.append

    add("# 阈值校准 registry（C4 第一阶段）")
    add("")
    add("> 机器可读：`tools/calibration_registry.json`；本文件由 "
        "`python tools/calibration_registry.py --render` 生成，请勿手改。")
    add(f"> 口径版本 `{registry['caliber_version']}`，快照 `{registry['snapshot_date']}`。"
        "registry 是数据/文档，不参与判定；阈值数值与算法未改动。")
    add("")
    add("## 1. 当前覆盖（真实计数）")
    add("")
    add(f"- thresholds：{thr['groups']}/{thr['groups']} 组、{thr['keys']}/{thr['keys']} 键已登记"
        f"（与 `tools/check_spec_counts.py` 同口径；{thr['config_exposed_keys']} 键在 "
        f"`configs/skeleton.toml` 可配，{thr['internal_keys']} 键为层内常量）。")
    add(f"- constexpr：扫描 {ce['occurrences']} 条声明 / {ce['unique_names']} 个唯一名；"
        f"登记阈值候选 {ce['registered_occurrences']} 条（{ce['registered_unique_names']} 名），"
        f"豁免 {ce['exempt_occurrences']} 条（格式不变量 "
        f"{ce['exempt_by_category'].get('format_invariant', 0)}、运行限制 "
        f"{ce['exempt_by_category'].get('operational_limit', 0)}、哨兵/保护 "
        f"{ce['exempt_by_category'].get('sentinel_or_guard', 0)}），未分类 "
        f"{ce['unclassified']}。")
    add(f"- 样本引用：{samples['lines']} 行（src {samples['src_only_lines']} + include api "
        f"{samples['api_only_lines']}；含样本名 {samples['sample_name_lines']} 行 = src "
        f"{samples['sample_name_src_only_lines']} + api "
        f"{samples['sample_name_api_only_lines']}）；"
        f"映射 {samples['mapped_lines']} 行 → {samples['mapped_rule_count']} 条规则；未映射 "
        f"{samples['unmapped_lines']} 行（原因见 §6）。")
    add(f"- 证据：measured {evidence_counts.get('measured', 0)} / comment_only "
        f"{evidence_counts.get('comment_only', 0)} / none {evidence_counts.get('none', 0)}；"
        "结构化分布（p25/median 等）未填——源码注释只有零散实测数字（样本集/正负定义/"
        "计算脚本未固定），未整理成可复核分布，不编造。")
    add(f"- status：calibrated {status_counts.get('calibrated', 0)} / comment_evidence "
        f"{status_counts.get('comment_evidence', 0)} / uncalibrated "
        f"{status_counts.get('uncalibrated', 0)}；owner 全部 `{OWNER_UNASSIGNED}`，"
        f"`effective_date` 为登记生效日，阈值最初引入日期未考据"
        f"（`code_introduced_date={CODE_INTRODUCED_DATE}`）。")
    add("- 未覆盖 / 下一阶段：measure 阈值型结构（§7）、B6 rescue budget/trace、provenance "
        "补齐、checker 接入 ctest health（`cmake/Health.cmake` 由 root 决定，本阶段未改）。")
    add("")
    add("## 2. 冻结口径")
    add("")
    add("### 2.1 thresholds")
    add("")
    add(f"`{THRESHOLD_SOURCE}::{THRESHOLD_SYMBOL}` 内 4 空格缩进 `struct Group {{` 与 8 空格缩进 "
        "`type key{value};` 字段；与 `tools/check_spec_counts.py::count_threshold_fields` 同"
        "正则/同缩进/同行序（8 组 / 114 键）。单位由键名后缀推断：`_deg`→deg、`_deg2`→deg^2、"
        "`_px`→px、`_ratio/_coverage/_aspect/_tol`→ratio、`_accept/_margin`→score、"
        "`_glyphs/_accidentals`→count；当前 114 键全部可推断。")
    add("")
    add("阈值归属按计划 §8 D6：算法阈值保留 `api.hpp` 默认值（仅 22 键经 `configs/skeleton.toml` "
        "暴露），registry 只登记/校验 provenance，不承载运行值、不改配置面。")
    add("")
    add("### 2.2 constexpr")
    add("")
    add(f"扫描范围：{ce['scope']}。")
    add("")
    add(f"模式：`{ce['pattern']}`。共 {ce['occurrences']} 条声明 / {ce['unique_names']} 个唯一名"
        f"（其中 src-only {ce['src_only']['occurrences']} 条 / "
        f"{ce['src_only']['unique_names']} 名，api-only {ce['api_only']['occurrences']} 条 / "
        f"{ce['api_only']['unique_names']} 名；另有 {ce['excluded_non_numeric_lines']} 行"
        "非数值 constexpr（如 `const char*` rule_id、`std::array`/`string_view`）不在本"
        "数值口径内，未登记）。自动分类：先按显式豁免表排除"
        "格式/几何不变量、运行限制与哨兵/数值保护常量（§5.2），其余数值型 `k*` 常量一律登记为"
        "阈值候选（§5.1）；数值类型但值不可解析会报错而非静默跳过。"
        f"登记规则中 unit 可推断 {len(ce_rules) - units_unrecorded} 条、"
        f"`unrecorded` {units_unrecorded} 条（不编造单位）。")
    add("")
    add("### 2.3 样本引用")
    add("")
    add(f"同一扫描范围匹配 `{samples['pattern']}` 的行，共 {samples['lines']} 行。"
        "映射只做保守规则：constexpr 行内注释 → 该规则；注释块紧贴已登记 constexpr 声明 → 该"
        "规则；其余标 unmapped 并给原因（不猜测关联，不强行全量迁注释）。")
    add("")
    add("### 2.4 与 2026-12-14 审计快照对比")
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
        "`check_spec_counts.py` 的 SkeletonThresholds 口径，不混入 measure 的 Options/"
        "Thresholds 结构。")
    add("")
    add("## 3. 字段与状态")
    add("")
    add("字段语义以 registry 顶层 `field_notes` 为准；要点：")
    add("")
    add("- `rule_id` 全局唯一；threshold 组 `cal.th.group.<g>`、键 `cal.th.<g>.<key>`、"
        "constexpr `cal.ce.<module>.<name>`、豁免 `cal.ex.<module>.<name>`（同文件重名追加 "
        "`.occN`）。")
    add("- `source` 是生成快照的 `文件:行`；`default` 由代码现行默认值解析（不是从 registry "
        "回写代码）。")
    add("- `evidence.status`：`none` / `comment_only`（仅源码注释引用，`distribution=null`，"
        "必须给 `reason`）/ `measured`（必须有 `{p25, median, n_pos, n_neg}` 分布）。"
        "`status` 由 evidence 派生：`uncalibrated` / `comment_evidence` / `calibrated`。")
    add("- `selection_method` 当前全部 `unrecorded`；`owner` 当前全部 `unassigned`；"
        "`effective_date` 为 registry 登记生效日，`code_introduced_date=unrecorded`。")
    add("- `repro`：`python tools/check_calibration_registry.py`（校验命令）。")
    add("")
    add("## 4. thresholds（SkeletonThresholds，8 组 / 114 键）")
    add("")
    add(f"源码：`{THRESHOLD_SOURCE}`。全部 {thr['keys']} 键 `evidence.status=none`、"
        f"`status=uncalibrated`（无样本引用、未做分布标定）；组级规则同。`config_key` 为 "
        "`configs/skeleton.toml` 实际键（22 键可配）。")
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
    add("## 5. constexpr 自动分类")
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
    add(f"### 5.1 已登记阈值候选（{len(ce_rules)} 条）")
    add("")
    add("默认单位按名字后缀推断；`unrecorded` 表示源码未标明单位（未编造）。"
        "证据只来自 §6 的注释映射。")
    add("")
    for layer in [name for name in SRC_LAYERS] + ["api"]:
        layer_rules = [rule for rule in ce_rules if rule["layer"] == layer]
        if not layer_rules:
            continue
        add(f"#### 5.1 {layer}（{len(layer_rules)} 条）")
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
    add(f"### 5.2 豁免（{len(exemptions)} 条）")
    add("")
    add("豁免由脚本内显式名字表分类；`reason` 逐条记录（未登记为阈值候选，不参与阈值校验）。")
    add("")
    for category in ("format_invariant", "operational_limit", "sentinel_or_guard"):
        category_rules = [item for item in exemptions if item["category"] == category]
        add(f"#### 5.2.{('format_invariant', 'operational_limit', 'sentinel_or_guard').index(category) + 1} "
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
    add(f"## 6. 样本引用映射（{len(references)} 行）")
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
    add("## 7. 未覆盖 / 豁免 / 风险")
    add("")
    add(out["reason"])
    add("")
    items = out["items"]
    rows = []
    for item in items:
        extra_text = ""
        if item["symbol"].endswith("RestThresholds"):
            extra_text = f"{item['type_spec_rows']}×{item['type_spec_fields']}="
            extra_text += f"{item['type_spec_values']} RestTypeSpec values"
        rows.append(
            [
                f"`{item['symbol']}`",
                item["kind"],
                item["groups"],
                item["fields"],
                extra_text or "—",
                item["source"],
            ]
        )
    lines.extend(_table(["symbol", "kind", "groups", "fields", "extra", "source"], rows))
    add("")
    add("未覆盖/限制：")
    add("")
    for note in out["not_covered"]:
        add(f"- {note}")
    add("- registry 是 2026-12-16 快照：`api.hpp` 阈值/constexpr 或源码样本引用变化都会让 "
        "checker 报 drift，需重跑 `--build`；并行改动期间以合并后的树重建为准。")
    add("- 自动分类只按名字与显式豁免表，不判断规则语义；`comment_only` 证据不等于标定成立。")
    add("- 回滚：registry/脚本/文档均为离线数据与工具，不参与运行判定；删除本组文件不影响运行时。")
    add("")
    add("## 8. 复现与校验")
    add("")
    add("```powershell")
    add("python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json")
    add("python tools/calibration_registry.py --build")
    add("python tools/calibration_registry.py --render")
    add("python tools/check_calibration_registry.py --verbose")
    add(".venv\\Scripts\\python.exe -m pytest tools/tests -q")
    add("python tools/check_spec_counts.py")
    add("```")
    add("")
    add("`check_calibration_registry.py` 退出码：0 通过（缺 provenance 只 warn；`--strict-evidence` "
        "则 fail）；1 校验失败；2 环境/解析错误。当前未接入 ctest health；建议 root 在 "
        "`cmake/Health.cmake` 增加 `aiaomr_add_health_test(health_calibration_registry "
        "tools/check_calibration_registry.py)`（合并后树稳定时）。")
    add("")
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# JSON 读写与 CLI
# ---------------------------------------------------------------------------
def load_json(path: Path) -> dict[str, Any]:
    return json.loads(read_text(path))


def dump_json(data: dict[str, Any]) -> str:
    return json.dumps(data, ensure_ascii=False, indent=2) + "\n"


def inventory_summary(inventory: dict[str, Any]) -> str:
    thr = inventory["thresholds"]
    ce = inventory["constexpr"]
    samples = inventory["sample_references"]
    out = inventory["out_of_scope"]
    oos = ", ".join(
        f"{item['symbol'].split('::')[-1]} groups={item['groups']} fields={item['fields']}"
        for item in out["items"]
    )
    return "\n".join(
        [
            (
                f"thresholds: groups={thr['groups']} keys={thr['keys']} "
                f"config_exposed={thr['config_exposed_keys']} internal={thr['internal_keys']}"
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
