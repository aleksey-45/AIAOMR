"""`score/geometry_measures.py`：几何证据 → 逐小节 `MeasureRead`（模型不参与主链）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask
from aiaomr.score.geometry_measures import build_reads
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

DEG = 36.0
TUNING = [28, 33, 38, 43]


def _task(indices: list[int], system: int = 1, call: str = "01s01p01") -> MeasureTask:
    boxes = [MeasureBox(index=index, printed=None, x0=100.0 * i, x1=100.0 * (i + 1) - 1,
                        width=99.0) for i, index in enumerate(indices)]
    return MeasureTask(
        system=system,
        measures=boxes,
        crop=Crop(path="x.png", box=[0.0, 0.0, 600.0, 300.0], kind="system", px=600,
                  deg=DEG, has_clef=True),
        hints={},
        callId=call,
    )


def _beat(x: float, duration: str = "quarter", dots: int = 0, rest: bool = False) -> RhythmBeat:
    return RhythmBeat(x=x, duration=duration, dots=dots, rest=rest, evidence=("geo",))


def _rhythm(index: int, beats: list[RhythmBeat], status: str = "ok",
            sum_matches: bool = True) -> MeasureRhythm:
    return MeasureRhythm(measure=index, beats=tuple(beats), status=status,
                         abstain=None, sumMatches=sum_matches,
                         sumReason="complete" if sum_matches else "underfilled")


def _label(value: int | None, mute: bool = False) -> BlockValue:
    return BlockValue(labels=("X",) if mute else (str(value),), value=value,
                      mute=mute, score=0.9, margin=0.2)


def _block(string: int, x: float, tied: bool = False, glyphs: int = 1) -> dict:
    return {"string": string, "tied": tied, "glyphs": glyphs, "x": x,
            "xLeft": x - 5, "xRight": x + 5}


def test_build_reads_notes_on_sounding_beats() -> None:
    """几何节奏的休止拍不产音符；发声拍按 TAB onset 的 x 配上弦/品。"""
    rhythm = {1: _rhythm(1, [_beat(100, rest=True), _beat(200), _beat(300), _beat(400, rest=True)])}
    blocks = {1: [_block(1, 200.0), _block(2, 300.0)]}
    labels = {1: [_label(3), _label(5)]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    read = result.reads[0]
    assert [beat.rest for beat in read.beats] == [True, False, False, True]
    assert [(n.string, n.fret) for n in read.beats[1].notes] == [(1, 3)]
    assert [(n.string, n.fret) for n in read.beats[2].notes] == [(2, 5)]
    assert read.beats[1].notes[0].pitch == TUNING[0] + 3
    assert result.suspicious == {}


def test_build_reads_marks_block_abstain_suspicious() -> None:
    """字形 abstain（label=None）→ 这小节标可疑，音符留给模型复核补。"""
    rhythm = {1: _rhythm(1, [_beat(200), _beat(300)])}
    blocks = {1: [_block(1, 200.0), _block(2, 300.0)]}
    labels = {1: [None, _label(5)]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    assert "block_abstain" in result.suspicious[1]
    assert result.reads[0].beats[0].notes[0].fret == 0  # 认不出不猜


def test_build_reads_links_tie_across_measures() -> None:
    """第二小节的括号块（tied）接同弦同品的上一个音：前一音标 tie，后一音 tieFromPrevious。"""
    rhythm = {
        1: _rhythm(1, [_beat(200)]),
        2: _rhythm(2, [_beat(200)]),
    }
    blocks = {1: [_block(1, 200.0)], 2: [_block(1, 200.0, tied=True)]}
    labels = {1: [_label(3)], 2: [_label(3)]}

    result = build_reads(rhythm, blocks, labels, [_task([1]), _task([2])], TUNING)

    first = result.reads[0].beats[0].notes[0]
    second = result.reads[1].beats[0].notes[0]
    assert second.tieFromPrevious is True
    assert first.tie is True


def test_slides_of_measure_detects_tab_slash() -> None:
    """裁片图上数字旁的斜线 → {小节: [(弦号, x, side, direction)]}（R-11）。"""
    import cv2
    import numpy as np

    from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask, System
    from aiaomr.score.geometry_measures import slides_of_measure

    height, width = 400, 800
    top_frac, bottom_frac = 0.20, 0.85
    rows = [80, 166.67, 253.33, 340]
    spacing = (bottom_frac - top_frac) * height / 3
    glyph_w, glyph_h = int(round(0.5 * spacing)), int(round(0.75 * spacing))
    image = np.full((height, width), 255, dtype=np.uint8)
    for row in rows:
        image[int(row):int(row) + 2, :] = 0
    digit_left, line_index = 260, 1
    row = rows[line_index]
    image[max(0, int(row) - 1):int(row) + 3, digit_left - 3:digit_left + glyph_w + 3] = 255
    top = int(row) - glyph_h // 2
    image[top:top + glyph_h, digit_left:digit_left + glyph_w] = 0
    gap = int(round(0.2 * spacing))
    cv2.line(image, (digit_left - gap - int(round(0.9 * spacing)), int(row + 0.5 * spacing)),
             (digit_left - gap, int(row - 0.4 * spacing)), 0, 2)

    system = System(id=1, page=0, y0=80.0, y1=340.0, staffLines=[], tabY0=80.0,
                    tabY1=340.0, tabLines=rows, measures=[], headerX0=0.0, headerX1=0.0)
    task = MeasureTask(
        system=1,
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=800.0, width=800.0)],
        crop=Crop(path="x.png", box=[0.0, 0.0, 800.0, 400.0], kind="system",
                  px=800 * 400, deg=36.0, has_clef=True),
        hints={"hasStrip": False, "stripPx": 0},
        callId="c1",
    )
    found = slides_of_measure(image.astype(np.float32), task, system)
    assert 1 in found and found[1], found
    string, x, side, direction = found[1][0]
    assert side == "left" and direction == "up"
    assert 0.0 <= x < 800.0


def test_tied_parenthesis_block_is_not_a_slide(monkeypatch) -> None:
    """`(3)` 括号块本身有斜弧，会被 Hough 当斜线；括号块上的记号不算滑音。"""
    from types import SimpleNamespace

    import numpy as np

    import aiaomr.score.geometry_measures as geometry
    from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask, System
    from aiaomr.score.locate.tab.slides import SlideMark

    system = System(id=1, page=0, y0=0.0, y1=100.0, staffLines=[],
                    tabY0=80.0, tabY1=340.0, tabLines=[80, 166.0, 253.0, 340.0],
                    measures=[], headerX0=0.0, headerX1=0.0)
    task = MeasureTask(
        system=1,
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=800.0, width=800.0)],
        crop=Crop(path="x.png", box=[0.0, 0.0, 800.0, 400.0], kind="system",
                  px=800 * 400, deg=36.0, has_clef=True),
        hints={"hasStrip": False, "stripPx": 0},
        callId="c1",
    )
    monkeypatch.setattr(geometry, "crop_layout", lambda *a, **k: SimpleNamespace(
        tab_fracs=[0.0, 0.33, 0.66, 1.0], top_frac=0.2, bottom_frac=0.85, strip_frac=0.0))
    block = SimpleNamespace(tied=True, left=100, right=140, string=2)
    monkeypatch.setattr(geometry, "scan_blocks_in_crop", lambda *a, **k: [block])
    monkeypatch.setattr(geometry, "detect_slides", lambda *a, **k: [SlideMark(
        block_index=0, side="left", direction="up", left=90, right=100,
        top=10, bottom=20, length_deg=0.6)])

    assert geometry.slides_of_measure(np.zeros((400, 800), np.float32), task, system) == {}


