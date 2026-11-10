"""C1c/C1d：视频尺度 tie 后半符尾误计数修复 + 裁片 deg 校正（合成）。"""

from __future__ import annotations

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


