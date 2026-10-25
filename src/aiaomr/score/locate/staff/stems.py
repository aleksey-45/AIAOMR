"""符干候选：按页厚度直方图 + 逐列最长暗行程 + 相邻列合并（R-15）。

只交几何（`Stem`），不判时值；时值换算在 `score/staff/duration.py`（SP-09）。
结构法照 Audiveris `STEM_SEEDS` 的"按页统计符干厚度、细长竖直段"做法，但第一版直接
输出完整符干；断口只允许小间隙，真图符干与谱线/符头相接造成的 1–3 px 缺口靠间隙桥接。
"""

from __future__ import annotations

from collections import Counter
from dataclasses import dataclass
from typing import Literal

import numpy as np

from ....kernel.contracts import System
from ..preprocess import adaptive_cut
from .heads import NoteHead

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 检测带：五条谱线上下各 6 格（R-15；2.5 格是 R-12 符头带的参数，符干实测 3.41-4.11 格不够）。
_STEM_BAND_PAD_DEG = 6.0
# 按页厚度直方图：只看五线谱上下各 1 格内的横向暗段，长度范围 0.05-0.40 格（R-15）。
_THICKNESS_HIST_DEG = (0.05, 0.40)
_THICKNESS_HIST_PAD_DEG = 1.0
# 有 TAB 带时检测带下界让开 TAB 顶上 1.0 格（R-15）。
_STEM_TAB_PAD_DEG = 1.0
# 没有众数时的按页厚度回退值（格）；研究实测符干厚 p50 = 0.141 格。
_STEM_PAGE_THICKNESS_FALLBACK_DEG = 0.14
# 按页众数找到时，候选厚度还要落在"页中位厚度"的这个倍数带里（同一页同一字体，
# 过粗的连通段是横梁/小节线/两条干粘在一起）。
_STEM_WIDTH_VS_PAGE = (0.5, 2.0)
# 符干候选过滤：厚度 0.08-0.30 格、长度 1.2-5.5 格、断口 ≤0.10 格、相邻列合并 ≤0.06 格、
# 斜率 ≤0.15（R-15）。长度上限 5.5 格：真图最高的两个音（m6 型第 2 拍）符干实测
# 176-178 px ≈ 5.0 格，5.0 的旧上限会被抗锯齿顶出去。
_STEM_THICKNESS_DEG = (0.08, 0.30)
_STEM_LENGTH_DEG = (1.2, 5.5)
# 长干例外（R-15 补充）：和弦共享一根干时干要跨过整个和弦（S10 chords 实测 6.5-11.04 格），
# 被横梁拉远的单音符干也到 5.5-7.5 格；这些干只允许在"一端真的接着符头"时超过
# `_STEM_LENGTH_DEG` 上限，最多到 12.0 格。没有符头连接的长竖线（小节线/括号/长横条）
# 仍按 `_STEM_LENGTH_DEG` 拒绝，所以这不是把长度门整体放宽。
_STEM_HEADED_MAX_LENGTH_DEG = 12.0
_STEM_GAP_DEG = 0.10
_STEM_COL_MERGE_DEG = 0.06
_STEM_SLOPE_MAX = 0.15
# 符干配符头：|dx| ≤0.85 格、附着端到符头中心 |dy| ≤0.70 格（R-15）。
_STEM_ATTACH_DX_DEG = 0.85
_STEM_ATTACH_DY_DEG = 0.70
# 谱线行判定：一行在检测带里横跨 ≥70% 宽度就算谱线行（只"忽略"，不按等距网格抹整行）。
_LINE_ROW_COVERAGE = 0.70
# 符干两端连着"宽符号"（符头/横梁/小节线/加线）时，把这些行从符干行程里剪掉再量长度：
# 一行在符干处的横向墨迹跨度 > 2×符干宽就算宽行（R-15 的"符干长度"只数干本身）。
_STEM_WIDE_ROW_FACTOR = 2.0
# 小节线丢弃：长度 ≥90% 谱表高、且距小节边界 <0.2 格。
_BARLINE_LENGTH_RATIO = 0.90
_BARLINE_EDGE_DEG = 0.20


