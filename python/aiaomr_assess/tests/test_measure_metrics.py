"""measure 指标/门（M3-TAB）测试：合成 TAB-only dump + 真实 expected/truth 派生。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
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


def expected_tie_cells() -> dict:
    """一格：tick0 新弹响 string1 fret3，tick480 同弦 tie 延续（tie_in=true）。"""
    expected = expected_two_cells()
    expected["cells"] = [{
        "index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
        "bar_ticks": 1920,
        "beats": [
            {"tick": 0, "duration_ticks": 480, "rest": False,
             "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": True}]},
            {"tick": 480, "duration_ticks": 480, "rest": False,
             "notes": [{"string": 1, "fret": 3, "tie_in": True, "tie_out": False}]},
            {"tick": 960, "duration_ticks": 960, "rest": True, "notes": []},
        ]}]
    expected["truth"]["notes_total"] = 1
    expected["truth"]["tie_in_total"] = 1
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 1,
                               "display_cells": 1, "sum_multi_rest": 1, "note_count": 2}
    return expected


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


def test_tab_tie_notes_recorded(tmp_path: Path) -> None:
    measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
                 "columns": [column(0.2, [note(1, 3)]),
                             column(0.5, [note(1, 3, tied=True)])]}]
    evaluation = evaluate(tmp_path, measures, expected_tie_cells())
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0
    tie = evaluation["metrics"]["tab_tie_notes"]
    assert tie["gate"] is False
    assert tie["actual"] == 1 and tie["expected"] == 1


def test_tab_column_order_mismatch_is_record_only(tmp_path: Path) -> None:
    measures = actual_measures()
    measures[0]["columns"] = [column(0.2, [note(2, 5)]), column(0.5, [note(1, 3)])]
    evaluation = evaluate(tmp_path, measures)
    order = evaluation["metrics"]["tab_column_order_ok"]
    assert order["status"] == "record" and order["observed"] == "fail"
    assert order["gate"] is False
    assert evaluation["status"] == "pass", evaluation["failures"]


def test_legacy_beats_schema_pending(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path, actual_measures(), legacy=True)
    assert evaluation["schema"] == measure_mod.SCHEMA_LEGACY
    assert evaluation["status"] == "pending", evaluation["failures"]
    metrics = evaluation["metrics"]
    assert metrics["tab_note_f1"]["status"] == "pending"
    assert metrics["tab_slide_notes"]["status"] == "pending"
    assert metrics["fabrication"]["status"] == "pending"
    assert metrics["measure_coverage"]["status"] == "pending"
    assert metrics["crop_ok"]["status"] == "pass"
    assert metrics["deterministic"]["status"] == "pass"


def test_missing_fields_pending(tmp_path: Path) -> None:
    measures = [{"index": 1}, {"index": 2}]
    evaluation = evaluate(tmp_path, measures)
    assert evaluation["schema"] == "unknown"
    assert evaluation["status"] == "pending"
    assert evaluation["metrics"]["tab_note_f1"]["status"] == "pending"
    assert evaluation["metrics"]["tab_slide_notes"]["status"] == "pending"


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


def test_smoke_measure_dump_tab_schema(tmp_path: Path) -> None:
    dump_dir = write_tab_dump(tmp_path, actual_measures())
    smoke = measure_mod.smoke_measure_dump(dump_dir)
    assert smoke["ok"] is True, smoke["problems"]
    assert smoke["schema"] == measure_mod.SCHEMA_TAB
    assert smoke["cells"] == 2 and smoke["columns"] == 2 and smoke["notes"] == 2


def test_smoke_measure_dump_legacy_fails(tmp_path: Path) -> None:
    dump_dir = write_tab_dump(tmp_path, actual_measures(), legacy=True)
    smoke = measure_mod.smoke_measure_dump(dump_dir)
    assert smoke["ok"] is False
    assert smoke["schema"] == measure_mod.SCHEMA_LEGACY


def test_smoke_measure_dump_missing(tmp_path: Path) -> None:
    smoke = measure_mod.smoke_measure_dump(tmp_path / "nope")
    assert smoke["ok"] is False
    assert smoke["schema"] == "missing"


def test_load_measure_dump_missing_returns_none(tmp_path: Path) -> None:
    assert measure_mod.load_measure_dump(tmp_path / "nope") is None


def test_load_measure_dump_bad_json_raises(tmp_path: Path) -> None:
    dump = tmp_path / "dump" / "measure"
    dump.mkdir(parents=True)
    (dump / "measure.json").write_text("{bad json", encoding="utf-8")
    with pytest.raises(measure_mod.MeasureDumpError):
        measure_mod.load_measure_dump(dump)
