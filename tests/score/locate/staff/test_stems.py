"""`locate/staff/stems.py`：符干候选（规格 §2.1 R-15、§2.11 SP-09/SP-10）。

合成图：白底 + 五条 1 px 谱线 + 手工画的竖墨迹；符头用 `NoteHead` 手工构造，不依赖符头检测。
只测「符干在哪、多粗、多长、朝哪、配到哪个头」——时值语义不在这一层（SP-09）。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.staff import stems as stems_module
from aiaomr.score.locate.staff.heads import NoteHead
from aiaomr.score.locate.staff.stems import find_stems
from tests.fixtures.pages import draw_notehead, draw_stem, staff_page, staff_system

DEG = 12.0
LINES = [100.0, 112.0, 124.0, 136.0, 148.0]
BOXES = ((80.0, 220.0), (220.0, 360.0), (360.0, 500.0))


def _page(width: int = 520, height: int = 300) -> np.ndarray:
    return staff_page(width, height, lines=LINES)


def _system(header_x1: float = 80.0):
    return staff_system(lines=LINES, boxes=BOXES, header_x1=header_x1)


def _head(x: float, y: float, filled: bool = True) -> NoteHead:
    return NoteHead(x=x, y=y, width=DEG, height=0.95 * DEG, filled=filled, score=0.9)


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
        ("_STEM_ATTACH_RELAX_DX_DEG", 1.10),
        ("_STEM_VIDEO_DEG_MAX", 24.0),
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


def test_stem_width_uses_median_row_width() -> None:
    """符干与横梁粘连时最大行宽会很大；宽度取行宽中位数，仍是符干本身。"""
    import numpy as np

    from aiaomr.score.locate.staff.stem_detect import stem_width

    dark = np.zeros((30, 40), dtype=bool)
    dark[2:25, 5:7] = True
    dark[11, 0:20] = True  # 横梁/符头把该行横向撑宽
    group = {"x0": 5, "x1": 6, "top": 2, "bottom": 24,
             "runs": [(5, 2, 24), (6, 2, 24)]}
    assert stem_width(dark, group) == 2.0


def test_core_columns_ignore_short_beam_stubs() -> None:
    """视频尺度核心列：行程明显长于中位数的列才是符干；横梁残端列不算。"""
    from aiaomr.score.locate.staff.stem_columns import core_columns

    runs = [(200, 60, 160), (201, 60, 159), (202, 66, 74), (203, 66, 73)]
    assert core_columns(runs) == [200, 201]


def test_video_short_beam_stub_does_not_detach_stem() -> None:
    """视频尺度：短第二梁残端并进符干列组时，用核心列还原符干中心并配到符头。"""
    from tests.fixtures.pages import paint_block

    arr = _page()
    draw_notehead(arr, 194.0, 160.0, DEG, filled=True)
    draw_stem(arr, 200, 60, 161, thickness=2)
    paint_block(arr, 200, 60, 281, 66)   # 主梁（向右延伸）
    paint_block(arr, 202, 66, 215, 75)   # 短第二梁残端：只盖住 x=202..214

    stems = find_stems(arr, _system(), DEG, [_head(194.0, 160.0)])

    near = [stem for stem in stems if abs(stem.x - 200.5) < 4]
    assert near
    assert near[0].head_indices == (0,)


def test_video_attach_relaxes_dx_for_shifted_stem() -> None:
    """视频尺度：干心偏移 0.85–1.10 格时二次配对把符头配回。"""
    arr = _page()
    draw_notehead(arr, 194.0, 160.0, DEG, filled=True)
    draw_stem(arr, 205, 120, 161, thickness=2)

    stems = find_stems(arr, _system(), DEG, [_head(194.0, 160.0)])

    near = [stem for stem in stems if abs(stem.x - 205.5) < 4]
    assert near
    assert near[0].head_indices == (0,)


def test_video_column_merge_keeps_tab_fragment_out_of_one_px_stem() -> None:
    """视频尺度：1 px 符干列不被下方 TAB 数字碎片（短行程 100% 重叠）拉进同组。"""
    from aiaomr.score.locate.staff.stem_detect import group_columns

    candidates = [(315, 172, 189), (316, 172, 188), (320, 169, 186),
                  (321, 168, 185), (322, 99, 185)]
    assert len(group_columns(candidates, 13.25, long_run_overlap=0.5)) == 3
    assert len(group_columns(candidates, 35.5)) == 2