@dataclass(frozen=True, init=False)
class Stem:
    """一根符干候选：中心 x、上端、下端、厚度（像素）、方向、配到的符头下标（可多个）。

    `head_indices` 是这根干覆盖的全部符头下标（升序）：同 x 叠置和弦共享一根干时会有
    多个；单音符只有 1 个；没配到符头的干是 `()`。`head_index` 是**向后兼容属性**，
    返回第一个符头下标（没有则 `None`）——beams.py / 旧调用方还按单符头口径用。
    构造时两种写法都收：`Stem(..., head_indices=(0, 1))` 或旧的 `Stem(..., head_index=0)`。
    `direction` 由自由端相对所配符头的位置定：自由端在上方 = `"up"`，下方 = `"down"`；
    没有配到符头时方向与 `head_index` 都是 `None`（几何照交，不猜）。
    """

    x: float
    top: float
    bottom: float
    thickness: float
    direction: Literal["up", "down"] | None
    head_indices: tuple[int, ...]

    def __init__(
        self,
        x: float,
        top: float,
        bottom: float,
        thickness: float,
        direction: Literal["up", "down"] | None,
        head_indices: tuple[int, ...] = (),
        *,
        head_index: int | None = None,
    ) -> None:
        if head_index is not None:
            if head_indices:
                raise ValueError("Stem 不能同时给 head_index 与 head_indices")
            head_indices = (int(head_index),)
        indices = tuple(sorted(int(index) for index in head_indices))
        object.__setattr__(self, "x", float(x))
        object.__setattr__(self, "top", float(top))
        object.__setattr__(self, "bottom", float(bottom))
        object.__setattr__(self, "thickness", float(thickness))
        object.__setattr__(self, "direction", direction)
        object.__setattr__(self, "head_indices", indices)

    @property
    def head_index(self) -> int | None:
        """向后兼容：第一个符头下标（共享干时 beams.py / 旧调用方只用一个）。"""
        return self.head_indices[0] if self.head_indices else None


def _band(system: System, deg: float, shape: tuple[int, int]) -> tuple[int, int, int, int] | None:
    """检测带的 (y0, y1, x0, x1)：谱线上下各 6 格；有 TAB 带时下界让开 TAB。"""
    lines = [float(line) for line in system.staffLines]
    if len(lines) < 2 or deg <= 0 or not system.measures:
        return None
    height, width = shape
    y0 = max(0, int(np.floor(lines[0] - _STEM_BAND_PAD_DEG * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + _STEM_BAND_PAD_DEG * deg)) + 1)
    if system.tabLines:
        y1 = min(y1, max(y0, int(np.floor(system.tabY0 - _STEM_TAB_PAD_DEG * deg))))
    x0 = max(system.headerX1, min(box.x0 for box in system.measures))
    x1 = max(box.x1 for box in system.measures)
    x0 = max(0, int(np.floor(x0)))
    x1 = min(width, int(np.ceil(x1)) + 1)
    if y1 <= y0 or x1 <= x0:
        return None
    return y0, y1, x0, x1


def _line_rows(dark: np.ndarray, y0: int, y1: int, x0: int, x1: int) -> np.ndarray:
    """检测带里横跨 ≥70% 宽度的行 = 谱线行（整行只忽略，不抹）。"""
    coverage = dark[y0:y1, x0:x1].mean(axis=1)
    return np.flatnonzero(coverage >= _LINE_ROW_COVERAGE) + y0


def _runs(mask: np.ndarray) -> list[tuple[int, int]]:
    """一维布尔序列里的连续 True 段（含首尾，行号相对 mask 起点）。"""
    edges = np.flatnonzero(np.diff(np.concatenate(([0], mask.astype(np.int8), [0]))))
    return list(zip(edges[0::2].tolist(), (edges[1::2] - 1).tolist()))


def _merge_runs(runs: list[tuple[int, int]], max_gap: int) -> list[tuple[int, int]]:
    """把间隙 ≤max_gap（缺行数）的相邻段合并。"""
    if not runs:
        return []
    merged = [list(runs[0])]
    for start, end in runs[1:]:
        if start - merged[-1][1] - 1 <= max_gap:
            merged[-1][1] = end
        else:
            merged.append([start, end])
    return [(start, end) for start, end in merged]


