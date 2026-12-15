"""真实 expected/truth 派生：TAB cells 与 truth scope 对齐。"""
from __future__ import annotations

from pathlib import Path

import pytest
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader
from conftest import actual_measures, column, evaluate, expected_two_cells, note

ROOT = Path(__file__).resolve().parents[3]

REAL_UNITS = [("kletka", "P"), ("night_dancer", "P"),
              ("old_man_and_sea", "P"), ("hanabi", "V")]


@pytest.mark.parametrize("unit, cls", REAL_UNITS)
def test_expected_tab_cells_from_real_truth(unit: str, cls: str) -> None:
    unit_path = ROOT / "assessment" / cls / unit
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    measure_truth = measure_truth_loader.load_measure_truth(
        unit_path / "truth" / f"{unit}.gp5")
    new_notes = sum(len(cell["new_notes"]) for cell in cells.values())
    tie_notes = sum(len(cell["tie_notes"]) for cell in cells.values())
    assert new_notes + tie_notes == measure_truth.note_count_in_scope(
        measure_expected_loader.expected_cells(expected))
    assert tie_notes == measure_truth.tie_in_total
    assert len(cells) == measure_expected_loader.scope_display_cells(expected)


def test_old_man_truth_scope_tab_cells() -> None:
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    assert len(cells) == 17
    assert cells[1]["empty"] is True and cells[1]["column_sequence"] == ()
    assert sum(len(cell["new_notes"]) for cell in cells.values()) == 111


def test_full_scope_out_of_scope_detections_count_as_fabrication(tmp_path: Path) -> None:
    """truth_scope=full：expected 范围外的检测格也计入 fabrication 并显式计数（C5）。"""
    expected = expected_two_cells()
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    assert expected["truth_scope"]["kind"] == "full"
    # cell 3 不在 expected scope 内：计入 fabrication（避免范围外多检被静默忽略），
    # 但 note_f1 仍只按 expected 范围内格计算，不受范围外格影响。
    assert evaluation["metrics"]["fabrication"]["actual"] == 1
    assert evaluation["metrics"]["fabrication"]["status"] == "fail"
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0
    out_of_scope = evaluation["out_of_scope"]
    assert out_of_scope["scope_kind"] == "full"
    assert out_of_scope["cells"] == [3]
    assert out_of_scope["new_notes"] == 1
    assert out_of_scope["counted_in_fabrication"] is True
    metric = evaluation["metrics"]["out_of_scope_notes"]
    assert metric["status"] == "record" and metric["gate"] is False
    assert metric["actual"] == 1 and metric["observed"] == "fail"
    assert evaluation["actual_notes_total"] == evaluation["actual_notes"] + 1


def test_partial_scope_out_of_scope_detections_reported_not_fabrication(
        tmp_path: Path) -> None:
    """truth_scope=printed_range（old_man 类）：范围外格只计数记录，不伪造 fabrication。"""
    expected = expected_two_cells()
    expected["truth_scope"]["kind"] = "printed_range"
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    # 局部 truth 未覆盖的范围外格：单独计数/记录，不进入 fabrication（否则是 truth 缺口误判）
    assert evaluation["metrics"]["fabrication"]["actual"] == 0
    assert evaluation["metrics"]["fabrication"]["status"] == "pass"
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0
    out_of_scope = evaluation["out_of_scope"]
    assert out_of_scope["scope_kind"] == "printed_range"
    assert out_of_scope["cells"] == [3]
    assert out_of_scope["new_notes"] == 1
    assert out_of_scope["counted_in_fabrication"] is False
    metric = evaluation["metrics"]["out_of_scope_notes"]
    assert metric["actual"] == 1 and metric["observed"] == "fail"
    assert "scope_kind=printed_range" in metric["detail"]


def test_old_man_expected_tab_slides() -> None:
    """真实 expected：old_man m32 两条滑音，cell 11 的 string2 fret12/fret8。"""
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    slides = [(index,) + entry for index, cell in cells.items() for entry in cell["slides"]]
    assert slides == [(11, 2, 12, "intoFromBelow"), (11, 2, 8, "outDownwards")]
