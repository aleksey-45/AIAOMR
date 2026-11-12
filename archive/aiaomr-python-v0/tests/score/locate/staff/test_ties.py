"""`locate/staff/ties.py`：相邻同音高符头之间的连音弧线（R-21）。"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.stems import Stem
from aiaomr.score.locate.staff.ties import _TIE_MIN_HIT, find_ties, find_ties_scored
from tests.fixtures.pages import staff_page, staff_system

DEG = 20.0
LINES = [100.0, 120.0, 140.0, 160.0, 180.0]


def _page() -> np.ndarray:
    return staff_page(420, 300, lines=LINES)


def _system():
    return staff_system(lines=LINES, boxes=((0.0, 420.0),), header_x1=0.0)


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


def test_scored_ties_keep_hit_score_above_threshold() -> None:
    """`find_ties_scored` 交出弧线命中分（0..1，接受的 pair 必须 ≥ `_TIE_MIN_HIT`）。"""
    arr = _page()
    _arc(arr, 150.0, 200.0, 140.0, 0.5 * DEG)
    heads = [_head(150.0), _head(200.0)]
    stems = _stems(0, 1, direction="down")

    scored = find_ties_scored(arr, _system(), DEG, heads, stems)

    assert set(scored) == {1}
    assert _TIE_MIN_HIT <= scored[1] <= 1.0
    assert find_ties(arr, _system(), DEG, heads, stems) == set(scored)


