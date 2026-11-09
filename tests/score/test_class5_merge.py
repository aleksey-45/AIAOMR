"""C1b：class-5 几何完整优先/模型只补块值（合成用例；class-3 no-op）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.score.read_merge import enabled, merge_class5_reads

_EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="test")


def _note(string: int = 2, fret: int = 4, *, digit: bool = True) -> Note:
    return Note(
        string=string, fret=fret,
        digit=Digit(value=str(fret), glyphs=1, bound=True) if digit else None,
    )


def _beat(duration: str = "quarter", dots: int = 0, *, rest: bool = False,
          notes: list[Note] | None = None) -> Beat:
    return Beat(duration=duration, dots=dots, rest=rest, notes=notes or [],
                evidence=_EVIDENCE)


def _read(index: int, beats: list[Beat]) -> MeasureRead:
    return MeasureRead(index=index, beats=beats)


def test_enabled_only_for_class5() -> None:
    assert enabled(5) is True
    assert enabled(3) is False
    assert enabled(1) is False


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


def test_mergeable_measure_adopts_model_block_values_but_keeps_geometry_rhythm() -> None:
    geometry = _read(19, [_beat("half", notes=[_note(2, 4)]),
                         _beat("eighth", notes=[_note(2, 2)])])
    model = _read(19, [_beat("half", notes=[_note(2, 2)]),
                      _beat("eighth", notes=[_note(2, 4)])])

    merged, info = merge_class5_reads(
        [geometry], {19: ["block_abstain", "onset_beat_mismatch"]}, {19: model})

    assert merged[0] is geometry
    assert [beat.duration for beat in merged[0].beats] == ["half", "eighth"]
    assert [beat.notes[0].fret for beat in merged[0].beats] == [2, 4]
    assert info["filled"] == [{"measure": 19, "beats": 2}]


def test_missing_block_value_is_filled_from_model() -> None:
    geometry = _read(4, [_beat("half", notes=[_note(2, 4, digit=False)]),
                        _beat("eighth", rest=True)])
    model = _read(4, [_beat("half", notes=[_note(2, 2)]),
                     _beat("eighth", rest=True)])

    merged, info = merge_class5_reads([geometry], {4: ["block_abstain"]}, {4: model})

    assert merged[0] is geometry
    assert merged[0].beats[0].notes[0].fret == 2
    assert merged[0].beats[0].duration == "half"
    assert info["filled"] == [{"measure": 4, "beats": 1}]


def test_onset_mismatch_keeps_geometry_timing_and_fills_absent_note() -> None:
    geometry = _read(9, [_beat("quarter", notes=[_note(2, 2)]),
                        _beat("eighth", notes=[]),                 # 缺块
                        _beat("eighth", notes=[_note(2, 4)])])
    model = _read(9, [_beat("quarter", notes=[_note(2, 2)]),
                     _beat("eighth", notes=[_note(2, 2)]),
                     _beat("eighth", notes=[_note(2, 4)])])

    merged, info = merge_class5_reads(
        [geometry], {9: ["block_abstain", "onset_beat_mismatch"]}, {9: model})

    assert [beat.duration for beat in merged[0].beats] == ["quarter", "eighth", "eighth"]
    assert merged[0].beats[1].notes[0].fret == 2
    assert info["filled"][0]["measure"] == 9


def test_sum_mismatch_falls_back_to_model() -> None:
    geometry = _read(6, [_beat("half", notes=[_note(2, 4)]),
                        _beat("eighth", notes=[_note(2, 4)])])
    model = _read(6, [_beat("half", notes=[_note(2, 4)]),
                     _beat("eighth", notes=[_note(2, 4)]),
                     _beat("quarter", dots=1, notes=[_note(2, 4)])])

    merged, info = merge_class5_reads([geometry], {6: ["sum_mismatch"]}, {6: model})

    assert merged[0] is model
    assert info["fallback"] == [6]


def test_tie_without_source_is_not_trusted() -> None:
    geometry = _read(7, [_beat("half", notes=[_note(2, 6)])])
    model = _read(7, [_beat("half", notes=[_note(2, 6)]),
                     _beat("eighth", notes=[_note(2, 6)]),
                     _beat("quarter", dots=1, notes=[_note(2, 6)])])

    merged, info = merge_class5_reads(
        [geometry], {7: ["sum_mismatch", "tie_without_source"]}, {7: model})

    assert merged[0] is model and info["fallback"] == [7]


def test_extra_model_rest_beats_are_ignored_when_values_align() -> None:
    geometry = _read(12, [_beat("quarter", notes=[]), _beat("eighth", rest=True)])
    model = _read(12, [_beat("quarter", notes=[_note(2, 6)]),
                      _beat("quarter", rest=True),
                      _beat("eighth", rest=True)])

    merged, info = merge_class5_reads([geometry], {12: ["block_abstain"]}, {12: model})

    assert merged[0] is geometry
    assert merged[0].beats[0].notes[0].fret == 6
    assert info["filled"] == [{"measure": 12, "beats": 1}]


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


def test_unfillable_geometry_without_model_stays_geometry() -> None:
    geometry = _read(15, [_beat("quarter", notes=[])])

    merged, info = merge_class5_reads([geometry], {15: ["block_abstain"]}, {})

    assert merged[0] is geometry and info["no_model"] == [15]


def test_missing_model_keeps_geometry() -> None:
    geometry = _read(13, [_beat("quarter", notes=[])])

    merged, info = merge_class5_reads([geometry], {13: ["block_abstain"]}, {})

    assert merged[0] is geometry and info["no_model"] == [13]


def test_unreadable_geometry_uses_model() -> None:
    geometry = MeasureRead(index=14, beats=[], unreadable=True)
    model = _read(14, [_beat("whole", notes=[_note(2, 6)])])

    merged, info = merge_class5_reads(
        [geometry], {14: ["rhythm_unknown"]}, {14: model})

    assert merged[0] is model and info["fallback"] == [14]
