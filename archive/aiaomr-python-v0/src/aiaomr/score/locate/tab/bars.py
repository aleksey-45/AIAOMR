"""找小节线，把系统切成小节（规格 §2.1 R-04 / R-10、§2.4 RD-01）。

小节线只按"在 TAB 带里贯穿"来认：TAB 带里除了小节线没有别的东西会从上到下贯穿，
谱号、拍号、音符、连音线都不会。这样不会被谱号区骗出一条假的系统边线。

反复记号（`|:` / `:|` / `:|:`）的两条竖线间距远小于一个小节，而且系统开头的 `|:`
画在谱号区后面、属于谱面装饰。必须把反复记号当成"一个边界符号"来认，否则：

- 系统开头会切出"谱号岛 + 反复记号缝隙"两个假小节（Клетка 实测 7 个系统各多 2 个）；
- 小节中间的 `:|:` 会切出 18 px 的窄小节。
"""

from __future__ import annotations

import cv2
import numpy as np

from ....kernel.contracts import MeasureBox, System
from .. import preprocess

# 一条竖线要在 TAB 带里覆盖这么多行，才算小节线。
_BAR_COVERAGE = 0.75
# 同一批候选列聚成一个中心的容差。
_COL_MERGE_GAP = 3
# 反复记号/双纵线内部两条竖线的间距上限（单位 deg）。Клетка 实测 18 px / 23.5 px per deg
# = 0.77 deg；四首里最小的真小节是 12.87 deg，所以这个值只可能落在符号内部。
_REPEAT_GAP_DEG = 2.0
# 反复记号圆点的外接框上限与面积下限：Клетка 实测 7×9 px（deg=23.5），合成页 3×3 px（deg=12）。
_REPEAT_DOT_MAX_DEG = 0.8
_REPEAT_DOT_MIN_AREA = 6
# 圆点落在五线谱的第 2、3 间（从 y0 起算 1.5、2.5 个 deg）。
_REPEAT_DOT_ROWS_DEG = (1.5, 2.5)
_REPEAT_DOT_ROW_TOL_DEG = 0.35
# 谱号区宽度 < 0.45×中位小节宽时，该竖线判为系统边线而非小节线（R-04）。
# gallery 实测：系统开头有一对竖线（系统左框装饰 + 系统边线）间隔 30 px，中位小节宽
# 1567 px；旧实现把这对竖线当成两条小节线，切出宽 30 px 的假盒，小节号整体错位。
_HEADER_REGION_RATIO = 0.45


def bar_columns(
    arr: np.ndarray,
    system: System,
    deg: float,
    *,
    cut: float | None = None,
) -> list[int]:
    """返回系统内小节线的 x 坐标（升序，含系统首尾两条）。

    `cut` 是给了就复用的行分割阈值（定位层每页只算一次）；缺省时按旧逻辑自己算。"""
    top = max(0, int(round(system.tabY0)) - 2)
    bottom = min(arr.shape[0], int(round(system.tabY1)) + 3)
    if bottom - top < 4:
        return []
    if cut is None:
        cut = preprocess.adaptive_cut(arr)
    band = arr[top:bottom] < cut
    coverage = band.mean(axis=0)
    columns = np.flatnonzero(coverage > _BAR_COVERAGE)

    groups: list[list[int]] = []
    for column in columns:
        column = int(column)
        if groups and column - groups[-1][-1] <= _COL_MERGE_GAP:
            groups[-1].append(column)
        else:
            groups.append([column])
    centers = [int(round(float(np.mean(group)))) for group in groups]
    if len(centers) < 2:
        return []

    dividers = _collapse_repeats(arr, cut, system, centers, deg)
    dividers = _drop_system_end_decoration(dividers)
    dividers = _drop_multirest_ticks(dividers)
    return _drop_system_start_decoration(dividers)


def _drop_system_end_decoration(centers: list[int]) -> list[int]:
    """R-04 结尾对称：系统结尾近邻竖线对（终止双纵线 `|` `‖`）合成一个边界。

    与开头规则对称：结尾间隔 < `_HEADER_REGION_RATIO` × 中位小节宽时，外侧那条竖线是
    系统右框装饰/终止线外框，去掉它、保留内线作为最后一小节边界，避免切出宽 26 px 的假
    小节（gallery 第 5 页实测，产品 `measureCount` 会多算 1）。只处理系统结尾这一个间隔；
    中位宽用除结尾间隔以外的间隔估，短末行（最后一页只有 1 个小节）时不被它自己带偏。
    """
    if len(centers) < 3:
        return centers
    gaps = [right - left for left, right in zip(centers, centers[1:])]
    reference = gaps[:-1] if len(gaps) > 1 else gaps
    median = float(np.median(reference))
    if median <= 0:
        return centers
    if centers[-1] - centers[-2] < _HEADER_REGION_RATIO * median:
        return centers[:-1]
    return centers


def _drop_system_start_decoration(centers: list[int]) -> list[int]:
    """R-04：系统开头 谱号区两条竖线的间距过窄时，第一条是系统左框装饰、不是小节线。

    只处理系统开头这一个间隔（`centers[0]..centers[1]`）；中间/结尾的窄间隔交给
    `_drop_multirest_ticks`，避免把真实窄小节并掉。判别阈值按"中位小节宽"表达
    （0.45×中位间隔），不写绝对像素。中位宽用除候选首间隔以外的间隔来估——短末行
    （最后一页只有 1 个小节）只有 3 个间隔时，把候选首间隔算进中位数会被它自己带偏。
    """
    if len(centers) < 3:
        return centers
    gaps = [right - left for left, right in zip(centers, centers[1:])]
    reference = gaps[1:] if len(gaps) > 1 else gaps
    median = float(np.median(reference))
    if median <= 0:
        return centers
    if centers[1] - centers[0] < _HEADER_REGION_RATIO * median:
        return centers[1:]
    return centers


