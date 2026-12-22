"""休止符指标工具（从 rests.py 拆出）。"""
from __future__ import annotations

from collections import Counter
from typing import Any

from ..measure import measure_expected as measure_expected_loader
from ..skeleton import skeleton as skeleton_mod
from .rests_dump import (
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
    TAB_PAD_DEG,
    RestDump,
    _box,
    base_kind_from_ticks,
    nominal_kind_from_duration,
)


def expected_rest_cells(expected: dict[str, Any]) -> dict[int, dict[str, Any]]:
    """每显示格的 expected rests：基类型 + full_bar + 来源 tick/duration。

    kind 优先用 truth nominal `duration`（tuplet/grace/附点仍按基类型）；旧 expected 无
    `duration` 时回退 `duration_ticks` 反推。full-bar 仍按 ticks 与拍号判定。
    """
    cells: dict[int, dict[str, Any]] = {}
    for cell in measure_expected_loader.expected_cells(expected):
        index = int(cell.get("index", 0))
        multi_rest = int(cell.get("multi_rest_count", 1) or 1) > 1
        bar_ticks = int(cell.get("bar_ticks", 0) or 0)
        beats = [beat for beat in (cell.get("beats") or []) if isinstance(beat, dict)]
        rests: list[dict[str, Any]] = []
        if not multi_rest:
            rest_beats = [beat for beat in beats if bool(beat.get("rest"))]
            sole_rest = len(beats) == 1 and len(rest_beats) == 1
            for beat in rest_beats:
                duration = int(beat.get("duration_ticks", 0) or 0)
                nominal = nominal_kind_from_duration(beat.get("duration"))
                if sole_rest and bar_ticks > 0 and duration == bar_ticks:
                    kind: str | None = "whole"
                    full_bar = True
                elif nominal is not None:
                    kind = nominal
                    full_bar = False
                else:
                    kind = base_kind_from_ticks(duration)
                    full_bar = False
                rests.append({
                    "kind": kind,
                    "duration_ticks": duration,
                    "tick": int(beat.get("tick", 0) or 0),
                    "full_bar": full_bar,
                })
        cells[index] = {"rests": rests, "multi_rest": multi_rest, "bar_ticks": bar_ticks}
    return cells


def actual_rest_cells(rest_dump: RestDump) -> dict[int, dict[str, Any]]:
    """dump 的实际休止：每格 rests/abstain（kind 已归一化，无法识别记 None）。"""
    return {int(cell["index"]): cell for cell in rest_dump.cells}


def _crop_geometry(skeleton_dump: skeleton_mod.SkeletonDump | None) -> dict[int, dict[str, Any]]:
    """每格休止裁片几何：宽（px）与 deg。宽度优先取裁片 PNG 实际宽。"""
    geometry: dict[int, dict[str, Any]] = {}
    if skeleton_dump is None:
        return geometry
    for measure in skeleton_dump.measures:
        try:
            index = int(measure.get("index", 0))
        except (TypeError, ValueError):
            continue
        width: int | None = None
        box = _box(measure.get("box"))
        if box is not None:
            width = box[2] - box[0]
        png = skeleton_dump.dump_dir / f"measure_{index}.crop.png"
        if png.is_file():
            size = skeleton_mod._png_size(png)
            if size is not None and size[0] > 0:
                width = int(size[0])
        deg: float | None
        try:
            deg = float(measure.get("deg"))
        except (TypeError, ValueError):
            deg = None
        geometry[index] = {"width": width, "deg": deg}
    return geometry


def _metric(status: str, *, gate: bool = False, actual: Any = None, expected: Any = None,
            value: Any = None, observed: str | None = None,
            detail: str = "") -> dict[str, Any]:
    payload: dict[str, Any] = {"status": status, "gate": gate, "detail": detail}
    if observed is not None:
        payload["observed"] = observed
    if actual is not None or expected is not None:
        payload["actual"] = actual
        payload["expected"] = expected
    if value is not None:
        payload["value"] = value
    return payload


