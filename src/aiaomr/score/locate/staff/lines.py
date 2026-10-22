"""五线谱组：从横向墨线里认出"五条等距的线"（规格 §2.1 R-02）。

只做几何判断，不认谱号、不认线数以外的任何语义。
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from ..preprocess import LineRun

# 五条谱线等距容差：线距的 ±25%。
_SPACING_TOL = 0.25
# 五线谱固定是五条线。
_STAFF_LINES = 5


@dataclass(frozen=True)
class StaffGroup:
    """一组五线谱线：`start` 是首线在 runs 里的下标，`top`/`bottom` 是首末线的 y。"""

    start: int
    top: int
    bottom: int
    spacing: float


def _uniform_spacing(runs: list[LineRun], start: int, count: int, tol: float) -> float | None:
    """`runs[start:start+count]` 是否等距；是则返回线距（中位数），否则 None。"""
    if start + count > len(runs):
        return None
    centers = [run.row for run in runs[start : start + count]]
    gaps = [centers[k + 1] - centers[k] for k in range(count - 1)]
    median = float(np.median(gaps))
    if median <= 0:
        return None
    if all(abs(gap - median) <= tol * median for gap in gaps):
        return median
    return None


def find_staff_group(runs: list[LineRun], start: int, tol: float = _SPACING_TOL) -> StaffGroup | None:
    """`runs[start:start+5]` 是不是一组五线谱线；是则返回它，否则 None。"""
    spacing = _uniform_spacing(runs, start, _STAFF_LINES, tol)
    if spacing is None:
        return None
    return StaffGroup(
        start=start,
        top=runs[start].row,
        bottom=runs[start + _STAFF_LINES - 1].row,
        spacing=spacing,
    )
