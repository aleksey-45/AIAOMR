"""符头外接框的测量：从候选中心量宽高，排除谱线/横梁等"横线"行（R-12）。"""

from __future__ import annotations

import numpy as np

from .head_templates import (
    HEAD_MAX_HEIGHT_DEG,
    HEAD_MAX_WIDTH_DEG,
    HEAD_MIN_WIDTH_DEG,
)


def longest_run(mask: np.ndarray) -> int:
    """一行布尔掩码里最长连续 True 的长度。"""
    best = current = 0
    for value in mask:
        if value:
            current += 1
            best = max(best, current)
        else:
            current = 0
    return best


def measure_head(
    dark: np.ndarray,
    x: float,
    y: float,
    deg: float,
    max_width_deg: float = HEAD_MAX_WIDTH_DEG,
) -> tuple[float, float]:
    """量符头外接框（像素，`x`/`y` 是 `dark` 坐标）：返回 (宽, 高)，量不出来给 (0, 0)。

    横向：在符头高度窗口里，取"中心列所在的那段连续有墨迹的列"的跨度；
    纵向：在中心列带里取有墨迹行的跨度。判定"这一行是横线"的规则：该行在一个
    宽跨度的连续墨迹比符头最大宽度还长（谱线、加线、横梁、休止横条都会这样）。
    `max_width_deg` 按候选的实心/空心类别取：空心字形（whole 1.66–1.72 格）比实心宽。
    """
    height, width = dark.shape
    max_width = max_width_deg * deg
    max_height = HEAD_MAX_HEIGHT_DEG * deg
    half_w = max_width / 2.0
    half_h = max_height / 2.0
    x_lo = max(0, int(np.floor(x - half_w)))
    x_hi = min(width, int(np.ceil(x + half_w)) + 1)
    y_lo = max(0, int(np.floor(y - half_h)))
    y_hi = min(height, int(np.ceil(y + half_h)) + 1)
    if x_hi <= x_lo or y_hi <= y_lo:
        return 0.0, 0.0

    # 哪些行是"横线"：在左右各一个最大符头宽的跨度里，连续墨迹比最大符头宽还长。
    span = int(round(max_width))
    line_rows: set[int] = set()
    for row in range(y_lo, y_hi):
        lo = max(0, x_lo - span)
        hi = min(width, x_hi + span)
        if longest_run(dark[row, lo:hi]) > max_width:
            line_rows.add(row)

    # 横向：只看符头高度的窗口，列上有墨迹就算；取中心列所在的连续列段。
    centre_col = min(max(int(round(x)), x_lo), x_hi - 1)
    columns = np.zeros(x_hi - x_lo, dtype=bool)
    for column in range(x_lo, x_hi):
        for row in range(y_lo, y_hi):
            if row not in line_rows and dark[row, column]:
                columns[column - x_lo] = True
                break
    if not columns[centre_col - x_lo]:
        head_width = 0.0
    else:
        index = centre_col - x_lo
        left = right = index
        while left > 0 and columns[left - 1]:
            left -= 1
        while right + 1 < len(columns) and columns[right + 1]:
            right += 1
        head_width = float(right - left + 1)

    # 纵向：只看中心窄列带（避开符干），有墨迹的行都算；取首末行的跨度。
    centre_half = HEAD_MIN_WIDTH_DEG * deg / 2.0
    col_lo = max(0, int(np.floor(x - centre_half)))
    col_hi = min(width, int(np.ceil(x + centre_half)) + 1)
    ink_rows = [
        row
        for row in range(y_lo, y_hi)
        if row not in line_rows and bool(dark[row, col_lo:col_hi].any())
    ]
    head_height = float(ink_rows[-1] - ink_rows[0] + 1) if ink_rows else 0.0
    return head_width, head_height
