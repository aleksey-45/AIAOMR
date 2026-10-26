"""横梁的几何层：固定常量、`Beam`/`Segment` 数据模型与碎段合并判据（R-16）。"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 候选宽度下限（格）；符干间距带 0.8-12 格（R-16）。
BEAM_GAP_DEG = (0.8, 12.0)
# 剪切后行覆盖率下限、行间隙（格）（R-16）。
BEAM_COVERAGE = 0.80
BEAM_ROW_GAP_DEG = 0.12
# 梁厚带：相对"中位符干厚"的倍数。本页实测两种梁厚：0.5 格（m6 型主梁，≈3.8 倍）与
# 0.34 格（m7/m11 的连梁，≈2.4 倍）。研究笔记里的 1.6 倍来自"按行覆盖率数层"的低估。
BEAM_THICKNESS_RATIO = (2.0, 4.5)
BEAM_EXPECTED_THICKNESS_RATIO = 3.5
# 线方程归属符干：横向容差 0.30 格、纵向梁带 1.2 格（R-16）。
BEAM_ATTACH_TOL_DEG = 0.30
BEAM_BAND_DEG = 1.2
# 最多 3 层（R-16）。
BEAM_MAX_LAYERS = 3
# 去符干：横向段 ≤ 符干厚 + 0.12 格 的当作符干/细笔画抹掉（R-16）。
BEAM_STEM_ERASE_DEG = 0.12
# 平滑核 3×3（结构核，不是阈值）。**不做闭运算**：本页梁厚 0.5 格、叠层间隙 0.25 格，
# 3×3 圆盘闭运算就会把上下两层梁粘成一条 16 px 的厚块，层数直接判错；被谱线切断的
# 上下两半由 `merge_similar` 按"中心线相距 ≤一个梁厚"拼回。
BEAM_SMOOTH_KERNEL_PX = 3
# 斜率上限 0.34（GP8 收敛双梁上梁实测 0.286，旧 0.25 会漏）、合并间隙与 x 重叠下限（R-16）。
BEAM_SLOPE_MAX = 0.34
BEAM_MERGE_GAP_DEG = 0.40
BEAM_MERGE_OVERLAP = 0.50
# 同一层守卫容差 = 该比例 × 期望梁厚（= `BEAM_EXPECTED_THICKNESS_RATIO` × 页中位符干厚）。
# task-13 标定：同层重复的中心线差 9.1–9.5px（≈0.52–0.54 个），真叠层差 23–33px（≈1.3–1.9 个）。
BEAM_SAME_LAYER_RATIO = 0.6
# 白缝证据：恰好 N 条黑带的列占比 ≥ 该比例，才承认 N 层（R-16 白缝判据）。
BEAM_WHITE_SUPPORT = 0.30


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
    """候选梁线的一段（裁片坐标）：像素集合 + 上沿斜率。"""

    ys: np.ndarray
    xs: np.ndarray
    slope: float

    @property
    def x0(self) -> float:
        return float(self.xs.min())

    @property
    def x1(self) -> float:
        return float(self.xs.max())

    @property
    def top(self) -> float:
        return float(self.ys.min())

    @property
    def bottom(self) -> float:
        return float(self.ys.max())

    @property
    def width(self) -> float:
        return self.x1 - self.x0 + 1


def segment_slope(ys: np.ndarray, xs: np.ndarray) -> float:
    """候选段上沿的斜率：每列最上行做最小二乘。"""
    columns = np.unique(xs)
    if len(columns) < 2:
        return 0.0
    tops = np.array([ys[xs == column].min() for column in columns], dtype=np.float64)
    return float(np.polyfit(columns.astype(np.float64), tops, 1)[0])


def center_line(segment: Segment) -> tuple[float, float]:
    """段中心线 y = a·x + b：每列中心做最小二乘。"""
    columns = np.unique(segment.xs)
    centers = np.array(
        [segment.ys[segment.xs == column].mean() for column in columns], dtype=np.float64
    )
    a, b = np.polyfit(columns.astype(np.float64), centers, 1)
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


def merge_similar(
    segments: list[Segment], deg: float, expected_thickness: float, max_thickness: float
) -> list[Segment]:
    """合并同一条梁线被谱线/符干切断的碎段：x 重叠（或缺口 ≤`BEAM_MERGE_GAP_DEG`）、
    每列中心高度差 ≤一个期望梁厚、且合起来的像素厚度不超过单层梁厚上限（叠层不许粘成一块）。
    """
    merged = list(segments)
    changed = True
    while changed:
        changed = False
        for i in range(len(merged)):
            for j in range(i + 1, len(merged)):
                if not collinear(
                    merged[i], merged[j], deg, expected_thickness, max_thickness
                ):
                    continue
                merged[i] = concat(merged[i], merged[j])
                merged.pop(j)
                changed = True
                break
            if changed:
                break
    return merged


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
        if len(first_y) == 0:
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


