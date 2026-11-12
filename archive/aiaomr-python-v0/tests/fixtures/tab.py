"""TAB 合成页/系统/块夹具：只在白底上画弦线与数字块，不依赖真实图片。

各 TAB 测试文件原先各写一份 `_line_rows`/`_page`（常量归一后函数体完全相同，只差
高度/比例常量）。这里把口径收成一份：比例参数显式传入，默认值取 400×800 的通用页。
"""

from __future__ import annotations

from collections.abc import Sequence
from types import SimpleNamespace

import cv2
import numpy as np

from aiaomr.score.locate.tab.digits import DigitBlock

#: 4 条弦线在"真边框"内的比例（上→下）；顶线 = 第 1 弦。
TAB_FRACS = (0.0, 1 / 3, 2 / 3, 1.0)
TOP_FRAC = 0.20
BOTTOM_FRAC = 0.85


def tab_spacing(
    height: int = 400,
    top_frac: float = TOP_FRAC,
    bottom_frac: float = BOTTOM_FRAC,
    fracs: tuple[float, ...] = TAB_FRACS,
) -> float:
    """相邻弦线的像素间距（真边框高度 ÷ 间隔数）。"""
    return (bottom_frac - top_frac) * height / (len(fracs) - 1)


def tab_line_rows(
    height: int = 400,
    top_frac: float = TOP_FRAC,
    bottom_frac: float = BOTTOM_FRAC,
    fracs: tuple[float, ...] = TAB_FRACS,
) -> list[float]:
    """四条弦线各自的 y 像素坐标（自上而下）。"""
    span = bottom_frac - top_frac
    return [(top_frac + frac * span) * height for frac in fracs]


def tab_page(
    glyphs: Sequence[tuple[int, int]] = (),
    *,
    height: int = 400,
    width: int = 800,
    top_frac: float = TOP_FRAC,
    bottom_frac: float = BOTTOM_FRAC,
    fracs: Sequence[float] = TAB_FRACS,
    lines: bool = True,
    line_thickness: int = 2,
    barline_x: int | None = None,
    extra_lines: Sequence[tuple[int, int, int, int]] = (),
    glyph_size: tuple[int, int] | None = None,
) -> np.ndarray:
    """白底 + 4 条弦线（数字处断开）+ 数字方块 + 可选小节线/额外线段。

    `glyphs` 是 `(left, 弦线下标)`；数字块中心画在该弦线高度上。默认字形尺寸按
    实测比例（宽 0.50 弦距、高 0.75 弦距）由 `glyph_size` 可覆盖。
    """
    image = np.full((height, width), 255, dtype=np.uint8)
    rows = [int(round(row)) for row in tab_line_rows(height, top_frac, bottom_frac, fracs)]
    glyph_width, glyph_height = glyph_size or _glyph_size(height, top_frac, bottom_frac, fracs)
    if lines:
        for row in rows:
            image[row : row + line_thickness, :] = 0
    if barline_x is not None:
        image[rows[0] : rows[-1] + 1, barline_x : barline_x + 2] = 0
    for left, line_index in glyphs:
        row = rows[line_index]
        top = row - glyph_height // 2
        # 先断线再画数字：等价于"数字落在弦线的缺口里"
        image[max(0, row - 1) : row + line_thickness + 1,
              max(0, left - 3) : left + glyph_width + 3] = 255
        image[top : top + glyph_height, left : left + glyph_width] = 0
    for x1, y1, x2, y2 in extra_lines:
        cv2.line(image, (x1, y1), (x2, y2), 0, 2)
    return image


def _glyph_size(
    height: int, top_frac: float, bottom_frac: float, fracs: Sequence[float]
) -> tuple[int, int]:
    spacing = tab_spacing(height, top_frac, bottom_frac, fracs)
    return int(round(0.50 * spacing)), int(round(0.75 * spacing))


def tab_system(
    *,
    height: int = 400,
    top_frac: float = TOP_FRAC,
    bottom_frac: float = BOTTOM_FRAC,
    fracs: tuple[float, ...] = TAB_FRACS,
):
    """`crop_layout` 需要的最小系统：上下界 + 四条弦线 + 谱号区右界。"""
    return SimpleNamespace(
        y0=top_frac * height,
        tabY1=bottom_frac * height,
        tabLines=tab_line_rows(height, top_frac, bottom_frac, fracs),
        headerX1=0.0,
    )


def digit_block(
    bbox: tuple[int, int, int, int],
    *,
    glyphs: int = 1,
    tied: bool = False,
    string: int = 2,
) -> DigitBlock:
    """按 `(left, right, top, bottom)` 造一个数字块（字形库/滑音测试用）。"""
    left, right, top, bottom = bbox
    return DigitBlock(
        x_frac=0.5, string=string, left=left, right=right, top=top, bottom=bottom,
        glyphs=glyphs, tied=tied,
    )
