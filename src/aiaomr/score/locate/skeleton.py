"""骨架字形的定位与模板匹配（L3 locate）：印刷小节号 / 拍号 / 调号 / 谱号 / 休止计数。

模板全部来自**非留出真图**：`tests/fixtures/staff/gallery/export` 的 5 页 Guitar Pro 8
导出图（88 个印刷小节号、9 个印刷拍号、5 个调号实例）。模板由 `out/tmp/t0/gen_templates.py`
离线生成：归一化画布 16×24 二值掩码按行打包成 hex。四首评测曲只做留出验证。
本模块只做"图 → 字形事实"，条数推导与骨架合并在 `score/skeleton_cv.py`。
"""

from __future__ import annotations

from typing import Any

import cv2
import numpy as np

from .tab.glyphs import normalize

# ---- §5.2 登记的固定常量（改这些先改规格；判据与来源见 docs/detectors.md）------
TEXT_BAND_UP_DEG, TEXT_BAND_GAP_DEG = 2.2, 0.05
TEXT_GLYPH_MIN_H_DEG, TEXT_GLYPH_MAX_H_DEG = 0.70, 1.10
TEXT_GLYPH_MIN_ASPECT, TEXT_GLYPH_MAX_ASPECT = 0.10, 0.85
TEXT_GLYPH_MIN_AREA_DEG2 = 0.008
TEXT_TOKEN_GAP_DEG, TEXT_FIRST_ANCHOR_DEG = 0.35, 0.8
TEXT_ANCHOR_LEFT_DEG, TEXT_ANCHOR_WINDOW_DEG = 0.2, 2.0
TEXT_DIGIT_ACCEPT = 0.75
TIMESIG_RUN_MIN_W_DEG, TIMESIG_RUN_MAX_W_DEG = 0.55, 2.0
TIMESIG_MIN_H_DEG = 3.2
TIMESIG_DIGIT_ACCEPT = 0.75
KEYSIG_RUN_MIN_W_DEG, KEYSIG_RUN_MAX_W_DEG = 0.2, 2.2
STROKE_PEAK_RATIO, STROKE_MERGE_PX = 0.60, 2
STROKE_MIN_WIDTH_DEG, STROKE_MAX_WIDTH_DEG = 0.06, 0.40
STROKE_PAIR_MAX_GAP_DEG, STROKE_ALIGN_TOL_DEG = 0.9, 0.30
STROKE_OFFSET_MIN_DEG = 0.40
CLEF_MIN_WIDTH_DEG, CLEF_MIN_HEIGHT_DEG = 1.2, 3.3
CLEF_DOT_MAX_HEIGHT_DEG = 1.5
COUNT_BAND_UP_DEG = 3.3
COUNT_DIGIT_MIN_H_DEG, COUNT_DIGIT_MAX_H_DEG = 1.4, 3.2
COUNT_DIGIT_MIN_ASPECT, COUNT_DIGIT_MAX_ASPECT = 0.35, 1.05
COUNT_DIGIT_ACCEPT = 0.45
COUNT_HOLE_CENTROID_TOL = 0.18
LINE_ROW_PAD_PX = 1
CANVAS_WIDTH, CANVAS_HEIGHT = 16, 24

_TEXT_DIGITS_HEX = {
    "0": "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "1": "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "2": "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "3": "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "4": "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "5": "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "6": "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7": "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "8": "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "9": "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
}
_TIMESIG_DIGITS_HEX = {
    "2": "00000000000038fcf87ffc7ffc3ffe3ffe7ffc7f7c7f00fe01f007c00f803fc37ffffffffffffffee3fc000000000000",
    "4": "00000000000007e007e00fe00ff80ff81ff81ff81ff83cf879f8f9fcffffffffffff01f801f803fc07fe000000000000",
}


def _decode(hex_text: str) -> np.ndarray:
    bits = np.unpackbits(np.frombuffer(bytes.fromhex(hex_text), dtype=np.uint8))
    return (bits.reshape(CANVAS_HEIGHT, CANVAS_WIDTH) > 0.30).astype(np.float32)


