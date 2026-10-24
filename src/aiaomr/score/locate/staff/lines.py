"""五线谱组：从横向墨线里认出"五条等距的线"（规格 §2.1 R-02）。

只做几何判断，不认谱号、不认线数以外的任何语义。后半部分负责 R-12 加线感知动态带
用的"谱线外短横加线"检测：只认五线谱带外面、长度 1.5–3.0 格、纵向 2–6 行、相邻行
x 区间重叠 ≥60% 的孤立短横线；谱线本身、五线内的横梁/休止横条、粗条与文字笔画都排除
在区域/长度/厚度之外。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass

import numpy as np

from ..preprocess import LineRun, adaptive_cut

# 五条谱线等距容差：线距的 ±25%。
_SPACING_TOL = 0.25
# 五线谱固定是五条线。
_STAFF_LINES = 5

# ---- §5.2 待登记的固定常量（R-12 的动态扫描带）--------------------------------
# 谱线外搜索区：离谱线 0.4–8.5 格（0.4 格内边距把谱线自己的抗锯齿排除掉）。
_LEDGER_REGION_DEG = 8.5
_LEDGER_INNER_GAP_DEG = 0.4
# 单行连续暗段长度 1.5–3.0 格（600dpi 实测一根加线约 2.28 格）。
_LEDGER_MIN_LENGTH_DEG = 1.5
_LEDGER_MAX_LENGTH_DEG = 3.0
# 纵向厚度 2–6 行（600dpi 实测 2–6 行，合 0.06–0.17 格；单行墨线是抗锯齿，不成横线）。
_LEDGER_MIN_THICKNESS_DEG = 0.06
_LEDGER_MAX_THICKNESS_DEG = 0.17
_LEDGER_MIN_ROWS = 2
# 相邻行的 x 区间至少重叠 60%（同一条加线在抗锯齿下逐行缩短）。
_LEDGER_ROW_OVERLAP = 0.60


@dataclass(frozen=True)
class StaffGroup:
    """一组五线谱线：`start` 是首线在 runs 里的下标，`top`/`bottom` 是首末线的 y。"""

    start: int
    top: int
    bottom: int
    spacing: float


@dataclass(frozen=True)
class LedgerLine:
    """一根谱线外短横加线：中心行 y 与 x 跨度 `[x0, x1]`（图像坐标，闭区间）。"""

    y: float
    x0: int
    x1: int


@dataclass
class _LedgerRun:
    """逐行合并中的一根候选加线（起点行、最近一行、x 跨度与最近一行的段长）。"""

    y_first: int
    y_last: int
    x0: int
    x1: int
    last_length: int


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


def _all_runs(region: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """整块布尔区域里所有连续 True 段的 (行号, 起点, 终点) —— 终点是开区间。

    一次向量化取全区域的 run 起止（每行内起点/终点按 x 升序成对出现），避免逐像素
    Python 循环；短横加线检测只用长度落在窄区间里的段。
    """
    padded = np.zeros((region.shape[0], region.shape[1] + 2), dtype=bool)
    padded[:, 1:-1] = region
    start_rows, starts = np.nonzero(padded[:, 1:] & ~padded[:, :-1])
    end_rows, ends = np.nonzero(~padded[:, 1:] & padded[:, :-1])
    return start_rows, starts, ends


def _ledger_runs(
    region: np.ndarray,
    x_offset: int,
    y_offset: int,
    min_length: int,
    max_length: int,
    min_rows: int,
    max_rows: int,
) -> list[LedgerLine]:
    """在一条谱线外区域里按行段合并短横加线；`region[y, x]` 对应图像 `(x_offset+x, y_offset+y)`。"""
    rows, starts, ends = _all_runs(region)
    lengths = ends - starts
    keep = (lengths >= min_length) & (lengths <= max_length)
    if not keep.any():
        return []
    rows = rows[keep]
    starts = starts[keep]
    ends = ends[keep]
    runs: list[_LedgerRun] = []
    for row, x0, end in zip(rows.tolist(), starts.tolist(), ends.tolist()):
        y = y_offset + row
        x1 = x_offset + end - 1
        x0 = x_offset + x0
        length = x1 - x0 + 1
        match: int | None = None
        for index, run in enumerate(runs):
            if run.y_last != y - 1:
                continue
            overlap = min(run.x1, x1) - max(run.x0, x0)
            if overlap >= _LEDGER_ROW_OVERLAP * min(run.last_length, length):
                match = index
                break
        if match is None:
            runs.append(_LedgerRun(y_first=y, y_last=y, x0=x0, x1=x1, last_length=length))
            continue
        run = runs[match]
        run.y_last = y
        run.x0 = min(run.x0, x0)
        run.x1 = max(run.x1, x1)
        run.last_length = length
    return [
        LedgerLine(y=(run.y_first + run.y_last) / 2.0, x0=run.x0, x1=run.x1)
        for run in runs
        if min_rows <= run.y_last - run.y_first + 1 <= max_rows
    ]


def find_ledger_lines(
    arr: np.ndarray,
    staff_lines: Sequence[float],
    deg: float,
    x0: int | None = None,
    x1: int | None = None,
    cut: float | None = None,
    tab_top: float | None = None,
) -> list[LedgerLine]:
    """找出五线谱带上方/下方的短横加线（R-12 加线感知动态带）。

    `arr` 是灰度图；`staff_lines` 是自上而下的五条谱线 y；`deg` 是谱线间距。
    只扫谱线外 `[top-8.5deg, top-0.4deg]` 与 `[bottom+0.4deg, bottom+8.5deg]` 两个
    区域，`x0`/`x1` 限定内容区（谱号区、页边文字不进来）。传了 `tab_top`（本系统 TAB
    带首线 y）时下方区域在 TAB 带之前截断：谱线下方 8.5 格里有 4 格是 TAB 带，TAB 线
    被数字切出来的短段不是加线。`cut` 是二值化阈值，不传就按页面自身亮度算。
    返回按 y 升序的加线；没有加线返回空列表。
    """
    if deg <= 0 or len(staff_lines) < 2 or arr.ndim != 2:
        return []
    height, width = arr.shape
    left = 0 if x0 is None else max(0, int(x0))
    right = width if x1 is None else min(width, int(x1))
    if right <= left:
        return []
    if cut is None:
        cut = adaptive_cut(arr)
    top = float(staff_lines[0])
    bottom = float(staff_lines[-1])
    min_length = max(1, int(round(_LEDGER_MIN_LENGTH_DEG * deg)))
    max_length = max(min_length, int(round(_LEDGER_MAX_LENGTH_DEG * deg)))
    min_rows = max(_LEDGER_MIN_ROWS, int(round(_LEDGER_MIN_THICKNESS_DEG * deg)))
    max_rows = max(min_rows, int(round(_LEDGER_MAX_THICKNESS_DEG * deg)))

    below_end = bottom + _LEDGER_REGION_DEG * deg
    if tab_top is not None and tab_top > bottom:
        # 下方区域止于 TAB 带首线之前：TAB 线的短段不是加线。
        below_end = min(below_end, tab_top - _LEDGER_INNER_GAP_DEG * deg)
    lines: list[LedgerLine] = []
    for y_start, y_end in (
        (top - _LEDGER_REGION_DEG * deg, top - _LEDGER_INNER_GAP_DEG * deg),
        (bottom + _LEDGER_INNER_GAP_DEG * deg, below_end),
    ):
        row0 = max(0, int(np.floor(y_start)))
        row1 = min(height, int(np.ceil(y_end)))
        if row1 <= row0:
            continue
        region = arr[row0:row1, left:right] < cut
        lines.extend(
            _ledger_runs(region, left, row0, min_length, max_length, min_rows, max_rows)
        )
    lines.sort(key=lambda line: line.y)
    return lines
