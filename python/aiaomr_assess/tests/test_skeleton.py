"""skeleton dump 解析 / plan §6.3 指标测试。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess.core import expected as expected_loader
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from aiaomr_assess.truth import truth as truth_loader

ROOT = Path(__file__).resolve().parents[3]


def unit_path(unit: str) -> Path:
    return ROOT / "assessment" / "P" / unit


def expected_for(unit: str) -> dict:
    expected = expected_loader.load_expected(unit_path(unit))
    assert expected is not None
    return expected


def truth_for(unit: str) -> truth_loader.TruthSource:
    return truth_loader.load_gp5(unit_path(unit) / "truth" / f"{unit}.gp5")


def test_load_dump_tolerates_missing_meta(tmp_path: Path) -> None:
    dump_dir = tmp_path / "skeleton"
    dump_dir.mkdir()
    (dump_dir / "skeleton.json").write_text(json.dumps({
        "schema_version": 1, "layer": "skeleton",
        "systems": [{"index": 1, "page": 0, "deg": 20.0}],
        "measures": [{"index": 1, "system": 1, "page": 0, "printed": 0,
                      "multi_rest_count": 1, "box": [0, 0, 10, 10],
                      "header_clipped": False}],
        "warnings": [],
    }), encoding="utf-8")
    dump = skeleton_mod.load_dump(dump_dir)
    assert dump is not None
    assert dump.wired["clef_key_time"] is False
    assert dump.wired["marks"] is False
    assert dump.wired["multirest"] is False
    assert any("未接线" in item for item in dump.pending)


def test_load_dump_missing_file_returns_none(tmp_path: Path) -> None:
    assert skeleton_mod.load_dump(tmp_path / "nope") is None


def test_load_dump_bad_json_raises(tmp_path: Path) -> None:
    dump_dir = tmp_path / "skeleton"
    dump_dir.mkdir()
    (dump_dir / "skeleton.json").write_text("{not json", encoding="utf-8")
    with pytest.raises(skeleton_mod.DumpError):
        skeleton_mod.load_dump(dump_dir)


def test_clef_key_time_metric_inactive_until_wired() -> None:
    expected = expected_for("night_dancer")
    dump = skeleton_mod.SkeletonDump(
        dump_dir=Path("."), raw={}, systems=[], measures=[], meta={}, warnings=[],
        wired={"clef_key_time": False}, pending=[])
    metric = skeleton_mod._clef_key_time_ok(dump, expected)
    assert metric["status"] == "pending"


def test_clef_key_time_metric_passes_with_wired_meta() -> None:
    expected = expected_for("night_dancer")
    dump = skeleton_mod.SkeletonDump(
        dump_dir=Path("."), raw={}, systems=[], measures=[],
        meta={"clef": "bass", "key": {"fifths": -2, "major": True},
              "time_signatures": [{"measure": 1, "beats": 4, "beat_type": 4}]},
        warnings=[], wired={"clef_key_time": True}, pending=[])
    metric = skeleton_mod._clef_key_time_ok(dump, expected)
    assert metric["status"] == "pass", metric["detail"]


def test_structure_f1_wired_matches_expected_multirests() -> None:
    expected = expected_for("night_dancer")
    expected_marks = expected["p0_marks"]["multi_rests"]
    # C++ MultiRestMark.first_measure 是印刷号；expected 按 printed 匹配。
    actual_marks = [{"first_measure": mark["printed"], "count": mark["count"]}
                    for mark in expected_marks]
    dump = skeleton_mod.SkeletonDump(
        dump_dir=Path("."), raw={}, systems=[], measures=[],
        meta={"multi_rests": actual_marks,
              "barlines": [{"measure": 81, "kind": "final"}],
              "repeat_counts": [], "endings": [], "navigations": []},
        warnings=[], wired={"marks": True}, pending=[])
    metric = skeleton_mod._structure_f1(dump, expected)
    assert metric["status"] == "pass", metric["detail"]
    assert metric["value"] == 1.0
    dump.meta["multi_rests"] = actual_marks[:-1]
    metric = skeleton_mod._structure_f1(dump, expected)
    assert metric["status"] == "fail"


def test_structure_f1_old_man_scope_uses_printed_numbers() -> None:
    expected = expected_for("old_man_and_sea")
    # truth 区 17 格 → 3 个计数格 printed 1/9/17；范围外 39 只记录。
    dump = skeleton_mod.SkeletonDump(
        dump_dir=Path("."), raw={}, systems=[], measures=[],
        meta={"multi_rests": [
            {"first_measure": 1, "count": 8},
            {"first_measure": 9, "count": 8},
            {"first_measure": 17, "count": 8},
            {"first_measure": 39, "count": 5},
        ],
              "barlines": [{"measure": 1, "kind": "double"},
                           {"measure": 2, "kind": "double"},
                           {"measure": 3, "kind": "double"},
                           {"measure": 11, "kind": "double"},
                           {"measure": 17, "kind": "double"},
                           {"measure": 58, "kind": "final"}],
              "repeat_counts": [], "endings": [], "navigations": []},
        warnings=[], wired={"marks": True}, pending=[])
    metric = skeleton_mod._structure_f1(dump, expected)
    assert metric["status"] == "pass", metric["detail"]


def test_multirest_metric_pending_and_wired() -> None:
    expected = expected_for("night_dancer")
    truth = truth_for("night_dancer")
    cells = expected_loader.derive_scope_cells(expected, truth)
    scope_measures = [{"multi_rest_count": cell["multi_rest_count"]} for cell in cells]
    dump = skeleton_mod.SkeletonDump(
        dump_dir=Path("."), raw={}, systems=[], measures=[], meta={}, warnings=[],
        wired={"multirest": False}, pending=[])
    assert skeleton_mod._multirest_metric(
        dump, expected, scope_measures, truth)["status"] == "pending"
    dump.wired["multirest"] = True
    assert skeleton_mod._multirest_metric(
        dump, expected, scope_measures, truth)["status"] == "pass"
    broken = [dict(measure) for measure in scope_measures]
    broken[0]["multi_rest_count"] = 1
    assert skeleton_mod._multirest_metric(
        dump, expected, broken, truth)["status"] == "fail"
