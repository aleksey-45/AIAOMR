"""系统切分：把五线组与它下方的 TAB 组配成 `System`（规格 §2.1 R-01..R-08）。

输入是一张已转成灰度的页面数组，输出 `System` 列表：每个系统记下五线谱带、
TAB 带、TAB 各弦的 y 坐标。这里**不**做任何语义判断：不认音符、不认谱号。

两条关键经验（都来自旧项目，见 `docs/spec-v3.md` §1.7）：

- 阈值是 deg（谱线间距）的倍数，不是绝对像素；
- 短末行不能按整页宽度判断覆盖率，要看它自己的墨迹宽度。

这是**唯一**把五线组和 TAB 组配成 `System` 的地方：`staff/` 与 `tab/` 各自只认
自己的线组，配对的条件（纵向间隔、线距比例、宽度）全在本文件里。
"""

from __future__ import annotations

import numpy as np

from ...kernel.contracts import System
from .preprocess import LineRun, ink_extents, line_runs
from .staff.lines import StaffGroup, find_staff_group
from .tab.lines import TabGroup, find_tab_group

# R-02：TAB 线组与上方五线组的纵向间隔范围，单位 deg。
_TAB_GAP_MIN_DEG = 2.0
_TAB_GAP_MAX_DEG = 20.0
# R-02：TAB 线距必须大于谱线距的这么多倍，否则两组线分不清是哪个带。
_TAB_SPACING_RATIO = 1.2


def _find_tab(runs: list[LineRun], note: StaffGroup) -> TabGroup | None:
    """从五线组下方开始，找第一个配得上的 TAB 组。"""
    cursor = note.start + 5
    while cursor < len(runs):
        gap = runs[cursor].row - note.bottom
        if gap > _TAB_GAP_MAX_DEG * note.spacing:
            # 间隔已经超过上限：再往下只会更远，直接收手。
            break
        tab = find_tab_group(
            runs,
            cursor,
            min_spacing=_TAB_SPACING_RATIO * note.spacing,
            min_gap=_TAB_GAP_MIN_DEG * note.spacing,
            max_gap=_TAB_GAP_MAX_DEG * note.spacing,
            above=note.bottom,
        )
        if tab is not None:
            return tab
        cursor += 1
    return None


def pair_systems(
    runs: list[LineRun],
    page_width: int,
    min_w: int,
    extents: list[int] | None = None,
) -> list[tuple[int, int, int, int, int]]:
    """把等距的五线谱线组与它下方的 TAB 线组配对。

    返回 `(note_top, note_bottom, tab_top, tab_bottom, tab_count)`，坐标是 y。
    配对条件：TAB 线组与谱线组的纵向间隔在 2–20 倍 deg 之间，TAB 线距 > 1.2 倍谱线距。
    `min_w` 是系统最小横向墨迹宽度：给了 `extents` 就按它过滤，短末行不会被误杀。
    """
    systems: list[tuple[int, int, int, int, int]] = []
    index = 0
    while index + 4 < len(runs):
        note = find_staff_group(runs, index)
        if note is None:
            index += 1
            continue

        tab = _find_tab(runs, note)
        if tab is None:
            index += 1
            continue

        if extents is not None:
            width = min(runs[index].extent, runs[tab.start].extent)
            if width < min_w:
                index += 1
                continue
        systems.append((note.top, note.bottom, tab.top, tab.bottom, tab.count))
        index = tab.start + tab.count
    return systems


def find_systems(
    arr: np.ndarray,
    page_width: int,
    page_index: int = 0,
    min_w: int | None = None,
    frac: float = 0.60,
    *,
    cut: float | None = None,
) -> list[System]:
    """整页 → `System` 列表。`min_w` 默认取页宽的 10%。

    `cut` 是页面行分割阈值：给了就透传、整页只算一次（`page.py::locate_page`）；缺省时按旧逻辑自己算。"""
    if arr.ndim != 2:
        raise ValueError("find_systems 需要二维灰度数组")
    if min_w is None:
        min_w = max(20, int(page_width * 0.10))

    runs = line_runs(arr, frac=frac, cut=cut)
    if not runs:
        return []

    # 线上每一行的墨迹跨度；配对时拿五线组首线与 TAB 组首线两行去比短末行。
    extents = ink_extents(arr, cut=cut)
    centers = [run.row for run in runs]

    systems: list[System] = []
    for system_id, (note_top, note_bottom, tab_top, tab_bottom, tab_count) in enumerate(
        pair_systems(runs, page_width, min_w, extents=extents), start=1
    ):
        # 五条谱线与 TAB 各弦的 y 坐标，顺序自上而下：五线谱的线位置是"按线定音高"的
        # 唯一依据，TAB 线（对应 stringCount..1）是提示词与数字扫描用的。
        staff_start = centers.index(int(note_top))
        staff_lines = [float(y) for y in centers[staff_start : staff_start + 5]]
        tab_start = centers.index(int(tab_top))
        tab_lines = [float(y) for y in centers[tab_start : tab_start + tab_count]]
        systems.append(
            System(
                id=system_id,
                page=page_index,
                y0=float(note_top),
                y1=float(note_bottom),
                staffLines=staff_lines,
                tabY0=float(tab_top),
                tabY1=float(tab_bottom),
                tabLines=tab_lines,
                measures=[],
                headerX0=0.0,
                headerX1=float(page_width),
            )
        )
    return systems
