"""横梁段/层候选：去线去干 → 形态学挑候选 → 剪切分层 → 合并整条梁线（R-16）。

只交几何（`Beam`），不判时值；「每根符干的入射横梁条数」由 `incident_counts` 数，
不是"两根符干之间的行数"（SP-10、R-16）。主流程照 Audiveris `BEAMS` 的简化版：
去谱线/去符干 → 平滑（不做闭运算）→ 连通域 → 宽度/厚度/斜率过滤 → 分层 → 合并 → 接符干。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .stems import Stem, _band, _line_rows, _runs

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 候选宽度下限（格）；符干间距带 0.8-12 格（R-16）。
_BEAM_GAP_DEG = (0.8, 12.0)
# 剪切后行覆盖率下限、行间隙（格）（R-16）。
_BEAM_COVERAGE = 0.80
_BEAM_ROW_GAP_DEG = 0.12
# 梁厚带：相对"中位符干厚"的倍数。本页实测两种梁厚：0.5 格（m6 型主梁，≈3.8 倍）与
# 0.34 格（m7/m11 的连梁，≈2.4 倍）。研究笔记里的 1.6 倍来自"按行覆盖率数层"的低估。
_BEAM_THICKNESS_RATIO = (2.0, 4.5)
_BEAM_EXPECTED_THICKNESS_RATIO = 3.5
# 线方程归属符干：横向容差 0.30 格、纵向梁带 1.2 格（R-16）。
_BEAM_ATTACH_TOL_DEG = 0.30
_BEAM_BAND_DEG = 1.2
# 最多 3 层（R-16）。
_BEAM_MAX_LAYERS = 3
# 去符干：横向段 ≤ 符干厚 + 0.12 格 的当作符干/细笔画抹掉（R-16）。
_BEAM_STEM_ERASE_DEG = 0.12
# 平滑核 3×3（结构核，不是阈值）。**不做闭运算**：本页梁厚 0.5 格、叠层间隙 0.25 格，
# 3×3 圆盘闭运算就会把上下两层梁粘成一条 16 px 的厚块，层数直接判错；被谱线切断的
# 上下两半由 `_merge_similar` 按"中心线相距 ≤一个梁厚"拼回（见任务 3 报告）。
_BEAM_SMOOTH_KERNEL_PX = 3
# 候选中心线斜率上限、同层碎段合并间隙（格）与 x 重叠下限（R-16）。
_BEAM_SLOPE_MAX = 0.25
_BEAM_MERGE_GAP_DEG = 0.40
_BEAM_MERGE_OVERLAP = 0.50
# 叠层梁紧贴成一整块（层间没有白缝）时按厚度拆分：整块厚度 / 期望梁厚 落在该倍数带里，
# 就均分成 round(倍数) 层。单层梁按 3.5×符干厚 标定后倍数在 1.0 附近（本页 0.69-1.09）；
# 两层叠放、层间无白缝时 ≈2.0（见任务 8 修复报告）。
_BEAM_LAYER_SPLIT_RATIO = (1.30, 3.20)
# 同一层守卫的容差 = 该比例 × "期望梁厚"（页内单位 = `_BEAM_EXPECTED_THICKNESS_RATIO` ×
# 页中位符干厚；R-16 补充）。依据（task-13 标定/留出分离）：gallery 里"长段+子段"同层重复
# 的中心线差 9.1–9.5px（≈0.52–0.54 个期望梁厚，标定组 S03 的 bar12/19/21）；真叠层差
# 23–33px（≈1.3–1.9 个，留出组 S04/S09 验证）；0.6 在两组之间有 ≥15% 余量。
# 失败表现：估小了同层重复会多算层（16 分读 32 分），估大了真叠层会被并成一层（32 分读 16 分）。
_BEAM_SAME_LAYER_RATIO = 0.6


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
class _Segment:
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


def _median_stem_thickness(stems: list[Stem], deg: float) -> float:
    thick = [stem.thickness for stem in stems if stem.thickness > 0]
    return float(np.median(thick)) if thick else 0.14 * deg


def _candidate_mask(
    arr: np.ndarray,
    system: System,
    deg: float,
    stems: list[Stem],
    y0: int,
    y1: int,
    x0: int,
    x1: int,
) -> np.ndarray | None:
    """去谱线、去符干/细笔画后的墨迹掩码（裁片坐标）。"""
    del system  # 谱线行已经由 `_line_rows` 的覆盖率口径从图上量出来
    dark = (arr < adaptive_cut(arr)).copy()
    line_rows = _line_rows(dark, y0, y1, x0, x1)
    dark[line_rows] = False
    thickness = _median_stem_thickness(stems, deg)
    limit = int(round(thickness)) + int(round(_BEAM_STEM_ERASE_DEG * deg))
    for row in range(y0, y1):
        for start, end in _runs(dark[row]):
            if end - start + 1 <= limit:
                dark[row, start : end + 1] = False
    mask = dark[y0:y1, x0:x1].astype(np.uint8)
    if not mask.any():
        return None
    kernel = _BEAM_SMOOTH_KERNEL_PX
    smoothed = cv2.medianBlur(mask * 255, kernel)
    smoothed = cv2.GaussianBlur(smoothed, (kernel, kernel), 0)
    mask = (smoothed > 127).astype(np.uint8)
    if not mask.any():
        return None
    return mask


def _segment_slope(ys: np.ndarray, xs: np.ndarray) -> float:
    """候选段上沿的斜率：每列最上行做最小二乘。"""
    columns = np.unique(xs)
    if len(columns) < 2:
        return 0.0
    tops = np.array([ys[xs == column].min() for column in columns], dtype=np.float64)
    return float(np.polyfit(columns.astype(np.float64), tops, 1)[0])


def _center_line(segment: _Segment) -> tuple[float, float]:
    """段中心线 y = a·x + b：每列中心做最小二乘。"""
    columns = np.unique(segment.xs)
    centers = np.array(
        [segment.ys[segment.xs == column].mean() for column in columns], dtype=np.float64
    )
    a, b = np.polyfit(columns.astype(np.float64), centers, 1)
    return float(a), float(b)


def _components_to_segments(mask: np.ndarray, y0: int, x0: int, deg: float) -> list[_Segment]:
    """连通域 → 候选段（只保留宽度够、斜率够直的）。"""
    count, labels = cv2.connectedComponents(mask, connectivity=8)
    min_width = _BEAM_GAP_DEG[0] * deg
    segments: list[_Segment] = []
    for index in range(1, count):
        ys, xs = np.nonzero(labels == index)
        if len(xs) < 3 or xs.max() - xs.min() + 1 < min_width:
            continue
        slope = _segment_slope(ys, xs)
        if abs(slope) > _BEAM_SLOPE_MAX:
            continue
        segments.append(_Segment(
            ys=ys.astype(np.float64) + y0,
            xs=xs.astype(np.float64) + x0,
            slope=slope,
        ))
    return segments


def _merge_similar(
    segments: list[_Segment], deg: float, expected_thickness: float, max_thickness: float
) -> list[_Segment]:
    """合并同一条梁线被谱线/符干切断的碎段。

    判据：x 方向有重叠（或缺口 ≤`_BEAM_MERGE_GAP_DEG`）、两段在重叠处的**每列中心高度**
    相差 ≤一个"期望梁厚"（本页两种梁厚 2.4×/3.8× 符干厚，取 3.5× 作期望），且**合起来的
    像素厚度不超过单层梁厚上限**（叠放的 2/3 层梁不能被粘成一块）。
    """
    merged = list(segments)
    changed = True
    while changed:
        changed = False
        for i in range(len(merged)):
            for j in range(i + 1, len(merged)):
                if not _collinear(
                    merged[i], merged[j], deg, expected_thickness, max_thickness
                ):
                    continue
                merged[i] = _concat(merged[i], merged[j])
                merged.pop(j)
                changed = True
                break
            if changed:
                break
    return merged


def _overlap_reference(first: _Segment, second: _Segment) -> tuple[np.ndarray, np.ndarray]:
    """两段在共同 x 范围内的"每列中心高度"（先各自按列中心拟一条线再取中间 x，避免短段斜率噪声）。"""
    lo = max(first.x0, second.x0)
    hi = min(first.x1, second.x1)
    columns = np.arange(int(np.ceil(lo)), int(np.floor(hi)) + 1, dtype=np.float64)
    first_line = _center_line(first)
    second_line = _center_line(second)
    return (
        first_line[0] * columns + first_line[1],
        second_line[0] * columns + second_line[1],
    )


def _collinear(
    first: _Segment,
    second: _Segment,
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
        if overlap < _BEAM_MERGE_OVERLAP * min(first.width, second.width):
            return False
        first_y, second_y = _overlap_reference(first, second)
        if len(first_y) == 0:
            return False
        return float(np.median(np.abs(first_y - second_y))) <= expected_thickness
    left, right = (first, second) if first.x0 <= second.x0 else (second, first)
    gap = right.x0 - left.x1 - 1
    if gap < 0 or gap > _BEAM_MERGE_GAP_DEG * deg:
        return False
    return abs(_center_line(left)[0] * right.x0 + _center_line(left)[1]
               - _center_line(right)[0] * right.x0 - _center_line(right)[1]) <= expected_thickness


def _concat(first: _Segment, second: _Segment) -> _Segment:
    ys = np.concatenate([first.ys, second.ys])
    xs = np.concatenate([first.xs, second.xs])
    return _Segment(ys=ys, xs=xs, slope=_segment_slope(ys, xs))


def _sheared_rows(segment: _Segment) -> tuple[np.ndarray, np.ndarray]:
    """把像素按拟合斜率做坐标剪切：返回 (取整行号, 浮点剪切行号)。"""
    slope = _segment_slope(segment.ys, segment.xs)
    shifted = segment.ys - slope * (segment.xs - segment.x0)
    return np.rint(shifted).astype(int), shifted


def _shear_layers(segment: _Segment, deg: float) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """按拟合斜率做坐标剪切后按行投影分层，返回每层 (ys, xs, 剪切后厚度 px)。"""
    rows, _shifted = _sheared_rows(segment)
    width = segment.width
    selected: list[int] = []
    for row in np.unique(rows):
        count = int((rows == row).sum())
        if count / width >= _BEAM_COVERAGE:
            selected.append(int(row))
    if not selected:
        return []
    max_gap = _BEAM_ROW_GAP_DEG * deg
    bands: list[list[int]] = [[selected[0]]]
    for row in selected[1:]:
        if row - bands[-1][-1] <= max_gap:
            bands[-1].append(row)
        else:
            bands.append([row])
    layers: list[tuple[np.ndarray, np.ndarray, float]] = []
    for band in bands:
        mask = np.isin(rows, band)
        layers.append((segment.ys[mask], segment.xs[mask], float(band[-1] - band[0] + 1)))
    return layers


def _split_touching_layers(
    segment: _Segment, expected_thickness: float
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """叠层梁紧贴成一块（层间无白缝）时按厚度均分。

    只有整块厚度 / 期望梁厚落在 `_BEAM_LAYER_SPLIT_RATIO` 带里才拆；单层梁的倍数在 1.0
    附近，不会被拆开。
    """
    if expected_thickness <= 0:
        return []
    rows, shifted = _sheared_rows(segment)
    total = float(rows.max() - rows.min() + 1)
    ratio = total / expected_thickness
    if not (_BEAM_LAYER_SPLIT_RATIO[0] <= ratio <= _BEAM_LAYER_SPLIT_RATIO[1]):
        return []
    count = min(3, max(2, int(round(ratio))))
    low = float(rows.min())
    layers: list[tuple[np.ndarray, np.ndarray, float]] = []
    for index in range(count):
        band_low = low + total * index / count
        band_high = low + total * (index + 1) / count
        mask = (shifted >= band_low) & (shifted < band_high)
        if not mask.any():
            continue
        layers.append((segment.ys[mask], segment.xs[mask], float(total / count)))
    return layers


def _attach_segment(
    segment: _Segment, stems: list[Stem], deg: float
) -> tuple[tuple[int, ...], float] | None:
    """把一条梁线段接到符干上：同向、x 在范围内、自由端到中心线 ≤梁带；相邻间距在带内。"""
    a, b = _center_line(segment)
    tol = _BEAM_ATTACH_TOL_DEG * deg
    band = _BEAM_BAND_DEG * deg
    candidates: list[tuple[int, str, float]] = []
    for index, stem in enumerate(stems):
        if stem.direction is None:
            continue
        if not (segment.x0 - tol <= stem.x <= segment.x1 + tol):
            continue
        free = stem.top if stem.direction == "up" else stem.bottom
        distance = abs(free - (a * stem.x + b))
        if distance > band:
            continue
        candidates.append((index, stem.direction, float(distance)))
    for direction in ("up", "down"):
        group = [item for item in candidates if item[1] == direction]
        if not group:
            continue
        group.sort(key=lambda item: stems[item[0]].x)
        gaps_ok = True
        for left, right in zip(group, group[1:]):
            gap = stems[right[0]].x - stems[left[0]].x
            if not (_BEAM_GAP_DEG[0] * deg <= gap <= _BEAM_GAP_DEG[1] * deg):
                gaps_ok = False
                break
        if gaps_ok:
            return tuple(item[0] for item in group), float(np.mean([item[2] for item in group]))
    return None


def _layer_numbers(beams_raw: list[dict]) -> list[int]:
    """层号：与同一批符干相交的梁里，离自由端最近的算 1 层。"""
    layers: list[int] = []
    for i, beam in enumerate(beams_raw):
        shared = set(beam["stems"])
        lower = sum(
            1
            for j, other in enumerate(beams_raw)
            if i != j and shared & set(other["stems"])
            and other["mean_distance"] < beam["mean_distance"]
        )
        layers.append(1 + lower)
    return layers


def _column_stroke_layers(
    segment: _Segment,
    deg: float,
    line_rows: set[int],
    min_thickness: float,
    max_thickness: float,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """逐列数纵向笔画段：收敛的 N 层梁在列方向是 N 段（R-16 补充，列方向判据）。

    与"按行剪切分层"互补：GP8 的 16 分双梁是两条不平行、向右收敛的斜梁，剪切后行投影会
    连成一片；但逐列看，两条梁在竖直方向被白缝分成 2 段。段间白缝上限复用
    `_BEAM_ROW_GAP_DEG`（格）；被谱线行擦掉的缝按**已知谱线行集合**桥接（`_line_rows` 的
    输出，不是像素阈值；R-03）。返回空表示列方向只有一段。
    """
    if segment.ys.size == 0:
        return []
    gap_limit = _BEAM_ROW_GAP_DEG * deg
    order = np.argsort(segment.xs, kind="stable")
    xs = segment.xs[order]
    ys = segment.ys[order].astype(int)
    column_x: list[float] = []
    column_runs: list[list[list[int]]] = []
    start = 0
    while start < len(xs):
        end = start
        while end + 1 < len(xs) and xs[end + 1] == xs[start]:
            end += 1
        column = np.sort(ys[start:end + 1])
        runs: list[list[int]] = [[int(column[0])]]
        for value in column[1:]:
            current = int(value)
            gap = current - runs[-1][-1]
            bridged = gap <= 1 or gap <= gap_limit
            if not bridged and gap > 1:
                gap_rows = set(range(runs[-1][-1] + 1, current))
                bridged = gap_rows <= line_rows
            if bridged:
                runs[-1].append(current)
            else:
                runs.append([current])
        column_x.append(float(xs[start]))
        column_runs.append(runs)
        start = end + 1
    if not column_runs:
        return []
    layer_count = max(len(runs) for runs in column_runs)
    if layer_count < 2 or layer_count > _BEAM_MAX_LAYERS:
        return []
    layer_y: list[list[float]] = [[] for _ in range(layer_count)]
    layer_x: list[list[float]] = [[] for _ in range(layer_count)]
    for x_value, runs in zip(column_x, column_runs):
        if len(runs) != layer_count:
            continue
        for index, run in enumerate(runs):
            layer_y[index].extend(float(value) for value in run)
            layer_x[index].extend([x_value] * len(run))
    layers: list[tuple[np.ndarray, np.ndarray, float]] = []
    for index in range(layer_count):
        if not layer_y[index]:
            return []
        ys_array = np.asarray(layer_y[index], dtype=np.float64)
        xs_array = np.asarray(layer_x[index], dtype=np.float64)
        columns_used = len(np.unique(xs_array))
        thickness = len(xs_array) / max(1, columns_used)
        if not (min_thickness <= thickness <= max_thickness):
            return []
        layers.append((ys_array, xs_array, float(thickness)))
    return layers


def _layer_candidates(
    segment: _Segment,
    deg: float,
    min_thickness: float,
    max_thickness: float,
    expected_thickness: float,
    line_rows: set[int] | None = None,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """一个候选段拆成 1-N 层，返回每层 (ys, xs, 厚度 px)。

    顺序（R-16 补充）：先按列方向数纵向笔画段（收敛双梁靠它拆开）；列方向只有一段时再按
    "剪切行投影 → 无白缝按厚度均分"的老口径；整段厚度在梁厚带里才是单层。
    """
    if line_rows is not None:
        column_layers = _column_stroke_layers(
            segment, deg, line_rows, min_thickness, max_thickness
        )
        if column_layers:
            return column_layers
    thickness = len(segment.xs) / segment.width
    if min_thickness <= thickness <= max_thickness:
        return [(segment.ys, segment.xs, thickness)]
    layers = _shear_layers(segment, deg)
    if len(layers) < 2:
        layers = _split_touching_layers(segment, expected_thickness)
    if len(layers) < 2:
        return []
    return [
        (ys, xs, band_thickness)
        for ys, xs, band_thickness in layers
        if min_thickness <= band_thickness <= max_thickness
    ]


def _mean_free_distance(segment: _Segment, stems: list[Stem], indexes: tuple[int, ...]) -> float:
    """一段梁到它覆盖的符干自由端的平均竖直距离（与 `_attach_segment` 同口径）。"""
    a, b = _center_line(segment)
    distances = []
    for index in indexes:
        stem = stems[index]
        free = stem.top if stem.direction == "up" else stem.bottom
        distances.append(abs(free - (a * stem.x + b)))
    return float(np.mean(distances)) if distances else 0.0


def _guard_same_layer(
    raw_beams: list[dict], stems: list[Stem], expected_thickness: float
) -> list[dict]:
    """同 stem 层数一致性守卫（R-16 补充）。

    同一根符干上，两条梁在该 stem.x 处的中心线高度差 ≤ `_BEAM_SAME_LAYER_RATIO × 期望梁厚`
    就视为**同一层**：只保留 x 区间更宽的那段记账（长段 + 子段不许叠加成多层）。差得更远
    的才是真正的叠层，保持各算一层。
    """
    tolerance = _BEAM_SAME_LAYER_RATIO * expected_thickness
    if tolerance <= 0:
        return raw_beams
    kept = [dict(beam) for beam in raw_beams]
    for index, stem in enumerate(stems):
        covering = []
        for beam in kept:
            if index not in beam["stems"]:
                continue
            a, b = _center_line(beam["segment"])
            covering.append((a * stem.x + b, beam))
        if len(covering) < 2:
            continue
        covering.sort(key=lambda item: item[0])
        same_layer: list[list[dict]] = [[covering[0][1]]]
        for y_value, beam in covering[1:]:
            previous_line = _center_line(same_layer[-1][-1]["segment"])
            previous = previous_line[0] * stem.x + previous_line[1]
            if abs(y_value - previous) <= tolerance:
                same_layer[-1].append(beam)
            else:
                same_layer.append([beam])
        for group in same_layer:
            if len(group) < 2:
                continue
            keeper = max(group, key=lambda beam: beam["segment"].width)
            for beam in group:
                if beam is keeper:
                    continue
                beam["stems"] = tuple(item for item in beam["stems"] if item != index)
    result = []
    for beam in kept:
        if not beam["stems"]:
            continue
        beam["mean_distance"] = _mean_free_distance(
            beam["segment"], stems, beam["stems"]
        )
        result.append(beam)
    return result


def find_beams(arr: np.ndarray, system: System, deg: float, stems: list[Stem]) -> list[Beam]:
    """在五线谱带里找横梁段/层，按 x 升序返回（R-16）。

    没有符干就没有横梁（返回空）；认不准的候选直接丢弃，不猜。
    """
    if not stems or deg <= 0:
        return []
    band = _band(system, deg, arr.shape)
    if band is None:
        return []
    y0, y1, x0, x1 = band
    mask = _candidate_mask(arr, system, deg, stems, y0, y1, x0, x1)
    if mask is None:
        return []
    dark = arr < adaptive_cut(arr)
    line_rows = {int(row) for row in _line_rows(dark, y0, y1, x0, x1)}
    median_thickness = _median_stem_thickness(stems, deg)
    expected_thickness = _BEAM_EXPECTED_THICKNESS_RATIO * median_thickness
    min_thickness = _BEAM_THICKNESS_RATIO[0] * median_thickness
    max_thickness = _BEAM_THICKNESS_RATIO[1] * median_thickness
    segments = _components_to_segments(mask, y0, x0, deg)
    segments = _merge_similar(segments, deg, expected_thickness, max_thickness)

    raw_beams: list[dict] = []
    for segment in segments:
        for layer_ys, layer_xs, _thickness in _layer_candidates(
            segment, deg, min_thickness, max_thickness, expected_thickness, line_rows
        ):
            layer_segment = _Segment(
                ys=layer_ys, xs=layer_xs, slope=_segment_slope(layer_ys, layer_xs)
            )
            attached = _attach_segment(layer_segment, stems, deg)
            if attached is None:
                continue
            raw_beams.append({
                "segment": layer_segment,
                "stems": attached[0],
                "mean_distance": attached[1],
            })
    if not raw_beams:
        return []
    raw_beams = _guard_same_layer(raw_beams, stems, expected_thickness)
    if not raw_beams:
        return []
    numbers = _layer_numbers(raw_beams)
    beams = [
        Beam(
            x0=beam["segment"].x0,
            x1=beam["segment"].x1,
            top=beam["segment"].top,
            bottom=beam["segment"].bottom,
            layer=min(number, _BEAM_MAX_LAYERS),
            stems=beam["stems"],
        )
        for beam, number in zip(raw_beams, numbers)
    ]
    beams.sort(key=lambda beam: (beam.x0, beam.layer))
    return beams


def incident_counts(stems: list[Stem], beams: list[Beam]) -> list[int]:
    """每根符干的入射横梁条数：对每条梁线的每个 `stems` 下标 +1（R-16、SP-10）。"""
    counts = [0] * len(stems)
    for beam in beams:
        for index in beam.stems:
            counts[index] += 1
    return counts
