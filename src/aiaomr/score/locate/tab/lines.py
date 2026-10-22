"""TAB 组：从横向墨线里认出数字谱的那一组线（规格 §2.1 R-02、R-07）。

TAB 带是 4/5/6 条线（对应 4/5/6 根弦），线距比五线谱宽得多，且它必须落在
上方五线组的合理距离内。这里只做几何判断，不认数字、不认弦号。
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from ..preprocess import LineRun

# R-07：TAB 线数只允许是这三种。
TAB_COUNTS = (4, 5, 6)
# TAB 线距的等距容差与五线谱一致：都是"印刷等距"，没有理由放宽。
_TAB_SPACING_TOL = 0.25


@dataclass(frozen=True)
class TabGroup:
    """一组 TAB 线：`start` 是首线在 runs 里的下标，`count` 是线数。"""

    start: int
    count: int
    top: int
    bottom: int
    spacing: float


def _uniform_spacing(runs: list[LineRun], start: int, count: int) -> float | None:
    """`runs[start:start+count]` 是否等距；是则返回线距（中位数），否则 None。"""
    if start + count > len(runs):
        return None
    centers = [run.row for run in runs[start : start + count]]
    gaps = [centers[k + 1] - centers[k] for k in range(count - 1)]
    median = float(np.median(gaps))
    if median <= 0:
        return None
    if all(abs(gap - median) <= _TAB_SPACING_TOL * median for gap in gaps):
        return median
    return None


def find_tab_group(
    runs: list[LineRun],
    start: int,
    min_spacing: float,
    min_gap: float,
    max_gap: float,
    *,
    above: int,
) -> TabGroup | None:
    """`start` 这个游标处是不是一组 TAB 线；是则返回它，否则 None。

    - `above`：上方五线组末线的 y，用来算两带之间的纵向间隔；
    - `min_gap` / `max_gap`：这个间隔的允许范围（单位像素）；
    - `min_spacing`：TAB 线距的下限，低于它说明两组线混在一起、分不清是哪个带。

    线数按 4 → 5 → 6 的顺序试，第一个满足的胜出（顺序不能变：4 线 TAB 的前 4 条线
    本身等距，先试 6 会把它认成 6 线组里缺两条的残线）。
    """
    if start >= len(runs):
        return None
    gap = runs[start].row - above
    if gap < min_gap or gap > max_gap:
        return None
    for count in TAB_COUNTS:
        spacing = _uniform_spacing(runs, start, count)
        if spacing is None or spacing <= min_spacing:
            continue
        return TabGroup(
            start=start,
            count=count,
            top=runs[start].row,
            bottom=runs[start + count - 1].row,
            spacing=spacing,
        )
    return None
