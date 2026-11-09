"""`tab/digits.py`：扫描法读 TAB 数字，弦线位置只当参考（不抹线）。"""

from __future__ import annotations

import cv2
import numpy as np

from aiaomr.score.locate.tab.digits import (
    crop_layout,
    scan_blocks_in_crop,
    scan_digit_glyphs,
    scan_digits,
)
from aiaomr.score.locate.tab.digit_scan import drop_slide_marks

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
    span = BOTTOM_FRAC - TOP_FRAC
    return [(TOP_FRAC + frac * span) * HEIGHT for frac in TAB_FRACS]


def _page(
    glyphs: list[tuple[int, int]] = (),
    *,
    lines: bool = True,
    barline_x: int | None = None,
) -> np.ndarray:
    """白底 + 4 条弦线（在数字处断开）+ 若干小方块当数字。

    `glyphs` 是 `(left, 弦线下标)`，数字块的中心画在对应弦线的高度上；
    线在数字两侧留 3 px 空白——实图就是断开的（这是扫描法的前提）。
    """
    image = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    rows = [int(round(row)) for row in _line_rows()]
    if lines:
        for row in rows:
            image[row : row + LINE_THICKNESS, :] = 0
    if barline_x is not None:
        image[rows[0] : rows[-1] + 1, barline_x : barline_x + 2] = 0
    for left, line_index in glyphs:
        row = rows[line_index]
        top = row - GLYPH_HEIGHT // 2
        # 先断开弦线，再画数字，等价于"数字落在线的缺口里"
        image[max(0, row - 1) : row + LINE_THICKNESS + 1, max(0, left - 3) : left + GLYPH_WIDTH + 3] = 255
        image[top : top + GLYPH_HEIGHT, left : left + GLYPH_WIDTH] = 0
    return image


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


def test_two_far_apart_glyphs_on_the_same_string_stay_separate() -> None:
    """同一条弦上离得远的两个数字是两个块（不能被合并）。"""
    image = _page([(100, 1), (500, 1)])

    blocks = _scan(image)

    assert [block.glyphs for block in blocks] == [1, 1]
    assert [block.string for block in blocks] == [3, 3]


def test_strip_region_is_not_scanned() -> None:
    """左侧引用条（谱号/调号条）里的墨迹不检测。"""
    image = _page([(6, 3), (300, 1)])

    blocks = _scan(image, strip_frac=0.10)

    assert len(blocks) == 1
    assert blocks[0].string == 3


def test_lines_and_barlines_alone_produce_no_blocks() -> None:
    """只有弦线和小节线时不能凭空造出数字块（长横条、贯穿的竖线都按形状挡掉）。"""
    image = _page([], barline_x=400)

    assert _scan(image) == []


def test_blank_image_returns_nothing() -> None:
    """空白图没有墨迹，返回空列表而不是猜。"""
    image = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)

    assert _scan(image) == []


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


def test_slide_mark_is_dropped_before_block_grouping() -> None:
    """滑弦斜线更矮、更宽；不剔除会与 `11` 连成 >2 字形组，整组被丢（m19）。"""
    spacing = 25.0
    candidates = [
        (1278, 1296, 230, 248, 1, 19),  # `/` 滑弦：高 18、宽 19
        (1302, 1311, 227, 250, 1, 10),  # 1
        (1318, 1326, 227, 250, 1, 9),   # 1
        (1360, 1375, 227, 250, 1, 16),  # 9
    ]
    kept = drop_slide_marks(candidates, spacing)
    assert [item[0] for item in kept] == [1302, 1318, 1360]


def test_narrow_digit_is_not_mistaken_for_slide_mark() -> None:
    """`1` 很窄但高度与同弦数字一致，不能被当斜线剔除。"""
    spacing = 25.0
    candidates = [(100, 110, 227, 250, 1, 10), (120, 136, 227, 250, 1, 16)]
    assert len(drop_slide_marks(candidates, spacing)) == 2


def test_parenthesized_digit_is_tied_and_counts_one_glyph() -> None:
    """`(3)` 是连音/幽灵音的写法：块要标 tied，括号不能算成品数字形。"""
    image = _paren_page(120, 1)

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is True
    assert blocks[0].glyphs == 1
    assert blocks[0].string == 3


def test_parenthesized_two_digit_number_keeps_two_glyphs() -> None:
    """`(12)`：括号剥掉之后仍然是两个字形、一块。"""
    image = _paren_page(120, 2, digits=2)

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is True
    assert blocks[0].glyphs == 2
    assert blocks[0].string == 2


def test_plain_digit_is_not_tied() -> None:
    """不带括号的普通品数不能误标 tied。"""
    image = _page([(120, 1)])

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is False


