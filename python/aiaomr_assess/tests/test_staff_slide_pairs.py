"""staff slide_pairs / SlideTo 评分：truth 归一化、硬门、single_slides 记录、relation_only。"""
from __future__ import annotations

from aiaomr_assess.staff import staff


def _beat(ticks: int = 960, name: str = "quarter", *, rest: bool = False) -> dict:
    return {"durationName": name, "ticks": ticks, "rest": rest, "tuplet": None,
            "notes": [] if rest else [{"writtenPitch": 40, "hollow": False}]}


def _fixture(*, slide_pairs=None, slur_ranges=None, single_slides=None,
             cell_slide_pairs=None, connectors=None, raw_slides=None,
             bars: int = 1) -> tuple[dict, dict, dict]:
    truth: dict = {"bars": [
        {"index": i, "timeSignature": [4, 4], "keySignature": 0,
         "beats": [_beat() for _ in range(4)]}
        for i in range(1, bars + 1)
    ]}
    if slide_pairs is not None:
        truth["slide_pairs"] = slide_pairs
    if slur_ranges is not None:
        truth["slur_ranges"] = slur_ranges
    if single_slides is not None:
        truth["single_slides"] = single_slides
    skeleton = {
        "systems": [{"index": 1, "page": 0, "deg": 20.0,
                     "rows": [{"kind": "staff",
                               "lines": [100.0, 120.0, 140.0, 160.0, 180.0]}]}],
        "measures": [{"index": i, "printed": i, "system": 1, "box": [0, 50, 400, 300]}
                     for i in range(1, bars + 1)],
    }
    cells = []
    for i in range(1, bars + 1):
        cell = {"index": i, "box": [0, 50, 400, 300],
                "noteheads": [{"cy": 150, "fill": "filled"}] * 4,
                "stems": [{"box": [1, 1, 2, 10]}] * 4,
                "beams": [], "flags": [], "accidentals": []}
        if connectors is not None:
            cell["connectors"] = connectors(i) if callable(connectors) else connectors
        if raw_slides is not None:
            cell["slides"] = raw_slides(i) if callable(raw_slides) else raw_slides
        if cell_slide_pairs is not None:
            cell["slide_pairs"] = (cell_slide_pairs(i) if callable(cell_slide_pairs)
                                   else cell_slide_pairs)
        cells.append(cell)
    return truth, skeleton, {"cells": cells}


def _pair(bar: int, from_beat: int, to_beat: int, kind: str, *,
          from_string: int = 1, from_fret: int = 3,
          to_string: int = 1, to_fret: int = 6) -> dict:
    return {"bar": bar, "from_beat": from_beat, "to_beat": to_beat,
            "from_string": from_string, "from_fret": from_fret,
            "to_string": to_string, "to_fret": to_fret, "kind": kind}


def test_legacy_list_normalized_and_legato_gate_passes() -> None:
    truth, skeleton, dump = _fixture(
        slide_pairs=[[[1, 1], [1, 2], "legato"], [[1, 2], [1, 3], "legato"]],
        cell_slide_pairs=[{"kind": "legato_slide", "from_head": 0, "to_head": 1},
                          {"kind": "legato_slide", "from_head": 1, "to_head": 2}])
    entries = staff.normalized_slide_pairs(truth)
    assert [(item["bar"], item["from_beat"], item["to_beat"], item["kind"])
            for item in entries] == [(1, 0, 1, "legato_slide"), (1, 1, 2, "legato_slide")]
    result = staff.evaluate(truth, dump, skeleton)
    legato = result["metrics"]["legato_slide_to"]
    assert legato["status"] == "pass" and legato["observed"] == "pass"
    assert legato["gate"] is True
    assert legato["expected"] == legato["actual"] == legato["matched"] == 2
    assert legato["precision"] == legato["recall"] == legato["f1"] == 1.0
    assert result["metrics"]["shift_slide_to"]["status"] == "pass"
    assert result["status"] == "pass", result["failures"]


def test_kind_alias_and_cross_bar_pair_not_counted() -> None:
    truth, skeleton, dump = _fixture(
        slide_pairs=[
            _pair(1, 2, 3, "shift"),
            [[1, 4], [2, 1], "legato"],  # 跨小节：不计入 intra-bar expected
        ],
        cell_slide_pairs=[{"kind": "shift_slide", "from_head": 2, "to_head": 3}])
    entries = staff.normalized_slide_pairs(truth)
    assert entries[0]["kind"] == "shift_slide"
    assert entries[1]["from_bar"] == 1 and entries[1]["to_bar"] == 2
    assert staff.expected_slide_pairs(truth, "shift_slide") == {1: 1}
    assert staff.expected_slide_pairs(truth, "legato_slide") == {1: 0}
    result = staff.evaluate(truth, dump, skeleton)
    assert result["metrics"]["shift_slide_to"]["actual"] == 1
    assert result["metrics"]["legato_slide_to"]["status"] == "pass"
    assert result["status"] == "pass", result["failures"]


