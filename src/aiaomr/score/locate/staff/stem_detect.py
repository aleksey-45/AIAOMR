"""符干候选：按页厚度直方图 + 逐列最长暗行程 + 相邻列合并（R-15）。

只交几何（`Stem`），不判时值；时值换算在 `score/staff/duration.py`（SP-09）。
结构法照 Audiveris `STEM_SEEDS`：按页统计厚度 + 逐列最长暗行程；相接处 1–3 px 缺口靠间隙桥接。
"""

from __future__ import annotations

from collections import Counter
from typing import Literal

import numpy as np

from ....kernel.contracts import System
from ..preprocess import cut_of
from .appearance_calibration import stem_length_calibration, stem_length_ok
from .heads import NoteHead
from .raster import band, line_rows, runs
from .stem_columns import (
    STEM_ATTACH_RELAX_DX_DEG,
    STEM_COL_LONG_RUN_OVERLAP,
    STEM_VIDEO_DEG_MAX,
    STEM_WIDE_ROW_FACTOR,
    centerline_slope,
    video_stem_geometry,
)
from .stem_model import Stem

# ---- §5.2 登记的固定常量（改这些先改规格）-------------------------------------
# 检测带：五条谱线上下各 6 格（R-15；2.5 格是 R-12 符头带的参数，符干实测 3.41-4.11 格不够）。
STEM_BAND_PAD_DEG = 6.0
# 按页厚度直方图：只看五线谱上下各 1 格内的横向暗段，长度范围 0.05-0.40 格（R-15）。
THICKNESS_HIST_DEG = (0.05, 0.40)
THICKNESS_HIST_PAD_DEG = 1.0
# 有 TAB 带时检测带下界让开 TAB 顶上 1.0 格（R-15）；没有厚度众数时回退 0.14 格（实测 p50）。
STEM_TAB_PAD_DEG = 1.0
STEM_PAGE_THICKNESS_FALLBACK_DEG = 0.14
# 按页众数找到时，候选厚度要落在"页中位厚度"的倍数带里（过粗段是横梁/小节线/两干粘连）。
STEM_WIDTH_VS_PAGE = (0.5, 2.0)
# 符干候选过滤：厚度 0.08-0.30 格、长度 1.2-5.5 格、断口 ≤0.10 格、合并 ≤0.06 格、斜率 ≤0.15（R-15）。
STEM_THICKNESS_DEG = (0.08, 0.30)
STEM_LENGTH_DEG = (1.2, 5.5)
# 长干例外（R-15）：和弦共享干跨整个和弦（S10 实测 6.5-11.04 格）、横梁拉远的单音符干到 5.5-7.5 格；
# 只有"一端接着符头"才允许超过 `STEM_LENGTH_DEG`（最多 12.0 格），没有符头连接的长竖线照旧拒绝。
STEM_HEADED_MAX_LENGTH_DEG = 12.0
STEM_GAP_DEG = 0.10
STEM_COL_MERGE_DEG = 0.06
STEM_SLOPE_MAX = 0.15
# 符干配符头：|dx| ≤0.85 格、附着端到符头中心 |dy| ≤0.70 格（R-15）。
STEM_ATTACH_DX_DEG = 0.85
STEM_ATTACH_DY_DEG = 0.70
# 小节线丢弃：长度 ≥90% 谱表高、且距小节边界 <0.2 格。
BARLINE_LENGTH_RATIO = 0.90
BARLINE_EDGE_DEG = 0.20


def stem_band(system: System, deg: float, shape: tuple[int, int]) -> tuple[int, int, int, int] | None:
    """符干检测带：谱线上下各 6 格；有 TAB 带时下界让开 TAB。"""
    return band(system, deg, shape, STEM_BAND_PAD_DEG, STEM_TAB_PAD_DEG)


def merge_runs(
    run_list: list[tuple[int, int]], max_gap: int
) -> list[tuple[int, int]]:
    """把间隙 ≤max_gap（缺行数）的相邻段合并。"""
    if not run_list:
        return []
    merged = [list(run_list[0])]
    for start, end in run_list[1:]:
        if start - merged[-1][1] - 1 <= max_gap:
            merged[-1][1] = end
        else:
            merged.append([start, end])
    return [(start, end) for start, end in merged]


