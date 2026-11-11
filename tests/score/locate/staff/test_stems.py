"""`locate/staff/stems.py`：符干候选（规格 §2.1 R-15、§2.11 SP-09/SP-10）。

合成图：白底 + 五条 1 px 谱线 + 手工画的竖墨迹；符头用 `NoteHead` 手工构造，不依赖符头检测。
只测「符干在哪、多粗、多长、朝哪、配到哪个头」——时值语义不在这一层（SP-09）。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.staff import stems as stems_module
from aiaomr.score.locate.staff.stems import find_stems
from tests.fixtures.pages import draw_stem, staff_page, staff_system

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system(header_x1: float = 80.0):
    return staff_system(lines=LINES, boxes=BOXES, header_x1=header_x1)


def _draw_stem(arr: np.ndarray, x: int, top: int, bottom: int, thickness: int = 2) -> None:
    draw_stem(arr, x, top, bottom, thickness)


def test_barline_is_not_attached() -> None:
    """贯穿谱表、贴小节框边界的竖线不算符干（不与任何符头配对）。"""
    arr = _page()
    _draw_stem(arr, x=220, top=96, bottom=152, thickness=2)
    stems = find_stems(arr, _system(), DEG, [])
    assert not [stem for stem in stems if abs(stem.x - 220) < 3]


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_THICKNESS_HIST_DEG", (0.05, 0.40)),
        ("_STEM_THICKNESS_DEG", (0.08, 0.30)),
        ("_STEM_LENGTH_DEG", (1.2, 5.5)),
        ("_STEM_HEADED_MAX_LENGTH_DEG", 12.0),
        ("_STEM_GAP_DEG", 0.10),
        ("_STEM_COL_MERGE_DEG", 0.06),
        ("_STEM_ATTACH_DX_DEG", 0.85),
        ("_STEM_ATTACH_DY_DEG", 0.70),
        ("_STEM_SLOPE_MAX", 0.15),
        ("_STEM_PAGE_THICKNESS_FALLBACK_DEG", 0.14),
        ("_STEM_WIDTH_VS_PAGE", (0.5, 2.0)),
        ("_STEM_WIDE_ROW_FACTOR", 2.0),
        ("_STEM_BAND_PAD_DEG", 6.0),
        ("_LINE_ROW_COVERAGE", 0.70),
        ("_BARLINE_LENGTH_RATIO", 0.90),
        ("_BARLINE_EDGE_DEG", 0.20),
        ("_THICKNESS_HIST_PAD_DEG", 1.0),
        ("_STEM_TAB_PAD_DEG", 1.0),
    ],
)
def test_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的固定常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(stems_module, name) == value


def test_video_stem_width_limits_are_separate_from_class3() -> None:
    """视频小格距允许 1 px 符干与斜梁粘连；class-3 的窄带常量不变。"""
    from aiaomr.score.locate.staff import stem_detect

    assert stem_detect.STEM_VIDEO_DEG_MAX == 24.0
    assert stem_detect.STEM_THICKNESS_DEG_VIDEO == (0.05, 0.60)
    assert stem_detect.STEM_WIDTH_VS_PAGE_VIDEO == (0.5, 4.0)
    assert stem_detect.STEM_THICKNESS_DEG == (0.08, 0.30)
    assert stem_detect.STEM_WIDTH_VS_PAGE == (0.5, 2.0)