TEXT_DIGITS = {label: _decode(text) for label, text in _TEXT_DIGITS_HEX.items()}
TIMESIG_DIGITS = {label: _decode(text) for label, text in _TIMESIG_DIGITS_HEX.items()}
#: 升降号个数 → Guitar Pro 大调名（1–7 个升降号）。
KEY_NAMES_SHARP = ("CMajor", "GMajor", "DMajor", "AMajor", "EMajor", "BMajor", "F#Major", "C#Major")
KEY_NAMES_FLAT = ("CMajor", "FMajor", "BbMajor", "EbMajor", "AbMajor", "DbMajor", "GbMajor", "CbMajor")


def gray(image: Any) -> np.ndarray:
    return np.asarray(image.convert("L"), dtype=np.uint8)


def page_cut(arr: np.ndarray) -> float:
    return max(60.0, min(200.0, float(np.percentile(arr, 80)) - 60.0))


def page_region(image: Any) -> tuple[np.ndarray, float]:
    """一页只转一次：整页灰度 + 分位阈值，skeleton / 号链 / 休止计数共用。"""
    arr = gray(image)
    return arr, page_cut(arr)


def _band(arr, top, bottom, left, right, cut, staff_lines=None):
    """一条带（墨迹掩码 0/1）；给了 `staff_lines` 就抹掉这些行 ±1 px。"""
    y0, y1 = max(0, int(top)), min(arr.shape[0], int(bottom))
    x0, x1 = max(0, int(left)), min(arr.shape[1], int(right))
    mask = (arr[y0:y1, x0:x1] < cut).astype(np.uint8)
    for line in staff_lines or ():
        row = int(round(float(line))) - y0
        for delta in range(-LINE_ROW_PAD_PX, LINE_ROW_PAD_PX + 1):
            if 0 <= row + delta < mask.shape[0]:
                mask[row + delta, :] = 0
    return mask, y0, x0


def _runs(mask: np.ndarray, min_width: int = 2) -> list[tuple[int, int]]:
    cols = (mask.sum(axis=0) > 0).astype(np.uint8)
    found, start = [], None
    for column, value in enumerate(cols):
        if value and start is None:
            start = column
        elif not value and start is not None:
            found.append((start, column - 1))
            start = None
    if start is not None:
        found.append((start, len(cols) - 1))
    return [run for run in found if run[1] - run[0] + 1 >= min_width]


def _trim(sub: np.ndarray) -> np.ndarray | None:
    rows = np.flatnonzero(sub.any(axis=1))
    return None if rows.size == 0 else sub[rows[0]: rows[-1] + 1]


def _holes(mask: np.ndarray) -> int:
    _contours, hierarchy = cv2.findContours(
        (mask > 0).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_SIMPLE)
    return 0 if hierarchy is None else int(sum(1 for row in hierarchy[0] if row[3] >= 0))


def _hole_centroid(mask: np.ndarray) -> float | None:
    """最大内孔的纵向重心（0=顶、1=底）；没有孔返回 None。"""
    contours, hierarchy = cv2.findContours(
        (mask > 0).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_SIMPLE
    )
    if hierarchy is None:
        return None
    best: np.ndarray | None = None
    for index, row in enumerate(hierarchy[0]):
        if row[3] < 0:
            continue
        filled = np.zeros_like(mask)
        cv2.drawContours(filled, contours, index, 1, -1)
        if best is None or filled.sum() > best.sum():
            best = filled
    if best is None or best.sum() == 0:
        return None
    return float(np.nonzero(best)[0].mean()) / float(mask.shape[0])


def score(piece: np.ndarray, templates: dict[str, np.ndarray]) -> list[tuple[float, str]]:
    """归一化后的模板分 `[(分, 标签)]`，降序。"""
    norm = normalize(piece)
    return sorted(
        ((float(np.dot(norm.ravel(), t.ravel()) / (np.linalg.norm(norm) * np.linalg.norm(t) + 1e-9)), label)
         for label, t in templates.items()),
        reverse=True,
    )


