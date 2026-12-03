"""measure 指标/门（M3-TAB）测试：合成 TAB-only dump + 真实 expected/truth 派生。"""
from __future__ import annotations

import base64
import json
from pathlib import Path

import pytest
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.measure import measure_truth as measure_truth_loader

ROOT = Path(__file__).resolve().parents[3]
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
        "measures": measures, "warnings": [],
    }), encoding="utf-8")
    for index in range(count):
        (dump / f"measure_{index + 1}.crop.png").write_bytes(PNG_1X1)
    return dump


def write_tab_dump(root: Path, measures: list[dict], *, legacy: bool = False) -> Path:
    import copy
    dump = root / "dump" / "measure"
    dump.mkdir(parents=True, exist_ok=True)
    payload_measures = copy.deepcopy(measures)
    columns_total = sum(len(measure.get("columns") or []) for measure in payload_measures)
    notes_total = sum(len(column.get("notes") or [])
                      for measure in payload_measures
                      for column in measure.get("columns") or [])
    summary = {"cells": len(payload_measures), "columns": columns_total,
               "notes": notes_total,
               "abstained": sum(1 for measure in payload_measures if measure.get("abstain"))}
    if legacy:
        summary = {"measures": len(payload_measures),
                   "abstained": summary["abstained"], "beats": 1, "notes": notes_total}
        for measure in payload_measures:
            measure.pop("columns", None)
            measure["beats"] = []
    payload: dict = {"schema_version": 1, "layer": "measure", "summary": summary,
                     "measures": payload_measures}
    (dump / "measure.json").write_text(json.dumps(payload, ensure_ascii=False),
                                       encoding="utf-8")
    return dump


def note(string: int, fret: int, tied: bool = False, mute: bool = False, *,
         slide_in: str | None = None, slide_out: str | None = None) -> dict:
    payload = {"string": string, "fret": fret, "tied": tied, "mute": mute}
    if slide_in is not None:
        payload["slide_in"] = slide_in
    if slide_out is not None:
        payload["slide_out"] = slide_out
    return payload


def column(x_ratio: float, notes: list[dict]) -> dict:
    return {"x_ratio": x_ratio, "notes": notes, "confidence": 0.9}


def expected_two_cells() -> dict:
    """expected/measure.json 同 schema 的子集（beats 仍在；TAB 指标从 beats 派生）。"""
    return {
        "schema_version": 1, "layer": "measure", "unit": "synthetic", "class": "P",
        "record_only": False,
        "truth": {"path": "truth/synthetic.gp5", "gp5_measures": 2, "notes_total": 2,
                  "tie_in_total": 0},
        "truth_scope": {"kind": "full", "printed_from": 1, "printed_to": 2,
                        "display_cells": 2, "sum_multi_rest": 2, "note_count": 2},
        "cells": [
            {"index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
             "bar_ticks": 1920,
             "beats": [
                 {"tick": 0, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]},
                 {"tick": 480, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 2, "fret": 5, "tie_in": False, "tie_out": False}]},
                 {"tick": 960, "duration_ticks": 960, "rest": True, "notes": []},
             ]},
            {"index": 2, "printed": 2, "multi_rest_count": 1, "source_measures": [2, 2],
             "bar_ticks": 1920,
             "beats": [{"tick": 0, "duration_ticks": 1920, "rest": True, "notes": []}]},
        ],
        "pending": [],
    }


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


def expected_slide_cells() -> dict:
    """一格两条 slide（对应 old_man m32）：string2 fret12 intoFromBelow、string2 fret8 outDownwards。"""
    expected = expected_two_cells()
    expected["cells"] = [{
        "index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
        "bar_ticks": 1920,
        "beats": [
            {"tick": 0, "duration_ticks": 240, "rest": False,
             "notes": [{"string": 2, "fret": 12, "tie_in": False, "tie_out": False,
                        "slides": ["intoFromBelow"]}]},
            {"tick": 240, "duration_ticks": 1680, "rest": False,
             "notes": [{"string": 2, "fret": 8, "tie_in": False, "tie_out": False,
                        "slides": ["outDownwards"]}]},
        ]}]
    expected["truth"]["notes_total"] = 2
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 1,
                               "display_cells": 1, "sum_multi_rest": 1, "note_count": 2}
    return expected


