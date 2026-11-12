"""`tab/digits.py`：扫描法读 TAB 数字，弦线位置只当参考（不抹线）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.tab.digits import (
    scan_digits,
)
from tests.fixtures.tab import tab_line_rows, tab_page

HEIGHT = 400
WIDTH = 800
TOP_FRAC = 0.20          # 真边框在裁片里的上界
BOTTOM_FRAC = 0.85       # 真边框在裁片里的下界
TAB_FRACS = [0.0, 1 / 3, 2 / 3, 1.0]   # 4 条弦线在真边框内的比例（上→下）
STRING_COUNT = 4
LINE_THICKNESS = 2
SPACING = (BOTTOM_FRAC - TOP_FRAC) * HEIGHT / 3
# 品数数字在实图里约 0.5 个弦距宽、0.75 个弦距高（Клетка / 老人与海 实测），
# 这里按同样比例画，形状阈值不写绝对像素。
GLYPH_WIDTH = int(round(0.50 * SPACING))
GLYPH_HEIGHT = int(round(0.75 * SPACING))


def _line_rows() -> list[float]:
    return tab_line_rows(HEIGHT, TOP_FRAC, BOTTOM_FRAC, TAB_FRACS)


def _page(glyphs=(), *, lines: bool = True, barline_x: int | None = None) -> np.ndarray:
    return tab_page(glyphs, height=HEIGHT, width=WIDTH, top_frac=TOP_FRAC,
                    bottom_frac=BOTTOM_FRAC, fracs=TAB_FRACS, lines=lines,
                    line_thickness=LINE_THICKNESS, barline_x=barline_x)


def _scan(image: np.ndarray, *, strip_frac: float = 0.0):
    return scan_digits(
        image,
        TAB_FRACS,
        STRING_COUNT,
        top_frac=TOP_FRAC,
        bottom_frac=BOTTOM_FRAC,
        strip_frac=strip_frac,
    )


def test_digits_on_four_lines_map_to_the_right_strings() -> None:
    """第 0 条弦（最上面）= 最高音弦 = stringCount，最下面一条 = 第 1 弦。"""
    image = _page([(100, 0), (220, 1), (340, 2), (460, 3)])

    blocks = _scan(image)

    assert [(block.string, block.glyphs) for block in blocks] == [(4, 1), (3, 1), (2, 1), (1, 1)]
    assert blocks[0].x_frac < blocks[-1].x_frac


def test_two_glyph_number_is_one_block() -> None:
    """两位品数（"12"）是两个挨得近的字形，必须合成一块、`glyphs == 2`。"""
    image = _page([(100, 2), (100 + GLYPH_WIDTH + 9, 2)])

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].string == 2
    assert blocks[0].glyphs == 2
    assert blocks[0].right - blocks[0].left + 1 >= 2 * GLYPH_WIDTH


def _paren_page(digit_left: int, line_index: int, digits: int = 1) -> np.ndarray:
    """画一个带括号的品数：一对细高的括号夹住 1~2 个数字，弦线在整组处断开。"""
    rows = [int(round(row)) for row in _line_rows()]
    image = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    for row in rows:
        image[row : row + LINE_THICKNESS, :] = 0
    row = rows[line_index]
    paren_width = max(3, int(round(0.12 * SPACING)))
    paren_height = int(round(1.20 * SPACING))
    gap = max(4, int(round(0.10 * SPACING)))
    digit_gap = 9
    left_paren = digit_left - gap - paren_width
    number_width = digits * GLYPH_WIDTH + (digits - 1) * digit_gap
    right_paren = digit_left + number_width + gap
    image[max(0, row - 1) : row + LINE_THICKNESS + 1, left_paren - 3 : right_paren + paren_width + 3] = 255
    for x in (left_paren, right_paren):
        image[row - paren_height // 2 : row + paren_height // 2, x : x + paren_width] = 0
    top = row - GLYPH_HEIGHT // 2
    for index in range(digits):
        x = digit_left + index * (GLYPH_WIDTH + digit_gap)
        image[top : top + GLYPH_HEIGHT, x : x + GLYPH_WIDTH] = 0
    return image


def test_parenthesized_digit_is_tied_and_counts_one_glyph() -> None:
    """`(3)` 是连音/幽灵音的写法：块要标 tied，括号不能算成品数字形。"""
    image = _paren_page(120, 1)

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is True
    assert blocks[0].glyphs == 1
    assert blocks[0].string == 3


