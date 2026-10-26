"""横梁候选的检测流程：去线去干 → 形态学挑候选 → 列方向分层 → 合并 → 接符干（R-16）。"""

from __future__ import annotations

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .beam_geometry import (
    BEAM_ATTACH_TOL_DEG,
    BEAM_BAND_DEG,
    BEAM_EXPECTED_THICKNESS_RATIO,
    BEAM_GAP_DEG,
    BEAM_MAX_LAYERS,
    BEAM_MERGE_GAP_DEG,
    BEAM_MERGE_OVERLAP,
    BEAM_ROW_GAP_DEG,
    BEAM_SAME_LAYER_RATIO,
    BEAM_SLOPE_MAX,
    BEAM_SMOOTH_KERNEL_PX,
    BEAM_STEM_ERASE_DEG,
    BEAM_THICKNESS_RATIO,
    Beam,
    Segment,
    center_line,
    collinear,
    concat,
    merge_similar,
    segment_slope,
)
from .raster import band, line_rows, runs
from .stem_detect import STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG
from .stem_model import Stem


def median_stem_thickness(stems: list[Stem], deg: float) -> float:
    thick = [stem.thickness for stem in stems if stem.thickness > 0]
    return float(np.median(thick)) if thick else 0.14 * deg


def candidate_mask(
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
    del system  # 谱线行已经由 `line_rows` 的覆盖率口径从图上量出来
    dark = (arr < adaptive_cut(arr)).copy()
    rows = line_rows(dark, y0, y1, x0, x1)
    dark[rows] = False
    thickness = median_stem_thickness(stems, deg)
    limit = int(round(thickness)) + int(round(BEAM_STEM_ERASE_DEG * deg))
    for row in range(y0, y1):
        for start, end in runs(dark[row]):
            if end - start + 1 <= limit:
                dark[row, start : end + 1] = False
    mask = dark[y0:y1, x0:x1].astype(np.uint8)
    if not mask.any():
        return None
    kernel = BEAM_SMOOTH_KERNEL_PX
    smoothed = cv2.medianBlur(mask * 255, kernel)
    smoothed = cv2.GaussianBlur(smoothed, (kernel, kernel), 0)
    mask = (smoothed > 127).astype(np.uint8)
    if not mask.any():
        return None
    return mask


def components_to_segments(
    mask: np.ndarray, y0: int, x0: int, deg: float
) -> list[Segment]:
    """连通域 → 候选段（只保留宽度够、斜率够直的）。"""
    count, labels = cv2.connectedComponents(mask, connectivity=8)
    min_width = BEAM_GAP_DEG[0] * deg
    segments: list[Segment] = []
    for index in range(1, count):
        ys, xs = np.nonzero(labels == index)
        if len(xs) < 3 or xs.max() - xs.min() + 1 < min_width:
            continue
        slope = segment_slope(ys, xs)
        if abs(slope) > BEAM_SLOPE_MAX:
            continue
        segments.append(Segment(
            ys=ys.astype(np.float64) + y0,
            xs=xs.astype(np.float64) + x0,
            slope=slope,
        ))
    return segments


def attach_segment(
    segment: Segment, stems: list[Stem], deg: float
) -> tuple[tuple[int, ...], float] | None:
    """把一条梁线段接到符干上：同向、x 在范围内、自由端到中心线 ≤梁带；相邻间距在带内。"""
    a, b = center_line(segment)
    tol = BEAM_ATTACH_TOL_DEG * deg
    attach_band = BEAM_BAND_DEG * deg
    candidates: list[tuple[int, str, float]] = []
    for index, stem in enumerate(stems):
        if stem.direction is None:
            continue
        if not (segment.x0 - tol <= stem.x <= segment.x1 + tol):
            continue
        free = stem.top if stem.direction == "up" else stem.bottom
        distance = abs(free - (a * stem.x + b))
        if distance > attach_band:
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
            if not (BEAM_GAP_DEG[0] * deg <= gap <= BEAM_GAP_DEG[1] * deg):
                gaps_ok = False
                break
        if gaps_ok:
            return tuple(item[0] for item in group), float(np.mean([item[2] for item in group]))
    return None


def layer_numbers(beams_raw: list[dict]) -> list[int]:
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


def column_stroke_layers(
    segment: Segment,
    deg: float,
    line_rows_set: set[int],
    min_thickness: float,
    max_thickness: float,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """逐列数纵向笔画段：收敛的 N 层梁在列方向是 N 段（R-16 补充，列方向判据）。

    与"按行剪切分层"互补：GP8 的 16 分双梁是两条不平行、向右收敛的斜梁，剪切后行投影会
    连成一片；但逐列看，两条梁在竖直方向被白缝分成 2 段。段间白缝上限复用
    `BEAM_ROW_GAP_DEG`（格）；被谱线行擦掉的缝按**已知谱线行集合**桥接（`line_rows` 的
    输出，不是像素阈值；R-03）。返回空表示列方向只有一段。
    """
    if segment.ys.size == 0:
        return []
    gap_limit = BEAM_ROW_GAP_DEG * deg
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
        stroke_runs: list[list[int]] = [[int(column[0])]]
        for value in column[1:]:
            current = int(value)
            gap = current - stroke_runs[-1][-1]
            bridged = gap <= 1 or gap <= gap_limit
            if not bridged and gap > 1:
                gap_rows = set(range(stroke_runs[-1][-1] + 1, current))
                bridged = gap_rows <= line_rows_set
            if bridged:
                stroke_runs[-1].append(current)
            else:
                stroke_runs.append([current])
        column_x.append(float(xs[start]))
        column_runs.append(stroke_runs)
        start = end + 1
    if not column_runs:
        return []
    layer_count = max(len(stroke_runs) for stroke_runs in column_runs)
    if layer_count < 2 or layer_count > BEAM_MAX_LAYERS:
        return []
    layer_y: list[list[float]] = [[] for _ in range(layer_count)]
    layer_x: list[list[float]] = [[] for _ in range(layer_count)]
    for x_value, stroke_runs in zip(column_x, column_runs):
        if len(stroke_runs) != layer_count:
            continue
        for index, run in enumerate(stroke_runs):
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


def layer_candidates(
    segment: Segment,
    deg: float,
    min_thickness: float,
    max_thickness: float,
    expected_thickness: float,
    line_rows_set: set[int] | None = None,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """一个候选段拆成 1-N 层，返回每层 (ys, xs, 厚度 px)。

    只信**列方向纵向笔画段数**（R-16）：N 段 = N 层；只有一段 = 单层。不再用整段厚度
    倍数猜叠层——本刻印实测单梁 0.513 格、紧贴双梁 0.55 格，厚度差 <1.5 px，猜不成立
    （2026-10-26 实测：bar40 的单梁因此曾被拆成两层假 16 分）。厚度带只用于校验多层
    的每层厚度；单层由 `attach_segment` 的结构校验兜底。
    """
    del expected_thickness  # 合并碎段时用，分层不需要
    if line_rows_set is not None:
        column_layers = column_stroke_layers(
            segment, deg, line_rows_set, min_thickness, max_thickness
        )
        if column_layers:
            return column_layers
    thickness = len(segment.xs) / segment.width
    if min_thickness <= thickness <= max_thickness:
        return [(segment.ys, segment.xs, thickness)]
    if line_rows_set is not None:
        # 列方向只有一段 → 单层。单梁可能略超"中位符干厚 × 4.5"（ND 实测 4.55×），
        # 不在这里猜叠层；非梁候选交给 `attach_segment` 挡掉。
        return [(segment.ys, segment.xs, thickness)]
    return []


def mean_free_distance(segment: Segment, stems: list[Stem], indexes: tuple[int, ...]) -> float:
    """一段梁到它覆盖的符干自由端的平均竖直距离（与 `attach_segment` 同口径）。"""
    a, b = center_line(segment)
    distances = []
    for index in indexes:
        stem = stems[index]
        free = stem.top if stem.direction == "up" else stem.bottom
        distances.append(abs(free - (a * stem.x + b)))
    return float(np.mean(distances)) if distances else 0.0


def guard_same_layer(
    raw_beams: list[dict], stems: list[Stem], expected_thickness: float
) -> list[dict]:
    """同 stem 层数一致性守卫（R-16 补充）。

    同一根符干上，两条梁在该 stem.x 处的中心线高度差 ≤ `BEAM_SAME_LAYER_RATIO × 期望梁厚`
    就视为**同一层**：只保留 x 区间更宽的那段记账（长段 + 子段不许叠加成多层）。差得更远
    的才是真正的叠层，保持各算一层。
    """
    tolerance = BEAM_SAME_LAYER_RATIO * expected_thickness
    if tolerance <= 0:
        return raw_beams
    kept = [dict(beam) for beam in raw_beams]
    for index, stem in enumerate(stems):
        covering = []
        for beam in kept:
            if index not in beam["stems"]:
                continue
            a, b = center_line(beam["segment"])
            covering.append((a * stem.x + b, beam))
        if len(covering) < 2:
            continue
        covering.sort(key=lambda item: item[0])
        same_layer: list[list[dict]] = [[covering[0][1]]]
        for y_value, beam in covering[1:]:
            previous_line = center_line(same_layer[-1][-1]["segment"])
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
        beam["mean_distance"] = mean_free_distance(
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
    detect_band = band(system, deg, arr.shape, STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG)
    if detect_band is None:
        return []
    y0, y1, x0, x1 = detect_band
    mask = candidate_mask(arr, system, deg, stems, y0, y1, x0, x1)
    if mask is None:
        return []
    dark = arr < adaptive_cut(arr)
    line_rows_set = {int(row) for row in line_rows(dark, y0, y1, x0, x1)}
    median_thickness = median_stem_thickness(stems, deg)
    expected_thickness = BEAM_EXPECTED_THICKNESS_RATIO * median_thickness
    min_thickness = BEAM_THICKNESS_RATIO[0] * median_thickness
    max_thickness = BEAM_THICKNESS_RATIO[1] * median_thickness
    segments = components_to_segments(mask, y0, x0, deg)
    segments = merge_similar(segments, deg, expected_thickness, max_thickness)

    raw_beams: list[dict] = []
    for segment in segments:
        for layer_ys, layer_xs, _thickness in layer_candidates(
            segment, deg, min_thickness, max_thickness, expected_thickness, line_rows_set
        ):
            layer_segment = Segment(
                ys=layer_ys, xs=layer_xs, slope=segment_slope(layer_ys, layer_xs)
            )
            attached = attach_segment(layer_segment, stems, deg)
            if attached is None:
                continue
            raw_beams.append({
                "segment": layer_segment,
                "stems": attached[0],
                "mean_distance": attached[1],
            })
    if not raw_beams:
        return []
    raw_beams = guard_same_layer(raw_beams, stems, expected_thickness)
    if not raw_beams:
        return []
    numbers = layer_numbers(raw_beams)
    beams = [
        Beam(
            x0=beam["segment"].x0,
            x1=beam["segment"].x1,
            top=beam["segment"].top,
            bottom=beam["segment"].bottom,
            layer=min(number, BEAM_MAX_LAYERS),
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
