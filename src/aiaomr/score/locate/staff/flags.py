"""符尾钩数候选：只在没有横梁入射的符干自由端窗口里数钩（R-17）。

符尾是贴在符干自由端的弯钩字形；窗口里同时可能压着谱线、横梁残片、附点。判据：
先找符干、抹掉谱线行与符干自身列，再按行分组数"墨迹段"，一段 = 一个钩；横向铺满窗口的
段是横梁/谱线残留，直接排除。判不准返回 `None`（abstain），**禁止猜**。
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .beams import Beam, incident_counts
from .stems import Stem

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 窗口：自由端右侧 0.05-1.40 格、上下各 1.80 格；窗口左界再向符干外让 0.30 格（R-17）。
# 本页实测符尾只在自由端右侧，窗口不向左侧开（换字体若出现左向符尾会漏，见报告 §9）。
_FLAG_DX_DEG = 0.05
_FLAG_WINDOW_DEG = 1.40
_FLAG_DY_DEG = 1.80
_FLAG_STEM_MARGIN_DEG = 0.30
# 一个钩的最小面积 0.06 格²、最小宽 0.15 格、最小高 0.30 格（扁平横段是横梁/谱线残留，
# 真图符尾钩高 1.0-1.3 格）、按行分组的最大行间隙 0.15 格（R-17）。
_FLAG_MIN_AREA_DEG2 = 0.06
_FLAG_MIN_WIDTH_DEG = 0.15
_FLAG_MIN_HEIGHT_DEG = 0.30
_FLAG_ROW_MERGE_DEG = 0.15
# 钩数上限 3（R-17）。
_FLAG_MAX_HOOKS = 3
# 窗口内一行墨迹覆盖 ≥70% 宽 → 谱线行，先整行忽略（R-17 的"谱线整行置 False"）。
_FLAG_LINE_COVERAGE = 0.70


@dataclass(frozen=True)
class FlagMark:
    """一根符干自由端的符尾候选：钩数（1-3；`None` = 认不准）、模板分、外接框。

    `hooks=0` 表示窗口里没有符尾（四分音符）；`None` 表示有东西但判不出钩数。
    """

    stem: int
    hooks: int | None
    score: float
    bbox: tuple[float, float, float, float]


def _stem_free_row(ink: np.ndarray, stem_x: int, deg: float, direction: str) -> int | None:
    """窗口里符干列的墨迹范围 → 自由端行号（up 取最上、down 取最下）。"""
    half = max(1, int(round(_FLAG_DX_DEG * deg)))
    columns = ink[:, max(0, stem_x - half) : stem_x + half + 1]
    rows = np.flatnonzero(columns.any(axis=1))
    if len(rows) == 0:
        return None
    return int(rows.min()) if direction == "up" else int(rows.max())


def _erase_staff_rows(ink: np.ndarray) -> None:
    """窗口里横向覆盖 ≥70% 宽的行是谱线行，整行忽略（只忽略，不抹原图）。"""
    ink[ink.mean(axis=1) >= _FLAG_LINE_COVERAGE] = False


def _hook_groups(
    window: np.ndarray, stem_x: int, direction: str, deg: float
) -> tuple[list[dict], int | None]:
    """窗口 → 自由端窗口里的墨迹行分组（每段 = 一个候选钩）。"""
    ink = window < adaptive_cut(window)
    if not ink.any():
        return [], None
    free = _stem_free_row(ink, stem_x, deg, direction)
    if free is None:
        return [], None
    ink = ink.copy()
    _erase_staff_rows(ink)
    erase = max(1, int(round(2 * _FLAG_DX_DEG * deg)))
    ink[:, max(0, stem_x - erase) : stem_x + erase + 1] = False
    height, width = ink.shape
    x_lo = min(width, max(0, stem_x + int(round(_FLAG_DX_DEG * deg))))
    x_hi = min(width, max(0, stem_x + int(round(_FLAG_WINDOW_DEG * deg))) + 1)
    y_lo = max(0, free - int(round(_FLAG_DY_DEG * deg)))
    y_hi = min(height, free + int(round(_FLAG_DY_DEG * deg)) + 1)
    if x_hi <= x_lo or y_hi <= y_lo:
        return [], free
    region = ink[y_lo:y_hi, x_lo:x_hi]
    rows = np.flatnonzero(region.any(axis=1))
    if len(rows) == 0:
        return [], free
    row_groups: list[list[int]] = [[int(rows[0])]]
    for row in rows[1:]:
        if int(row) - row_groups[-1][-1] <= _FLAG_ROW_MERGE_DEG * deg:
            row_groups[-1].append(int(row))
        else:
            row_groups.append([int(row)])
    groups: list[dict] = []
    for group in row_groups:
        block = region[group[0] : group[-1] + 1]
        columns = np.flatnonzero(block.any(axis=0))
        groups.append({
            "rows": (y_lo + group[0], y_lo + group[-1]),
            "columns": (int(columns.min()) + x_lo, int(columns.max()) + x_lo),
            "width": float(columns.max() - columns.min() + 1),
            "area": float(block.sum()),
            "peak": float(block.mean(axis=0).max()),
        })
    return groups, free


def count_flag_hooks(
    window: np.ndarray, stem_x: int, direction: str, deg: float
) -> tuple[int | None, float]:
    """数窗口里的符尾钩数：返回 (钩数 1-3 / 0 / None, 模板分 0-1)。

    全白窗口（连符干都没有）→ `(None, 0.0)`；窗口里横向铺满的段（横梁/谱线残留）不算钩；
    有墨迹但尺寸过碎/太糊 → `None`（abstain）。
    """
    if deg <= 0 or window.size == 0:
        return None, 0.0
    groups, free = _hook_groups(window, stem_x, direction, deg)
    if free is None:
        return None, 0.0
    if not groups:
        return 0, 0.0
    beam_like = 0
    unclear = 0
    valid: list[dict] = []
    for group in groups:
        if group["width"] > (_FLAG_WINDOW_DEG - 2 * _FLAG_DX_DEG) * deg:
            beam_like += 1
            continue
        if group["rows"][1] - group["rows"][0] + 1 < _FLAG_MIN_HEIGHT_DEG * deg:
            beam_like += 1
            continue
        if group["width"] < _FLAG_MIN_WIDTH_DEG * deg or group["area"] < _FLAG_MIN_AREA_DEG2 * deg * deg:
            unclear += 1
            continue
        valid.append(group)
    if len(valid) > _FLAG_MAX_HOOKS:
        return None, 0.0
    if not valid:
        return (0, 0.0) if beam_like and not unclear else (None, 0.0)
    score = float(np.clip(max(group["peak"] for group in valid), 0.0, 1.0))
    return len(valid), score


def _window_bounds(
    stem: Stem, deg: float, shape: tuple[int, int]
) -> tuple[int, int, int, int] | None:
    """符干自由端窗口的四个边界（裁片坐标）。"""
    if stem.direction is None:
        return None
    free = stem.top if stem.direction == "up" else stem.bottom
    height, width = shape
    x_left = max(0, int(np.floor(stem.x - _FLAG_STEM_MARGIN_DEG * deg)))
    x_right = min(width, int(np.ceil(stem.x + _FLAG_WINDOW_DEG * deg)) + 1)
    y_top = max(0, int(np.floor(free - _FLAG_DY_DEG * deg)))
    y_bottom = min(height, int(np.ceil(free + _FLAG_DY_DEG * deg)) + 1)
    if x_right <= x_left or y_bottom <= y_top:
        return None
    return x_left, y_top, x_right, y_bottom


def find_flags(
    arr: np.ndarray, system: System, deg: float, stems: list[Stem], beams: list[Beam]
) -> list[FlagMark]:
    """给没有横梁入射的符干找符尾，按 x 升序返回（R-17）。

    有梁入射的符干不产出 `FlagMark`（有梁就不数尾，SP-10）；认不准给 `hooks=None`。
    """
    del system  # 窗口完全由符干几何 + 裁片边界决定
    if not stems or deg <= 0:
        return []
    incident = incident_counts(stems, beams)
    marks: list[FlagMark] = []
    for index, stem in enumerate(stems):
        if incident[index] > 0:
            continue
        bounds = _window_bounds(stem, deg, arr.shape)
        if bounds is None:
            continue
        x_left, y_top, x_right, y_bottom = bounds
        window = arr[y_top:y_bottom, x_left:x_right]
        stem_x = int(round(stem.x)) - x_left
        hooks, score = count_flag_hooks(window, stem_x, stem.direction, deg)
        if hooks == 0:
            continue
        marks.append(FlagMark(
            stem=index,
            hooks=hooks,
            score=score,
            bbox=(float(x_left), float(y_top), float(x_right), float(y_bottom)),
        ))
    marks.sort(key=lambda mark: stems[mark.stem].x)
    return marks
