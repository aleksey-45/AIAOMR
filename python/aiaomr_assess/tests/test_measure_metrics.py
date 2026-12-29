"""measure 指标/门（M3-TAB）测试：合成 TAB-only dump。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.measure import measure as measure_mod
from conftest import (
    actual_measures,
    column,
    evaluate,
    expected_two_cells,
    note,
    write_skeleton_dump,
    write_tab_dump,
)


def test_tab_all_pass(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path, actual_measures())
    assert evaluation["schema"] == measure_mod.SCHEMA_TAB
    assert evaluation["status"] == "pass", evaluation["failures"]
    metrics = evaluation["metrics"]
    assert metrics["tab_note_f1"]["value"] == 1.0
    assert metrics["fabrication"]["actual"] == 0
    assert metrics["measure_coverage"]["value"] == 1.0
    assert metrics["tab_column_order_ok"]["value"] == 1.0
    # expected 无滑音、actual 也无：0/0 硬门 pass
    assert metrics["tab_slide_notes"]["status"] == "pass"
    assert metrics["tab_slide_notes"]["actual"] == 0
    assert metrics["tab_slide_notes"]["expected"] == 0
    # 非门指标统一 record 状态（observed 保留参考判定），不显示 pass/fail
    assert metrics["tab_tie_notes"]["status"] == "record"
    assert metrics["tab_tie_notes"]["observed"] == "pass"
    assert metrics["tab_column_order_ok"]["status"] == "record"
    assert metrics["tab_column_order_ok"]["observed"] == "pass"
    assert metrics["abstain_rate"]["status"] == "record"
    assert metrics["crop_ok"]["status"] == "pass"
    assert metrics["deterministic"]["status"] == "pass"
    assert metrics["fatal_free"]["status"] == "pass"


def test_tab_fabrication_fails(tmp_path: Path) -> None:
    measures = actual_measures()
    measures[1]["columns"] = [column(0.3, [note(4, 12)])]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["status"] == "fail"
    assert evaluation["metrics"]["fabrication"]["actual"] == 1
    assert any("fabrication" in line for line in evaluation["failures"])
    assert evaluation["metrics"]["tab_note_f1"]["value"] < 1.0


def test_all_abstain_fails_coverage_and_notes(tmp_path: Path) -> None:
    measures = [{"index": 1, "abstain": {"reason": "tab_scan_unavailable"},
                 "evidence": [], "warnings": [], "columns": []},
                {"index": 2, "abstain": {"reason": "tab_scan_unavailable"},
                 "evidence": [], "warnings": [], "columns": []}]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["status"] == "fail"
    assert evaluation["abstained"] == 2
    assert evaluation["metrics"]["measure_coverage"]["value"] == 0.0
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 0.0
    assert evaluation["metrics"]["abstain_rate"]["value"] == 1.0
    assert evaluation["metrics"]["fabrication"]["actual"] == 0


def test_multirest_empty_columns_covered(tmp_path: Path) -> None:
    expected = expected_two_cells()
    expected["cells"][0]["multi_rest_count"] = 2
    expected["cells"][0]["beats"] = []
    expected["truth_scope"]["sum_multi_rest"] = 3
    measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [], "columns": []},
                {"index": 2, "abstain": None, "evidence": [], "warnings": [], "columns": []}]
    evaluation = evaluate(tmp_path, measures, expected)
    assert evaluation["metrics"]["measure_coverage"]["value"] == 1.0
    assert evaluation["metrics"]["tab_column_order_ok"]["value"] == 1.0
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_zero_new_note_samples_is_na_but_zero_false_notes_still_gated(
        tmp_path: Path) -> None:
    """expected 全为休止（无新弹响样本）：tab_note_f1=N/A；fabrication/slide 零误报仍 pass。"""
    expected = expected_two_cells()
    for cell in expected["cells"]:
        cell["beats"] = [{"tick": 0, "duration_ticks": 1920, "rest": True, "notes": []}]
    expected["truth"]["notes_total"] = 0
    expected["truth_scope"]["note_count"] = 0
    measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
                 "columns": []},
                {"index": 2, "abstain": None, "evidence": [], "warnings": [],
                 "columns": []}]
    evaluation = evaluate(tmp_path, measures, expected)
    metrics = evaluation["metrics"]
    assert metrics["tab_note_f1"]["status"] == "N/A"
    assert metrics["tab_note_f1"].get("value") is None
    # 0/0 零误报语义保留（test_tab_all_pass 同口径）。
    assert metrics["tab_slide_notes"]["status"] == "pass"
    assert metrics["fabrication"]["status"] == "pass"
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_zero_expected_cells_ratios_are_na(tmp_path: Path) -> None:
    expected = expected_two_cells()
    expected["cells"] = []
    expected["truth"]["notes_total"] = 0
    expected["truth_scope"]["display_cells"] = 0
    expected["truth_scope"]["sum_multi_rest"] = 0
    empty_measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
                       "columns": []},
                      {"index": 2, "abstain": None, "evidence": [], "warnings": [],
                       "columns": []}]
    evaluation = evaluate(tmp_path, empty_measures, expected)
    metrics = evaluation["metrics"]
    for name in ("tab_note_f1", "measure_coverage", "tab_column_order_ok",
                 "abstain_rate"):
        assert metrics[name]["status"] == "N/A", name
        assert metrics[name].get("value") is None, name
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_deterministic_mismatch_fails(tmp_path: Path) -> None:
    dump_dir = write_tab_dump(tmp_path, actual_measures())
    second = write_tab_dump(tmp_path / "run2", actual_measures())
    payload = json.loads((second / "measure.json").read_text(encoding="utf-8"))
    payload["summary"]["cells"] += 1
    (second / "measure.json").write_text(json.dumps(payload, ensure_ascii=False),
                                         encoding="utf-8")
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    skeleton_dump = measure_mod.skeleton_mod.load_dump(write_skeleton_dump(tmp_path, 2))
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second, deterministic_enabled=True, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "fail"
    assert any("deterministic" in line for line in evaluation["failures"])


def test_deterministic_includes_rests_when_both_runs_have_it(tmp_path: Path) -> None:
    """C5：rests 纳入 deterministic（两跑都有可解析 rests.json 时比较 hash）。"""
    dump_dir = write_tab_dump(tmp_path, actual_measures())
    second = write_tab_dump(tmp_path / "run2", actual_measures())
    rests_payload = {"schema_version": 1, "layer": "measure", "summary": {},
                     "rests": [{"index": 1, "rests": [], "abstain": None}]}
    (dump_dir / "rests.json").write_text(json.dumps(rests_payload), encoding="utf-8")
    (second / "rests.json").write_text(json.dumps(rests_payload), encoding="utf-8")
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    metric = measure_mod._deterministic(dump, second, True)
    assert metric["status"] == "pass"
    assert metric["value"]["rests_compared"] is True
    assert metric["value"]["rests_sha256"]
    assert "rests hash 一致" in metric["detail"]

    mutated = dict(rests_payload)
    mutated["summary"] = {"rests": 1}
    (second / "rests.json").write_text(json.dumps(mutated), encoding="utf-8")
    metric = measure_mod._deterministic(dump, second, True)
    assert metric["status"] == "fail"
    assert "rests hash 不一致" in metric["detail"]

    # 第二跑没有 rests.json（旧测试/旧 exe）：不把缺失当确定性证据，只比 measure.json
    (second / "rests.json").unlink()
    metric = measure_mod._deterministic(dump, second, True)
    assert metric["status"] == "pass"
    assert metric["value"]["rests_compared"] is False
    assert "rests.json 未双跑可比" in metric["detail"]
