"""五线谱几何音高 → A2 独立对账证据（SP-07 接线）：只读证据，不改报警、不写 IR。"""

from __future__ import annotations

import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import (
    MeasureBox,
    MeasureRead,
    Page,
    PageSet,
    Skeleton,
    System,
)
from aiaomr.kernel.ir import (
    Beat,
    Digit,
    Evidence,
    KeySignature,
    Note,
    SkeletonProvenance,
    TimeSignature,
)
from aiaomr.score.staff.read import MeasurePitchSet, StaffNote
from aiaomr.score.verify.invariants import Alarm
from aiaomr.score.verify.pitch_evidence import (
    a2_measures,
    staff_pitch_evidence,
    tab_pitches,
)

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
TUNING = [28, 33, 38, 43]
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


def _read(measure: int, frets: list[int], strings: list[int] | None = None) -> MeasureRead:
    strings = strings or [1] * len(frets)
    notes = [
        Note(
            string=string, fret=fret, tie=False, tieFromPrevious=False,
            digit=Digit(value=str(fret), glyphs=1, bound=True), techniques=[], pitch=None,
        )
        for string, fret in zip(strings, frets)
    ]
    return MeasureRead(index=measure, beats=[
        Beat(duration="quarter", dots=0, rest=False, notes=[note],
             prov="read", evidence=EVIDENCE)
        for note in notes
    ])


def _skeleton() -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=4, beatType=4)],
        keySignatures=[KeySignature(measure=1, key="CMajor")],
        tempos=[], tuning=list(TUNING), stringCount=4,
        title="证据曲", artist="",
        provenance=SkeletonProvenance(
            timeSignatures="read", tuning="read", keySignatures="read",
            tempos="defaulted", title="read", artist="empty",
        ),
        clefTranspose=-12, fretCount=24,
    )


def _system() -> System:
    return System(
        id=1, page=0, y0=LINES[0], y1=LINES[-1], staffLines=list(LINES),
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=400.0, width=320.0)],
        headerX0=80.0, headerX1=120.0,
    )


def _pageset() -> PageSet:
    page = Page(path="p.png", width=520, height=300, deg=20.0, systems=[_system()])
    return PageSet(pages=[page], **{"class": 3}, degGlobal=20.0)


def _pitch_set(measure: int, pitches: list[int]) -> MeasurePitchSet:
    notes = tuple(
        StaffNote(measure=measure, x=100.0 + index, y=LINES[2], step=0,
                  pitch=pitch, filled=True, evidence="grid_ok")
        for index, pitch in enumerate(pitches)
    )
    return MeasurePitchSet(measure=measure, notes=notes, pitches=tuple(sorted(pitches)))


def _patch_reader(monkeypatch, sets: list[MeasurePitchSet], calls: dict) -> None:
    import aiaomr.score.verify.pitch_evidence as evidence

    def fake_read_system(arr, system, key_signatures, clef_transpose, deg=None, onsets=None):
        calls["count"] = calls.get("count", 0) + 1
        return list(sets)

    monkeypatch.setattr(evidence, "read_system", fake_read_system)


def test_a2_measures_only_takes_a2_and_dedupes() -> None:
    alarms = [Alarm("A2", 3, 40, 46), Alarm("A2", 3, 41, 47), Alarm("A1", 5, 48, 32)]

    assert a2_measures(alarms) == [3]


def test_tab_pitches_use_tuning_and_fret() -> None:
    """IR 弦号 1 = 最低弦；发声音高 = 调弦 + 品数（F-01 口径）。"""
    assert tab_pitches(_read(1, [3, 5], strings=[1, 4]), TUNING) == [31, 48]


def _page_image() -> Image.Image:
    return Image.fromarray(np.zeros((300, 520, 3), dtype=np.uint8), mode="RGB")


def test_staff_pitch_evidence_agrees_and_disagrees(monkeypatch) -> None:
    calls: dict = {}
    _patch_reader(monkeypatch, [_pitch_set(1, [31, 43]), _pitch_set(2, [31])], calls)
    reads = [_read(1, [3, 0], strings=[1, 4]), _read(2, [3], strings=[1])]

    info = staff_pitch_evidence(
        reads, _skeleton(), _pageset(), [_page_image()],
        [Alarm("A2", 1, 40, 31), Alarm("A2", 2, 40, 36)],
    )

    assert calls["count"] == 1
    assert info["checked"] == 2 and info["agree"] == 2 and info["disagree"] == 0
    assert info["details"] == []


def test_staff_pitch_evidence_records_mismatch(monkeypatch) -> None:
    calls: dict = {}
    _patch_reader(monkeypatch, [_pitch_set(1, [31, 43])], calls)

    info = staff_pitch_evidence(
        [_read(1, [3, 5], strings=[1, 4])], _skeleton(), _pageset(),
        [_page_image()], [Alarm("A2", 1, 40, 44)],
    )

    assert info["checked"] == 1 and info["agree"] == 0 and info["disagree"] == 1
    assert info["details"][0]["measure"] == 1
    assert info["details"][0]["staff"] == [31, 43]
    assert info["details"][0]["tab"] == [31, 48]


def test_no_a2_alarm_skips_cv(monkeypatch) -> None:
    calls: dict = {}

    def boom(*args, **kwargs):
        raise AssertionError("没有 A2 报警时不该跑几何音高")

    import aiaomr.score.verify.pitch_evidence as evidence

    monkeypatch.setattr(evidence, "read_system", boom)
    info = staff_pitch_evidence(
        [_read(1, [3])], _skeleton(), _pageset(), [_page_image()],
        [Alarm("A1", 1, 48, 32)],
    )

    assert info == {"checked": 0, "agree": 0, "disagree": 0, "details": []}
    assert calls == {}


def test_evidence_error_degrades_without_raising(monkeypatch) -> None:
    """证据链只读：几何音高抛异常时记 error，绝不阻断流水线。"""
    import aiaomr.score.verify.pitch_evidence as evidence

    def boom(*args, **kwargs):
        raise RuntimeError("cv 坏了")

    monkeypatch.setattr(evidence, "read_system", boom)
    info = staff_pitch_evidence(
        [_read(1, [3])], _skeleton(), _pageset(), [_page_image()],
        [Alarm("A2", 1, 40, 31)],
    )

    assert info["checked"] == 0
    assert "RuntimeError: cv 坏了" in info["error"]
