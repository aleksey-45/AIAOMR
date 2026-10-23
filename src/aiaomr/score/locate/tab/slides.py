"""数字周围的斜线检测：滑入 / 滑出（规格 §2.1、§2.4）。

这一步在**数字块确定之后**跑：先有 `DigitBlock`，再看每个数字左右有没有一条斜的
短直线（TAB 上的滑音记号）。判据只用几何：

- 斜线角度在 20°–75°（水平弦线、竖直小节线都不算）；
- 长度至少 0.8 个弦距（数字自身的笔画太短，会被长度门槛挡掉）；
- 斜线要贴着某个数字块：水平间隙 ≤ 1.2 个弦距，纵向落在数字块附近。

方向 `up` / `down` 是"斜线朝数字方向抬升/下降"；`side` 是它相对数字在左还是在右。
怎么解释成"滑入"还是"滑出"由调用方按谱面语义决定。

本模块纯几何、无模型、无 IO；不抹任何墨迹。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from .digits import DigitBlock, ink_mask

# 斜线角度范围（度）：太小是弦线，太大是小节线/符干。
_SLIDE_MIN_ANGLE_DEG = 20.0
_SLIDE_MAX_ANGLE_DEG = 75.0
# 斜线最小长度（弦距）与最大到数字的水平间隙（弦距）。实图上的滑音线常常只有一个弦距
# 的六成长（0.6–0.7），所以门槛不能按"整格"卡。
_SLIDE_MIN_LENGTH_DEG = 0.50
_SLIDE_LINK_GAP_DEG = 1.20
# 斜线落在某个数字块内部时是数字自己的笔画，不是滑音。
_SLIDE_SELF_OVERLAP = 0.50
# TAB 带的上下边界：首线以上、末线以下各半个弦距（与数字扫描一致）。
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


def _overlap_area(rect: tuple[int, int, int, int], block: DigitBlock) -> int:
    """矩形与数字块的重叠面积（像素）。"""
    x0 = max(rect[0], block.left)
    x1 = min(rect[2], block.right)
    y0 = max(rect[1], block.top)
    y1 = min(rect[3], block.bottom)
    return max(0, x1 - x0) * max(0, y1 - y0)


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
    if image.ndim != 2 or not blocks or len(tab_fracs) < 2:
        return []
    height, width = image.shape
    span = bottom_frac - top_frac
    if height <= 2 or width <= 2 or span <= 0.05:
        return []

    line_rows = [(top_frac + frac * span) * height for frac in tab_fracs]
    spacing = float(np.median(np.diff(line_rows)))
    if spacing <= 1.0:
        return []
    band_top = max(0, int(round(line_rows[0] - _BAND_PAD_DEG * spacing)))
    band_bottom = min(height, int(round(line_rows[-1] + _BAND_PAD_DEG * spacing)) + 1)
    start_col = max(0, int(round(strip_frac * width)))
    if band_bottom - band_top < 3 or width - start_col < 3:
        return []

    # 只做一次 Hough 变换：斜线可能和数字/弦线相交，连通域会被连成一片，Hough 不受影响。
    ink = ink_mask(image)[band_top:band_bottom, start_col:].astype(np.uint8) * 255
    min_length = max(6, int(round(_SLIDE_MIN_LENGTH_DEG * spacing)))
    max_gap = max(2, int(round(0.20 * spacing)))
    segments = cv2.HoughLinesP(
        ink,
        1,
        np.pi / 180.0,
        threshold=max(8, int(round(0.20 * spacing))),
        minLineLength=min_length,
        maxLineGap=max_gap,
    )
    if segments is None:
        return []

    marks: list[SlideMark] = []
    for line in segments:
        x1, y1, x2, y2 = (int(value) for value in np.asarray(line).ravel()[:4])
        if x1 > x2:
            x1, y1, x2, y2 = x2, y2, x1, y1
        dx, dy = x2 - x1, y2 - y1
        length = float(np.hypot(dx, dy))
        if length < min_length:
            continue
        angle = float(np.degrees(np.arctan2(abs(dy), abs(dx))))
        if not (_SLIDE_MIN_ANGLE_DEG <= angle <= _SLIDE_MAX_ANGLE_DEG):
            continue
        left = min(x1, x2) + start_col
        right = max(x1, x2) + start_col
        top = min(y1, y2) + band_top
        bottom = max(y1, y2) + band_top
        center_x = (left + right) / 2.0
        center_y = (top + bottom) / 2.0
        link_gap = _SLIDE_LINK_GAP_DEG * spacing
        # 线段大部分落在某个数字块内部：那是数字自己的笔画，不是滑音。
        segment_area = max(1, (right - left) * (bottom - top))
        inside_block = any(
            _overlap_area((left, top, right, bottom), block) / segment_area > _SLIDE_SELF_OVERLAP
            for block in blocks
        )
        if inside_block:
            continue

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
            continue

        block = blocks[best_index]
        # 统一成"从左到右"看：y 变小 = 往上抬，记 up；变大 = 往下落，记 down。
        direction = "up" if y2 < y1 else "down"
        marks.append(
            SlideMark(
                block_index=best_index,
                side=best_side,
                direction=direction,
                left=int(left),
                right=int(right),
                top=int(top),
                bottom=int(bottom),
                length_deg=round(length / spacing, 2),
            )
        )

    # 同一个数字的同一侧只留最长的一条（Hough 会把粗线拆成多条）。
    best: dict[tuple[int, str], SlideMark] = {}
    for mark in marks:
        key = (mark.block_index, mark.side)
        if key not in best or mark.length_deg > best[key].length_deg:
            best[key] = mark
    return [best[key] for key in sorted(best)]
