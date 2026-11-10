"""C1c/C1d：视频尺度 tie 后半符尾误计数修复 + 裁片 deg 校正（合成）。"""

from __future__ import annotations

import numpy as np

from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.rhythm_second_opinion import _repair_video_tie_flags
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

_SIGNATURES = [TimeSignature(measure=1, beats=4, beatType=4)]


def _beat(x: float, duration: str, *, dots: int = 0, tie: bool = False,
          evidence: tuple[str, ...] = ()) -> RhythmBeat:
    return RhythmBeat(x=x, duration=duration, dots=dots, rest=False, tie=tie,
                      evidence=evidence)


def test_video_tie_destination_flag_overcount_is_clamped_to_eighth() -> None:
    measure = MeasureRhythm(measure=7, beats=(
        _beat(100.0, "half"),
        _beat(150.0, "32nd", tie=True,
              evidence=("head_filled", "beam_layers:0", "flag_hooks:3", "dot:0")),
        _beat(200.0, "quarter", dots=1, evidence=("head_filled", "beam_layers:0",
                                                  "flag_hooks:0", "dot:1")),
    ), status="ok", abstain=None, sumMatches=False, sumReason="underfilled")

    repaired = _repair_video_tie_flags(measure, _SIGNATURES)

    assert repaired.beats[1].duration == "eighth"
    assert "flag_hooks:1" in repaired.beats[1].evidence
    assert repaired.sumMatches is True and repaired.sumReason == "complete"


def test_non_tie_or_beamed_flags_are_untouched() -> None:
    measure = MeasureRhythm(measure=8, beats=(
        _beat(100.0, "32nd",
              evidence=("head_filled", "beam_layers:0", "flag_hooks:3", "dot:0")),
        _beat(150.0, "32nd", tie=True,
              evidence=("head_filled", "beam_layers:2", "flag_hooks:3", "dot:0")),
    ), status="ok", abstain=None, sumMatches=False, sumReason="underfilled")

    repaired = _repair_video_tie_flags(measure, _SIGNATURES)

    assert repaired is measure
    assert [beat.duration for beat in repaired.beats] == ["32nd", "32nd"]


def _video_pageset(deg: float = 17.0):
    from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System

    system = System(
        id=1, page=1, y0=100.0, y1=100.0 + 4 * deg,
        staffLines=[100.0 + index * deg for index in range(5)],
        tabY0=260.0, tabY1=340.0, tabLines=[260.0, 287.0, 314.0, 340.0],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=400.0, width=320.0)],
        headerX0=80.0, headerX1=240.0,
    )
    page = Page(path="p.png", width=600, height=400, deg=deg, systems=[system])
    return PageSet(pages=[page], **{"class": 5}, degGlobal=deg)


def test_rest_unknown_measure_is_reread_from_full_page(monkeypatch) -> None:
    """class-5 视频尺度：系统带裁切改变 adaptive_cut（实测差 1 灰度级）会把八分休止读成
    unknown；对这类小节用整页灰度重读同一系统，只有重读干净且拍和自洽才采纳（m31）。"""
    from aiaomr.score import rhythm_second_opinion as opinion

    unresolved = MeasureRhythm(
        measure=1, beats=(RhythmBeat(x=120.0, duration=None, dots=0, rest=True,
                                     evidence=("rest_kind:unknown",)),),
        status="partial", abstain="rest_unknown", sumMatches=None,
        sumReason="symbols_unknown")
    clean = MeasureRhythm(measure=1, beats=(_beat(100.0, "quarter"),),
                          status="ok", abstain=None, sumMatches=True, sumReason="complete")
    calls: list[tuple[int, ...]] = []

    def fake_read(arr, system, signatures, **kwargs):
        calls.append(tuple(arr.shape))
        return [unresolved] if arr.shape == (8, 8) else [clean]

    monkeypatch.setattr(opinion, "_system_band", lambda arr, system, deg: (
        np.zeros((8, 8), np.uint8), system))
    monkeypatch.setattr(opinion, "_gray", lambda image: np.zeros((40, 40), np.uint8))
    monkeypatch.setattr(opinion, "read_system_rhythm", fake_read)
    monkeypatch.setattr("aiaomr.score.verify.onset_anchor.onsets_of_blocks",
                        lambda *args, **kwargs: [object()])

    updated = opinion.refine_rhythms_with_tab_onsets(
        _video_pageset(), [np.zeros((400, 600), np.uint8)], _SIGNATURES,
        {1: unresolved}, {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
                               "xLeft": 110.0, "xRight": 130.0}]})

    assert updated[1] is clean
    assert len(calls) == 2
    assert calls[0] == (8, 8) and calls[1] == (40, 40)

    # 重读不干净（拍和不自洽）时不采纳，保留原读。
    unclean = MeasureRhythm(measure=1, beats=(_beat(100.0, "quarter"),), status="ok",
                            abstain=None, sumMatches=False, sumReason="underfilled")

    def fake_unclean(arr, system, signatures, **kwargs):
        return [unresolved] if arr.shape == (8, 8) else [unclean]

    monkeypatch.setattr(opinion, "read_system_rhythm", fake_unclean)
    kept = opinion.refine_rhythms_with_tab_onsets(
        _video_pageset(), [np.zeros((400, 600), np.uint8)], _SIGNATURES,
        {1: unresolved}, {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
                               "xLeft": 110.0, "xRight": 130.0}]})
    assert kept[1] is unresolved


