"""tab_slide_notes（滑音硬门）测试。"""
from __future__ import annotations

from pathlib import Path

from conftest import (
    actual_measures,
    actual_slide_measures,
    column,
    evaluate,
    expected_slide_cells,
    expected_two_cells,
    note,
)


def expected_slide_both_sides_cell() -> dict:
    """一格一条音同时 slide-in + slide-out（expected 的 slides 展开成两条）。"""
    expected = expected_slide_cells()
    expected["cells"][0]["beats"] = [{
        "tick": 0, "duration_ticks": 1920, "rest": False,
        "notes": [{"string": 2, "fret": 12, "tie_in": False, "tie_out": False,
                   "slides": ["intoFromBelow", "outDownwards"]}]}]
    expected["truth"]["notes_total"] = 1
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 1,
                               "display_cells": 1, "sum_multi_rest": 1, "note_count": 1}
    return expected


def test_tab_slide_notes_exact_match_passes(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path, actual_slide_measures(), expected_slide_cells())
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["gate"] is True
    assert slide["status"] == "pass"
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0
    assert "matched=2" in slide["detail"]


def test_tab_slide_notes_missing_one_fails(tmp_path: Path) -> None:
    measures = actual_slide_measures()
    # 删掉 8 的 outDownwards：只剩 1/2，必须 fail（不能靠 precision=1.0 混过）
    measures[0]["columns"] = [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                              column(0.5, [note(2, 8)])]
    evaluation = evaluate(tmp_path, measures, expected_slide_cells())
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "fail"
    assert slide["actual"] == 1 and slide["expected"] == 2
    assert any("tab_slide_notes" in line for line in evaluation["failures"])
    assert "outDownwards" in slide["detail"]  # 缺项写进 detail，便于 review
    assert evaluation["diff_cells"] == [1]


def test_tab_slide_notes_fabrication_when_expected_empty_fails(tmp_path: Path) -> None:
    measures = actual_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromBelow"
    evaluation = evaluate(tmp_path, measures)  # expected_two_cells 无滑音（class=P，硬门）
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "fail"
    assert slide["gate"] is True
    assert slide["actual"] == 1 and slide["expected"] == 0
    assert any("tab_slide_notes" in line for line in evaluation["failures"])


def test_tab_slide_notes_direction_mismatch_fails(tmp_path: Path) -> None:
    measures = actual_slide_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromAbove"
    evaluation = evaluate(tmp_path, measures, expected_slide_cells())
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["status"] == "fail"
    assert "intoFromBelow" in slide["detail"] and "intoFromAbove" in slide["detail"]


def test_tab_slide_notes_in_and_out_same_note_counted(tmp_path: Path) -> None:
    measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
                 "columns": [column(0.2, [note(2, 12, slide_in="intoFromBelow",
                                               slide_out="outDownwards")])]}]
    evaluation = evaluate(tmp_path, measures, expected_slide_both_sides_cell())
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0


def test_v_slide_note_is_informational_pending_not_gate_pending(tmp_path: Path) -> None:
    """V 无 truth slide 的记录备注：只进 informational_pending，不影响 status/退出码。"""
    expected = expected_two_cells()
    expected["class"] = "V"
    measures = actual_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromBelow"
    evaluation = evaluate(tmp_path, measures, expected)
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["pending"] == []
    assert any("tab_slide_notes" in line and "记录" in line
               for line in evaluation["informational_pending"])
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "record" and slide["gate"] is False
    assert slide["observed"] == "fail"
