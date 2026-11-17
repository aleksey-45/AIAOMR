"""measure 指标/门测试：合成 measure dump（真实 C++ dump 字段见 M3a 契约，缺产物 skip）。"""
from __future__ import annotations

import base64
import json
from pathlib import Path

import pytest
from aiaomr_assess import measure as measure_mod

PNG_1X1 = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)


def write_skeleton_dump(root: Path, count: int) -> Path:
    dump = root / "dump" / "skeleton"
    dump.mkdir(parents=True, exist_ok=True)
    measures = [{"index": index + 1, "page": 0, "system": 1, "deg": 20.0,
                 "box": [0, 0, 100, 100], "printed": index + 1,
                 "multi_rest_count": 1, "header_clipped": index == 0,
                 "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                 "tab_lines": [120.0, 140.0, 160.0, 180.0]}
                for index in range(count)]
    (dump / "skeleton.json").write_text(json.dumps({
        "schema_version": 1, "layer": "skeleton",
        "systems": [{"index": 1, "page": 0, "band": [0, 0, 100, 200], "deg": 20.0,
                     "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                     "tab_lines": [120.0, 140.0, 160.0, 180.0]}],
        "measures": measures,
        "warnings": [],
    }), encoding="utf-8")
    for index in range(count):
        (dump / f"measure_{index + 1}.crop.png").write_bytes(PNG_1X1)
    return dump


def write_measure_dump(root: Path, measures: list[dict], overlays: bool = True) -> Path:
    dump = root / "dump" / "measure"
    dump.mkdir(parents=True, exist_ok=True)
    (dump / "measure.json").write_text(json.dumps({
        "schema_version": 1, "layer": "measure",
        "summary": {"measures": len(measures),
                    "beats": sum(len(m.get("beats") or []) for m in measures),
                    "notes": sum(len(b.get("notes") or [])
                                 for m in measures for b in m.get("beats") or []),
                    "abstained": sum(1 for m in measures if m.get("abstain"))},
        "measures": measures,
    }, ensure_ascii=False), encoding="utf-8")
    if overlays:
        for index in range(len(measures)):
            (dump / f"measure_{index + 1}.overlay.png").write_bytes(PNG_1X1)
    return dump


def expected_two_cells() -> dict:
    return {
        "schema_version": 1, "layer": "measure", "unit": "synthetic", "class": "P",
        "record_only": False, "ticks_per_beat": 480,
        "truth": {"path": "truth/synthetic.gp5", "gp5_measures": 2},
        "truth_scope": {"kind": "full", "printed_from": 1, "printed_to": 2,
                        "display_cells": 2, "sum_multi_rest": 2, "note_count": 2},
        "cells": [
            {"index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
             "time_signature": {"beats": 4, "beat_type": 4}, "bar_ticks": 1920,
             "beats": [
                 {"tick": 0, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]},
                 {"tick": 480, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 2, "fret": 5, "tie_in": False, "tie_out": False}]},
                 {"tick": 960, "duration_ticks": 960, "rest": True, "notes": []},
             ]},
            {"index": 2, "printed": 2, "multi_rest_count": 1, "source_measures": [2, 2],
             "time_signature": {"beats": 4, "beat_type": 4}, "bar_ticks": 1920,
             "beats": [{"tick": 0, "duration_ticks": 1920, "rest": True, "notes": []}]},
        ],
        "pending": [],
    }


def beats_for_actual(scale: int = 2) -> list[dict]:
    """C++ 侧以 960/quarter（scale=2）输出，检验 tick 归一化。"""
    return [
        {"tick": 0, "duration_ticks": 480 * scale, "rest": False,
         "notes": [{"tick": 0, "duration_ticks": 480 * scale,
                    "string": 1, "fret": 3, "tie_in": False, "tie_out": False}]},
        {"tick": 480 * scale, "duration_ticks": 480 * scale, "rest": False,
         "notes": [{"tick": 480 * scale, "duration_ticks": 480 * scale,
                    "string": 2, "fret": 5, "tie_in": False, "tie_out": False}]},
        {"tick": 960 * scale, "duration_ticks": 960 * scale, "rest": True, "notes": []},
    ]


def actual_measures(scale: int = 2) -> list[dict]:
    return [
        {"index": 1, "expanded_index": 1, "abstain": None,
         "beats": beats_for_actual(scale), "evidence": [], "warnings": []},
        {"index": 2, "expanded_index": 2, "abstain": None,
         "beats": [{"tick": 0, "duration_ticks": 1920 * scale, "rest": True, "notes": []}],
         "evidence": [], "warnings": []},
    ]


def evaluate(root: Path, measures: list[dict], *, second: bool = True,
             skeleton_count: int = 2, enabled: bool = True) -> dict:
    dump_dir = write_measure_dump(root, measures)
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    second_dir = None
    if second:
        second_root = root / "run2"
        second_dir = write_measure_dump(second_root, measures)
    skeleton_dump = measure_mod.skeleton_mod.load_dump(
        write_skeleton_dump(root, skeleton_count))
    assert skeleton_dump is not None
    return measure_mod.evaluate_measure(
        expected_two_cells(), None, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dir, deterministic_enabled=enabled, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))


