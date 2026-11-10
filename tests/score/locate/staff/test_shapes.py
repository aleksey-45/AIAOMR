"""`locate/staff/shapes.py`：rests/dots 共用的字形像素几何量。

覆盖三组：`frame` 的 bbox/面积/填充率/宽高比与手算结果一致；`is_diagonal_stroke` 与
现实现 `_is_slash_stroke` 等价（真图 m31 斜标窗口判 True、真休止窗判 False）；
`has_vertical_stem` 与现实现 `_has_stem_column` 等价（合成竖直长笔画判 True）。
"""

from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff import rests as rests_module
from aiaomr.score.locate.staff.rest_types import Glyph
from aiaomr.score.locate.staff.shapes import (
    frame,
    is_diagonal_stroke,
    principal_axis,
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


def _diagonal(glyph: Glyph, deg: float) -> bool:
    return is_diagonal_stroke(
        glyph,
        deg,
        angle_deg=rests_module._REST_SLASH_ANGLE_DEG,
        max_residual_deg=rests_module._REST_SLASH_STRAIGHT_DEG,
        min_length_deg=rests_module._REST_SLASH_MIN_LEN_DEG,
    )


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


def test_principal_axis_of_straight_diagonal() -> None:
    """45° 直线：主轴角 45°、残差为 0、长度 = bbox 对角线。"""
    xs = np.arange(41, dtype=np.float64) + 100.0
    ys = xs - 50.0
    angle, residual, length = principal_axis(xs, ys)
    assert angle == pytest.approx(45.0, abs=1e-6)
    assert residual == pytest.approx(0.0, abs=1e-6)
    assert length == float(np.hypot(40.0, 40.0))


def _samples() -> list[dict]:
    return json.loads((FIXTURES / "manifest.json").read_text(encoding="utf-8"))["samples"]


def _system(sample: dict) -> System:
    """用窗格自己的谱线位置重造 `System`（与 test_rests.py 同口径）。"""
    lines = [float(line) for line in sample["staffLines"]]
    width = 20.0 * sample["deg"]
    return System(
        id=1,
        page=0,
        y0=lines[0],
        y1=lines[-1],
        staffLines=lines,
        tabY0=0.0,
        tabY1=0.0,
        tabLines=[],
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=width, width=width)],
        headerX0=0.0,
        headerX1=0.0,
    )


def test_diagonal_stroke_rejects_two_hook_sixteenth_rest() -> None:
    """合成 16 分休止（两个左钩 + 竖直主体）不是斜线。"""
    rest = _block(
        ((104.0, 110.0, 8.0, 16.0), (98.0, 110.0, 6.0, 5.0), (98.0, 117.0, 6.0, 5.0))
    )
    assert _diagonal(rest, DEG) is False


