"""符尾钩数候选：只在没有横梁入射的符干自由端窗口里数钩（R-17）。

符尾是贴在符干自由端的弯钩字形；窗口里同时可能压着谱线、横梁残片、附点。判据：
先找符干、抹掉谱线行与符干自身列，取窗口里最大的那团墨迹（旗；附点、符头残片都是更小
的独立团），再在旗团内部做**结构性**计数（R-17 补充，跨刻印）：

- 横向：逐行数一段一段的墨迹（每条笔画在一行里是一段）；
- 纵向：逐列数笔画层数（被抹掉的谱线行做桥接，一条笔画至少 2 行、至少 3 列支持）。

NIGHT DANCER 的单钩是一条高而弯的笔画，两种数法都回 1；GP8 的 2/3 钩是几条叠起来的
波浪笔画（钩之间是斜白缝，行方向会同时压中多段、纵向上会分出多层），由任一特征给出钩数。
太扁的团（宽 > 高）是被窗口裁断的横梁残片，不是符尾。判不准返回 `None`（abstain），
**禁止猜**。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import cut_of
from .beams import Beam, incident_counts
from .raster import LINE_ROW_COVERAGE
from .stems import Stem

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 窗口：自由端右侧 0.05-1.40 格、自由端外侧 1.80 格；窗口左界再向符干外让 0.30 格（R-17）。
# 本页实测符尾只在自由端右侧，窗口不向左侧开（换字体若出现左向符尾会漏，见报告 §9）。
_FLAG_DX_DEG = 0.05
_FLAG_WINDOW_DEG = 1.40
_FLAG_DY_DEG = 1.80
_FLAG_STEM_MARGIN_DEG = 0.30
# 一个钩的最小面积 0.06 格²、最小宽 0.15 格、最小高 0.50 格（扁平横段是横梁/谱线残留，
# 真图符尾钩高 1.0-1.3 格）、按行分组的最大行间隙 0.15 格（R-17）。
_FLAG_MIN_AREA_DEG2 = 0.06
_FLAG_MIN_WIDTH_DEG = 0.15
# 最小高 0.50 格：真符尾钩高 1.0-1.3 格；自由端旁的 0.42 格小方点/圆点不是钩（gallery bar38 的假钩）。
_FLAG_MIN_HEIGHT_DEG = 0.50
_FLAG_ROW_MERGE_DEG = 0.15
# 钩数上限 3（R-17）。
_FLAG_MAX_HOOKS = 3
# 旗区朝符干一侧（钩卷向符干那一侧）的长度 = 该符干自身长度的 0.90（R-17 补充）。
# 依据：GP8 实测旗长 / 符干长 = 66%-89%（S02 bar7 的 32 分钩最长 137/157 px = 87%），
# NIGHT DANCER 单钩更短；这条只把窗口开到够长，不参与钩数判定，余量 3%。
_FLAG_FLAG_SIDE_RATIO = 0.90
# 结构性钩数判据（R-17 补充，跨刻印；R-03：一律以格表达，不用绝对像素）：
# 一条笔画至少占 0.056 格（deg=35.5 时 2 行；下限 1 行，1 行是抗锯齿毛刺）；
# 纵向笔画层数至少要有 0.085 格（deg=35.5 时 3 列）的支持，少于它当噪声。
_FLAG_STROKE_MIN_ROWS_DEG = 0.056
_FLAG_STROKE_SUPPORT_COLS_DEG = 0.085


def _stroke_min_rows(deg: float) -> int:
    """一条笔画的最小行数（格 → 行，至少 1 行）。"""
    return max(1, int(round(_FLAG_STROKE_MIN_ROWS_DEG * deg)))


def _stroke_support_cols(deg: float) -> int:
    """一笔画层数需要的最少列支持数（格 → 列，至少 1 列）。"""
    return max(1, int(round(_FLAG_STROKE_SUPPORT_COLS_DEG * deg)))


@dataclass(frozen=True)
class FlagMark:
    """一根符干自由端的符尾候选：钩数（1-3；`None` = 认不准）、模板分、外接框。

    `hooks=0` 表示窗口里没有符尾（四分音符）；`None` 表示有东西但判不出钩数。
    """

    stem: int
    hooks: int | None
    score: float
    bbox: tuple[float, float, float, float]
    # 符尾**墨迹**外接框（`bbox` 是搜索窗）；R-18 用它排除被误当附点的符尾端头。
    ink_bbox: tuple[float, float, float, float] | None = None


def _stem_free_row(ink: np.ndarray, stem_x: int, deg: float, direction: str) -> int | None:
    """窗口里符干列的墨迹范围 → 自由端行号（up 取最上、down 取最下）。"""
    half = max(1, int(round(_FLAG_DX_DEG * deg)))
    columns = ink[:, max(0, stem_x - half) : stem_x + half + 1]
    rows = np.flatnonzero(columns.any(axis=1))
    if rows.size == 0:
        return None
    return int(rows.min()) if direction == "up" else int(rows.max())


def _flag_region(
    window: np.ndarray, stem_x: int, direction: str, deg: float,
    cut: float | None = None,
) -> tuple[np.ndarray, np.ndarray, int, int] | None:
    """清理后的旗区：抹谱线整行、抹符干列，只留符干右侧、自由端朝符干一侧的矩形。

    返回 `(region, staff_region, x_lo, y_lo)`；`staff_region` 是"被抹掉的谱线行"掩码，
    供列方向桥接；`x_lo/y_lo` 是 `region` 在窗口里的左上角偏移。`cut` 给了就按页复用二值化阈值。
    """
    ink = window < cut_of(window, cut)
    if not ink.any():
        return None
    staff = ink.mean(axis=1) >= LINE_ROW_COVERAGE
    ink = ink.copy()
    # 先抹谱线行再找符干自由端：窗口朝符干一侧按符干长度开，可能跨过好几条谱线，
    # 谱线在符干列上的墨迹会把"自由端"拉到线上（R-17 补充）。
    ink[staff] = False
    free = _stem_free_row(ink, stem_x, deg, direction)
    if free is None:
        return None
    erase = max(1, int(round(2 * _FLAG_DX_DEG * deg)))
    ink[:, max(0, stem_x - erase) : stem_x + erase + 1] = False
    height, width = ink.shape
    x_lo = min(width, max(0, stem_x + int(round(_FLAG_DX_DEG * deg))))
    x_hi = min(width, max(0, stem_x + int(round(_FLAG_WINDOW_DEG * deg))) + 1)
    if direction == "up":
        y_lo, y_hi = free, height
    else:
        y_lo, y_hi = 0, free + 1
    if x_hi <= x_lo or y_hi <= y_lo:
        return None
    return ink[y_lo:y_hi, x_lo:x_hi], staff[y_lo:y_hi], x_lo, y_lo


def _largest_flag_blob(
    region: np.ndarray, staff_region: np.ndarray, deg: float, direction: str
) -> np.ndarray | None:
    """旗区里属于旗的那团墨迹（旗从符干自由端起笔；只隔谱线行、列过半重叠的碎块先接回）。

    符干短时符头会落进旗区（它在窗口另一端），附点则是远端的小团；所以先在"贴着自由端
    那一行"的团里挑，再取面积最大的（真图里旗和自由端连着，符头/附点都离得远）。
    """
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(
        region.astype(np.uint8), connectivity=8
    )
    min_area = _FLAG_MIN_AREA_DEG2 * deg * deg
    blobs: list[dict] = []
    for label in range(1, count):
        area = int(stats[label, cv2.CC_STAT_AREA])
        if area < min_area:
            continue
        top = int(stats[label, cv2.CC_STAT_TOP])
        left = int(stats[label, cv2.CC_STAT_LEFT])
        blob_height = int(stats[label, cv2.CC_STAT_HEIGHT])
        blob_width = int(stats[label, cv2.CC_STAT_WIDTH])
        blobs.append({
            "label": label,
            "top": top,
            "bottom": top + blob_height - 1,
            "left": left,
            "right": left + blob_width - 1,
            "width": blob_width,
            "area": area,
        })
    if not blobs:
        return None
    blobs.sort(key=lambda blob: blob["top"])

    def mostly_overlapping(first: dict, second: dict) -> bool:
        overlap = min(first["right"], second["right"]) - max(first["left"], second["left"]) + 1
        return overlap > 0 and 2 * overlap >= min(first["width"], second["width"])

    groups: list[list[dict]] = [[blobs[0]]]
    for blob in blobs[1:]:
        merged = False
        for group in groups:
            last = group[-1]
            if blob["top"] <= last["bottom"]:
                if mostly_overlapping(last, blob):
                    group.append(blob)
                    merged = True
                    break
                continue
            gap_rows = staff_region[last["bottom"] + 1 : blob["top"]]
            if (gap_rows.size == 0 or bool(gap_rows.all())) and mostly_overlapping(last, blob):
                group.append(blob)
                merged = True
                break
        if not merged:
            groups.append([blob])
    anchor = 0 if direction == "up" else region.shape[0] - 1
    near = _FLAG_ROW_MERGE_DEG * deg

    def free_distance(group: list[dict]) -> float:
        return min(
            min(abs(blob["top"] - anchor), abs(blob["bottom"] - anchor))
            for blob in group
        )

    attached = [group for group in groups if free_distance(group) <= near]
    pool = attached or groups
    group = max(
        pool,
        key=lambda items: (sum(blob["area"] for blob in items), -free_distance(items)),
    )
    mask = np.zeros_like(region)
    for blob in group:
        mask |= labels == blob["label"]
    return mask


def _row_runs(flag: np.ndarray, deg: float) -> int:
    """逐行数横向墨迹段数（段宽 ≥ `_FLAG_MIN_WIDTH_DEG` 才算一条笔画），取最大值。"""
    min_run = max(1, int(round(_FLAG_MIN_WIDTH_DEG * deg)))
    best = 0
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
        best = max(best, runs)
    return best


def _column_layers(flag: np.ndarray, staff_region: np.ndarray, deg: float) -> int:
    """逐列数纵向笔画层数，取"至少 `_stroke_support_cols(deg)` 列支持"的最大值。

    笔画被抹掉的谱线行切断时桥接回去（那些行是 `staff_region=True`）；一条笔画至少占
    `_stroke_min_rows(deg)` 行，否则是抗锯齿毛刺。
    """
    counts: list[int] = []
    min_rows = _stroke_min_rows(deg)
    for column in flag.T:
        rows = np.flatnonzero(column)
        if rows.size == 0:
            continue
        strokes = [[int(rows[0])]]
        for previous, current in zip(rows, rows[1:]):
            bridged = bool(staff_region[previous + 1 : current].all())
            if current - previous == 1 or bridged:
                strokes[-1].append(int(current))
            else:
                strokes.append([int(current)])
        good = sum(1 for stroke in strokes if stroke[-1] - stroke[0] + 1 >= min_rows)
        counts.append(good)
    if not counts:
        return 0
    histogram: dict[int, int] = {}
    for value in counts:
        histogram[value] = histogram.get(value, 0) + 1
    min_support = _stroke_support_cols(deg)
    supported = [value for value, count in histogram.items()
                 if count >= min_support]
    return max(supported) if supported else 0


def _structural_hooks(
    region: np.ndarray, staff_region: np.ndarray, deg: float, direction: str
) -> int | None:
    """结构计数：太扁的团当横梁残片 → 0；单钩 → 1；多钩取"行内多段 / 纵向多层"较大者。"""
    flag = _largest_flag_blob(region, staff_region, deg, direction)
    if flag is None:
        return 0
    rows = np.flatnonzero(flag.any(axis=1))
    columns = np.flatnonzero(flag.any(axis=0))
    if rows.size == 0 or columns.size == 0:
        return 0
    height = float(rows.max() - rows.min() + 1)
    width = float(columns.max() - columns.min() + 1)
    if height < _FLAG_MIN_HEIGHT_DEG * deg:
        return 0
    if height < width:
        # 旗是竖长的波浪带；宽 > 高 = 被窗口裁断的斜横梁残片。
        return 0
    runs = _row_runs(flag, deg)
    layers = _column_layers(flag, staff_region, deg)
    if runs == 1:
        return 1
    candidates = [
        value for value in (runs, min(layers, _FLAG_MAX_HOOKS))
        if 1 <= value <= _FLAG_MAX_HOOKS
    ]
    if not candidates:
        return None
    return max(candidates)


def _flag_ink_bbox(
    window: np.ndarray, stem_x: int, direction: str, deg: float,
    cut: float | None = None,
) -> tuple[float, float, float, float] | None:
    """窗口里符尾墨迹（贴自由端的最大墨团）的外接框（窗口局部坐标）。"""
    cleaned = _flag_region(window, stem_x, direction, deg, cut=cut)
    if cleaned is None:
        return None
    region, staff_region, x_lo, y_lo = cleaned
    blob = _largest_flag_blob(region, staff_region, deg, direction)
    if blob is None:
        return None
    rows = np.flatnonzero(blob.any(axis=1))
    cols = np.flatnonzero(blob.any(axis=0))
    if rows.size == 0 or cols.size == 0:
        return None
    return (
        float(x_lo + cols.min()), float(y_lo + rows.min()),
        float(x_lo + cols.max()), float(y_lo + rows.max()),
    )


def count_flag_hooks(
    window: np.ndarray, stem_x: int, direction: str, deg: float,
    cut: float | None = None,
) -> tuple[int | None, float]:
    """数窗口里的符尾钩数：返回 (钩数 1-3 / 0 / None, 分数 0-1)。

    全白窗口（连符干都没有）→ `(None, 0.0)`；窗口里只有符干末端（四分音符）或扁平的
    横梁/谱线残片 → `0`；墨迹糊到数不出笔画 → `None`（abstain，不猜）。`cut` 给了就
    按页复用二值化阈值（class-5 每页一次）。
    """
    if deg <= 0 or window.size == 0:
        return None, 0.0
    cleaned = _flag_region(window, stem_x, direction, deg, cut=cut)
    if cleaned is None:
        return None, 0.0
    region, staff_region, _x_lo, _y_lo = cleaned
    if region.size == 0 or not region.any():
        return 0, 0.0
    hooks = _structural_hooks(region, staff_region, deg, direction)
    if hooks is None:
        return None, 0.0
    if hooks == 0:
        return 0, 0.0
    return hooks, float(min(1.0, region.mean() * 4.0))


def window_bounds(
    stem: Stem, deg: float, shape: tuple[int, int]
) -> tuple[int, int, int, int] | None:
    """符干自由端窗口的四个边界（裁片坐标）。

    窗口不再对称：自由端外侧留 `_FLAG_DY_DEG`，朝符干一侧（钩卷向的那边）按该符干自身
    长度的 `_FLAG_FLAG_SIDE_RATIO` 开窗——GP8 的 2/3 钩比 ND 的单钩长得多，固定 ±1.8 格
    会把第二个/第三个钩切在窗口外（R-17 补充）。
    """
    if stem.direction is None:
        return None
    free = stem.top if stem.direction == "up" else stem.bottom
    height, width = shape
    outside = _FLAG_DY_DEG * deg
    flag_side = _FLAG_FLAG_SIDE_RATIO * max(0.0, stem.bottom - stem.top)
    x_left = max(0, int(np.floor(stem.x - _FLAG_STEM_MARGIN_DEG * deg)))
    x_right = min(width, int(np.ceil(stem.x + _FLAG_WINDOW_DEG * deg)) + 1)
    if stem.direction == "up":
        y_top = max(0, int(np.floor(free - outside)))
        y_bottom = min(height, int(np.ceil(free + flag_side)) + 1)
    else:
        y_top = max(0, int(np.floor(free - flag_side)))
        y_bottom = min(height, int(np.ceil(free + outside)) + 1)
    if x_right <= x_left or y_bottom <= y_top:
        return None
    return x_left, y_top, x_right, y_bottom


def find_flags(
    arr: np.ndarray, system: System, deg: float, stems: list[Stem], beams: list[Beam],
    cut: float | None = None,
) -> list[FlagMark]:
    """给没有横梁入射的符干找符尾，按 x 升序返回（R-17）。

    有梁入射的符干不产出 `FlagMark`（有梁就不数尾，SP-10）；认不准给 `hooks=None`。
    `cut` 给了就按页复用二值化阈值（class-5 每页一次）。
    """
    del system  # 窗口完全由符干几何 + 裁片边界决定
    if not stems or deg <= 0:
        return []
    incident = incident_counts(stems, beams)
    marks: list[FlagMark] = []
    for index, stem in enumerate(stems):
        if incident[index] > 0:
            continue
        bounds = window_bounds(stem, deg, arr.shape)
        if bounds is None:
            continue
        x_left, y_top, x_right, y_bottom = bounds
        window = arr[y_top:y_bottom, x_left:x_right]
        stem_x = int(round(stem.x)) - x_left
        hooks, score = count_flag_hooks(window, stem_x, stem.direction, deg, cut=cut)
        if hooks == 0:
            continue
        ink = _flag_ink_bbox(window, stem_x, stem.direction, deg, cut=cut)
        ink_bbox = None if ink is None else (
            float(x_left + ink[0]), float(y_top + ink[1]),
            float(x_left + ink[2]), float(y_top + ink[3]),
        )
        marks.append(FlagMark(
            stem=index,
            hooks=hooks,
            score=score,
            bbox=(float(x_left), float(y_top), float(x_right), float(y_bottom)),
            ink_bbox=ink_bbox,
        ))
    marks.sort(key=lambda mark: stems[mark.stem].x)
    return marks
