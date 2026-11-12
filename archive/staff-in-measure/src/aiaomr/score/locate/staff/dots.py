"""附点候选：符头（以及休止字形）右侧的小墨点（R-18）。

只交"哪个锚点右边有几个点"（`DotMark`），不判时值；点在锚点左侧（断音点/装饰）不算。

判据（task-16 修订）：
1. **独立小块**：点在原图里必须是一个独立小连通域（只去掉谱线行、**不抹符头/结构**）。
   旧实现先抹符头 bbox 再找点，会把符干/符尾/加线切断出 7–9 px 的"假点"；不掩膜后
   结构墨迹整块是大连通域，天然不会成为候选。
2. **左邻校验**（用户规则）：点中心行向左找最近墨迹段，该段必须属于**符头/休止**——或属于
   **它自己音符的 stem/beam/flag**（符干挡在头和点之间时，真点仍成立）。落在其它音符的
   结构墨迹、谱线、加线上的一律当假点。
3. **符尾墨迹排除**：候选与已检出符尾的墨迹 bbox（外扩 0.12 格）相交即丢——符尾端头
   是独立小墨团、与符头同高，几何上会伪装成附点（ND p3 m48）。
4. 第二点逻辑本轮**禁用**（语料 S05 无双附点样本）。恢复时应按严格条件：第一点实心圆、
   更小 gap/y 差、两点之间无其它锚点。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Literal

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import cut_of
from .heads import NoteHead
from .raster import band, line_rows
from .shapes import GlyphBox, frame
from .stem_detect import STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 锚点右侧窗口（R-18）：点中心到**左邻墨迹右缘** 0.08–1.30 格、y 差 ≤0.55 格。
# 下限 0.08：标定集 S05 真点最小 dx = 0.095 格（bar37 附点二分——空心头 bbox 偏宽，真点
# 几乎贴着 bbox 右缘），旧 0.35 会漏；上限 1.30 沿用 R-18 原值（左邻是符干/符尾时以结构
# 右缘为基准，所以密集组里附点离符头 bbox 超过 1.3 格也能落进窗口）。
_DOT_DX_DEG = (0.08, 1.30)
_DOT_DY_DEG = 0.55
# 墨点尺寸/长宽比过滤（R-18）。`_DOT_MIN_SIDE_DEG` 是"独立小块"的形状下限：真点实测
# 14–15 px = 0.39–0.42 格（gallery deg=35.5），而符干/符尾/加线碎片只有 7–9 px；
# 0.25 格（deg=35.5 时 ≈9 px）把碎片挡在外面又不碰真点。
_DOT_MIN_AREA_DEG2 = 0.005
_DOT_MAX_AREA_DEG2 = 0.30
_DOT_MAX_SIDE_DEG = 0.50
#: 视频尺度附点实测 6–7 px = 0.45–0.53 格，旧 0.50 格上限会把 7 px 真点挡掉（class-3 仍 0.50）。
_DOT_VIDEO_DEG_MAX = 24.0
_DOT_MAX_SIDE_VIDEO_DEG = 0.60
_DOT_MIN_SIDE_DEG = 0.25
_DOT_ASPECT = (0.5, 2.0)
# 左邻墨迹段与符头/休止 bbox 的取整/抗锯齿余量（R-03：以格表达）。
_DOT_LEFT_PAD_DEG = 0.08
# 符尾墨迹排除：附点候选与符尾**墨迹** bbox 外扩 0.12 格相交即丢——八分音符符尾端头
# 是独立 9×10 px 小墨团、和符头同高，几何上完全像附点（ND p3 m48 的第一拍就是它）。
_DOT_FLAG_CLEAR_DEG = 0.12
# 附点必须是实心圆点：填充率下限 0.50。真点实测 0.80（m38 15×14 px、167 px²）；
# 连音/滑音弧被擦线切断的端头是细弧片（m57 11×9 px、填充 0.21），尺寸骗得过旧规则。
_DOT_FILL_MIN = 0.50
# 被擦谱线行的相邻容差：真附点在间里、离谱线行 ≥几 px；紧贴被擦行的候选是被擦线切断的
# 结构碎片（符尾端头就是跨线处被切断的，ND p3 m48）。
_DOT_LINE_ROW_PAD_PX = 1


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
    top: float
    bottom: float
    centre_y: float


@dataclass
class _Structure:
    """结构墨迹的外接框 + 它属于哪些符头（用于"左邻是不是自己的结构"判定）。"""

    left: float
    right: float
    top: float
    bottom: float
    head_indices: tuple[int, ...]


def _anchors(heads: list[NoteHead], rests) -> list[_Anchor]:
    """锚点：符头外接框，或休止字形外接框（`RestMark.x/y` 是左上角，Task 7 定义）。"""
    anchors: list[_Anchor] = []
    for index, head in enumerate(heads):
        anchors.append(_Anchor(
            kind="head",
            index=index,
            left=float(head.x - head.width / 2.0),
            right=float(head.x + head.width / 2.0),
            top=float(head.y - head.height / 2.0),
            bottom=float(head.y + head.height / 2.0),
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
            top=top,
            bottom=top + height,
            centre_y=top + height / 2.0,
        ))
    return anchors


def _y_in_anchor(anchor: _Anchor, dot_y: float, deg: float) -> bool:
    """点的纵向归属：符头按中心 ±`_DOT_DY_DEG`；休止按字形外接框（点画在字形旁边，不居中）。"""
    if anchor.kind == "head":
        return abs(dot_y - anchor.centre_y) <= _DOT_DY_DEG * deg
    return anchor.top <= dot_y <= anchor.bottom


def _structures(stems, beams, flags, heads: list[NoteHead]) -> list[_Structure]:
    """符干/横梁/符尾 → 外接框 + 所属符头下标（左邻校验用；没配到头的结构 head_indices=()）。"""
    boxes: list[_Structure] = []

    def stem_heads(stem) -> tuple[int, ...]:
        return tuple(index for index in stem.head_indices if 0 <= index < len(heads))

    stems = list(stems)
    for stem in stems:
        boxes.append(_Structure(
            left=float(stem.x - stem.thickness),
            right=float(stem.x + stem.thickness),
            top=float(min(stem.top, stem.bottom)),
            bottom=float(max(stem.top, stem.bottom)),
            head_indices=stem_heads(stem),
        ))
    for beam in beams:
        owners: set[int] = set()
        for stem_index in getattr(beam, "stems", ()):
            if 0 <= stem_index < len(stems):
                owners.update(stem_heads(stems[stem_index]))
        boxes.append(_Structure(
            left=float(beam.x0), right=float(beam.x1),
            top=float(beam.top), bottom=float(beam.bottom),
            head_indices=tuple(sorted(owners)),
        ))
    for flag in flags:
        owners = ()
        stem_index = int(flag.stem)
        if 0 <= stem_index < len(stems):
            owners = stem_heads(stems[stem_index])
        boxes.append(_Structure(
            left=float(flag.bbox[0]), right=float(flag.bbox[2]),
            top=float(flag.bbox[1]), bottom=float(flag.bbox[3]),
            head_indices=owners,
        ))
    return boxes


def _candidate_dots(
    arr: np.ndarray,
    system: System,
    deg: float,
    y0: int,
    y1: int,
    x0: int,
    x1: int,
    cut: float | None = None,
) -> tuple[list[dict], np.ndarray, set[int]]:
    """原图独立小块候选（只去谱线行，不做符头/结构掩膜）；另返回去线后的 dark 与谱线行集合。"""
    dark = (arr < cut_of(arr, cut)).copy()
    rows = {int(row) for row in line_rows(dark, y0, y1, x0, x1)}
    dark[sorted(rows)] = False
    region = dark[y0:y1, x0:x1].astype(np.uint8)
    if not region.any():
        return [], dark, rows
    min_area = _DOT_MIN_AREA_DEG2 * deg * deg
    max_area = _DOT_MAX_AREA_DEG2 * deg * deg
    max_side = (_DOT_MAX_SIDE_VIDEO_DEG if 0.0 < deg <= _DOT_VIDEO_DEG_MAX
                else _DOT_MAX_SIDE_DEG) * deg
    min_side = _DOT_MIN_SIDE_DEG * deg
    count, _labels, stats, centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    dots: list[dict] = []
    for index in range(1, count):
        blob = frame(GlyphBox(
            x0=float(stats[index][0]), y0=float(stats[index][1]),
            width=float(stats[index][2]), height=float(stats[index][3]),
            area=int(stats[index][4]),
        ))
        if not (min_area <= blob.area <= max_area):
            continue
        if blob.width > max_side or blob.height > max_side:
            continue
        if min(blob.width, blob.height) < min_side:
            continue
        if not (_DOT_ASPECT[0] <= blob.aspect <= _DOT_ASPECT[1]):
            continue
        if blob.fill < _DOT_FILL_MIN:
            continue
        dots.append({
            "x": float(centroids[index][0]) + x0,
            "y": float(centroids[index][1]) + y0,
            "bbox": (
                blob.x0 + x0, blob.y0 + y0,
                blob.x0 + blob.width + x0, blob.y0 + blob.height + y0,
            ),
        })
    return dots, dark, rows


def _left_neighbour_owner(
    dot: dict,
    dark: np.ndarray,
    anchors: list[_Anchor],
    structures: list[_Structure],
    deg: float,
) -> tuple[int, float] | None:
    """点左侧最近的"合法"墨迹段 → (锚点下标, 该左邻墨迹的右缘 x)，判不出返回 None。

    在点中心 y 的 ±`_DOT_DY_DEG` 行带里逐行向左找最近的墨迹段（附点与符头中心常差半格：
    线上的音符附点画在相邻间里，固定中心行会漏）。按 gap 从小到大检查候选段，取第一条
    **合法**的：
    - 段落在符头/休止 bbox 内（±`_DOT_LEFT_PAD_DEG`）→ 最近的该锚点，右缘 = bbox 右缘；
    - 段落在 stem/beam/flag bbox 内 → 该结构所属符头里 dx/dy 窗口最近的那个（"自己的结构"），
      dx 以该结构右缘为基准（16 分密集组里附点画在符干/符尾右侧，离符头 bbox 会超过 1.3 格）；
    - 都不合法（别人的结构/谱线/加线）→ 继续看下一条更远的段，全都不合法才返回 None。
    """
    pad = _DOT_LEFT_PAD_DEG * deg
    height = dark.shape[0]
    left_edge = int(np.floor(dot["bbox"][0]))
    rows = range(max(0, int(np.floor(dot["y"] - _DOT_DY_DEG * deg))),
                 min(height, int(np.ceil(dot["y"] + _DOT_DY_DEG * deg)) + 1))
    runs: list[tuple[float, int, int]] = []  # (gap, run_left, run_right)
    for row in rows:
        x = left_edge - 1
        while x >= 0 and not dark[row, x]:
            x -= 1
        if x < 0:
            continue
        run_right = x
        while x - 1 >= 0 and dark[row, x - 1]:
            x -= 1
        runs.append((float(left_edge - 1 - run_right), x, run_right))
    if not runs:
        return None
    runs.sort(key=lambda run: run[0])
    dx_lo, dx_hi = _DOT_DX_DEG[0] * deg, _DOT_DX_DEG[1] * deg

    def in_window(ref_right: float) -> bool:
        """R-18 窗口：点中心到左邻右缘 ≥下限，点**左缘**到左邻右缘 ≤上限。

        用左缘卡上限：点本身有 0.4 格宽，用中心量会把已经离得很远的点放进来；用中心卡
        下限：空心头 bbox 偏宽时真点左缘会压进 bbox（bar37 dx_left 为负），下限只能按中心算。
        """
        return (dot["x"] - ref_right >= dx_lo) and (dot["bbox"][0] - ref_right <= dx_hi)

    def anchor_in_window(head_index: int, ref_right: float) -> tuple[int, float] | None:
        anchor_index = next(
            (index for index, anchor in enumerate(anchors)
             if anchor.kind == "head" and anchor.index == head_index), None)
        if anchor_index is None:
            return None
        anchor = anchors[anchor_index]
        if not _y_in_anchor(anchor, dot["y"], deg):
            return None
        return (anchor_index, ref_right) if in_window(ref_right) else None

    for _gap, run_left, run_right in runs:
        best_anchor: tuple[int, float] | None = None
        best_dx = float("inf")
        for anchor_index, anchor in enumerate(anchors):
            if not (run_left <= anchor.right + pad and run_right >= anchor.left - pad
                    and anchor.top - pad <= dot["y"] <= anchor.bottom + pad):
                continue
            if not _y_in_anchor(anchor, dot["y"], deg):
                continue
            if not in_window(anchor.right):
                continue
            dx = abs(dot["x"] - anchor.right)
            if dx < best_dx:
                best_dx = dx
                best_anchor = (anchor_index, anchor.right)
        if best_anchor is not None:
            return best_anchor
        # 左邻是结构墨迹：只允许"自己音符的"结构（符干挡在头和点之间时真点仍成立）。
        matched: list[tuple[float, tuple[int, float]]] = []
        for structure in structures:
            if not (run_left <= structure.right + pad and run_right >= structure.left - pad
                    and structure.top - pad <= dot["y"] <= structure.bottom + pad):
                continue
            for head_index in structure.head_indices:
                found = anchor_in_window(head_index, structure.right)
                if found is not None:
                    matched.append((abs(dot["x"] - structure.right), found))
        if matched:
            matched.sort(key=lambda item: item[0])
            return matched[0][1]
    return None


def find_dots(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    rests=(),
    stems=(),
    beams=(),
    flags=(),
    cut: float | None = None,
) -> list[DotMark]:
    """找符头/休止字形右侧的附点，按锚点顺序返回（R-18）。

    `rests` 接收 Task 7 的 `RestMark`（取 `x/y/width/height` 当锚点外接框）；`stems` /
    `beams` / `flags` 是已检出的结构墨迹（可选）：左邻校验用它区分"点前面是自己的符干/符尾"
    与"别人的结构碎片"。一个墨点只配一个锚点，配不上的点丢掉（不猜）。
    `cut` 给了就按页复用二值化阈值（class-5 每页一次）。

    第二点逻辑本轮禁用：每个锚点最多 1 个点（语料无双附点样本，见模块 docstring）。
    """
    if deg <= 0 or (not heads and not rests):
        return []
    detect_band = band(system, deg, arr.shape, STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG)
    if detect_band is None:
        return []
    y0, y1, x0, x1 = detect_band
    anchors = _anchors(heads, rests)
    structures = _structures(stems, beams, flags, heads)
    dots, dark, line_rows_set = _candidate_dots(arr, system, deg, y0, y1, x0, x1, cut=cut)
    if not dots:
        return []
    flag_boxes = [flag.ink_bbox for flag in flags if flag.ink_bbox is not None]
    if flag_boxes:
        pad = _DOT_FLAG_CLEAR_DEG * deg

        def near_flag_ink(box: tuple[float, float, float, float]) -> bool:
            return any(
                box[0] <= ink[2] + pad and ink[0] - pad <= box[2]
                and box[1] <= ink[3] + pad and ink[1] - pad <= box[3]
                for ink in flag_boxes
            )

        def touches_erased_line(box: tuple[float, float, float, float]) -> bool:
            clean_pad = _DOT_LINE_ROW_PAD_PX
            return any(box[1] - clean_pad <= row <= box[3] + clean_pad for row in line_rows_set)

        # 两条同时成立才算"符尾端头"：贴着符尾墨迹 + 紧贴被擦谱线行（跨线处被切断的碎片）。
        # 真附点在间里、离谱线行远，即使离符尾墨迹近也保留（gallery bar8 的附点八分）。
        dots = [dot for dot in dots
                if not (near_flag_ink(dot["bbox"]) and touches_erased_line(dot["bbox"]))]
        if not dots:
            return []
    dx_lo, dx_hi = _DOT_DX_DEG[0] * deg, _DOT_DX_DEG[1] * deg

    pairs: list[tuple[float, int, int]] = []
    for dot_index, dot in enumerate(dots):
        found = _left_neighbour_owner(dot, dark, anchors, structures, deg)
        if found is None:
            continue
        owner, ref_right = found
        anchor = anchors[owner]
        if not _y_in_anchor(anchor, dot["y"], deg):
            continue
        dx = dot["x"] - ref_right
        # 与 _left_neighbour_owner 的窗口口径一致：中心卡下限、左缘卡上限（见 in_window）。
        if not (dx >= dx_lo and dot["bbox"][0] - ref_right <= dx_hi):
            continue
        pairs.append((dx, owner, dot_index))
    pairs.sort()
    used_dots: set[int] = set()
    assigned: dict[int, int] = {}
    for _dx, anchor_index, dot_index in pairs:
        if dot_index in used_dots or anchor_index in assigned:
            continue
        assigned[anchor_index] = dot_index
        used_dots.add(dot_index)

    marks: list[DotMark] = []
    for anchor_index in sorted(assigned):
        anchor = anchors[anchor_index]
        dot_bbox = dots[assigned[anchor_index]]["bbox"]
        marks.append(DotMark(
            anchor=anchor.kind,
            anchor_index=anchor.index,
            count=1,
            bbox=dot_bbox,
        ))
    return marks