def expected_slide_both_sides_cell() -> dict:
    """一格一条音同时 slide-in + slide-out（expected 的 slides 展开成两条）。"""
    expected = expected_slide_cells()
    expected["cells"][0]["beats"] = [{
        "tick": 0, "duration_ticks": 1920, "rest": False,
        "notes": [{"string": 2, "fret": 12, "tie_in": False, "tie_out": False,
                   "slides": ["intoFromBelow", "outDownwards"]}]}]
    expected["truth"]["notes_total"] = 1
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 1,
                               "display_cells": 1, "sum_multi_rest": 1, "note_count": 1}
    return expected


def actual_measures() -> list[dict]:
    return [
        {"index": 1, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.2, [note(1, 3)]), column(0.5, [note(2, 5)])]},
        {"index": 2, "abstain": None, "evidence": [], "warnings": [], "columns": []},
    ]


def actual_slide_measures() -> list[dict]:
    """与 expected_slide_cells 完全匹配的 dump：12 左侧 intoFromBelow、8 右侧 outDownwards。"""
    return [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
             "columns": [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                         column(0.5, [note(2, 8, slide_out="outDownwards")])]}]


def evaluate(root: Path, measures: list[dict], expected: dict | None = None, *,
             second: bool = True, enabled: bool = True, legacy: bool = False,
             skeleton_count: int = 2) -> dict:
    expected = expected or expected_two_cells()
    dump_dir = write_tab_dump(root, measures, legacy=legacy)
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    second_dir = None
    if second:
        second_dir = write_tab_dump(root / "run2", measures, legacy=legacy)
    skeleton_dump = measure_mod.skeleton_mod.load_dump(
        write_skeleton_dump(root, skeleton_count))
    assert skeleton_dump is not None
    return measure_mod.evaluate_measure(
        expected, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dir, deterministic_enabled=enabled, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))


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


# --------------------------- 真实 expected/truth 派生 ---------------------------

REAL_UNITS = [("kletka", "P"), ("night_dancer", "P"),
              ("old_man_and_sea", "P"), ("hanabi", "V")]


@pytest.mark.parametrize("unit, cls", REAL_UNITS)
def test_expected_tab_cells_from_real_truth(unit: str, cls: str) -> None:
    unit_path = ROOT / "assessment" / cls / unit
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    measure_truth = measure_truth_loader.load_measure_truth(
        unit_path / "truth" / f"{unit}.gp5")
    new_notes = sum(len(cell["new_notes"]) for cell in cells.values())
    tie_notes = sum(len(cell["tie_notes"]) for cell in cells.values())
    assert new_notes + tie_notes == measure_truth.note_count_in_scope(
        measure_expected_loader.expected_cells(expected))
    assert tie_notes == measure_truth.tie_in_total
    assert len(cells) == measure_expected_loader.scope_display_cells(expected)


def test_old_man_truth_scope_tab_cells() -> None:
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    assert len(cells) == 17
    assert cells[1]["empty"] is True and cells[1]["column_sequence"] == ()
    assert sum(len(cell["new_notes"]) for cell in cells.values()) == 111


def test_truth_scope_filter_keeps_only_scoped_actual_cells(tmp_path: Path) -> None:
    """old_man：actual dump 有多余整页格（>17），评测只取 expected cells。"""
    expected = expected_two_cells()
    measures = actual_measures() + [
        {"index": 3, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.1, [note(4, 99)])]}]
    evaluation = evaluate(tmp_path, measures, expected)
    # cell 3 不在 expected scope 内：不参与 fabrication/note_f1
    assert evaluation["metrics"]["fabrication"]["actual"] == 0
    assert evaluation["metrics"]["tab_note_f1"]["value"] == 1.0


