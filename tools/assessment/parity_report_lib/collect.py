"""按 unit 收集指标并合并成 parity 分组。"""

from __future__ import annotations

from pathlib import Path
from typing import Any

import numpy as np

from .metrics import (
    MetricBag,
    _line_thickness_deg,
    _load_json,
    _printed_digit_heights,
    _stats,
    _tab_metrics,
)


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
