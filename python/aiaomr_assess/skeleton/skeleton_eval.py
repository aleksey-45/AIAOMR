"""evaluate_skeleton 硬门评测（从 skeleton.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..core import expected as expected_loader
from ..core.results import (
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
)
from ..core.results import (
    metric as _metric,
)
from .skeleton_dump import (
    SkeletonDump,
    system_cell_table,
)
from .skeleton_metrics import (
    _check_crops,
    _deterministic,
    _fatal_free,
    _multirest_counts,
    _multirest_metric,
    _printed_metric,
    _scope_measures,
    _signature_metrics,
    _structure_f1,
)


def evaluate_skeleton(expected: dict[str, Any], *,
                      truth_source: Any,
                      dump: SkeletonDump,
                      second_dump_dir: Path | None,
                      deterministic_enabled: bool,
                      exit_code: int,
                      events: list[dict[str, Any]],
                      pages: list[dict[str, Any]]) -> dict[str, Any]:
    """计算 plan §6.3 指标与门；返回 {metrics, failures, pending, status, ...}。"""
    scope = expected_loader.truth_scope(expected)
    is_p_class = str(expected.get("class", "P")) == "P"
    scope_measures = _scope_measures(dump, expected)
    actual_sum = sum(_multirest_counts(scope_measures))
    expected_sum = expected_loader.expected_measure_sum(expected)
    actual_cells = len(scope_measures)
    scope_kind = scope.get("kind")
    if scope_kind == "full":
        count_detail = (f"scope=full cells={actual_cells} "
                        f"sum(multi_rest_count)={actual_sum} expected={expected_sum}")
    else:
        count_detail = (f"scope=printed {scope.get('printed_from')}–"
                        f"{scope.get('printed_to')} cells={actual_cells} "
                        f"sum={actual_sum} expected={expected_sum}")
    measure_count_status = STATUS_PASS if actual_sum == expected_sum else STATUS_FAIL
    metrics: dict[str, dict[str, Any]] = {
        "measure_count": _metric(measure_count_status, gate=True,
                                 actual=actual_sum, expected=expected_sum,
                                 detail=count_detail),
    }

    expected_systems = expected_loader.expected_systems(expected)
    if not expected_systems:
        pending_count_detail = ("expected 图面布局未冻结（pages/systems=null，等人工逐系统表）；"
                                "system_count 只记录 dump 值")
        metrics["system_count"] = _metric(
            STATUS_PENDING, gate=False, actual=len(dump.systems), expected=None,
            detail=f"dump systems={len(dump.systems)}；{pending_count_detail}")
        metrics["system_cells"] = _metric(
            STATUS_PENDING, gate=False,
            actual=[int(system["cells"]) for system in system_cell_table(dump)],
            expected=None,
            detail=f"{pending_count_detail}（dump 格数合计={len(dump.measures)}）")
        mismatches: list[dict[str, Any]] = []
        table = system_cell_table(dump)
    else:
        metrics["system_count"] = _metric(
            STATUS_PASS if len(dump.systems) == len(expected_systems) else STATUS_FAIL,
            gate=False, actual=len(dump.systems), expected=len(expected_systems),
            detail=f"dump systems={len(dump.systems)} expected={len(expected_systems)}（记录项）")
        table = system_cell_table(dump)
        mismatches = []
        for actual_system, expected_system in zip(table, expected_systems):
            actual_count = int(actual_system["cells"])
            expected_count = int(expected_system["display_cells"])
            if actual_count != expected_count:
                delta = actual_count - expected_count
                mismatches.append({
                    "system": int(actual_system["system"]),
                    "page": int(actual_system["page"]),
                    "actual": actual_count,
                    "expected": expected_count,
                    "delta": delta,
                    "kind": "over_cut" if delta > 0 else "under_cut",
                    "suspect_cells": actual_system["suspect_cells"],
                })
        metrics["system_cells"] = _metric(
            STATUS_PASS if not mismatches else STATUS_FAIL, gate=False,
            actual=[int(system["cells"]) for system in table],
            expected=[int(system["display_cells"]) for system in expected_systems],
            detail=(f"逐系统格数一致（{len(table)} 系统）" if not mismatches else
                    f"{len(mismatches)} 个系统格数不符: " + ", ".join(
                        f"sys{item['system']} {item['actual']}vs{item['expected']}"
                        f"({item['delta']:+d})" for item in mismatches[:8])))

    metrics["structure_f1"] = _structure_f1(dump, expected)
    metrics.update(_signature_metrics(dump, expected, gate=is_p_class))
    metrics["multirest_exact"] = _multirest_metric(dump, expected, scope_measures, truth_source)
    metrics["crop_ok"] = _check_crops(dump, pages)
    metrics["deterministic"] = _deterministic(dump, second_dump_dir, deterministic_enabled)
    metrics["fatal_free"] = _fatal_free(dump, exit_code, events)
    metrics["printed_coverage"] = _printed_metric(dump, expected, scope_measures, truth_source)

    # 整页记录项（不进硬门）：printed_range 单元的 truth 只覆盖一段，整页差异只记录。
    full_page = expected_loader.expected_full_page(expected)
    layout_systems = expected_loader.expected_systems(expected)
    if not layout_systems and scope_kind == "full":
        # 图面布局未冻结时，整页格数目标仍可由 truth 语义给出（显示格总数）。
        full_cells_expected = expected_loader.expected_scope_display_cells(expected)
        full_sum_expected = expected_sum
    elif scope_kind == "full":
        full_cells_expected = (sum(int(system["display_cells"]) for system in layout_systems)
                               if layout_systems else full_page.get("display_cells"))
        full_sum_expected = expected_sum
    else:
        full_cells_expected = full_page.get("display_cells")
        full_sum_expected = full_page.get("sum_multi_rest", full_page.get("measure_sum"))
    full_cells_actual = len(dump.measures)
    full_sum_actual = sum(_multirest_counts(dump.measures))
    metrics["full_page_display_cells"] = _metric(
        STATUS_PASS if full_cells_actual == full_cells_expected else STATUS_FAIL, gate=False,
        actual=full_cells_actual, expected=full_cells_expected,
        detail=f"整页显示格 dump={full_cells_actual} expected={full_cells_expected}（记录项）")
    metrics["full_page_measure_sum"] = _metric(
        STATUS_PASS if full_sum_actual == full_sum_expected else STATUS_FAIL, gate=False,
        actual=full_sum_actual, expected=full_sum_expected,
        detail=f"整页 sum(multi_rest_count) dump={full_sum_actual} "
               f"expected={full_sum_expected}（记录项，不进硬门）")

    failures: list[str] = []
    pending: list[str] = []
    for name, metric in metrics.items():
        if not metric.get("gate"):
            continue
        status = metric.get("status")
        if status == STATUS_FAIL:
            failures.append(
                f"{name}: actual={metric.get('actual', metric.get('value'))} "
                f"expected={metric.get('expected')} :: {metric.get('detail', '')}")
        elif status == STATUS_PENDING:
            pending.append(f"{name}: {metric.get('detail', '')}")
    if failures:
        status = STATUS_FAIL
    elif pending:
        status = STATUS_PENDING
    else:
        status = STATUS_PASS

    informational_pending: list[str] = []
    for item in dump.pending:
        name = item.split(":", 1)[0].strip()
        base = name.split(".", 1)[0]
        metric = metrics.get(name) or metrics.get(base)
        if isinstance(metric, dict) and metric.get("gate") \
                and metric.get("status") == STATUS_PENDING:
            # gate 阻塞项已由 gated metrics 循环写入 pending（同一 metric，不重复列）。
            continue
        informational_pending.append(item)
    known_prefixes = {item.split(":", 1)[0].strip() for item in informational_pending}
    for name, metric in metrics.items():
        if metric.get("gate"):
            continue
        if metric.get("status") == STATUS_PENDING or metric.get("observed") == STATUS_PENDING:
            if name in known_prefixes:
                continue
            informational_pending.append(f"{name}: {metric.get('detail', '')}")
            known_prefixes.add(name)

    false_cells = [
        {"system": mismatch["system"], "measure_index": cell["measure_index"],
         "width": cell["width"]}
        for mismatch in mismatches
        for cell in mismatch["suspect_cells"]
    ]
    return {
        "status": status,
        "metrics": metrics,
        "failures": failures,
        "pending": pending,
        "informational_pending": informational_pending,
        "system_cells": table,
        "system_cell_mismatches": mismatches,
        "false_cells": false_cells,
        "printed_coverage": metrics["printed_coverage"].get("value", 0.0),
        "marks": {
            "barlines": len(dump.marks.get("barlines") or []),
            "repeat_counts": len(dump.marks.get("repeat_counts") or []),
            "endings": len(dump.marks.get("endings") or []),
            "multi_rests": len(dump.marks.get("multi_rests") or []),
            "navigations": len(dump.marks.get("navigations") or []),
        },
        "wired": dict(dump.wired),
        "pages": len(pages) if pages else len({int(system.get("page", 0)) for system in dump.systems}),
        "systems": len(dump.systems),
        "measures": len(dump.measures),
    }
