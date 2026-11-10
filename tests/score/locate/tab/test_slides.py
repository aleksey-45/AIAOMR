"""`tab/slides.py`：数字块确定之后，找数字周围的斜线（滑入/滑出）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.tab.digits import scan_digits
from aiaomr.score.locate.tab.slides import detect_slides
from tests.fixtures.tab import tab_line_rows, tab_page

HEIGHT = 400
WIDTH = 800
TOP_FRAC = 0.20
BOTTOM_FRAC = 0.85
TAB_FRACS = [0.0, 1 / 3, 2 / 3, 1.0]
STRING_COUNT = 4
LINE_THICKNESS = 2
SPACING = (BOTTOM_FRAC - TOP_FRAC) * HEIGHT / 3
GLYPH_WIDTH = int(round(0.50 * SPACING))
GLYPH_HEIGHT = int(round(0.75 * SPACING))


def _line_rows() -> list[float]:
    return tab_line_rows(HEIGHT, TOP_FRAC, BOTTOM_FRAC, TAB_FRACS)


def _page(glyphs, *, extra_lines=()) -> np.ndarray:
    return tab_page(glyphs, height=HEIGHT, width=WIDTH, top_frac=TOP_FRAC,
                    bottom_frac=BOTTOM_FRAC, fracs=TAB_FRACS,
                    line_thickness=LINE_THICKNESS, extra_lines=extra_lines)


def _scan(image: np.ndarray):
    return scan_digits(
        image,
        TAB_FRACS,
        STRING_COUNT,
        top_frac=TOP_FRAC,
        bottom_frac=BOTTOM_FRAC,
    )


def _slides(image: np.ndarray, blocks):
    return detect_slides(
        image,
        blocks,
        tab_fracs=TAB_FRACS,
        top_frac=TOP_FRAC,
        bottom_frac=BOTTOM_FRAC,
    )


def test_rising_line_left_of_digit_is_slide_up() -> None:
    """数字左边一条向右上抬的斜线：side=left、direction=up。"""
    digit_left, line_index = 260, 1
    row = int(round(_line_rows()[line_index]))
    gap = int(round(0.2 * SPACING))
    image = _page(
        [(digit_left, line_index)],
        extra_lines=[
            (digit_left - gap - int(round(0.9 * SPACING)), row + int(round(0.5 * SPACING)),
             digit_left - gap, row - int(round(0.4 * SPACING)))
        ],
    )
    blocks = _scan(image)

    slides = _slides(image, blocks)

    assert len(slides) == 1
    assert slides[0].side == "left"
    assert slides[0].direction == "up"
    assert slides[0].block_index == 0