TEMPLATE_HOLES = {label: _holes((t > 0).astype(np.uint8)) for label, t in TEXT_DIGITS.items()}
TEMPLATE_HOLE_CENTROIDS = {label: _hole_centroid((t > 0).astype(np.uint8))
                           for label, t in TEXT_DIGITS.items()}


def _digit(piece: np.ndarray, templates: dict[str, np.ndarray], accept: float) -> str | None:
    scores = score(piece, templates)
    return scores[0][1] if scores and scores[0][0] >= accept else None


def _text_glyphs(arr, system, deg, cut) -> list[dict]:
    mask, _y0, x0 = _band(
        arr, system.y0 - TEXT_BAND_UP_DEG * deg, system.y0 - TEXT_BAND_GAP_DEG * deg,
        system.measures[0].x0 - 1.5 * deg, system.measures[-1].x1 + 1, cut)
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    out = []
    for index in range(1, count):
        x, y, w, h, area = stats[index]
        if not (TEXT_GLYPH_MIN_H_DEG * deg <= h <= TEXT_GLYPH_MAX_H_DEG * deg):
            continue
        if not (TEXT_GLYPH_MIN_ASPECT * h <= w <= TEXT_GLYPH_MAX_ASPECT * h):
            continue
        if area < TEXT_GLYPH_MIN_AREA_DEG2 * deg * deg:
            continue
        out.append({"x": int(x) + x0, "w": int(w),
                    "mask": (labels[y: y + h, x: x + w] == index).astype(np.uint8)})
    out.sort(key=lambda glyph: glyph["x"])
    return out


def _tokens(glyphs: list[dict], deg: float) -> list[list[dict]]:
    groups: list[list[dict]] = []
    for glyph in glyphs:
        if groups and glyph["x"] - (groups[-1][-1]["x"] + groups[-1][-1]["w"]) <= TEXT_TOKEN_GAP_DEG * deg:
            groups[-1].append(glyph)
        else:
            groups.append([glyph])
    return groups


def read_printed_measures(pageset, images, facts=None) -> dict[int, int]:
    """每个显示小节的印刷小节号（`index → 号`）；`facts` 为每页缓存，缺省现算。"""
    printed: dict[int, int] = {}
    for page_number, (page, image) in enumerate(zip(pageset.pages, images), start=1):
        region = facts.get(page_number) if facts else None
        arr, cut = region if region is not None else page_region(image)
        for system in page.systems:
            deg = (system.y1 - system.y0) / 4.0
            tokens = _tokens(_text_glyphs(arr, system, deg, cut), deg)
            for position, box in enumerate(system.measures):
                anchor = (system.headerX1 + TEXT_FIRST_ANCHOR_DEG * deg if position == 0
                          else box.x0 - TEXT_ANCHOR_LEFT_DEG * deg)
                chosen, best = None, TEXT_ANCHOR_WINDOW_DEG * deg
                for token in tokens:
                    center = token[0]["x"] + (token[-1]["x"] + token[-1]["w"] - token[0]["x"]) / 2.0
                    distance = abs(center - anchor)
                    if distance < best:
                        chosen, best = token, distance
                if chosen is None:
                    continue
                digits = [_digit(glyph["mask"], TEXT_DIGITS, TEXT_DIGIT_ACCEPT) for glyph in chosen]
                if all(digit is not None for digit in digits):
                    printed[box.index] = int("".join(digits))
    return printed


