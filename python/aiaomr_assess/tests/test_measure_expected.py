"""expected/measure.json 与 GP5 truth 的对账测试。"""
from __future__ import annotations

import copy
import hashlib
import json
from pathlib import Path

import pytest
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader

ROOT = Path(__file__).resolve().parents[3]
UNITS = [("kletka", "P", 65, 65, 480),
         ("night_dancer", "P", 81, 102, 352),
         ("old_man_and_sea", "P", 17, 38, 111),
         ("hanabi", "V", 69, 107, 303)]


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


@pytest.mark.parametrize("unit, cls, cells, expanded, notes", [
    (unit, cls, cells, expanded, notes) for unit, cls, cells, expanded, notes in UNITS])
def test_measure_expected_matches_truth(unit: str, cls: str, cells: int, expanded: int,
                                        notes: int) -> None:
    expected = measure_expected_loader.load_measure_expected(unit_path(unit, cls))
    assert expected is not None
    errors = measure_expected_loader.validate_measure_expected(expected, load_truth(unit, cls))
    assert errors == []
    assert len(measure_expected_loader.expected_cells(expected)) == cells
    assert measure_expected_loader.expected_expanded_sum(expected) == expanded
    assert measure_expected_loader.expected_note_count(expected) == notes
    assert measure_expected_loader.expected_ticks_per_beat(expected) == 480


def test_hanabi_is_truth_gated_by_user_request() -> None:
    expected = measure_expected_loader.load_measure_expected(unit_path("hanabi", "V"))
    assert expected is not None
    assert expected.get("gated") is True
    assert measure_expected_loader.record_only(expected) is False
    # 2026-11-20 换真实 GP 后，旧的 6 处 page/truth 冲突已消失；机制保留但当前为空。
    assert not (expected.get("truth_conflicts") or {}).get("cells")
    for unit, cls, *_ in UNITS[:3]:
        p_expected = measure_expected_loader.load_measure_expected(unit_path(unit, cls))
        assert p_expected is not None
        assert measure_expected_loader.record_only(p_expected) is False


def test_old_man_only_truth_scope_cells() -> None:
    expected = measure_expected_loader.load_measure_expected(
        unit_path("old_man_and_sea", "P"))
    assert expected is not None
    assert measure_expected_loader.scope_display_cells(expected) == 17
    cells = measure_expected_loader.expected_cells(expected)
    assert [cell["multi_rest_count"] for cell in cells[:4]] == [8, 8, 8, 1]
    assert cells[0]["beats"] == []
    assert cells[0]["source_measures"] == [1, 8]


def test_old_man_expected_carries_slides() -> None:
    expected = measure_expected_loader.load_measure_expected(
        unit_path("old_man_and_sea", "P"))
    assert expected is not None
    assert expected["schema_version"] == 2
    assert expected["truth"]["slide_notes_total"] == 2
    assert expected["truth"]["hammer_notes_total"] == 0
    cell = measure_expected_loader.expected_cells(expected)[10]
    slided = [note for beat in cell["beats"] for note in beat["notes"]
              if note.get("slides")]
    assert [(note["string"], note["fret"], note["slides"]) for note in slided] == [
        (2, 12, ["intoFromBelow"]),
        (2, 8, ["outDownwards"]),
    ]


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


def test_measure_expected_manifest_sha_matches() -> None:
    for unit, cls, *_ in UNITS:
        expected_dir = unit_path(unit, cls) / "expected"
        manifest = json.loads((expected_dir / "manifest.json").read_text(encoding="utf-8"))
        for name in ("skeleton.json", "measure.json"):
            digest = hashlib.sha256((expected_dir / name).read_bytes()).hexdigest()
            assert manifest["files"][name] == digest
