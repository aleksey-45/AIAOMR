"""横梁的几何层：固定常量、`Beam`/`Segment` 数据模型与碎段合并判据（R-16）。"""

from __future__ import annotations

from bisect import bisect_left, bisect_right
from dataclasses import dataclass, field

import numpy as np

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 候选宽度下限（格）；符干间距带 0.8-12 格（R-16）。
BEAM_GAP_DEG = (0.8, 12.0)
# 行间隙（格）（R-16）。
BEAM_ROW_GAP_DEG = 0.12
# 梁厚带 = 中位符干厚 × 倍数：本页两种梁厚 0.5 格（≈3.8×）与 0.34 格（≈2.4×）；1.6× 来自按行覆盖率数层的低估。
BEAM_THICKNESS_RATIO = (2.0, 4.5)
BEAM_EXPECTED_THICKNESS_RATIO = 3.5
# 线方程归属符干：横向容差 0.30 格、纵向梁带 2.0 格（3 层叠梁的第三层实测离自由端 1.7 格，1.2 接不上）。
BEAM_ATTACH_TOL_DEG = 0.30
BEAM_BAND_DEG = 2.0
# 最多 3 层（R-16）。
BEAM_MAX_LAYERS = 3
# 去符干：横向段 ≤ 符干厚 + 0.12 格 的当作符干/细笔画抹掉（R-16）。
BEAM_STEM_ERASE_DEG = 0.12
# 平滑核 3×3（结构核，不是阈值）。**不做闭运算**：本页梁厚 0.5 格、叠层间隙 0.25 格，
# 3×3 圆盘闭运算就会把上下两层梁粘成一条 16 px 的厚块，层数直接判错；被谱线切断的
# 上下两半由 `merge_similar` 按"中心线相距 ≤一个梁厚"拼回。
BEAM_SMOOTH_KERNEL_PX = 3
# 同层碎段合并：间隙（格）与 x 重叠下限（R-16）。
BEAM_MERGE_GAP_DEG = 0.40
BEAM_MERGE_OVERLAP = 0.50
# 同一层守卫容差 = 该比例 × 期望梁厚（task-13 标定：同层差 0.52–0.54 个、真叠层 1.3–1.9 个）。
BEAM_SAME_LAYER_RATIO = 0.6
# 白缝证据：恰好 N 条黑带的列占比 ≥ 该比例，才承认 N 层（R-16 白缝判据）。
BEAM_WHITE_SUPPORT = 0.30
# 单层兜底的宽/厚比下限：厚度超梁厚带上限的候选还要横向够长，紧凑弯钩（符尾）不是梁。
BEAM_MIN_ASPECT_RATIO = 2.0
#: R-16 补充（N2）：短第二梁回收；值来自打上花火页 1 display m10/m12（短梁 36×18 px、宽/厚 1.91、白缝 9 px≈0.25 格）。
BEAM_HOOK_MIN_ASPECT_RATIO = 1.50
BEAM_HOOK_MAX_WIDTH_DEG = 1.25
#: 低 deg（视频 deg≈17）时 1.25 格只剩 21 px，短梁实测 22 px 会被误杀；用厚度倍数兜底（class-3 的 44.4 px 上限不受影响）。
BEAM_HOOK_MAX_WIDTH_RATIO = 2.2
BEAM_HOOK_MAX_ROW_GAP_DEG = 0.30
#: 视频尺度（deg≤24）：行间 0.30 格只剩 5 px（实测白缝 13 px）、第二道梁仅 3 px 厚 → 低 deg 像素下限；class-3 不走。
BEAM_HOOK_VIDEO_DEG_MAX = 24.0
BEAM_HOOK_VIDEO_GAP_MIN_PX = 14.0
BEAM_HOOK_VIDEO_MIN_THICKNESS_PX = 2.5
#: 视频尺度 deg≤24（与 BEAM_HOOK_VIDEO_DEG_MAX 同域）才把"少带列"并回已有层；class-3 不走。
BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX = 24.0
# 平行带判据：上/下沿最小二乘斜率差 ≤ 该值才是梁（真梁实测 ≤0.05，线切碎段 ≤0.17；符尾弯钩 0.44-0.94）。
BEAM_EDGE_SLOPE_TOL = 0.30
# 只接 1 根符干的候选再卡斜率：真梁连 ≥2 根干；单根干上的斜笔画 0.50 以上是符尾
#（ND p1 符尾实测 0.57-1.20；ND m79 被谱线切碎的真梁片段斜率 0.42，要保留）。
BEAM_SINGLE_SLOPE_MAX = 0.50


