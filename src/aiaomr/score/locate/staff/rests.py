"""休止字形候选：去谱线后按连通域 + 碎片合并判字形类别（R-19）。

候选生成（`find_rests`）与冲突裁决（`settle_rests`）分开：`find_rests` 只做字形分类，
不接收符头/符干/横梁；高置信休止字形的框交给 `find_noteheads(..., exclude=)` 屏蔽，其余
候选等结构都检出后再由 `settle_rests` 按类别裁决。只交字形类别与 bbox（`RestMark`），
不判时值；`kind` 认不准给 `unknown`，**禁止猜**。多小节休止条（`bar`）单独先判。

实现拆到 `rest_types.py`（数据模型）与 `rest_settle.py`（冲突裁决）；本模块继续
re-export 全部公开/私有名字，规格 §5.2 的 `rests.py::_REST_*` 引用保持成立。
"""

from __future__ import annotations

from bisect import bisect_left, bisect_right

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .raster import band
from .rest_settle import (
    REST_HEAD_CLEAR_DEG as _REST_HEAD_CLEAR_DEG,
    REST_STRUCTURE_CLEAR_DEG as _REST_STRUCTURE_CLEAR_DEG,
    head_overlap as _is_head_overlap,
    near_structure as _near_structure,
    settle_rests,
)
from .rest_types import (
    CONFIDENT_REST_KINDS as _CONFIDENT_REST_KINDS,
    Glyph as _Glyph,
    RestKind,
    RestMark,
    exclusion_boxes,
    rest_box as _rest_box,
)

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 休止检测带：首线 −0.5 格 到 末线 +0.5 格（休止都在五线内；宽外拓会把谱表上方的
# 印刷小节号/文字带进来）；有 TAB 时下界再让开 1.0 格（R-19）。
_REST_BAND_PAD_DEG = 0.5
_REST_TAB_PAD_DEG = 1.0
# 字形尺寸：高 1.0-3.6 格、宽 0.35-1.7 格、面积 ≥0.02 格²（R-19）。
_REST_H_DEG = (1.0, 3.6)
_REST_W_DEG = (0.35, 1.7)
_REST_MIN_AREA_DEG2 = 0.02
# 被谱线切断的碎片：x 重叠 ≥45%、纵向间隙 ≤0.60 格 就合并（R-19）。
_REST_MERGE_OVERLAP = 0.45
_REST_MERGE_GAP_DEG = 0.60
# 贴线判定容差（半休止坐在线上、全休止挂在线上）（R-19）。
_REST_LINE_SNAP_DEG = 0.30
# 矩形休止：宽 0.8-1.6 格、高 0.18-0.60 格、填充 ≥0.85、宽高比 ≥2.0（R-19）。
# 高上限 0.60 格：本页半休止实测 19 px（0.54 格）；宽高比 2.0：实测 41/19 = 2.16。
_REST_RECT_W_DEG = (0.8, 1.6)
_REST_RECT_H_DEG = (0.18, 0.60)
# 填充下限 0.82：整小节休止的 bbox 含被擦谱线行，实测 40×21 px 块填充 0.845
#（半休止仍 ≈1.0）；旧 0.85 只差 0.005 就把整小节休止漏检。
_REST_RECT_FILL_MIN = 0.82
# 宽高比下限 1.8：半休止实测 41/19=2.16，全休止 40/21≈1.9（ND p3 bar69 的整小节休止），
# 旧 2.0 会把后者漏掉；矩形要同时过填充与贴线两道，放宽到 1.8 不会放进梁片。
_REST_RECT_ASPECT_MIN = 1.8
# 四分休止（squiggle）：高 ≥2.0 格且高宽比 ≥1.30（R-19 的"高宽比"口径；
# 八分休止只有 1.6-1.8 格高，靠高度先分开）。
_REST_SQUIGGLE_H_DEG = 2.0
_REST_QUARTER_ASPECT_MIN = 1.30
# 钩数：最左墨迹相对主体左缘凸出 ≥0.30 格的连续行段数；同一钩的行段允许间隔 ≤2 行（R-19）。
_REST_HOOK_PROTRUDE = 0.30
_REST_HOOK_ROW_GAP_PX = 2
# 多小节休止条：贯穿 ≥50% 小节宽、高 ≤2.5 格（R-19；本页休止条带两端竖衬线，
# 整块 627 px 宽 ≈ 0.55 小节宽、高 69 px ≈ 1.94 格，计划里的 0.60/0.6 太紧）。
_REST_BAR_WIDTH_RATIO = 0.50
_REST_BAR_H_DEG = 2.5
# 有"长竖直笔画"的候选是符干/带干的符号（八分音符的干+符尾会被连成一块）：
# 连续 ≥3 列、每列墨迹（≤0.60 格间隙合并后）占块高 ≥80%、且相邻列的行程首尾都只差
# ≤1 px → 是一条竖直笔画（斜笔画每列都会上下错开）。真图八分音符的干+尾块：5 列完全相同的 88 行长行程。
_REST_STEM_MIN_COLUMNS = 3
_REST_STEM_COLUMN_FILL = 0.80
_REST_STEM_ALIGN_PX = 0
# 休止字形必须落在五线之内（外边再放宽 0.30 格）：跨出谱表的弧线/文字不是休止（R-19）。
_REST_INSIDE_PAD_DEG = 0.30
# unknown 只保留宽 ≥0.60 格的块：更窄的竖条/旗笔画（ND 实测旗宽 0.48 格）不是休止字形，
# 报 unknown 会变成假拍（ND m25/27/48 的 symbols_unknown 就是它）。
_REST_UNKNOWN_MIN_W_DEG = 0.60
# 已知谱线行只忽略线中心上下各 1 px（R-19）。
_REST_LINE_ROW_PAD_PX = 1
# 细直斜线（滑弦/连音斜标）不是休止：主轴与水平夹角 30–75°（休止字形实测 85–86°）、
# 墨迹贴主轴 ≤0.12 格、长度 ≥0.9 格。六兆年 m31 等小节的斜标 bbox 42×43 px、53°，
# 曾被 `_hook_bands` 数成 2 钩的 16 分休止，使小节时值假 overfilled（R-19 负样本）。
_REST_SLASH_ANGLE_DEG = (30.0, 75.0)
_REST_SLASH_STRAIGHT_DEG = 0.12
_REST_SLASH_MIN_LEN_DEG = 0.9


