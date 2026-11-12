"""staff 字形检测共用的像素几何量：外接帧、主轴直线度、竖直长笔画。

rests/dots 原先各自手算 bbox/面积/填充率/宽高比，并各自实现直线拟合与符干列判定；
收拢到这里后阈值仍留在各检测器模块（spec §5.2 的登记路径不变），本模块只做与阈值无关的
纯几何量计算，不登记任何常量。
"""

from __future__ import annotations

from typing import NamedTuple

import cv2
import numpy as np

from .rest_types import Glyph


class Frame(NamedTuple):
    """字形外接帧 + 墨迹面积 + 填充率/宽高比（像素坐标，宽高含端点）。"""

    x0: float
    y0: float
    width: float
    height: float
    area: int
    fill: float
    aspect: float


class GlyphBox(NamedTuple):
    """没有像素数组时的外接帧来源（dots 的连通域统计）。"""

    x0: float
    y0: float
    width: float
    height: float
    area: int


def frame(glyph: Glyph | GlyphBox) -> Frame:
    """字形或外接框 → `Frame`；宽高按 `max - min + 1` 算，与 `Glyph` 的缓存口径一致。"""
    if isinstance(glyph, GlyphBox):
        x0, y0, width, height, area = glyph
    else:
        xs, ys = glyph.xs, glyph.ys
        x0 = float(xs.min())
        y0 = float(ys.min())
        width = float(xs.max()) - x0 + 1.0
        height = float(ys.max()) - y0 + 1.0
        area = int(xs.size)
    size = width * height
    return Frame(x0, y0, width, height, area, area / size, width / height)


def principal_axis(xs: np.ndarray, ys: np.ndarray) -> tuple[float, float, float]:
    """墨迹主轴：cv2.fitLine + 垂直距离 →（与水平夹角°, 最大垂直残差 px, bbox 对角线 px）。"""
    points = np.column_stack([xs, ys]).astype(np.float32)
    vx, vy, x0, y0 = (
        float(value) for value in cv2.fitLine(points, cv2.DIST_L2, 0, 0.01, 0.01).ravel()
    )
    angle = float(np.degrees(np.arctan2(abs(vy), abs(vx))))
    distance = np.abs((xs - x0) * (-vy) + (ys - y0) * vx)
    dx = float(xs.max()) - float(xs.min())
    dy = float(ys.max()) - float(ys.min())
    return angle, float(distance.max()), float(np.hypot(dx, dy))


def is_diagonal_stroke(
    glyph: Glyph,
    deg: float,
    *,
    angle_deg: tuple[float, float],
    max_residual_deg: float,
    min_length_deg: float,
) -> bool:
    """细直斜线判据（滑弦/连音斜标）：主轴角在带内、墨迹贴主轴、长度够；阈值由调用方给。"""
    if len(glyph.xs) < 5:
        return False
    angle, residual, length = principal_axis(glyph.xs, glyph.ys)
    if not (angle_deg[0] <= angle <= angle_deg[1]):
        return False
    return residual <= max_residual_deg * deg and length >= min_length_deg * deg


def has_vertical_stem(
    glyph: Glyph,
    deg: float,
    *,
    min_columns: int,
    column_fill: float,
    align_px: float,
    merge_gap_deg: float,
) -> bool:
    """块里有没有符干式竖直笔画：连续 ≥`min_columns` 列的行程够长、首尾几乎重合。"""
    if glyph.height <= 0:
        return False
    gap = merge_gap_deg * deg
    min_run = column_fill * glyph.height
    columns: list[tuple[float, float, float]] = []
    for column in np.unique(glyph.xs):
        rows = np.sort(glyph.ys[glyph.xs == column])
        start = previous = float(rows[0])
        longest_start, longest_end = start, previous
        longest = 0.0
        for row in rows[1:]:
            row = float(row)
            if row - previous - 1.0 <= gap:
                previous = row
            else:
                if previous - start + 1.0 > longest:
                    longest = previous - start + 1.0
                    longest_start, longest_end = start, previous
                start = previous = row
        if previous - start + 1.0 > longest:
            longest = previous - start + 1.0
            longest_start, longest_end = start, previous
        if longest >= min_run:
            columns.append((float(column), longest_start, longest_end))
    streak = 1
    for index in range(1, len(columns)):
        previous = columns[index - 1]
        current = columns[index]
        if current[0] - previous[0] > 1.0:
            streak = 1
            continue
        aligned = (
            abs(current[1] - previous[1]) <= align_px
            and abs(current[2] - previous[2]) <= align_px
        )
        streak = streak + 1 if aligned else 1
        if streak >= min_columns:
            return True
    return False
