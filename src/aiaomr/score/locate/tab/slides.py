"""数字周围的斜线检测：滑入 / 滑出（规格 §2.1、§2.4 R-11）。

这一步在**数字块确定之后**跑：先有 `DigitBlock`，再看每个数字左右有没有一条斜的
短直线（TAB 上的滑音记号）。判据只用几何：角度 20°–75°、长度 ≥0.5 弦距、贴某个
数字块（水平间隙 ≤1.2 弦距）；斜线主体落在数字块内部的是数字笔画，不算滑音。
方向 `up` / `down` 是"斜线朝数字方向抬升/下降"，`side` 是它相对数字在左还是在右；
怎么解释成"滑入"还是"滑出"由调用方按谱面语义决定。本模块纯几何、无模型、无 IO。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from .digit_scan import DigitBlock, ink_mask

# 斜线角度范围（度）：太小是弦线，太大是小节线/符干。
_SLIDE_MIN_ANGLE_DEG = 20.0
_SLIDE_MAX_ANGLE_DEG = 75.0
# 斜线最小长度（弦距）与最大到数字的水平间隙（弦距）。实图滑音线常只有 0.6–0.7 弦距长。
_SLIDE_MIN_LENGTH_DEG = 0.50
_SLIDE_LINK_GAP_DEG = 1.20
# 斜线大部分落在某个数字块内部时是数字自己的笔画，不是滑音。
_SLIDE_SELF_OVERLAP = 0.50
# TAB 带上下边界：首线以上、末线以下各半个弦距（与数字扫描一致）。
_BAND_PAD_DEG = 0.50


@dataclass(frozen=True)
class SlideMark:
    """一个数字旁边的一条斜线。`block_index` 是传入 `blocks` 里的下标。"""

    block_index: int
    side: str          # "left" / "right"
    direction: str     # "up" / "down"
    left: int
    right: int
    top: int
    bottom: int
    length_deg: float


def _band_geometry(
    image: np.ndarray,
    tab_fracs: list[float],
    top_frac: float,
    bottom_frac: float,
    strip_frac: float,
) -> tuple[int, int, float, int] | None:
    """TAB 带在裁片里的范围与弦距：`(band_top, band_bottom, spacing, start_col)`。

    输入不可用（空图/弦线不足/带太窄）时返回 `None`。
    """
    if image.ndim != 2 or len(tab_fracs) < 2:
        return None
    height, width = image.shape
    span = bottom_frac - top_frac
    if height <= 2 or width <= 2 or span <= 0.05:
        return None
    line_rows = [(top_frac + frac * span) * height for frac in tab_fracs]
    spacing = float(np.median(np.diff(line_rows)))
    if spacing <= 1.0:
        return None
    band_top = max(0, int(round(line_rows[0] - _BAND_PAD_DEG * spacing)))
    band_bottom = min(height, int(round(line_rows[-1] + _BAND_PAD_DEG * spacing)) + 1)
    start_col = max(0, int(round(strip_frac * width)))
    if band_bottom - band_top < 3 or width - start_col < 3:
        return None
    return band_top, band_bottom, spacing, start_col


def _hough_segments(ink: np.ndarray, spacing: float) -> np.ndarray | None:
    """Hough 找斜线；连通域会被数字/弦线连成一片，Hough 不受影响。"""
    min_length = max(6, int(round(_SLIDE_MIN_LENGTH_DEG * spacing)))
    max_gap = max(2, int(round(0.20 * spacing)))
    return cv2.HoughLinesP(
        ink,
        1,
        np.pi / 180.0,
        threshold=max(8, int(round(0.20 * spacing))),
        minLineLength=min_length,
        maxLineGap=max_gap,
    )


def _overlap_area(rect: tuple[int, int, int, int], block: DigitBlock) -> int:
    """矩形与数字块的重叠面积（像素）。"""
    x0 = max(rect[0], block.left)
    x1 = min(rect[2], block.right)
    y0 = max(rect[1], block.top)
    y1 = min(rect[3], block.bottom)
    return max(0, x1 - x0) * max(0, y1 - y0)


def _linked_block(
    rect: tuple[int, int, int, int],
    blocks: list[DigitBlock],
    spacing: float,
) -> tuple[int, str] | None:
    """斜线挨着哪个数字块（返回块下标与左右侧）；贴不上返回 None。"""
    left, top, right, bottom = rect
    center_x = (left + right) / 2.0
    center_y = (top + bottom) / 2.0
    link_gap = _SLIDE_LINK_GAP_DEG * spacing
    best_index, best_side, best_distance = -1, "", None
    for index, block in enumerate(blocks):
        if abs(center_y - (block.top + block.bottom) / 2.0) > 1.5 * spacing:
            continue
        if block.left >= right:
            gap, side = float(block.left - right), "left"
        elif block.right <= left:
            gap, side = float(left - block.right), "right"
        else:
            gap = 0.0
            side = "right" if center_x >= (block.left + block.right) / 2.0 else "left"
        if gap <= link_gap and (best_distance is None or gap < best_distance):
            best_index, best_side, best_distance = index, side, gap
    if best_index < 0:
        return None
    return best_index, best_side


def _slide_mark(
    line: np.ndarray,
    blocks: list[DigitBlock],
    spacing: float,
    min_length: float,
    band_top: int,
    start_col: int,
) -> SlideMark | None:
    """一条 Hough 线段 → 一个 `SlideMark`；不是贴数字的斜线时返回 None。"""
    x1, y1, x2, y2 = (int(value) for value in np.asarray(line).ravel()[:4])
    if x1 > x2:
        x1, y1, x2, y2 = x2, y2, x1, y1
    dx, dy = x2 - x1, y2 - y1
    length = float(np.hypot(dx, dy))
    if length < min_length:
        return None
    angle = float(np.degrees(np.arctan2(abs(dy), abs(dx))))
    if not (_SLIDE_MIN_ANGLE_DEG <= angle <= _SLIDE_MAX_ANGLE_DEG):
        return None
    left = min(x1, x2) + start_col
    right = max(x1, x2) + start_col
    top = min(y1, y2) + band_top
    bottom = max(y1, y2) + band_top
    # 线段大部分落在某个数字块内部：那是数字自己的笔画，不是滑音。
    segment_area = max(1, (right - left) * (bottom - top))
    if any(
        _overlap_area((left, top, right, bottom), block) / segment_area > _SLIDE_SELF_OVERLAP
        for block in blocks
    ):
        return None
    linked = _linked_block((left, top, right, bottom), blocks, spacing)
    if linked is None:
        return None
    best_index, best_side = linked
    # 统一成"从左到右"看：y 变小 = 往上抬，记 up；变大 = 往下落，记 down。
    direction = "up" if y2 < y1 else "down"
    return SlideMark(
        block_index=best_index,
        side=best_side,
        direction=direction,
        left=int(left),
        right=int(right),
        top=int(top),
        bottom=int(bottom),
        length_deg=round(length / spacing, 2),
    )


def _longest_per_side(marks: list[SlideMark]) -> list[SlideMark]:
    """同一个数字的同一侧只留最长的一条（Hough 会把粗线拆成多条）。"""
    best: dict[tuple[int, str], SlideMark] = {}
    for mark in marks:
        key = (mark.block_index, mark.side)
        if key not in best or mark.length_deg > best[key].length_deg:
            best[key] = mark
    return [best[key] for key in sorted(best)]


def detect_slides(
    image: np.ndarray,
    blocks: list[DigitBlock],
    *,
    tab_fracs: list[float],
    top_frac: float,
    bottom_frac: float,
    strip_frac: float = 0.0,
) -> list[SlideMark]:
    """在数字块周围找斜线；返回按 `block_index`、`side` 排好序的 `SlideMark` 列表。"""
    image = np.asarray(image, dtype=np.float32)
    if not blocks:
        return []
    band = _band_geometry(image, tab_fracs, top_frac, bottom_frac, strip_frac)
    if band is None:
        return []
    band_top, band_bottom, spacing, start_col = band
    ink = ink_mask(image)[band_top:band_bottom, start_col:].astype(np.uint8) * 255
    segments = _hough_segments(ink, spacing)
    if segments is None:
        return []
    min_length = max(6, int(round(_SLIDE_MIN_LENGTH_DEG * spacing)))
    marks = [
        mark
        for mark in (
            _slide_mark(line, blocks, spacing, min_length, band_top, start_col)
            for line in segments
        )
        if mark is not None
    ]
    return _longest_per_side(marks)
