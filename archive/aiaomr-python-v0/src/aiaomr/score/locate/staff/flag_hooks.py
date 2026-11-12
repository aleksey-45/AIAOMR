"""符尾结构计数：行内笔画段/多段行支持、纵向笔画层（从 flags.py 拆出的纯函数）。"""

from __future__ import annotations

import numpy as np


def row_runs(flag: np.ndarray, *, min_run: int) -> tuple[int, int]:
    """逐行数横向笔画段数，返回 (最大值, 出现 ≥2 段的行的支持数)。"""
    best = 0
    support = 0
    for row in flag:
        runs = 0
        length = 0
        for value in row:
            if value:
                length += 1
            else:
                if length >= min_run:
                    runs += 1
                length = 0
        if length >= min_run:
            runs += 1
        if runs >= 2:
            support += 1
        best = max(best, runs)
    return best, support


def column_layers(flag: np.ndarray, staff_region: np.ndarray,
                  *, min_rows: int, min_support: int) -> int:
    """逐列数纵向笔画层数，取"至少 `min_support` 列支持"的最大值。"""
    counts: list[int] = []
    for column in flag.T:
        rows = np.flatnonzero(column)
        if rows.size == 0:
            continue
        strokes = [[int(rows[0])]]
        for previous, current in zip(rows, rows[1:]):
            bridged = bool(staff_region[previous + 1: current].all())
            if current - previous == 1 or bridged:
                strokes[-1].append(int(current))
            else:
                strokes.append([int(current)])
        counts.append(sum(1 for stroke in strokes
                          if stroke[-1] - stroke[0] + 1 >= min_rows))
    if not counts:
        return 0
    histogram: dict[int, int] = {}
    for value in counts:
        histogram[value] = histogram.get(value, 0) + 1
    supported = [value for value, count in histogram.items() if count >= min_support]
    return max(supported) if supported else 0


__all__ = ["column_layers", "row_runs"]
