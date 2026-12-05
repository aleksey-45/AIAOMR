"""休止符评估的 evaluate_measure 自动接线 + rests.json loader 测试。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from conftest import (
    actual_measures,
    annotations,
    expected_two_cells,
    rest,
    rest_cell,
    write_rests,
    write_skeleton_dump as write_tab_skeleton,
    write_tab_dump,
)
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from aiaomr_assess.staff import rests as rests_mod


def test_evaluate_measure_autoloads_rests(tmp_path: Path) -> None:
    """--until measure 的 evaluate_measure 自动从 dump/measure/rests.json 读 rest 指标。"""
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    write_rests(dump_dir, [
        rest_cell(1, [rest(1, "half", [40, 0, 60, 20])]),
        rest_cell(2, [rest(2, "whole", [60, 0, 90, 20])]),
    ], annotations=annotations([1, 2]))
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    # gated rest 指标会进入 pass/fail，但本用例全对
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["rest_ablation"] == "unavailable (template matcher is no-op)"
    rests_info = evaluation["rests"]
    assert rests_info["dump_present"] is True
    assert rests_info["gated"] is True
    assert rests_info["variant"] == "structure_only"
    metrics = evaluation["metrics"]
    assert metrics["rest_glyph_f1"]["status"] == "pass"
    assert metrics["rest_glyph_f1"]["gate"] is True
    assert metrics["rest_glyph_f1"]["value"] == 1.0
    assert metrics["rest_cell_exact"]["actual"] == 2
    assert metrics["rest_fabrication"]["actual"] == 0
    assert all("rest_" not in line for line in evaluation["failures"])


def test_evaluate_measure_without_rests_is_pending_not_failing(tmp_path: Path) -> None:
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "pass", evaluation["failures"]
    rests_info = evaluation["rests"]
    assert rests_info["dump_present"] is False
    assert evaluation["metrics"]["rest_glyph_f1"]["observed"] == "pending"


def test_bad_rests_json_does_not_crash_evaluate_measure(tmp_path: Path) -> None:
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    (dump_dir / "rests.json").write_text("{bad json", encoding="utf-8")
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["rests"]["dump_present"] is False
    assert any("不可解析" in note for note in evaluation["rests"]["warnings"])


def test_load_rest_dump_zero_based_indexes(tmp_path: Path) -> None:
    dump_dir = tmp_path / "measure"
    dump_dir.mkdir()
    (dump_dir / "rests.json").write_text(json.dumps({
        "schema_version": 1, "layer": "measure",
        "rests": [rest_cell(0, [rest(1, "whole")]), rest_cell(1, [])],
    }), encoding="utf-8")
    dump = rests_mod.load_rest_dump(dump_dir)
    assert dump is not None
    assert [cell["index"] for cell in dump.cells] == [1, 2]


def test_load_rest_dump_missing_returns_none(tmp_path: Path) -> None:
    assert rests_mod.load_rest_dump(tmp_path / "nope") is None


def test_load_rest_dump_bad_json_raises(tmp_path: Path) -> None:
    dump_dir = tmp_path / "measure"
    dump_dir.mkdir()
    (dump_dir / "rests.json").write_text("{bad json", encoding="utf-8")
    with pytest.raises(rests_mod.RestDumpError):
        rests_mod.load_rest_dump(dump_dir)