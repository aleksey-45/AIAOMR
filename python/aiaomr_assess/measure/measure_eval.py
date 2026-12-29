"""evaluate_measure 硬门评测（从 measure.py 拆出）。"""
from __future__ import annotations

from collections import Counter
from pathlib import Path
from typing import Any

from ..core.results import (
    STATUS_FAIL,
    STATUS_NA,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
)
from ..core.results import (
    metric as _metric,
)
from ..core.results import (
    prf_multiset as _prf_multiset,
)
from ..skeleton import skeleton as skeleton_mod
from ..staff import rests as rests_mod
from . import measure_expected as measure_expected_loader
from . import measure_trace
from .measure_audit import _audit_metrics, load_audit_dump
from .measure_common import (
    AuditDump,
    AuditDumpError,
    MeasureDump,
    _slide_entries,
)
from .measure_dump import load_measure_thresholds
from .measure_metrics import (
    _check_crops,
    _deterministic,
    _fatal_free,
    actual_tab_cells,
    expected_tab_cells,
)


def evaluate_measure(expected: dict[str, Any], *,
                     dump: MeasureDump,
                     skeleton_dump: skeleton_mod.SkeletonDump | None,
                     second_dump_dir: Path | None,
                     deterministic_enabled: bool,
                     exit_code: int,
                     events: list[dict[str, Any]],
                     thresholds: dict[str, Any] | None = None,
                     rest_dump: rests_mod.RestDump | None = None,
                     rest_annotations: dict[str, Any] | None = None) -> dict[str, Any]:
    """计算 M3-TAB 指标与门（无节奏/时值）+ R5 休止指标（按 expected.gated）。

    rest_dump/rest_annotations 缺省时自动从 `<dump>/measure/rests.json` 与
    `annotations.rests.json` 读取；不存在则 rest 指标 pending，不影响 TAB 硬门。
    """
    thresholds = thresholds or load_measure_thresholds()
    record_only = measure_expected_loader.record_only(expected)
    unit_class = str(expected.get("class") or "")
    # V 视频帧有真实印刷滑音，但 GP truth 转写缺 slide 记录（slide_notes_total=0）；
    # 对 V 用“expected=0 → 0 误报”会把正确检测判失败，属 truth 缺口，故 slide 维度只记录。
    slides_record_only = unit_class == "V"
    expected_cells = expected_tab_cells(expected)
    actual_cells = actual_tab_cells(dump)
    expected_indexes = set(expected_cells)
    total_cells = len(expected_cells)
    # C5：truth scope 之外的检测格不能静默丢弃；全量 truth 单元计入 fabrication，
    # 局部 truth（printed_range）单元因 truth 未覆盖该区域，只单独计数/记录、不计 fabrication。
    scope_kind = str((expected.get("truth_scope") or {}).get("kind") or "full")
    out_of_scope_indexes = sorted(
        index for index in actual_cells if index not in expected_indexes)
    out_of_scope_new = sum(len(actual_cells[index]["new_notes"])
                           for index in out_of_scope_indexes)
    out_of_scope_ties = sum(len(actual_cells[index]["tie_notes"])
                            for index in out_of_scope_indexes)
    out_of_scope_columns = sum(int(actual_cells[index].get("columns", 0) or 0)
                               for index in out_of_scope_indexes)
    out_of_scope_abstained = sum(1 for index in out_of_scope_indexes
                                 if actual_cells[index].get("abstain"))
    out_of_scope_in_fabrication = scope_kind == "full"
    # truth/page 冲突格：视频 TAB 与 GP truth 不一致时在 expected 里显式登记并排除出准确率；
    # coverage 仍按全部 expected cells 计算（这些格仍被读取/审核）。
    conflicts = (expected.get("truth_conflicts") or {}).get("cells") or []
    excluded = {int(cell) for cell in conflicts}
    metrics: dict[str, dict[str, Any]] = {}

    expected_new: Counter = Counter()
    expected_ties: Counter = Counter()
    expected_slides: Counter = Counter()
    for cell_index, cell in expected_cells.items():
        if cell_index in excluded:
            continue
        for pair in cell["new_notes"]:
            expected_new[(cell_index, pair[0], pair[1])] += 1
        for pair in cell["tie_notes"]:
            expected_ties[(cell_index, pair[0], pair[1])] += 1
        for string, fret, slide in cell["slides"]:
            expected_slides[(cell_index, string, fret, slide)] += 1
    actual_new: Counter = Counter()
    actual_ties: Counter = Counter()
    actual_slides: Counter = Counter()
    for cell_index, cell in actual_cells.items():
        if cell_index not in expected_indexes or cell_index in excluded:
            continue
        for pair in cell["new_notes"]:
            actual_new[(cell_index, pair[0], pair[1])] += 1
        for pair in cell["tie_notes"]:
            actual_ties[(cell_index, pair[0], pair[1])] += 1
        for string, fret, slide in cell["slides"]:
            actual_slides[(cell_index, string, fret, slide)] += 1

    # 冲突/总量计数（review 用）：所有 expected 范围内实际检测 vs 排除冲突后被评分的部分。
    conflict_meta = expected.get("truth_conflicts") or {}
    conflict_cells = sorted(excluded)
    conflict_printed = [int(expected_cells[cell].get("printed", 0) or 0)
                        for cell in conflict_cells if cell in expected_cells]
    total_notes = 0
    total_ties = 0
    total_columns = 0
    excluded_conflict_notes = 0
    excluded_conflict_ties = 0
    excluded_conflict_columns = 0
    scored_columns = 0
    conflict_details: list[dict[str, Any]] = []
    for cell_index in sorted(expected_indexes):
        cell = actual_cells.get(cell_index) or {}
        cell_notes = len(cell.get("new_notes") or [])
        cell_ties = len(cell.get("tie_notes") or [])
        cell_columns = int(cell.get("columns", 0) or 0)
        total_notes += cell_notes
        total_ties += cell_ties
        total_columns += cell_columns
        if cell_index in excluded:
            excluded_conflict_notes += cell_notes
            excluded_conflict_ties += cell_ties
            excluded_conflict_columns += cell_columns
        else:
            scored_columns += cell_columns
    for cell_index in conflict_cells:
        if cell_index not in expected_cells:
            continue
        expected_cell = expected_cells[cell_index]
        actual_cell = actual_cells.get(cell_index) or {}
        conflict_details.append({
            "cell": cell_index,
            "printed": int(expected_cell.get("printed", 0) or 0),
            "expected_new": [list(pair) for pair in expected_cell["new_notes"]],
            "expected_ties": [list(pair) for pair in expected_cell["tie_notes"]],
            "actual_new": [list(pair) for pair in (actual_cell.get("new_notes") or [])],
            "actual_ties": [list(pair) for pair in (actual_cell.get("tie_notes") or [])],
            "actual_columns": int(actual_cell.get("columns", 0) or 0),
        })

    actual_slides_total = 0
    if not dump.wired["tab"]:
        for name in ("tab_note_f1", "tab_slide_notes", "fabrication", "measure_coverage"):
            slide_record = name == "tab_slide_notes" and slides_record_only
            metrics[name] = _metric(
                STATUS_PENDING, gate=(not record_only) and not slide_record,
                detail=dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
    else:
        f1, tp, fp, fn = _prf_multiset(expected_new, actual_new)
        expected_new_total = sum(expected_new.values())
        actual_new_total = sum(actual_new.values())
        if expected_new_total == 0 and actual_new_total == 0:
            metrics["tab_note_f1"] = _metric(
                STATUS_NA, gate=not record_only, actual=0, expected=0,
                detail="无评分新弹响样本（actual=expected=0）→ tab_note_f1=N/A"
                       "（不按 1.0/pass 计）")
        else:
            note_status = (STATUS_PASS if f1 >= float(thresholds["tab_note_f1"])
                           else STATUS_FAIL)
            metrics["tab_note_f1"] = _metric(
                note_status, gate=not record_only, value=round(f1, 4),
                actual=actual_new_total, expected=expected_new_total,
                detail=(f"tab_note_f1={f1:.3f} tp={tp} fp={fp} fn={fn}"
                        f"（新弹响 (cell,string,fret) 多重集；actual={actual_new_total} "
                        f"expected={expected_new_total}）"
                        f"{'（非 gated，仅记录）' if record_only else ''}"))
        slide_f1, slide_tp, slide_fp, slide_fn = _prf_multiset(
            expected_slides, actual_slides)
        expected_slides_total = sum(expected_slides.values())
        actual_slides_total = sum(actual_slides.values())
        # 硬门口径：有 truth 的单元要求完全匹配（P=R=1），无 truth 的单元要求 0 误报；
        # 中间地带（部分命中）一律 fail，避免漏检靠“精确率 1.0”混过。
        if expected_slides_total > 0:
            slides_ok = (slide_tp == expected_slides_total
                         and actual_slides_total == expected_slides_total)
        else:
            slides_ok = actual_slides_total == 0
        slide_precision = (slide_tp / (slide_tp + slide_fp)) if (slide_tp + slide_fp) else 1.0
        slide_recall = (slide_tp / (slide_tp + slide_fn)) if (slide_tp + slide_fn) else 1.0
        slide_detail = (
            f"slide P/R/F1={slide_precision:.3f}/{slide_recall:.3f}/{slide_f1:.3f} "
            f"matched={slide_tp} actual={actual_slides_total} "
            f"expected={expected_slides_total}（(cell,string,fret,slide) 多重集；"
            f"expected>0 须完全匹配、expected=0 须 0 误报）"
            f"{'（非 gated，仅记录）' if record_only else ''}")
        if not slides_ok:
            slide_detail += (f"；缺 {_slide_entries(expected_slides - actual_slides)}"
                             f" 多 {_slide_entries(actual_slides - expected_slides)}")
        if slides_record_only:
            slide_detail += ("；V truth 无 slide 记录（GP 转写缺），画面存在真实斜线；"
                             "slide 门只记录，等 truth 补齐再开硬门")
            metrics["tab_slide_notes"] = _metric(
                STATUS_RECORD, gate=False,
                observed=STATUS_PASS if slides_ok else STATUS_FAIL,
                value=round(slide_f1, 4), actual=actual_slides_total,
                expected=expected_slides_total, detail=slide_detail)
        else:
            metrics["tab_slide_notes"] = _metric(
                STATUS_PASS if slides_ok else STATUS_FAIL, gate=not record_only,
                value=round(slide_f1, 4), actual=actual_slides_total,
                expected=expected_slides_total, detail=slide_detail)
        fabrication_in_scope = sum((actual_new - expected_new).values())
        fabrication = fabrication_in_scope + (
            out_of_scope_new if out_of_scope_in_fabrication else 0)
        fabric_status = STATUS_PASS if fabrication <= int(thresholds["fabrication"]) \
            else STATUS_FAIL
        scope_note = ("已计入 fabrication" if out_of_scope_in_fabrication
                      else f"truth_scope={scope_kind} 未覆盖，只记录、不计 fabrication")
        metrics["fabrication"] = _metric(
            fabric_status, gate=not record_only, actual=fabrication,
            expected=int(thresholds["fabrication"]),
            detail=(f"非 tied 假音数={fabrication}（范围内不在 expected 的新弹响 "
                    f"{fabrication_in_scope} + scope 外新弹响 {out_of_scope_new}；{scope_note}）"
                    f"{'（非 gated，仅记录）' if record_only else ''}"))
        covered = 0
        for cell_index in expected_indexes:
            cell = actual_cells.get(cell_index)
            if cell is not None and not cell.get("abstain"):
                covered += 1
        if total_cells == 0:
            metrics["measure_coverage"] = _metric(
                STATUS_NA, gate=not record_only, actual=0, expected=0,
                detail="无 expected 显示格（0/0）→ measure_coverage=N/A（不按 0.0/fail 计）")
        else:
            coverage = covered / total_cells
            coverage_status = (STATUS_PASS if coverage >= float(thresholds["measure_coverage"])
                               else STATUS_FAIL)
            metrics["measure_coverage"] = _metric(
                coverage_status, gate=not record_only, value=round(coverage, 4),
                actual=covered, expected=total_cells,
                detail=(f"非 abstain 显示格 {covered}/{total_cells}（空列/休止/多小节格也算 covered）"
                        f"{'（非 gated，仅记录）' if record_only else ''}"))

    # scope 外多检（C5）：无论是否计入 fabrication，都显式给计数，避免“范围外不看”的假通过。
    metrics["out_of_scope_notes"] = _metric(
        STATUS_RECORD, gate=False,
        observed=(STATUS_PASS if out_of_scope_new + out_of_scope_ties == 0
                  else STATUS_FAIL),
        actual=out_of_scope_new + out_of_scope_ties, expected=0,
        detail=(f"truth scope 外单元格 {len(out_of_scope_indexes)} 个（新弹响 "
                f"{out_of_scope_new}、tied {out_of_scope_ties}、列 {out_of_scope_columns}、"
                f"abstain {out_of_scope_abstained}）；scope_kind={scope_kind}；"
                + ("全量 truth：已计入 fabrication"
                   if out_of_scope_in_fabrication
                   else "局部 truth：只记录、不计 fabrication（truth 未覆盖该区域）")))

    # tie（记录项）：actual tied 块 vs truth tie_in 数量；status=record，observed 给参考
    if not dump.wired["tab"]:
        metrics["tab_tie_notes"] = _metric(
            STATUS_RECORD, gate=False, observed=STATUS_PENDING,
            detail=(dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
            + "（记录项）")
    else:
        matched_ties = sum(min(count, actual_ties[key]) for key, count in expected_ties.items())
        tie_observed = STATUS_PASS if (
            sum(actual_ties.values()) == sum(expected_ties.values())
            and matched_ties == sum(expected_ties.values())) else STATUS_FAIL
        metrics["tab_tie_notes"] = _metric(
            STATUS_RECORD, gate=False, observed=tie_observed,
            actual=sum(actual_ties.values()),
            expected=sum(expected_ties.values()),
            detail=(f"tied 块 actual={sum(actual_ties.values())} "
                    f"truth tie_in={sum(expected_ties.values())} matched={matched_ties}"
                    "（记录项；V 视频尺度可能不读 tie）"))

    # 列顺序（记录项）：expected tick 分组弦号序列 vs actual x_ratio 升序列弦号序列
    if not dump.wired["tab"]:
        metrics["tab_column_order_ok"] = _metric(
            STATUS_RECORD, gate=False, observed=STATUS_PENDING,
            detail=(dump.pending[0] if dump.pending else "measure.json TAB 字段缺失")
            + "（记录项）")
    else:
        order_ok = 0
        order_compared = 0
        order_bad: list[int] = []
        for cell_index in sorted(expected_indexes):
            expected_cell = expected_cells[cell_index]
            actual_cell = actual_cells.get(cell_index)
            if actual_cell is None or actual_cell.get("abstain"):
                order_compared += 1
                continue
            order_compared += 1
            if expected_cell["column_sequence"] == actual_cell["column_sequence"]:
                order_ok += 1
            else:
                order_bad.append(cell_index)
        if order_compared == 0:
            metrics["tab_column_order_ok"] = _metric(
                STATUS_NA, gate=False, observed=STATUS_NA, actual="0/0", expected="1.0",
                detail="无可评显示格（0/0）→ tab_column_order_ok=N/A（记录项）")
        else:
            value = order_ok / order_compared
            metrics["tab_column_order_ok"] = _metric(
                STATUS_RECORD, gate=False,
                observed=STATUS_FAIL if order_bad else STATUS_PASS,
                value=round(value, 4), actual=f"{order_ok}/{order_compared}",
                expected="1.0",
                detail=(f"列顺序一致 {order_ok}/{order_compared} 格（expected 按 tick 分组、actual 按 "
                        f"x_ratio 升序；组内按弦号排序）"
                        + (f"；不一致格 {order_bad[:8]}" if order_bad else "")
                        + "（记录项）"))

    # abstain（记录）
    abstained = sum(1 for cell_index in expected_indexes
                    if (actual_cells.get(cell_index) or {}).get("abstain"))
    reasons: Counter = Counter()
    for cell_index in expected_indexes:
        cell = actual_cells.get(cell_index) or {}
        if cell.get("abstain"):
            reasons[str(cell["abstain"])] += 1
    if total_cells == 0:
        metrics["abstain_rate"] = _metric(
            STATUS_NA, gate=False, observed=STATUS_NA, actual=0, expected=0,
            detail="无可评 expected 格（0/0）→ abstain_rate=N/A（记录项）")
    else:
        abstain_rate = abstained / total_cells
        abstain_observed = (
            STATUS_PENDING if reasons.get("not_implemented") and abstained == total_cells
            else (STATUS_PASS if abstain_rate <= 0.05 else STATUS_FAIL))
        metrics["abstain_rate"] = _metric(
            STATUS_RECORD, gate=False, observed=abstain_observed,
            value=round(abstain_rate, 4), actual=abstained,
            expected=total_cells,
            detail=(f"abstain={abstained}/{total_cells}（{abstain_rate:.1%}）"
                    + (f"；原因 {dict(sorted(reasons.items()))}" if reasons else "")
                    + "；计划 >5% 视为退化（记录项）"))

    # crop / deterministic / fatal（门保留）
    metrics["crop_ok"] = _check_crops(skeleton_dump, expected)
    metrics["deterministic"] = _deterministic(dump, second_dump_dir, deterministic_enabled)
    metrics["fatal_free"] = _fatal_free(dump, exit_code, events)
    actual_columns = sum(int(cell.get("columns", 0) or 0)
                         for index, cell in actual_cells.items() if index in expected_indexes)
    metrics["columns"] = _metric(
        STATUS_RECORD, gate=False,
        observed=STATUS_PASS if dump.wired["tab"] else STATUS_PENDING,
        actual=actual_columns, expected=None,
        detail=(f"dump 检测列数 {actual_columns}（其中冲突格 {excluded_conflict_columns}、"
                f"参与评分 {scored_columns}；记录项）"))
    metrics["notes"] = _metric(
        STATUS_RECORD, gate=False,
        observed=STATUS_PASS if dump.wired["tab"] else STATUS_PENDING,
        actual=total_notes + total_ties, expected=None,
        detail=(f"dump 检测音数 {total_notes + total_ties}（新弹响 {total_notes} + tied "
                f"{total_ties}；其中冲突格 {excluded_conflict_notes + excluded_conflict_ties}；"
                "记录项）"))

    # residual audit（record-only）：疑似漏检候选提示；缺失/坏文件只记 pending，不中断评估。
    audit: AuditDump | None = None
    audit_error = ""
    try:
        audit = load_audit_dump(dump.dump_dir)
    except AuditDumpError as exc:
        audit_error = str(exc)
    audit_metrics, audit_info = _audit_metrics(audit, audit_error)
    metrics.update(audit_metrics)

    # R5 休止：rests.json 缺省时自动从 dump 目录读；指标 gate 由 expected.gated 决定，
    # 无 truth 单元不评；缺失只记 pending 详情。
    if rest_dump is None:
        try:
            rest_dump = rests_mod.load_rest_dump(dump.dump_dir)
        except rests_mod.RestDumpError as exc:
            rest_dump = None
            rest_load_error = str(exc)
        else:
            rest_load_error = ""
    else:
        rest_load_error = ""
    if rest_annotations is None:
        try:
            rest_annotations = rests_mod.load_rest_annotations(dump.dump_dir)
        except rests_mod.RestDumpError:
            rest_annotations = None
    rest_evaluation = rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump, rest_annotations=rest_annotations,
        measure_dump=dump, skeleton_dump=skeleton_dump)
    if rest_load_error:
        rest_evaluation["warnings"].append(f"rests.json 不可解析：{rest_load_error}")
    metrics.update(rest_evaluation["metrics"])
    # B6：只观测；head/rest decision_trace → 规则检查统计（旧 dump 无 trace → N/A）。
    check_trace = measure_trace.load_trace_stats(dump.dump_dir.parent)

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

    # 真实差异格（TAB 音维度 + 滑音维度，前 5；truth_conflicts 冲突格已排除）
    diff_cells: list[int] = []
    for cell_index in sorted(expected_indexes):
        if cell_index in excluded:
            continue
        expected_cell = expected_cells[cell_index]
        actual_cell = actual_cells.get(cell_index) or {}
        notes_differ = (Counter(expected_cell["new_notes"])
                        != Counter(actual_cell.get("new_notes") or []))
        slides_differ = (Counter(expected_cell["slides"])
                         != Counter(actual_cell.get("slides") or []))
        if notes_differ or slides_differ:
            diff_cells.append(cell_index)
    diff_cells = diff_cells[:5]

    pending_all = list(pending)
    for item in dump.pending:
        if item not in pending_all:
            pending_all.append(item)
    informational_pending: list[str] = []
    if slides_record_only and actual_slides_total > 0:
        informational_pending.append(
            "tab_slide_notes: V truth 无 slide 记录（GP 转写缺），画面存在真实斜线；"
            f"检测到 {actual_slides_total} 条只记录、不参与 fail，等 truth 补齐再开硬门"
            "（记录项，不影响 verdict）")
    # 非门指标自身的 pending/observed=pending 只作 informational 备注，不进 gate pending。
    for name, metric in metrics.items():
        if metric.get("gate"):
            continue
        if metric.get("status") == STATUS_PENDING or metric.get("observed") == STATUS_PENDING:
            informational_pending.append(f"{name}: {metric.get('detail', '')}")
    return {
        "status": status,
        "metrics": metrics,
        "failures": failures,
        "pending": pending_all,
        "informational_pending": informational_pending,
        "record_only": record_only,
        "schema": dump.schema,
        "expected_cells": total_cells,
        "expected_notes": sum(expected_new.values()),
        "expected_ties": sum(expected_ties.values()),
        "actual_notes": sum(actual_new.values()),
        "actual_notes_total": sum(actual_new.values()) + out_of_scope_new,
        "actual_ties": sum(actual_ties.values()),
        "actual_columns": actual_columns,
        "out_of_scope": {
            "scope_kind": scope_kind,
            "cells": out_of_scope_indexes,
            "cell_count": len(out_of_scope_indexes),
            "new_notes": out_of_scope_new,
            "tie_notes": out_of_scope_ties,
            "columns": out_of_scope_columns,
            "abstained": out_of_scope_abstained,
            "counted_in_fabrication": out_of_scope_in_fabrication,
        },
        "truth_conflicts": {
            "cells": conflict_cells,
            "printed": conflict_printed,
            "kind": conflict_meta.get("kind"),
            "reason": conflict_meta.get("reason"),
            "excluded_from": list(conflict_meta.get("excluded_from") or []),
        },
        "conflicts_detail": conflict_details,
        "total_notes": total_notes,
        "total_ties": total_ties,
        "total_columns": total_columns,
        "excluded_conflict_notes": excluded_conflict_notes,
        "excluded_conflict_ties": excluded_conflict_ties,
        "excluded_conflict_columns": excluded_conflict_columns,
        "scored_columns": scored_columns,
        "abstained": abstained,
        "abstain_reasons": dict(sorted(reasons.items())),
        "readable_cells": total_cells - abstained,
        "diff_cells": diff_cells,
        "rests": rest_evaluation,
        "rest_ablation": rest_evaluation.get("rest_ablation"),
        "checks": check_trace,
        "audit": audit_info,
        "summary": dict(dump.summary),
    }
