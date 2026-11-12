"""符干列组几何（R-15）：列组 → 符干中心 x / 中心线斜率；视频尺度核心列还原。

视频尺度下短第二梁/斜梁残端会并进列组，用整组算中心会把符干中心拉偏、斜率看成斜梁的；
`core_columns` 按"行程明显长于中位数的列"还原符干列（class-3 在 `find_stems` 里不进入）。
"""

from __future__ import annotations

import numpy as np

#: 视频尺度门控：deg ≤ 该值才做核心列还原（class-3 deg≈35.5 不进入）。
STEM_VIDEO_DEG_MAX = 24.0
#: 视频尺度二次配符头：首轮 |dx| ≤0.85 格失败后，|dx| ≤ 该值（格）且唯一最近干的符头补配。
STEM_ATTACH_RELAX_DX_DEG = 1.10
#: 核心符干列的长度门槛：行程 ≥ 中位列行程 × 该倍数；没有明显长短差时退回全部列。
STEM_CORE_LENGTH_RATIO = 1.5
#: 一行在符干处的横向墨迹跨度 > 该倍数×符干宽（列数）就算宽行，不参与算符干中心线。
STEM_WIDE_ROW_FACTOR = 2.0
#: 视频尺度列合并的第二道门槛：重叠还要超过**较长行程**的这个比例（防 TAB 数字碎片）。
STEM_COL_LONG_RUN_OVERLAP = 0.5


def core_columns(runs: list[tuple[int, int, int]]) -> list[int]:
    """列组里的符干列 x：行程 ≥ 中位数×`STEM_CORE_LENGTH_RATIO` 的列（无长短差退回全部）。"""
    lengths = [bottom - top + 1 for _x, top, bottom in runs]
    median = float(np.median(lengths))
    core = [x for (x, _top, _bottom), length in zip(runs, lengths)
            if length >= STEM_CORE_LENGTH_RATIO * median]
    return core or [x for x, _top, _bottom in runs]


