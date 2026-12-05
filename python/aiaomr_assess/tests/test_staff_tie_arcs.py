"""staff_tie_arcs（记录指标）测试：合成 truth/dump + 真实 gallery truth 推算。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from aiaomr_assess.report import report as report_mod
from aiaomr_assess.staff import staff

ROOT = Path(__file__).resolve().parents[3]


def _note(string: int = 1, *, tie_origin: bool = False,
          tie_from_previous: bool = False, pitch: int = 40) -> dict:
    return {"string": string, "writtenPitch": pitch, "hollow": False,
            "tieOrigin": tie_origin, "tieFromPrevious": tie_from_previous}


def _beat(notes: list[dict], *, name: str = "quarter", ticks: int = 960,
          rest: bool = False) -> dict:
    return {"durationName": name, "ticks": ticks, "rest": rest,
            "notes": notes, "tuplet": None}


def _bar(index: int, beats: list[dict]) -> dict:
    return {"index": index, "timeSignature": [4, 4], "keySignature": 0, "beats": beats}


def _plain_bar(index: int, string: int = 1) -> dict:
    return _bar(index, [_beat([_note(string)]) for _ in range(4)])


def _skeleton(bars: list[int]) -> dict:
    return {
        "systems": [{"index": 1, "page": 0, "deg": 20.0,
                    "rows": [{"kind": "staff",
                              "lines": [100.0, 120.0, 140.0, 160.0, 180.0]}]}],
        "measures": [{"index": position + 1, "printed": bar, "system": 1,
                      "box": [0, 50, 400, 300]}
                     for position, bar in enumerate(bars)],
    }


def _cell(index: int, *, heads: int = 4, connectors: list[dict] | None = None) -> dict:
    cell: dict[str, Any] = {
        "index": index, "box": [0, 50, 400, 300],
        "noteheads": [{"cy": 150, "fill": "filled"} for _ in range(heads)],
        "stems": [{"box": [1, 1, 2, 10]} for _ in range(heads)],
        "beams": [], "flags": [], "accidentals": [],
    }
    if connectors is not None:
        # 真实 staff.json 的 connector 必带 from_head/to_head；测试缺省按本格内弧（0→1）。
        cell["connectors"] = [
            {"from_head": 0, "to_head": 1, **connector} for connector in connectors
        ]
    return cell


def _tie_dump(*cells: dict) -> dict:
    return {"cells": list(cells)}


def _one_intra_bar_tie_truth() -> dict:
    """bar 53：beat0 tieOrigin → beat1 tieFromPrevious，expected=1。"""
    return {"bars": [_bar(53, [
        _beat([_note(tie_origin=True)]),
        _beat([_note(tie_from_previous=True)]),
        _beat([_note()]),
        _beat([_note()]),
    ])]}


def _evaluate(truth: dict, dump: dict, skeleton: dict) -> dict:
    return staff.evaluate(truth, dump, skeleton)


def test_tie_arcs_exact_match_is_record_and_passes() -> None:
    truth = _one_intra_bar_tie_truth()
    result = _evaluate(truth, _tie_dump(_cell(1, connectors=[{"kind": "tie"}])),
                       _skeleton([53]))
    assert result["status"] == "pass", result["failures"]
    metric = result["metrics"]["tie_arcs"]
    assert metric["status"] == "record"
    assert metric["observed"] == "pass"
    assert metric["actual"] == 1 and metric["expected"] == 1
    assert metric["matched"] == 1
    assert metric["diff_bars"] == []
    assert metric["expected_by_bar"] == {53: 1}


def test_tie_arcs_missing_arc_is_record_only_not_fail() -> None:
    truth = {"bars": [_bar(56, [
        _beat([_note(tie_origin=True)]),
        _beat([_note(tie_origin=True, tie_from_previous=True)]),
        _beat([_note(tie_from_previous=True)]),
        _beat([_note()]),
    ])]}
    result = _evaluate(truth, _tie_dump(_cell(1, connectors=[{"kind": "tie"}])),
                       _skeleton([56]))
    metric = result["metrics"]["tie_arcs"]
    assert metric["expected"] == 2 and metric["actual"] == 1
    assert metric["observed"] == "fail"
    assert metric["diff_bars"] == [{"bar": 56, "expected": 2, "actual": 1}]
    # record-only：记录项不进入 failures，不改变 verdict
    assert result["status"] == "pass", result["failures"]
    assert all("tie_arcs" not in line for line in result["failures"])


def test_tie_arcs_extra_arc_is_record_only_not_fail() -> None:
    truth = _one_intra_bar_tie_truth()
    result = _evaluate(truth, _tie_dump(_cell(1, connectors=[{"kind": "tie"},
                                                            {"kind": "tie"}])),
                       _skeleton([53]))
    metric = result["metrics"]["tie_arcs"]
    assert metric["expected"] == 1 and metric["actual"] == 2
    assert metric["observed"] == "fail"
    assert result["status"] == "pass", result["failures"]


def test_tie_arcs_cross_measure_connector_not_counted() -> None:
    """跨小节 tie 挂在右格、另一端 from_head=-1；tie_arcs 只数 intra-bar，不能多算。"""
    truth = _one_intra_bar_tie_truth()
    dump = _tie_dump(_cell(1, connectors=[
        {"kind": "tie", "from_head": 0, "to_head": 1},
        {"kind": "tie", "from_head": -1, "to_head": 0},
    ]))
    metric = _evaluate(truth, dump, _skeleton([53]))["metrics"]["tie_arcs"]
    assert metric["actual"] == 1
    assert metric["observed"] == "pass"


def test_tie_arcs_truth_without_tie_marks_is_pending() -> None:
    """truth 没 tie 标注（kletka/night_dancer/hanabi）：expected 不可用，记 pending 而非 fail。"""
    truth = {"bars": [_plain_bar(13)]}
    result = _evaluate(truth, _tie_dump(_cell(1, connectors=[{"kind": "tie"}])),
                       _skeleton([13]))
    metric = result["metrics"]["tie_arcs"]
    assert metric["status"] == "record"
    assert metric["observed"] == "pending"
    assert metric["actual"] == 1 and metric["expected"] == 0
    assert "无 tie 标注" in metric["detail"]
    assert result["status"] == "pass", result["failures"]


def test_tie_arcs_cross_bar_tie_not_counted() -> None:
    """bar54 末音 tieOrigin → bar55 首音 tieFromPrevious：跨 bar，不计入 expected。"""
    bars = [
        _bar(54, [_beat([_note()]), _beat([_note()]), _beat([_note()]),
                  _beat([_note(tie_origin=True)])]),
        _bar(55, [_beat([_note(tie_from_previous=True)]), _beat([_note()]),
                  _beat([_note()]), _beat([_note()])]),
    ]
    truth = {"bars": bars}
    expected = staff.expected_tie_arcs(truth)
    assert expected == {54: 0, 55: 0}
    result = _evaluate(truth, _tie_dump(_cell(1, connectors=[]),
                                        _cell(2, connectors=[])), _skeleton([54, 55]))
    metric = result["metrics"]["tie_arcs"]
    assert metric["expected"] == 0 and metric["actual"] == 0
    assert metric["observed"] == "pass"
    assert result["status"] == "pass", result["failures"]


def test_tie_arcs_slur_connectors_ignored() -> None:
    truth = _one_intra_bar_tie_truth()
    dump = _tie_dump(_cell(1, connectors=[{"kind": "slur"}, {"kind": "tie"}]))
    metric = _evaluate(truth, dump, _skeleton([53]))["metrics"]["tie_arcs"]
    assert metric["actual"] == 1 and metric["observed"] == "pass"


def test_tie_arcs_old_schema_without_connectors_is_pending() -> None:
    truth = _one_intra_bar_tie_truth()
    result = _evaluate(truth, _tie_dump(_cell(1)), _skeleton([53]))
    metric = result["metrics"]["tie_arcs"]
    assert metric["status"] == "record"
    assert metric["observed"] == "pending"
    assert metric["actual"] is None
    assert metric["expected"] == 1
    assert "connectors" in metric["detail"] and "pending" in metric["detail"]
    assert result["status"] == "pass", result["failures"]


def test_gallery_truth_expected_tie_arcs_total_and_per_bar() -> None:
    truth = json.loads(
        (ROOT / "assessment" / "P" / "staff_gallery" / "truth"
         / "staff_symbols_truth.json").read_text(encoding="utf-8"))
    arcs = staff.expected_tie_arcs(truth)
    assert sum(arcs.values()) == 8
    assert {bar: count for bar, count in arcs.items() if count} == {
        53: 1, 56: 2, 57: 2, 58: 1, 59: 2}
    # bar54→55 的跨 bar tie 不计
    assert arcs[54] == 0 and arcs[55] == 0


def test_report_staff_table_has_tie_arcs_column() -> None:
    unit = {
        "id": "staff_gallery", "class": "P", "status": "pass", "mode": "staff",
        "dev_only": False,
        "review_dir": "assessment/review/ts/P/staff_gallery",
        "truth": {"type": "staff_symbols", "path": "x"},
        "metrics": {
            "head_recall": {"actual": 648, "expected": 648},
            "head_precision_extra": {"actual": 0},
            "hollow": {"actual": 24, "expected": 24},
            "actual_totals": {"stems": 599, "beams": 255, "flags": 42, "hooks": 62},
            "expected_totals": {"stems": 599, "beams": 255, "flags": 42, "hooks": 62},
            "counts_mismatch_bars": {"status": "pass", "value": 0},
            "accidentals": {"bars": 88, "failed": 0, "status": "pass"},
            "bars": {"present": 88, "expected": 88},
            "tie_arcs": {"status": "record", "observed": "pass", "actual": 8,
                         "expected": 8, "matched": 8, "diff_bars": []},
        },
    }
    report = {
        "schema_version": 1, "generated_at": "2026-11-27T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review/ts", "notes": "", "notes_detail": [],
        "units": [unit],
        "summary": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0},
        "exit_code": 0,
    }
    text = report_mod.render_markdown(report)
    header = next(line for line in text.splitlines()
                  if line.startswith("| unit | status | heads act/exp"))
    row = next(line for line in text.splitlines()
               if line.startswith("| P/staff_gallery |"))
    assert "tie_arcs act/exp record" in header
    assert "8/8 record" in row
    assert "expected 仅 intra-bar tie" in text


def test_gp5_marks_slide_tie_record_metric() -> None:
    truth = _one_intra_bar_tie_truth()
    cell = _cell(1, connectors=[{"kind": "tie"}])
    cell["slides"] = [{"box": [10, 20, 4, 6]}]
    expected_measure = {
        "cells": [{
            "index": 1,
            "beats": [
                {"notes": [{"slides": ["intoFromBelow"], "tie_in": False}]},
                {"notes": [{"slides": [], "tie_in": True}]},
            ],
        }]
    }
    result = staff.evaluate(truth, _tie_dump(cell), _skeleton([53]),
                            expected_measure=expected_measure)
    metric = result["metrics"]["gp5_marks"]
    assert metric["status"] == "record"
    assert metric["slides"]["expected"] == 1
    assert metric["slides"]["actual"] == 1
    assert metric["ties"]["expected"] == 1
    assert metric["ties"]["actual"] == 1
    assert metric["observed"] == "pass"
    assert "右格" in metric["detail"]


def test_gp5_marks_v_slides_record_only() -> None:
    """V 的 GP truth 无 slide：actual>0 只记录，不把 observed 判 fail。"""
    truth = _one_intra_bar_tie_truth()
    cell = _cell(1, connectors=[{"kind": "tie"}])
    cell["slides"] = [{"box": [10, 20, 4, 6]}]
    expected_measure = {
        "class": "V",
        "cells": [{"index": 1, "beats": [{"notes": [{"slides": [], "tie_in": True}]}]}],
    }
    metric = staff.evaluate(truth, _tie_dump(cell), _skeleton([53]),
                            expected_measure=expected_measure)["metrics"]["gp5_marks"]
    assert metric["slides"]["actual"] == 1 and metric["slides"]["expected"] == 0
    assert metric["slides_record_only"] is True
    assert metric["observed"] == "pass"
    assert "V truth 无 slide 记录" in metric["detail"]
