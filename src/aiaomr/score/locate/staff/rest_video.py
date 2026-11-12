"""视频尺度（class-5 deg≤24）休止补充判据（R-19 的视频尺度扩展）。

两类在 class-3 尺度看不见、在视频截图里成规律的问题：
1. 梁/符干把 16 分休止（两个圆点 + 斜干）连进同一连通块时，`find_rests` 的连通域分类
   拿不到它；本模块用"3×3 腐蚀后仍存活的两个小圆点"补检（固定形状，不猜位置）。
2. 四分休止在视频尺度会被临时记号 ♮（窄、矮、填充高）误配；`_classify` 用本模块的
   几何门槛复核。class-3 不进入本模块。
"""

from __future__ import annotations

import cv2
import numpy as np

from .rest_types import RestMark
from .shapes import frame

#: 视频尺度门控：class-5 视频截图 deg≈13-17；class-3 deg≈35.5 不进入。
REST_VIDEO_DEG_MAX = 24.0
#: 视频尺度第八休止字形带：高度/宽度/填充（干净导出版实测 h≈1.56-1.69、w≈1.02-1.22、
#: fill≈0.38-0.46）。高度下限 1.50 把同尺寸的旗/梁碎片（h≈1.36-1.49）挡在外面。
REST_VIDEO_EIGHTH_H_DEG = (1.50, 1.75)
REST_VIDEO_EIGHTH_W_DEG = (0.95, 1.30)
REST_VIDEO_EIGHTH_FILL = (0.36, 0.50)
#: 视频尺度 16 分休止圆点：3×3 腐蚀后仍存活的小圆块（面积 px²、边长 px 带）。
REST_BULB_AREA_PX = (6, 140)
REST_BULB_SIZE_PX = (4, 16)
#: 两个圆点中心纵向距离（格）与横向偏移上限（格）。
REST_BULB_GAP_DY_DEG = (0.8, 1.9)
REST_BULB_GAP_DX_DEG = 0.6
#: 圆点下方 1.1 格窗口内的"斜干"墨量下限（px）与 16 分休止 bbox 尺寸带（格）。
REST_BULB_STEM_INK_MIN = 35
REST_BULB_W_DEG = (1.1, 1.9)
REST_BULB_H_DEG = (2.2, 3.1)
#: 视频尺度四分休止形状门槛：比 ♮ 高、不太窄、填充不高（♮ 实测 h≈2.7 格、fill≈0.4）。
REST_VIDEO_QUARTER_H_DEG = 3.1
REST_VIDEO_QUARTER_W_DEG = 0.95
REST_VIDEO_QUARTER_FILL_MAX = 0.36
#: 视频尺度 S 形四分休止（干净导出谱面）：尺寸落在 16 分休止带内，但右缘近竖直（|slope|≤0.12）
#: 且曲率高（残差 ≥0.14 格）；16 分休止的斜干右缘 |slope|≈0.25。
REST_VIDEO_S_DEG = (2.85, 3.20)
REST_VIDEO_S_W_DEG = (1.00, 1.30)
REST_VIDEO_S_FILL = (0.33, 0.43)
REST_VIDEO_S_SLOPE_MAX = 0.12
REST_VIDEO_S_RESID_MIN = 0.14


def right_edge_fit(glyph, deg: float) -> tuple[float, float] | None:
    """字形右缘逐行直线拟合 (斜率, 残差/格)；行数不足返回 None。"""
    top, bottom = int(np.floor(glyph.top)), int(np.ceil(glyph.bottom))
    left = int(np.floor(glyph.x0))
    rows: list[int] = []
    edges: list[float] = []
    for row in range(top, bottom + 1):
        row_xs = glyph.xs[glyph.ys == row]
        if len(row_xs):
            rows.append(row)
            edges.append(float(row_xs.max()) - left)
    if len(rows) < 5:
        return None
    ys = np.asarray(rows, dtype=np.float64)
    edge = np.asarray(edges)
    coeff = np.polyfit(ys, edge, 1)
    residual = float(np.sqrt(np.mean((edge - np.polyval(coeff, ys)) ** 2)) / deg)
    return float(coeff[0]), residual


def video_s_quarter_rest(glyph, deg: float) -> bool:
    """视频尺度 S 形四分休止：尺寸近 16 分休止带，但右缘近竖直且曲率高（不是直斜干）。"""
    geometry = frame(glyph)
    if not (REST_VIDEO_S_DEG[0] * deg <= geometry.height <= REST_VIDEO_S_DEG[1] * deg
            and REST_VIDEO_S_W_DEG[0] * deg <= geometry.width <= REST_VIDEO_S_W_DEG[1] * deg
            and REST_VIDEO_S_FILL[0] <= geometry.fill <= REST_VIDEO_S_FILL[1]):
        return False
    fit = right_edge_fit(glyph, deg)
    if fit is None:
        return False
    slope, residual = fit
    return abs(slope) <= REST_VIDEO_S_SLOPE_MAX and residual >= REST_VIDEO_S_RESID_MIN