def row_run(dark: np.ndarray, row: int, columns: list[int]) -> tuple[int, int] | None:
    """某一行在列组附近的连续墨迹横向区间；该行无墨返回 None。"""
    column = columns[len(columns) // 2]
    if not dark[row, column]:
        inked = [x for x in columns if dark[row, x]]
        if not inked:
            return None
        column = inked[len(inked) // 2]
    left = column
    while left > 0 and dark[row, left - 1]:
        left -= 1
    right = column
    width = dark.shape[1]
    while right + 1 < width and dark[row, right + 1]:
        right += 1
    return left, right


def centerline_slope(dark: np.ndarray, group: dict,
                     width_columns: int | None = None) -> float | None:
    """符干中心线 dx/dy：只用"窄行"取横向墨迹中心拟合；`width_columns` 是宽行门槛用的符干宽
    （列数，视频尺度=核心列数；不给用整组列宽）。窄行少于 3 行时返回 `None`（不猜）。"""
    span_columns = group["x1"] - group["x0"] + 1
    limit = STEM_WIDE_ROW_FACTOR * (span_columns if width_columns is None else width_columns)
    columns = [run[0] for run in group["runs"]]
    rows: list[int] = []
    centers: list[float] = []
    for row in range(group["top"], group["bottom"] + 1):
        span = row_run(dark, row, columns)
        if span is None:
            continue
        left, right = span
        if right - left + 1 > limit:
            continue
        rows.append(row)
        centers.append((left + right) / 2.0)
    if len(rows) < 3:
        return None
    return float(np.polyfit(np.array(rows, dtype=np.float64),
                            np.array(centers, dtype=np.float64), 1)[0])


def video_stem_geometry(dark: np.ndarray, group: dict) -> tuple[float, float, float | None]:
    """视频尺度列组 → (符干中心 x, 符干宽列数, 中心线斜率)；中心/斜率都只用核心列与窄行。"""
    core = core_columns(group["runs"])
    slope = centerline_slope(dark, group, width_columns=len(core))
    return float(np.median(core)), float(len(core)), slope


# ---- P5 阶段 B：head/beam/TAB 锚定符干候选（class-5 开关用；默认不接线）-------------
#: 视频尺度门控（class-3 deg≈35.5 不进入；class-3 永远走旧全图列扫描）。
HEAD_ANCHOR_DEG_MAX = 24.0
#: 放宽后的 head→干几何：x 偏移搜索带、长度（格）带、列覆盖软分下限、允许断口、每头候选数。
HEAD_ANCHOR_OFFSET_DEG = (0.20, 1.00)
HEAD_ANCHOR_LENGTH_DEG = (2.2, 5.5)
#: 有头长干（和弦共享干/跨梁干）例外：覆盖 ≥0.90 且偏移 ≤0.60 格时长度上限放宽。
HEAD_ANCHOR_HEADED_MAX_LENGTH_DEG = 12.0
HEAD_ANCHOR_LONG_COVER = 0.90
HEAD_ANCHOR_LONG_OFFSET = 0.60
HEAD_ANCHOR_COVER_MIN = 0.50
HEAD_ANCHOR_GAP_DEG = 0.25
HEAD_ANCHOR_TOPK = 3
HEAD_ANCHOR_MARGIN = 0.12
#: 梁端点锚：横向墨段长度下限、竖直厚度带（格）、探干长度/覆盖与方向不明判定。
BEAM_ANCHOR_MIN_LEN_DEG = 1.00
BEAM_ANCHOR_THICKNESS_DEG = (0.10, 0.60)
BEAM_ANCHOR_DIRECTION_AMBIG_DEG = 0.50
#: 方向不明时双侧各留候选的竖直容差（格）；候选低于该分直接丢弃（不猜 → abstain）。
HEAD_ANCHOR_DIRECTION_AMBIG_DEG = 0.50
HEAD_ANCHOR_MIN_SCORE = 0.55


def _dark_of(arr: np.ndarray, cut: float | None) -> np.ndarray:
    if cut is None:
        from ..preprocess import cut_of
        cut = cut_of(arr)
    return arr < cut


def _row_width(dark: np.ndarray, row: int, column: int, limit: int) -> int:
    """某行在 column 附近的横向暗宽（左右各延伸到 limit 列）。"""
    left = column
    while left > 0 and column - left < limit and dark[row, left - 1]:
        left -= 1
    right = column
    while right + 1 < dark.shape[1] and right - column < limit and dark[row, right + 1]:
        right += 1
    return right - left + 1


def _column_run(dark: np.ndarray, column: int, start: int, step: int,
                deg: float) -> tuple[int, int, int]:
    """从 start 沿 step 方向找列暗行程（允许 ≤HEAD_ANCHOR_GAP_DEG 断口）：(tip, 暗行数, 跨度)。"""
    gap_limit = max(1, int(round(HEAD_ANCHOR_GAP_DEG * deg)))
    max_rows = int(HEAD_ANCHOR_LENGTH_DEG[1] * deg) + gap_limit + 2
    tip = start
    inked = 0
    gap = 0
    for offset in range(1, max_rows + 1):
        row = start + step * offset
        if not 0 <= row < dark.shape[0]:
            break
        if dark[row, column]:
            inked += 1
            tip = row
            gap = 0
        else:
            gap += 1
            if gap > gap_limit:
                break
    span = abs(tip - start)
    return tip, inked, span


def _stem_candidate(dark: np.ndarray, head, deg: float, direction: str,
                    offset: float) -> dict | None:
    """一个 head + 方向/偏移 → 贴干候选（软分：覆盖/长度/偏移/方向合法性）。"""
    column = int(round(head.x + (offset if direction == "up" else -offset) * deg))
    if not 0 <= column < dark.shape[1]:
        return None
    step = -1 if direction == "up" else 1
    edge = head.y - head.height / 2.0 if direction == "up" else head.y + head.height / 2.0
    tip, inked, span = _column_run(dark, column, int(round(edge)), step, deg)
    length = abs(tip - head.y) / deg
    coverage = inked / max(1, span + 1)
    if coverage < HEAD_ANCHOR_COVER_MIN:
        return None
    long_headed = (length > HEAD_ANCHOR_LENGTH_DEG[1]
                   and length <= HEAD_ANCHOR_HEADED_MAX_LENGTH_DEG
                   and coverage >= HEAD_ANCHOR_LONG_COVER
                   and offset <= HEAD_ANCHOR_LONG_OFFSET + 1e-9)
    if not long_headed and not (HEAD_ANCHOR_LENGTH_DEG[0] <= length
                                <= HEAD_ANCHOR_LENGTH_DEG[1]):
        return None
    thickness = float(np.median([_row_width(dark, row, column, max(1, int(0.4 * deg)))
                                 for row in range(min(int(round(edge)), tip),
                                                  max(int(round(edge)), tip) + 1,
                                                  max(1, int(deg / 4)))] or [1]))
    score = (1.20 * coverage + 0.35 * (1.0 - abs(length - 3.6) / 3.6)
             - 0.25 * offset + (0.10 if direction else 0.0))
    return {"x": float(column), "direction": direction, "score": score,
            "top": float(min(int(round(edge)), tip)),
            "bottom": float(max(int(round(edge)), tip)),
            "thickness": thickness, "length": length, "coverage": coverage,
            "head": head, "offset": offset}


def _beam_anchor_candidates(dark: np.ndarray, system, deg: float) -> list[dict]:
    """梁端点锚：横向粗墨段的两端 = 可能的干 x；从端点向上下探干（无 head 锚，低分）。"""
    from .raster import band
    band_info = band(system, deg, dark.shape, 6.0, 1.0)
    if band_info is None:
        return []
    y0, y1, x0, x1 = band_info
    anchors: list[tuple[float, float]] = []
    for row in range(max(0, y0), min(dark.shape[0], y1)):
        column = max(0, x0)
        while column < min(dark.shape[1], x1):
            if not dark[row, column]:
                column += 1
                continue
            start = column
            while column + 1 < min(dark.shape[1], x1) and dark[row, column + 1]:
                column += 1
            length = column - start + 1
            if length >= BEAM_ANCHOR_MIN_LEN_DEG * deg:
                middle = (start + column) // 2
                thickness = 0
                probe = row
                while probe >= y0 and dark[probe, middle]:
                    thickness += 1
                    probe -= 1
                if (BEAM_ANCHOR_THICKNESS_DEG[0] * deg
                        <= thickness <= BEAM_ANCHOR_THICKNESS_DEG[1] * deg):
                    anchors.append((float(start), float(row)))
                    anchors.append((float(column), float(row)))
            column += 1
    result: list[dict] = []
    for anchor_x, anchor_y in anchors:
        for direction, step in (("up", -1), ("down", 1)):
            tip, inked, span = _column_run(dark, int(round(anchor_x)),
                                           int(round(anchor_y)), step, deg)
            length = abs(tip - anchor_y) / deg
            coverage = inked / max(1, span + 1)
            if coverage < HEAD_ANCHOR_COVER_MIN:
                continue
            if not (HEAD_ANCHOR_LENGTH_DEG[0] <= length <= HEAD_ANCHOR_LENGTH_DEG[1]):
                continue
            result.append({"x": anchor_x, "direction": direction,
                           "score": 0.55 * coverage + 0.15,
                           "top": float(min(anchor_y, tip)),
                           "bottom": float(max(anchor_y, tip)),
                           "thickness": 1.0, "length": length, "coverage": coverage,
                           "head": None, "offset": 1.0})
    return result


def head_anchored_stems(arr: np.ndarray, system, deg: float, heads,
                        cut: float | None = None) -> list:
    """P5 阶段 B：head（+梁端点）锚定的符干候选；输出与 `find_stems` 相同的 `Stem` 列表。

    - 每头按中线规则方向 + 反方向（方向不明双侧）各留 top-K 候选，软分排序；
    - 允许 x 偏移 0.2–1.0 格、列覆盖 ≥0.50、长度 2.2–5.5 格（断口 ≤0.25 格并入）；
    - 梁端点锚补 head 缺失的干（无 head 支撑的干只作为低置信候选，不写音符）；
    - 分低于阈值/与最高分差 < margin 的歧义候选丢弃（让该拍走 abstain）。
    """
    from .stem_model import Stem

    if deg <= 0 or deg > HEAD_ANCHOR_DEG_MAX or not heads:
        return []
    dark = _dark_of(arr, cut)
    middle = float(system.staffLines[2])
    per_head: dict[int, list[dict]] = {}
    for index, head in enumerate(heads):
        ambiguous = abs(head.y - middle) <= HEAD_ANCHOR_DIRECTION_AMBIG_DEG * deg
        directions = ("up", "down") if ambiguous else (
            ("up", "down") if head.y >= middle else ("down", "up"))
        candidates: list[dict] = []
        for direction in directions:
            for offset in np.arange(HEAD_ANCHOR_OFFSET_DEG[0],
                                    HEAD_ANCHOR_OFFSET_DEG[1] + 1e-6, 0.08):
                found = _stem_candidate(dark, head, deg, direction, float(offset))
                if found is not None:
                    candidates.append(found)
            if candidates and not ambiguous:
                break
        candidates.sort(key=lambda item: item["score"], reverse=True)
        per_head[index] = candidates[:HEAD_ANCHOR_TOPK]
    chosen: list[dict] = []
    for index in sorted(per_head):
        candidates = per_head[index]
        if not candidates:
            continue
        best = candidates[0]
        if best["score"] < HEAD_ANCHOR_MIN_SCORE:
            continue
        # 方向相反且分差 < margin 才算真正歧义；否则保留规则方向的最高分候选。
        if (len(candidates) > 1
                and best["score"] - candidates[1]["score"] < HEAD_ANCHOR_MARGIN
                and candidates[1]["direction"] != best["direction"]):
            continue
        best["head_indices"] = (index,)
        chosen.append(best)
    # 梁端点锚只作"缺头证据"（`_beam_anchor_candidates`），不进输出：orphan 干不进 IR/不补音。
    merged: list[dict] = []
    for candidate in sorted(chosen, key=lambda item: (item["x"], item["direction"])):
        same = next((item for item in merged
                     if item["direction"] == candidate["direction"]
                     and abs(item["x"] - candidate["x"]) <= 0.25 * deg), None)
        if same is None:
            merged.append(candidate)
        else:
            same["head_indices"] = tuple(sorted(set(same["head_indices"])
                                                | set(candidate["head_indices"])))
            same["score"] = max(same["score"], candidate["score"])
            same["top"] = min(same["top"], candidate["top"])
            same["bottom"] = max(same["bottom"], candidate["bottom"])
    result = []
    for item in merged:
        result.append(Stem(x=item["x"], top=item["top"], bottom=item["bottom"],
                           thickness=item["thickness"], direction=item["direction"],
                           head_indices=item["head_indices"]))
    return sorted(result, key=lambda stem: stem.x)