def _one_sided_paren_page(digit_left: int, line_index: int) -> np.ndarray:
    """只有左括号的 `(3)`：裁片边界/合并可能吃掉右括号（六兆年 m34 真图情况）。"""
    rows = [int(round(row)) for row in _line_rows()]
    image = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    for row in rows:
        image[row : row + LINE_THICKNESS, :] = 0
    row = rows[line_index]
    paren_width = max(3, int(round(0.12 * SPACING)))
    paren_height = int(round(1.20 * SPACING))
    gap = max(4, int(round(0.10 * SPACING)))
    left_paren = digit_left - gap - paren_width
    image[max(0, row - 1) : row + LINE_THICKNESS + 1,
          left_paren - 3 : digit_left + GLYPH_WIDTH + 3] = 255
    image[row - paren_height // 2 : row + paren_height // 2,
          left_paren : left_paren + paren_width] = 0
    top = row - GLYPH_HEIGHT // 2
    image[top : top + GLYPH_HEIGHT, digit_left : digit_left + GLYPH_WIDTH] = 0
    return image


def test_one_sided_paren_is_still_tied_and_counts_one_glyph() -> None:
    """只剩一个括号时也要剥掉并标 tied：括号不一定成对落在同一块里。"""
    image = _one_sided_paren_page(120, 1)

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is True
    assert blocks[0].glyphs == 1


def test_narrow_digit_one_is_not_stripped_as_paren() -> None:
    """品数 `1` 又窄又矮：不能因为"窄"被当括号剥掉（括号判据还要求够高）。"""
    image = _page()
    row = int(round(_line_rows()[1]))
    narrow_w = max(int(round(0.15 * SPACING)) + 1, 14)
    narrow_h = int(round(0.46 * SPACING))
    top = row - narrow_h // 2
    image[max(0, row - 1) : row + LINE_THICKNESS + 1, 97 : 100 + narrow_w + 3] = 255
    image[top : top + narrow_h, 100 : 100 + narrow_w] = 0

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].tied is False
    assert blocks[0].glyphs == 1


def test_muted_x_is_a_normal_glyph_block() -> None:
    """闷音写作 X：它和数字一样是一个普通字形块（glyphs=1、不是括号、定得到弦号）。"""
    image = _page([])
    row = int(round(_line_rows()[1]))
    center = 200
    half_w = int(round(0.25 * SPACING))
    half_h = int(round(0.30 * SPACING))
    # 弦线在 X 处断开，再画两条交叉线
    image[max(0, row - 1) : row + LINE_THICKNESS + 1, center - half_w - 3 : center + half_w + 3] = 255
    cv2.line(image, (center - half_w, row - half_h), (center + half_w, row + half_h), 0, 3)
    cv2.line(image, (center - half_w, row + half_h), (center + half_w, row - half_h), 0, 3)

    blocks = _scan(image)

    assert len(blocks) == 1
    assert blocks[0].glyphs == 1
    assert blocks[0].tied is False
    assert blocks[0].string == 3


def test_fewer_than_two_tab_lines_returns_nothing() -> None:
    """弦线位置不够（少于两条）时无法定 TAB 带，返回空列表。"""
    image = _page([(100, 1)])

    assert scan_digits(image, [], STRING_COUNT, top_frac=TOP_FRAC,
                       bottom_frac=BOTTOM_FRAC) == []
    assert scan_digits(image, [0.0], STRING_COUNT, top_frac=TOP_FRAC,
                       bottom_frac=BOTTOM_FRAC) == []


def test_slur_attached_digit_kept_by_ink_containment() -> None:
    """数字的墨迹只会多：数字+连音弧线粘成一个连通域时，用墨迹包含匹配保留它。"""
    image = _page(glyphs=[(100, 3), (300, 3)])
    row = int(round(_line_rows()[3]))
    top = row - GLYPH_HEIGHT // 2
    # 在第二个数字左上角粘一条细弧线，让它和数字变成同一个大连通域
    cv2.line(image, (250, top - 30), (310, top + 6), 0, 2)

    blocks = _scan(image)

    assert len(blocks) == 2
    assert [block.string for block in blocks] == [1, 1]

def _system():
    from types import SimpleNamespace

    return SimpleNamespace(
        y0=TOP_FRAC * HEIGHT,
        tabY1=BOTTOM_FRAC * HEIGHT,
        tabLines=_line_rows(),
        headerX1=0.0,
    )


def test_crop_layout_reproduces_direct_scan() -> None:
    """scan_blocks_in_crop 与手工算比例的 scan_digits 结果一致（坐标逻辑只留一处）。"""
    image = _page([(100, 0), (220, 1), (340, 2), (460, 3)])
    layout = crop_layout(_system(), (0, 0, WIDTH, HEIGHT), image_width=WIDTH)

    assert scan_blocks_in_crop(image, layout, STRING_COUNT) == _scan(image)


def test_crop_layout_spacing_and_rows_match_page() -> None:
    layout = crop_layout(_system(), (0, 0, WIDTH, HEIGHT), image_width=WIDTH)

    assert abs(layout.spacing(HEIGHT) - SPACING) < 0.5
    assert layout.line_rows(HEIGHT) == _line_rows()


