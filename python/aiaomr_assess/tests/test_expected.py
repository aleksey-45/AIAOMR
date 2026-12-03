"""expected/skeleton.json 与 GP5 truth 的对账测试。"""
from __future__ import annotations

import copy
import json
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


@pytest.mark.parametrize("unit, cells, systems", [
    ("kletka", 65, 17),
    ("night_dancer", 81, 27),
    ("old_man_and_sea", 58, 18),
    ("hanabi", 69, 13),
])
def test_expected_page_and_system_sums(unit: str, cells: int, systems: int) -> None:
    expected = expected_loader.load_expected(unit_path(unit))
    assert expected is not None
    systems_data = expected_loader.expected_systems(expected)
    assert len(systems_data) == systems
    assert sum(int(system["display_cells"]) for system in systems_data) == cells
    assert sum(int(page["display_cells"]) for page in expected["pages"]) == cells


def test_hanabi_layout_frozen_from_calibrator_prototype() -> None:
    expected = expected_loader.load_expected(unit_path("hanabi"))
    assert expected is not None
    assert expected_loader.layout_pending(expected) is False
    assert [int(page["systems"]) for page in expected["pages"]] == [9, 4]
    assert [int(page["display_cells"]) for page in expected["pages"]] == [49, 20]


def test_old_man_truth_scope_and_full_page_numbers() -> None:
    expected = expected_loader.load_expected(unit_path("old_man_and_sea"))
    assert expected is not None
    assert expected_loader.scope_is_full(expected) is False
    scope = expected_loader.truth_scope(expected)
    assert scope["printed_from"] == 1 and scope["printed_to"] == 38
    assert scope["display_cells"] == 17
    assert scope["sum_multi_rest"] == 38
    assert expected_loader.expected_scope_display_cells(expected) == 17
    assert expected_loader.expected_measure_sum(expected) == 38
    full_page = expected_loader.expected_full_page(expected)
    assert full_page["systems"] == 18
    assert full_page["display_cells"] == 58
    assert full_page["sum_multi_rest"] == 137
    scoped_systems = [system for system in expected_loader.expected_systems(expected)
                      if system.get("truth_scope")]
    assert [system["index"] for system in scoped_systems] == [1, 2, 3, 4, 5]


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


def test_expected_manifest_sha_matches() -> None:
    import hashlib
    for unit in UNITS:
        expected_file = unit_path(unit) / "expected" / "skeleton.json"
        manifest_file = unit_path(unit) / "expected" / "manifest.json"
        assert manifest_file.is_file()
        manifest = json.loads(manifest_file.read_text(encoding="utf-8"))
        recorded = manifest["files"]["skeleton.json"]
        assert recorded == hashlib.sha256(expected_file.read_bytes()).hexdigest()