def _page_thickness(dark: np.ndarray, lines: list[float], deg: float) -> tuple[float, bool]:
    """按页估符干厚度（格）：五线上下各 1 格内横向暗段长度的众数。

    返回 `(厚度格值, 是否找到众数)`；没有众数用回退值，`found=False` 表示这一页
    没有可统计的符干横截面（例如只有一条粗竖条的合成图），此时不启用相对厚度带。
    """
    lo = int(np.ceil(_THICKNESS_HIST_DEG[0] * deg))
    hi = int(np.floor(_THICKNESS_HIST_DEG[1] * deg))
    top = max(0, int(np.floor(lines[0] - _THICKNESS_HIST_PAD_DEG * deg)))
    bottom = min(dark.shape[0], int(np.ceil(lines[-1] + _THICKNESS_HIST_PAD_DEG * deg)) + 1)
    lengths: Counter[int] = Counter()
    if hi >= lo:
        for row in range(top, bottom):
            for start, end in _runs(dark[row]):
                length = end - start + 1
                if lo <= length <= hi:
                    lengths[length] += 1
    if not lengths:
        return _STEM_PAGE_THICKNESS_FALLBACK_DEG, False
    thickness_px = lengths.most_common(1)[0][0]
    return thickness_px / deg, True


def _column_candidates(
    dark: np.ndarray, y0: int, y1: int, x0: int, x1: int, deg: float
) -> list[tuple[int, int, int]]:
    """逐列取最长暗行程（允许小断裂），返回长度不短于符干下限的 (x, top, bottom)。

    这里**不**按长度上限过滤：真图里符干两端常与符头/横梁/加线连成一条更长的行程，
    上限等 `_trim_wide_rows` 把宽符号剪掉后再判。
    """
    gap = max(1, int(np.ceil(_STEM_GAP_DEG * deg)))
    min_len = _STEM_LENGTH_DEG[0] * deg
    found: list[tuple[int, int, int]] = []
    for x in range(x0, x1):
        column = dark[y0:y1, x]
        if not column.any():
            continue
        runs = _merge_runs(_runs(column), gap)
        start, end = max(runs, key=lambda run: run[1] - run[0])
        length = end - start + 1
        if length >= min_len:
            found.append((x, start + y0, end + y0))
    return found


def _group_columns(
    candidates: list[tuple[int, int, int]], deg: float
) -> list[dict]:
    """相邻列合并成符干：x 间距 ≤0.06 格、纵向重叠 >50%。"""
    merge_gap = max(1, int(np.ceil(_STEM_COL_MERGE_DEG * deg)))
    groups: list[dict] = []
    for x, top, bottom in candidates:
        if groups:
            last = groups[-1]
            overlap = min(last["bottom"], bottom) - max(last["top"], top) + 1
            shortest = min(last["bottom"] - last["top"], bottom - top) + 1
            if x - last["x1"] <= merge_gap and overlap > 0.5 * shortest:
                last["x1"] = x
                last["top"] = min(last["top"], top)
                last["bottom"] = max(last["bottom"], bottom)
                last["runs"].append((x, top, bottom))
                continue
        groups.append({
            "x0": x, "x1": x, "top": top, "bottom": bottom,
            "raw_top": top, "raw_bottom": bottom,
            "runs": [(x, top, bottom)],
        })
    return groups


