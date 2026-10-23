"""五线谱小节内节奏的真图回归（SP-09..SP-13；离线，只读 fixtures）。"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TRUTH_EXPORT = Path(os.environ["AIAOMR_STAFF_TRUTH"]) if os.environ.get("AIAOMR_STAFF_TRUTH") else None
REQUIRES_TRUTH_EXPORT = pytest.mark.skipif(
    TRUTH_EXPORT is None or not TRUTH_EXPORT.exists(),
    reason="需要 AIAOMR_STAFF_TRUTH 指向 tools/dump.mjs 导出的真值 JSON",
)


def _cases():
    from tests.fixtures.staff import load_cases
    return load_cases()


def _single_boxes():
    return [m for case in _cases() for m in case.measures if m.multi_rest == 1]


def test_rhythm_fixture_totals():
    """SP-13 的数字：13 个单小节盒 / 2 个多小节休止盒 / 73 拍。"""
    cases = _cases()
    boxes = [m for case in cases for m in case.measures]
    assert len(boxes) == 15
    assert len([m for m in boxes if m.multi_rest > 1]) == 2
    single = _single_boxes()
    assert len(single) == 13
    note_beats = [b for m in single for b in m.note_beats]
    rest_beats = [b for m in single for b in m.beats if b.rest]
    assert len(note_beats) == 51
    assert len(rest_beats) == 22
    assert sum(b.duration in {"eighth", "16th", "32nd"} for b in note_beats) == 40
    assert sum(b.dots for b in note_beats) == 4
    assert sum(int(b.beams) for b in note_beats) == 24
    assert sum(int(b.flags) for b in note_beats) == 20


def test_representative_beat_sequences():
    by_measure = {m.truth_measures[0]: m for m in _single_boxes()}
    assert [(b.duration, b.dots, b.rest) for b in by_measure[6].beats] == [
        ("eighth", 1, False), ("16th", 0, False), ("eighth", 0, False), ("eighth", 0, False),
        ("eighth", 0, True), ("eighth", 0, False), ("eighth", 0, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[7].beats] == [
        ("half", 0, True), ("eighth", 0, True), ("eighth", 0, False),
        ("eighth", 0, False), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[22].beats] == [
        ("eighth", 0, False), ("quarter", 0, True), ("eighth", 0, False),
        ("quarter", 1, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[13].beats] == [
        ("quarter", 0, False)] * 4


def test_multi_rest_boxes_have_no_beats():
    multi = [m for case in _cases() for m in case.measures if m.multi_rest > 1]
    assert len(multi) == 2
    assert all(m.beats == () for m in multi)


def test_beam_and_flag_annotations_match_durations():
    """人工标注与真值时值自洽：每拍 beams+flags 的层数 == 时值应有的层数。"""
    levels = {"eighth": 1, "16th": 2, "32nd": 3}
    for box in _single_boxes():
        for beat in box.note_beats:
            assert (int(beat.beams) + int(beat.flags)) == levels.get(beat.duration, 0), beat


@REQUIRES_TRUTH_EXPORT
def test_manifest_rhythm_matches_truth_export():
    truth = json.loads(TRUTH_EXPORT.read_text(encoding="utf-8"))
    by_index = {int(m["index"]): m for m in truth["measures"]}
    tokens = {1: "whole", 2: "half", 4: "quarter", 8: "eighth", 16: "16th", 32: "32nd"}
    for number in range(1, 27):
        expected = [
            (tokens[b["duration"]], int(b["dots"]), bool(b["rest"]))
            for b in by_index[number]["beats"]
        ]
        actual = [(b["duration"], int(b["dots"]), bool(b["rest"])) for b in _truth_rhythm()[str(number)]]
        assert actual == expected, number
        assert sum(int(round({1: 32, 2: 16, 4: 8, 8: 4, 16: 2, 32: 1}[b["duration"]] * {0: 1.0, 1: 1.5, 2: 1.75}[b["dots"]])) for b in by_index[number]["beats"]) == 32


def _truth_rhythm() -> dict:
    from tests.fixtures.staff import load_manifest
    return load_manifest()["truthRhythm"]
