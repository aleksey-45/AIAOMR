"""附点候选：符头（以及休止字形）右侧的小墨点（R-18）。

只交"哪个锚点右边有几个点"（`DotMark`），不判时值；点在锚点左侧（断音点/装饰）不算。
找点前先抹掉谱线行与已检出的符头区域，避免把符头/谱线边缘当成点。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Literal

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .heads import NoteHead
from .stems import _band, _line_rows

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 锚点右侧：从左边缘向右 0.35-1.30 格、y 差 ≤0.55 格；第二个点再右 ≤0.90 格（R-18）。
_DOT_DX_DEG = (0.35, 1.30)
_DOT_DY_DEG = 0.55
_DOT_SECOND_GAP_DEG = 0.90
# 墨点尺寸/长宽比过滤（R-18）。
_DOT_MIN_AREA_DEG2 = 0.005
_DOT_MAX_AREA_DEG2 = 0.30
_DOT_MAX_SIDE_DEG = 0.50
_DOT_ASPECT = (0.5, 2.0)


@dataclass(frozen=True)
class DotMark:
    """一个锚点右侧的附点候选：锚点类别/下标、个数（1 或 2）、外接框（裁片坐标）。"""

    anchor: Literal["head", "rest"]
    anchor_index: int
    count: int
    bbox: tuple[float, float, float, float]


@dataclass
class _Anchor:
    kind: Literal["head", "rest"]
    index: int
    left: float
    right: float
    centre_y: float


def _anchors(heads: list[NoteHead], rests) -> list[_Anchor]:
    """锚点：符头外接框，或休止字形外接框（`RestMark.x/y` 是左上角，Task 7 定义）。"""
    anchors: list[_Anchor] = []
    for index, head in enumerate(heads):
        anchors.append(_Anchor(
            kind="head",
            index=index,
            left=float(head.x - head.width / 2.0),
            right=float(head.x + head.width / 2.0),
            centre_y=float(head.y),
        ))
    for index, rest in enumerate(rests):
        left = float(rest.x)
        top = float(rest.y)
        width = float(rest.width)
        height = float(rest.height)
        anchors.append(_Anchor(
            kind="rest",
            index=index,
            left=left,
            right=left + width,
            centre_y=top + height / 2.0,
        ))
    return anchors


def _candidate_dots(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    y0: int,
    y1: int,
    x0: int,
    x1: int,
) -> list[dict]:
    """抹掉谱线行与符头区域后找小墨点（面积/尺寸/长宽比过滤）。"""
    dark = (arr < adaptive_cut(arr)).copy()
    dark[_line_rows(dark, y0, y1, x0, x1)] = False
    height, width = dark.shape
    for head in heads:
        left = max(0, int(np.floor(head.x - head.width / 2.0)))
        right = min(width, int(np.ceil(head.x + head.width / 2.0)) + 1)
        top = max(0, int(np.floor(head.y - head.height / 2.0)))
        bottom = min(height, int(np.ceil(head.y + head.height / 2.0)) + 1)
        dark[top:bottom, left:right] = False
    region = dark[y0:y1, x0:x1].astype(np.uint8)
    if not region.any():
        return []
    min_area = _DOT_MIN_AREA_DEG2 * deg * deg
    max_area = _DOT_MAX_AREA_DEG2 * deg * deg
    max_side = _DOT_MAX_SIDE_DEG * deg
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    dots: list[dict] = []
    for index in range(1, count):
        left, top, blob_width, blob_height, area = (
            int(stats[index][0]), int(stats[index][1]),
            int(stats[index][2]), int(stats[index][3]),
            int(stats[index][4]),
        )
        if not (min_area <= area <= max_area):
            continue
        if blob_width > max_side or blob_height > max_side:
            continue
        aspect = blob_width / blob_height if blob_height else 0.0
        if not (_DOT_ASPECT[0] <= aspect <= _DOT_ASPECT[1]):
            continue
        dots.append({
            "x": float(centroids[index][0]) + x0,
            "y": float(centroids[index][1]) + y0,
            "bbox": (
                float(left + x0), float(top + y0),
                float(left + x0 + blob_width), float(top + y0 + blob_height),
            ),
        })
    return dots


def find_dots(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    rests=(),
) -> list[DotMark]:
    """找符头/休止字形右侧的附点，按锚点顺序返回（R-18）。

    `rests` 接收 Task 7 的 `RestMark`（取 `x/y/width/height` 当锚点外接框）；
    一个墨点只配一个锚点，配不上的点丢掉（不猜）。
    """
    if deg <= 0 or (not heads and not rests):
        return []
    band = _band(system, deg, arr.shape)
    if band is None:
        return []
    y0, y1, x0, x1 = band
    anchors = _anchors(heads, rests)
    dots = _candidate_dots(arr, system, deg, heads, y0, y1, x0, x1)
    if not dots:
        return []
    dx_lo, dx_hi = _DOT_DX_DEG[0] * deg, _DOT_DX_DEG[1] * deg
    dy_limit = _DOT_DY_DEG * deg
    second_gap = _DOT_SECOND_GAP_DEG * deg

    pairs: list[tuple[float, int, int]] = []
    for dot_index, dot in enumerate(dots):
        for anchor_index, anchor in enumerate(anchors):
            if abs(dot["y"] - anchor.centre_y) > dy_limit:
                continue
            dx = dot["x"] - anchor.right
            if not (dx_lo <= dx <= dx_hi):
                continue
            pairs.append((dx, anchor_index, dot_index))
    pairs.sort()
    used_dots: set[int] = set()
    assigned: dict[int, list[int]] = {}
    for _dx, anchor_index, dot_index in pairs:
        if dot_index in used_dots or anchor_index in assigned:
            continue
        assigned[anchor_index] = [dot_index]
        used_dots.add(dot_index)

    for anchor_index, dot_indices in assigned.items():
        first = dots[dot_indices[0]]
        best = None
        for dot_index, dot in enumerate(dots):
            if dot_index in used_dots:
                continue
            if abs(dot["y"] - first["y"]) > dy_limit:
                continue
            gap = dot["x"] - first["x"]
            if not (0 < gap <= second_gap):
                continue
            if abs(dot["y"] - anchors[anchor_index].centre_y) > dy_limit:
                continue
            if best is None or gap < best[0]:
                best = (gap, dot_index)
        if best is not None:
            dot_indices.append(best[1])
            used_dots.add(best[1])

    marks: list[DotMark] = []
    for anchor_index in sorted(assigned):
        bbox = [float("inf"), float("inf"), float("-inf"), float("-inf")]
        for dot_index in assigned[anchor_index]:
            dot_bbox = dots[dot_index]["bbox"]
            bbox = [
                min(bbox[0], dot_bbox[0]), min(bbox[1], dot_bbox[1]),
                max(bbox[2], dot_bbox[2]), max(bbox[3], dot_bbox[3]),
            ]
        anchor = anchors[anchor_index]
        marks.append(DotMark(
            anchor=anchor.kind,
            anchor_index=anchor.index,
            count=len(assigned[anchor_index]),
            bbox=(bbox[0], bbox[1], bbox[2], bbox[3]),
        ))
    return marks
