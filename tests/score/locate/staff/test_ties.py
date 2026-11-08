"""`locate/staff/ties.py`：相邻同音高符头之间的连音弧线（R-21）。"""

from __future__ import annotations

import cv2
import numpy as np

import pytest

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


def _scaled_page(deg: float, x1: float, x2: float, y: float,
                 curvature_deg: float, side: str = "below") -> np.ndarray:
    """不同 deg 的合成页：五条谱线 + 两个同高符头 + 一条二次弧线。"""
    height = int(round(y + 4.0 * deg))
    width = int(round(x2 + 4.0 * deg))
    arr = np.full((height, width), 255, dtype=np.uint8)
    for index in range(5):
        row = int(round(y - 2.0 * deg + index * deg))
        arr[row:row + 2, :] = 0
    for cx in (x1, x2):
        arr[int(round(y - 0.4 * deg)):int(round(y + 0.4 * deg)),
            int(round(cx - 0.45 * deg)):int(round(cx + 0.45 * deg))] = 0
    sign = 1.0 if side == "below" else -1.0
    points = []
    for step in range(41):
        ratio = step / 40.0
        px = x1 + (x2 - x1) * ratio
        py = y + sign * (0.45 * deg + 4.0 * ratio * (1.0 - ratio) * curvature_deg * deg)
        points.append((int(round(px)), int(round(py))))
    cv2.polylines(arr, [np.array(points, np.int32)], False, 0, 2)
    return arr


def _scaled_system(deg: float, width: float, y: float) -> System:
    lines = [y - 2.0 * deg + index * deg for index in range(5)]
    return System(
        id=1, page=0, y0=lines[0], y1=lines[-1], staffLines=lines,
        tabY0=0.0, tabY1=0.0, tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=width + 10.0, width=width + 10.0)],
        headerX0=0.0, headerX1=0.0,
    )


@pytest.mark.parametrize("deg", [17.0, 28.0, 35.5, 42.0])
@pytest.mark.parametrize("curvature", [0.3, 0.5, 0.8])
@pytest.mark.parametrize("gap", [2.0, 5.0, 10.0])
def test_tie_geometry_is_scale_invariant(deg: float, curvature: float, gap: float) -> None:
    """连音判据必须是几何口径：不同分辨率（deg 17–42）、弧高、间距都成立。"""
    x1, y = 6.0 * deg, 200.0
    x2 = x1 + gap * deg
    arr = _scaled_page(deg, x1, x2, y, curvature)
    heads = [_head(x1, y), _head(x2, y)]
    system = _scaled_system(deg, x2, y)
    assert find_ties(arr, system, deg, heads, _stems(0, 1, direction="up")) == {1}


def test_long_tie_arc_is_detected() -> None:
    """跨 3 拍的长连音弧（六兆年 m69 真图约 24 格）也要认出；旧上限 12 格会漏。"""
    deg = 20.0
    x1, y = 6.0 * deg, 200.0
    x2 = x1 + 22.0 * deg
    arr = _scaled_page(deg, x1, x2, y, 0.5)
    heads = [_head(x1, y), _head(x2, y)]
    system = _scaled_system(deg, x2, y)

    assert find_ties(arr, system, deg, heads, _stems(0, 1, direction="up")) == {1}


def test_tie_beyond_max_gap_is_not_tie() -> None:
    """超过上限（26 格）的同高符头之间即使有弧也不算 tie（不让远处装饰弧线误连）。"""
    deg = 20.0
    x1, y = 6.0 * deg, 200.0
    x2 = x1 + 30.0 * deg
    arr = _scaled_page(deg, x1, x2, y, 0.5)
    heads = [_head(x1, y), _head(x2, y)]
    system = _scaled_system(deg, x2, y)

    assert find_ties(arr, system, deg, heads, _stems(0, 1, direction="up")) == set()

