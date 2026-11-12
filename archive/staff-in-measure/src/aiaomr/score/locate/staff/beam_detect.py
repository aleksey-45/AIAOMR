"""横梁候选的检测流程：去线去干 → 形态学挑候选 → 列方向分层 → 合并 → 接符干（R-16）。"""

from __future__ import annotations

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import cut_of
from .beam_geometry import (
    BEAM_ATTACH_TOL_DEG,
    BEAM_BAND_DEG,
    BEAM_EDGE_SLOPE_TOL,
    BEAM_EXPECTED_THICKNESS_RATIO,
    BEAM_GAP_DEG,
    BEAM_HOOK_MAX_ROW_GAP_DEG,
    BEAM_HOOK_MAX_WIDTH_DEG,
    BEAM_HOOK_MAX_WIDTH_RATIO,
    BEAM_HOOK_MIN_ASPECT_RATIO,
    BEAM_HOOK_VIDEO_DEG_MAX,
    BEAM_HOOK_VIDEO_GAP_MIN_PX,
    BEAM_HOOK_VIDEO_MIN_THICKNESS_PX,
    BEAM_MAX_LAYERS,
    BEAM_MERGE_GAP_DEG,
    BEAM_MERGE_OVERLAP,
    BEAM_SAME_LAYER_RATIO,
    BEAM_SINGLE_SLOPE_MAX,
    BEAM_SMOOTH_KERNEL_PX,
    BEAM_STEM_ERASE_DEG,
    BEAM_THICKNESS_RATIO,
    Beam,
    Segment,
    center_line,
    collinear,
    concat,
    edge_slope_span,
    merge_similar,
    segment_slope,
)
from .beam_layers import drop_decorative_single_beams, layer_candidates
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
    cut: float | None = None,
) -> np.ndarray | None:
    """去谱线、去符干/细笔画后的墨迹掩码（裁片坐标）；`cut` 给了就按页复用二值化阈值。"""
    del system  # 谱线行已经由 `line_rows` 的覆盖率口径从图上量出来
    dark = (arr < cut_of(arr, cut)).copy()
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
    """连通域 → 候选段（只保留宽度够、斜率够直的；只扫每个连通域自己的 bbox）。"""
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(
        mask, connectivity=8)
    min_width = BEAM_GAP_DEG[0] * deg
    segments: list[Segment] = []
    for index in range(1, count):
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        if int(stats[index, cv2.CC_STAT_AREA]) < 3 or width < min_width:
            continue
        left = int(stats[index, cv2.CC_STAT_LEFT])
        top = int(stats[index, cv2.CC_STAT_TOP])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        ys, xs = np.nonzero(labels[top:top + height, left:left + width] == index)
        segments.append(Segment(
            ys=ys.astype(np.float64) + (y0 + top),
            xs=xs.astype(np.float64) + (x0 + left),
            slope=segment_slope(ys, xs),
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


def _row_gap(short: Segment, primary: Segment) -> float | None:
    """短层在既有主梁上方/下方时的层间白缝（px）；纵向重叠返回 None。"""
    if short.top >= primary.bottom:
        return short.top - primary.bottom
    if primary.top >= short.bottom:
        return primary.top - short.bottom
    return None


def hook_beams(
    segments: list[Segment],
    raw_beams: list[dict],
    stems: list[Stem],
    deg: float,
    min_thickness: float,
    max_thickness: float,
) -> list[dict]:
    """R-16 补充：把"紧邻同一符干既有主梁"的短第二层回收成 layer 候选。

    `layer_candidates` 的单层兜底要求宽 ≥2×厚（紧凑装饰是弯钩）；16 分的第二道梁在
    `dotted-eighth + 16th` 梁组里只覆盖一个符干、宽/厚约 1.9，会被这条全局规则挡掉。
    本函数只收窄条件：宽度 ≤`BEAM_HOOK_MAX_WIDTH_DEG` 格、宽/厚 ≥
    `BEAM_HOOK_MIN_ASPECT_RATIO`、厚度在梁厚带、边缘斜率 ≤`BEAM_EDGE_SLOPE_TOL`、
    只接 1 根符干，且该符干上已有一条主梁、层间白缝 ≤`BEAM_HOOK_MAX_ROW_GAP_DEG` 格。
    孤立短块（没有主梁可依附）仍按旧规则丢弃。
    """
    if not segments or not raw_beams:
        return []
    gap_limit = BEAM_HOOK_MAX_ROW_GAP_DEG * deg
    thickness_min = min_thickness
    if deg <= BEAM_HOOK_VIDEO_DEG_MAX:
        gap_limit = max(gap_limit, BEAM_HOOK_VIDEO_GAP_MIN_PX)
        thickness_min = min(min_thickness, BEAM_HOOK_VIDEO_MIN_THICKNESS_PX)
    hooks: list[dict] = []
    for segment in segments:
        width = segment.width
        if width <= 0:
            continue
        thickness = len(segment.xs) / width
        width_limit = max(BEAM_HOOK_MAX_WIDTH_DEG * deg,
                          BEAM_HOOK_MAX_WIDTH_RATIO * thickness)
        if width > width_limit:
            continue
        if not (thickness_min <= thickness <= max_thickness):
            continue
        if width / thickness < BEAM_HOOK_MIN_ASPECT_RATIO:
            continue
        if edge_slope_span(segment) > BEAM_EDGE_SLOPE_TOL:
            continue
        attached = attach_segment(segment, stems, deg)
        if attached is None or len(attached[0]) != 1:
            continue
        stem_index = attached[0][0]
        stem_x = stems[stem_index].x
        for beam in raw_beams:
            if stem_index not in beam["stems"]:
                continue
            primary = beam["segment"]
            if not (min(primary.x0, primary.x1) <= stem_x <= max(primary.x0, primary.x1)):
                continue
            gap = _row_gap(segment, primary)
            if gap is not None and gap <= gap_limit:
                hooks.append({
                    "segment": segment,
                    "stems": (stem_index,),
                    "mean_distance": mean_free_distance(segment, stems, (stem_index,)),
                })
                break
    return hooks


def find_beams(
    arr: np.ndarray,
    system: System,
    deg: float,
    stems: list[Stem],
    cut: float | None = None,
) -> list[Beam]:
    """在五线谱带里找横梁段/层，按 x 升序返回（R-16）。

    没有符干就没有横梁（返回空）；认不准的候选直接丢弃，不猜。
    `cut` 给了就按页复用二值化阈值（class-5 每页一次）。
    """
    if not stems or deg <= 0:
        return []
    detect_band = band(system, deg, arr.shape, STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG)
    if detect_band is None:
        return []
    y0, y1, x0, x1 = detect_band
    mask = candidate_mask(arr, system, deg, stems, y0, y1, x0, x1, cut=cut)
    if mask is None:
        return []
    dark = arr < cut_of(arr, cut)
    line_rows_set = {int(row) for row in line_rows(dark, y0, y1, x0, x1)}
    median_thickness = median_stem_thickness(stems, deg)
    expected_thickness = BEAM_EXPECTED_THICKNESS_RATIO * median_thickness
    min_thickness = BEAM_THICKNESS_RATIO[0] * median_thickness
    max_thickness = BEAM_THICKNESS_RATIO[1] * median_thickness
    segments = components_to_segments(mask, y0, x0, deg)
    segments = merge_similar(segments, deg, expected_thickness, max_thickness)

    raw_beams: list[dict] = []
    short_segments: list[Segment] = []
    for segment in segments:
        candidates = layer_candidates(
            segment, deg, min_thickness, max_thickness, line_rows_set
        )
        if not candidates:
            short_segments.append(segment)
            continue
        for layer_ys, layer_xs, _thickness in candidates:
            layer_segment = Segment(
                ys=layer_ys, xs=layer_xs, slope=segment_slope(layer_ys, layer_xs)
            )
            attached = attach_segment(layer_segment, stems, deg)
            if attached is None:
                continue
            if len(attached[0]) == 1 and abs(layer_segment.slope) > BEAM_SINGLE_SLOPE_MAX:
                continue
            raw_beams.append({
                "segment": layer_segment,
                "stems": attached[0],
                "mean_distance": attached[1],
            })
    if not raw_beams:
        return []
    raw_beams = drop_decorative_single_beams(
        raw_beams, stems, expected_thickness, deg)
    raw_beams = guard_same_layer(raw_beams, stems, expected_thickness)
    raw_beams.extend(hook_beams(
        short_segments, raw_beams, stems, deg, min_thickness, max_thickness,
    ))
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
