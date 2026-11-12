"""符干列组几何（R-15）：列组 → 符干中心 x / 中心线斜率；视频尺度核心列还原。

视频尺度下短第二梁/斜梁残端会并进列组，用整组算中心会把符干中心拉偏、斜率看成斜梁的；
`core_columns` 按"行程明显长于中位数的列"还原符干列（class-3 在 `find_stems` 里不进入）。
"""

from __future__ import annotations

import numpy as np

#: 视频尺度门控：deg ≤ 该值才做核心列还原（class-3 deg≈35.5 不进入）。
STEM_VIDEO_DEG_MAX = 24.0
#: 视频尺度二次配符头：首轮 |dx| ≤0.85 格失败后，|dx| ≤ 该值（格）且唯一最近干的符头补配。
STEM_ATTACH_RELAX_DX_DEG = 1.10
#: 核心符干列的长度门槛：行程 ≥ 中位列行程 × 该倍数；没有明显长短差时退回全部列。
STEM_CORE_LENGTH_RATIO = 1.5
#: 一行在符干处的横向墨迹跨度 > 该倍数×符干宽（列数）就算宽行，不参与算符干中心线。
STEM_WIDE_ROW_FACTOR = 2.0
#: 视频尺度列合并的第二道门槛：重叠还要超过**较长行程**的这个比例（防 TAB 数字碎片）。
STEM_COL_LONG_RUN_OVERLAP = 0.5


def core_columns(runs: list[tuple[int, int, int]]) -> list[int]:
    """列组里的符干列 x：行程 ≥ 中位数×`STEM_CORE_LENGTH_RATIO` 的列（无长短差退回全部）。"""
    lengths = [bottom - top + 1 for _x, top, bottom in runs]
    median = float(np.median(lengths))
    core = [x for (x, _top, _bottom), length in zip(runs, lengths)
            if length >= STEM_CORE_LENGTH_RATIO * median]
    return core or [x for x, _top, _bottom in runs]


def row_run(dark: np.ndarray, row: int, columns: list[int]) -> tuple[int, int] | None:
    """某一行在列组附近的连续墨迹横向区间；该行无墨返回 None。"""
    column = columns[len(columns) // 2]
    if not dark[row, column]:
        inked = [x for x in columns if dark[row, x]]
        if not inked:
            return None
        column = inked[len(inked) // 2]
    left = column
    while left > 0 and dark[row, left - 1]:
        left -= 1
    right = column
    width = dark.shape[1]
    while right + 1 < width and dark[row, right + 1]:
        right += 1
    return left, right


def centerline_slope(dark: np.ndarray, group: dict,
                     width_columns: int | None = None) -> float | None:
    """符干中心线 dx/dy：只用"窄行"取横向墨迹中心拟合；`width_columns` 是宽行门槛用的符干宽
    （列数，视频尺度=核心列数；不给用整组列宽）。窄行少于 3 行时返回 `None`（不猜）。"""
    span_columns = group["x1"] - group["x0"] + 1
    limit = STEM_WIDE_ROW_FACTOR * (span_columns if width_columns is None else width_columns)
    columns = [run[0] for run in group["runs"]]
    rows: list[int] = []
    centers: list[float] = []
    for row in range(group["top"], group["bottom"] + 1):
        span = row_run(dark, row, columns)
        if span is None:
            continue
        left, right = span
        if right - left + 1 > limit:
            continue
        rows.append(row)
        centers.append((left + right) / 2.0)
    if len(rows) < 3:
        return None
    return float(np.polyfit(np.array(rows, dtype=np.float64),
                            np.array(centers, dtype=np.float64), 1)[0])


def video_stem_geometry(dark: np.ndarray, group: dict) -> tuple[float, float, float | None]:
    """视频尺度列组 → (符干中心 x, 符干宽列数, 中心线斜率)；中心/斜率都只用核心列与窄行。"""
    core = core_columns(group["runs"])
    slope = centerline_slope(dark, group, width_columns=len(core))
    return float(np.median(core)), float(len(core)), slope
