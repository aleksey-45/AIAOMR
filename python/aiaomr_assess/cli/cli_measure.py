"""measure/smoke/purify 单元执行编排（从 cli.py 拆出）。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..core.values import read_json_dict as read_json
from ..measure import measure as measure_mod
from ..measure import measure_expected as measure_expected_loader
from ..skeleton import skeleton as skeleton_mod
from .cli_io import display_path, parse_events
from .cli_measure_review import (
    _measure_result_dict,
    _measure_truth_info,
    _write_measure_conflicts,
    _write_measure_review,
    _write_measure_smoke_review,
)
from .cli_pages import (
    INFORMATIONAL_CHECKS,
    _page_checks_failed,
    check_purify,
    frame_order_checks,
    page_semantics_checks,
)
from .cli_run import (
    _attach_final_gp,
    _clean,
    copy_measure_review,
    events_review_errors,
    run_cli,
)
from .cli_units import EXIT_TOOL_ERROR, ROOT, Unit


def run_measure_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                     out_root: Path, review_root: Path, timeout: int,
                     deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="eval", review_level="full")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        # 写层硬失败时退回 measure 跑，保证 measure 门仍可评；GP 缺失记在 checks。
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="eval", review_level="full", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": False, "duration_ms": first["duration_ms"],
        "exit_code": exit_code, "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": _measure_truth_info(expected),
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
    }
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None}

    measure_dump_dir = out_dir / "dump" / "measure"
    dump = measure_mod.load_measure_dump(measure_dump_dir)
    if dump is None:
        return {
            **base, "status": "error", "events": events,
            "error": f"CLI 未产出 measure dump（exit={exit_code}）",
        }
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        # deterministic 第二跑只比 measure.json hash：JSON-only、无 review。
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "measure",
                         dump_level="json", review=False)
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = measure_mod.load_measure_dump(second_out_dir / "dump" / "measure")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_measure_review(out_dir, review_dir)
    thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
    evaluation = measure_mod.evaluate_measure(
        expected, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
        exit_code=exit_code or 0, events=events, thresholds=thresholds)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    checks = dict(purify["checks"])
    if _page_checks_failed(checks) and status != "error":
        status = "fail"
    truth_info = _measure_truth_info(expected)
    conflicts_md = _write_measure_conflicts(review_dir, unit, evaluation)
    review_md = _write_measure_review(review_dir, unit, expected, truth_info,
                                      evaluation, exit_code or 0, conflicts_md)

    skeleton_cells = len(skeleton_dump.measures) if skeleton_dump is not None else 0
    pages = 0
    systems = 0
    if skeleton_dump is not None:
        systems = len(skeleton_dump.systems)
        pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["measure_dump_present"] = True
    checks["measure_schema_tab"] = dump.schema == measure_mod.SCHEMA_TAB
    checks["review_measure_json"] = (review_dir / "json" / "measure.json").is_file()
    checks["review_page_review"] = bool(list(review_dir.glob("page_*.measure.review.png")))
    checks["review_measure_review_md"] = review_md.is_file()
    checks["review_measure_conflicts_md"] = (
        conflicts_md.is_file() if conflicts_md is not None else True)
    checks["rest_dump_present"] = (measure_dump_dir / "rests.json").is_file()
    checks["review_rests_json"] = (review_dir / "json" / "rests.json").is_file()
    checks["review_rest_annotations"] = (
        review_dir / "json" / "annotations.rests.json").is_file()
    checks["measure_review_copied"] = len(copied)
    _attach_final_gp(out_dir, review_dir, unit, base, checks, events)
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {
        **base,
        "status": status,
        "second_run": second_run,
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": systems,
        "cells": skeleton_cells,
        "measure": _measure_result_dict(evaluation, thresholds),
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "informational_pending": evaluation.get("informational_pending") or [],
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": truth_info,
    }


def run_measure_smoke_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                           timeout: int) -> dict[str, Any]:
    """dev-only smoke（无 truth）：只验证 CLI exit/schema/计数，不比较准确率。"""
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": True,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": None,
    }
    missing_images = [str(image) for image in unit.images if not image.is_file()]
    if missing_images:
        # 缺输入不是通过：记 error（评估汇总与退出码按数据错误处理），不伪装成 pass。
        return {**base, "status": "error", "error": "missing_images",
                "exit_code": None, "duration_ms": 0,
                "command": [], "stderr_tail": [],
                "smoke": {"ok": False,
                          "problems": [f"缺图: {path}" for path in missing_images[:5]],
                          "cells": 0, "columns": 0, "notes": 0, "abstained": 0,
                          "schema": "missing"},
                "warnings": [f"dev-only：缺 {len(missing_images)} 张图，未跑 smoke（记 error）"]}
    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="json", review_level="full")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="json", review_level="full", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    smoke = measure_mod.smoke_measure_dump(out_dir / "dump" / "measure")
    copied = copy_measure_review(out_dir, review_dir)
    review_md = _write_measure_smoke_review(review_dir, unit, smoke, exit_code or 0)
    problems = list(smoke.get("problems") or [])
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    checks = {
        "exit_ok": exit_code == 0,
        "measure_dump_present": smoke.get("schema") != "missing",
        "measure_schema_tab": smoke.get("schema") == measure_mod.SCHEMA_TAB,
        "review_measure_json": (review_dir / "json" / "measure.json").is_file(),
        "review_measure_review_md": review_md.is_file(),
        "smoke_copied": copied,
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    }
    checks.update(page_semantics_checks(
        unit, read_json(out_dir / "dump" / "purify" / "report.json")))
    checks.update(frame_order_checks(unit))
    _attach_final_gp(out_dir, review_dir, unit, base, checks, events)
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif problems or _page_checks_failed(checks):
        status = "fail"
    else:
        status = "pass"
    return {
        **base,
        "status": status,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "smoke": smoke,
        "cells": smoke.get("cells"),
        "columns": smoke.get("columns"),
        "notes": smoke.get("notes"),
        "abstained": smoke.get("abstained"),
        "warnings": problems,
        "metrics": {},
        "failures": problems,
        "pending": [],
        "informational_pending": [],
    }


def run_purify_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                    timeout: int) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    run = run_cli(exe, unit, out_dir, review_root, timeout, "purify")
    events = parse_events(run["stdout"])
    details = check_purify(unit, out_dir, review_dir)
    checks = details["checks"]
    checks["exit_ok"] = run["exit_code"] == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    # informational checks 只记录、不参与 pass 判定（如 recognition_auto_checked=false）。
    status = "pass" if all(
        bool(value) for key, value in checks.items()
        if not isinstance(value, list) and key not in INFORMATIONAL_CHECKS) else "fail"
    if run["status"] == "timeout" or run["exit_code"] == EXIT_TOOL_ERROR:
        status = "error"
    auto_checked = bool(checks.get("recognition_auto_checked"))
    review_errors = events_review_errors(events)
    failed_checks = [
        key for key, value in checks.items()
        if not isinstance(value, list) and key not in INFORMATIONAL_CHECKS
        and not bool(value)
    ]
    result = {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "purify",
        "status": status,
        "duration_ms": run["duration_ms"],
        "exit_code": run["exit_code"],
        "command": run["command"],
        "stderr_tail": run["stderr"].strip().splitlines()[-8:],
        "events": events,
        "recognition": {
            "class_hint_mode": not auto_checked,
            "auto_checked": auto_checked,
            "providers": checks.get("recognition_providers") or [],
            "profiles": details["profiles"],
        },
        "purify": details["report"],
        "checks": checks,
        "failures": [f"check:{name}=false" for name in failed_checks],
        "pending": [],
        "informational_pending": [],
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }
    if review_errors:
        result["review_errors"] = review_errors
        result["error"] = "review 失败: " + "; ".join(
            f"{item.get('stage')}/{item.get('operation')}: {item.get('message')}"
            for item in review_errors)
    return result
