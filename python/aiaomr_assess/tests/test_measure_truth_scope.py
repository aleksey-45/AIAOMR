"""真实 expected/truth 派生：TAB cells 与 truth scope 对齐。"""
from __future__ import annotations

from pathlib import Path

import pytest
from conftest import actual_measures, column, evaluate, expected_two_cells, note
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader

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


def test_truth_scope_filter_keeps_only_scoped_actual_cells(tmp_path: Path) -> None:
    """old_man：actual dump 有多余整页格（>17），评测只取 expected cells。"""
    expected = expected_two_cells()
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    # cell 3 不在 expected scope 内：不参与 fabrication/note_f1
    assert evaluation["metrics"]["fabrication"]["actual"] == 0
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0


def test_old_man_expected_tab_slides() -> None:
    """真实 expected：old_man m32 两条滑音，cell 11 的 string2 fret12/fret8。"""
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    slides = [(index,) + entry for index, cell in cells.items() for entry in cell["slides"]]
    assert slides == [(11, 2, 12, "intoFromBelow"), (11, 2, 8, "outDownwards")]