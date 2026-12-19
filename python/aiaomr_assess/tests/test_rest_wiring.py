"""休止符评估的 evaluate_measure 自动接线测试。"""
from __future__ import annotations

from pathlib import Path

from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from conftest import (
    actual_measures,
    annotations,
    expected_two_cells,
    rest,
    rest_cell,
    write_rests,
    write_tab_dump,
)
from conftest import (
    write_skeleton_dump as write_tab_skeleton,
)


def _evaluate(tmp_path: Path, prepare_dump=None) -> dict:
    """按 --until measure 的自动接线跑 evaluate_measure；可选先写/破坏 rests.json。"""
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    if prepare_dump is not None:
        prepare_dump(dump_dir)
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    return measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))


def test_evaluate_measure_autoloads_rests(tmp_path: Path) -> None:
    """--until measure 的 evaluate_measure 自动从 dump/measure/rests.json 读 rest 指标。"""
    evaluation = _evaluate(tmp_path, lambda dump_dir: write_rests(
        dump_dir, [
            rest_cell(1, [rest(1, "half", [40, 0, 60, 20])]),
            rest_cell(2, [rest(2, "whole", [60, 0, 90, 20])]),
        ], annotations=annotations([1, 2])))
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
    evaluation = _evaluate(tmp_path)
    assert evaluation["status"] == "pass", evaluation["failures"]
    rests_info = evaluation["rests"]
    assert rests_info["dump_present"] is False
    assert evaluation["metrics"]["rest_glyph_f1"]["observed"] == "pending"


def test_bad_rests_json_does_not_crash_evaluate_measure(tmp_path: Path) -> None:
    evaluation = _evaluate(tmp_path, lambda dump_dir: (dump_dir / "rests.json").write_text(
        "{bad json", encoding="utf-8"))
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["rests"]["dump_present"] is False
    assert any("不可解析" in note for note in evaluation["rests"]["warnings"])
