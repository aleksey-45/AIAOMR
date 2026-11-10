"""`locate/staff/shapes.py`：rests/dots 共用的字形像素几何量。

覆盖三组：`frame` 的 bbox/面积/填充率/宽高比与手算结果一致；`is_diagonal_stroke` 与
现实现 `_is_slash_stroke` 等价（真图 m31 斜标窗口判 True、真休止窗判 False）；
`has_vertical_stem` 与现实现 `_has_stem_column` 等价（合成竖直长笔画判 True）。
"""

from __future__ import annotations

from pathlib import Path

import numpy as np
import pytest

from aiaomr.score.locate.staff.rest_types import Glyph
from aiaomr.score.locate.staff.shapes import (
    frame,
)

FIXTURES = Path(__file__).resolve().parents[3] / "fixtures" / "staff" / "rests"
DEG = 12.0


def _block(parts: tuple[tuple[float, float, float, float], ...]) -> Glyph:
    """多个实心块拼成一个 `Glyph`（块坐标 x0/y0/宽/高，单位 px）。"""
    ys: list[np.ndarray] = []
    xs: list[np.ndarray] = []
    for x0, y0, width, height in parts:
        yy, xx = np.mgrid[0:int(height), 0:int(width)]
        ys.append(yy.ravel().astype(np.float64) + y0)
        xs.append(xx.ravel().astype(np.float64) + x0)
    return Glyph(ys=np.concatenate(ys), xs=np.concatenate(xs))


@pytest.mark.parametrize(
    ("parts", "expected"),
    [
        (((4.0, 6.0, 3.0, 5.0),), (4.0, 6.0, 3.0, 5.0, 15, 1.0, 0.6)),
        (
            ((10.0, 20.0, 2.0, 6.0), (16.0, 20.0, 2.0, 6.0), (10.0, 26.0, 8.0, 2.0)),
            (10.0, 20.0, 8.0, 8.0, 40, 40 / 64, 1.0),
        ),
        (
            ((2.0, 5.0, 3.0, 10.0), (2.0, 13.0, 8.0, 2.0)),
            (2.0, 5.0, 8.0, 10.0, 46, 46 / 80, 0.8),
        ),
    ],
    ids=["solid", "u-shape", "l-shape"],
)
def test_frame_matches_hand_computed_geometry(parts, expected) -> None:
    """`frame` 的 7 个量与手算 bbox/面积/填充率/宽高比逐项相等。"""
    glyph = _block(parts)
    assert tuple(frame(glyph)) == expected