def read_count_glyph(arr, system, deg, cut, box) -> tuple[int | None, bool]:
    """休止条上方的大号计数字形：返回 `(数字 | None, 是否存在字形)`。

    "存在"用于交叉核对印刷号跳变（真休止条上方一定印计数；普通小节上方没有大字形），
    数字本身在衬线粗体上不可靠（ND 的 5/3 会读错），所以跳变条数优先用印刷号之差。
    """
    mask, _y0, _x0 = _band(
        arr, system.y0 - COUNT_BAND_UP_DEG * deg, system.y0 - TEXT_BAND_GAP_DEG * deg,
        box.x0, box.x1, cut,
    )
    count, labels, stats, _centroids = cv2.connectedComponentsWithStats(mask, connectivity=8)
    best: tuple[float, str] | None = None
    present = False
    for index in range(1, count):
        x, y, w, h, _area = stats[index]
        if not (COUNT_DIGIT_MIN_H_DEG * deg <= h <= COUNT_DIGIT_MAX_H_DEG * deg):
            continue
        if not (COUNT_DIGIT_MIN_ASPECT * h <= w <= COUNT_DIGIT_MAX_ASPECT * h):
            continue
        piece = (labels[y: y + h, x: x + w] == index).astype(np.uint8)
        holes, centroid = _holes(piece), _hole_centroid(piece)
        candidates = {}
        for label, template in TEXT_DIGITS.items():
            if label == "1" or TEMPLATE_HOLES[label] != holes:
                continue
            if centroid is not None:
                template_centroid = TEMPLATE_HOLE_CENTROIDS[label]
                if template_centroid is None or abs(template_centroid - centroid) > COUNT_HOLE_CENTROID_TOL:
                    continue
            candidates[label] = template
        if not candidates:
            continue
        present = True
        scores = score(piece, candidates)
        if scores and (best is None or scores[0][0] > best[0]):
            best = scores[0]
    if best is None or best[0] < COUNT_DIGIT_ACCEPT or int(best[1]) < 2:
        return None, present
    return int(best[1]), present


def _header_items(arr, system, deg, cut):
    mask, y0, x0 = _band(
        arr, system.y0 - 0.7 * deg, system.y1 + 0.7 * deg,
        system.headerX0, system.headerX1 + 3, cut, system.staffLines)
    middle = int(round(float(system.staffLines[2]))) - y0
    out = []
    for run in _runs(mask):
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


def _clef_item(items, deg) -> tuple[dict | None, int]:
    for position, item in enumerate(items):
        if item["w"] >= CLEF_MIN_WIDTH_DEG * deg and item["bottom"] - item["top"] + 1 >= CLEF_MIN_HEIGHT_DEG * deg:
            dots = 0
            for other in items[position + 1: position + 4]:
                if other["bottom"] - other["top"] + 1 > CLEF_DOT_MAX_HEIGHT_DEG * deg:
                    continue
                count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(
                    other["mask"], connectivity=8)
                dots += sum(1 for index in range(1, count)
                            if stats[index, cv2.CC_STAT_HEIGHT] <= CLEF_DOT_MAX_HEIGHT_DEG * deg)
            return item, dots
    return None, 0


def _timesig_item(items, deg) -> dict | None:
    """拍号：最后一个"上下两半都有墨、宽度/高度都落在拍号尺寸里"的列段。

    高度下限把调号升降号（2.4–2.8 格）排除，宽度上限把低音谱号（约 2.1 格）排除。"""
    candidates = [
        item for item in items
        if item["split"]
        and TIMESIG_RUN_MIN_W_DEG * deg <= item["w"] <= TIMESIG_RUN_MAX_W_DEG * deg
        and item["bottom"] - item["top"] + 1 >= TIMESIG_MIN_H_DEG * deg
    ]
    return candidates[-1] if candidates else None


def read_time_signature(arr, system, deg, cut) -> tuple[int, int] | None:
    """系统头部最右一个上下两半都有墨的列段 = 拍号，按第三线切两数字。"""
    items, middle = _header_items(arr, system, deg, cut)
    item = _timesig_item(items, deg)
    if item is None:
        return None
    top, bottom = _trim(item["mask"][:middle]), _trim(item["mask"][middle + 1:])
    if top is None or bottom is None:
        return None
    beats = _digit(top, TIMESIG_DIGITS, TIMESIG_DIGIT_ACCEPT)
    beat_type = _digit(bottom, TIMESIG_DIGITS, TIMESIG_DIGIT_ACCEPT)
    if beats is None or beat_type is None:
        return None
    return int(beats), int(beat_type)


