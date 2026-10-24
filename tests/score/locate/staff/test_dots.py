"""`locate/staff/dots.py`：符头/休止附点候选（规格 §2.1 R-18、§2.11 SP-09）。

合成图：五条 1 px 谱线 + 手工构造的 `NoteHead` + 右侧墨点。附点只认右侧（断音点在左侧），
一个锚点最多两个点。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import dots as dots_module
from aiaomr.score.locate.staff.dots import DotMark, find_dots
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.rests import RestMark

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    arr = np.full((height, width), 255, dtype=np.uint8)
    for line in LINES:
        row = int(round(line))
        arr[row : row + 1, :] = 0
    return arr


def _system() -> System:
    boxes = [
        MeasureBox(index=index + 1, printed=None, x0=x0, x1=x1, width=x1 - x0)
        for index, (x0, x1) in enumerate(BOXES)
    ]
    return System(
        id=1,
        page=0,
        y0=LINES[0],
        y1=LINES[-1],
        staffLines=list(LINES),
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=boxes,
        headerX0=0.0,
        headerX1=80.0,
    )


def _head(x: float = 200.0, y: float = 160.0) -> NoteHead:
    return NoteHead(x=x, y=y, width=1.0 * DEG, height=0.95 * DEG, filled=True, score=0.9)


def _dot(arr: np.ndarray, x: int, y: int, size: int = 2) -> None:
    arr[y : y + size, x : x + size] = 0


def _at(marks: list[DotMark], anchor_index: int = 0) -> DotMark | None:
    for mark in marks:
        if mark.anchor_index == anchor_index:
            return mark
    return None


def test_dot_right_of_head_is_detected() -> None:
    """符头右边缘外 0.75 格画一个 2×2 墨点 → 该符头 count=1。"""
    arr = _page()
    _dot(arr, 215, 159)  # 头中心 200、右边缘 206；点中心 216 → 距右边缘 0.83 格
    marks = find_dots(arr, _system(), DEG, [_head()])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("head", 0, 1)


def test_dot_on_left_is_ignored() -> None:
    """符头左侧的墨点是断音点/装饰，不得计入（断音点在头另一侧）。"""
    arr = _page()
    _dot(arr, 180, 159)
    assert find_dots(arr, _system(), DEG, [_head()]) == []


def test_two_dots_count_two() -> None:
    """右侧间隔 0.83 格两个墨点 → count=2。"""
    arr = _page()
    _dot(arr, 215, 159)
    _dot(arr, 225, 159)
    marks = find_dots(arr, _system(), DEG, [_head()])
    assert len(marks) == 1
    assert marks[0].count == 2


def test_far_or_too_big_blob_is_not_a_dot() -> None:
    """离头 2.0 格的墨点、0.5 格见方的大块都不是附点（尺寸/距离过滤）。"""
    far = _page()
    _dot(far, 230, 159)  # 距右边缘 24 px = 2.0 格
    assert find_dots(far, _system(), DEG, [_head()]) == []

    big = _page()
    _dot(big, 214, 155, size=7)  # 0.58 格，超过附点最大边长
    assert find_dots(big, _system(), DEG, [_head()]) == []


def test_one_dot_belongs_to_one_head() -> None:
    """两个符头的右边缘都在 dx 窗口里：只配给最近的那个，不重复计数。"""
    arr = _page()
    _dot(arr, 217, 159)  # 点中心 218
    heads = [_head(200.0), _head(207.0)]  # 右边缘 206 / 213 → 距点 11.5 / 4.5 px（都在窗口内）
    marks = find_dots(arr, _system(), DEG, heads)
    assert len(marks) == 1
    assert marks[0].anchor_index == 1


def test_dot_right_of_rest_anchor_is_detected() -> None:
    """休止字形右侧的附点：anchor="rest"，anchor_index 指向 rests 列表下标（R-18）。"""
    arr = _page()
    rest = RestMark(x=100.0, y=120.0, width=38.0, height=106.0, kind="squiggle", hooks=None)
    _dot(arr, 150, 172)  # 点中心 151：距休止右边缘 138 为 13 px = 1.08 格
    marks = find_dots(arr, _system(), DEG, [], rests=[rest])
    assert len(marks) == 1
    assert (marks[0].anchor, marks[0].anchor_index, marks[0].count) == ("rest", 0, 1)


def test_dot_dataclass_has_no_duration_semantics() -> None:
    """SP-09：`locate/` 只交几何候选，不许出现时值/音高语义。"""
    assert set(DotMark.__dataclass_fields__) == {"anchor", "anchor_index", "count", "bbox"}


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_DOT_DX_DEG", (0.35, 1.30)),
        ("_DOT_DY_DEG", 0.55),
        ("_DOT_SECOND_GAP_DEG", 0.90),
        ("_DOT_MIN_AREA_DEG2", 0.005),
        ("_DOT_MAX_AREA_DEG2", 0.30),
        ("_DOT_MAX_SIDE_DEG", 0.50),
        ("_DOT_ASPECT", (0.5, 2.0)),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(dots_module, name) == value
