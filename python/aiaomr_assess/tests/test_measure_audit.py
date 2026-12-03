"""残差审计（residual audit）record-only 指标测试：0 候选/有候选/缺文件/坏文件 + report 列。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.report import report as report_mod
from test_measure_metrics import (  # type: ignore[import-not-found]
    actual_measures,
    expected_two_cells,
    write_skeleton_dump,
    write_tab_dump,
)


def _audit_payload(cells: dict[int, dict]) -> dict:
    payload_cells = []
    candidates_total = 0
    cells_with_candidates = 0
    warning_total = 0
    for index in sorted(cells):
        candidates = list(cells[index].get("candidates") or [])
        warnings = list(cells[index].get("warnings") or [])
        candidates_total += len(candidates)
        cells_with_candidates += 1 if candidates else 0
        warning_total += len(warnings)
        payload_cells.append({"index": index,
                              "uncovered_ink_ratio": cells[index].get("ratio", 0.0),
                              "candidates": candidates, "warnings": warnings})
    return {
        "schema_version": 1, "layer": "measure", "cells": payload_cells,
        "summary": {"cells": len(payload_cells),
                    "cells_with_candidates": cells_with_candidates,
                    "candidate_total": candidates_total,
                    "warning_total": warning_total},
    }


def _run(tmp_path: Path, *, audit: dict | None = None,
         corrupt: bool = False) -> tuple[dict, Path]:
    dump_dir = write_tab_dump(tmp_path, actual_measures())
    if corrupt:
        (dump_dir / "audit.json").write_text("{bad json", encoding="utf-8")
    elif audit is not None:
        (dump_dir / "audit.json").write_text(json.dumps(audit), encoding="utf-8")
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    second = write_tab_dump(tmp_path / "run2", actual_measures())
    skeleton_dump = measure_mod.skeleton_mod.load_dump(write_skeleton_dump(tmp_path, 2))
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second, deterministic_enabled=True, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    return evaluation, dump_dir


def test_audit_zero_candidates_is_record_pass(tmp_path: Path) -> None:
    audit = _audit_payload({1: {"ratio": 0.0}, 2: {"ratio": 0.0}})
    evaluation, _ = _run(tmp_path, audit=audit)
    assert evaluation["status"] == "pass", evaluation["failures"]
    metrics = evaluation["metrics"]
    metric = metrics["audit_candidates"]
    assert metric["status"] == "record" and metric["gate"] is False
    assert metric["observed"] == "pass"
    assert metric["actual"] == 0 and metric["expected"] == 0
    assert metrics["audit_cells_with_candidates"]["actual"] == 0
    assert metrics["audit_uncovered_ratio_max"]["value"] == 0.0
    assert metric["by_guess"] == {"head": 0, "rest": 0, "tab_digit": 0, "other": 0}
    assert evaluation["audit"]["present"] is True
    assert all("audit_" not in line for line in evaluation["failures"])


def test_audit_candidates_recorded_by_guess_without_changing_verdict(tmp_path: Path) -> None:
    audit = _audit_payload({
        1: {"ratio": 0.12, "candidates": [
            {"guess": "tab_digit", "area": 120, "ink_ratio": 0.6, "bbox": [0, 0, 10, 10]}]},
        2: {"ratio": 0.03, "candidates": [
            {"guess": "head", "area": 80, "ink_ratio": 0.5, "bbox": [0, 0, 8, 8]},
            {"guess": "rest", "area": 60, "ink_ratio": 0.4, "bbox": [0, 0, 6, 6]}],
            "warnings": [{"code": "uncovered_ink", "message": "x", "where": None}]},
    })
    evaluation, _ = _run(tmp_path, audit=audit)
    metric = evaluation["metrics"]["audit_candidates"]
    assert metric["actual"] == 3
    assert metric["observed"] == "fail"  # 基线 0 的参考判定，但 record-only
    assert metric["cells_with_candidates"] == 2
    assert metric["by_guess"]["tab_digit"] == 1
    assert metric["by_guess"]["head"] == 1 and metric["by_guess"]["rest"] == 1
    assert metric["uncovered_ratio_max"] == 0.12
    assert evaluation["metrics"]["audit_warnings"]["actual"] == 1
    # record-only：不改变 verdict、不进 failures
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert all("audit_" not in line for line in evaluation["failures"])


def test_audit_missing_file_is_record_pending(tmp_path: Path) -> None:
    evaluation, _ = _run(tmp_path)
    metric = evaluation["metrics"]["audit_candidates"]
    assert metric["status"] == "record" and metric["gate"] is False
    assert metric["observed"] == "pending"
    assert metric["actual"] is None
    assert "audit.json" in metric["detail"]
    assert evaluation["audit"]["present"] is False
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_audit_corrupt_file_is_record_pending_not_crash(tmp_path: Path) -> None:
    evaluation, _ = _run(tmp_path, corrupt=True)
    metric = evaluation["metrics"]["audit_candidates"]
    assert metric["observed"] == "pending"
    assert "不可解析" in metric["detail"]
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_smoke_measure_dump_reports_audit_summary(tmp_path: Path) -> None:
    audit = _audit_payload({
        1: {"ratio": 0.09, "candidates": [
            {"guess": "tab_digit", "area": 100, "ink_ratio": 0.5, "bbox": [0, 0, 9, 9]}]},
    })
    _, dump_dir = _run(tmp_path, audit=audit)
    smoke = measure_mod.smoke_measure_dump(dump_dir)
    info = smoke["audit"]
    assert info["present"] is True
    assert info["candidates"] == 1 and info["cells_with_candidates"] == 1
    assert info["by_guess"]["tab_digit"] == 1
    assert info["uncovered_ratio_max"] == 0.09

    missing = measure_mod.smoke_measure_dump(tmp_path / "nope")
    assert missing["audit"]["present"] is False


def test_report_has_audit_column_and_dev_smoke_row() -> None:
    measure_unit = {
        "id": "kletka", "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "review_dir": "assessment/review/ts/P/kletka",
        "measure": {
            "schema": "tab_columns", "record_only": False,
            "metrics": {
                "audit_candidates": {"status": "record", "gate": False,
                                     "observed": "fail", "actual": 1, "expected": 0,
                                     "by_guess": {"head": 0, "rest": 0,
                                                  "tab_digit": 1, "other": 0}},
            },
        },
    }
    dev_unit = {
        "id": "da_shi_sui_xiong_kou", "class": "V", "status": "pass",
        "mode": "measure", "dev_only": True,
        "review_dir": "assessment/review/ts/V/da_shi_sui_xiong_kou",
        "smoke": {
            "cells": 188, "columns": 1, "notes": 1, "abstained": 0,
            "schema": "tab_columns", "problems": [],
            "audit": {"present": True, "cells": 188, "cells_with_candidates": 1,
                      "candidates": 1, "uncovered_ratio_max": 0.083306,
                      "warnings": 4,
                      "by_guess": {"head": 0, "rest": 0, "tab_digit": 1, "other": 0}},
        },
    }
    report = {
        "schema_version": 1, "generated_at": "2026-11-29T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review/ts", "notes": "", "notes_detail": [],
        "units": [measure_unit, dev_unit],
        "summary": {"units": 2, "pass": 2, "fail": 0, "pending": 0, "error": 0},
        "exit_code": 0,
    }
    text = report_mod.render_markdown(report)
    header = next(line for line in text.splitlines()
                  if line.startswith("| class | id | status | kind"))
    assert "audit cand" in header
    assert "1/0（tab_digit:1） record" in text
    assert "1（tab_digit:1） cells=1 ratio_max=0.083306" in text
    assert "residual audit（record-only，疑似漏检提示）" in text
