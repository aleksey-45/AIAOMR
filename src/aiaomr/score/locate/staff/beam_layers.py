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
    BEAM_MAX_LAYERS,
    BEAM_ROW_GAP_DEG,
    BEAM_WHITE_SUPPORT,
    Segment,
)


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
            bridged = gap <= 1 or gap <= gap_limit
            if not bridged and gap > 1:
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


def column_stroke_layers(
    segment: Segment,
    deg: float,
    line_rows_set: set[int],
    min_thickness: float,
    max_thickness: float,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """按列方向白缝证据分层；返回每层 (ys, xs, 厚度 px)，证据不足返回空。

    空 = 单层（由 `layer_candidates` 兜底）；只有 `legal_layer_count` 判出 ≥2 层
    且每层厚度在梁厚带内才返回多层，否则不拆。
    """
    column_x, column_runs = column_bands(segment, deg, line_rows_set)
    if not column_runs:
        return []
    layer_count = legal_layer_count(column_runs)
    if layer_count < 2:
        return []
    layer_y: list[list[float]] = [[] for _ in range(layer_count)]
    layer_x: list[list[float]] = [[] for _ in range(layer_count)]
    for x_value, bands in zip(column_x, column_runs):
        if len(bands) != layer_count:
            continue
        for index, band in enumerate(bands):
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


def layer_candidates(
    segment: Segment,
    deg: float,
    min_thickness: float,
    max_thickness: float,
    expected_thickness: float,
    line_rows_set: set[int] | None = None,
) -> list[tuple[np.ndarray, np.ndarray, float]]:
    """一个候选段拆成 1-N 层，返回每层 (ys, xs, 厚度 px)。

    只认白缝证据（见 `column_stroke_layers`）：没有 ≥2 层的合法证据就是单层，
    不再用整段厚度倍数猜叠层（单梁与紧贴双梁厚度差 <1.5 px，猜不成立）。
    厚度带只用于校验多层；单层兜底要求厚度 ≥ 梁厚下限——过薄的碎片（文字/杂线）
    不是梁；上限不卡，扫描件单梁可略超带（bar40 实测 4.55×符干厚）。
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
    if line_rows_set is not None and thickness >= min_thickness:
        return [(segment.ys, segment.xs, thickness)]
    return []