def test_crop_layout_strip_fraction_uses_strip_px() -> None:
    layout = crop_layout(
        _system(), (0, 0, WIDTH, HEIGHT), image_width=WIDTH, has_strip=True, strip_px=80.0
    )

    assert abs(layout.strip_frac - 0.10) < 1e-9
    image = _page([(6, 3), (300, 1)])
    # 引用条里的墨迹不检测（与 scan_digits 的 strip 行为一致）
    assert [block.string for block in scan_blocks_in_crop(image, layout, STRING_COUNT)] == [3]


def _scan_glyphs(image: np.ndarray, *, strip_frac: float = 0.0):
    return scan_digit_glyphs(
        image,
        TAB_FRACS,
        STRING_COUNT,
        top_frac=TOP_FRAC,
        bottom_frac=BOTTOM_FRAC,
        strip_frac=strip_frac,
    )


def test_glyph_scan_keeps_dense_glyphs_that_block_assembly_drops() -> None:
    """密集 32 分音符：3+ 相邻字形被 `_assemble_blocks` 整组丢弃（块数 0），
    逐字形扫描仍给出每一个字形 —— R-20 补充 anchor 的数据来源。"""
    lefts = [100, 100 + GLYPH_WIDTH + 9, 100 + 2 * (GLYPH_WIDTH + 9)]
    image = _page([(left, 1) for left in lefts])

    assert _scan(image) == []  # 3 字形组超过 _MAX_GLYPHS → 整组丢
    glyphs = _scan_glyphs(image)

    assert len(glyphs) == 3
    assert [round(glyph.x) for glyph in glyphs] == [
        round(left + (GLYPH_WIDTH - 1) / 2) for left in lefts]
    assert [glyph.string for glyph in glyphs] == [3, 3, 3]


def test_glyph_scan_splits_two_digit_number_into_glyphs() -> None:
    """两位品数（"12"）读值仍是 1 个 2 字形块；逐字形扫描给 2 个字形（只当 anchor 提示，
    不判断"12 是一位数还是两个音"，避免误拆两位品数）。"""
    image = _page([(100, 2), (100 + GLYPH_WIDTH + 9, 2)])

    blocks = _scan(image)
    assert len(blocks) == 1 and blocks[0].glyphs == 2

    glyphs = _scan_glyphs(image)
    assert len(glyphs) == 2
    assert [round(glyph.x) for glyph in glyphs] == [
        round(left + (GLYPH_WIDTH - 1) / 2) for left in (100, 100 + GLYPH_WIDTH + 9)]


def test_glyph_scan_filters_paren_glyphs() -> None:
    """括号字形（`(3)` 的括号）不是 onset：逐字形扫描按数字字形范围反选过滤。"""
    image = _page([(300, 1)])
    row = int(round(_line_rows()[1]))
    paren_w, paren_h = 10, 60  # 宽 ≤0.35 弦距、高 1.04 弦距 → 括号形状，不满足数字字形高度
    top = row - paren_h // 2
    image[top : top + paren_h, 100 : 100 + paren_w] = 0

    glyphs = _scan_glyphs(image)

    assert [(round(glyph.x), glyph.string) for glyph in glyphs] == [
        (round(300 + (GLYPH_WIDTH - 1) / 2), 3)]


def test_glyph_scan_keeps_narrow_digit_one() -> None:
    """品数 `1` 也是窄字形（真图约 0.28 弦距宽），不能被当括号过滤掉。"""
    image = _page()
    row = int(round(_line_rows()[1]))
    narrow_w = max(int(round(0.15 * SPACING)) + 1, 14)  # 仍在数字字形宽度下限之上
    narrow_h = int(round(0.46 * SPACING))
    top = row - narrow_h // 2
    image[max(0, row - 1) : row + LINE_THICKNESS + 1, 97 : 100 + narrow_w + 3] = 255
    image[top : top + narrow_h, 100 : 100 + narrow_w] = 0

    glyphs = _scan_glyphs(image)

    assert len(glyphs) == 1, [(glyph.x, glyph.width) for glyph in glyphs]
    assert glyphs[0].string == 3
    assert glyphs[0].width == narrow_w


def test_glyph_scan_requires_same_geometry_as_blocks() -> None:
    """弦线不足 / 引用条内墨迹：逐字形扫描与 read 一样返回空/跳过。"""
    image = _page([(100, 1)])

    assert _scan_glyphs(image, strip_frac=0.5) == []
    assert scan_digit_glyphs(image, [], STRING_COUNT,
                             top_frac=TOP_FRAC, bottom_frac=BOTTOM_FRAC) == []


def test_crop_layout_rejects_tiny_crop() -> None:
    import pytest

    with pytest.raises(ValueError):
        crop_layout(_system(), (0, 0, 4, 2), image_width=4)