def test_old_man_expected_tab_slides() -> None:
    """真实 expected：old_man m32 两条滑音，cell 11 的 string2 fret12/fret8。"""
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    cells = measure_mod.expected_tab_cells(expected)
    slides = [(index,) + entry for index, cell in cells.items() for entry in cell["slides"]]
    assert slides == [(11, 2, 12, "intoFromBelow"), (11, 2, 8, "outDownwards")]


# --------------------------- tab_slide_notes（滑音硬门） ---------------------------


def test_tab_slide_notes_exact_match_passes(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path, actual_slide_measures(), expected_slide_cells())
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["gate"] is True
    assert slide["status"] == "pass"
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0
    assert "matched=2" in slide["detail"]


def test_tab_slide_notes_missing_one_fails(tmp_path: Path) -> None:
    measures = actual_slide_measures()
    # 删掉 8 的 outDownwards：只剩 1/2，必须 fail（不能靠 precision=1.0 混过）
    measures[0]["columns"] = [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                              column(0.5, [note(2, 8)])]
    evaluation = evaluate(tmp_path, measures, expected_slide_cells())
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "fail"
    assert slide["actual"] == 1 and slide["expected"] == 2
    assert any("tab_slide_notes" in line for line in evaluation["failures"])
    assert "outDownwards" in slide["detail"]  # 缺项写进 detail，便于 review
    assert evaluation["diff_cells"] == [1]


def test_tab_slide_notes_fabrication_when_expected_empty_fails(tmp_path: Path) -> None:
    measures = actual_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromBelow"
    evaluation = evaluate(tmp_path, measures)  # expected_two_cells 无滑音（class=P，硬门）
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "fail"
    assert slide["gate"] is True
    assert slide["actual"] == 1 and slide["expected"] == 0
    assert any("tab_slide_notes" in line for line in evaluation["failures"])


def test_tab_slide_notes_direction_mismatch_fails(tmp_path: Path) -> None:
    measures = actual_slide_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromAbove"
    evaluation = evaluate(tmp_path, measures, expected_slide_cells())
    assert evaluation["status"] == "fail"
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["status"] == "fail"
    assert "intoFromBelow" in slide["detail"] and "intoFromAbove" in slide["detail"]


def test_tab_slide_notes_in_and_out_same_note_counted(tmp_path: Path) -> None:
    measures = [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
                 "columns": [column(0.2, [note(2, 12, slide_in="intoFromBelow",
                                               slide_out="outDownwards")])]}]
    evaluation = evaluate(tmp_path, measures, expected_slide_both_sides_cell())
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0


def test_tab_slide_notes_record_only_unit_not_gated(tmp_path: Path) -> None:
    """非 gated 单元：slide 失配只记录（gate=False），不影响整体 verdict。"""
    expected = expected_slide_cells()
    expected["record_only"] = True
    measures = actual_slide_measures()
    measures[0]["columns"] = [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                              column(0.5, [note(2, 8)])]
    evaluation = evaluate(tmp_path, measures, expected)
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["gate"] is False
    assert slide["status"] == "fail"
    assert all("tab_slide_notes" not in line for line in evaluation["failures"])
    assert evaluation["status"] == "pass"


def test_tab_slide_notes_v_class_record_only(tmp_path: Path) -> None:
    """V 单元：truth 无 slide 数据，actual>0 只记录（gate=False、不参与 fail）。"""
    expected = expected_two_cells()
    expected["class"] = "V"
    measures = actual_measures()
    measures[0]["columns"][0]["notes"][0]["slide_in"] = "intoFromBelow"
    evaluation = evaluate(tmp_path, measures, expected)
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "record"
    assert slide["gate"] is False
    assert slide["observed"] == "fail"
    assert slide["actual"] == 1 and slide["expected"] == 0
    assert "V truth 无 slide 记录" in slide["detail"]
    assert any("tab_slide_notes" in item and "V truth" in item
               for item in evaluation["pending"])
    assert all("tab_slide_notes" not in line for line in evaluation["failures"])
    assert evaluation["status"] == "pass", evaluation["failures"]