def _staff_line_rows(system: System, shape: tuple[int, int]) -> np.ndarray:
    """已知谱线行（只忽略这 1-3 行，不用"整行覆盖"判据——多小节休止条本身就能横跨大半个带）。"""
    height = shape[0]
    rows: set[int] = set()
    for line in system.staffLines:
        center = int(round(float(line)))
        for row in range(center - _REST_LINE_ROW_PAD_PX, center + _REST_LINE_ROW_PAD_PX + 1):
            if 0 <= row < height:
                rows.add(row)
    return np.array(sorted(rows), dtype=int)


def _components(mask: np.ndarray, y0: int, x0: int) -> list[_Glyph]:
    """连通域 → 碎片；只扫每个连通域自己的 bbox（旧实现对整张 mask 逐层 nonzero）。"""
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(
        mask, connectivity=8)
    glyphs: list[_Glyph] = []
    for index in range(1, count):
        left = int(stats[index, cv2.CC_STAT_LEFT])
        top = int(stats[index, cv2.CC_STAT_TOP])
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        ys, xs = np.nonzero(labels[top:top + height, left:left + width] == index)
        glyphs.append(_Glyph(
            ys=ys.astype(np.float64) + (y0 + top),
            xs=xs.astype(np.float64) + (x0 + left),
        ))
    return glyphs


def _first_mergeable(glyphs: list[_Glyph], gap_limit: float) -> tuple[int, int] | None:
    """按原贪心口径（i 升序、j 升序）找第一对可合并碎片；x 不相邻的成对直接剪掉。"""
    count = len(glyphs)
    if count < 2:
        return None
    by_x0 = sorted(range(count), key=lambda index: glyphs[index].x0)
    x0_sorted = [glyphs[index].x0 for index in by_x0]
    by_x1 = sorted(range(count), key=lambda index: glyphs[index].x1)
    x1_sorted = [glyphs[index].x1 for index in by_x1]
    for i in range(count):
        first = glyphs[i]
        candidates = set(by_x0[:bisect_right(x0_sorted, first.x1)])
        candidates &= set(by_x1[bisect_left(x1_sorted, first.x0):])
        for j in sorted(candidates):
            if j <= i:
                continue
            second = glyphs[j]
            overlap = min(first.x1, second.x1) - max(first.x0, second.x0) + 1.0
            if overlap < _REST_MERGE_OVERLAP * min(first.width, second.width):
                continue
            gap = max(first.top, second.top) - min(first.bottom, second.bottom) - 1.0
            if gap > gap_limit:
                continue
            return i, j
    return None


