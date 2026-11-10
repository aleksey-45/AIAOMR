"""TAB 数字候选扫描：不抹弦线，只用线位置定带范围与弦号（规格 §2.1、§2.4）。

数字恰好画在弦线上，抹线会削掉数字；这些谱的弦线在数字处是断开的，所以数字是独立小
连通域，按形状过滤弦线/小节线/谱号即可。所有阈值都以弦距为单位，不写绝对像素。
带括号的品数（`(3)` / `(12)`）是"不重新弹"的写法：块照常返回、标 `tied=True`，括号不
计入字形数。本模块纯几何、无模型、无 IO。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

# 灰度跨度小于这个值就是空白图，没有墨迹可找。
_MIN_GRAY_SPAN = 8
# TAB 带上下边界：首线以上、末线以下各半个弦距。
_BAND_PAD_DEG = 0.50
# 字形候选尺寸范围（弦距）：实图品数数字约 0.5 宽、0.78 高、面积 0.15。
_GLYPH_MIN_WIDTH_DEG = 0.15
_GLYPH_MAX_WIDTH_DEG = 0.80
_GLYPH_MIN_HEIGHT_DEG = 0.45
_GLYPH_MAX_HEIGHT_DEG = 1.00
_GLYPH_MIN_AREA_DEG2 = 0.03
# 括号字形：`(3)` 的括号实测高 0.89–1.20 弦距、宽 0.26 弦距，比品数数字细而高。
# 判括号除了"窄"还要求"够高"：品数 `1` 也很窄（约 0.28 弦距宽）但只有约 0.75–0.79 弦距高。
_PAREN_MIN_HEIGHT_DEG = 0.85
_PAREN_MAX_WIDTH_DEG = 0.35
_PAREN_MAX_HEIGHT_DEG = 1.60
# 块内字形数上限：GP5 品数最多两位，再多当装饰扔掉。
_MAX_GLYPHS = 2
# 两个字形横向间隙不超过这么多倍弦距，就算同一个两位数。
_MERGE_GAP_DEG = 0.35
# 块中心离最近弦线超过半个弦距就不算落在弦上，不猜。
_MAX_STRING_DIST_DEG = 0.50
# 数字墨迹只会多（连音弧线/技巧记号粘在四周）不会少：尺寸超界的连通域不直接扔，
# 只要里面**包含**一个干净数字的墨迹（覆盖率够高），就按模板位置/尺寸算数字块。
_TEMPLATE_MIN_COVERAGE = 0.90
_TEMPLATE_MAX_WIDTH_DEG = 3.00
_TEMPLATE_MAX_HEIGHT_DEG = 2.20
_TEMPLATE_MAX_AREA_DEG2 = 0.80
# 滑弦斜线（`/`、`\`）也会落进 TAB 带且形状像数字：视频帧里斜线常与相邻两位数
# （如 `11`）连成一个 >2 字形的组，整组被 `_MAX_GLYPHS` 丢弃。滑弦斜线的高明显低于
# 同弦数字（实测 0.78 vs 0.92 弦距），按"同弦中位高"的相对高度 + 宽高比剔除。
_SLIDE_MAX_HEIGHT_RATIO = 0.82
_SLIDE_MIN_WIDTH_RATIO = 0.90
# 同一个大连通域里的两个模板匹配相距超过这个值才算两个数字。
_TEMPLATE_NMS_DEG = 0.50


@dataclass(frozen=True)
class DigitBlock:
    """TAB 带里的一个数字块（"12" 这类两位数合成一块，`glyphs` 记字形个数）。

    `tied=True` 表示数字被一对括号夹住（连音/幽灵音的"不重新弹"写法）：块仍然返回，
    但**不算新弹响**，调用方按需排除。
    """

    x_frac: float
    string: int
    left: int
    right: int
    top: int
    bottom: int
    glyphs: int
    tied: bool = False


@dataclass(frozen=True)
class DigitGlyph:
    """TAB 带里的单个字形候选（**未并块**；R-20 补充 anchor 用）。

    `left/right/top/bottom` 与 `DigitBlock` 同一坐标系，`x` 是字形中心，`string` 是按弦线
    换算的弦号。括号字形不返回（不是 onset，只影响连音标记）。
    """

    x: float
    left: int
    right: int
    top: int
    bottom: int
    string: int
    width: int


def ink_mask(image: np.ndarray) -> np.ndarray:
    """裁片自己的二值化：阈值取 (最小 + 最大) / 2，不依赖定位层的页面分位数。

    裁片一定同时有纸色和墨色，中点切分是自足的；字形切分（`glyphs.py`）用同一份掩码，
    保证两条链对"什么是墨迹"的判断一致。
    """
    low, high = float(image.min()), float(image.max())
    if high - low < _MIN_GRAY_SPAN:
        return np.zeros(image.shape, dtype=bool)
    return image < (low + high) / 2.0


def _mask_of(labels: np.ndarray, index: int, stats: np.ndarray) -> np.ndarray:
    """取出某个连通域的墨迹掩码（裁到它的外接框）。"""
    x = int(stats[index, cv2.CC_STAT_LEFT])
    y = int(stats[index, cv2.CC_STAT_TOP])
    width = int(stats[index, cv2.CC_STAT_WIDTH])
    height = int(stats[index, cv2.CC_STAT_HEIGHT])
    return (labels[y : y + height, x : x + width] == index).astype(np.uint8)


def _shape_candidates(
    stats: np.ndarray,
    labels: np.ndarray,
    count: int,
    band_top: int,
    start_col: int,
    line_rows: list[float],
    spacing: float,
) -> tuple[
    list[tuple[int, int, int, int, int, int]],
    list[np.ndarray],
    set[int],
]:
    """按形状挑出"像数字或括号"的连通域，顺带收集干净数字模板。

    返回 `(candidates, templates, strict)`；候选是
    `(left, right, top, bottom, 弦线下标, width)`，`strict` 是形状已合格的连通域下标。
    """
    min_width = _GLYPH_MIN_WIDTH_DEG * spacing
    max_width = _GLYPH_MAX_WIDTH_DEG * spacing
    min_height = _GLYPH_MIN_HEIGHT_DEG * spacing
    max_height = _GLYPH_MAX_HEIGHT_DEG * spacing
    paren_width = _PAREN_MAX_WIDTH_DEG * spacing
    paren_height = _PAREN_MAX_HEIGHT_DEG * spacing
    min_area = _GLYPH_MIN_AREA_DEG2 * spacing * spacing
    max_distance = _MAX_STRING_DIST_DEG * spacing

    candidates: list[tuple[int, int, int, int, int, int]] = []
    templates: list[np.ndarray] = []
    strict: set[int] = set()
    for index in range(1, count):
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        area = int(stats[index, cv2.CC_STAT_AREA])
        is_glyph = (
            min_width <= width <= max_width
            and min_height <= height <= max_height
            and area >= min_area
        )
        is_paren = (
            width <= paren_width
            and min_height <= height <= paren_height
            and area >= min_area
        )
        if not (is_glyph or is_paren):
            continue
        strict.add(index)
        if is_glyph:
            templates.append(_mask_of(labels, index, stats))
        left = int(stats[index, cv2.CC_STAT_LEFT]) + start_col
        top = int(stats[index, cv2.CC_STAT_TOP]) + band_top
        center_y = top + height / 2.0
        line_index = min(range(len(line_rows)), key=lambda i: abs(line_rows[i] - center_y))
        if abs(line_rows[line_index] - center_y) > max_distance:
            continue
        candidates.append((left, left + width - 1, top, top + height - 1, line_index, width))
    return candidates, templates, strict


def _template_candidates(
    stats: np.ndarray,
    labels: np.ndarray,
    count: int,
    band_top: int,
    start_col: int,
    line_rows: list[float],
    spacing: float,
    templates: list[np.ndarray],
    strict: set[int],
) -> list[tuple[int, int, int, int, int, int]]:
    """尺寸超界但包含干净数字墨迹的连通域：按模板位置/尺寸补数字候选。"""
    max_template_width = _TEMPLATE_MAX_WIDTH_DEG * spacing
    max_template_height = _TEMPLATE_MAX_HEIGHT_DEG * spacing
    max_template_area = _TEMPLATE_MAX_AREA_DEG2 * spacing * spacing
    max_distance = _MAX_STRING_DIST_DEG * spacing
    nms = _TEMPLATE_NMS_DEG * spacing
    candidates: list[tuple[int, int, int, int, int, int]] = []
    for index in range(1, count):
        if index in strict:
            continue
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        area = int(stats[index, cv2.CC_STAT_AREA])
        if width > max_template_width or height > max_template_height or area > max_template_area:
            continue
        mask = _mask_of(labels, index, stats)
        matches: list[tuple[float, int, int, int, int]] = []
        for template in templates:
            if template.shape[0] > mask.shape[0] or template.shape[1] > mask.shape[1]:
                continue
            result = cv2.matchTemplate(mask, template, cv2.TM_CCORR)
            top_left = np.unravel_index(int(np.argmax(result)), result.shape)
            coverage = float(result[top_left]) / float(template.sum())
            if coverage >= _TEMPLATE_MIN_COVERAGE:
                matches.append((coverage, int(top_left[1]), int(top_left[0]),
                                int(template.shape[1]), int(template.shape[0])))
        matches.sort(reverse=True)
        chosen: list[tuple[int, int, int, int]] = []
        for _coverage, offset_x, offset_y, ref_width, ref_height in matches:
            left = offset_x + int(stats[index, cv2.CC_STAT_LEFT])
            top = offset_y + int(stats[index, cv2.CC_STAT_TOP])
            if all(
                abs(left - other_left) > nms or abs(top - other_top) > nms
                for other_left, other_top, _other_width, _other_height in chosen
            ):
                chosen.append((left, top, ref_width, ref_height))
        for left, top, ref_width, ref_height in chosen:
            page_left = left + start_col
            page_top = top + band_top
            center_y = page_top + ref_height / 2.0
            line_index = min(range(len(line_rows)), key=lambda i: abs(line_rows[i] - center_y))
            if abs(line_rows[line_index] - center_y) > max_distance:
                continue
            candidates.append(
                (page_left, page_left + ref_width - 1,
                 page_top, page_top + ref_height - 1, line_index, ref_width)
            )
    return candidates


def _candidates(
    stats: np.ndarray,
    labels: np.ndarray,
    count: int,
    band_top: int,
    start_col: int,
    line_rows: list[float],
    spacing: float,
) -> list[tuple[int, int, int, int, int, int]]:
    """按形状挑候选；尺寸超界的连通域再用"模板墨迹包含"补一个数字候选。"""
    candidates, templates, strict = _shape_candidates(
        stats, labels, count, band_top, start_col, line_rows, spacing
    )
    if not templates:
        return candidates
    candidates.extend(
        _template_candidates(
            stats, labels, count, band_top, start_col, line_rows, spacing, templates, strict
        )
    )
    return candidates


def drop_slide_marks(
    candidates: list[tuple[int, int, int, int, int, int]],
    spacing: float,
) -> list[tuple[int, int, int, int, int, int]]:
    """剔除滑弦斜线候选：同弦中位高明显偏低且宽不小于高 → 是 `/`/`\\`，不是品数。

    只在**同一条弦线**内比中位高；数字高度基本一致，斜线明显更矮。返回保持 x 序的候选。
    """
    if not candidates:
        return []
    by_line: dict[int, list[tuple[int, int, int, int, int, int]]] = {}
    for item in candidates:
        by_line.setdefault(item[4], []).append(item)
    keep: list[tuple[int, int, int, int, int, int]] = []
    for items in by_line.values():
        heights = sorted(item[3] - item[2] for item in items)
        median = heights[len(heights) // 2]
        for item in items:
            height = item[3] - item[2]
            width = item[1] - item[0]
            if (median > 0 and height < _SLIDE_MAX_HEIGHT_RATIO * median
                    and width >= _SLIDE_MIN_WIDTH_RATIO * max(1, height)):
                continue
            keep.append(item)
    return sorted(keep, key=lambda item: (item[4], item[0]))


def assemble_blocks(
    candidates: list[tuple[int, int, int, int, int, int]],
    spacing: float,
) -> list[tuple[int, int, int, int, int, int, bool]]:
    """同弦、横向间隙小的候选合成块；左右各一个细窄括号的块标 `tied`。

    返回 `(left, right, top, bottom, 弦线下标, 字形数, tied)`；括号不计入字形数。
    """
    items = sorted(candidates, key=lambda item: (item[4], item[0]))
    merge_gap = _MERGE_GAP_DEG * spacing
    groups: list[list[tuple[int, int, int, int, int, int]]] = []
    for item in items:
        if groups and groups[-1][-1][4] == item[4] and item[0] - groups[-1][-1][1] - 1 <= merge_gap:
            groups[-1].append(item)
        else:
            groups.append([item])

    blocks: list[tuple[int, int, int, int, int, int, bool]] = []
    for group in groups:
        tied = False
        # `(3)` / `(12)`：一对细窄括号夹住数字；括号不是品数字形。裁片边界/合并可能只留下
        # 一个括号（六兆年 m34 的 `(9)`），所以左右各自剥离，剥到任一个就标 tied。
        while len(group) >= 2 and _is_paren(group[0], spacing):
            tied = True
            group = group[1:]
        while len(group) >= 2 and _is_paren(group[-1], spacing):
            tied = True
            group = group[:-1]
        if not group or len(group) > _MAX_GLYPHS:
            continue
        left = min(item[0] for item in group)
        right = max(item[1] for item in group)
        top = min(item[2] for item in group)
        bottom = max(item[3] for item in group)
        blocks.append((left, right, top, bottom, group[0][4], len(group), tied))
    return blocks


def _is_paren(candidate: tuple[int, int, int, int, int, int], spacing: float) -> bool:
    _, _, top, bottom, _, width = candidate
    height = bottom - top + 1
    return (
        width <= _PAREN_MAX_WIDTH_DEG * spacing
        and height >= _PAREN_MIN_HEIGHT_DEG * spacing
    )


def is_glyph_shaped(candidate: tuple[int, int, int, int, int, int], spacing: float) -> bool:
    """候选是否落在**数字字形**的形状范围里（§5.2 的 `_GLYPH_*` 口径）。

    括号与数字的分界就是这两组形状范围；不能只按"窄"过滤——品数 `1` 也很窄。
    """
    _left, _right, top, bottom, _line_index, width = candidate
    height = bottom - top + 1
    return (
        _GLYPH_MIN_WIDTH_DEG * spacing <= width <= _GLYPH_MAX_WIDTH_DEG * spacing
        and _GLYPH_MIN_HEIGHT_DEG * spacing <= height <= _GLYPH_MAX_HEIGHT_DEG * spacing
    )


def band_geometry(
    image: np.ndarray,
    tab_fracs: list[float],
    top_frac: float,
    bottom_frac: float,
    strip_frac: float,
) -> tuple[list[float], float, int, int, int] | None:
    """TAB 带几何：`(line_rows, spacing, band_top, band_bottom, start_col)`。

    由弦线比例算线行、弦距、带上下界（±`_BAND_PAD_DEG` 弦距）与起始列；数字扫描
    与斜线检测共用同一份口径。输入不可用（空图/弦线不足/带太窄）时返回 `None`。
    """
    image = np.asarray(image, dtype=np.float32)
    if image.ndim != 2 or len(tab_fracs) < 2:
        return None
    height, width = image.shape
    span = bottom_frac - top_frac
    if height <= 2 or width <= 2 or span <= 0.05:
        return None
    line_rows = [(top_frac + frac * span) * height for frac in tab_fracs]
    spacing = float(np.median(np.diff(line_rows)))
    if spacing <= 1.0:
        return None
    band_top = max(0, int(round(line_rows[0] - _BAND_PAD_DEG * spacing)))
    band_bottom = min(height, int(round(line_rows[-1] + _BAND_PAD_DEG * spacing)) + 1)
    start_col = max(0, int(round(strip_frac * width)))
    if band_bottom - band_top < 3 or width - start_col < 3:
        return None
    return line_rows, spacing, band_top, band_bottom, start_col


def scan_candidates(
    image: np.ndarray,
    tab_fracs: list[float],
    string_count: int,
    *,
    top_frac: float,
    bottom_frac: float,
    strip_frac: float,
) -> tuple[list[tuple[int, int, int, int, int, int]], list[float], float, int, int, int] | None:
    """TAB 带 → 逐字形候选（`scan_digits` 与 `scan_digit_glyphs` 共用的前半段）。

    返回 `(candidates, line_rows, spacing, band_top, band_bottom, start_col)`；
    输入不可用（空图/弦线不足/带太窄）时返回 `None`，调用方自己决定要不要并块。
    """
    image = np.asarray(image, dtype=np.float32)
    if string_count < 1:
        return None
    band = band_geometry(image, tab_fracs, top_frac, bottom_frac, strip_frac)
    if band is None:
        return None
    line_rows, spacing, band_top, band_bottom, start_col = band

    # 1) 带内连通域扫描。整个过程中不改动任何墨迹：没有掩码、没有擦线。
    ink = ink_mask(image)
    region = ink[band_top:band_bottom, start_col:].astype(np.uint8)
    count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    candidates = _candidates(stats, _labels, count, band_top, start_col, line_rows, spacing)
    if not candidates:
        return None
    return candidates, line_rows, spacing, band_top, band_bottom, start_col