def _row_span(dark: np.ndarray, y: int, center: int, candidates: list[int]) -> int:
    """第 y 行里包含 center（或组内任一符干列）的横向连续墨迹跨度。"""
    column = center
    if not dark[y, column]:
        inked = [x for x in candidates if dark[y, x]]
        if not inked:
            return 0
        column = inked[len(inked) // 2]
    width = dark.shape[1]
    left = column
    while left > 0 and dark[y, left - 1]:
        left -= 1
    right = column
    while right + 1 < width and dark[y, right + 1]:
        right += 1
    return right - left + 1


def _trim_wide_rows(dark: np.ndarray, group: dict) -> dict:
    """从符干行程两端剪掉连着符头/横梁/加线的"宽行"，把长度还原成符干本身。

    只改 `runs`/`top`/`bottom`/`edges`（判长度与斜率用）；`raw_top`/`raw_bottom` 保留
    剪裁前的可见行程——下游的横梁归属、符尾窗口都要的是"墨迹真正连到哪"。
    """
    group_width = group["x1"] - group["x0"] + 1
    limit = _STEM_WIDE_ROW_FACTOR * group_width
    columns = [run[0] for run in group["runs"]]
    center = columns[len(columns) // 2]
    top, bottom = group["top"], group["bottom"]
    while top <= bottom and _row_span(dark, top, center, columns) > limit:
        top += 1
    while bottom >= top and _row_span(dark, bottom, center, columns) > limit:
        bottom -= 1
    group["runs"] = [(x, max(run_top, top), min(run_bottom, bottom))
                     for x, run_top, run_bottom in group["runs"]]
    group["top"] = min(run_top for _x, run_top, _bottom in group["runs"])
    group["bottom"] = max(run_bottom for _x, _top, run_bottom in group["runs"])
    group["edges"] = [(run_top, run_bottom, x) for x, run_top, run_bottom in group["runs"]]
    return group


def _is_barline(stem: dict, system: System, deg: float) -> bool:
    """长度接近谱表全高、且贴小节边界的竖直段 = 小节线。"""
    lines = [float(line) for line in system.staffLines]
    staff_height = lines[-1] - lines[0]
    length = stem["bottom"] - stem["top"] + 1
    if staff_height <= 0 or length < _BARLINE_LENGTH_RATIO * staff_height:
        return False
    edges = [box.x0 for box in system.measures] + [box.x1 for box in system.measures]
    return any(abs(stem["x"] - edge) < _BARLINE_EDGE_DEG * deg for edge in edges)


def _centerline_slope(dark: np.ndarray, group: dict) -> float | None:
    """符干中心线的 dx/dy：只在"窄行"上取横向墨迹中心再拟合。

    符头/横梁/加线所在的行横向跨度远大于符干宽，会把中心线带偏；这些行跳过。
    窄行少于 3 行时返回 `None`（判不出竖直，不猜）。
    """
    group_width = group["x1"] - group["x0"] + 1
    limit = _STEM_WIDE_ROW_FACTOR * group_width
    columns = [run[0] for run in group["runs"]]
    center = columns[len(columns) // 2]
    rows: list[int] = []
    centers: list[float] = []
    for row in range(group["top"], group["bottom"] + 1):
        column = center
        if not dark[row, column]:
            inked = [x for x in columns if dark[row, x]]
            if not inked:
                continue
            column = inked[len(inked) // 2]
        left = column
        while left > 0 and dark[row, left - 1]:
            left -= 1
        right = column
        width = dark.shape[1]
        while right + 1 < width and dark[row, right + 1]:
            right += 1
        if right - left + 1 > limit:
            continue
        rows.append(row)
        centers.append((left + right) / 2.0)
    if len(rows) < 3:
        return None
    return float(np.polyfit(np.array(rows, dtype=np.float64),
                            np.array(centers, dtype=np.float64), 1)[0])


def _near_head_end(
    stem: dict, heads: list[NoteHead], deg: float
) -> bool:
    """长干例外：干的一端（裁剪后行程的顶/底）真的接着一个符头。

    判据与 `_attach` 同一口径：|dx| ≤`_STEM_ATTACH_DX_DEG`、附着端到符头中心
    |dy| ≤`_STEM_ATTACH_DY_DEG`。没有这个证据的长竖线不许超过常规长度上限。
    """
    attach_dx = _STEM_ATTACH_DX_DEG * deg
    attach_dy = _STEM_ATTACH_DY_DEG * deg
    for head in heads:
        if abs(stem["x"] - head.x) > attach_dx:
            continue
        if min(abs(stem["top"] - head.y), abs(stem["bottom"] - head.y)) <= attach_dy:
            return True
    return False


def _attach(
    stems: list[dict], heads: list[NoteHead], deg: float
) -> list[tuple[tuple[int, ...], Literal["up", "down"] | None]]:
    """符干 ↔ 符头配对：**一根干可以配多个头**（同 x 叠置和弦共享符干，R-15 补充）。

    覆盖率判据：|dx| ≤`_STEM_ATTACH_DX_DEG`，且符头 y 落在干的裁剪后纵向行程
    ±`_STEM_ATTACH_DY_DEG` 内（行程端点本身由 `_trim_wide_rows` 剪过符头/横梁行）；
    每个符头只配一根干（取归一化距离最小者），每根干可以收下多个头。
    方向按"离哪端更近"定：所有配到的头里 `min|bottom - y| <= min|top - y|` → `"up"`。
    返回 `[(head_indices, direction), ...]`，与 `stems` 一一对应。
    """
    attach_dx = _STEM_ATTACH_DX_DEG * deg
    attach_dy = _STEM_ATTACH_DY_DEG * deg
    assigned: dict[int, list[int]] = {}
    for head_index, head in enumerate(heads):
        best_cost: float | None = None
        best_stem: int | None = None
        for stem_index, stem in enumerate(stems):
            dx = abs(stem["x"] - head.x)
            if dx > attach_dx:
                continue
            if not (stem["trim_top"] - attach_dy <= head.y <= stem["trim_bottom"] + attach_dy):
                continue
            # 距离用**可见行程端点**（emitted top/bottom）算，保持单符头场景的选择与旧版一致：
            # 裁剪后的端点会被符头/横梁行剪短，拿它算距离会把头抢到相邻的短干上。
            dy = min(abs(stem["top"] - head.y), abs(stem["bottom"] - head.y))
            cost = dx * dx + dy * dy
            if best_cost is None or cost < best_cost:
                best_cost = cost
                best_stem = stem_index
        if best_stem is not None:
            assigned.setdefault(best_stem, []).append(head_index)
    result: list[tuple[tuple[int, ...], Literal["up", "down"] | None]] = []
    for stem_index, stem in enumerate(stems):
        indices = tuple(sorted(assigned.get(stem_index, ())))
        direction: Literal["up", "down"] | None = None
        if indices:
            bottom_distance = min(abs(stem["bottom"] - heads[i].y) for i in indices)
            top_distance = min(abs(stem["top"] - heads[i].y) for i in indices)
            direction = "up" if bottom_distance <= top_distance else "down"
        result.append((indices, direction))
    return result


def find_stems(
    arr: np.ndarray, system: System, deg: float, heads: list[NoteHead]
) -> list[Stem]:
    """在五线谱带里找符干候选并配符头，按 x 升序返回（R-15）。

    判不准的竖段直接丢弃；配不上符头的符干仍然输出（`head_indices=()`，不猜归属）。
    同 x 叠置和弦共享一根干：这根干的 `head_indices` 会收下它纵向覆盖的所有符头；
    "一端接着符头"的长干（和弦共享干/横梁远端干）允许超过常规长度上限，最多到
    `_STEM_HEADED_MAX_LENGTH_DEG` 格。
    """
    band = _band(system, deg, arr.shape)
    if band is None:
        return []
    y0, y1, x0, x1 = band
    dark = arr < adaptive_cut(arr)
    line_rows = _line_rows(dark, y0, y1, x0, x1)
    dark = dark.copy()
    dark[line_rows] = False

    lines = [float(line) for line in system.staffLines]
    thickness, thickness_found = _page_thickness(dark, lines, deg)
    min_thickness = _STEM_THICKNESS_DEG[0] * deg
    max_thickness = _STEM_THICKNESS_DEG[1] * deg
    min_length = _STEM_LENGTH_DEG[0] * deg
    max_length = _STEM_LENGTH_DEG[1] * deg
    page_thickness = thickness * deg

    candidates = _column_candidates(dark, y0, y1, x0, x1, deg)
    kept: list[dict] = []
    for group in _group_columns(candidates, deg):
        _trim_wide_rows(dark, group)
        width = group["x1"] - group["x0"] + 1
        length = group["bottom"] - group["top"] + 1
        if not (min_thickness <= width <= max_thickness):
            continue
        if thickness_found and not (
            _STEM_WIDTH_VS_PAGE[0] * page_thickness
            <= width
            <= _STEM_WIDTH_VS_PAGE[1] * page_thickness
        ):
            continue
        stem = {
            "x": (group["x0"] + group["x1"]) / 2.0,
            "top": float(group["raw_top"]),
            "bottom": float(group["raw_bottom"]),
            "trim_top": float(group["top"]),
            "trim_bottom": float(group["bottom"]),
            "thickness": float(width),
        }
        # 常规长度带之外的**长干**只留给"一端接着符头"的候选（和弦共享干 / 横梁远端干）；
        # 没有符头连接的长竖线（小节线/括号/长横条）照旧按 `_STEM_LENGTH_DEG` 拒绝。
        if not (min_length <= length <= max_length):
            if not (
                length > max_length
                and length <= _STEM_HEADED_MAX_LENGTH_DEG * deg
                and _near_head_end(stem, heads, deg)
            ):
                continue
        slope = _centerline_slope(dark, group)
        if slope is None or abs(slope) > _STEM_SLOPE_MAX:
            continue
        if _is_barline(stem, system, deg):
            continue
        kept.append(stem)

    kept.sort(key=lambda stem: stem["x"])
    attach = _attach(kept, heads, deg)
    result: list[Stem] = []
    for stem, (head_indices, direction) in zip(kept, attach):
        result.append(Stem(
            x=stem["x"],
            top=stem["top"],
            bottom=stem["bottom"],
            thickness=stem["thickness"],
            direction=direction,
            head_indices=head_indices,
        ))
    return result


# 按页厚度估计的返回值只用于调试与报告；符干厚度过滤用"每根自己的宽度"，不用这个中位数。
__all__ = ["Stem", "find_stems"]
