"""`score/staff/rhythm.py`：音符级小节组装（规格 §2.11 SP-09..SP-11）。

合成图：五条 1 px 谱线 + 画出来的符头/符干/横梁/符尾；断言逐盒时值与 abstain。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.staff import rhythm
from tests.fixtures.pages import draw_notehead

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=80.0, x1=500.0, width=420.0)],
        headerX0=0.0,
        headerX1=80.0,
    )


def _stem(arr: np.ndarray, x: int, top: int, bottom: int) -> None:
    arr[top:bottom, x : x + 2] = 0


def _beam(arr: np.ndarray, x0: int, x1: int, top: int, thickness: int = 7) -> None:
    arr[top : top + thickness, x0 : x1 + 1] = 0


def _playing_page() -> np.ndarray:
    """一盒四个音：四分、八分（符尾）、两个十六分（双横梁）。"""
    arr = _page()
    for x in (120.0, 220.0, 320.0, 420.0):
        draw_notehead(arr, x, 160.0, DEG, filled=True)
    _stem(arr, 126, 120, 160)        # 四分：干朝上
    _stem(arr, 214, 160, 200)        # 八分：干朝下，右侧画符尾
    arr[192:207, 218:223] = 0
    _stem(arr, 314, 160, 200)        # 两个十六分：干朝下 + 两条横梁
    _stem(arr, 414, 160, 200)
    _beam(arr, 314, 415, 194)
    _beam(arr, 314, 415, 184)
    return arr


def test_synthetic_measure_reads_note_values() -> None:
    """一盒：四分、八分、两个十六分；逐盒时值与真值一致、无 abstain。"""
    sets = rhythm.read_system_notes(_playing_page(), _system(), DEG)
    assert len(sets) == 1
    measure = sets[0]
    assert measure.measure == 1
    assert [note.duration for note in measure.notes] == ["quarter", "eighth", "16th", "16th"]
    assert [note.dots for note in measure.notes] == [0, 0, 0, 0]
    assert measure.abstain is None


def test_unknown_head_fill_abstains_whole_measure(monkeypatch: pytest.MonkeyPatch) -> None:
    """实心/空心判不出的符头 → 该盒 abstain == head_fill_unknown（不猜时值）。"""
    heads = [NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=None, score=0.9)]
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    sets = rhythm.read_system_notes(_page(), _system(), DEG)
    assert sets[0].abstain == "head_fill_unknown"
    assert sets[0].notes[0].duration is None


def test_chord_second_head_abstains(monkeypatch: pytest.MonkeyPatch) -> None:
    """同一 x 两个符头、只有一根干：第二个头 stem_missing，整盒 abstain（不猜和弦）。"""
    arr = _page()
    _stem(arr, 226, 100, 160)  # 画出来的干（让符尾窗口里有符干列）
    heads = [
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
        NoteHead(x=220.0, y=148.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stem = Stem(x=227.0, top=100.0, bottom=160.0, thickness=2.0,
                direction="up", head_index=0)
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *args, **kwargs: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *args, **kwargs: [stem])
    sets = rhythm.read_system_notes(arr, _system(), DEG)
    assert sets[0].notes[0].duration == "quarter"
    assert sets[0].notes[1].duration is None
    assert sets[0].abstain == "stem_missing"


# ---- 整小节逐拍组装（Task 8：SP-11）------------------------------------------


def _patch_all(monkeypatch, *, heads=(), stems=(), beams=(), flags=(), rests=(), dots=()):
    """把 CV 候选直接换成构造好的对象，专测组装/拍和逻辑。"""
    monkeypatch.setattr(rhythm, "find_noteheads", lambda *a, **k: list(heads))
    monkeypatch.setattr(rhythm, "find_stems", lambda *a, **k: list(stems))
    monkeypatch.setattr(rhythm, "find_beams", lambda *a, **k: list(beams))
    monkeypatch.setattr(rhythm, "find_flags", lambda *a, **k: list(flags))
    monkeypatch.setattr(rhythm, "find_rests", lambda *a, **k: list(rests))
    monkeypatch.setattr(rhythm, "find_dots", lambda *a, **k: list(dots))


def _quarter_notes(xs, y: float = 160.0):
    heads = [
        NoteHead(x=float(x), y=y, width=DEG, height=0.95 * DEG, filled=True, score=0.9)
        for x in xs
    ]
    stems = [
        Stem(x=float(x) + 6.0, top=120.0, bottom=160.0, thickness=2.0,
             direction="up", head_index=index)
        for index, x in enumerate(xs)
    ]
    return heads, stems


def _four_four():
    from aiaomr.kernel.ir import TimeSignature
    return [TimeSignature(measure=1, beats=4, beatType=4)]


def test_full_measure_sum_matches_time_signature(monkeypatch) -> None:
    """4/4 四个四分：status ok、sumMatches True、sumReason complete。"""
    heads, stems = _quarter_notes([120, 220, 320, 420])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert [beat.duration for beat in measure.beats] == ["quarter"] * 4
    assert measure.status == "ok"
    assert measure.abstain is None
    assert measure.sumMatches is True
    assert measure.sumReason == "complete"


def test_missing_rest_reports_underfilled_not_error(monkeypatch) -> None:
    """少一个四分（图上没有休止）：符号都判出 → status ok，但 sumMatches False / underfilled。"""
    heads, stems = _quarter_notes([120, 220, 320])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "underfilled"
    assert len(measure.beats) == 3  # 不补休止


def test_pickup_measure_reports_underfilled(monkeypatch) -> None:
    """4/4 的第一盒只有一拍四分：status ok、underfilled，不判错、不补。"""
    heads, stems = _quarter_notes([120])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "underfilled"


def test_overfilled_measure_reports_overfilled(monkeypatch) -> None:
    """4/4 盒里塞了 5 个四分（40 tick > 32）：sumMatches False / overfilled。"""
    heads, stems = _quarter_notes([100, 180, 260, 340, 420])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "ok"
    assert measure.sumMatches is False
    assert measure.sumReason == "overfilled"


def test_rest_glyph_kind_maps_to_duration(monkeypatch) -> None:
    """rect_sits→half、squiggle→quarter、hook(hooks=2)→16th（R-19 映射）。"""
    rests = [
        RestMark(x=100.0, y=150.0, width=40.0, height=19.0, kind="rect_sits", hooks=None),
        RestMark(x=200.0, y=120.0, width=40.0, height=105.0, kind="squiggle", hooks=None),
        RestMark(x=300.0, y=145.0, width=35.0, height=60.0, kind="hook", hooks=2),
    ]
    _patch_all(monkeypatch, rests=rests)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert [beat.duration for beat in measure.beats] == ["half", "quarter", "16th"]
    assert all(beat.rest for beat in measure.beats)


def test_multi_rest_box_has_no_beats(monkeypatch) -> None:
    """带 bar 的盒：status unknown、abstain multi_rest、beats==()、sumReason multi_rest。"""
    rests = [RestMark(x=120.0, y=150.0, width=300.0, height=70.0, kind="bar", hooks=None)]
    _patch_all(monkeypatch, rests=rests)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "unknown"
    assert measure.abstain == "multi_rest"
    assert measure.beats == ()
    assert measure.sumMatches is False
    assert measure.sumReason == "multi_rest"


def test_uses_effective_time_signature_per_measure(monkeypatch) -> None:
    """两盒：第一盒 4/4 四个四分；第二盒从 3/4 起、三个四分；两盒都 sumMatches True。"""
    from aiaomr.kernel.contracts import MeasureBox
    from aiaomr.kernel.ir import TimeSignature

    system = System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[
            MeasureBox(index=1, printed=None, x0=80.0, x1=320.0, width=240.0),
            MeasureBox(index=2, printed=None, x0=320.0, x1=560.0, width=240.0),
        ],
        headerX0=0.0,
        headerX1=80.0,
    )
    heads, stems = _quarter_notes([110, 170, 230, 290, 350, 410, 470])
    _patch_all(monkeypatch, heads=heads, stems=stems)
    signatures = [TimeSignature(measure=1, beats=4, beatType=4),
                  TimeSignature(measure=2, beats=3, beatType=4)]
    measures = rhythm.read_system_rhythm(_page(), system, signatures, DEG)
    assert [measure.sumMatches for measure in measures] == [True, True]
    assert [len(measure.beats) for measure in measures] == [4, 3]


def test_symbols_unknown_keeps_sum_undecided(monkeypatch) -> None:
    """符号判不出时：status unknown/partial、sumMatches None、sumReason symbols_unknown；已判出的照交。"""
    heads = [
        NoteHead(x=120.0, y=160.0, width=DEG, height=0.95 * DEG, filled=None, score=0.9),
        NoteHead(x=220.0, y=160.0, width=DEG, height=0.95 * DEG, filled=True, score=0.9),
    ]
    stems = [
        Stem(x=126.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=0),
        Stem(x=226.0, top=120.0, bottom=160.0, thickness=2.0, direction="up", head_index=1),
    ]
    _patch_all(monkeypatch, heads=heads, stems=stems)
    measure = rhythm.read_system_rhythm(_page(), _system(), _four_four(), DEG)[0]
    assert measure.status == "partial"
    assert measure.abstain == "head_fill_unknown"
    assert measure.sumMatches is None
    assert measure.sumReason == "symbols_unknown"
    assert len(measure.beats) == 2
    assert measure.beats[1].duration == "quarter"