def _merge_fragments(glyphs: list[_Glyph], deg: float) -> list[_Glyph]:
    """合并被谱线切断的碎片：x 重叠 ≥45%、纵向间隙 ≤0.60 格。保持原贪心顺序。"""
    merged = list(glyphs)
    gap_limit = _REST_MERGE_GAP_DEG * deg
    while True:
        pair = _first_mergeable(merged, gap_limit)
        if pair is None:
            return merged
        i, j = pair
        first, second = merged[i], merged[j]
        merged[i] = _Glyph(
            ys=np.concatenate([first.ys, second.ys]),
            xs=np.concatenate([first.xs, second.xs]),
        )
        merged.pop(j)


def _nearest_line_distance(edge: float, lines: list[float]) -> float:
    return min(abs(edge - line) for line in lines)


def _hook_bands(glyph: _Glyph, deg: float) -> int:
    """最左墨迹相对主体左缘凸出 ≥0.30 格的连续行段数（= 钩数）。"""
    top = int(round(glyph.top))
    bottom = int(round(glyph.bottom))
    left_edges: dict[int, float] = {}
    for row in range(top, bottom + 1):
        row_xs = glyph.xs[glyph.ys == row]
        if len(row_xs):
            left_edges[row] = float(row_xs.min())
    if not left_edges:
        return 0
    body = float(np.median(list(left_edges.values())))
    limit = body - _REST_HOOK_PROTRUDE * deg
    protruding = sorted(row for row, edge in left_edges.items() if edge < limit)
    if not protruding:
        return 0
    bands = 1
    for previous, row in zip(protruding, protruding[1:]):
        if row - previous > _REST_HOOK_ROW_GAP_PX:
            bands += 1
    return bands


def _is_slash_stroke(glyph: _Glyph, deg: float) -> bool:
    """细直斜线（滑弦/连音斜标）不是休止：主轴 30–75°、墨迹贴主轴、长度够（R-19）。"""
    if len(glyph.xs) < 5:
        return False
    points = np.column_stack([glyph.xs, glyph.ys]).astype(np.float32)
    vx, vy, x0, y0 = (
        float(value) for value in cv2.fitLine(points, cv2.DIST_L2, 0, 0.01, 0.01).ravel()
    )
    angle = float(np.degrees(np.arctan2(abs(vy), abs(vx))))
    if not (_REST_SLASH_ANGLE_DEG[0] <= angle <= _REST_SLASH_ANGLE_DEG[1]):
        return False
    distance = np.abs((glyph.xs - x0) * (-vy) + (glyph.ys - y0) * vx)
    length = float(np.hypot(glyph.x1 - glyph.x0, glyph.bottom - glyph.top))
    return (float(distance.max()) <= _REST_SLASH_STRAIGHT_DEG * deg
            and length >= _REST_SLASH_MIN_LEN_DEG * deg)


def _has_stem_column(glyph: _Glyph, deg: float) -> bool:
    """块里有没有"符干"：连续 ≥3 列的墨迹行程都够长、且行区间几乎重合（竖直长笔画）。"""
    if glyph.height <= 0:
        return False
    gap = _REST_MERGE_GAP_DEG * deg
    min_run = _REST_STEM_COLUMN_FILL * glyph.height
    columns: list[tuple[float, float, float]] = []
    for column in np.unique(glyph.xs):
        rows = np.sort(glyph.ys[glyph.xs == column])
        start = previous = float(rows[0])
        longest_start, longest_end = start, previous
        longest = 0.0
        for row in rows[1:]:
            row = float(row)
            if row - previous - 1.0 <= gap:
                previous = row
            else:
                if previous - start + 1.0 > longest:
                    longest = previous - start + 1.0
                    longest_start, longest_end = start, previous
                start = previous = row
        if previous - start + 1.0 > longest:
            longest = previous - start + 1.0
            longest_start, longest_end = start, previous
        if longest >= min_run:
            columns.append((float(column), longest_start, longest_end))
    streak = 1
    for index in range(1, len(columns)):
        previous = columns[index - 1]
        current = columns[index]
        if current[0] - previous[0] > 1.0:
            streak = 1
            continue
        aligned = (
            abs(current[1] - previous[1]) <= _REST_STEM_ALIGN_PX
            and abs(current[2] - previous[2]) <= _REST_STEM_ALIGN_PX
        )
        streak = streak + 1 if aligned else 1
        if streak >= _REST_STEM_MIN_COLUMNS:
            return True
    return False


