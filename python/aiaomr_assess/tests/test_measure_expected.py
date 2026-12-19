"""expected/measure.json 与 GP5 truth 的对账测试。"""
from __future__ import annotations

import copy
from pathlib import Path

import pytest
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader

ROOT = Path(__file__).resolve().parents[3]
UNITS = [("kletka", "P", 65),
         ("night_dancer", "P", 81),
         ("old_man_and_sea", "P", 17),
         ("hanabi", "V", 69)]


def unit_path(unit: str, cls: str) -> Path:
    return ROOT / "assessment" / cls / unit


def load_truth(unit: str, cls: str = "P") -> measure_truth_loader.MeasureTruth:
    return measure_truth_loader.load_measure_truth(
        unit_path(unit, cls) / "truth" / f"{unit}.gp5")


pytestmark = pytest.mark.skipif(
    not all((unit_path(unit, cls) / "expected" / "measure.json").is_file()
            for unit, cls, *_ in UNITS),
    reason="需要 assessment/*/*/expected/measure.json（已冻结 expected）",
)


@pytest.mark.parametrize("unit, cls, cells", UNITS)
def test_measure_expected_matches_truth(unit: str, cls: str, cells: int) -> None:
    expected = measure_expected_loader.load_measure_expected(unit_path(unit, cls))
    assert expected is not None
    errors = measure_expected_loader.validate_measure_expected(expected, load_truth(unit, cls))
    assert errors == []
    assert len(measure_expected_loader.expected_cells(expected)) == cells


def test_measure_expected_rejects_slide_mismatch() -> None:
    expected = measure_expected_loader.load_measure_expected(
        unit_path("old_man_and_sea", "P"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    notes = [note for cell in broken["cells"] for beat in cell["beats"]
             for note in beat["notes"] if note.get("slides")]
    notes[0]["slides"] = ["outUpwards"]
    errors = measure_expected_loader.validate_measure_expected(
        broken, load_truth("old_man_and_sea"))
    assert any("beats 与 truth 不一致" in error for error in errors)


def test_measure_expected_rejects_broken_beats() -> None:
    expected = measure_expected_loader.load_measure_expected(unit_path("kletka", "P"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    broken["cells"][2]["beats"][0]["notes"][0]["string"] = 4
    errors = measure_expected_loader.validate_measure_expected(
        broken, load_truth("kletka"))
    assert any("beats 与 truth 不一致" in error for error in errors)


def test_measure_expected_rejects_multirest_with_beats() -> None:
    expected = measure_expected_loader.load_measure_expected(unit_path("night_dancer", "P"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    broken["cells"][0]["beats"] = [{"tick": 0, "duration_ticks": 1920,
                                    "rest": True, "notes": []}]
    errors = measure_expected_loader.validate_measure_expected(
        broken, load_truth("night_dancer"))
    assert any("应 beats=[]" in error for error in errors)
