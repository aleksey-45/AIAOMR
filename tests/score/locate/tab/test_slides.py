"""`tab/slides.py`：数字块确定之后，找数字周围的斜线（滑入/滑出）。"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.tab.digits import scan_digits
from aiaomr.score.locate.tab.slides import detect_slides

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
    span = BOTTOM_FRAC - TOP_FRAC
    return [(TOP_FRAC + frac * span) * HEIGHT for frac in TAB_FRACS]


def _page(glyphs: list[tuple[int, int]], *, extra_lines: list[tuple[int, int, int, int]] = ()) -> np.ndarray:
    """白底 + 4 条弦线（数字处断开）+ 数字方块 + 可选的额外线段。"""
    image = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    rows = [int(round(row)) for row in _line_rows()]
    for row in rows:
        image[row : row + LINE_THICKNESS, :] = 0
    for left, line_index in glyphs:
        row = rows[line_index]
        image[max(0, row - 1) : row + LINE_THICKNESS + 1, max(0, left - 3) : left + GLYPH_WIDTH + 3] = 255
        top = row - GLYPH_HEIGHT // 2
        image[top : top + GLYPH_HEIGHT, left : left + GLYPH_WIDTH] = 0
    for x1, y1, x2, y2 in extra_lines:
        cv2.line(image, (x1, y1), (x2, y2), 0, 2)
    return image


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


def test_falling_line_right_of_digit_is_slide_down() -> None:
    """数字右边一条向右下落（从数字算起）的斜线：side=right、direction=down。"""
    digit_left, line_index = 220, 2
    row = int(round(_line_rows()[line_index]))
    gap = int(round(0.2 * SPACING))
    start = digit_left + GLYPH_WIDTH + gap
    image = _page(
        [(digit_left, line_index)],
        extra_lines=[(start, row - int(round(0.4 * SPACING)),
                      start + int(round(0.9 * SPACING)), row + int(round(0.5 * SPACING)))],
    )
    blocks = _scan(image)

    slides = _slides(image, blocks)

    assert len(slides) == 1
    assert slides[0].side == "right"
    assert slides[0].direction == "down"


def test_horizontal_lines_are_not_slides() -> None:
    """弦线是水平的，不能被当成滑音斜线。"""
    image = _page([(260, 1)])

    slides = _slides(image, _scan(image))

    assert slides == []


def test_far_away_slanted_line_is_not_linked() -> None:
    """离数字太远的斜线不算这个数字的滑音。"""
    digit_left, line_index = 120, 1
    row = int(round(_line_rows()[line_index]))
    image = _page(
        [(digit_left, line_index)],
        extra_lines=[(digit_left + int(round(4.0 * SPACING)), row + int(round(0.5 * SPACING)),
                      digit_left + int(round(4.6 * SPACING)), row - int(round(0.4 * SPACING)))],
    )

    slides = _slides(image, _scan(image))

    assert slides == []


def test_no_blocks_returns_nothing() -> None:
    image = _page([])

    assert _slides(image, _scan(image)) == []
