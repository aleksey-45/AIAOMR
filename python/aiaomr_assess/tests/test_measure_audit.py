"""残差审计（residual audit）record-only 覆盖指标测试：present/缺文件/坏文件 + report 列。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.report import report as report_mod
from conftest import (  # type: ignore[import-not-found]
    actual_measures,
    expected_two_cells,
    write_skeleton_dump,
    write_tab_dump,
)


def _audit_payload(cells: dict[int, dict], *, legacy: bool = False) -> dict:
    payload_cells = []
    warning_total = 0
    for index in sorted(cells):
        warnings = list(cells[index].get("warnings") or [])
        warning_total += len(warnings)
        payload_cells.append({"index": index,
                              "uncovered_ink_ratio": cells[index].get("ratio", 0.0),
                              "warnings": warnings})
    summary = {"cells": len(payload_cells), "warning_total": warning_total,
               "sites_total": 0, "detected_symbols_total": 0,
               "unexplained_ink_rate": 0.0, "site_rate_per_100_symbols": 0.0,
               "attachment_ratio": 0.0, "explained_coverage": 0.0}
    if legacy:
        summary.update({"candidates_removed": True, "candidate_total": 0,
                        "cells_with_candidates": 0})
        for cell in payload_cells:
            cell["candidates"] = []
    return {"schema_version": 1, "layer": "measure", "cells": payload_cells,
            "summary": summary}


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


def test_audit_coverage_metrics_are_record_only(tmp_path: Path) -> None:
    audit = _audit_payload({
        1: {"ratio": 0.0},
        2: {"ratio": 0.12,
            "warnings": [{"code": "uncovered_ink", "message": "x", "where": None}]},
    })
    evaluation, _ = _run(tmp_path, audit=audit)
    assert evaluation["status"] == "pass", evaluation["failures"]
    metrics = evaluation["metrics"]
    for name in ("audit_candidates", "audit_cells_with_candidates",
                 "audit_candidates_by_guess"):
        assert name not in metrics
    ratio = metrics["audit_uncovered_ratio_max"]
    assert ratio["status"] == "record" and ratio["gate"] is False
    assert ratio["actual"] == 0.12 and ratio["value"] == 0.12
    assert metrics["audit_warnings"]["actual"] == 1
    assert evaluation["audit"]["present"] is True
    assert "candidates" not in evaluation["audit"]
    assert "by_guess" not in evaluation["audit"]
    assert all("audit_" not in line for line in evaluation["failures"])


def test_audit_legacy_candidate_fields_ignored(tmp_path: Path) -> None:
    audit = _audit_payload({1: {"ratio": 0.09}}, legacy=True)
    evaluation, dump_dir = _run(tmp_path, audit=audit)
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert "audit_candidates" not in evaluation["metrics"]
    smoke = measure_mod.smoke_measure_dump(dump_dir)
    info = smoke["audit"]
    assert info["present"] is True
    assert info["uncovered_ratio_max"] == 0.09
    for name in ("candidates", "cells_with_candidates", "by_guess",
                 "candidates_removed"):
        assert name not in info


def test_audit_missing_file_is_record_pending(tmp_path: Path) -> None:
    evaluation, _ = _run(tmp_path)
    ratio = evaluation["metrics"]["audit_uncovered_ratio_max"]
    assert ratio["status"] == "record" and ratio["gate"] is False
    assert ratio["observed"] == "pending"
    assert "audit.json" in ratio["detail"]
    assert evaluation["audit"]["present"] is False
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_audit_corrupt_file_is_record_pending_not_crash(tmp_path: Path) -> None:
    evaluation, _ = _run(tmp_path, corrupt=True)
    ratio = evaluation["metrics"]["audit_uncovered_ratio_max"]
    assert ratio["observed"] == "pending"
    assert "不可解析" in ratio["detail"]
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_smoke_measure_dump_reports_audit_coverage(tmp_path: Path) -> None:
    audit = _audit_payload({1: {"ratio": 0.09,
                                "warnings": [{"code": "uncovered_ink",
                                              "message": "x", "where": None}]}})
    _, dump_dir = _run(tmp_path, audit=audit)
    smoke = measure_mod.smoke_measure_dump(dump_dir)
    info = smoke["audit"]
    assert info["present"] is True
    assert info["cells"] == 1
    assert info["uncovered_ratio_max"] == 0.09
    assert info["warnings"] == 1
    assert "candidates" not in info and "by_guess" not in info
    missing = measure_mod.smoke_measure_dump(tmp_path / "nope")
    assert missing["audit"]["present"] is False


def test_report_uses_audit_ratio_not_candidates(tmp_path: Path) -> None:
    evaluation, _ = _run(tmp_path, audit=_audit_payload({1: {"ratio": 0.09}}))
    measure_unit = {
        "id": "kletka", "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "review_dir": "assessment/review/ts/P/kletka",
        "measure": {
            "schema": "tab_columns", "record_only": False,
            "metrics": evaluation["metrics"],
        },
    }
    dev_unit = {
        "id": "da_shi_sui_xiong_kou", "class": "V", "status": "pass",
        "mode": "measure", "dev_only": True,
        "review_dir": "assessment/review/ts/V/da_shi_sui_xiong_kou",
        "smoke": {
            "cells": 188, "columns": 1, "notes": 1, "abstained": 0,
            "schema": "tab_columns", "problems": [],
            "audit": {"present": True, "cells": 188,
                      "uncovered_ratio_max": 0.083306, "warnings": 4},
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
    assert "audit ratio" in header
    assert "audit cand" not in header
    assert "0.09 record" in text
    assert "ratio_max=0.083306 warnings=4" in text
    assert "residual audit（record-only，覆盖率观测）" in text
    assert "audit cand" not in text
