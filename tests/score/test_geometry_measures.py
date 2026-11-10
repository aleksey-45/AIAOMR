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


def test_build_reads_marks_onset_mismatch_suspicious() -> None:
    """TAB onset 数与发声拍数不一致 → 可疑（可能有漏读/多读）。"""
    rhythm = {1: _rhythm(1, [_beat(200), _beat(300)])}
    blocks = {1: [_block(1, 200.0), _block(2, 300.0), _block(3, 380.0)]}
    labels = {1: [_label(3), _label(5), _label(7)]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    assert "onset_beat_mismatch" in result.suspicious[1]


def test_build_reads_marks_bad_geometry_rhythm_suspicious() -> None:
    """几何节奏 partial / 拍和不符时整小节进可疑清单。"""
    rhythm = {1: _rhythm(1, [_beat(200), _beat(300)], status="partial", sum_matches=False)}
    result = build_reads(rhythm, {}, {}, [_task([1])], TUNING)
    reasons = result.suspicious[1]
    assert "rhythm_partial" in reasons and "sum_mismatch" in reasons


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


def test_build_reads_keeps_dead_note_legible() -> None:
    """闷音 X 是合法字形：写 dead_note（fret=0、无音高），不算可疑。"""
    rhythm = {1: _rhythm(1, [_beat(200)])}
    blocks = {1: [_block(1, 200.0)]}
    labels = {1: [_label(None, mute=True)]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    note = result.reads[0].beats[0].notes[0]
    assert note.fret == 0 and note.pitch is None
    assert "dead_note" in note.techniques
    assert result.suspicious == {}


def test_build_reads_uses_derived_provenance() -> None:
    """几何读数不是模型读数：拍上标 `prov="derived"`，便于追溯。"""
    rhythm = {1: _rhythm(1, [_beat(200)])}
    result = build_reads(rhythm, {1: [_block(1, 200.0)]}, {1: [_label(3)]},
                         [_task([1])], TUNING)
    assert result.reads[0].beats[0].prov == "derived"


def test_merge_suspicious_uses_model_reads_only_where_checked() -> None:
    """可疑小节的模型复核结果覆盖几何读数，其余保持几何读数。"""
    from aiaomr.score.geometry_measures import GeometryReads, merge_suspicious
    from aiaomr.kernel.contracts import MeasureRead

    geometry = GeometryReads(
        reads=[MeasureRead(index=1, beats=[]), MeasureRead(index=2, beats=[])],
        suspicious={2: ["block_abstain"]},
    )
    model = {2: MeasureRead(index=2, beats=[])}
    merged = merge_suspicious(geometry, model)
    assert [read.index for read in merged] == [1, 2]
    assert merged[0] is geometry.reads[0]
    assert merged[1] is model[2]


def test_build_reads_tolerates_engraving_offset_between_onset_and_beat() -> None:
    """刻印里 TAB 数字与符头有系统 x 偏置：按序配对 + 中位偏置校验，不该误报可疑。"""
    rhythm = {1: _rhythm(1, [_beat(200), _beat(300)])}
    blocks = {1: [_block(1, 212.0), _block(2, 312.0)]}  # 整体右移 12 px = 1/3 格
    labels = {1: [_label(3), _label(5)]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    assert result.suspicious == {}
    assert [(n.string, n.fret) for n in result.reads[0].beats[0].notes] == [(1, 3)]


def test_unstable_measures_detects_label_change() -> None:
    """两遍机器分类不一致的小节记 warning（不回写读数）。"""
    from aiaomr.score.geometry_measures import unstable_measures

    a = {1: [_label(3), _label(5)], 2: [_label(1)]}
    b = {1: [_label(3), _label(8)], 2: [_label(1)]}
    warnings = unstable_measures(a, b)
    assert set(warnings) == {1}
    assert warnings[1] == ["glyph_unstable"]


def test_build_reads_attaches_slide_techniques() -> None:
    """斜线几何（side/direction）→ §3.4 滑弦枚举，挂到对应音符的 techniques。"""
    rhythm = {1: _rhythm(1, [_beat(200), _beat(300)])}
    blocks = {1: [_block(1, 200.0), _block(2, 300.0)]}
    labels = {1: [_label(3), _label(5)]}
    slides = {1: [(1, 200.0, "left", "up"), (2, 300.0, "right", "down")]}

    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING, slides)

    assert result.reads[0].beats[0].notes[0].techniques == ["slide_in_from_below"]
    assert result.reads[0].beats[1].notes[0].techniques == ["slide_out_down"]
    assert result.suspicious == {}


def test_build_reads_slide_outside_tolerance_is_ignored() -> None:
    """斜线离 onset 太远（别的音）时不挂错音符。"""
    rhythm = {1: _rhythm(1, [_beat(200)])}
    blocks = {1: [_block(1, 200.0)]}
    labels = {1: [_label(3)]}
    slides = {1: [(1, 400.0, "left", "up")]}
    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING, slides)
    assert result.reads[0].beats[0].notes[0].techniques == []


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


def test_quarantine_unreadable_only_for_failed_geometry_gaps() -> None:
    """模型复核失败、几何又缺音符的小节写成 unreadable；几何完好的保持原样。"""
    from aiaomr.kernel.contracts import Beat, MeasureRead
    from aiaomr.kernel.ir import Evidence, Note
    from aiaomr.score.geometry_measures import quarantine_unreadable

    evidence = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
    gap = MeasureRead(index=2, beats=[Beat(duration="quarter", rest=False, notes=[],
                                            evidence=evidence)])
    good = MeasureRead(index=3, beats=[Beat(duration="quarter", rest=False,
                                            notes=[Note(string=1, fret=3, pitch=31)],
                                            evidence=evidence)])
    fixed = quarantine_unreadable([gap, good], {2, 3})
    assert fixed[0].unreadable is True and fixed[0].beats == []
    assert fixed[1] is good


def test_dedupe_beat_notes_drops_same_string_in_one_beat() -> None:
    """同一拍同弦重复音是 GP5 写不进去的模型输出错误：后来的丢弃并计数。"""
    from aiaomr.kernel.contracts import Beat, MeasureRead
    from aiaomr.kernel.ir import Evidence, Note
    from aiaomr.score.geometry_measures import dedupe_beat_notes

    evidence = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
    read = MeasureRead(index=1, beats=[Beat(
        duration="quarter", rest=False, evidence=evidence,
        notes=[Note(string=1, fret=3, pitch=31), Note(string=1, fret=5, pitch=33),
               Note(string=2, fret=2, pitch=35)],
    )])
    fixed, dropped = dedupe_beat_notes([read])
    assert dropped == 1
    assert [note.string for note in fixed[0].beats[0].notes] == [1, 2]


def test_silent_tie_beat_copies_previous_note() -> None:
    """五线谱连音后半在 TAB 上没印数字：不记可疑，复制上一拍音符并标 tieFromPrevious。"""
    from aiaomr.kernel.ir import Evidence
    from aiaomr.score.geometry_measures import build_reads
    from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

    evidence = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
    rhythm = {1: MeasureRhythm(
        measure=1, status="ok", abstain=None, sumMatches=True, sumReason="complete",
        beats=(RhythmBeat(x=100.0, duration="quarter", dots=0, rest=False, evidence=(), tie=False),
               RhythmBeat(x=200.0, duration="eighth", dots=0, rest=False, evidence=(), tie=True)),
    )}
    blocks = {1: [_block(1, 100.0)]}
    labels = {1: [_label(3)]}
    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)

    assert result.suspicious == {}
    second = result.reads[0].beats[1].notes[0]
    assert second.string == 1 and second.fret == 3
    assert second.tieFromPrevious is True and second.digit is None


