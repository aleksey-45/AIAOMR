"""休止字形候选：去谱线后按连通域 + 碎片合并判字形类别（R-19）。

候选生成（`find_rests`）与冲突裁决（`settle_rests`）分开：休止候选先于符头生成——
`find_rests` 只做字形分类，不接收符头/符干/横梁；高置信休止字形（bar/rect_sits/
rect_hangs）的框交给 `find_noteheads(..., exclude=)` 屏蔽，其余候选等符头/符干/横梁
都检出后再由 `settle_rests` 按字形类别做冲突裁决。
只交字形类别与 bbox（`RestMark`），不判时值；`kind` 认不准给 `unknown`，**禁止猜**。
多小节休止条（`bar`）单独先判：它贯穿大半个小节框、不是五线内的字形。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Literal

import cv2
import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .heads import NoteHead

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
_REST_RECT_FILL_MIN = 0.85
_REST_RECT_ASPECT_MIN = 2.0
# 四分休止（squiggle）：高 ≥2.0 格且高宽比 ≥1.30（R-19 的"高宽比"口径；
# 八分休止只有 1.6-1.8 格高，靠高度先分开）。
_REST_SQUIGGLE_H_DEG = 2.0
_REST_QUARTER_ASPECT_MIN = 1.30
# 钩数：最左墨迹相对主体左缘凸出 ≥0.30 格的连续行段数；同一钩的行段允许间隔 ≤2 行（R-19）。
_REST_HOOK_PROTRUDE = 0.30
_REST_HOOK_ROW_GAP_PX = 2
# 与符头重叠的候选由 settle_rests 裁决：unknown（以及 squiggle/hook）让位给符头，
# 判定口径为中心距 <0.70 格 或 bbox 相交（R-19）。
_REST_HEAD_CLEAR_DEG = 0.70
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
# 与已检出的符干/横梁靠得太近的候选不是独立休止字形（例如被谱线切断的短梁片）：
# 外接框向四周扩 0.30 格仍与符干/梁的外接框相交就排除（R-19）。
_REST_STRUCTURE_CLEAR_DEG = 0.30
# 休止字形必须落在五线之内（外边再放宽 0.30 格）：跨出谱表的弧线/文字不是休止（R-19）。
_REST_INSIDE_PAD_DEG = 0.30
# 已知谱线行只忽略线中心上下各 1 px（R-19）。
_REST_LINE_ROW_PAD_PX = 1

RestKind = Literal["bar", "rect_sits", "rect_hangs", "squiggle", "hook", "unknown"]

# 先于符头生成、值得从符头模板搜索里屏蔽的高置信休止字形：休止横条（半/全休止）与
# 多小节休止条。squiggle/hook 可能由"符头+符干+符尾"拼成，不参与屏蔽（R-19）。
_CONFIDENT_REST_KINDS = frozenset({"bar", "rect_sits", "rect_hangs"})


@dataclass(frozen=True)
class RestMark:
    """一个休止字形候选：外接框左上角、宽高（裁片坐标）、类别、钩数、附点数。

    `kind` 认不准给 `unknown`；`hooks` 只对 `hook` 类有意义（1-3），其余 `None`；
    附点数由 Task 8 用 `find_dots(..., rests=...)` 回填，这里恒 0。
    """

    x: float
    y: float
    width: float
    height: float
    kind: RestKind
    hooks: int | None
    dots: int = 0


@dataclass
class _Glyph:
    """合并后的一个墨迹块（裁片坐标）。"""

    ys: np.ndarray
    xs: np.ndarray

    @property
    def x0(self) -> float:
        return float(self.xs.min())

    @property
    def x1(self) -> float:
        return float(self.xs.max())

    @property
    def top(self) -> float:
        return float(self.ys.min())

    @property
    def bottom(self) -> float:
        return float(self.ys.max())

    @property
    def width(self) -> float:
        return self.x1 - self.x0 + 1.0

    @property
    def height(self) -> float:
        return self.bottom - self.top + 1.0

    @property
    def area(self) -> int:
        return int(len(self.xs))


def _band(system: System, deg: float, shape: tuple[int, int]) -> tuple[int, int, int, int] | None:
    """休止检测带（紧带：五线上下各 0.5 格；有 TAB 时下界让开 TAB 带）。"""
    lines = [float(line) for line in system.staffLines]
    if len(lines) < 2 or deg <= 0 or not system.measures:
        return None
    height, width = shape
    y0 = max(0, int(np.floor(lines[0] - _REST_BAND_PAD_DEG * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + _REST_BAND_PAD_DEG * deg)) + 1)
    if system.tabLines:
        y1 = min(y1, max(y0, int(np.floor(system.tabY0 - _REST_TAB_PAD_DEG * deg))))
    x0 = max(system.headerX1, min(box.x0 for box in system.measures))
    x1 = max(box.x1 for box in system.measures)
    x0 = max(0, int(np.floor(x0)))
    x1 = min(width, int(np.ceil(x1)) + 1)
    if y1 <= y0 or x1 <= x0:
        return None
    return y0, y1, x0, x1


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
    count, labels = cv2.connectedComponents(mask, connectivity=8)
    glyphs: list[_Glyph] = []
    for index in range(1, count):
        ys, xs = np.nonzero(labels == index)
        glyphs.append(_Glyph(ys=ys.astype(np.float64) + y0, xs=xs.astype(np.float64) + x0))
    return glyphs


def _merge_fragments(glyphs: list[_Glyph], deg: float) -> list[_Glyph]:
    """合并被谱线切断的碎片：x 重叠 ≥45%、纵向间隙 ≤0.60 格。"""
    merged = list(glyphs)
    changed = True
    while changed:
        changed = False
        for i in range(len(merged)):
            for j in range(i + 1, len(merged)):
                first, second = merged[i], merged[j]
                overlap = min(first.x1, second.x1) - max(first.x0, second.x0) + 1.0
                if overlap < _REST_MERGE_OVERLAP * min(first.width, second.width):
                    continue
                gap = max(first.top, second.top) - min(first.bottom, second.bottom) - 1.0
                if gap > _REST_MERGE_GAP_DEG * deg:
                    continue
                merged[i] = _Glyph(
                    ys=np.concatenate([first.ys, second.ys]),
                    xs=np.concatenate([first.xs, second.xs]),
                )
                merged.pop(j)
                changed = True
                break
            if changed:
                break
    return merged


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


def _rest_box(mark: RestMark) -> tuple[float, float, float, float]:
    """休止候选的外接框 (x0, y0, x1, y1)。"""
    return mark.x, mark.y, mark.x + mark.width, mark.y + mark.height


def exclusion_boxes(marks: list[RestMark]) -> list[tuple[float, float, float, float]]:
    """rest-first 的符头屏蔽框：高置信休止字形（bar/rect_sits/rect_hangs）的外接框。"""
    return [_rest_box(mark) for mark in marks if mark.kind in _CONFIDENT_REST_KINDS]


def _is_head_overlap(mark: RestMark, heads: list[NoteHead], deg: float) -> bool:
    """休止候选与已检出符头冲突：中心距 <0.70 格 或 bbox 相交（R-19，unknown/squiggle/hook 让位）。"""
    centre_x = mark.x + mark.width / 2.0
    centre_y = mark.y + mark.height / 2.0
    x0, y0, x1, y1 = _rest_box(mark)
    for head in heads:
        if abs(centre_x - head.x) < _REST_HEAD_CLEAR_DEG * deg and \
                abs(centre_y - head.y) < _REST_HEAD_CLEAR_DEG * deg:
            return True
        head_x0, head_x1 = head.x - head.width / 2.0, head.x + head.width / 2.0
        head_y0, head_y1 = head.y - head.height / 2.0, head.y + head.height / 2.0
        if x0 <= head_x1 and head_x0 <= x1 and y0 <= head_y1 and head_y0 <= y1:
            return True
    return False


def _near_structure(mark: RestMark, stems, beams, deg: float) -> bool:
    """候选外接框扩 0.30 格后是否碰到已检出的符干/横梁（贴着的短梁片不是独立休止字形）。"""
    limit = _REST_STRUCTURE_CLEAR_DEG * deg
    x0, y0, x1, y1 = _rest_box(mark)
    left, right = x0 - limit, x1 + limit
    top, bottom = y0 - limit, y1 + limit
    for beam in beams:
        if left <= beam.x1 and beam.x0 <= right and top <= beam.bottom and beam.top <= bottom:
            return True
    for stem in stems:
        if left <= stem.x and stem.x <= right and top <= stem.bottom and stem.top <= bottom:
            return True
    return False


def _classify(
    glyph: _Glyph, lines: list[float], deg: float
) -> tuple[RestKind | None, int | None]:
    """字形分类：`None` = 不像休止（直接丢），`"unknown"` = 像休止但认不准（上层 abstain）。"""
    width, height = glyph.width, glyph.height
    if glyph.area < _REST_MIN_AREA_DEG2 * deg * deg:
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
    return "unknown", None


def find_rests(arr: np.ndarray, system: System, deg: float) -> list[RestMark]:
    """在五线谱带里找休止字形候选，按 x 升序返回（R-19）。

    只做候选生成 + 字形分类：多小节休止条先判（`bar`）；其余按连通域 + 碎片合并 +
    尺寸/形状/贴线分类。**不接收**符头/符干/横梁——冲突裁决在 `settle_rests`，这样
    休止候选先于符头生成（rest-first）。认不准的给 `unknown`（不猜）——上层据此
    abstain，不得当成"没有休止"。
    """
    band = _band(system, deg, arr.shape)
    if band is None:
        return []
    y0, y1, x0, x1 = band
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


def settle_rests(
    marks: list[RestMark],
    heads: list[NoteHead],
    stems,
    beams,
    deg: float,
) -> list[RestMark]:
    """用后检出的符头/符干/横梁裁决休止候选（rest-first 的第二步，R-19）。

    按字形类别的置信度分级（与旧实现的上下文排除等价）：
    - `bar`：多小节休止条横跨整盒，两端竖衬线会被 `find_stems` 当成符干，不能做结构
      否决；旧实现里它也在检查之前直接入列。
    - `rect_sits`/`rect_hangs`：休止横条先于符头（rest-first）——与符头重叠不算冲突
      （符头侧已由 `find_noteheads(..., exclude=休止框)` 让路）；贴着实心结构（符干/横梁，
      外扩 0.30 格相交）的仍丢弃（梁片不是独立休止字形）。
    - `squiggle`/`hook`：像休止但形状可能由"符头+符干+符尾"拼成，仍按旧口径让位给符头
      （与符头重叠则丢弃）。
    - `unknown`：认不准，让位给符头；同时保留旧的结构否决。
    """
    settled: list[RestMark] = []
    for mark in marks:
        if mark.kind == "bar":
            settled.append(mark)
            continue
        if mark.kind in {"rect_sits", "rect_hangs"}:
            if _near_structure(mark, stems, beams, deg):
                continue
        elif mark.kind == "unknown":
            if _is_head_overlap(mark, heads, deg) or _near_structure(mark, stems, beams, deg):
                continue
        else:  # squiggle / hook
            if _is_head_overlap(mark, heads, deg):
                continue
        settled.append(mark)
    return settled
