"""`score/staff/rhythm.py`：音符级小节组装（规格 §2.11 SP-09..SP-11）。

合成图：五条 1 px 谱线 + 画出来的符头/符干/横梁/符尾；断言逐盒时值与 abstain。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.heads import NoteHead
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
