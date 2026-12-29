"""staff 单元执行编排（从 cli.py 拆出）：staff truth 门 + 可选 measure 门 + review 资产/状态合并。"""
from __future__ import annotations

import json
import shutil
from pathlib import Path
from typing import Any

from ..measure import measure as measure_mod
from ..measure import measure_expected as measure_expected_loader
from ..skeleton import skeleton as skeleton_mod
from ..staff import staff as staff_mod
from .cli_io import display_path, parse_events
from .cli_measure_review import _measure_result_dict, _measure_truth_info
from .cli_pages import _page_checks_failed, check_purify
from .cli_run import (
    _attach_final_gp,
    _clean,
    copy_measure_review,
    copy_skeleton_review,
    run_cli,
)
from .cli_units import EXIT_TOOL_ERROR, ROOT, Unit


def run_staff_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                   timeout: int, expected: dict[str, Any] | None = None,
                   deterministic: bool = False,
                   keep_out: bool = False) -> dict[str, Any]:
    """staff truth 门；若单元还有 expected/measure.json，在同一次 CLI dump 上再跑 measure 门。

    staff_truth 与 expected/measure.json 同时存在的单元（P/kletka、P/night_dancer、
    P/old_man_and_sea、V/hanabi）此前只评 staff，measure 硬门（含 tab_slide_notes）从不执行；
    这里复用第一次 run_cli 的 out_dir/dump，measure 指标与 run_measure_unit 同口径。
    """
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir, allowed_root=out_root)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    staff_truth = unit.manifest.get("staff_truth") or {}
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "staff", "dev_only": False,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": {"type": "staff_symbols",
                  "path": display_path(unit.path / str(staff_truth.get("truth", "")))},
    }
    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="eval" if expected is not None else "json",
                    review_level="full")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="eval" if expected is not None else "json",
                        review_level="full", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")
    staff_path = out_dir / "dump" / "staff" / "staff.json"
    if skeleton_dump is None or not staff_path.is_file():
        return {**base, "status": "error", "events": events, "exit_code": exit_code,
                "error": "CLI 未产出 skeleton/staff dump",
                "duration_ms": first["duration_ms"]}
    staff_dump = json.loads(staff_path.read_text(encoding="utf-8"))
    truth = staff_mod.load_truth(unit.path, unit.manifest)
    accidental_bars = staff_truth.get("accidental_bars") or []
    accidental_range = ((int(accidental_bars[0]), int(accidental_bars[1]))
                        if len(accidental_bars) >= 2 else None)
    gated_counts = bool(staff_truth.get("counts_gated", True))
    evaluation = staff_mod.evaluate(truth, staff_dump, skeleton_dump,
                                    accidental_range, gated_counts, expected)

    # 同一次 CLI dump 上追加 measure 门；deterministic 与 measure 模式一致，
    # 默认再跑一遍 CLI 比对 hash（--no-deterministic 时该门 pending，不算通过）。
    measure_result: dict[str, Any] | None = None
    measure_evaluation: dict[str, Any] | None = None
    measure_error: str | None = None
    thresholds: dict[str, Any] | None = None
    second_run: dict[str, Any] | None = None
    if expected is not None:
        thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
        measure_dump = measure_mod.load_measure_dump(out_dir / "dump" / "measure")
        if measure_dump is None:
            measure_error = f"CLI 未产出 measure dump（exit={exit_code}）"
            measure_result = {
                "status": "error", "schema": "missing", "metrics": {},
                "failures": [measure_error], "pending": [], "error": measure_error,
                "record_only": measure_expected_loader.record_only(expected),
            }
        else:
            second_dump_dir: Path | None = None
            if deterministic:
                second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
                _clean(second_out_dir, allowed_root=out_root)
                second = run_cli(exe, unit, second_out_dir, review_root, timeout,
                                 "measure", dump_level="json", review=False)
                second_run = {
                    "duration_ms": second["duration_ms"],
                    "exit_code": second["exit_code"],
                    "status": second["status"],
                }
                second_dump = measure_mod.load_measure_dump(
                    second_out_dir / "dump" / "measure")
                if second_dump is not None:
                    second_dump_dir = second_dump.dump_dir
            measure_evaluation = measure_mod.evaluate_measure(
                expected, dump=measure_dump, skeleton_dump=skeleton_dump,
                second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
                exit_code=exit_code or 0, events=events, thresholds=thresholds)
            if deterministic and not keep_out:
                _clean(out_dir.parent / f"{out_dir.name}.run2", allowed_root=out_root)
            measure_result = _measure_result_dict(measure_evaluation, thresholds)
            measure_result["truth"] = _measure_truth_info(expected)
            measure_result["expected_path"] = display_path(
                measure_expected_loader.expected_measure_path(unit.path))
            measure_result["expected_pending"] = list(expected.get("pending") or [])

    purify = check_purify(unit, out_dir, review_dir)
    copy_skeleton_review(out_dir, review_dir)
    copy_measure_review(out_dir, review_dir)
    json_dir = review_dir / "json"
    json_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(staff_path, json_dir / "staff.json")
    pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks.update(evaluation["checks"])
    checks.update({
        "exit_ok": exit_code == 0,
        "events_ok": bool(events) and events[-1].get("event") == "run.finished",
        "staff_dump_present": True,
        "review_staff_json": (json_dir / "staff.json").is_file(),
        "review_page_review": any(
            list(review_dir.glob(f"page_*.{stage}.review.png"))
            for stage in ("purify", "skeleton", "staff", "measure")),
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    })
    if expected is not None:
        checks["measure_evaluated"] = measure_evaluation is not None
        checks["measure_dump_present"] = (measure_result or {}).get("schema") != "missing"
        checks["measure_schema_tab"] = (
            (measure_result or {}).get("schema") == measure_mod.SCHEMA_TAB)
    _attach_final_gp(out_dir, review_dir, unit, base, checks, events)

    # 单元 pass 需 staff 与 measure 组件都 pass；fail/pending/error 优先级沿用汇总口径。
    component_statuses = [evaluation["status"]]
    if measure_evaluation is not None:
        component_statuses.append(measure_evaluation["status"])
    if "error" in component_statuses:
        status = "error"
    elif "fail" in component_statuses:
        status = "fail"
    elif "pending" in component_statuses:
        status = "pending"
    else:
        status = "pass"
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif not checks["exit_ok"] or not checks["events_ok"]:
        status = "fail"
    elif measure_error is not None:
        status = "error"
    if _page_checks_failed(checks) and status != "error":
        status = "fail"

    failures = list(evaluation["failures"])
    pending: list[str] = [f"staff: {line}" for line in evaluation.get("pending") or []]
    informational_pending: list[str] = [
        f"staff: {line}" for line in evaluation.get("informational_pending") or []]
    if measure_result is not None:
        failures += [f"measure: {line}" for line in measure_result.get("failures") or []]
        if measure_result.get("status") == "pending":
            pending += [f"measure: {line}" for line in measure_result.get("pending") or []]
        informational_pending += [
            f"measure: {line}" for line in measure_result.get("informational_pending") or []]
    result = {
        **base,
        "status": status,
        "second_run": second_run,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": len(skeleton_dump.systems),
        "cells": len(skeleton_dump.measures),
        "staff": {"status": evaluation["status"],
                  "gated_counts": evaluation["gated_counts"],
                  "metrics": evaluation["metrics"],
                  "count_mismatch": evaluation["count_mismatch"],
                  "accidental_checks": evaluation["accidental_checks"]},
        "metrics": evaluation["metrics"],
        "failures": failures,
        "pending": pending,
        "informational_pending": informational_pending,
    }
    if measure_result is not None:
        result["measure"] = measure_result
    if expected is not None:
        result["expected_pending"] = list(expected.get("pending") or [])
    if measure_error is not None:
        result["error"] = measure_error
    return result
