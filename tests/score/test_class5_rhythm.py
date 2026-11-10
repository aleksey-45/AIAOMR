"""C1c/C1d：视频尺度 tie 后半符尾误计数修复 + 裁片 deg 校正（合成）。"""

from __future__ import annotations

from types import SimpleNamespace

import numpy as np

from aiaomr.score.locate.class5 import fix_task_deg
from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.kernel.ir import TimeSignature
from aiaomr.score.rhythm_second_opinion import _repair_video_tie_flags
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

_SIGNATURES = [TimeSignature(measure=1, beats=4, beatType=4)]


def _beat(x: float, duration: str, *, dots: int = 0, tie: bool = False,
          evidence: tuple[str, ...] = ()) -> RhythmBeat:
    return RhythmBeat(x=x, duration=duration, dots=dots, rest=False, tie=tie,
                      evidence=evidence)


def test_video_crop_deg_is_repaired_from_staff_spacing() -> None:
    system = System(
        id=1, page=0, y0=70.0, y1=138.0,
        staffLines=[70.0, 87.0, 104.0, 121.0, 138.0],
        tabY0=260.0, tabY1=350.0, tabLines=[270.0, 300.0, 330.0, 350.0],
        measures=[MeasureBox(index=1, x0=26.0, x1=2407.0, width=2381.0)],
        headerX0=26.0, headerX1=196.0,
    )
    page = Page(path="p.png", width=2433, height=362, deg=17.0, systems=[system])
    pageset = PageSet(pages=[page], **{"class": 5}, degGlobal=17.0)
    task = SimpleNamespace(hints={"page": 1, "system": 1}, system=1,
                           crop=SimpleNamespace(deg=59.79))
    _fix = fix_task_deg
    _fix(pageset, [task])

    assert task.crop.deg == 17.0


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


def test_tab_supplement_does_not_overwrite_clean_reads(monkeypatch) -> None:
    """class-5 的 TAB 补充窗口只补可疑小节：本来就 clean 的小节不许被重读结果覆盖。

    打上花火第 1 页 m31：基础几何读把休止读成 eighth（干净），补充窗口重读时该休止
    被判成 unknown，旧实现整系统覆盖 → 该小节整段进模型兜底（页 1 掉音符/拍和）。
    """
    from aiaomr.score import rhythm_second_opinion as opinion

    clean = MeasureRhythm(measure=1, beats=(_beat(100.0, "quarter"),),
                          status="ok", abstain=None, sumMatches=True, sumReason="complete")
    corrupted = MeasureRhythm(
        measure=1, beats=(RhythmBeat(x=100.0, duration=None, dots=0, rest=True,
                                     evidence=("rest_kind:unknown",)),),
        status="partial", abstain="rest_unknown", sumMatches=None,
        sumReason="symbols_unknown")
    system = System(
        id=1, page=0, y0=70.0, y1=138.0,
        staffLines=[70.0, 87.0, 104.0, 121.0, 138.0],
        tabY0=260.0, tabY1=350.0, tabLines=[270.0, 300.0, 330.0, 350.0],
        measures=[MeasureBox(index=1, x0=26.0, x1=2407.0, width=2381.0)],
        headerX0=26.0, headerX1=196.0,
    )
    page = Page(path="p.png", width=2433, height=362, deg=17.0, systems=[system])
    pageset = PageSet(pages=[page], **{"class": 5}, degGlobal=17.0)
    monkeypatch.setattr(opinion, "read_system_rhythm", lambda *args, **kwargs: [corrupted])
    monkeypatch.setattr(opinion, "_gray", lambda image: image)

    updated = opinion.refine_rhythms_with_tab_onsets(
        pageset, [np.ones((362, 2433), np.uint8)], _SIGNATURES,
        {1: clean}, {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 120.0,
                          "xLeft": 110.0, "xRight": 130.0}]})

    assert updated[1] is clean
