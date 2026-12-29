"""skeleton 单元执行编排（从 cli.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..core import expected as expected_loader
from ..core.values import read_json_dict as read_json
from ..skeleton import skeleton as skeleton_mod
from ..truth import truth as truth_loader
from .cli_io import display_path, parse_events
from .cli_pages import _page_checks_failed, check_purify
from .cli_run import _clean, copy_skeleton_review, events_review_errors, run_cli
from .cli_units import EXIT_TOOL_ERROR, Unit


def _truth_info(expected: dict[str, Any], truth_source: truth_loader.TruthSource) -> dict[str, Any]:
    scope = expected_loader.truth_scope(expected)
    systems = expected_loader.expected_systems(expected)
    full_page = expected_loader.expected_full_page(expected)
    layout_pending = expected_loader.layout_pending(expected)
    if full_page.get("display_cells") is not None:
        full_cells: int | None = int(full_page["display_cells"])
    elif systems:
        full_cells = sum(int(system["display_cells"]) for system in systems)
    elif scope.get("kind") == "full":
        full_cells = expected_loader.expected_scope_display_cells(expected)
    else:
        full_cells = None
    if scope.get("kind") == "full":
        full_sum = expected_loader.expected_measure_sum(expected)
    else:
        full_sum = full_page.get("sum_multi_rest", full_page.get("measure_sum"))
    return {
        "path": truth_source.path,
        "truth_measures": truth_source.truth_measures,
        "tempo": truth_source.tempo,
        "string_count": truth_source.string_count,
        "track_count": truth_source.track_count,
        "track_names": truth_source.track_names,
        "empty_runs": truth_source.empty_runs,
        "scope_kind": scope.get("kind"),
        "scope_note": scope.get("note"),
        "scope_display_cells": expected_loader.expected_scope_display_cells(expected),
        "scope_measure_sum": expected_loader.expected_measure_sum(expected),
        "full_page_cells": full_cells,
        "full_page_measure_sum": full_sum,
        "layout_pending": layout_pending,
        "layout_note": expected.get("layout_note"),
        "time_signatures": truth_source.time_signatures,
        "key_changes": truth_source.key_changes,
        "repeats": truth_source.repeats,
        "endings": truth_source.endings,
        "marks_note": expected.get("marks_note"),
        "pending": list(truth_source.notes),
        "display_model": expected.get("display_model"),
        "full_page": full_page,
    }


def run_skeleton_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                      truth_source: truth_loader.TruthSource,
                      out_root: Path, review_root: Path, timeout: int,
                      deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "skeleton")
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    review_errors = events_review_errors(events)
    if first["status"] == "timeout":
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error", "error": "timeout",
            "duration_ms": first["duration_ms"], "exit_code": None,
            "command": first["command"], "stderr_tail": ["timeout"],
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    dump_dir = out_dir / "dump" / "skeleton"
    dump = skeleton_mod.load_dump(dump_dir)
    if dump is None:
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error",
            "error": f"CLI 未产出 skeleton dump（exit={exit_code}）",
            "duration_ms": first["duration_ms"], "exit_code": exit_code,
            "command": first["command"],
            "stderr_tail": first["stderr"].strip().splitlines()[-8:],
            "events": events, "review_errors": review_errors,
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "skeleton")
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = skeleton_mod.load_dump(second_out_dir / "dump" / "skeleton")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_skeleton_review(out_dir, review_dir)
    purify_report = read_json(out_dir / "dump" / "purify" / "report.json") or {}
    pages = purify_report.get("pages", [])

    evaluation = skeleton_mod.evaluate_skeleton(
        expected, truth_source=truth_source, dump=dump, second_dump_dir=second_dump_dir,
        deterministic_enabled=deterministic, exit_code=exit_code or 0, events=events,
        pages=pages)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    checks = dict(purify["checks"])
    if _page_checks_failed(checks) and status != "error":
        status = "fail"
    if review_errors:
        status = "error"
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["skeleton_dump_present"] = True
    checks["review_skeleton_present"] = (review_dir / "json" / "skeleton.json").is_file()
    checks["review_skeleton_page_review"] = bool(list(review_dir.glob("page_*.skeleton.review.png")))
    checks["skeleton_review_copied"] = copied
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    result = {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "skeleton",
        "status": status,
        "duration_ms": first["duration_ms"],
        "second_run": second_run,
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": evaluation["pages"],
        "systems": evaluation["systems"],
        "measures": evaluation["measures"],
        "marks": evaluation["marks"],
        "wired": evaluation["wired"],
        "printed_coverage": evaluation["printed_coverage"],
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "informational_pending": evaluation.get("informational_pending") or [],
        "system_cells": evaluation["system_cells"],
        "system_cell_mismatches": evaluation["system_cell_mismatches"],
        "false_cells": evaluation["false_cells"],
        "expected_path": display_path(expected_loader.expected_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": _truth_info(expected, truth_source),
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }
    if review_errors:
        result["review_errors"] = review_errors
        result["error"] = "review 失败: " + "; ".join(
            f"{item.get('stage')}/{item.get('operation')}: {item.get('message')}"
            for item in review_errors)
    return result
