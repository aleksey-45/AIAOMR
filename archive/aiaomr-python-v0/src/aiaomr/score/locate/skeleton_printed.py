"""印刷字形读取（L3 locate 内部实现）：印刷小节号、休止计数、拍号/调号/谱号。

S-10：固定常量在 `skeleton_const.py`、模板数据在 `skeleton_templates.py`，本模块直接
import，不再接收 `const` 形参。`page_region` 仍定义在 facade（测试会 monkeypatch `gray`），
这里调用期延迟取模块，避免 facade↔实现的 import 回环。
"""

from __future__ import annotations

import cv2
import numpy as np

from . import skeleton_const
from .skeleton_templates import (
    TEMPLATE_HOLE_CENTROIDS,
    TEMPLATE_HOLES,
    TEXT_DIGITS,
    TIMESIG_DIGITS,
    band,
    digit,
    hole_centroid,
    holes,
    runs,
    score,
    trim,
)


def _page_region(image):
    """灰度 + 分位阈值的统一入口在 facade（猴补灰色转换的测试依赖它）。"""
    from . import skeleton

    return skeleton.page_region(image)


def text_glyphs(arr, system, deg, cut) -> list[dict]:
    mask, _y0, x0 = band(
        arr, system.y0 - skeleton_const.TEXT_BAND_UP_DEG * deg,
        system.y0 - skeleton_const.TEXT_BAND_GAP_DEG * deg,
        system.measures[0].x0 - 1.5 * deg, system.measures[-1].x1 + 1, cut)
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    out = []
    for index in range(1, count):
        x, y, w, h, area = stats[index]
        if not (skeleton_const.TEXT_GLYPH_MIN_H_DEG * deg
                <= h <= skeleton_const.TEXT_GLYPH_MAX_H_DEG * deg):
            continue
        if not (skeleton_const.TEXT_GLYPH_MIN_ASPECT * h
                <= w <= skeleton_const.TEXT_GLYPH_MAX_ASPECT * h):
            continue
        if area < skeleton_const.TEXT_GLYPH_MIN_AREA_DEG2 * deg * deg:
            continue
        out.append({"x": int(x) + x0, "w": int(w),
                    "mask": (labels[y: y + h, x: x + w] == index).astype(np.uint8)})
    out.sort(key=lambda glyph: glyph["x"])
    return out


def tokens(glyphs: list[dict], deg: float) -> list[list[dict]]:
    groups: list[list[dict]] = []
    for glyph in glyphs:
        if groups and glyph["x"] - (groups[-1][-1]["x"] + groups[-1][-1]["w"]) <= skeleton_const.TEXT_TOKEN_GAP_DEG * deg:
            groups[-1].append(glyph)
        else:
            groups.append([glyph])
    return groups


def read_printed_measures(pageset, images, facts=None) -> dict[int, int]:
    """每个显示小节的印刷小节号（`index → 号`）；`facts` 为每页缓存，缺省现算。"""
    printed: dict[int, int] = {}
    for page_number, (page, image) in enumerate(zip(pageset.pages, images), start=1):
        region = facts.get(page_number) if facts else None
        arr, cut = region if region is not None else _page_region(image)
        for system in page.systems:
            deg = system.deg
            text_tokens = tokens(text_glyphs(arr, system, deg, cut), deg)
            for position, box in enumerate(system.measures):
                anchor = (system.headerX1 + skeleton_const.TEXT_FIRST_ANCHOR_DEG * deg
                          if position == 0
                          else box.x0 - skeleton_const.TEXT_ANCHOR_LEFT_DEG * deg)
                chosen, best = None, skeleton_const.TEXT_ANCHOR_WINDOW_DEG * deg
                for token in text_tokens:
                    center = token[0]["x"] + (token[-1]["x"] + token[-1]["w"] - token[0]["x"]) / 2.0
                    distance = abs(center - anchor)
                    if distance < best:
                        chosen, best = token, distance
                if chosen is None:
                    continue
                digits = [digit(glyph["mask"], TEXT_DIGITS, skeleton_const.TEXT_DIGIT_ACCEPT)
                          for glyph in chosen]
                if all(item is not None for item in digits):
                    printed[box.index] = int("".join(item for item in digits if item is not None))
    return printed