def page_thickness(
    dark: np.ndarray, lines: list[float], deg: float
) -> tuple[float, bool]:
    """按页估符干厚度（格）：五线上下各 1 格内横向暗段长度的众数。

    返回 `(厚度格值, 是否找到众数)`；没有众数用回退值，`found=False` 表示这一页
    没有可统计的符干横截面（例如只有一条粗竖条的合成图），此时不启用相对厚度带。
    """
    lo = int(np.ceil(THICKNESS_HIST_DEG[0] * deg))
    hi = int(np.floor(THICKNESS_HIST_DEG[1] * deg))
    top = max(0, int(np.floor(lines[0] - THICKNESS_HIST_PAD_DEG * deg)))
    bottom = min(dark.shape[0], int(np.ceil(lines[-1] + THICKNESS_HIST_PAD_DEG * deg)) + 1)
    lengths: Counter[int] = Counter()
    if hi >= lo:
        for row in range(top, bottom):
            for start, end in runs(dark[row]):
                length = end - start + 1
                if lo <= length <= hi:
                    lengths[length] += 1
    if not lengths:
        return STEM_PAGE_THICKNESS_FALLBACK_DEG, False
    thickness_px = lengths.most_common(1)[0][0]
    return thickness_px / deg, True


def column_candidates(
    dark: np.ndarray, y0: int, y1: int, x0: int, x1: int, deg: float
) -> list[tuple[int, int, int]]:
    """逐列取最长暗行程（允许小断裂），返回长度不短于符干下限的 (x, top, bottom)。

    这里**不**按长度上限过滤：真图里符干两端常与符头/横梁/加线连成一条更长的行程，
    上限等 `trim_wide_rows` 把宽符号剪掉后再判。
    """
    gap = max(1, int(np.ceil(STEM_GAP_DEG * deg)))
    min_len = STEM_LENGTH_DEG[0] * deg
    found: list[tuple[int, int, int]] = []
    for x in range(x0, x1):
        column = dark[y0:y1, x]
        if not column.any():
            continue
        merged = merge_runs(runs(column), gap)
        start, end = max(merged, key=lambda run: run[1] - run[0])
        length = end - start + 1
        if length >= min_len:
            found.append((x, start + y0, end + y0))
    return found


def group_columns(
    candidates: list[tuple[int, int, int]], deg: float,
    long_run_overlap: float | None = None,
) -> list[dict]:
    """相邻列合并成符干：x ≤0.06 格、重叠 >50%；`long_run_overlap` 再要求重叠超过较长
    行程的比例（视频尺度防止 1 px 符干列被 TAB 数字碎片拉进同组）。"""
    merge_gap = max(1, int(np.ceil(STEM_COL_MERGE_DEG * deg)))
    groups: list[dict] = []
    for x, top, bottom in candidates:
        if groups:
            last = groups[-1]
            overlap = min(last["bottom"], bottom) - max(last["top"], top) + 1
            shortest = min(last["bottom"] - last["top"], bottom - top) + 1
            longest = max(last["bottom"] - last["top"], bottom - top) + 1
            limit = 0.5 * shortest if long_run_overlap is None else max(
                0.5 * shortest, long_run_overlap * longest)
            if x - last["x1"] <= merge_gap and overlap > limit:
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


def row_span(dark: np.ndarray, y: int, center: int, candidates: list[int]) -> int:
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