def test_legacy_slur_range_alias_normalized_and_deduped() -> None:
    # 旧单元把 legato_slide 放在 slur_ranges；同一 pair 又在 slide_pairs 时只算一次。
    truth, skeleton, dump = _fixture(
        slide_pairs=[_pair(1, 0, 1, "legato_slide")],
        slur_ranges=[{"bar": 1, "from_beat": 0, "to_beat": 1, "kind": "legato_slide"}],
        cell_slide_pairs=[{"kind": "legato_slide", "from_head": 0, "to_head": 1}])
    assert len(staff.normalized_slide_pairs(truth)) == 1
    result = staff.evaluate(truth, dump, skeleton)
    assert result["metrics"]["legato_slide_to"]["expected"] == 1
    assert result["metrics"]["legato_slide_to"]["actual"] == 1
    assert result["metrics"]["slur_arcs"]["expected"] == 0
    assert result["status"] == "pass", result["failures"]

    # 只有 slur_ranges 别名、没有 slide_pairs key：归一化后同样进 legato 硬门。
    alias_truth, alias_skeleton, alias_dump = _fixture(
        slur_ranges=[{"bar": 1, "from_beat": 0, "to_beat": 1, "kind": "legato_slide"}],
        cell_slide_pairs=[{"kind": "legato_slide", "from_head": 0, "to_head": 1}])
    alias = staff.evaluate(alias_truth, alias_dump, alias_skeleton)
    assert alias["metrics"]["legato_slide_to"]["expected"] == 1
    assert alias["metrics"]["legato_slide_to"]["status"] == "pass"
    assert alias["metrics"]["slur_arcs"]["expected"] == 0
    assert alias["status"] == "pass", alias["failures"]


def test_slide_pair_mismatch_is_hard_gate_failure() -> None:
    truth, skeleton, dump = _fixture(
        slide_pairs=[_pair(1, 0, 1, "legato_slide")],
        cell_slide_pairs=[{"kind": "shift_slide", "from_head": 0, "to_head": 1},
                          {"kind": "legato_slide", "from_head": -1, "to_head": 2}])
    result = staff.evaluate(truth, dump, skeleton)
    legato = result["metrics"]["legato_slide_to"]
    shift = result["metrics"]["shift_slide_to"]
    assert legato["status"] == "fail" and legato["observed"] == "fail"
    assert legato["expected"] == 1 and legato["actual"] == 0
    assert legato["diff_bars"] == [{"bar": 1, "expected": 1, "actual": 0}]
    assert shift["status"] == "fail" and shift["expected"] == 0 and shift["actual"] == 1
    assert result["status"] == "fail"
    assert any("legato_slide_to" in line for line in result["failures"])
    assert any("shift_slide_to" in line for line in result["failures"])


def test_slide_metrics_pending_without_truth_annotation() -> None:
    truth, skeleton, dump = _fixture(
        cell_slide_pairs=[{"kind": "legato_slide", "from_head": 0, "to_head": 1}])
    result = staff.evaluate(truth, dump, skeleton)
    legato = result["metrics"]["legato_slide_to"]
    assert legato["status"] == "pending" and legato["observed"] == "pending"
    assert legato["expected"] is None and legato["actual"] is None
    assert legato["gate"] is False
    assert result["metrics"]["shift_slide_to"]["expected"] is None
    assert result["status"] == "pass"
    assert result["failures"] == []


def test_slide_gate_pending_when_old_dump_lacks_slide_pairs() -> None:
    truth, skeleton, dump = _fixture(slide_pairs=[_pair(1, 0, 1, "legato_slide")])
    result = staff.evaluate(truth, dump, skeleton)
    legato = result["metrics"]["legato_slide_to"]
    assert legato["status"] == "pending" and legato["observed"] == "pending"
    assert legato["gate"] is True
    assert legato["expected"] == 1 and legato["actual"] is None
    shift = result["metrics"]["shift_slide_to"]
    assert shift["status"] == "pending" and shift["expected"] == 0
    assert result["status"] == "pending"
    assert result["failures"] == []
    assert len(result["pending"]) == 2


def test_slur_expected_only_counts_independent_slurs() -> None:
    truth, skeleton, dump = _fixture(
        slur_ranges=[
            {"bar": 1, "from_beat": 0, "to_beat": 1},
            {"bar": 1, "from_beat": 1, "to_beat": 2, "kind": "slur"},
            {"bar": 1, "from_beat": 2, "to_beat": 3, "kind": "hammer"},
            {"bar": 1, "from_beat": 2, "to_beat": 3, "kind": "pull"},
            {"bar": 1, "from_beat": 2, "to_beat": 3, "kind": "legato_slide"},
        ],
        connectors=[{"kind": "slur", "from_head": 0, "to_head": 1},
                    {"kind": "tie", "from_head": 1, "to_head": 2}],
        cell_slide_pairs=[])
    result = staff.evaluate(truth, dump, skeleton)
    slur = result["metrics"]["slur_arcs"]
    assert slur["status"] == "record"
    assert slur["expected"] == 2 and slur["actual"] == 1
    assert slur["observed"] == "fail"
    assert result["metrics"]["legato_slide_to"]["expected"] == 1