def _prf_multiset(expected: Counter, actual: Counter) -> tuple[float, int, int, int]:
    tp = sum(min(count, actual[key]) for key, count in expected.items())
    fn = sum(expected.values()) - tp
    fp = sum(actual.values()) - tp
    precision = tp / (tp + fp) if (tp + fp) else 1.0
    recall = tp / (tp + fn) if (tp + fn) else 1.0
    denominator = precision + recall
    f1 = (2 * precision * recall / denominator) if denominator else 0.0
    return f1, tp, fp, fn


def _ratio_observed(value: float, threshold: float, *, at_least: bool = True) -> str:
    ok = value >= float(threshold) if at_least else value <= float(threshold)
    return STATUS_PASS if ok else STATUS_FAIL


def _pending_metrics(detail: str, *, gated: bool) -> dict[str, dict[str, Any]]:
    metrics: dict[str, dict[str, Any]] = {}
    for name in ("rest_glyph_f1", "rest_cell_exact", "rest_fabrication",
                 "whole_half_confusion", "rest_tab_clear", "rest_coverage",
                 "rest_abstain_rate", "rests"):
        is_count = name == "rests"
        metrics[name] = _metric(
            STATUS_PENDING if gated and not is_count else STATUS_RECORD,
            gate=gated and not is_count, observed=STATUS_PENDING,
            detail=f"{detail}（pending）")
    return metrics


def _tab_clear_check(expected_indexes: set[int], actual_by_index: dict[int, dict[str, Any]],
                     measure_dump, skeleton_dump) -> dict[str, Any]:
    """输出休止框 x±0.35deg 是否压到 TAB 列中心 / TAB evidence 框。"""
    violations: list[dict[str, Any]] = []
    total = 0
    columns_checked = 0
    evidence_checked = 0
    fully_verified = 0
    unverified_columns = 0
    geometry = _crop_geometry(skeleton_dump)
    measure_cells = measure_dump.by_index() if measure_dump is not None else {}
    for index in sorted(expected_indexes):
        cell = actual_by_index.get(index)
        if cell is None:
            continue
        measure_cell = measure_cells.get(index)
        geo = geometry.get(index) or {}
        width = geo.get("width")
        deg = geo.get("deg")
        for rest in cell["rests"]:
            total += 1
            box = rest.get("box")
            if box is None:
                unverified_columns += 1
                continue
            pad = TAB_PAD_DEG * deg if isinstance(deg, (int, float)) and deg > 0 else 0.0
            x0 = float(box[0]) - pad
            x1 = float(box[2]) + pad
            column_ok = isinstance(width, int) and width > 0 and measure_cell is not None
            evidence_ok = measure_cell is not None
            reasons: list[dict[str, Any]] = []
            if column_ok:
                columns_checked += 1
                for column in measure_cell["columns"]:
                    try:
                        column_x = float(column.get("x_ratio", 0.0) or 0.0) * width
                    except (TypeError, ValueError):
                        continue
                    if x0 <= column_x <= x1:
                        reasons.append({"reason": "tab_column",
                                        "column_x": round(column_x, 2)})
                        break
            else:
                unverified_columns += 1
            if evidence_ok:
                evidence_checked += 1
                for evidence in measure_cell["evidence"]:
                    evidence_box = _box(evidence.get("box"))
                    if evidence_box is None:
                        continue
                    if evidence_box[2] >= x0 and evidence_box[0] <= x1:
                        reasons.append({"reason": "tab_evidence",
                                        "evidence_box": evidence_box})
                        break
            if column_ok and evidence_ok:
                fully_verified += 1
            if reasons:
                violations.append({
                    "cell": index,
                    "rest_box": list(box),
                    "x_range": [round(x0, 2), round(x1, 2)],
                    "reasons": reasons,
                })
    limitation = ""
    if total and unverified_columns:
        limitation = (f"{unverified_columns}/{total} 个输出休止缺 crop 宽/裁片，列中心未验证"
                      "（只查了 evidence 重叠；不算 tab_clear 通过）")
    elif total == 0:
        limitation = "没有输出休止可检查"
    return {
        "violations": violations,
        "rests_total": total,
        "columns_checked": columns_checked,
        "evidence_checked": evidence_checked,
        "fully_verified": fully_verified,
        "unverified_columns": unverified_columns,
        "limitation": limitation,
    }
