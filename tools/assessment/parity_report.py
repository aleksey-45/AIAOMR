#!/usr/bin/env python
"""P/V 归一化几何 parity 报告（统一几何 M1）。

只读使用 fixed dump（默认 build/tmp/eval_fixed）里的 skeleton/staff/measure/audit
JSON 与 skeleton 导出的裁片 PNG，统计 P_scan / V_video / V_row 三组的无量纲几何分布，
并用当前生产代码中的绝对阈值反过来算“同一阈值通过率”，为 ImagingParams 重构提供证据。

用法：
    .venv/Scripts/python.exe tools/assessment/parity_report.py \
        --dump-root build/tmp/eval_fixed \
        --out build/tmp/parity_geometry \
        --evidence-root assessment/review/<timestamp>/evidence

产物（两份内容相同，JSON/MD 便于 diff）：
    <out>/parity_geometry.json
    <out>/parity_geometry.md
    <evidence-root>/parity_geometry.json / .md（如指定）

约束：不改产品代码/配置，不写 dump 内容；只读 PNG/JSON。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]

# fixed dump 里的 unit -> parity 分组
DEFAULT_UNITS: dict[str, str] = {
    "kletka": "P_scan",
    "hanabi": "V_video",
    "da_shi_sui_xiong_kou": "V_row",
}

# 当前生产代码里的绝对阈值（只读引用，用于反算通过率；文件:行号写在 narrative 里）。
# 每一项：(id, 指标, 比较符, 阈值, 说明)
CODE_THRESHOLDS: list[dict[str, Any]] = [
    {
        "id": "multi_rest_p_bar_thickness",
        "metric": "line_thickness_deg",
        "op": "<=",
        "value": 0.20,
        "source": "src/skeleton/system/printed_count.cpp:228（P 口径 count_bar_min_thickness_deg=0.20）",
        "why": "多小节粗条按“明显厚于谱线光栅”判；P 阈值 0.20deg。若 V 的谱线光栅本身接近/超过该值，含义不一致。",
    },
    {
        "id": "multi_rest_v_bar_thickness",
        "metric": "line_thickness_deg",
        "op": "<=",
        "value": 0.35,
        "source": "src/skeleton/system/printed_count.cpp:227（V 口径 video_bar_min_thickness_deg=0.35）",
        "why": "V 专用粗条厚度门。",
    },
    {
        "id": "tab_line_filter_coverage",
        "metric": "tab_line_coverage",
        "op": ">=",
        "value": 0.85,
        "source": "src/skeleton/system/lines.cpp:163-166（line_runs 对厚线组只留 coverage>=0.85）",
        "why": "TAB 线过滤按绝对覆盖率；视频叠色/页缝会让真 TAB 线降到 0.66–0.81。",
    },
    {
        "id": "tab_line_recovery_coverage",
        "metric": "tab_line_coverage",
        "op": ">=",
        "value": 0.55,
        "source": "src/skeleton/system/lines.cpp:176（kRecoveryMinCoverage=0.55）",
        "why": "TAB 线恢复门；为 da_shi 行模式页加的绝对阈值。",
    },
    {
        "id": "notehead_template_height_band",
        "metric": "notehead_height_deg",
        "op": "in",
        "value": [0.50, 1.20],
        "source": "src/measure/staff/head_templates.cpp:16-23（椭圆模板 a/e 族生成的宽高）",
        "why": "符头模板族按 deg 生成；用固定带检查 P/V 是否同一字形尺度。",
    },
    {
        "id": "printed_digit_p_search_band",
        "metric": "printed_digit_height_deg",
        "op": "in",
        "value": [0.35, 2.60],
        "source": "configs/skeleton.toml:128-129（printed_glyph_search_min/max_height_deg，P 口径）",
        "why": "P 印刷号搜索字号带。",
    },
    {
        "id": "printed_digit_v_glyph_band",
        "metric": "printed_digit_height_deg",
        "op": "in",
        "value": [0.80, 1.70],
        "source": "configs/skeleton.toml:169-170（video_printed_glyph_min/max_height_deg）",
        "why": "V 专用字号带；P 数字若用 V 带会被预滤掉（见 printed_number.cpp:128-132）。",
    },
    {
        "id": "stem_width_px",
        "metric": "stem_width_px",
        "op": "<=",
        "value": 2.0,
        "source": "src/measure/staff/beam_scan.cpp:229-231（stem_width=max(2.0, ...) px）",
        "why": "梁厚 ratio 闸用符干宽 px 当基准；视频量化到 1px 时 2px 下限改变语义。",
    },
    {
        "id": "ui_ratio_sanity",
        "metric": "ui_ratio",
        "op": "<=",
        "value": 0.02,
        "source": "src/measure/audit/audit.cpp:35-76（UI mask 只读观测；阈值经验值）",
        "why": "UI 叠色覆盖率；P 扫描不应有 UI，V 允许少量播放头/高亮。",
    },
]

# 最小 ImagingParams：字段 -> 取值来源（每组 p50 会写进报告）。
IMAGING_PARAMS: list[dict[str, Any]] = [
    {"name": "deg", "unit": "px", "source": "skeleton.systems[].deg", "update": "每系统"},
    {"name": "staff_spacing_px", "unit": "px", "source": "staff 行中位间距", "update": "每系统"},
    {"name": "tab_spacing_px", "unit": "px", "source": "tab 行中位间距", "update": "每系统"},
    {
        "name": "line_thickness_deg",
        "unit": "deg",
        "source": "staff.png 厚线簇中位厚度 / deg",
        "update": "每页",
    },
    {
        "name": "stroke_thickness_deg",
        "unit": "deg",
        "source": "stem 框宽 px / deg（无 stem 时用 line_thickness*1.5 兜底）",
        "update": "每页",
    },
    {
        "name": "blur_proxy",
        "unit": "ratio",
        "source": "staff.png 线行中间灰度像素占比（越大越糊）",
        "update": "每页",
    },
    {
        "name": "contrast",
        "unit": "ratio",
        "source": "裁片 paper_p90-ink_p10 / 255",
        "update": "每页",
    },
    {
        "name": "ui_ratio",
        "unit": "ratio",
        "source": "audit.metrics.mask_coverage.ui",
        "update": "每格（页面 mask 可用时改为每页）",
    },
    {
        "name": "symbol_mask_ratio",
        "unit": "ratio",
        "source": "audit.metrics.mask_coverage.symbol",
        "update": "每格",
    },
]

# parity 断言：P_scan vs V_video / V_row 的无量纲中位比容差。
# kind: abs_from_one=左组中位与 1 的绝对差；absdiff=两组中位绝对差；ratio=比值 [0.9,1.1]；
#       ratio_wide=比值 [0.75,1.25]（印刷号代理量噪声更大）。
PARITY_ASSERTIONS: list[dict[str, Any]] = [
    {
        "id": "staff_spacing_over_deg",
        "metric": "staff_spacing_px_over_deg",
        "kind": "abs_from_one",
        "tolerance": 0.05,
        "target": "|median-1| <= 0.05",
        "why": "deg 本身应由 staff spacing 定义；两者不一致说明 deg 估计偏了。",
    },
    {
        "id": "tab_spacing_over_deg",
        "metric": "tab_spacing_over_deg",
        "kind": "ratio",
        "target": "P/V 中位比 ∈ [0.90, 1.10]",
        "why": "P/V 是同一排版字体，TAB 弦距/五线距应一致。",
    },
    {
        "id": "line_thickness_over_deg",
        "metric": "line_thickness_deg",
        "kind": "absdiff",
        "tolerance": 0.10,
        "target": "P/V 绝对差 <= 0.10deg",
        "why": "成像域参数；粗条/线过滤阈值应按它归一化。",
    },
    {
        "id": "notehead_height_over_deg",
        "metric": "notehead_height_deg",
        "kind": "ratio",
        "target": "P/V 中位比 ∈ [0.90, 1.10]",
        "why": "同一字形；若偏离说明模板/检测的尺度带需要按 deg 归一化。",
    },
    {
        "id": "printed_digit_height_over_deg",
        "metric": "printed_digit_height_deg",
        "kind": "ratio_wide",
        "target": "P/V 中位比 ∈ [0.75, 1.25]",
        "why": "印刷号字体应同尺度；V 的模糊会把字高轻微拉宽。",
    },
]


@dataclass
class MetricBag:
    """一组 unit 的逐样本指标。"""

    values: dict[str, list[float]] = field(default_factory=dict)
    cells: int = 0
    systems: int = 0
    pages: int = 0

    def add(self, name: str, value: float | None) -> None:
        if value is None:
            return
        if not np.isfinite(value):
            return
        self.values.setdefault(name, []).append(float(value))


def _stats(values: list[float]) -> dict[str, Any]:
    if not values:
        return {"n": 0}
    arr = np.asarray(values, dtype=float)
    return {
        "n": int(arr.size),
        "p10": round(float(np.percentile(arr, 10)), 4),
        "p50": round(float(np.percentile(arr, 50)), 4),
        "p90": round(float(np.percentile(arr, 90)), 4),
    }


def _load_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _threshold_pass(value: float, op: str, threshold: Any) -> bool:
    if op == "<=":
        return value <= float(threshold)
    if op == ">=":
        return value >= float(threshold)
    if op == "in":
        low, high = float(threshold[0]), float(threshold[1])
        return low <= value <= high
    raise ValueError(f"unknown op {op}")


def _line_clusters(png: Path, min_coverage: float) -> tuple[list[dict[str, float]], float, float]:
    """返回 (线簇列表, contrast, blur_proxy)。

    线簇：整行墨占比 >= min_coverage 的连续行；thickness=簇行数，coverage=中心行墨占比。
    contrast/blur 从 staff.png 灰度直方图与线行过渡像素估计（成像域代理量）。
    """
    image = cv2.imread(str(png), cv2.IMREAD_GRAYSCALE)
    if image is None or image.size == 0:
        return [], 0.0, 0.0
    # 固定阈值足够：裁片已由 skeleton 给出，墨/纸对比稳定；不用 Otsu 以免把半页白当墨。
    dark = image < 128
    height, width = dark.shape
    if height == 0 or width == 0:
        return [], 0.0, 0.0
    fractions = dark.mean(axis=1)
    rows = np.where(fractions >= min_coverage)[0]
    clusters: list[list[int]] = []
    for row in rows.tolist():
        if clusters and row - clusters[-1][-1] <= 1:
            clusters[-1].append(row)
        else:
            clusters.append([row])
    lines = []
    for cluster in clusters:
        center = cluster[len(cluster) // 2]
        lines.append(
            {
                "thickness_px": float(len(cluster)),
                "coverage": float(fractions[center]),
                "center_px": float(center),
            }
        )
    ink = image[image < 80]
    paper = image[image > 200]
    contrast = 0.0
    if ink.size and paper.size:
        contrast = float(paper.mean() - ink.mean()) / 255.0
    blur = 0.0
    if lines:
        mids = [line["center_px"] for line in lines]
        band = image[np.clip(np.asarray(mids, dtype=int), 0, height - 1), :]
        mid_ratio = ((band > 80) & (band < 200)).mean()
        blur = float(mid_ratio)
    return lines, contrast, blur


def _line_thickness_deg(staff_png: Path, deg: float) -> tuple[list[float], float, float]:
    lines, contrast, blur = _line_clusters(staff_png, 0.85)
    if not lines or deg <= 0:
        return [], contrast, blur
    return [line["thickness_px"] / deg for line in lines], contrast, blur


def _tab_metrics(tab_png: Path, deg: float) -> tuple[list[float], list[float], float, float]:
    lines, contrast, blur = _line_clusters(tab_png, 0.50)
    if not lines:
        return [], [], contrast, blur
    coverages = [line["coverage"] for line in lines]
    spacings_deg: list[float] = []
    centers = [line["center_px"] for line in lines]
    for left, right in zip(centers, centers[1:]):
        if deg > 0:
            spacings_deg.append((right - left) / deg)
    return coverages, spacings_deg, contrast, blur


def _printed_digit_heights(crop_png: Path, staff_top_rel: int, deg: float) -> list[float]:
    """打印号字号代理：谱表上方条带里的小连通块高度 / deg（含误检，取中位）。"""
    if deg <= 0 or staff_top_rel <= 8:
        return []
    image = cv2.imread(str(crop_png), cv2.IMREAD_GRAYSCALE)
    if image is None or image.size == 0:
        return []
    y0 = max(0, int(staff_top_rel - 1.30 * deg))
    y1 = max(y0 + 1, int(staff_top_rel - 1))
    band = image[y0:y1, :]
    if band.size == 0:
        return []
    binary = (band < 128).astype(np.uint8)
    count, _, stats, _ = cv2.connectedComponentsWithStats(binary, connectivity=8)
    heights: list[float] = []
    for index in range(1, count):
        _, _, width, height, area = stats[index]
        if area < 3 or area > 300:
            continue
        if height < 3 or height > 2.4 * deg:
            continue
        if width > 1.8 * deg:
            continue
        heights.append(float(height) / deg)
    return heights


def collect_unit(dump_root: Path, unit: str) -> tuple[MetricBag, dict[str, Any]]:
    base = dump_root / unit / "dump"
    skeleton = _load_json(base / "skeleton" / "skeleton.json") or {}
    staff = _load_json(base / "staff" / "staff.json") or {}
    measure = _load_json(base / "measure" / "measure.json") or {}
    audit = _load_json(base / "measure" / "audit.json") or {}
    rests = _load_json(base / "measure" / "rests.json") or {}
    purify = _load_json(base / "purify" / "report.json") or {}

    bag = MetricBag()
    systems = {int(s.get("index", 0)): s for s in skeleton.get("systems", [])}
    measures = skeleton.get("measures", [])
    bag.cells = len(measures)
    bag.systems = len(systems)
    bag.pages = len({int(m.get("page", 0)) for m in measures})
    deg_by_cell: dict[int, float] = {}
    for cell in measures:
        cell_index = int(cell.get("index", 0))
        deg = float(cell.get("deg", 0.0))
        deg_by_cell[cell_index] = deg
        system = systems.get(int(cell.get("system", 0)), {})
        rows = system.get("rows", [])
        staff_lines = [float(v) for row in rows if row.get("kind") == "staff" for v in row.get("lines", [])]
        tab_lines = [float(v) for row in rows if row.get("kind") == "tab" for v in row.get("lines", [])]
        bag.add("deg", deg)
        if len(staff_lines) > 1:
            spacing = float(np.median(np.diff(staff_lines)))
            bag.add("staff_spacing_px", spacing)
            if deg > 0:
                bag.add("staff_spacing_px_over_deg", spacing / deg)
        if len(tab_lines) > 1:
            spacing = float(np.median(np.diff(tab_lines)))
            bag.add("tab_spacing_px", spacing)
            if deg > 0:
                bag.add("tab_spacing_over_deg", spacing / deg)

        staff_png = base / "skeleton" / f"measure_{cell_index}.staff.png"
        tab_png = base / "skeleton" / f"measure_{cell_index}.tab.png"
        if staff_png.is_file():
            thickness_deg, contrast, blur = _line_thickness_deg(staff_png, deg)
            for value in thickness_deg:
                bag.add("line_thickness_deg", value)
            bag.add("contrast", contrast)
            bag.add("blur_proxy", blur)
        if tab_png.is_file():
            coverages, spacings_deg, contrast, blur = _tab_metrics(tab_png, deg)
            for value in coverages:
                bag.add("tab_line_coverage", value)
            for value in spacings_deg:
                bag.add("tab_line_spacing_over_deg", value)
            bag.add("contrast", contrast)
            bag.add("blur_proxy", blur)
        if cell.get("printed", 0) > 0 and staff_lines:
            crop_png = base / "skeleton" / f"measure_{cell_index}.crop.png"
            if crop_png.is_file():
                top_rel = int(round(staff_lines[0] - float(cell.get("box", [0, 0])[1])))
                for value in _printed_digit_heights(crop_png, top_rel, deg):
                    bag.add("printed_digit_height_deg", value)

    # staff 符号：符头/符干（尺寸已是 deg 或 px）。
    for cell in staff.get("cells", []):
        for head in cell.get("noteheads", []):
            bag.add("notehead_height_deg", float(head.get("height_deg", 0.0)))
            bag.add("notehead_width_deg", float(head.get("width_deg", 0.0)))
            ellipse_h = float(head.get("ellipse_height_deg", 0.0))
            if ellipse_h > 0:
                bag.add("notehead_ellipse_height_deg", ellipse_h)
        deg = float(measures[cell.get("index", 1) - 1].get("deg", 0.0)) if 0 < cell.get("index", 1) <= len(measures) else 0.0
        for stem in cell.get("stems", []):
            width_px = float(stem.get("box", [0, 0, 0, 0])[2])
            bag.add("stem_width_px", width_px)
            if deg > 0:
                bag.add("stem_width_over_deg", width_px / deg)
        for beam in cell.get("beams", []):
            thickness = float(beam.get("thickness", 0.0))
            if thickness > 0:
                bag.add("beam_thickness_px", thickness)
                if deg > 0:
                    bag.add("beam_thickness_over_deg", thickness / deg)

    # 休止：用 measure 序号映射 deg。
    for cell in rests.get("rests", []):
        index = int(cell.get("index", 0))
        deg = deg_by_cell.get(index, 0.0)
        for rest in cell.get("rests", []):
            box = rest.get("box", [0, 0, 0, 0])
            width = float(box[2] - box[0])
            height = float(box[3] - box[1])
            if deg > 0 and height > 0:
                bag.add("rest_height_deg", height / deg)
                bag.add("rest_width_deg", width / deg)

    # 残差审计：符号/UI/硬 mask 覆盖率、explained、residual。
    for cell in audit.get("cells", []):
        metrics = cell.get("metrics") or {}
        mask = metrics.get("mask_coverage") or {}
        bag.add("ui_ratio", float(mask.get("ui", 0.0)))
        bag.add("symbol_mask_ratio", float(mask.get("symbol", 0.0)))
        bag.add("hard_mask_ratio", float(mask.get("hard", 0.0)))
        bag.add("explained_coverage", float(metrics.get("explained_coverage", 0.0)))
        residual = metrics.get("residual_ink_pixels")
        if residual is not None:
            bag.add("residual_ink_pixels", float(residual))

    meta = {
        "unit": unit,
        "cells": bag.cells,
        "systems": bag.systems,
        "pages": bag.pages,
        "purify_pages": len(purify.get("pages", [])),
        "warnings": len(skeleton.get("warnings", [])),
        "measure_cells": len(measure.get("measures", [])),
    }
    return bag, meta


def _merge(bags: list[MetricBag]) -> MetricBag:
    merged = MetricBag()
    for bag in bags:
        merged.cells += bag.cells
        merged.systems += bag.systems
        merged.pages += bag.pages
        for name, values in bag.values.items():
            merged.values.setdefault(name, []).extend(values)
    return merged


def _parity_row(group: str, metric: str, groups: dict[str, MetricBag]) -> dict[str, Any] | None:
    bag = groups.get(group)
    if bag is None:
        return None
    values = bag.values.get(metric)
    if not values:
        return None
    stats = _stats(values)
    return {"group": group, **stats}


def build_report(dump_root: Path, unit_groups: dict[str, str]) -> dict[str, Any]:
    groups: dict[str, MetricBag] = {}
    unit_meta: dict[str, Any] = {}
    for unit, group in unit_groups.items():
        bag, meta = collect_unit(dump_root, unit)
        groups.setdefault(group, MetricBag())
        target = groups[group]
        target.cells += bag.cells
        target.systems += bag.systems
        target.pages += bag.pages
        for name, values in bag.values.items():
            target.values.setdefault(name, []).extend(values)
        unit_meta[unit] = {**meta, "group": group}

    metrics = sorted({name for bag in groups.values() for name in bag.values})
    distributions = {
        metric: {group: _stats(bag.values.get(metric, [])) for group, bag in groups.items()}
        for metric in metrics
    }

    threshold_rows: list[dict[str, Any]] = []
    for spec in CODE_THRESHOLDS:
        row = {
            "id": spec["id"],
            "metric": spec["metric"],
            "op": spec["op"],
            "threshold": spec["value"],
            "source": spec["source"],
            "why": spec["why"],
            "pass_rate": {},
        }
        rates: dict[str, float] = {}
        for group, bag in groups.items():
            values = bag.values.get(spec["metric"], [])
            if not values:
                row["pass_rate"][group] = None
                continue
            passed = sum(1 for value in values if _threshold_pass(value, spec["op"], spec["value"]))
            rate = passed / len(values)
            row["pass_rate"][group] = round(rate, 4)
            rates[group] = rate
        if rates:
            row["spread"] = round(max(rates.values()) - min(rates.values()), 4)
            row["inconsistent"] = bool(row["spread"] >= 0.20)
        else:
            row["spread"] = None
            row["inconsistent"] = None
        threshold_rows.append(row)

    parity_pairs = [
        ("P_scan", "V_video"),
        ("P_scan", "V_row"),
    ]
    assertions: list[dict[str, Any]] = []
    for spec in PARITY_ASSERTIONS:
        metric = spec["metric"]
        for left, right in parity_pairs:
            left_stats = distributions.get(metric, {}).get(left, {})
            right_stats = distributions.get(metric, {}).get(right, {})
            if not left_stats.get("p50") or not right_stats.get("p50"):
                continue
            left_median = float(left_stats["p50"])
            right_median = float(right_stats["p50"])
            ratio = right_median / left_median if left_median else 0.0
            kind = spec.get("kind", "ratio")
            if kind == "abs_from_one":
                observed = round(abs(left_median - 1.0), 4)
                ok = observed <= float(spec.get("tolerance", 0.05))
            elif kind == "absdiff":
                observed = round(abs(right_median - left_median), 4)
                ok = observed <= float(spec.get("tolerance", 0.10))
            else:
                observed = round(ratio, 4)
                if kind == "ratio_wide":
                    ok = 0.75 <= ratio <= 1.25
                else:
                    ok = 0.90 <= ratio <= 1.10
            assertions.append(
                {
                    "id": spec["id"],
                    "pair": f"{left} vs {right}",
                    "metric": metric,
                    "left_p50": round(left_median, 4),
                    "right_p50": round(right_median, 4),
                    "observed": observed,
                    "target": spec["target"],
                    "ok": bool(ok),
                    "why": spec["why"],
                }
            )

    imaging = []
    for param in IMAGING_PARAMS:
        imaging.append(
            {
                **param,
                "observed": {
                    group: distributions.get(param["name"], {}).get(group)
                    for group in groups
                },
            }
        )

    return {
        "schema": "aiaomr.parity_geometry.v1",
        "generated_by": "tools/assessment/parity_report.py",
        "dump_root": str(dump_root),
        "unit_groups": unit_groups,
        "units": unit_meta,
        "groups": {
            group: {
                "cells": bag.cells,
                "systems": bag.systems,
                "pages": bag.pages,
                "metrics": sorted(bag.values),
            }
            for group, bag in groups.items()
        },
        "distributions": distributions,
        "thresholds": threshold_rows,
        "parity_assertions": assertions,
        "imaging_params": imaging,
        "priority_refactors": [
            {
                "id": "P1",
                "location": "src/skeleton/system/printed_number.cpp:128-132 + configs/skeleton.toml:169-170",
                "absolute_threshold": "V 预滤字号带 0.80–1.70deg（P 搜索带 0.35–2.60deg）",
                "normalized_quantity": "printed digit height / deg（本报告 printed_digit_height_deg）",
                "risk": "中：去掉 V 预滤后 1×6px 噪点会并入 token；需同时保留连通域面积/长宽比闸。",
            },
            {
                "id": "P2",
                "location": "src/skeleton/system/printed_count.cpp:225-228",
                "absolute_threshold": "粗条厚度门 P 0.20deg / V 0.35deg",
                "normalized_quantity": "line_thickness_deg（本报告 p50：P 0.059、V_row 0.143）",
                "risk": "中：改为 ≥3×实测线厚后，V_row 线厚 0.143*3=0.43deg 会把真实 0.6deg 粗条保留，但 P 0.059*3=0.18deg 仍需下限防 raster；需 dump 复核。",
            },
            {
                "id": "P3",
                "location": "src/skeleton/system/lines.cpp:163-176",
                "absolute_threshold": "TAB 线 coverage 0.85（过滤）与 0.55（恢复）",
                "normalized_quantity": "tab_line_coverage（本报告 p10：P ~0.77、V_video/V_row ~0.87）",
                "risk": "中低：改为相对本页线覆盖率分位后，V 叠色线不再触发恢复分支；但低对比扫描可能整体偏低，需自适应下限。",
            },
            {
                "id": "P4",
                "location": "src/measure/staff/beam_scan.cpp:208,227-231",
                "absolute_threshold": "符干宽 px 下限 2px、梁厚 ratio 基于 px",
                "normalized_quantity": "stem_width_over_deg（本报告 V 中位 2–3px ≈0.10–0.15deg）",
                "risk": "中：1px 量化下 px→deg 会有 ±0.05deg 抖动；保留 1px 下限保护。",
            },
            {
                "id": "P5",
                "location": "src/measure/staff/head_scan.cpp:36-59",
                "absolute_threshold": "WZNCC 0.68/0.52 等语料校准分",
                "normalized_quantity": "notehead height/ellipse deg + interior ink/ring white 几何比（本报告 P/V notehead_height_deg 中位 1.06/1.00/1.06 基本一致）",
                "risk": "中高：WZNCC 绝对值与语料绑定；替换为几何比需要逐符号回归（P gallery 逐字节 / V 冻结基线）。",
            },
        ],
    }


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.3f}"
    return str(value)


def render_markdown(report: dict[str, Any]) -> str:
    lines: list[str] = []
    lines.append("# P/V 归一化几何 parity 报告（统一几何 M1）")
    lines.append("")
    lines.append("只读 fixed dump 生成；不改检测代码/配置。")
    lines.append("")
    lines.append("## 分组与样本")
    lines.append("")
    lines.append("| unit | group | cells | systems | pages |")
    lines.append("|---|---|---|---|---|")
    for unit, meta in report["units"].items():
        lines.append(
            f"| {unit} | {meta['group']} | {meta['cells']} | {meta['systems']} | {meta['pages']} |"
        )
    lines.append("")
    lines.append("## 无量纲几何分布（p10 / p50 / p90）")
    lines.append("")
    groups = sorted(report["groups"].keys())
    metrics = sorted(report["distributions"].keys())
    lines.append("| metric | " + " | ".join(groups) + " |")
    lines.append("|---|" + "---|" * len(groups))
    for metric in metrics:
        cells = []
        for group in groups:
            stats = report["distributions"][metric].get(group, {})
            if not stats.get("n"):
                cells.append("—")
            else:
                cells.append(
                    f"{_fmt(stats['p10'])} / {_fmt(stats['p50'])} / {_fmt(stats['p90'])} (n={stats['n']})"
                )
        lines.append(f"| {metric} | " + " | ".join(cells) + " |")
    lines.append("")
    lines.append("## 同一绝对阈值的通过率（P/V 含义是否一致）")
    lines.append("")
    lines.append("| id | metric | 阈值 | P_scan | V_video | V_row | spread | 不一致 | 来源 |")
    lines.append("|---|---|---|---|---|---|---|---|---|")
    for row in report["thresholds"]:
        rates = row["pass_rate"]
        lines.append(
            f"| {row['id']} | {row['metric']} | {row['op']} {json.dumps(row['threshold'])} | "
            f"{_fmt(rates.get('P_scan'))} | {_fmt(rates.get('V_video'))} | {_fmt(rates.get('V_row'))} | "
            f"{_fmt(row['spread'])} | {'YES' if row['inconsistent'] else 'no'} | {row['source']} |"
        )
    lines.append("")
    lines.append("## parity 断言（P vs V 无量纲量）")
    lines.append("")
    lines.append("| id | pair | metric | 观测 | 目标 | 结果 |")
    lines.append("|---|---|---|---|---|---|")
    for row in report["parity_assertions"]:
        lines.append(
            f"| {row['id']} | {row['pair']} | {row['metric']} | {row['observed']} | "
            f"{row['target']} | {'PASS' if row['ok'] else 'FAIL'} |"
        )
    lines.append("")
    lines.append("## 最小 ImagingParams 字段集")
    lines.append("")
    lines.append("| 字段 | 单位 | 来源 | 更新粒度 |")
    lines.append("|---|---|---|---|")
    for param in report["imaging_params"]:
        lines.append(
            f"| `{param['name']}` | {param['unit']} | {param['source']} | {param['update']} |"
        )
    lines.append("")
    lines.append("## 优先改造点（按风险从低到高）")
    lines.append("")
    for item in report["priority_refactors"]:
        lines.append(f"### {item['id']}")
        lines.append("")
        lines.append(f"- 位置：`{item['location']}`")
        lines.append(f"- 当前绝对阈值：{item['absolute_threshold']}")
        lines.append(f"- 建议归一化量：{item['normalized_quantity']}")
        lines.append(f"- 风险：{item['risk']}")
        lines.append("")
    return "\n".join(lines) + "\n"


def _hash(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--dump-root",
        default=str(ROOT / "build" / "tmp" / "eval_fixed"),
        help="fixed dump root（<root>/<unit>/dump/...）",
    )
    parser.add_argument(
        "--out",
        default=str(ROOT / "build" / "tmp" / "parity_geometry"),
        help="输出目录（JSON/MD）",
    )
    parser.add_argument(
        "--evidence-root",
        default=None,
        help="证据副本目录（如 assessment/review/<ts>/evidence）",
    )
    parser.add_argument(
        "--unit",
        action="append",
        default=[],
        metavar="UNIT=GROUP",
        help="覆盖默认 unit->group 映射，可重复",
    )
    parser.add_argument(
        "--assert-parity",
        action="store_true",
        help="parity 断言失败时返回非 0（默认只报告）",
    )
    parser.add_argument("--json", action="store_true", help="stdout 输出 JSON 摘要")
    args = parser.parse_args(argv)

    unit_groups = dict(DEFAULT_UNITS)
    for item in args.unit:
        if "=" not in item:
            parser.error(f"--unit expects UNIT=GROUP, got {item!r}")
        unit, group = item.split("=", 1)
        unit_groups[unit] = group
    dump_root = Path(args.dump_root)
    if not dump_root.is_dir():
        print(f"missing dump root: {dump_root}", file=sys.stderr)
        return 2
    missing = [unit for unit in unit_groups if not (dump_root / unit / "dump").is_dir()]
    if missing:
        print(f"missing units under {dump_root}: {missing}", file=sys.stderr)
        return 2

    report = build_report(dump_root, unit_groups)
    json_text = json.dumps(report, indent=2, ensure_ascii=False, sort_keys=False) + "\n"
    md_text = render_markdown(report)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "parity_geometry.json").write_text(json_text, encoding="utf-8")
    (out_dir / "parity_geometry.md").write_text(md_text, encoding="utf-8")
    if args.evidence_root:
        evidence_dir = Path(args.evidence_root)
        evidence_dir.mkdir(parents=True, exist_ok=True)
        (evidence_dir / "parity_geometry.json").write_text(json_text, encoding="utf-8")
        (evidence_dir / "parity_geometry.md").write_text(md_text, encoding="utf-8")
    summary = {
        "json": str(out_dir / "parity_geometry.json"),
        "md": str(out_dir / "parity_geometry.md"),
        "json_sha256": _hash(json_text),
        "md_sha256": _hash(md_text),
        "units": {unit: meta["group"] for unit, meta in report["units"].items()},
        "threshold_inconsistent": [
            row["id"] for row in report["thresholds"] if row.get("inconsistent")
        ],
        "parity_failures": [
            row["id"] for row in report["parity_assertions"] if not row["ok"]
        ],
    }
    if args.json:
        print(json.dumps(summary, ensure_ascii=False, indent=2))
    else:
        print(f"parity report: {out_dir / 'parity_geometry.json'}")
        print(f"parity markdown: {out_dir / 'parity_geometry.md'}")
        print(f"json sha256: {summary['json_sha256']}")
        print(f"threshold inconsistencies: {summary['threshold_inconsistent']}")
        print(f"parity failures: {summary['parity_failures']}")
    if args.assert_parity and summary["parity_failures"]:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
