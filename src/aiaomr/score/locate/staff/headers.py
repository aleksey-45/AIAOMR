"""谱号区右界（headerX1）：谱号 + 调号 + 首系统拍号 的字形串右缘（R-04 / R-12）。

`headerX1` 同时被三处消费：`find_noteheads`/`find_rests`/`find_stems` 的搜索带左界、`measure/crop_plan.py` 的参考条裁片、`measure/structure.py` 的页裁片行首。所以它必须是
**整组** header 字形的右缘：取系统边线的旧公式在 gallery 上取到的是起始竖线，谱号上半会被
实心符头模板命中，每个系统第一小节多 1 个假符头。做法：在第一个真实小节盒左端开一个
x 窗口，抹掉已知谱线行后按连通域拿墨块，从离系统边线 ≤2.0 格的字形开始，与下一个墨块水平
间隙 ≤1.1 格就继续并入，右缘再加 0.4 格 pad；找不到墨块返回 `None`，由 `page.py` 回退旧公式。
"""

from __future__ import annotations

import cv2
import numpy as np

from ....kernel.contracts import System
from .. import preprocess

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# y 带：五线谱首末线上下各 0.5 格（只取谱线带内，挡掉谱表上方的印刷小节号/文字）。
_HEADER_BAND_PAD_DEG = 0.5
# x 窗口：从第一个真实小节盒左端起最多找 10.5 格（真图谱号区实测 6.7–9.4 格）。
_HEADER_MAX_DEG = 10.5
# 第一个字形离系统边线的最大间隙：谱号与系统起始竖线之间有空隙（真图约 0.4–1.2 格）。
_HEADER_START_GAP_DEG = 2.0
# 同一组 header 字形内部的水平间隙 ≤1.1 格（谱号↔调号↔拍号）；串右缘再加 0.4 格 pad 盖住描边。
_HEADER_JOIN_GAP_DEG = 1.1
_HEADER_END_PAD_DEG = 0.4
# 墨块面积下限：deg=35.5 时约 25 px²（挡住谱线行抹除后留下的 1–2 px 碎屑）。
_HEADER_MIN_AREA_DEG2 = 0.02
# 抹谱线行时每侧多抹的行数（谱线本身 1–3 px 厚）。
_HEADER_LINE_ROW_PAD_PX = 1


def _band(
    system: System, deg: float, shape: tuple[int, int]
) -> tuple[int, int, int, int] | None:
    """header 字形检测窗口 `(y0, y1, x0, x1)`：第一个真实盒左端起 10.5 格、谱线上下各 0.5 格。"""
    lines = [float(line) for line in system.staffLines]
    if len(lines) < 2 or deg <= 0 or not system.measures:
        return None
    height, width = shape
    left = float(system.measures[0].x0)
    x0 = max(0, int(np.floor(left)))
    x1 = min(width, int(np.ceil(left + _HEADER_MAX_DEG * deg)))
    y0 = max(0, int(np.floor(lines[0] - _HEADER_BAND_PAD_DEG * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + _HEADER_BAND_PAD_DEG * deg)) + 1)
    if x1 <= x0 or y1 <= y0:
        return None
    return y0, y1, x0, x1


def _glyph_blocks(
    arr: np.ndarray,
    system: System,
    deg: float,
    band: tuple[int, int, int, int],
    *,
    cut: float | None = None,
) -> list[tuple[float, float]]:
    """窗口里的墨块 `(x0, x1)`：抹掉已知谱线行后取连通域，按 x 升序。

    `cut` 是给了就复用的行分割阈值（定位层每页只算一次）；缺省时按旧逻辑自己算。"""
    y0, y1, x0, x1 = band
    if cut is None:
        cut = preprocess.adaptive_cut(arr)
    mask = (arr[y0:y1, x0:x1] < cut).copy()
    for line in system.staffLines:
        center = int(round(float(line)))
        for row in range(
            center - _HEADER_LINE_ROW_PAD_PX, center + _HEADER_LINE_ROW_PAD_PX + 1
        ):
            index = row - y0
            if 0 <= index < mask.shape[0]:
                mask[index, :] = False
    count, labels = cv2.connectedComponents(mask.astype(np.uint8), connectivity=8)
    min_area = _HEADER_MIN_AREA_DEG2 * deg * deg
    blocks: list[tuple[float, float]] = []
    for index in range(1, count):
        _ys, xs = np.nonzero(labels == index)
        if len(xs) < min_area:
            continue
        blocks.append((float(xs.min()) + x0, float(xs.max()) + x0))
    blocks.sort()
    return blocks


def find_header_x1(
    arr: np.ndarray,
    system: System,
    deg: float,
    *,
    cut: float | None = None,
) -> float | None:
    """谱号区右界（图像坐标）；找不到 header 字形时返回 `None`（调用方回退旧公式）。

    `arr` 是灰度图，`system.measures[0]` 必须是第一个**真实**小节盒（`find_bars` 按
    R-04 去掉系统左框装饰后就是）。`cut` 是给了就透传的行分割阈值（定位层每页只算一次）；
    缺省时按旧逻辑自己算。返回的是整组 header 字形（谱号 + 调号 + 首系统拍号）
    右缘 + 0.4 格 pad，保证不越过第一个内容字形（被窗口右缘截断的块不算完整字形）。
    """
    band = _band(system, deg, arr.shape)
    if band is None:
        return None
    _y0, _y1, _x0, _x1 = band
    window_left = float(system.measures[0].x0)
    # 被窗口右缘截断的块右缘不可信：那是窗口后的内容字形（Клетка m7/m19 反复记号后的
    # 首符头曾被当成 header 串右缘）。header 字形串只由完整落在窗口里的块组成。
    blocks = [
        block for block in _glyph_blocks(arr, system, deg, band, cut=cut)
        if block[1] < _x1 - 1
    ]
    if not blocks:
        return None
    start = next(
        (block for block in blocks
         if block[0] - window_left <= _HEADER_START_GAP_DEG * deg),
        None,
    )
    if start is None:
        return None
    right = start[1]
    for block in blocks:
        if block[0] <= right:
            # 同一字形被谱线切成多块（垂直叠放/水平相接）：并进当前串。
            right = max(right, block[1])
            continue
        if block[0] - right <= _HEADER_JOIN_GAP_DEG * deg:
            right = max(right, block[1])
            continue
        break
    return float(right + _HEADER_END_PAD_DEG * deg)