def test_tie_without_previous_note_is_suspicious() -> None:
    """连音后半找不到上一拍（跨页/跨行断开）时如实记可疑，不猜音符。"""
    from aiaomr.kernel.ir import Evidence
    from aiaomr.score.geometry_measures import build_reads
    from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

    evidence = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")
    rhythm = {1: MeasureRhythm(
        measure=1, status="ok", abstain=None, sumMatches=True, sumReason="complete",
        beats=(RhythmBeat(x=100.0, duration="quarter", dots=0, rest=False, evidence=(), tie=True),),
    )}
    blocks = {1: []}
    labels = {1: []}
    result = build_reads(rhythm, blocks, labels, [_task([1])], TUNING)
    assert "tie_without_source" in result.suspicious[1]


def test_build_reads_marks_unknown_rest_duration_unreadable() -> None:
    """休止的时值认不出（duration=None）时整小节如实记 unreadable：不许猜时值，也不许崩。"""
    from aiaomr.score.staff.rhythm_types import RHYTHM_UNKNOWN, MeasureRhythm, RhythmBeat

    rhythm = {1: MeasureRhythm(
        measure=1, status="partial", abstain="rest_unknown", sumMatches=None,
        sumReason="symbols_unknown",
        beats=(RhythmBeat(x=100.0, duration=None, dots=0, rest=True, evidence=()),
               RhythmBeat(x=200.0, duration="quarter", dots=0, rest=False, evidence=())),
    )}
    result = build_reads(rhythm, {}, {}, [_task([1])], TUNING)

    assert result.reads[0].unreadable is True
    assert result.reads[0].beats == []
    assert RHYTHM_UNKNOWN in result.suspicious[1]
