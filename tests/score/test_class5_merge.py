"""C1b：class-5 几何完整优先/模型只补块值（合成用例；class-3 no-op）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Evidence, Note
from aiaomr.score.read_merge import merge_class5_reads
from tests.fixtures.ir import beat as make_beat
from tests.fixtures.ir import note as make_note
from tests.fixtures.ir import read_of

_EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="test")


def _note(string: int = 2, fret: int = 4, *, digit: bool = True) -> Note:
    return make_note(string=string, fret=fret, digit=str(fret) if digit else None,
                     pitch=None)


def _beat(duration: str = "quarter", dots: int = 0, *, rest: bool = False,
          notes: list[Note] | None = None) -> Beat:
    return make_beat(duration, dots=dots, rest=rest, notes=notes, evidence=_EVIDENCE)


def _read(index: int, beats: list[Beat]) -> MeasureRead:
    return read_of(index, *beats)


def test_complete_geometry_is_kept_even_when_model_is_wrong() -> None:
    geometry = _read(2, [_beat("half", notes=[_note(2, 2)]),
                        _beat("eighth", notes=[_note(2, 2)]),
                        _beat("quarter", dots=1, notes=[_note(2, 4)])])
    model = _read(2, [_beat("half", notes=[_note(2, 4)]),
                     _beat("quarter", rest=True),
                     _beat("eighth", notes=[_note(2, 2)]),
                     _beat("eighth", notes=[_note(2, 2)])])

    merged, info = merge_class5_reads([geometry], {}, {2: model})

    assert merged[0] is geometry
    assert [beat.duration for beat in merged[0].beats] == ["half", "eighth", "quarter"]
    assert merged[0].beats[0].notes[0].fret == 2
    assert info["kept"] == [2] and info["fallback"] == []


def test_sum_mismatch_falls_back_to_model() -> None:
    geometry = _read(6, [_beat("half", notes=[_note(2, 4)]),
                        _beat("eighth", notes=[_note(2, 4)])])
    model = _read(6, [_beat("half", notes=[_note(2, 4)]),
                     _beat("eighth", notes=[_note(2, 4)]),
                     _beat("quarter", dots=1, notes=[_note(2, 4)])])

    merged, info = merge_class5_reads([geometry], {6: ["sum_mismatch"]}, {6: model})

    assert merged[0] is model
    assert info["fallback"] == [6]


def test_silent_tie_half_copies_filled_previous_value() -> None:
    """m19 型：模型漏读静默连音后半（4 音 vs 几何 5 拍），按发声拍对齐并刷新 tie 后半。"""
    geometry = _read(19, [
        _beat("half", notes=[_note(2, 4)]),
        _beat("eighth", notes=[_note(2, 4, digit=False)]),   # 静默 tie 后半
        _beat("eighth", notes=[_note(2, 2)]),
        _beat("eighth", notes=[_note(3, 4)]),
        _beat("eighth", notes=[_note(3, 9)]),
    ])
    geometry.beats[0].notes[0].tie = True
    geometry.beats[1].notes[0].tieFromPrevious = True
    model = _read(19, [
        _beat("half", notes=[_note(2, 2)]),
        _beat("eighth", notes=[_note(2, 4)]),
        _beat("eighth", notes=[_note(3, 11)]),
        _beat("eighth", notes=[_note(3, 9)]),
    ])

    merged, info = merge_class5_reads([geometry], {19: ["onset_beat_mismatch"]}, {19: model})

    assert [beat.notes[0].fret for beat in merged[0].beats] == [2, 2, 4, 11, 9]
    assert merged[0].beats[1].notes[0].tieFromPrevious is True
    assert merged[0].beats[0].notes[0].tie is True
    assert info["filled"] == [{"measure": 19, "beats": 4}]


