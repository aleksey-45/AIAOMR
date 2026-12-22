"""rest expected kind：truth nominal duration 优先；旧 expected 无 duration 时回退 ticks。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.measure import measure_expected
from aiaomr_assess.measure import measure_truth as measure_truth_mod
from aiaomr_assess.staff import rests as rests_mod
from aiaomr_assess.staff import rests_metrics
from conftest import expected_cells, rest, rest_beat, rest_cell, write_rests


def test_load_measure_truth_json_keeps_nominal_duration(tmp_path: Path) -> None:
    """JSON truth 的 raw duration（GP enum）随 beat 保留；duration_ticks 仍是缩放后时值。"""
    truth_path = tmp_path / "truth.json"
    truth_path.write_text(json.dumps({
        "tuning": [43, 38, 33, 28],
        "measures": [{
            "index": 1,
            "timeSignature": {"numerator": 4, "denominator": 4},
            "beats": [
                {"duration": 16, "ticks": 160, "dots": 0, "rest": True, "tuplet": "3:2"},
                {"duration": 8, "ticks": 320, "dots": 0, "rest": True, "tuplet": "3:2"},
                {"duration": 16, "ticks": 120, "dots": 0, "rest": True},
                {"duration": 4, "ticks": 1440, "dots": 1, "rest": True},
                {"duration": 4, "ticks": 960, "dots": 0, "rest": False,
                 "notes": [{"string": 1, "fret": 3}]},
            ],
        }],
    }), encoding="utf-8")
    truth = measure_truth_mod.load_measure_truth(truth_path)
    beats = truth.measures[0]["beats"]
    assert [beat.get("duration") for beat in beats] == [16, 8, 16, 4, 4]
    assert [beat["duration_ticks"] for beat in beats] == [80, 160, 60, 720, 480]
    assert [beat["rest"] for beat in beats] == [True, True, True, True, False]


def _expected_with_beats(beats: list[dict]) -> dict:
    return expected_cells([{
        "index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
        "bar_ticks": 1920, "beats": beats,
    }])


def _nominal_beats() -> list[dict]:
    return [
        {**rest_beat(80, 0), "duration": 16},       # tuplet 16th（3:2，nominal 16th）
        {**rest_beat(160, 80), "duration": 8},      # tuplet 8th（3:2，nominal 8th）
        {**rest_beat(60, 240), "duration": 16},     # grace 邻接 16th（nominal 16th）
        {**rest_beat(720, 300), "duration": 4},     # dotted quarter（nominal quarter）
        {**rest_beat(360, 1020), "duration": 8},    # dotted eighth（nominal 8th）
        {**rest_beat(120, 1380), "duration": 16},   # straight 16th
        {**rest_beat(240, 1500), "duration": 8},    # straight 8th
    ]


def test_expected_rest_kind_prefers_nominal_duration() -> None:
    cells = rests_metrics.expected_rest_cells(_expected_with_beats(_nominal_beats()))
    kinds = [item["kind"] for item in cells[1]["rests"]]
    assert kinds == ["16th", "8th", "16th", "quarter", "8th", "16th", "8th"]


def test_expected_rest_kind_falls_back_to_ticks_without_duration() -> None:
    """旧 expected 没有 duration：按原 duration_ticks 反推（tuplet/grace 仍是旧标签）。"""
    beats = [{key: value for key, value in beat.items() if key != "duration"}
             for beat in _nominal_beats()]
    cells = rests_metrics.expected_rest_cells(_expected_with_beats(beats))
    kinds = [item["kind"] for item in cells[1]["rests"]]
    assert kinds == ["32nd", "16th", "32nd", "quarter", "8th", "16th", "8th"]


def test_dotted_half_nominal_and_full_bar_rule_uses_ticks() -> None:
    # 附点二分：nominal duration=2 -> half（旧 ticks 1440 也回退 half）。
    cells = rests_metrics.expected_rest_cells(_expected_with_beats([
        {**rest_beat(720, 0), "duration": 4},
        {**rest_beat(1440, 720), "duration": 2},
    ]))
    assert [item["kind"] for item in cells[1]["rests"]] == ["quarter", "half"]
    # 整小节/弱起 sole rest：仍按 duration_ticks == bar_ticks 判 full-bar whole。
    pickup = expected_cells([{
        "index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
        "bar_ticks": 480,
        "beats": [{**rest_beat(480, 0), "duration": 1}],
    }])
    pickup_cell = rests_metrics.expected_rest_cells(pickup)[1]
    assert pickup_cell["rests"] == [{"kind": "whole", "duration_ticks": 480,
                                     "tick": 0, "full_bar": True}]


def test_evaluate_rests_tuplet_rests_match_nominal_expected(tmp_path: Path) -> None:
    """tuplet 16th/8th + grace 16th + dotted quarter：nominal expected 与 B1 actual 全一致。"""
    beats = _nominal_beats()[:4]
    expected = _expected_with_beats(beats)
    actual_cells = [rest_cell(1, [rest(1, "16th"), rest(2, "8th"),
                                  rest(3, "16th"), rest(4, "quarter")])]
    rests_path = write_rests(tmp_path / "dump" / "measure", actual_cells)
    rest_dump = rests_mod.load_rest_dump(rests_path.parent)
    assert rest_dump is not None
    fixed = rests_mod.evaluate_rests(expected, rest_dump=rest_dump)
    assert fixed["metrics"]["rest_glyph_f1"]["value"] == 1.0
    assert fixed["metrics"]["rest_cell_exact"]["value"] == 1.0
    assert fixed["fabrication"] == 0

    # 旧 expected（无 duration）仍回退 ticks：同一 actual 会被标成 32nd/16th -> fail。
    old_expected = _expected_with_beats(
        [{key: value for key, value in beat.items() if key != "duration"} for beat in beats])
    legacy = rests_mod.evaluate_rests(old_expected, rest_dump=rest_dump)
    assert legacy["metrics"]["rest_glyph_f1"]["value"] < 1.0
    assert legacy["metrics"]["rest_cell_exact"]["value"] == 0.0
    assert legacy["fabrication"] > 0


def test_expected_beats_equal_checks_duration_only_when_both_present() -> None:
    actual = [{"tick": 0, "duration_ticks": 80, "duration": 16, "rest": True, "notes": []}]
    legacy = [{"tick": 0, "duration_ticks": 80, "rest": True, "notes": []}]
    assert measure_expected._beats_equal(actual, actual)
    assert measure_expected._beats_equal(actual, legacy)
    assert not measure_expected._beats_equal(actual, [dict(actual[0], duration=32)])
