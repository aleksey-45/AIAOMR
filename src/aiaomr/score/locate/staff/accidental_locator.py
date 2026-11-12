"""临时记号定位：符头左侧窗口的墨迹块筛选 + 把字形交给模板分类（R-13、SP-05）。

判据（SP-05）：符头外接框左边缘向左 0.0–1.3 格、y±0.75 格的窗口里，独立墨迹块要过
尺寸/面积/中心对齐/不与符头重叠等判据才算"可能有临时记号"；认不准一律 `unknown`，
由调用方 abstain，这里**不输出**音高/调号语义。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .accidental_shapes import (
    ACCIDENTAL_BACKGROUND_PERCENTILE,
    ACCIDENTAL_CENTER_DY_DEG,
    ACCIDENTAL_CONTRAST,
    ACCIDENTAL_DY_DEG,
    ACCIDENTAL_HEAD_CLEARANCE_DEG,
    ACCIDENTAL_LEFT_FAR_DEG,
    ACCIDENTAL_LEFT_NEAR_DEG,
    ACCIDENTAL_LINE_SPAN_DEG,
    ACCIDENTAL_MAX_HEIGHT_DEG,
    ACCIDENTAL_MAX_WIDTH_DEG,
    ACCIDENTAL_MIN_AREA_DEG2,
    ACCIDENTAL_MIN_HEIGHT_DEG,
    ACCIDENTAL_MIN_WIDTH_DEG,
    GLYPH_PATCH_DOWN_DEG,
    GLYPH_PATCH_LEFT_DEG,
    GLYPH_PATCH_RIGHT_DEG,
    GLYPH_PATCH_UP_DEG,
    classify_glyph,
)
from .heads import NoteHead, find_noteheads


@dataclass(frozen=True)
class AccidentalMark:
    """一个临时记号字形：中心、类别、模板分与外接框（与传入 `arr` 同一坐标系）。

    `kind` 只取 `sharp` / `flat` / `natural` / `unknown`；`unknown` 表示形状认不准，
    调用方必须 abstain，**不许**猜一个音高。`bbox` 是分类画布覆盖的字形区域。
    """

    x: float
    y: float
    kind: str
    score: float
    bbox: tuple[float, float, float, float]


def clean_lines(row_dark: np.ndarray, max_run: int) -> np.ndarray:
    """把一行里长度超过 `max_run` 的连续墨迹抹掉（谱线、加线、横梁、休止横条）。

    只抹横线像素本身，同一行上窄的笔画（升降号的横杠、符干）保留。
    """
    cleaned = row_dark.copy()
    padded = np.concatenate(([False], row_dark, [False]))
    changes = np.diff(padded.astype(np.int8))
    starts = np.flatnonzero(changes == 1)
    ends = np.flatnonzero(changes == -1)
    for start, end in zip(starts, ends):
        if end - start > max_run:
            cleaned[start:end] = False
    return cleaned


def overlaps_any_head(
    component_x: float,
    component_y: float,
    component_w: float,
    component_h: float,
    heads: list[NoteHead],
    clearance: float,
) -> bool:
    """墨迹块与其它符头的外接框（外扩 clearance）是否重叠。"""
    for other in heads:
        if (
            component_x < other.x + other.width / 2.0 + clearance
            and component_x + component_w > other.x - other.width / 2.0 - clearance
            and component_y < other.y + other.height / 2.0 + clearance
            and component_y + component_h > other.y - other.height / 2.0 - clearance
        ):
            return True
    return False


def window_fragments(
    arr: np.ndarray,
    head: NoteHead,
    heads: list[NoteHead],
    deg: float,
    page_cut: float,
) -> list[tuple[int, int, int, int]]:
    """符头左侧窗口里过 SP-05 判据的墨迹块（全局坐标的 (left, top, w, h)）。

    横线（谱线、加线、横梁、休止横条）先按"长横线像素"抹掉；剩下的墨迹做连通域，只认
    尺寸像升降号、纵向对齐符头、不贴窗口左边界、且不与任何已检出符头重叠的块。这样连音弧、
    符干、邻音、滑音斜线都不会被误当成临时记号。
    """
    left_edge = head.x - head.width / 2.0
    height, width = arr.shape
    x0 = max(0, int(np.floor(left_edge - ACCIDENTAL_LEFT_FAR_DEG * deg)))
    x1 = min(width, int(np.ceil(left_edge - ACCIDENTAL_LEFT_NEAR_DEG * deg)))
    y0 = max(0, int(np.floor(head.y - ACCIDENTAL_DY_DEG * deg)))
    y1 = min(height, int(np.ceil(head.y + ACCIDENTAL_DY_DEG * deg)))
    if x1 <= x0 or y1 <= y0:
        return []

    window = arr[y0:y1, x0:x1]
    if window.size == 0:
        return []

    # 扫描页的纸色底纹很亮但不是墨迹：取窗口局部背景亮度的一半作为"墨迹"阈值，
    # 同时不松于页面自适应阈值。用 90 分位而不是中位数当"背景亮度"：窗口里墨迹占比高时
    # （临时记号紧贴符头、窗口又只有 1.1×1.5 格）中位数会被墨迹拉黑，导致整个窗口判成"没墨"。
    background = float(np.percentile(window, ACCIDENTAL_BACKGROUND_PERCENTILE))
    local_cut = min(page_cut, ACCIDENTAL_CONTRAST * background)

    # 判断横线要看窗口左右各 2 格的跨度，所以先取一段更宽的图。
    span = int(round(ACCIDENTAL_LINE_SPAN_DEG * deg))
    ext_x0 = max(0, x0 - span)
    ext_x1 = min(width, x1 + span)
    dark = arr[y0:y1, ext_x0:ext_x1] < local_cut
    max_run = ACCIDENTAL_MAX_WIDTH_DEG * deg
    for row in range(dark.shape[0]):
        dark[row] = clean_lines(dark[row], int(max_run))

    window_dark = dark[:, x0 - ext_x0 : x1 - ext_x0]
    if window_dark.size == 0:
        return []
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(
        window_dark.astype(np.uint8), connectivity=8
    )
    min_width = ACCIDENTAL_MIN_WIDTH_DEG * deg
    max_width = ACCIDENTAL_MAX_WIDTH_DEG * deg
    min_height = ACCIDENTAL_MIN_HEIGHT_DEG * deg
    max_height = ACCIDENTAL_MAX_HEIGHT_DEG * deg
    min_area = ACCIDENTAL_MIN_AREA_DEG2 * deg * deg
    max_center_dy = ACCIDENTAL_CENTER_DY_DEG * deg
    clearance = ACCIDENTAL_HEAD_CLEARANCE_DEG * deg
    fragments: list[tuple[int, int, int, int]] = []
    for label in range(1, count):
        block_x, block_y, block_w, block_h, block_area = stats[label]
        if not (min_width <= block_w <= max_width):
            continue
        if not (min_height <= block_h <= max_height):
            continue
        if block_area < min_area:
            continue
        if block_x <= 0 or block_x + block_w >= window_dark.shape[1]:
            continue  # 贴窗口左右边界：是被切了一半的邻音/符干/连音弧
        if abs(centroids[label][1] + y0 - head.y) > max_center_dy:
            continue
        if overlaps_any_head(
            float(block_x + x0),
            float(block_y + y0),
            float(block_w),
            float(block_h),
            heads,
            clearance,
        ):
            continue
        fragments.append(
            (int(block_x + x0), int(block_y + y0), int(block_w), int(block_h))
        )
    return fragments


def find_accidentals_for_heads(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
) -> list[AccidentalMark]:
    """对已经检出的符头做临时记号定位 + 分类（`read.py` 复用同一批符头，避免重复扫描）。

    只对"窗口里出现过像临时记号的墨迹块"的符头交一个 `AccidentalMark`；`kind` 认不准时
    是 `unknown`。返回按 x 升序。
    """
    staff_lines = [float(line) for line in system.staffLines]
    page_cut = adaptive_cut(arr)
    marks: list[AccidentalMark] = []
    for head in heads:
        fragments = window_fragments(arr, head, heads, deg, page_cut)
        if not fragments:
            continue
        anchor_x = float(max(left + width for left, _top, width, _height in fragments))
        anchor_y = float(head.y)
        kind, score = classify_glyph(arr, deg, anchor_x, anchor_y, staff_lines)
        bbox = (
            anchor_x - GLYPH_PATCH_LEFT_DEG * deg,
            anchor_y - GLYPH_PATCH_UP_DEG * deg,
            anchor_x + GLYPH_PATCH_RIGHT_DEG * deg,
            anchor_y + GLYPH_PATCH_DOWN_DEG * deg,
        )
        marks.append(
            AccidentalMark(
                x=(bbox[0] + bbox[2]) / 2.0,
                y=anchor_y,
                kind=kind,
                score=score,
                bbox=bbox,
            )
        )
    marks.sort(key=lambda mark: mark.x)
    return marks


def find_accidentals(arr: np.ndarray, system: System, deg: float) -> list[AccidentalMark]:
    """找这个系统里所有临时记号字形（规格 §2.11 SP-05 的新口径：识别并分类）。

    只报"落在某个符头左侧临时记号窗口里"的字形；`kind == "unknown"` 表示形状认不准，
    调用方必须 abstain。**不输出**音高/调号语义（SP-06）。
    """
    heads = find_noteheads(arr, system, deg)
    return find_accidentals_for_heads(arr, system, deg, heads)
