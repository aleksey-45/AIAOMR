"""休止符指标的 report.md / review.md 接线测试。"""
from __future__ import annotations

from pathlib import Path

from conftest import synthetic_expected
from aiaomr_assess.staff import rests as rests_mod


def _report_with_rests() -> dict:
    rest_result = rests_mod.evaluate_rests(synthetic_expected(), rest_dump=None)
    metrics = dict(rest_result["metrics"])
    return {
        "schema_version": 1, "generated_at": "2026-11-19T09:00:00",
        "mode": "measure", "until": "measure",
        "exe": {"path": "x", "sha256": "abc"}, "out_root": "out",
        "review_root": "review", "notes": "", "notes_detail": [],
        "summary": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0,
                    "dev_only": 0},
        "exit_code": 0,
        "units": [{
            "id": "synthetic", "class": "P", "status": "pass", "mode": "measure",
            "dev_only": False, "review_dir": "review/P/synthetic",
            "truth": {"gp5_measures": 3, "scope_display_cells": 3,
                      "scope_notes": 1, "tie_in_total": 0, "scope_kind": "full",
                      "scope_printed_from": 1, "scope_printed_to": 3},
            "measure": {
                "schema": "tab_columns", "metrics": metrics,
                "truth_conflicts": {}, "abstain_reasons": {}, "diff_cells": [],
                "rests": rest_result,
            },
            "smoke": None,
        }],
    }


def test_report_markdown_has_rest_section() -> None:
    from aiaomr_assess.report import report as report_mod
    text = report_mod.render_markdown(_report_with_rests())
    assert "## 休止符（R5）" in text
    assert "门：expected.gated=true" in text
    assert "rest_glyph_f1" in text
    assert "template matcher is no-op" in text


def test_measure_review_md_has_rest_section(tmp_path: Path) -> None:
    from types import SimpleNamespace

    from aiaomr_assess.cli import cli
    rest_result = rests_mod.evaluate_rests(synthetic_expected(), rest_dump=None)
    evaluation = {
        "status": "pass", "schema": "tab_columns",
        "expected_cells": 3, "expected_notes": 1, "expected_ties": 0,
        "record_only": False, "truth_conflicts": {"cells": []},
        "abstain_reasons": {}, "diff_cells": [], "total_notes": 0,
        "total_ties": 0, "total_columns": 0, "excluded_conflict_notes": 0,
        "excluded_conflict_ties": 0, "excluded_conflict_columns": 0,
        "scored_columns": 0, "readable_cells": 3,
        "metrics": rest_result["metrics"], "rests": rest_result,
    }
    review_dir = tmp_path / "review"
    review_dir.mkdir()
    unit = SimpleNamespace(cls="P", unit_id="synthetic")
    path = cli._write_measure_review(
        review_dir, unit, synthetic_expected(),
        {"gp5_measures": 3, "notes_total": 1, "tie_in_total": 0},
        evaluation, 0, None)
    text = path.read_text(encoding="utf-8")
    assert "## 休止符（R5）" in text
    assert "rest_ablation=unavailable (template matcher is no-op)" in text
    assert "rest_glyph_f1" in text