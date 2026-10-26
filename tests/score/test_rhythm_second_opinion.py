"""`score/rhythm_second_opinion.py`：A1 失败小节的几何节奏第二意见（R-21 / 终裁）。

只用合成数据（不读图）：几何读数由测试直接给，验证"什么情况下采纳、什么情况下不动"。
"""

from __future__ import annotations

import pytest

from aiaomr.kernel.contracts import Skeleton, SkeletonProvenance
from aiaomr.kernel.ir import Beat, Evidence, Note, TimeSignature
from aiaomr.score.rhythm_second_opinion import merge_reads
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from aiaomr.kernel.contracts import MeasureRead

EVIDENCE = Evidence(system=1, crop=[0, 0, 100, 100], call="test")


def _note(beat: Beat) -> Beat:
    return beat.model_copy(update={"notes": [Note(string=1, fret=3, pitch=36)]})


def _skeleton(beats: int = 4, beat_type: int = 4) -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=beats, beatType=beat_type)],
        keySignatures=[], tempos=[], tuning=[28, 33, 38, 43], stringCount=4,
        title="t", artist="", provenance=SkeletonProvenance(
            timeSignatures="read", tuning="derived", keySignatures="defaulted",
            tempos="defaulted", title="filename", artist="empty"),
    )


def _read(index: int, beats: list[Beat]) -> MeasureRead:
    return MeasureRead(index=index, beats=beats)


def _beat(duration: str, dots: int = 0, rest: bool = False, with_note: bool = False) -> Beat:
    beat = Beat(duration=duration, dots=dots, rest=rest, evidence=EVIDENCE)
    return _note(beat) if with_note else beat


def _geo(index: int, beats: list[tuple[str, int, bool]], status: str = "ok",
         sum_matches: bool = True, abstain: str | None = None) -> MeasureRhythm:
    return MeasureRhythm(
        measure=index,
        beats=tuple(
            RhythmBeat(x=float(i * 100), duration=duration, dots=dots, rest=rest,
                       evidence=("geo",))
            for i, (duration, dots, rest) in enumerate(beats)
        ),
        status=status,
        abstain=abstain,
        sumMatches=sum_matches,
        sumReason="complete" if sum_matches else "overfilled",
    )


def test_merge_adopts_geometry_when_a1_fails() -> None:
    """模型时值和错 + 几何 ok、音符拍数一致 → 换几何时值，音符保留，prov=derived。"""
    read = _read(2, [_beat("eighth", with_note=True)] * 4)
    geo = _geo(2, [("quarter", 0, False)] * 4)
    merged, info = merge_reads([read], _skeleton(), {2: geo})
    assert len(info["adopted"]) == 1 and info["adopted"][0]["measure"] == 2
    beats = merged[0].beats
    assert [beat.duration for beat in beats] == ["quarter"] * 4
    assert all(beat.prov == "derived" for beat in beats)
    assert [len(beat.notes) for beat in beats] == [1, 1, 1, 1]  # 音符没动
    assert info["adopted"][0]["claimed"] == 16


def test_merge_skips_when_note_counts_differ() -> None:
    """模型音符拍数 ≠ 几何非休止拍数：不敢把音符往几何骨架上挂，原样保留。"""
    read = _read(3, [
        _beat("eighth", with_note=True), _beat("eighth"),
        _beat("eighth", with_note=True), _beat("eighth", with_note=True),
    ])
    geo = _geo(3, [("quarter", 0, False), ("quarter", 0, False)])
    merged, info = merge_reads([read], _skeleton(), {3: geo})
    assert info["adopted"] == []
    assert info["skipped"][0]["measure"] == 3
    assert merged[0].beats == read.beats


def test_merge_skips_when_geometry_not_confident() -> None:
    """几何 status 非 ok / sumMatches False / abstain：不采纳。"""
    read = _read(4, [_beat("eighth", with_note=True), _beat("eighth")])
    for geo in (
        _geo(4, [("quarter", 0, False)], status="partial"),
        _geo(4, [("quarter", 0, False)], sum_matches=False),
        _geo(4, [("quarter", 0, False)], abstain="rest_unknown"),
    ):
        merged, info = merge_reads([read], _skeleton(), {4: geo})
        assert info["adopted"] == []
        assert merged[0].beats == read.beats


def test_merge_leaves_a1_ok_measures_alone() -> None:
    """A1 已经和的小节即使几何有别的读法也不动（只兜底失败小节）。"""
    read = _read(5, [
        _beat("quarter", with_note=True), _beat("quarter", with_note=True),
        _beat("quarter", with_note=True), _beat("quarter", with_note=True),
    ])
    geo = _geo(5, [("quarter", 0, False)] * 2)
    merged, info = merge_reads([read], _skeleton(), {5: geo})
    assert info["adopted"] == []
    assert merged[0].beats == read.beats


def test_merge_rebuilds_beat_list_and_reports_sums() -> None:
    """拍数不同但音符拍数一致：按几何骨架重建拍列表（含休止），报告改前/改后拍和。"""
    read = _read(6, [
        _beat("eighth", with_note=True), _beat("eighth"),
        _beat("eighth", with_note=True), _beat("eighth"),
    ])
    geo = _geo(6, [("quarter", 0, False), ("quarter", 0, True),
                   ("quarter", 0, False), ("quarter", 0, True)])
    merged, info = merge_reads([read], _skeleton(), {6: geo})
    adopted = info["adopted"][0]
    assert (adopted["claimed"], adopted["expected"], adopted["after"]) == (16, 32, 32)
    assert adopted["mode"] == "rebuild"
    beats = merged[0].beats
    assert [beat.rest for beat in beats] == [False, True, False, True]
    assert [beat.duration for beat in beats] == ["quarter"] * 4
    assert sum(1 for beat in beats if beat.notes) == 2