def video_quarter_rest(glyph, deg: float) -> bool:
    """视频尺度四分休止复核：高度/宽度/填充三门槛（♮ 不满足），或 S 形签名（干净导出谱面）。"""
    geometry = frame(glyph)
    if (geometry.height >= REST_VIDEO_QUARTER_H_DEG * deg
            and geometry.width >= REST_VIDEO_QUARTER_W_DEG * deg
            and geometry.fill <= REST_VIDEO_QUARTER_FILL_MAX):
        return True
    return video_s_quarter_rest(glyph, deg)


def video_eighth_rest(width_px: float, height_px: float, fill: float, deg: float) -> bool:
    """视频尺度第八休止字形带：钩数判不出（左凸就差 1 px）时按尺寸/填充回收。"""
    return (REST_VIDEO_EIGHTH_H_DEG[0] * deg <= height_px <= REST_VIDEO_EIGHTH_H_DEG[1] * deg
            and REST_VIDEO_EIGHTH_W_DEG[0] * deg <= width_px <= REST_VIDEO_EIGHTH_W_DEG[1] * deg
            and REST_VIDEO_EIGHTH_FILL[0] <= fill <= REST_VIDEO_EIGHTH_FILL[1])


def _blobs(mask: np.ndarray, y0: int, x0: int) -> list[dict]:
    """腐蚀后的小连通块（band 坐标）：bbox、面积、中心。"""
    eroded = cv2.erode(mask, np.ones((3, 3), np.uint8))
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(
        eroded, connectivity=8)
    blobs = []
    for index in range(1, count):
        left = int(stats[index, cv2.CC_STAT_LEFT]) + x0
        top = int(stats[index, cv2.CC_STAT_TOP]) + y0
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        area = int(stats[index, cv2.CC_STAT_AREA])
        blobs.append({"x0": left, "y0": top, "w": width, "h": height, "area": area,
                      "cx": centroids[index][0] + x0, "cy": centroids[index][1] + y0})
    return blobs


def marks_overlap(mark: RestMark, other: RestMark) -> bool:
    return not (mark.x + mark.width < other.x or other.x + other.width < mark.x
                or mark.y + mark.height < other.y or other.y + other.height < mark.y)


def video_sixteenth_rests(
    dark: np.ndarray, mask: np.ndarray, y0: int, x0: int,
    lines: list[float], deg: float,
) -> list[RestMark]:
    """按"两个圆点 + 斜干"补检视频尺度 16 分休止；返回 `hook`/hooks=2 的 RestMark。"""
    blobs = [blob for blob in _blobs(mask, y0, x0)
             if REST_BULB_AREA_PX[0] <= blob["area"] <= REST_BULB_AREA_PX[1]
             and REST_BULB_SIZE_PX[0] <= blob["w"] <= REST_BULB_SIZE_PX[1]
             and 3 <= blob["h"] <= REST_BULB_SIZE_PX[1]]
    marks: list[RestMark] = []
    for index, first in enumerate(blobs):
        for second in blobs[index + 1:]:
            upper, lower = (first, second) if first["cy"] < second["cy"] else (second, first)
            if not (REST_BULB_GAP_DY_DEG[0] * deg <= lower["cy"] - upper["cy"]
                    <= REST_BULB_GAP_DY_DEG[1] * deg):
                continue
            if abs(lower["cx"] - upper["cx"]) > REST_BULB_GAP_DX_DEG * deg:
                continue
            if upper["h"] < 5 or lower["h"] < 5:
                continue
            if not (lines[0] <= upper["y0"]
                    and lower["y0"] + lower["h"] <= lines[-1] + 1):
                continue
            left = int(min(upper["x0"], lower["x0"]) - round(0.2 * deg))
            right = int(max(upper["x0"] + upper["w"], lower["x0"] + lower["w"])
                        + round(0.2 * deg))
            top = int(upper["y0"] - round(0.1 * deg))
            bottom = int(lower["y0"] + lower["h"] + round(1.1 * deg))
            stem_top = int(lower["y0"] + lower["h"])
            stem_bottom = int(lower["y0"] + lower["h"] + 1.1 * deg)
            if int(dark[stem_top:stem_bottom, left:right].sum()) < REST_BULB_STEM_INK_MIN:
                continue
            if not (REST_BULB_W_DEG[0] * deg <= right - left <= REST_BULB_W_DEG[1] * deg
                    and REST_BULB_H_DEG[0] * deg <= bottom - top <= REST_BULB_H_DEG[1] * deg):
                continue
            candidate = RestMark(x=float(left), y=float(top), width=float(right - left),
                                 height=float(bottom - top), kind="hook", hooks=2)
            if not any(marks_overlap(candidate, mark) for mark in marks):
                marks.append(candidate)
    return marks