def trim_wide_rows(dark: np.ndarray, group: dict) -> dict:
    """从符干行程两端剪掉连着符头/横梁/加线的"宽行"，把长度还原成符干本身。

    只改 `runs`/`top`/`bottom`/`edges`（判长度与斜率用）；`raw_top`/`raw_bottom` 保留
    剪裁前的可见行程——下游的横梁归属、符尾窗口都要的是"墨迹真正连到哪"。
    """
    group_width = group["x1"] - group["x0"] + 1
    limit = STEM_WIDE_ROW_FACTOR * group_width
    columns = [run[0] for run in group["runs"]]
    center = columns[len(columns) // 2]
    top, bottom = group["top"], group["bottom"]
    while top <= bottom and row_span(dark, top, center, columns) > limit:
        top += 1
    while bottom >= top and row_span(dark, bottom, center, columns) > limit:
        bottom -= 1
    group["runs"] = [(x, max(run_top, top), min(run_bottom, bottom))
                     for x, run_top, run_bottom in group["runs"]]
    group["top"] = min(run_top for _x, run_top, _bottom in group["runs"])
    group["bottom"] = max(run_bottom for _x, _top, run_bottom in group["runs"])
    group["edges"] = [(run_top, run_bottom, x) for x, run_top, run_bottom in group["runs"]]
    return group


def is_barline(stem: dict, system: System, deg: float) -> bool:
    """长度接近谱表全高、且贴小节边界的竖直段 = 小节线。"""
    lines = [float(line) for line in system.staffLines]
    staff_height = lines[-1] - lines[0]
    length = stem["bottom"] - stem["top"] + 1
    if staff_height <= 0 or length < BARLINE_LENGTH_RATIO * staff_height:
        return False
    edges = [box.x0 for box in system.measures] + [box.x1 for box in system.measures]
    return any(abs(stem["x"] - edge) < BARLINE_EDGE_DEG * deg for edge in edges)


def near_head_end(stem: dict, heads: list[NoteHead], deg: float) -> bool:
    """长干例外：干的一端（裁剪后行程的顶/底）真的接着一个符头。

    判据与 `attach` 同一口径：|dx| ≤`STEM_ATTACH_DX_DEG`、附着端到符头中心
    |dy| ≤`STEM_ATTACH_DY_DEG`。没有这个证据的长竖线不许超过常规长度上限。
    """
    attach_dx = STEM_ATTACH_DX_DEG * deg
    attach_dy = STEM_ATTACH_DY_DEG * deg
    for head in heads:
        if abs(stem["x"] - head.x) > attach_dx:
            continue
        if min(abs(stem["top"] - head.y), abs(stem["bottom"] - head.y)) <= attach_dy:
            return True
    return False


def attach(
    stems: list[dict], heads: list[NoteHead], deg: float,
    *, relax_dx_deg: float | None = None,
) -> list[tuple[tuple[int, ...], Literal["up", "down"] | None]]:
    """符干 ↔ 符头配对：**一根干可以配多个头**（同 x 叠置和弦共享符干，R-15 补充）。

    覆盖率判据：|dx| ≤`STEM_ATTACH_DX_DEG`，且符头 y 落在干的裁剪后纵向行程
    ±`STEM_ATTACH_DY_DEG` 内（行程端点本身由 `trim_wide_rows` 剪过符头/横梁行）；
    每个符头只配一根干（取归一化距离最小者），每根干可以收下多个头。
    方向按"离哪端更近"定：所有配到的头里 `min|bottom - y| <= min|top - y|` → `"up"`。
    `relax_dx_deg` 给了就做 class-5 二次配对：首轮没配上的头在 |dx| ∈
    (`STEM_ATTACH_DX_DEG`, `relax_dx_deg`] 且 dy 门内、最近干唯一时补配（视频尺度干心偏移）。
    返回 `[(head_indices, direction), ...]`，与 `stems` 一一对应。
    """
    attach_dx = STEM_ATTACH_DX_DEG * deg
    attach_dy = STEM_ATTACH_DY_DEG * deg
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
    if relax_dx_deg is not None:
        relax_dx = relax_dx_deg * deg
        taken = {index for indices in assigned.values() for index in indices}
        for head_index, head in enumerate(heads):
            if head_index in taken:
                continue
            best_dx: float | None = None
            best_stem = None
            for stem_index, stem in enumerate(stems):
                dx = abs(stem["x"] - head.x)
                if not (attach_dx < dx <= relax_dx):
                    continue
                if not (stem["trim_top"] - attach_dy <= head.y <= stem["trim_bottom"] + attach_dy):
                    continue
                if best_dx is None or dx < best_dx:
                    best_dx = dx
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


def stem_width(dark: np.ndarray, group: dict) -> float | None:
    """符干宽度 = 裁剪后各行横向墨迹宽度的中位数。

    符干与符头/斜梁粘连时，最大行宽会被污染成 5 px 甚至 39 px；中位数仍是符干本身
    （实测候选：中位 1–2 px，最大 5 px）。中位行宽空缺（行程退化）返回 None。
    """
    columns = [run[0] for run in group["runs"]]
    if not columns:
        return None
    center = columns[len(columns) // 2]
    widths = [
        row_span(dark, row, center, columns)
        for row in range(group["top"], group["bottom"] + 1)
    ]
    widths = [width for width in widths if width > 0]
    return float(np.median(widths)) if widths else None


def find_stems(
    arr: np.ndarray,
    system: System,
    deg: float,
    heads: list[NoteHead],
    cut: float | None = None,
) -> list[Stem]:
    """在五线谱带里找符干候选并配符头，按 x 升序返回（R-15）。

    判不准的竖段直接丢弃；配不上符头的符干仍然输出（`head_indices=()`，不猜归属）。
    同 x 叠置和弦共享一根干：这根干的 `head_indices` 会收下它纵向覆盖的所有符头；
    "一端接着符头"的长干（和弦共享干/横梁远端干）允许超过常规长度上限，最多到
    `STEM_HEADED_MAX_LENGTH_DEG` 格。`cut` 给了就按页复用二值化阈值（class-5 每页一次）。
    """
    detect_band = stem_band(system, deg, arr.shape)
    if detect_band is None:
        return []
    y0, y1, x0, x1 = detect_band
    header_left = float(system.headerX1 or 0.0) if deg <= STEM_VIDEO_DEG_MAX else 0.0
    low_heads = [head.x for head in heads if head.x < header_left]
    if low_heads:
        x0 = max(0, min(x0, int(min(low_heads)) - 2 * int(deg)))
    dark = arr < cut_of(arr, cut)
    rows = line_rows(dark, y0, y1, x0, x1)
    dark = dark.copy()
    dark[rows] = False

    lines = [float(line) for line in system.staffLines]
    thickness, thickness_found = page_thickness(dark, lines, deg)
    min_thickness = max(1.0, float(round(STEM_THICKNESS_DEG[0] * deg)))
    max_thickness = STEM_THICKNESS_DEG[1] * deg
    page_thickness_px = thickness * deg

    candidates = column_candidates(dark, y0, y1, x0, x1, deg)
    video_scale = deg <= STEM_VIDEO_DEG_MAX
    kept: list[dict] = []
    long_overlap = STEM_COL_LONG_RUN_OVERLAP if video_scale else None
    length_cal = stem_length_calibration(
        deg, list(group_columns(candidates, deg, long_run_overlap=long_overlap)), lines)
    for group in group_columns(candidates, deg, long_run_overlap=long_overlap):
        trim_wide_rows(dark, group)
        width = stem_width(dark, group)
        if width is None:
            continue
        length = group["bottom"] - group["top"] + 1
        x = (group["x0"] + group["x1"]) / 2.0
        slope = centerline_slope(dark, group)
        if video_scale:
            # 视频尺度：横梁残端/斜梁会并进同一列组，用核心列还原符干中心与宽度。
            x, core_width, slope = video_stem_geometry(dark, group)
            width = min(width, core_width)
        if not (min_thickness <= width <= max_thickness):
            continue
        if thickness_found and not (
                STEM_WIDTH_VS_PAGE[0] * page_thickness_px <= width
                <= STEM_WIDTH_VS_PAGE[1] * page_thickness_px):
            continue
        stem = {
            "x": x,
            "top": float(group["raw_top"]),
            "bottom": float(group["raw_bottom"]),
            "trim_top": float(group["top"]),
            "trim_bottom": float(group["bottom"]),
            "thickness": float(width),
        }
        if not stem_length_ok(
                length, lines, near_head_end(stem, heads, deg), length_cal, deg,
                STEM_LENGTH_DEG[0], STEM_LENGTH_DEG[1], STEM_HEADED_MAX_LENGTH_DEG):
            continue
        if slope is None or abs(slope) > STEM_SLOPE_MAX:
            continue
        if is_barline(stem, system, deg):
            continue
        if stem["x"] < header_left and not near_head_end(stem, heads, deg):
            continue
        kept.append(stem)

    kept.sort(key=lambda stem: stem["x"])
    pairs = attach(kept, heads, deg,
                   relax_dx_deg=STEM_ATTACH_RELAX_DX_DEG if video_scale else None)
    result: list[Stem] = []
    for stem, (head_indices, direction) in zip(kept, pairs):
        result.append(Stem(
            x=stem["x"],
            top=stem["top"],
            bottom=stem["bottom"],
            thickness=stem["thickness"],
            direction=direction,
            head_indices=head_indices,
        ))
    return result
