"""`locate/staff/ties.py`：相邻同音高符头之间的连音弧线（R-21）。"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.locate.staff.ties import find_ties

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


def _page() -> np.ndarray:
    arr = np.full((300, 420), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row:row + 1, :] = 0
    return arr


def _system() -> System:
    return System(
        id=1, page=0, y0=LINES[0], y1=LINES[-1], staffLines=list(LINES),
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=420.0, width=420.0)],
        headerX0=0.0, headerX1=0.0,
    )


def _head(x: float, y: float = 140.0, filled: bool = True) -> NoteHead:
    return NoteHead(x=x, y=y, width=0.9 * DEG, height=0.8 * DEG, filled=filled, score=0.9)


def _stems(*indices: int, direction: str = "down") -> list[Stem]:
    return [Stem(x=0.0, top=0.0, bottom=0.0, thickness=1.0, direction=direction,
                 head_indices=(index,)) for index in indices]


def _arc(arr: np.ndarray, x1: float, x2: float, y: float, height: float,
         thickness: int = 2) -> None:
    points = []
    for step in range(21):
        t = step / 20.0
        points.append((int(round(x1 + (x2 - x1) * t)),
                       int(round(y - 4.0 * t * (1.0 - t) * height))))
    cv2.polylines(arr, [np.array(points, np.int32)], False, 0, thickness)


def test_arc_between_same_pitch_heads_is_tie() -> None:
    """同音高、干朝下的两符头之间上方有弧线 → 后一个是连音后半。"""
    arr = _page()
    _arc(arr, 150.0, 200.0, 140.0, 0.5 * DEG)
    heads = [_head(150.0), _head(200.0)]
    assert find_ties(arr, _system(), DEG, heads, _stems(0, 1, direction="down")) == {1}


def test_straight_line_is_not_tie() -> None:
    """两符头之间是水平直线（谱线/横梁）时不算连音线。"""
    arr = _page()
    arr[141:143, 150:201] = 0
    heads = [_head(150.0), _head(200.0)]
    assert find_ties(arr, _system(), DEG, heads, _stems(0, 1, direction="down")) == set()


def test_different_pitch_is_not_tie() -> None:
    """纵向不同高（不同音高）的相邻符头不是连音。"""
    arr = _page()
    _arc(arr, 150.0, 200.0, 140.0, 0.5 * DEG)
    heads = [_head(150.0), _head(200.0, y=155.0)]
    assert find_ties(arr, _system(), DEG, heads, _stems(0, 1, direction="down")) == set()


def test_arc_on_wrong_stem_side_is_not_tie() -> None:
    """干朝下时连音弧应在上方；下方弧线不算（避免把符尾/其它弧误当 tie）。"""
    arr = _page()
    _arc(arr, 150.0, 200.0, 140.0, -0.5 * DEG)  # 画在下方
    heads = [_head(150.0), _head(200.0)]
    assert find_ties(arr, _system(), DEG, heads, _stems(0, 1, direction="down")) == set()
