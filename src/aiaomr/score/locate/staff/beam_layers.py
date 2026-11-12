"""横梁分层（R-16）：列方向游程 + 白缝证据，决定一个候选段是几层梁。

判据：黑带 = 梁层，白带 = 层间证据。合法 N 层要求每条相邻黑带之间都存在一条
**白缝**——宽度大于 `BEAM_ROW_GAP_DEG`、扣除已知谱线行后仍是白、且在至少
`BEAM_WHITE_SUPPORT` 比例的列里出现。没有白缝就没有第二层；白缝证据不足时
不猜，按单层处理（上层再决定 abstain/时值）。这样单梁不会被厚度/噪声拆层，
收敛双梁按白缝的 x 支撑比例判，谱线擦除造成的假缝会被桥接回同一层。
"""

from __future__ import annotations

import numpy as np

from .beam_geometry import (
    BEAM_EDGE_SLOPE_TOL,
    BEAM_MAX_LAYERS,
    BEAM_MIN_ASPECT_RATIO,
    BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX,
    BEAM_ROW_GAP_DEG,
    BEAM_WHITE_SUPPORT,
    Segment,
    center_line,
    edge_slope_span,
)
from .stem_model import Stem


def column_bands(
    segment: Segment, deg: float, line_rows_set: set[int]
) -> tuple[list[float], list[list[list[int]]]]:
    """逐列把候选段像素切成黑带（纵向游程），返回 (列 x, 每列的黑带列表)。

    相邻像素间隔 ≤1 行、间隔 ≤`BEAM_ROW_GAP_DEG` 格、或间隔行全在已知谱线行里
    （被擦线切开的同一根梁）都算同一带；否则是新的一带。
    """
    if segment.ys.size == 0:
        return [], []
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
        bands: list[list[int]] = [[int(column[0])]]
        for value in column[1:]:
            current = int(value)
            gap = current - bands[-1][-1]
            bridged = gap <= max(1.0, gap_limit)
            if not bridged:
                bridged = set(range(bands[-1][-1] + 1, current)) <= line_rows_set
            if bridged:
                bands[-1].append(current)
            else:
                bands.append([current])
        column_x.append(float(xs[start]))
        column_runs.append(bands)
        start = end + 1
    return column_x, column_runs


def legal_layer_count(
    column_runs: list[list[list[int]]], min_support: float = BEAM_WHITE_SUPPORT
) -> int:
    """有白缝证据支持的层数：从最高黑带数往下降，取第一条支撑达标的。

    支撑 = 恰好有 N 条黑带的列占全部列的比例。N=1 永远合法（单梁不需要白缝）。
    """
    if not column_runs:
        return 1
    counts = [len(bands) for bands in column_runs]
    highest = min(max(counts), BEAM_MAX_LAYERS)
    for layer_count in range(highest, 1, -1):
        supported = sum(1 for count in counts if count == layer_count)
        if supported / len(counts) >= min_support:
            return layer_count
    return 1


def _reference_lines(
    full_columns: list[tuple[float, list[list[int]]]], layer_count: int
) -> list[tuple[float, float]]:
    """每个黑带层的参考直线 y = a*x + b：用层数齐全的列拟合，供单带列归属。"""
    xs = np.asarray([column for column, _bands in full_columns], dtype=np.float64)
    lines: list[tuple[float, float]] = []
    for index in range(layer_count):
        centers = np.asarray(
            [float(np.mean(bands[index])) for _column, bands in full_columns],
            dtype=np.float64)
        if xs.size >= 2 and np.ptp(xs) > 0:
            slope, intercept = np.polyfit(xs, centers, 1)
        else:
            slope, intercept = 0.0, float(centers[0])
        lines.append((float(slope), float(intercept)))
    return lines


