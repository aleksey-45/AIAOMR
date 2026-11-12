"""R-16 补充：短第二梁回收（N2）单元测试——只回收"接在既有主梁同一符干旁"的短梁。"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.staff.beam_detect import hook_beams
from aiaomr.score.locate.staff.beam_geometry import Segment
from aiaomr.score.locate.staff.stem_model import Stem

DEG = 35.5
MIN_T = 10.0
MAX_T = 22.5


def _rect(x0: int, x1: int, y0: int, y1: int) -> Segment:
    ys, xs = np.mgrid[y0:y1, x0:x1]
    return Segment(ys=ys.ravel().astype(np.float64), xs=xs.ravel().astype(np.float64), slope=0.0)


def _stems(*positions: float) -> list[Stem]:
    return [Stem(x=position, top=50.0, bottom=120.0, thickness=5.0,
                 direction="up", head_indices=(index,))
            for index, position in enumerate(positions)]


def _primary(x0: int = 100, x1: int = 201) -> dict:
    return {"segment": _rect(x0, x1, 50, 68), "stems": [0, 1]}


def test_short_hook_below_primary_is_recovered() -> None:
    stems = _stems(100.0, 200.0)
    short = _rect(165, 201, 77, 95)

    hooks = hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T)

    assert len(hooks) == 1
    assert hooks[0]["stems"] == (1,)


@pytest.mark.parametrize(
    ("short_box", "why"),
    [
        ((165, 201, 90, 108), "与主梁下沿间距 22px > 0.30×35.5=10.65"),
        ((165, 201, 77, 102), "宽 36 / 厚 25 = 1.44 < 1.50"),
        ((95, 201, 77, 95), "横跨两根符干"),
    ],
    ids=["too_far", "aspect_too_small", "attached_to_two_stems"],
)
def test_hook_rejections(short_box, why: str) -> None:
    """间距/宽高比/跨两根符干三种反例：都只接在第二根干上、但都不满足回收条件。"""
    stems = _stems(100.0, 200.0)
    short = _rect(*short_box)

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == [], why