@dataclass(frozen=True)
class Beam:
    """一条梁线：x 范围、上下沿、层号（1 = 最靠近符干自由端）、覆盖到的符干下标。

    `stems` 是这条梁线覆盖的**全部**符干（升序），长梁不会按相邻对重复计数；
    beam hook（只接一端的短段）只有 1 个下标。
    """

    x0: float
    x1: float
    top: float
    bottom: float
    layer: int
    stems: tuple[int, ...]


@dataclass
class Segment:
    """候选梁线的一段（裁片坐标）：像素集合 + 上沿斜率。

    bbox 在构造时算一次：`merge_similar` 的贪心比较每对都要用，旧属性每次重跑 min/max。
    """

    ys: np.ndarray
    xs: np.ndarray
    slope: float
    x0: float = field(init=False)
    x1: float = field(init=False)
    top: float = field(init=False)
    bottom: float = field(init=False)
    width: float = field(init=False)

    def __post_init__(self) -> None:
        self.x0 = float(self.xs.min())
        self.x1 = float(self.xs.max())
        self.top = float(self.ys.min())
        self.bottom = float(self.ys.max())
        self.width = self.x1 - self.x0 + 1


def _column_order(xs: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """按列号升序的像素顺序与每列起点（列内保持原像素顺序，保证均值可复现）。"""
    order = np.argsort(xs, kind="stable")
    sorted_xs = xs[order]
    if sorted_xs.size == 0:
        return order, np.empty(0, dtype=np.intp)
    starts = np.concatenate(([0], np.flatnonzero(np.diff(sorted_xs) != 0) + 1))
    return order, starts


def segment_slope(ys: np.ndarray, xs: np.ndarray) -> float:
    """候选段上沿的斜率：每列最上行做最小二乘（一次排序 + reduceat 取每列上沿）。"""
    order, starts = _column_order(xs)
    if starts.size < 2:
        return 0.0
    tops = np.minimum.reduceat(ys[order], starts).astype(np.float64)
    columns = xs[order][starts].astype(np.float64)
    return float(np.polyfit(columns, tops, 1)[0])


def center_line(segment: Segment) -> tuple[float, float]:
    """段中心线 y = a·x + b：每列中心做最小二乘（一次排序 + reduceat 取每列中心）。"""
    order, starts = _column_order(segment.xs)
    sorted_ys = segment.ys[order]
    sums = np.add.reduceat(sorted_ys, starts)
    counts = np.diff(np.append(starts, sorted_ys.size))
    columns = segment.xs[order][starts].astype(np.float64)
    a, b = np.polyfit(columns, sums / counts, 1)
    return float(a), float(b)


def overlap_reference(first: Segment, second: Segment) -> tuple[np.ndarray, np.ndarray]:
    """两段在共同 x 范围内的"每列中心高度"。

    先各自按列中心拟一条线再取中间 x，避免短段斜率噪声。
    """
    lo = max(first.x0, second.x0)
    hi = min(first.x1, second.x1)
    columns = np.arange(int(np.ceil(lo)), int(np.floor(hi)) + 1, dtype=np.float64)
    first_line = center_line(first)
    second_line = center_line(second)
    return (
        first_line[0] * columns + first_line[1],
        second_line[0] * columns + second_line[1],
    )


def _first_mergeable(
    segments: list[Segment], deg: float, expected_thickness: float, max_thickness: float
) -> tuple[int, int] | None:
    """按原贪心口径（i 升序、j 升序）找第一对可合并碎段；x 相距超过缺口上限的直接剪掉。"""
    count = len(segments)
    if count < 2:
        return None
    reach = BEAM_MERGE_GAP_DEG * deg + 1.0
    by_x0 = sorted(range(count), key=lambda index: segments[index].x0)
    x0_sorted = [segments[index].x0 for index in by_x0]
    by_x1 = sorted(range(count), key=lambda index: segments[index].x1)
    x1_sorted = [segments[index].x1 for index in by_x1]
    for i in range(count):
        first = segments[i]
        candidates = set(by_x0[:bisect_right(x0_sorted, first.x1 + reach)])
        candidates &= set(by_x1[bisect_left(x1_sorted, first.x0 - reach):])
        for j in sorted(candidates):
            if j <= i:
                continue
            if collinear(first, segments[j], deg, expected_thickness, max_thickness):
                return i, j
    return None


def merge_similar(
    segments: list[Segment], deg: float, expected_thickness: float, max_thickness: float
) -> list[Segment]:
    """合并同一条梁线被谱线/符干切断的碎段：x 重叠（或缺口 ≤`BEAM_MERGE_GAP_DEG`）、
    每列中心高度差 ≤一个期望梁厚、且合起来的像素厚度不超过单层梁厚上限（叠层不许粘成一块）。
    """
    merged = list(segments)
    while True:
        pair = _first_mergeable(merged, deg, expected_thickness, max_thickness)
        if pair is None:
            return merged
        i, j = pair
        merged[i] = concat(merged[i], merged[j])
        merged.pop(j)


def collinear(
    first: Segment,
    second: Segment,
    deg: float,
    expected_thickness: float,
    max_thickness: float,
) -> bool:
    """两段是否属于同一条梁线：x 重叠/小缺口 + 每列中心高度接近 + **合起来仍是一层厚度**。

    最后一条是关键：叠放的 2/3 层梁即使中心距小于一个"期望梁厚"，合起来的像素厚度也会
    超过单层梁厚上限，不能合并（否则整块被当成一层或整段丢掉）；被谱线横切的同一条梁线
    两半合起来仍在一个梁厚带内。合并厚度按两段 **x 并集宽度** 估（重叠区不重复计厚）——
    同一层被谱线切成两段、x 范围又互相重叠时，用"较大单段宽度"估会虚高而拒绝合并
    （R-16 补充）。
    """
    union_width = max(1.0, max(first.x1, second.x1) - min(first.x0, second.x0) + 1)
    combined_thickness = (len(first.xs) + len(second.xs)) / union_width
    if combined_thickness > max_thickness:
        return False
    overlap_lo = max(first.x0, second.x0)
    overlap_hi = min(first.x1, second.x1)
    if overlap_hi >= overlap_lo:
        overlap = overlap_hi - overlap_lo + 1
        if overlap < BEAM_MERGE_OVERLAP * min(first.width, second.width):
            return False
        first_y, second_y = overlap_reference(first, second)
        if first_y.size == 0:
            return False
        return float(np.median(np.abs(first_y - second_y))) <= expected_thickness
    left, right = (first, second) if first.x0 <= second.x0 else (second, first)
    gap = right.x0 - left.x1 - 1
    if gap < 0 or gap > BEAM_MERGE_GAP_DEG * deg:
        return False
    return abs(center_line(left)[0] * right.x0 + center_line(left)[1]
               - center_line(right)[0] * right.x0 - center_line(right)[1]) <= expected_thickness


def concat(first: Segment, second: Segment) -> Segment:
    ys = np.concatenate([first.ys, second.ys])
    xs = np.concatenate([first.xs, second.xs])
    return Segment(ys=ys, xs=xs, slope=segment_slope(ys, xs))


def edge_slope_span(segment: Segment) -> float:
    """逐列取上/下沿做最小二乘，返回两条边的斜率差（梁是平行带，符尾是弯钩）。"""
    order, starts = _column_order(segment.xs)
    if starts.size < 3:
        return 0.0
    ys = segment.ys[order]
    tops = np.minimum.reduceat(ys, starts).astype(np.float64)
    bottoms = np.maximum.reduceat(ys, starts).astype(np.float64)
    x = segment.xs[order][starts].astype(np.float64)
    top_slope = float(np.polyfit(x, tops, 1)[0])
    bottom_slope = float(np.polyfit(x, bottoms, 1)[0])
    return abs(top_slope - bottom_slope)