def column_stroke_layers(
    segment: Segment,
    deg: float,
    line_rows_set: set[int],
    min_thickness: float,
    max_thickness: float,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """按列方向白缝证据分层；返回每层 (ys, xs, 厚度 px)，证据不足返回空。

    空 = 单层（由 `layer_candidates` 兜底）；只有 `legal_layer_count` 判出 ≥2 层
    且每层厚度在梁厚带内才返回多层，否则不拆。视频尺度（deg≤
    `BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX`）额外把少带列按最近参考线并回已有层：
    短第二梁组里单带列是主梁被截短的一段，丢掉会让主梁 x 范围只到第二梁起点、
    该组首音丢梁（class-3 尺度不走此分支，保持逐字节不变）。
    """
    column_x, column_runs = column_bands(segment, deg, line_rows_set)
    if not column_runs:
        return []
    layer_count = legal_layer_count(column_runs)
    if layer_count < 2:
        return []
    full_columns = [(column, bands) for column, bands in zip(column_x, column_runs)
                    if len(bands) == layer_count]
    recover = bool(full_columns) and deg <= BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX
    lines = _reference_lines(full_columns, layer_count) if recover else []
    layer_y: list[list[float]] = [[] for _ in range(layer_count)]
    layer_x: list[list[float]] = [[] for _ in range(layer_count)]
    for x_value, bands in zip(column_x, column_runs):
        if len(bands) == layer_count:
            for index, band in enumerate(bands):
                layer_y[index].extend(float(value) for value in band)
                layer_x[index].extend([x_value] * len(band))
            continue
        if not recover or len(bands) > layer_count:
            continue
        for band in bands:
            center = float(np.mean(band))
            distances = [abs(slope * x_value + intercept - center)
                         for slope, intercept in lines]
            index = int(np.argmin(distances))
            if distances[index] > max_thickness:
                continue
            layer_y[index].extend(float(value) for value in band)
            layer_x[index].extend([x_value] * len(band))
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


def drop_decorative_single_beams(
    raw_beams: list[dict], stems: list[Stem], expected_thickness: float, deg: float
) -> list[dict]:
    """视频尺度：单端候选中心线在符干自由端背侧超一个期望梁厚、且与同 stem 其它梁中心距
    超 3 倍梁厚 → 装饰线（slide 斜线，m64）；m63 真第二层中心距 ~10px 会保留。"""
    if deg > BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX or expected_thickness <= 0:
        return raw_beams
    kept: list[dict] = []
    for beam in raw_beams:
        if len(beam["stems"]) != 1:
            kept.append(beam)
            continue
        stem = stems[beam["stems"][0]]
        slope, intercept = center_line(beam["segment"])
        center = slope * stem.x + intercept
        beyond = stem.top - center if stem.direction == "up" else center - stem.bottom
        distances = [
            abs(center - (center_line(other["segment"])[0] * stem.x +
                          center_line(other["segment"])[1]))
            for other in raw_beams
            if other is not beam and beam["stems"][0] in other["stems"]]
        if beyond > expected_thickness and (
                not distances or min(distances) > 3.0 * expected_thickness):
            continue
        kept.append(beam)
    return kept


def layer_candidates(
    segment: Segment,
    deg: float,
    min_thickness: float,
    max_thickness: float,
    line_rows_set: set[int],
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """一个候选段拆成 1-N 层，返回每层 (ys, xs, 厚度 px)。

    只认白缝证据（见 `column_stroke_layers`）；没有 ≥2 层的合法证据时，厚度够
    梁厚下限就按单层，过薄的碎片（文字/杂线）丢弃。上限不卡，扫描件单梁可略超带
    （bar40 实测 4.55×符干厚）。
    """
    column_layers = column_stroke_layers(
        segment, deg, line_rows_set, min_thickness, max_thickness
    )
    if column_layers:
        return column_layers
    thickness = len(segment.xs) / segment.width
    if thickness < min_thickness:
        return []
    if segment.width < BEAM_MIN_ASPECT_RATIO * thickness:
        return []
    if edge_slope_span(segment) > BEAM_EDGE_SLOPE_TOL:
        return []
    return [(segment.ys, segment.xs, thickness)]