def _classify(
    glyph: _Glyph, lines: list[float], deg: float
) -> tuple[RestKind | None, int | None]:
    """字形分类：`None` = 不像休止（直接丢），`"unknown"` = 像休止但认不准（上层 abstain）。"""
    width, height = glyph.width, glyph.height
    if glyph.area < _REST_MIN_AREA_DEG2 * deg * deg:
        return None, None
    if _is_slash_stroke(glyph, deg):
        # 斜标（滑弦/连音）bbox 可以像钩形休止，但主体是直斜线：不是休止字形。
        return None, None
    fill = glyph.area / (width * height)
    aspect = width / height
    # 矩形休止先判：半/全休止只有 0.5 格高，低于一般休止字形的 1.0 格下限。
    if (
        _REST_RECT_W_DEG[0] * deg <= width <= _REST_RECT_W_DEG[1] * deg
        and _REST_RECT_H_DEG[0] * deg <= height <= _REST_RECT_H_DEG[1] * deg
        and fill >= _REST_RECT_FILL_MIN
        and aspect >= _REST_RECT_ASPECT_MIN
    ):
        # 半休止坐中线（第 3 线）、全休止挂第 4 线；矩形但没贴到该贴的线 = 梁片/碎块，丢掉。
        middle = len(lines) // 2
        if len(lines) >= 3 and _nearest_line_distance(glyph.bottom, [lines[middle]]) \
                <= _REST_LINE_SNAP_DEG * deg:
            return "rect_sits", None
        if len(lines) >= 5 and _nearest_line_distance(glyph.top, [lines[middle - 1]]) \
                <= _REST_LINE_SNAP_DEG * deg:
            return "rect_hangs", None
        return None, None
    if not (
        _REST_H_DEG[0] * deg <= height <= _REST_H_DEG[1] * deg
        and _REST_W_DEG[0] * deg <= width <= _REST_W_DEG[1] * deg
    ):
        return None, None
    if height >= _REST_SQUIGGLE_H_DEG * deg and height / width >= _REST_QUARTER_ASPECT_MIN:
        return "squiggle", None
    hooks = _hook_bands(glyph, deg)
    if 1 <= hooks <= 3:
        return "hook", hooks
    if glyph.width >= _REST_UNKNOWN_MIN_W_DEG * deg:
        return "unknown", None
    return None, None


def find_rests(arr: np.ndarray, system: System, deg: float) -> list[RestMark]:
    """在五线谱带里找休止字形候选，按 x 升序返回（R-19）。

    只做候选生成 + 字形分类：多小节休止条先判（`bar`）；其余按连通域 + 碎片合并 +
    尺寸/形状/贴线分类。**不接收**符头/符干/横梁——冲突裁决在 `settle_rests`，这样
    休止候选先于符头生成（rest-first）。认不准的给 `unknown`（不猜）——上层据此
    abstain，不得当成"没有休止"。
    """
    detect_band = band(system, deg, arr.shape, _REST_BAND_PAD_DEG, _REST_TAB_PAD_DEG)
    if detect_band is None:
        return []
    y0, y1, x0, x1 = detect_band
    dark = (arr < adaptive_cut(arr)).copy()
    dark[_staff_line_rows(system, arr.shape)] = False
    mask = dark[y0:y1, x0:x1].astype(np.uint8)
    if not mask.any():
        return []
    lines = [float(line) for line in system.staffLines]
    marks: list[RestMark] = []
    for glyph in _merge_fragments(_components(mask, y0, x0), deg):
        box = next(
            (candidate for candidate in system.measures
             if candidate.x0 <= (glyph.x0 + glyph.x1) / 2.0 < candidate.x1),
            None,
        )
        if box is not None and glyph.width >= _REST_BAR_WIDTH_RATIO * box.width \
                and glyph.height <= _REST_BAR_H_DEG * deg:
            marks.append(RestMark(
                x=glyph.x0, y=glyph.top, width=glyph.width, height=glyph.height,
                kind="bar", hooks=None,
            ))
            continue
        if glyph.top < lines[0] - _REST_INSIDE_PAD_DEG * deg \
                or glyph.bottom > lines[-1] + _REST_INSIDE_PAD_DEG * deg:
            # 休止字形都在五线内；跨出谱表的弧线/文字（连音弧、歌词）不是休止。
            continue
        kind, hooks = _classify(glyph, lines, deg)
        if kind is None:
            continue
        if kind not in {"rect_sits", "rect_hangs"} and _has_stem_column(glyph, deg):
            # 矩形休止本身就是"实心块"，不能当符干列排除（半休止 5 列等高的实心列）。
            continue
        marks.append(RestMark(
            x=glyph.x0, y=glyph.top, width=glyph.width, height=glyph.height,
            kind=kind, hooks=hooks,
        ))
    marks.sort(key=lambda mark: mark.x)
    return marks