def test_all_metrics_pass_with_tick_normalization(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path, actual_measures(scale=2))
    assert evaluation["ticks_ratio"] == 2.0
    assert evaluation["status"] == "pass", evaluation["failures"]
    metrics = evaluation["metrics"]
    assert metrics["note_f1"]["value"] == 1.0
    assert metrics["bar_duration_ok"]["value"] == 1.0
    assert metrics["measure_coverage"]["value"] == 1.0
    assert metrics["fabrication"]["actual"] == 0
    assert metrics["multi_rest_expansion"]["status"] == "pass"
    assert metrics["crop_ok"]["status"] == "pass"
    assert metrics["deterministic"]["status"] == "pass"


def test_all_abstain_stub_fails_coverage_and_notes(tmp_path: Path) -> None:
    measures = [{"index": 1, "expanded_index": 1,
                 "abstain": {"reason": "not_implemented"}, "beats": [],
                 "evidence": [], "warnings": []},
                {"index": 2, "expanded_index": 2,
                 "abstain": {"reason": "not_implemented"}, "beats": [],
                 "evidence": [], "warnings": []}]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["status"] == "fail"
    assert evaluation["abstained"] == 2
    assert evaluation["metrics"]["measure_coverage"]["value"] == 0.0
    assert evaluation["metrics"]["note_f1"]["value"] == 0.0
    assert evaluation["metrics"]["bar_duration_ok"]["value"] == 0.0
    # expected 没有多小节休止格 → multi_rest_expansion 没有可展开项，truth 侧一致即 pass
    assert evaluation["metrics"]["multi_rest_expansion"]["status"] == "pass"
    assert any("measure_coverage" in line for line in evaluation["failures"])
    assert any("note_f1" in line for line in evaluation["failures"])


def test_fabrication_extra_note_fails(tmp_path: Path) -> None:
    measures = actual_measures(scale=2)
    measures[1]["beats"] = [{"tick": 0, "duration_ticks": 1920 * 2, "rest": True,
                             "notes": []},
                            {"tick": 0, "duration_ticks": 0, "rest": False,
                             "notes": [{"tick": 0, "duration_ticks": 0, "string": 4,
                                        "fret": 12, "tie_in": False, "tie_out": False}]}]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["status"] == "fail"
    assert evaluation["metrics"]["fabrication"]["actual"] >= 1
    assert any("fabrication" in line for line in evaluation["failures"])


def test_missing_fields_marks_pending(tmp_path: Path) -> None:
    measures = [{"index": 1}, {"index": 2}]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["status"] == "pending", evaluation["failures"]
    metrics = evaluation["metrics"]
    assert metrics["note_f1"]["status"] == "pending"
    assert metrics["bar_duration_ok"]["status"] == "pending"
    assert metrics["measure_coverage"]["status"] == "pending"
    assert metrics["multi_rest_expansion"]["status"] == "pending"
    assert metrics["crop_ok"]["status"] == "pass"
    assert metrics["deterministic"]["status"] == "pass"


def test_deterministic_mismatch_fails(tmp_path: Path) -> None:
    dump_dir = write_measure_dump(tmp_path, actual_measures(scale=2))
    second = write_measure_dump(tmp_path / "run2", actual_measures(scale=2))
    (second / "measure_1.overlay.png").write_bytes(PNG_1X1 + b"\x00")
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    skeleton_dump = measure_mod.skeleton_mod.load_dump(write_skeleton_dump(tmp_path, 2))
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), None, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second, deterministic_enabled=True, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "fail"
    assert any("deterministic" in line for line in evaluation["failures"])


def test_multirest_cell_expected_empty_beats(tmp_path: Path) -> None:
    expected = expected_two_cells()
    expected["cells"][0]["multi_rest_count"] = 2
    expected["cells"][0]["beats"] = []
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 2,
                               "display_cells": 2, "sum_multi_rest": 3, "note_count": 0}
    dump_dir = write_measure_dump(tmp_path, [
        {"index": 1, "abstain": None, "beats": []},
        {"index": 2, "abstain": None, "beats": [{"tick": 0, "duration_ticks": 1920,
                                                 "rest": True, "notes": []}]},
    ])
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    skeleton_dump = measure_mod.skeleton_mod.load_dump(write_skeleton_dump(tmp_path, 2))
    evaluation = measure_mod.evaluate_measure(
        expected, None, dump=dump, skeleton_dump=skeleton_dump, second_dump_dir=None,
        deterministic_enabled=False, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["metrics"]["multi_rest_expansion"]["status"] == "pass"


def test_load_measure_dump_missing_returns_none(tmp_path: Path) -> None:
    assert measure_mod.load_measure_dump(tmp_path / "nope") is None


def test_load_measure_dump_bad_json_raises(tmp_path: Path) -> None:
    dump = tmp_path / "dump" / "measure"
    dump.mkdir(parents=True)
    (dump / "measure.json").write_text("{bad json", encoding="utf-8")
    with pytest.raises(measure_mod.MeasureDumpError):
        measure_mod.load_measure_dump(dump)
