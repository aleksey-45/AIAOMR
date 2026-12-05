"""tab_slide_notes（滑音硬门）与报告表列测试。"""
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

ROOT = Path(__file__).resolve().parents[3]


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


def test_tab_slide_notes_record_only_unit_not_gated(tmp_path: Path) -> None:
    """非 gated 单元：slide 失配只记录（gate=False），不影响整体 verdict。"""
    expected = expected_slide_cells()
    expected["record_only"] = True
    measures = actual_slide_measures()
    measures[0]["columns"] = [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                              column(0.5, [note(2, 8)])]
    evaluation = evaluate(tmp_path, measures, expected)
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["gate"] is False
    assert slide["status"] == "fail"
    assert all("tab_slide_notes" not in line for line in evaluation["failures"])
    assert evaluation["status"] == "pass"


def test_tab_slide_notes_v_class_record_only(tmp_path: Path) -> None:
    """V 单元：truth 无 slide 数据，actual>0 只记录（gate=False、不参与 fail）。"""
    expected = expected_two_cells()
    expected["class"] = "V"
    measures = actual_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromBelow"
    evaluation = evaluate(tmp_path, measures, expected)
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "record"
    assert slide["gate"] is False
    assert slide["observed"] == "fail"
    assert slide["actual"] == 1 and slide["expected"] == 0
    assert "V truth 无 slide 记录" in slide["detail"]
    assert any("tab_slide_notes" in item and "V truth" in item
               for item in evaluation["pending"])
    assert all("tab_slide_notes" not in line for line in evaluation["failures"])
    assert evaluation["status"] == "pass", evaluation["failures"]


def dump_measures_from_expected(expected: dict) -> list[dict]:
    """按 expected 的 beats 造一份“完美检测”的合成 dump（含 slide_in/slide_out 字段）。"""
    measures: list[dict] = []
    for cell in expected["cells"]:
        columns = []
        for position, beat in enumerate(cell.get("beats") or []):
            notes = []
            for raw_note in beat.get("notes") or []:
                raw = note(int(raw_note["string"]), int(raw_note["fret"]),
                           tied=bool(raw_note.get("tie_in")))
                for slide in raw_note.get("slides") or []:
                    raw["slide_in" if slide.startswith("into") else "slide_out"] = slide
                notes.append(raw)
            if notes:
                columns.append(column(0.05 + position * 0.1, notes))
        measures.append({"index": int(cell["index"]), "abstain": None,
                         "evidence": [], "warnings": [], "columns": columns})
    return measures


def test_tab_slide_notes_real_old_man_expected_perfect_dump_passes(tmp_path: Path) -> None:
    """真实 expected + 合成完美 dump（C++ 检测未接线时的集成替身）：old_man 2/2 pass。"""
    from aiaomr_assess.measure import measure_expected as measure_expected_loader
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    evaluation = evaluate(tmp_path, dump_measures_from_expected(expected), expected,
                          skeleton_count=len(expected["cells"]))
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "pass"
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0
    assert evaluation["diff_cells"] == []


def test_report_measure_table_has_tab_slide_column() -> None:
    from aiaomr_assess.report import report as report_mod

    def measure_unit(unit_id: str, slide_metric: dict, cls: str = "P") -> dict:
        return {
            "id": unit_id, "class": cls, "status": "pass", "mode": "measure",
            "dev_only": False, "review_dir": f"assessment/review/ts/{cls}/{unit_id}",
            "measure": {
                "schema": "tab_columns",
                "metrics": {
                    "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                    "actual": 2, "expected": 2},
                    "tab_slide_notes": slide_metric,
                },
            },
        }

    report = {
        "schema_version": 1, "generated_at": "2026-11-27T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review/ts", "notes": "", "notes_detail": [],
        "units": [
            measure_unit("old_man_and_sea", {"status": "pass", "gate": True,
                                             "value": 1.0, "actual": 2, "expected": 2}),
            measure_unit("kletka", {"status": "fail", "gate": False,
                                    "value": 0.0, "actual": 1, "expected": 2}),
            measure_unit("hanabi", {"status": "record", "gate": False,
                                    "value": 0.0, "actual": 4, "expected": 0,
                                    "observed": "fail"}, cls="V"),
        ],
        "summary": {"units": 3, "pass": 3, "fail": 0, "pending": 0, "error": 0},
        "exit_code": 0,
    }
    lines = report_mod.render_markdown(report).splitlines()
    header_index = next(index for index, line in enumerate(lines)
                        if line.startswith("| class | id"))
    header = lines[header_index]
    separator = lines[header_index + 1]
    row = lines[header_index + 2]
    assert "tab_slide act/exp" in header
    assert len([cell for cell in header.split("|") if cell.strip()]) == \
        len([cell for cell in separator.split("|") if cell.strip()])
    assert "2/2 pass" in row
    # 非 gated 单元只记录：显示 record，不显示 pass/fail
    assert "1/2 record" in lines[header_index + 3]
    # V 单元（truth 无滑音数据）固定显示 record，即使 observed=fail
    v_row = lines[header_index + 4]
    assert "4/0 record" in v_row
    assert "4/0 fail" not in v_row and "4/0 pass" not in v_row
    assert "该门只新增滑音维度" in "\n".join(lines)