def test_gp5_marks_counts_pairs_plus_single_slides_without_double_count() -> None:
    expected_measure = {"class": "P", "cells": [{"index": 1, "beats": [{"notes": [
        {"slides": ["legatoSlideTo"]},
        {"slides": ["outDownwards"]},
        {"slides": ["outDownwards"]},
    ]}]}]}
    truth, skeleton, dump = _fixture(
        cell_slide_pairs=[{"kind": "legato_slide", "from_head": 0, "to_head": 1}],
        raw_slides=[
            {"from_head": 0, "to_head": 1},   # pair 候选：已由 slide_pairs 计，不双计
            {"from_head": 2, "to_head": 2},   # 单侧/同 head
            {"from_head": -1, "to_head": 3},  # 单侧
        ])
    result = staff.evaluate(truth, dump, skeleton, expected_measure=expected_measure)
    marks = result["metrics"]["gp5_marks"]
    assert marks["status"] == "record"
    assert marks["slides"] == {"expected": 3, "actual": 3, "matched": 3}
    assert marks["observed"] == "pass"


def test_single_slides_record_only() -> None:
    truth, skeleton, dump = _fixture(
        single_slides=[{"bar": 1, "beat": 8, "flag": 8},
                       {"bar": 1, "beat": 7, "flag": 8}],
        raw_slides=[
            {"from_head": 2, "to_head": 2},   # 同 head：单侧
            {"from_head": -1, "to_head": 3},  # 一侧 <0：单侧
            {"from_head": 0, "to_head": 1},   # pair 候选：不算单侧
        ])
    result = staff.evaluate(truth, dump, skeleton)
    single = result["metrics"]["single_slides"]
    assert single["status"] == "record" and single["gate"] is False
    assert single["expected"] == single["actual"] == single["matched"] == 2
    assert single["observed"] == "pass"
    assert result["status"] == "pass", result["failures"]

    # 不匹配也只 record，不进 failures、不影响 unit status。
    miss_truth, miss_skeleton, miss_dump = _fixture(
        single_slides=[{"bar": 1, "beat": 8, "flag": 8}], raw_slides=[])
    miss = staff.evaluate(miss_truth, miss_dump, miss_skeleton)
    assert miss["metrics"]["single_slides"]["observed"] == "fail"
    assert miss["metrics"]["single_slides"]["diff_bars"] == [
        {"bar": 1, "expected": 1, "actual": 0}]
    assert miss["status"] == "pass"
    assert miss["failures"] == []


def test_relation_only_uses_v4_measures_truth_without_structural_gates() -> None:
    truth = {
        "measures": [
            {"index": 1, "beats": [
                {"ticks": 480, "rest": False, "notes": [
                    {"string": 1, "fret": 3, "tie": False, "tieFromPrevious": False,
                     "slides": ["legatoSlideTo"]}]},
                {"ticks": 480, "rest": False, "notes": [
                    {"string": 1, "fret": 5, "tie": False, "tieFromPrevious": False}]},
            ]},
            {"index": 2, "beats": []},  # skeleton 缺该小节（v4 缺 bar48 同类）：relation_only 不判缺
        ],
        "slur_ranges": [],
        "single_slides": [],
        "slide_pairs": [[[1, 1], [1, 2], "legato"]],
    }
    skeleton = {
        "systems": [{"index": 1, "page": 0, "deg": 20.0,
                     "rows": [{"kind": "staff",
                               "lines": [100.0, 120.0, 140.0, 160.0, 180.0]}]}],
        "measures": [{"index": 1, "printed": 1, "system": 1, "box": [0, 50, 400, 300]}],
    }
    dump = {"cells": [{"index": 1, "box": [0, 50, 400, 300],
                       "noteheads": [], "stems": [], "beams": [], "flags": [],
                       "accidentals": [], "connectors": [], "slides": [],
                       "slide_pairs": [{"kind": "legato_slide", "from_head": 0,
                                        "to_head": 1}]}]}
    result = staff.evaluate(truth, dump, skeleton, relation_only=True)
    assert result["status"] == "pass", result["failures"]
    assert result["relation_only"] is True
    assert result["metrics"]["bars"] == {"expected": 2, "present": 1}
    assert result["checks"]["staff_bars_present"] is None
    assert result["checks"]["staff_heads_exact"] is None
    assert result["metrics"]["head_recall"]["status"] == "record"
    legacy = result["metrics"]["legato_slide_to"]
    assert legacy["status"] == "pass" and legacy["actual"] == legacy["expected"] == 1
    assert result["failures"] == []
