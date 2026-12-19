"""expected/skeleton.json 与 GP5 truth 的对账测试。"""
from __future__ import annotations

import copy
from pathlib import Path

import pytest
from aiaomr_assess.core import expected as expected_loader
from aiaomr_assess.truth import truth as truth_loader

ROOT = Path(__file__).resolve().parents[3]
UNITS = ["kletka", "night_dancer", "old_man_and_sea", "hanabi"]


def unit_path(unit: str) -> Path:
    for cls in ("P", "V", "S"):
        candidate = ROOT / "assessment" / cls / unit
        if candidate.is_dir():
            return candidate
    raise AssertionError(f"unknown unit {unit}")


def truth_for(unit: str) -> truth_loader.TruthSource:
    return truth_loader.load_gp5(unit_path(unit) / "truth" / f"{unit}.gp5")


pytestmark = pytest.mark.skipif(
    not all((unit_path(unit) / "expected" / "skeleton.json").is_file() for unit in UNITS),
    reason="需要 assessment/*/*/expected/skeleton.json（已冻结 expected）",
)


@pytest.mark.parametrize("unit", UNITS)
def test_expected_loads_and_matches_truth(unit: str) -> None:
    expected = expected_loader.load_expected(unit_path(unit))
    assert expected is not None
    errors = expected_loader.validate_expected(expected, truth_for(unit))
    assert errors == []


def test_validation_catches_broken_measure_sum() -> None:
    expected = expected_loader.load_expected(unit_path("night_dancer"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    broken["truth_scope"]["sum_multi_rest"] = 100
    errors = expected_loader.validate_expected(broken, truth_for("night_dancer"))
    assert any("sum_multi_rest" in error for error in errors)


def test_validation_catches_broken_printed_sequence() -> None:
    expected = expected_loader.load_expected(unit_path("kletka"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    broken["systems"][0]["printed"] = [1, 3]
    errors = expected_loader.validate_expected(broken, truth_for("kletka"))
    assert any("printed" in error for error in errors)


def test_validation_catches_wrong_system_count() -> None:
    expected = expected_loader.load_expected(unit_path("night_dancer"))
    assert expected is not None
    broken = copy.deepcopy(expected)
    broken["pages"][0]["systems"] = 8
    errors = expected_loader.validate_expected(broken, truth_for("night_dancer"))
    assert any("page 1" in error for error in errors)