def _repeat_kind(
    arr: np.ndarray,
    cut: float,
    system: System,
    lines: list[int],
    deg: float,
) -> str | None:
    """这个竖线簇是不是反复记号；圆点在右 = `|:`，在左 = `:|`，两侧都有 = `:|:`。"""
    reach = int(round(1.2 * deg))
    first, last = int(round(lines[0])), int(round(lines[-1]))
    dots_right = _has_repeat_dots(arr, cut, system, last + 1, last + 1 + reach, deg)
    dots_left = _has_repeat_dots(arr, cut, system, first - 1 - reach, first - 1, deg)
    if dots_right and dots_left:
        return "both"
    if dots_right:
        return "start"
    if dots_left:
        return "end"
    return None


def _has_repeat_dots(
    arr: np.ndarray,
    cut: float,
    system: System,
    x0: int,
    x1: int,
    deg: float,
) -> bool:
    """窗口里有没有两个反复记号圆点：小连通域，落在第 2、3 间两个高度上。"""
    y0 = max(0, int(round(system.y0)))
    y1 = min(arr.shape[0], int(round(system.y1)))
    x0 = max(0, int(round(x0)))
    x1 = min(arr.shape[1], int(round(x1)))
    if x1 - x0 < 2 or y1 - y0 < 4:
        return False
    mask = (arr[y0:y1, x0:x1] < cut).astype(np.uint8)
    count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    max_side = _REPEAT_DOT_MAX_DEG * deg
    rows = [row_deg * deg for row_deg in _REPEAT_DOT_ROWS_DEG]
    tolerance = _REPEAT_DOT_ROW_TOL_DEG * deg
    dots = 0
    for index in range(1, count):
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        area = int(stats[index, cv2.CC_STAT_AREA])
        if width > max_side or height > max_side or area < _REPEAT_DOT_MIN_AREA:
            continue
        center_y = float(stats[index, cv2.CC_STAT_TOP]) + height / 2.0
        if any(abs(center_y - row) <= tolerance for row in rows):
            dots += 1
    return dots >= 2


def _collapse_repeats(
    arr: np.ndarray,
    cut: float,
    system: System,
    columns: list[int],
    deg: float,
) -> list[int]:
    """把反复记号的多条竖线合成为一条边界；系统开头的 `|:` 不算边界。"""
    threshold = _REPEAT_GAP_DEG * deg
    clusters: list[list[int]] = []
    for column in columns:
        if clusters and column - clusters[-1][-1] <= threshold:
            clusters[-1].append(column)
        else:
            clusters.append([column])

    dividers: list[int] = []
    for index, cluster in enumerate(clusters):
        if len(cluster) == 1:
            dividers.append(cluster[0])
            continue
        kind = _repeat_kind(arr, cut, system, cluster, deg)
        if kind is None:
            # 不是反复记号：保持原样，交给后面的多小节休止过滤处理。
            dividers.extend(cluster)
            continue
        if kind == "start" and index == 1:
            # 系统第一个边界就是 |:：它是谱号区后面的谱面装饰，小节从系统左端算到这里之后。
            continue
        if kind == "start":
            dividers.append(cluster[-1])
        elif kind == "end":
            dividers.append(cluster[0])
        else:
            dividers.append(int(round(float(np.mean(cluster)))))
    return dividers


def _drop_multirest_ticks(centers: list[int]) -> list[int]:
    """多小节休止条的两端短竖线也会贯穿 TAB 带；离下一条线不到半小节宽的，当噪声去掉。

    判哪条是噪声：它离上一条够远、离下一条太近，那它就是休止条的端头。
    """
    gaps = [right - left for left, right in zip(centers, centers[1:])]
    half = 0.5 * float(np.median(gaps))
    kept = [centers[0]]
    index = 1
    while index < len(centers):
        too_close_to_next = index + 1 < len(centers) and centers[index + 1] - centers[index] < half
        far_from_kept = centers[index] - kept[-1] >= half
        if too_close_to_next and far_from_kept:
            index += 1  # 当前这条是噪声，下一条才是真小节线
            continue
        kept.append(centers[index])
        index += 1
    return kept


def find_bars(
    arr: np.ndarray,
    system: System,
    deg: float,
    *,
    cut: float | None = None,
) -> list[MeasureBox]:
    """系统 → 小节框列表。

    `cut` 是给了就透传的行分割阈值（定位层每页只算一次）；缺省时按旧逻辑自己算。
    第一个小节从系统首条竖线之后的谱号区开始，所以"谱号区"并进第一小节，
    不会凭空多出一个小节（评审重点之一，R-04）。
    """
    columns = bar_columns(arr, system, deg, cut=cut)
    boxes: list[MeasureBox] = []
    for index, (left, right) in enumerate(zip(columns, columns[1:]), start=1):
        boxes.append(
            MeasureBox(
                index=index,
                printed=None,
                x0=float(left),
                x1=float(right),
                width=float(right - left),
            )
        )
    return boxes
