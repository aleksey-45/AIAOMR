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
#: 一对连音符头的横向间距范围（格，按中心距）。上限 26 格是六兆年 m69 的跨 3 拍长连音
#: （实测约 24 格）；再长就可能是远处的装饰弧线，不认。
_TIE_MIN_GAP_DEG = 0.80
_TIE_MAX_GAP_DEG = 26.00
#: 弧线基线相对符头中心的偏移（格）：弧线端点常贴在符头上/下沿。
_TIE_BASE_OFFSETS_DEG = (0.20, 0.30, 0.40, 0.50, 0.60, 0.70)
#: 候选弧高（格）：太矮像直线，太高不像 tie。
_TIE_CURVATURE_DEG = tuple(round(0.15 + 0.05 * index, 2) for index in range(18))
#: 二次曲线采样命中率下限。
_TIE_MIN_HIT = 0.65
#: 采样点邻域半径（格）：按 deg 换算像素，避免固定 5×5 像素窗口（R-03）。
_TIE_WINDOW_DEG = 0.10
#: 曲线采样点数。
_TIE_SAMPLES = 30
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
    """二次弧线采样命中率（基线可在符头上/下沿附近取多个偏移）。"""
    height, width = dark.shape
    best = 0.0
    radius = max(1, int(round(_TIE_WINDOW_DEG * deg)))
    sign = -1.0 if side == "above" else 1.0
    for offset in _TIE_BASE_OFFSETS_DEG:
        base = y_base + sign * offset * deg
        hits = 0
        total = 0
        for step in range(_TIE_SAMPLES):
            t = (step + 0.5) / _TIE_SAMPLES
            # 两端各留 15%：符头本身和谱线擦除带都在两端，中段弧线才可判。
            if t < 0.20 or t > 0.80:
                continue
            total += 1
            x = x_start + (x_end - x_start) * t
            arc = 4.0 * t * (1.0 - t) * curvature_deg * deg
            y = base + sign * arc
            column = int(round(x))
            row = int(round(y))
            if column < 0 or row < 0 or column >= width or row >= height:
                break
            hits += int(dark[row - radius:row + radius + 1,
                            column - radius:column + radius + 1].any())
        if total:
            best = max(best, hits / total)
    return best


def find_ties_scored(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    stems: list[Stem],
    cut: float | None = None,
) -> dict[int, float]:
    """返回"连音后半"符头下标 → 弧线采样命中分 best（0..1）的映射。

    `cut` 给了就用它当二值化阈值（class-5 与其它检测器同一页 cut）；缺省沿用
    `_INK_LEVEL` 的旧口径（class-3 路径逐字节不变）。命中分只作关系边的排序分，
    不是概率；阈值仍是 `_TIE_MIN_HIT`。
    """
    if deg <= 0 or len(heads) < 2:
        return {}
    staff_lines = [float(line) for line in system.staffLines]
    if len(staff_lines) < 2:
        return {}
    dark = ink(arr) > _INK_LEVEL if cut is None else arr < cut
    # 只抹掉五线谱行上的横线（弧线穿过谱线时会被切断，采样法不受影响，但横向
    # 长直线会在低弧高时误命中，先抹掉五行最稳）。
    for line in staff_lines:
        row = int(round(line))
        dark[max(0, row - 1):row + 2, :] = False
    ordered = sorted(
        ((float(head.x), float(head.y), index) for index, head in enumerate(heads)),
        key=lambda item: item[0],
    )
    tied: dict[int, float] = {}
    dy_limit = _TIE_DY_DEG * deg
    min_gap = _TIE_MIN_GAP_DEG * deg
    max_gap = _TIE_MAX_GAP_DEG * deg
    for pos, (x1, y1, index1) in enumerate(ordered):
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
            tied[index2] = best
            break
    return tied


def find_ties(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    stems: list[Stem],
    cut: float | None = None,
) -> set[int]:
    """返回"连音后半"符头的下标集合（同一个 system 内）。

    `cut` 给了就用它当二值化阈值（class-5 与其它检测器同一页 cut）；缺省沿用
    `_INK_LEVEL` 的旧口径（class-3 路径逐字节不变）。命中分见 `find_ties_scored`。
    """
    return set(find_ties_scored(arr, system, deg, heads, stems, cut=cut))