def dump_measures_from_expected(expected: dict) -> list[dict]:
    """按 expected 的 beats 造一份“完美检测”的合成 dump（含 slide_in/slide_out 字段）。"""
    measures: list[dict] = []
    for cell in expected["cells"]:
        columns = []
        for position, beat in enumerate(cell.get("beats") or []):
            notes = []
            for raw_note in beat.get("notes") or []:
                raw = note(int(raw_note["string"]), int(raw_note["fret"]),
                           tied=bool(raw_note.get("tie_in")))
                for slide in raw_note.get("slides") or []:
                    raw["slide_in" if slide.startswith("into") else "slide_out"] = slide
                notes.append(raw)
            if notes:
                columns.append(column(0.05 + position * 0.1, notes))
        measures.append({"index": int(cell["index"]), "abstain": None,
                         "evidence": [], "warnings": [], "columns": columns})
    return measures


def test_tab_slide_notes_real_old_man_expected_perfect_dump_passes(tmp_path: Path) -> None:
    """真实 expected + 合成完美 dump（C++ 检测未接线时的集成替身）：old_man 2/2 pass。"""
    unit_path = ROOT / "assessment" / "P" / "old_man_and_sea"
    expected = measure_expected_loader.load_measure_expected(unit_path)
    assert expected is not None
    evaluation = evaluate(tmp_path, dump_measures_from_expected(expected), expected,
                          skeleton_count=len(expected["cells"]))
    assert evaluation["status"] == "pass", evaluation["failures"]
    slide = evaluation["metrics"]["tab_slide_notes"]
    assert slide["status"] == "pass"
    assert slide["actual"] == 2 and slide["expected"] == 2
    assert slide["value"] == 1.0
    assert evaluation["diff_cells"] == []


def test_report_measure_table_has_tab_slide_column() -> None:
    from aiaomr_assess.report import report as report_mod

    def measure_unit(unit_id: str, slide_metric: dict, cls: str = "P") -> dict:
        return {
            "id": unit_id, "class": cls, "status": "pass", "mode": "measure",
            "dev_only": False, "review_dir": f"assessment/review/ts/{cls}/{unit_id}",
            "measure": {
                "schema": "tab_columns",
                "metrics": {
                    "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                    "actual": 2, "expected": 2},
                    "tab_slide_notes": slide_metric,
                },
            },
        }

    report = {
        "schema_version": 1, "generated_at": "2026-11-27T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review/ts", "notes": "", "notes_detail": [],
        "units": [
            measure_unit("old_man_and_sea", {"status": "pass", "gate": True,
                                             "value": 1.0, "actual": 2, "expected": 2}),
            measure_unit("kletka", {"status": "fail", "gate": False,
                                    "value": 0.0, "actual": 1, "expected": 2}),
            measure_unit("hanabi", {"status": "record", "gate": False,
                                    "value": 0.0, "actual": 4, "expected": 0,
                                    "observed": "fail"}, cls="V"),
        ],
        "summary": {"units": 3, "pass": 3, "fail": 0, "pending": 0, "error": 0},
        "exit_code": 0,
    }
    lines = report_mod.render_markdown(report).splitlines()
    header_index = next(index for index, line in enumerate(lines)
                        if line.startswith("| class | id"))
    header = lines[header_index]
    separator = lines[header_index + 1]
    row = lines[header_index + 2]
    assert "tab_slide act/exp" in header
    assert len([cell for cell in header.split("|") if cell.strip()]) == \
        len([cell for cell in separator.split("|") if cell.strip()])
    assert "2/2 pass" in row
    # 非 gated 单元只记录：显示 record，不显示 pass/fail
    assert "1/2 record" in lines[header_index + 3]
    # V 单元（truth 无滑音数据）固定显示 record，即使 observed=fail
    v_row = lines[header_index + 4]
    assert "4/0 record" in v_row
    assert "4/0 fail" not in v_row and "4/0 pass" not in v_row
    assert "该门只新增滑音维度" in "\n".join(lines)
