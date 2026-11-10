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


def _tapered(x0: int, x1: int, y0: int, base_height: int, taper: float) -> Segment:
    """上沿平、下沿斜的楔形短块：边缘斜率差 = taper（近似符尾弯钩，不是平行梁）。"""
    ys = []
    xs = []
    for x in range(x0, x1):
        bottom = int(round(y0 + base_height + taper * (x - x0)))
        for row in range(y0, bottom + 1):
            ys.append(float(row))
            xs.append(float(x))
    return Segment(ys=np.asarray(ys), xs=np.asarray(xs), slope=taper)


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


def test_hook_above_primary_is_recovered() -> None:
    stems = _stems(100.0, 200.0)
    primary = {"segment": _rect(100, 201, 77, 95), "stems": [0, 1]}
    short = _rect(165, 201, 54, 72)

    hooks = hook_beams([short], [primary], stems, DEG, MIN_T, MAX_T)

    assert len(hooks) == 1 and hooks[0]["stems"] == (1,)


def test_hook_without_primary_is_rejected() -> None:
    stems = _stems(100.0, 200.0)

    assert hook_beams([_rect(165, 201, 77, 95)], [], stems, DEG, MIN_T, MAX_T) == []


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


def test_hook_wrong_thickness_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    thin = _rect(165, 201, 77, 84)   # 厚 7 < 10
    thick = _rect(165, 201, 77, 108)  # 厚 31 > 22.5

    assert hook_beams([thin], [_primary()], stems, DEG, MIN_T, MAX_T) == []
    assert hook_beams([thick], [_primary()], stems, DEG, MIN_T, MAX_T) == []


def test_hook_too_wide_is_rejected() -> None:
    stems = _stems(100.0, 260.0)
    short = _rect(170, 261, 77, 95)  # 宽 91 > 1.25×35.5=44.375

    assert hook_beams([short], [{"segment": _rect(100, 261, 50, 68), "stems": [0, 1]}],
                      stems, DEG, MIN_T, MAX_T) == []


def test_hook_wrong_slope_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    short = _tapered(165, 201, 77, 12, 0.35)  # 边缘斜率差 0.35 > 0.30

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == []


@pytest.mark.parametrize("stems_count", [1, 3])
def test_hook_requires_exactly_one_primary_stem_match(stems_count: int) -> None:
    stems = _stems(*[100.0 + 40.0 * index for index in range(stems_count)])
    short = _rect(95, 102, 77, 95)  # 只贴第一根干，但主梁不覆盖它 → 拒绝
    primary = {"segment": _rect(100, 201, 50, 68), "stems": list(range(stems_count))[1:]}

    assert hook_beams([short], [primary], stems, DEG, MIN_T, MAX_T) == []


@pytest.mark.parametrize(
    ("second_stem_x", "short_box", "why"),
    [
        (190.0, (165, 187, 75, 87), "deg≈17 时宽 22px 会被 1.25 格宽限（21.25px）误杀"),
        (185.0, (165, 183, 75, 78), "视频第二道短梁只有 3px 厚（全局梁厚下限 6px）"),
    ],
    ids=["pixel_floor", "thin_second_beam"],
)
def test_video_scale_hook_is_recovered(second_stem_x, short_box, why: str) -> None:
    """低 deg 视频分支：短梁按像素下限（而不是 class-3 的格值）回收。"""
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=second_stem_x, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(*short_box)

    hooks = hook_beams([short], [primary], stems, 17.0, 6.0, 13.5)

    assert len(hooks) == 1 and hooks[0]["stems"] == (1,), why


@pytest.mark.parametrize(
    ("second_stem_x", "short_box", "deg", "min_t", "max_t", "why"),
    [
        (185.0, (165, 183, 75, 78), 35.5, 10.0, 22.5, "3.4 厚 < class-3 下限 10 px"),
        (190.0, (165, 187, 78, 90), 17.0, 6.0, 13.5, "白缝 16 px > 14 px 像素下限"),
    ],
    ids=["class3_thin", "video_far_gap"],
)
def test_video_scale_hook_rejections(second_stem_x, short_box, deg, min_t, max_t, why: str) -> None:
    """低 deg 回收不是无条件放宽：class-3 厚度下限与视频像素间距下限仍然拦。"""
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=second_stem_x, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(*short_box)

    assert hook_beams([short], [primary], stems, deg, min_t, max_t) == [], why