def read_count_glyph(arr, system, deg, cut, box) -> tuple[int | None, bool]:
    """休止条上方的大号计数字形：返回 `(数字 | None, 是否存在字形)`。

    "存在"用于交叉核对印刷号跳变（真休止条上方一定印计数；普通小节上方没有大字形），
    数字本身在衬线粗体上不可靠（ND 的 5/3 会读错），所以跳变条数优先用印刷号之差。
    """
    mask, _y0, _x0 = band(
        arr, system.y0 - skeleton_const.COUNT_BAND_UP_DEG * deg,
        system.y0 - skeleton_const.TEXT_BAND_GAP_DEG * deg,
        box.x0, box.x1, cut,
    )
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    best: tuple[float, str] | None = None
    present = False
    for index in range(1, count):
        x, y, w, h, _area = stats[index]
        if not (skeleton_const.COUNT_DIGIT_MIN_H_DEG * deg
                <= h <= skeleton_const.COUNT_DIGIT_MAX_H_DEG * deg):
            continue
        if not (skeleton_const.COUNT_DIGIT_MIN_ASPECT * h
                <= w <= skeleton_const.COUNT_DIGIT_MAX_ASPECT * h):
            continue
        piece = (labels[y: y + h, x: x + w] == index).astype(np.uint8)
        piece_holes, centroid = holes(piece), hole_centroid(piece)
        candidates = {}
        for label, template in TEXT_DIGITS.items():
            if label == "1" or TEMPLATE_HOLES[label] != piece_holes:
                continue
            if centroid is not None:
                template_centroid = TEMPLATE_HOLE_CENTROIDS[label]
                if (template_centroid is None
                        or abs(template_centroid - centroid) > skeleton_const.COUNT_HOLE_CENTROID_TOL):
                    continue
            candidates[label] = template
        if not candidates:
            continue
        present = True
        scores = score(piece, candidates)
        if scores and (best is None or scores[0][0] > best[0]):
            best = scores[0]
    if best is None or best[0] < skeleton_const.COUNT_DIGIT_ACCEPT or int(best[1]) < 2:
        return None, present
    return int(best[1]), present


def header_items(arr, system, deg, cut):
    mask, y0, x0 = band(
        arr, system.y0 - 0.7 * deg, system.y1 + 0.7 * deg,
        system.headerX0, system.headerX1 + 3, cut, system.staffLines)
    middle = int(round(float(system.staffLines[2]))) - y0
    out = []
    for run in runs(mask):
        sub = mask[:, run[0]: run[1] + 1]
        rows = np.flatnonzero(sub.any(axis=1))
        if rows.size == 0:
            continue
        out.append({
            "x0": run[0] + x0, "x1": run[1] + x0, "w": run[1] - run[0] + 1,
            "top": int(rows[0]), "bottom": int(rows[-1]), "mask": sub,
            "split": bool(sub[:middle].sum() and sub[middle + 1:].sum()),
        })
    return out, middle


def clef_item(items, deg) -> tuple[dict | None, int]:
    for position, item in enumerate(items):
        if (item["w"] >= skeleton_const.CLEF_MIN_WIDTH_DEG * deg
                and item["bottom"] - item["top"] + 1 >= skeleton_const.CLEF_MIN_HEIGHT_DEG * deg):
            dots = 0
            for other in items[position + 1: position + 4]:
                if other["bottom"] - other["top"] + 1 > skeleton_const.CLEF_DOT_MAX_HEIGHT_DEG * deg:
                    continue
                count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(
                    other["mask"], connectivity=8)
                dots += sum(1 for index in range(1, count)
                            if stats[index, cv2.CC_STAT_HEIGHT] <= skeleton_const.CLEF_DOT_MAX_HEIGHT_DEG * deg)
            return item, dots
    return None, 0


def timesig_item(items, deg) -> dict | None:
    """拍号：最后一个"上下两半都有墨、宽度/高度都落在拍号尺寸里"的列段。

    高度下限把调号升降号（2.4–2.8 格）排除，宽度上限把低音谱号（约 2.1 格）排除。"""
    candidates = [
        item for item in items
        if item["split"]
        and skeleton_const.TIMESIG_RUN_MIN_W_DEG * deg <= item["w"] <= skeleton_const.TIMESIG_RUN_MAX_W_DEG * deg
        and item["bottom"] - item["top"] + 1 >= skeleton_const.TIMESIG_MIN_H_DEG * deg
    ]
    return candidates[-1] if candidates else None


def read_time_signature(arr, system, deg, cut) -> tuple[int, int] | None:
    """系统头部最右一个上下两半都有墨的列段 = 拍号，按第三线切两数字。"""
    items, middle = header_items(arr, system, deg, cut)
    item = timesig_item(items, deg)
    if item is None:
        return None
    top, bottom = trim(item["mask"][:middle]), trim(item["mask"][middle + 1:])
    if top is None or bottom is None:
        return None
    beats = digit(top, TIMESIG_DIGITS, skeleton_const.TIMESIG_DIGIT_ACCEPT)
    beat_type = digit(bottom, TIMESIG_DIGITS, skeleton_const.TIMESIG_DIGIT_ACCEPT)
    if beats is None or beat_type is None:
        return None
    return int(beats), int(beat_type)


