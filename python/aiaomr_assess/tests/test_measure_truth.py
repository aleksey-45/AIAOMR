"""measure truth loader（PyGuitarPro）单元测试：真实 GP5 fixture。"""
from __future__ import annotations

from pathlib import Path

import pytest
from aiaomr_assess.measure import measure_truth as measure_truth_loader

ROOT = Path(__file__).resolve().parents[3]
UNITS = [("kletka", "P"), ("night_dancer", "P"), ("old_man_and_sea", "P"), ("hanabi", "V")]


def truth_path(unit: str, cls: str) -> Path:
    return ROOT / "assessment" / cls / unit / "truth" / f"{unit}.gp5"


pytestmark = pytest.mark.skipif(
    not all(truth_path(unit, cls).is_file() for unit, cls in UNITS),
    reason="需要 assessment/*/*/truth/*.gp5（真实 fixture）",
)


def load(unit: str, cls: str = "P") -> measure_truth_loader.MeasureTruth:
    return measure_truth_loader.load_measure_truth(truth_path(unit, cls))


def skeleton_expected(unit: str, cls: str = "P") -> dict:
    import json
    return json.loads((ROOT / "assessment" / cls / unit / "expected" / "skeleton.json")
                      .read_text(encoding="utf-8"))


def test_kletka_measure_truth() -> None:
    truth = load("kletka")
    assert truth.ticks_per_beat == 480
    assert len(truth.measures) == 65
    assert truth.string_count == 4
    assert truth.notes_total == 480
    assert truth.rest_beats == 4
    assert truth.tie_in_total == 1
    assert truth.bar_mismatches == []
    assert truth.multi_voice_measures == []
    # kletka m3：图片 TAB 在最下线（最低弦）连续 3，GP5 语义 string=1（1=最低音弦）
    measure3 = truth.measure(3)
    assert measure3 is not None
    first = measure3["beats"][0]
    assert first["tick"] == 0
    assert first["duration_ticks"] == 480
    assert first["rest"] is False
    assert first["notes"] == [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]
    assert [beat["duration_ticks"] for beat in measure3["beats"]] == [480, 240, 240, 240, 240, 240, 240]
    # 每小节时值和 == 拍号 bar_ticks
    assert all(sum(beat["duration_ticks"] for beat in measure["beats"]) == measure["bar_ticks"]
               for measure in truth.measures)


def test_old_man_slides_and_hammer_truth() -> None:
    truth = load("old_man_and_sea")
    assert truth.slide_notes_total == 2
    assert truth.hammer_notes_total == 0
    measure32 = truth.measure(32)
    assert measure32 is not None
    slided = [note for beat in measure32["beats"] for note in beat["notes"]
              if note.get("slides")]
    assert [(note["string"], note["fret"], note["slides"]) for note in slided] == [
        (2, 12, ["intoFromBelow"]),
        (2, 8, ["outDownwards"]),
    ]


def test_kletka_display_cells_keep_measure_beats() -> None:
    truth = load("kletka")
    cells = measure_truth_loader.build_expected_cells(truth, skeleton_expected("kletka"))
    assert len(cells) == 65
    assert sum(cell["multi_rest_count"] for cell in cells) == 65
    assert truth.note_count_in_scope(cells) == 480
    # 单格整小节休止：kletka m1 = 1 个 rest beat（全休止）
    first = cells[0]["beats"]
    assert len(first) == 1 and first[0]["rest"] is True
    assert first[0]["duration_ticks"] == cells[0]["bar_ticks"] == 1920


def test_night_dancer_multirest_cells_have_empty_beats() -> None:
    truth = load("night_dancer")
    cells = measure_truth_loader.build_expected_cells(truth, skeleton_expected("night_dancer"))
    assert len(cells) == 81
    assert sum(cell["multi_rest_count"] for cell in cells) == 102
    assert cells[0]["multi_rest_count"] == 5
    assert cells[0]["beats"] == []  # M3 对多小节休止格返回空 beats，M4 展开
    assert truth.note_count_in_scope(cells) == 352
    assert truth.tie_in_total == 6


def test_old_man_truth_scope_17_cells() -> None:
    truth = load("old_man_and_sea")
    assert len(truth.measures) == 38
    assert truth.notes_total == 111
    # truth 前 24 小节是空小节段（GP5 没有 beat）：按整小节休止处理
    assert truth.measures[0]["implicit_rest"] is True
    assert truth.measures[0]["beats"][0]["rest"] is True
    cells = measure_truth_loader.build_expected_cells(
        truth, skeleton_expected("old_man_and_sea"))
    assert len(cells) == 17
    assert sum(cell["multi_rest_count"] for cell in cells) == 38
    assert truth.note_count_in_scope(cells) == 111
    assert [cell["multi_rest_count"] for cell in cells[:4]] == [8, 8, 8, 1]


def test_hanabi_truth_and_ties() -> None:
    truth = load("hanabi", "V")
    assert len(truth.measures) == 107
    assert truth.notes_total == 303
    assert truth.tie_in_total == 56
    assert truth.rest_beats == 53
    cells = measure_truth_loader.build_expected_cells(truth, skeleton_expected("hanabi", "V"))
    assert len(cells) == 69
    assert sum(cell["multi_rest_count"] for cell in cells) == 107
    # tie 传播：tie_in 音符的前一个同弦音应标 tie_out
    notes = [note for cell in cells for beat in cell["beats"] for note in beat["notes"]]
    tie_in = [note for note in notes if note["tie_in"]]
    tie_out = [note for note in notes if note["tie_out"]]
    assert tie_in and tie_out
    assert len(tie_in) == truth.tie_in_total


def test_cache_returns_same_object() -> None:
    first = load("kletka")
    second = load("kletka")
    assert first is second
