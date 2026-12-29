"""evaluate_rests 硬门评测（从 rests.py 拆出）。"""
from __future__ import annotations

from collections import Counter
from typing import Any

from ..core.results import (
    STATUS_FAIL,
    STATUS_NA,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
)
from ..core.results import prf_multiset as _prf_multiset
from ..measure import measure_expected as measure_expected_loader
from ..skeleton import skeleton as skeleton_mod
from .rests_dump import (
    _LIMITATIONS,
    REST_ABLATION,
    RestDump,
    annotation_variants,
    load_rest_thresholds,
)
from .rests_metrics import (
    _metric,
    _pending_metrics,
    _ratio_observed,
    _tab_clear_check,
    actual_rest_cells,
    expected_rest_cells,
)


def evaluate_rests(expected: dict[str, Any], *,
                   rest_dump: RestDump | None,
                   rest_annotations: dict[str, Any] | None = None,
                   measure_dump=None,
                   skeleton_dump: skeleton_mod.SkeletonDump | None = None,
                   thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    """计算 rest 指标；expected.gated=true 的单元进硬门，其余不评。"""
    thresholds = thresholds or load_rest_thresholds()
    # rests.json 缺失时不把整格判失败：先记 pending，避免把“未接线”伪装成质量失败。
    gated = (not measure_expected_loader.record_only(expected)) and rest_dump is not None
    expected_cells = expected_rest_cells(expected)
    expected_indexes = set(expected_cells)
    conflicts = (expected.get("truth_conflicts") or {}).get("cells") or []
    excluded = {int(cell) for cell in conflicts}
    annotations = annotation_variants(rest_annotations, expected_indexes)

    result: dict[str, Any] = {
        "rest_ablation": REST_ABLATION,
        "gated": gated,
        "dump_present": rest_dump is not None,
        "schema": (rest_dump.schema_version if rest_dump is not None else None),
        "variant": annotations["variant"],
        "cell_variants": annotations["cell_variants"],
        "excluded_cells": sorted(excluded),
        "limitations": list(_LIMITATIONS),
        "warnings": [],
        "expected_rest_cells": len([1 for cell in expected_cells.values() if cell["rests"]]),
        "expected_rest_glyphs": sum(len(cell["rests"]) for cell in expected_cells.values()),
        "actual_rest_glyphs": 0,
        "cell_exact_ok": 0,
        "cell_exact_total": 0,
        "fabrication": 0,
        "whole_half_confusion": 0,
        "tab_clear_violations": 0,
        "abstained": 0,
        "tab_clear": {},
        "unmapped_expected": [],
        "unmapped_actual": {},
        "out_of_scope_actual_rests": 0,
        "missing_actual_cells": [],
    }
    if rest_dump is None:
        result["metrics"] = _pending_metrics(
            "rests.json 缺失（C++ rest dump 未接线/未写）；rest 指标 pending", gated=gated)
        return result

    actual_by_index = actual_rest_cells(rest_dump)
    expected_counter: Counter = Counter()
    expected_per_cell: dict[int, Counter] = {}
    for index, cell in expected_cells.items():
        per_cell: Counter = Counter()
        for rest in cell["rests"]:
            kind = rest["kind"]
            if kind is None:
                result["unmapped_expected"].append({
                    "cell": index, "duration_ticks": rest["duration_ticks"]})
                continue
            per_cell[kind] += 1
            if index not in excluded:
                expected_counter[(index, kind)] += 1
        expected_per_cell[index] = per_cell

    actual_counter: Counter = Counter()
    actual_per_cell: dict[int, Counter] = {}
    all_actual_rests = 0
    for index, cell in actual_by_index.items():
        if index not in expected_indexes:
            result["out_of_scope_actual_rests"] += len(cell["rests"])
            continue
        all_actual_rests += len(cell["rests"])
        if index in excluded:
            continue
        per_cell = Counter()
        for rest in cell["rests"]:
            kind = rest["kind"]
            if kind is None:
                raw = str(rest.get("raw_kind") or "unknown")
                result["unmapped_actual"][raw] = result["unmapped_actual"].get(raw, 0) + 1
                kind = f"unknown:{raw}"
            per_cell[kind] += 1
            actual_counter[(index, kind)] += 1
        actual_per_cell[index] = per_cell

    expected_rest_indexes = {index for index, cell in expected_cells.items() if cell["rests"]}
    scored_expected_cells = [index for index in sorted(expected_rest_indexes)
                             if index not in excluded]
    scored_expected_glyphs = sum(expected_counter.values())
    scored_actual_glyphs = sum(actual_counter.values())
    f1, tp, fp, fn = _prf_multiset(expected_counter, actual_counter)
    fabrication = sum((actual_counter - expected_counter).values())

    exact_ok = 0
    for index in scored_expected_cells:
        if expected_per_cell.get(index, Counter()) == actual_per_cell.get(index, Counter()):
            exact_ok += 1
    exact_total = len(scored_expected_cells)
    exact_value = (exact_ok / exact_total) if exact_total else 1.0

    confusion = 0
    for index in sorted(expected_indexes - excluded):
        exp = expected_per_cell.get(index, Counter())
        act = actual_per_cell.get(index, Counter())
        confusion += min(exp.get("whole", 0), act.get("half", 0))
        confusion += min(exp.get("half", 0), act.get("whole", 0))

    covered = 0
    for index in sorted(expected_rest_indexes):
        cell = actual_by_index.get(index)
        if cell is not None and cell["abstain"] is None:
            covered += 1
    coverage = (covered / len(expected_rest_indexes)) if expected_rest_indexes else 1.0

    abstained = sum(1 for index in expected_indexes
                    if (actual_by_index.get(index) or {}).get("abstain") is not None)
    total_cells = len(expected_indexes)
    abstain_rate = (abstained / total_cells) if total_cells else 0.0
    result["missing_actual_cells"] = sorted(index for index in expected_indexes
                                            if index not in actual_by_index)

    tab_clear = _tab_clear_check(expected_indexes, actual_by_index, measure_dump, skeleton_dump)
    tab_clear_violations = len(tab_clear["violations"])
    if tab_clear["rests_total"] == 0:
        tab_clear_observed = STATUS_NA
    elif not tab_clear["columns_checked"] and not tab_clear["evidence_checked"]:
        tab_clear_observed = STATUS_PENDING
    elif tab_clear["unverified_columns"] and not tab_clear["violations"]:
        # 有列未验证时 limitation 明说“不算 tab_clear 通过”：不得给 pass。
        tab_clear_observed = STATUS_PENDING
    else:
        tab_clear_observed = STATUS_PASS if tab_clear_violations == 0 else STATUS_FAIL
    if tab_clear["limitation"]:
        result["warnings"].append(tab_clear["limitation"])

    result.update({
        "actual_rest_glyphs": all_actual_rests,
        "scored_actual_rest_glyphs": scored_actual_glyphs,
        "scored_expected_rest_glyphs": scored_expected_glyphs,
        "cell_exact_ok": exact_ok,
        "cell_exact_total": exact_total,
        "fabrication": fabrication,
        "whole_half_confusion": confusion,
        "tab_clear_violations": tab_clear_violations,
        "tab_clear": tab_clear,
        "abstained": abstained,
    })

    glyph_no_data = scored_expected_glyphs == 0 and scored_actual_glyphs == 0
    exact_no_data = exact_total == 0
    coverage_no_data = len(expected_rest_indexes) == 0
    abstain_no_data = total_cells == 0
    tab_clear_no_data = tab_clear_observed == STATUS_NA
    glyph_observed = (STATUS_NA if glyph_no_data else
                      _ratio_observed(f1, thresholds["rest_glyph_f1"]))
    exact_observed = (STATUS_NA if exact_no_data else
                      _ratio_observed(exact_value, thresholds["rest_cell_exact"]))
    coverage_observed = (STATUS_NA if coverage_no_data else
                         _ratio_observed(coverage, thresholds["rest_coverage"]))
    abstain_observed = (STATUS_NA if abstain_no_data else
                        _ratio_observed(abstain_rate, thresholds["rest_abstain_rate"],
                                        at_least=False))

    def _ratio_status(observed: str, no_data: bool) -> str:
        if no_data:
            return STATUS_NA
        return observed if gated else STATUS_RECORD

    glyph_detail = (
        "无评分休止样本（scored actual=0 expected=0）：rest_glyph_f1=N/A"
        "（不按 1.0/pass 计）" if glyph_no_data else
        (f"rest_glyph_f1={f1:.3f} tp={tp} fp={fp} fn={fn}"
         f"（(cell, 基类型) 多重集；actual 评分={scored_actual_glyphs} "
         f"expected={scored_expected_glyphs}；附点归基类型）"))
    cell_detail = (
        "无 expected 休止评分格（0/0）：rest_cell_exact=N/A（不按 1.0/pass 计）"
        if exact_no_data else
        (f"休止基类型多重集完全一致的格 {exact_ok}/{exact_total}"
         "（分母=有 expected 休止且非 truth_conflicts 的格）"))
    fabrication_detail = (f"actual 有而 expected 无的休止数={fabrication}"
                          "（含 truth 无休止格上的输出；不含 truth_conflicts 格）")
    confusion_detail = (f"全/二互换数={confusion}"
                        "（同格 expected whole↔actual half / expected half↔actual whole）")
    coverage_detail = (
        "无 expected 休止格（0/0）：rest_coverage=N/A（不按 1.0/pass 计）"
        if coverage_no_data else
        f"有 expected 休止且非 abstain 的格 {covered}/{len(expected_rest_indexes)}")
    abstain_detail = (
        "无可评 expected 格（0/0）：rest_abstain_rate=N/A"
        if abstain_no_data else
        f"rest abstain={abstained}/{total_cells}（{abstain_rate:.1%}）")
    tab_clear_detail = (f"输出休止压 TAB 列/evidence 的个数={tab_clear_violations}"
                        f"（共 {tab_clear['rests_total']} 个输出休止；列检查 "
                        f"{tab_clear['columns_checked']}、evidence 检查 "
                        f"{tab_clear['evidence_checked']}、列未验证 "
                        f"{tab_clear['unverified_columns']}）")
    if tab_clear["limitation"]:
        tab_clear_detail += f"；限制：{tab_clear['limitation']}"
    if tab_clear_no_data:
        tab_clear_detail += "；无输出休止可检查（0/0）→ N/A，不按 pass 计"

    metrics: dict[str, dict[str, Any]] = {
        "rest_glyph_f1": _metric(
            _ratio_status(glyph_observed, glyph_no_data),
            gate=gated, value=None if glyph_no_data else round(f1, 4),
            actual=scored_actual_glyphs, expected=scored_expected_glyphs,
            observed=glyph_observed,
            detail=glyph_detail),
        "rest_cell_exact": _metric(
            _ratio_status(exact_observed, exact_no_data),
            gate=gated, value=None if exact_no_data else round(exact_value, 4),
            actual=exact_ok, expected=exact_total,
            observed=exact_observed,
            detail=cell_detail),
        "rest_fabrication": _metric(
            (STATUS_PASS if fabrication <= int(thresholds["rest_fabrication"])
             else STATUS_FAIL) if gated else STATUS_RECORD,
            gate=gated, actual=fabrication,
            expected=int(thresholds["rest_fabrication"]),
            observed=(STATUS_PASS if fabrication <= int(thresholds["rest_fabrication"])
                      else STATUS_FAIL),
            detail=fabrication_detail),
        "whole_half_confusion": _metric(
            (STATUS_PASS if confusion <= int(thresholds["whole_half_confusion"])
             else STATUS_FAIL) if gated else STATUS_RECORD,
            gate=gated, actual=confusion,
            expected=int(thresholds["whole_half_confusion"]),
            observed=(STATUS_PASS if confusion <= int(thresholds["whole_half_confusion"])
                      else STATUS_FAIL),
            detail=confusion_detail),
        "rest_tab_clear": _metric(
            STATUS_NA if tab_clear_no_data else (
                tab_clear_observed if gated else STATUS_RECORD),
            gate=gated, actual=tab_clear_violations,
            expected=int(thresholds["rest_tab_clear"]), observed=tab_clear_observed,
            detail=tab_clear_detail),
        "rest_coverage": _metric(
            _ratio_status(coverage_observed, coverage_no_data),
            gate=gated, value=None if coverage_no_data else round(coverage, 4),
            actual=covered, expected=len(expected_rest_indexes),
            observed=coverage_observed,
            detail=coverage_detail),
        "rest_abstain_rate": _metric(
            _ratio_status(abstain_observed, abstain_no_data),
            gate=gated, value=None if abstain_no_data else round(abstain_rate, 4),
            actual=abstained, expected=total_cells,
            observed=abstain_observed,
            detail=abstain_detail),
        "rests": _metric(
            STATUS_RECORD, gate=False, actual=all_actual_rests,
            expected=sum(len(cell["rests"]) for cell in expected_cells.values()),
            detail=(f"dump 输出休止 {all_actual_rests}（含 truth_conflicts 格 "
                    f"{all_actual_rests - scored_actual_glyphs}、scope 外 "
                    f"{result['out_of_scope_actual_rests']}）；计数项")),
    }
    metrics["rest_tab_clear"].update({
        "rests_total": tab_clear["rests_total"],
        "columns_checked": tab_clear["columns_checked"],
        "evidence_checked": tab_clear["evidence_checked"],
        "fully_verified": tab_clear["fully_verified"],
        "unverified_columns": tab_clear["unverified_columns"],
        "limitation": tab_clear["limitation"],
    })
    result["metrics"] = metrics
    return result