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


def test_hook_too_far_from_primary_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    short = _rect(165, 201, 90, 108)  # 与主梁下沿间距 22px > 0.30×35.5=10.65

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == []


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


def test_hook_aspect_too_small_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    short = _rect(165, 201, 77, 102)  # 宽36/厚25 = 1.44 < 1.50

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == []


def test_hook_wrong_slope_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    short = _tapered(165, 201, 77, 12, 0.35)  # 边缘斜率差 0.35 > 0.30

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == []


def test_hook_attached_to_two_stems_is_rejected() -> None:
    stems = _stems(100.0, 200.0)
    short = _rect(95, 201, 77, 95)  # 横跨两根符干

    assert hook_beams([short], [_primary()], stems, DEG, MIN_T, MAX_T) == []


@pytest.mark.parametrize("stems_count", [1, 3])
def test_hook_requires_exactly_one_primary_stem_match(stems_count: int) -> None:
    stems = _stems(*[100.0 + 40.0 * index for index in range(stems_count)])
    short = _rect(95, 102, 77, 95)  # 只贴第一根干，但主梁不覆盖它 → 拒绝
    primary = {"segment": _rect(100, 201, 50, 68), "stems": list(range(stems_count))[1:]}

    assert hook_beams([short], [primary], stems, DEG, MIN_T, MAX_T) == []


def test_video_scale_hook_uses_pixel_floor() -> None:
    """deg≈17 时短梁 22 px 会被 1.25 格宽限（21.25 px）误杀；像素下限要能回收。"""
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=190.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(165, 187, 75, 87)  # w=22, 厚 12, 与主梁白缝 13 px

    hooks = hook_beams([short], [primary], stems, 17.0, 6.0, 13.5)

    assert len(hooks) == 1 and hooks[0]["stems"] == (1,)


def test_video_scale_thin_second_beam_is_recovered() -> None:
    """视频第二道短梁只有 3 px 厚（全局梁厚下限 6 px）——低 deg 分支要按像素下限收回。"""
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=185.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(165, 183, 75, 78)  # 18×3 px，与主梁白缝 13 px

    hooks = hook_beams([short], [primary], stems, 17.0, 6.0, 13.5)

    assert len(hooks) == 1 and hooks[0]["stems"] == (1,)


def test_class3_thin_segment_is_still_rejected() -> None:
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=185.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(165, 183, 75, 78)  # 3.4 厚 < class-3 下限 10 px

    assert hook_beams([short], [primary], stems, 35.5, 10.0, 22.5) == []


def test_video_scale_hook_far_gap_is_still_rejected() -> None:
    stems = [Stem(x=100.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(0,)),
             Stem(x=190.0, top=50.0, bottom=110.0, thickness=3.0,
                  direction="up", head_indices=(1,))]
    primary = {"segment": _rect(100, 201, 50, 62), "stems": [0, 1]}
    short = _rect(165, 187, 78, 90)  # 白缝 16 px > 14 px 像素下限

    assert hook_beams([short], [primary], stems, 17.0, 6.0, 13.5) == []