def strokes(item, deg) -> list[dict]:
    cols = item["mask"].sum(axis=0).astype(np.float32)
    peak = float(cols.max()) if cols.size else 0.0
    if peak <= 0:
        return []
    tall = np.flatnonzero(cols >= skeleton_const.STROKE_PEAK_RATIO * peak)
    if tall.size == 0:
        return []
    groups: list[list[int]] = [[int(tall[0])]]
    for column in tall[1:]:
        if int(column) - groups[-1][-1] <= skeleton_const.STROKE_MERGE_PX:
            groups[-1].append(int(column))
        else:
            groups.append([int(column)])
    out = []
    for group in groups:
        if not (skeleton_const.STROKE_MIN_WIDTH_DEG
                <= (group[-1] - group[0] + 1) / deg <= skeleton_const.STROKE_MAX_WIDTH_DEG):
            continue
        rows = np.flatnonzero(item["mask"][:, group].any(axis=1))
        if rows.size:
            out.append({"x": (group[0] + group[-1]) / 2.0,
                        "top": int(rows[0]), "bottom": int(rows[-1])})
    return out


def stroke_kinds(strokes: list[dict], deg: float) -> list[str]:
    """竖笔序列 → 升降号类别：单笔=降号、双笔齐平=升号、双笔错位=还原号。"""
    kinds: list[str] = []
    index = 0
    while index < len(strokes):
        first = strokes[index]
        second = strokes[index + 1] if index + 1 < len(strokes) else None
        if second is not None and (second["x"] - first["x"]) / deg <= skeleton_const.STROKE_PAIR_MAX_GAP_DEG:
            top_offset = abs(first["top"] - second["top"]) / deg
            bottom_offset = abs(first["bottom"] - second["bottom"]) / deg
            if (top_offset <= skeleton_const.STROKE_ALIGN_TOL_DEG
                    and bottom_offset <= skeleton_const.STROKE_ALIGN_TOL_DEG):
                kinds.append("sharp")
                index += 2
                continue
            if max(top_offset, bottom_offset) >= skeleton_const.STROKE_OFFSET_MIN_DEG:
                kinds.append("natural")
                index += 2
                continue
        kinds.append("flat")
        index += 1
    return kinds


def read_key_signature(arr, system, deg, cut, video_scale: bool = False
                       ) -> tuple[str, int] | None:
    """系统头部的调号：谱号与拍号之间的升降号计数；有还原号/混类/未知即 abstain。

    `video_scale`（仅 class-5）放宽调号区段宽度上限：视频帧抗锯齿会把相邻升降号粘成
    一个列 run，仍按竖笔配对计数（5♯ 整组实测宽 5.06 格），不猜。
    """
    items, _middle = header_items(arr, system, deg, cut)
    clef, _dots = clef_item(items, deg)
    if clef is None:
        return None
    timesig = timesig_item(items, deg)
    max_width = (skeleton_const.KEYSIG_VIDEO_RUN_MAX_W_DEG if video_scale
                 else skeleton_const.KEYSIG_RUN_MAX_W_DEG)
    kinds: list[str] = []
    for item in items:
        if item is clef or item is timesig or item["x0"] <= clef["x1"]:
            continue
        if (item["w"] < skeleton_const.KEYSIG_RUN_MIN_W_DEG * deg
                or item["w"] > max_width * deg):
            continue
        if item["bottom"] - item["top"] + 1 <= skeleton_const.CLEF_DOT_MAX_HEIGHT_DEG * deg:
            continue
        kinds.extend(stroke_kinds(strokes(item, deg), deg))
    if not kinds or any(kind == "natural" for kind in kinds) or len(set(kinds)) != 1:
        return None
    names = skeleton_const.KEY_NAMES_SHARP if kinds[0] == "sharp" else skeleton_const.KEY_NAMES_FLAT
    return names[min(len(kinds), 7)], len(kinds)


def detect_clef(arr, system, deg, cut) -> str | None:
    """低音谱号：头部第一条宽字形 + 右侧两个小圆点（F 谱号特征）。"""
    items, _middle = header_items(arr, system, deg, cut)
    clef, dots = clef_item(items, deg)
    return "bass" if clef is not None and dots >= 2 else None
