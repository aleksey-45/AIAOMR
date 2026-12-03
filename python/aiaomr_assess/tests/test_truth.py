"""truth loader / 显示格换算的单元测试（真实 GP5 fixture）。"""
from __future__ import annotations

from pathlib import Path

import pytest
from aiaomr_assess.truth import truth as truth_loader

ROOT = Path(__file__).resolve().parents[3]
UNITS = ["kletka", "night_dancer", "old_man_and_sea"]


def has_truth(unit: str) -> bool:
    return (ROOT / "assessment" / "P" / unit / "truth" / f"{unit}.gp5").is_file()


pytestmark = pytest.mark.skipif(
    not all(has_truth(unit) for unit in UNITS),
    reason="需要 assessment/P/*/truth/*.gp5（真实 fixture）",
)


def load(unit: str) -> truth_loader.TruthSource:
    return truth_loader.load_gp5(ROOT / "assessment" / "P" / unit / "truth" / f"{unit}.gp5")


def test_kletka_truth_structure() -> None:
    truth = load("kletka")
    assert truth.gp5_measures == 65
    assert truth.string_count == 4
    assert truth.tuning_midi == [43, 38, 33, 28]
    assert truth.empty_runs == [{"first": 1, "last": 2, "count": 2},
                                {"first": 64, "last": 65, "count": 2}]
    assert truth.time_signatures == [{"measure": 1, "beats": 4, "beat_type": 4}]
    assert truth.key_changes == [{"measure": 1, "fifths": -2, "major": True}]
    assert truth.repeats == [] and truth.endings == []


def test_night_dancer_truth_structure() -> None:
    truth = load("night_dancer")
    assert truth.gp5_measures == 102
    assert [run["count"] for run in truth.empty_runs] == [5, 8, 8, 1, 3, 2]


def test_old_man_truth_covers_first_38_measures() -> None:
    truth = load("old_man_and_sea")
    assert truth.gp5_measures == 38
    assert truth.empty_runs == [{"first": 1, "last": 24, "count": 24}]
    assert truth.key_changes == [{"measure": 1, "fifths": -1, "major": True}]


def test_kletka_display_model_none_keeps_65_cells() -> None:
    truth = load("kletka")
    cells = truth_loader.build_display_cells(truth, {"kind": "none"})
    assert len(cells) == 65
    assert truth_loader.display_measure_sum(cells) == 65
    assert [cell["printed"] for cell in cells] == list(range(1, 66))
    assert truth_loader.multi_rest_marks(cells) == []


def test_night_dancer_compressed_all_gives_81_cells_102_measures() -> None:
    truth = load("night_dancer")
    cells = truth_loader.build_display_cells(truth, {"kind": "compressed_all"})
    assert len(cells) == 81
    assert truth_loader.display_measure_sum(cells) == 102
    marks = truth_loader.multi_rest_marks(cells)
    assert [mark["display_index"] for mark in marks] == [1, 10, 19, 68, 81]
    assert [mark["count"] for mark in marks] == [5, 8, 8, 3, 2]
    # GP5 单格空小节（m69）是 count=1 的整小节休止，不是 multirest
    assert cells[50]["multi_rest_count"] == 1
    assert cells[50]["printed"] == 69


def test_old_man_explicit_runs_split_24_into_three_eights() -> None:
    truth = load("old_man_and_sea")
    model = {"kind": "explicit",
             "explicit_runs": [{"first": 1, "last": 24, "chunks": [8, 8, 8]}]}
    cells = truth_loader.build_display_cells(truth, model)
    assert len(cells) == 17
    assert truth_loader.display_measure_sum(cells) == 38
    assert [cell["multi_rest_count"] for cell in cells] == [8, 8, 8] + [1] * 14
    assert [cell["printed"] for cell in cells] == [1, 9, 17] + list(range(25, 39))


def test_scoped_cells_printed_range() -> None:
    truth = load("old_man_and_sea")
    model = {"kind": "explicit",
             "explicit_runs": [{"first": 1, "last": 24, "chunks": [8, 8, 8]}]}
    cells = truth_loader.build_display_cells(truth, model)
    scoped = truth_loader.scoped_cells(cells, {"kind": "printed_range", "printed_range": [1, 38]})
    assert len(scoped) == 17
    assert truth_loader.display_measure_sum(scoped) == 38


def test_bad_display_model_raises() -> None:
    truth = load("kletka")
    with pytest.raises(truth_loader.TruthError):
        truth_loader.build_display_cells(truth, {"kind": "bogus"})
    with pytest.raises(truth_loader.TruthError):
        truth_loader.build_display_cells(
            truth, {"kind": "explicit",
                    "explicit_runs": [{"first": 1, "last": 24, "chunks": [8, 8]}]})


def test_missing_truth_raises() -> None:
    with pytest.raises(truth_loader.TruthError):
        truth_loader.load_gp5(ROOT / "assessment" / "P" / "kletka" / "truth" / "nope.gp5")