def _strokes(item, deg) -> list[dict]:
    cols = item["mask"].sum(axis=0).astype(np.float32)
    peak = float(cols.max()) if cols.size else 0.0
    if peak <= 0:
        return []
    tall = np.flatnonzero(cols >= STROKE_PEAK_RATIO * peak)
    if tall.size == 0:
        return []
    groups: list[list[int]] = [[int(tall[0])]]
    for column in tall[1:]:
        if int(column) - groups[-1][-1] <= STROKE_MERGE_PX:
            groups[-1].append(int(column))
        else:
            groups.append([int(column)])
    strokes = []
    for group in groups:
        if not (STROKE_MIN_WIDTH_DEG <= (group[-1] - group[0] + 1) / deg <= STROKE_MAX_WIDTH_DEG):
            continue
        rows = np.flatnonzero(item["mask"][:, group].any(axis=1))
        if rows.size:
            strokes.append({"x": (group[0] + group[-1]) / 2.0,
                            "top": int(rows[0]), "bottom": int(rows[-1])})
    return strokes


def stroke_kinds(strokes, deg) -> list[str]:
    """竖笔序列 → 升降号类别：单笔=降号、双笔齐平=升号、双笔错位=还原号。"""
    kinds: list[str] = []
    index = 0
    while index < len(strokes):
        first = strokes[index]
        second = strokes[index + 1] if index + 1 < len(strokes) else None
        if second is not None and (second["x"] - first["x"]) / deg <= STROKE_PAIR_MAX_GAP_DEG:
            top_offset = abs(first["top"] - second["top"]) / deg
            bottom_offset = abs(first["bottom"] - second["bottom"]) / deg
            if top_offset <= STROKE_ALIGN_TOL_DEG and bottom_offset <= STROKE_ALIGN_TOL_DEG:
                kinds.append("sharp")
                index += 2
                continue
            if max(top_offset, bottom_offset) >= STROKE_OFFSET_MIN_DEG:
                kinds.append("natural")
                index += 2
                continue
        kinds.append("flat")
        index += 1
    return kinds


def read_key_signature(arr, system, deg, cut) -> tuple[str, int] | None:
    """系统头部的调号：谱号与拍号之间的升降号计数；有还原号/混类/未知即 abstain。"""
    items, _middle = _header_items(arr, system, deg, cut)
    clef, _dots = _clef_item(items, deg)
    if clef is None:
        return None
    timesig = _timesig_item(items, deg)
    kinds: list[str] = []
    for item in items:
        if item is clef or item is timesig or item["x0"] <= clef["x1"]:
            continue
        if item["w"] < KEYSIG_RUN_MIN_W_DEG * deg or item["w"] > KEYSIG_RUN_MAX_W_DEG * deg:
            continue
        if item["bottom"] - item["top"] + 1 <= CLEF_DOT_MAX_HEIGHT_DEG * deg:
            continue
        kinds.extend(stroke_kinds(_strokes(item, deg), deg))
    if not kinds or any(kind == "natural" for kind in kinds) or len(set(kinds)) != 1:
        return None
    names = KEY_NAMES_SHARP if kinds[0] == "sharp" else KEY_NAMES_FLAT
    return names[min(len(kinds), 7)], len(kinds)


def detect_clef(arr, system, deg, cut) -> str | None:
    """低音谱号：头部第一条宽字形 + 右侧两个小圆点（F 谱号特征）。"""
    items, _middle = _header_items(arr, system, deg, cut)
    clef, dots = _clef_item(items, deg)
    return "bass" if clef is not None and dots >= 2 else None
