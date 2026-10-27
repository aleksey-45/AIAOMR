"""连音线（tie）：相邻同音高符头之间的弧线（规格 R-21 / RD-16）。

只认几何：一对符头 (a) 纵向同高（|dy| ≤ 0.30 格）、(b) 横向相邻（0.8–6 格）、
(c) 两符头上方或下方有一条**弯曲**的细弧线横向跨过间隔。用二次曲线采样判弯曲
（直线谱线/横梁采样不中），不依赖连通域（弧线会被谱线切断）。返回"后一个符头是
连音后半"的集合；TAB 上这种音通常不印数字，由调用方按连音语义处理。
"""

from __future__ import annotations

import numpy as np

from ....kernel.contracts import System
from .heads import NoteHead
from .raster import ink
from .stems import Stem

#: 同音高判定：两符头中心 y 差上限（格）。
_TIE_DY_DEG = 0.30
#: 一对连音符头的横向间距范围（格，按中心距）。
_TIE_MIN_GAP_DEG = 0.80
_TIE_MAX_GAP_DEG = 12.00
#: 弧线搜索带：符头中心上方/下方 0.30–2.00 格。
_TIE_SIDE_MIN_DEG = 0.30
_TIE_SIDE_MAX_DEG = 2.00
#: 候选弧高（格）：太矮像直线，太高不像 tie。
_TIE_CURVATURE_DEG = (0.20, 0.35, 0.50, 0.70, 0.95)
#: 二次曲线采样命中率下限（曲线中心 ±1 px 内有墨算命中）。
_TIE_MIN_HIT = 0.72
#: 曲线采样点数。
_TIE_SAMPLES = 24
#: 二值化墨迹阈值（0=白，1=黑）。
_INK_LEVEL = 0.5


def _stem_direction(stems: list[Stem], head_index: int) -> str | None:
    for stem in stems:
        if head_index in stem.head_indices:
            return stem.direction
    return None


def _curve_hit(
    dark: np.ndarray,
    x_start: float,
    x_end: float,
    y_base: float,
    side: str,
    curvature_deg: float,
    deg: float,
) -> float:
    """二次弧线采样命中率；点落在符头中心带之外才算（避免端点被符头自身撑满）。"""
    height, width = dark.shape
    hits = 0
    for step in range(_TIE_SAMPLES):
        t = (step + 0.5) / _TIE_SAMPLES
        x = x_start + (x_end - x_start) * t
        arc = 4.0 * t * (1.0 - t) * curvature_deg * deg
        y = y_base - arc if side == "above" else y_base + arc
        column = int(round(x))
        row = int(round(y))
        if column < 0 or row < 0 or column >= width or row >= height:
            return 0.0
        hits += int(dark[row - 1:row + 2, column - 1:column + 2].any())
    return hits / _TIE_SAMPLES


def find_ties(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    stems: list[Stem],
) -> set[int]:
    """返回"连音后半"符头的下标集合（同一个 system 内）。"""
    if deg <= 0 or len(heads) < 2:
        return set()
    staff_lines = [float(line) for line in system.staffLines]
    if len(staff_lines) < 2:
        return set()
    dark = ink(arr) > _INK_LEVEL
    # 只抹掉五线谱行上的横线（弧线穿过谱线时会被切断，采样法不受影响，但横向
    # 长直线会在低弧高时误命中，先抹掉五行最稳）。
    for line in staff_lines:
        row = int(round(line))
        dark[max(0, row - 1):row + 2, :] = False
    ordered = sorted(
        ((float(head.x), float(head.y), index) for index, head in enumerate(heads)),
        key=lambda item: item[0],
    )
    tied: set[int] = set()
    dy_limit = _TIE_DY_DEG * deg
    min_gap = _TIE_MIN_GAP_DEG * deg
    max_gap = _TIE_MAX_GAP_DEG * deg
    side_min = _TIE_SIDE_MIN_DEG * deg
    side_max = _TIE_SIDE_MAX_DEG * deg
    for pos in range(len(ordered)):
        x1, y1, index1 = ordered[pos]
        if index1 in tied:
            continue
        for later in range(pos + 1, len(ordered)):
            x2, y2, index2 = ordered[later]
            gap = x2 - x1
            if gap > max_gap:
                break
            if abs(y2 - y1) > dy_limit:
                continue
            if gap < min_gap or index2 in tied:
                continue
            # 弧线画在符干反侧：干朝下 → 弧在上方；干朝上 → 弧在下方。
            directions = {_stem_direction(stems, index1), _stem_direction(stems, index2)}
            sides = ["above", "below"]
            if directions == {"down"}:
                sides = ["above"]
            elif directions == {"up"}:
                sides = ["below"]
            best = 0.0
            for side in sides:
                for curvature in _TIE_CURVATURE_DEG:
                    score = _curve_hit(dark, x1, x2, y1, side, curvature, deg)
                    if score > best:
                        best = score
            if best < _TIE_MIN_HIT:
                continue
            tied.add(index2)
            break
    return tied

