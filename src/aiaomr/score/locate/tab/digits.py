"""扫描法读 TAB 数字：不抹弦线，只把线的位置当参考（规格 §2.1、§2.4）。

**为什么不再抹掉弦线。** 品数数字正好画在弦线上，抹掉线所在的行就会把数字一起削掉；
削掉多少取决于线厚和抗锯齿，会随裁片缩放漂移，而"看起来还剩多少"是没法验证的。
这里一个墨迹像素都不动：只用 `tab_fracs` 做两件事——

1. 定出 TAB 带的上下边界（第一条弦上方半个弦距 ~ 最末弦下方半个弦距）；
2. 判断每个数字块落在哪条弦上（块中心离哪条线最近）。

数字本身由连通域扫描找：这些谱的弦线在数字处是断开的（Клетка / NIGHT DANCER
实图已确认），所以数字是独立的小连通域；弦线、小节线、谱号与文字按形状过滤掉。
所有形状阈值都以**弦距**为单位，不写绝对像素。

带括号的品数（`(3)` / `(6)`）是连音/幽灵音的"不重新弹"写法：块照常返回，但标
`tied=True`、括号不计入字形数，调用方不要把它当成新弹响。判据是"一对细窄字形
夹住数字"，因为括号和窄的 `1` 形状接近，只靠单字形状分不开。

本模块纯几何、无模型、无 IO：输入是灰度数组与比例，输出是 `DigitBlock` 列表。
"""

from __future__ import annotations

from dataclasses import dataclass

import cv2
import numpy as np

# 灰度跨度小于这个值的图就是空白，没有墨迹可找。
_MIN_GRAY_SPAN = 8
# TAB 带的上下边界：首线以上、末线以下各半个弦距。
_BAND_PAD_DEG = 0.50
# 字形候选的尺寸范围（单位：弦距）。实图实测：品数数字约 0.5 宽、0.78 高、面积 0.15。
_GLYPH_MIN_WIDTH_DEG = 0.15
_GLYPH_MAX_WIDTH_DEG = 0.80
_GLYPH_MIN_HEIGHT_DEG = 0.45
_GLYPH_MAX_HEIGHT_DEG = 1.00
_GLYPH_MIN_AREA_DEG2 = 0.03
# 括号：`(3)` / `(6)` 这种"不重新弹"的连音/幽灵音。括号是细窄而高的字形，
# 实图实测高 1.04 弦距、宽 0.26 弦距，比品数数字高，所以单独给一组形状范围。
_PAREN_MAX_WIDTH_DEG = 0.35
_PAREN_MAX_HEIGHT_DEG = 1.60
# 块里的字形数上限：品数最多两位（GP5 的品数上限），再多的当装饰扔掉。
_MAX_GLYPHS = 2
# 两个字形之间的横向间隙不超过这么多倍弦距，就算同一个两位数。
_MERGE_GAP_DEG = 0.35
# 块中心离最近的弦线超过半个弦距，就不算"落在弦上"，不猜。
_MAX_STRING_DIST_DEG = 0.50
# 数字的墨迹只会多（连音弧线、技巧记号线粘在四周），不会少。尺寸超界的连通域不直接扔：
# 只要它里面**包含**一个干净数字的墨迹（覆盖率够高），就按模板的位置/尺寸算数字块。
_TEMPLATE_MIN_COVERAGE = 0.90
_TEMPLATE_MAX_WIDTH_DEG = 3.00
_TEMPLATE_MAX_HEIGHT_DEG = 2.20
_TEMPLATE_MAX_AREA_DEG2 = 0.80
# 同一个大连通域里可能粘着两个数字；匹配位置相距超过这个值才算两个。
_TEMPLATE_NMS_DEG = 0.50


@dataclass(frozen=True)
class DigitBlock:
    """TAB 带里的一个数字块（"12" 这类两位数合成一块，`glyphs` 记字形个数）。

    `tied`：数字被一对括号夹住（`(3)` / `(12)`），是连音/幽灵音的"不重新弹"写法。
    这类块仍然返回（位置、弦号、字形数都有用），但**不算新弹响**；调用方按需排除。
    """

    x_frac: float
    string: int
    left: int
    right: int
    top: int
    bottom: int
    glyphs: int
    tied: bool = False


def ink_mask(image: np.ndarray) -> np.ndarray:
    """裁片自己的二值化：阈值取 (最小 + 最大) / 2，不依赖定位层的页面分位数。

    裁片是单个系统的一小块，页面级的百分位阈值在这里没有意义；裁片里一定同时
    有纸色和墨色，所以中点切分是自足的。字形切分（glyphs.py）也用这一份掩码，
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


def _candidates(
    stats: np.ndarray,
    labels: np.ndarray,
    count: int,
    band_top: int,
    start_col: int,
    line_rows: list[float],
    spacing: float,
) -> list[tuple[int, int, int, int, int, int]]:
    """按形状挑出"像数字或括号"的连通域。

    返回 `(left, right, top, bottom, 弦线下标, width)`。品数数字与括号的形状范围不同：
    括号更细更高（`(3)` 实测高 1.04 弦距），所以在这里一起收进来，后面的分组再决定
    它是括号还是数字。长横条（弦线）、竖条（小节线）、谱号/文字都在这被挡掉。

    尺寸超界的连通域不直接判死：数字的墨迹只会多不会少，若它包含一个干净数字的墨迹
    （覆盖率 ≥ `_TEMPLATE_MIN_COVERAGE`），就按模板位置/尺寸补一个数字候选——这样
    "数字 + 连音弧线"不会被整块扔掉，也不需要把弧线剥离。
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

    if not templates:
        return candidates

    max_template_width = _TEMPLATE_MAX_WIDTH_DEG * spacing
    max_template_height = _TEMPLATE_MAX_HEIGHT_DEG * spacing
    max_template_area = _TEMPLATE_MAX_AREA_DEG2 * spacing * spacing
    nms = _TEMPLATE_NMS_DEG * spacing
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


def _assemble_blocks(
    candidates: list[tuple[int, int, int, int, int, int]],
    spacing: float,
) -> list[tuple[int, int, int, int, int, int, bool]]:
    """同弦、横向间隙小的候选合成块；左右各一个细窄括号的块标 `tied`。

    返回 `(left, right, top, bottom, 弦线下标, 字形数, tied)`。括号不计入字形数。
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
        # `(3)` / `(12)`：一对细窄括号夹住数字；括号不是品数字形。
        if len(group) >= 3 and _is_paren(group[0], spacing) and _is_paren(group[-1], spacing):
            tied = True
            group = group[1:-1]
        if not group or len(group) > _MAX_GLYPHS:
            continue
        left = min(item[0] for item in group)
        right = max(item[1] for item in group)
        top = min(item[2] for item in group)
        bottom = max(item[3] for item in group)
        blocks.append((left, right, top, bottom, group[0][4], len(group), tied))
    return blocks


def _is_paren(candidate: tuple[int, int, int, int, int, int], spacing: float) -> bool:
    return candidate[5] <= _PAREN_MAX_WIDTH_DEG * spacing


def _is_glyph_shaped(candidate: tuple[int, int, int, int, int, int], spacing: float) -> bool:
    """候选是否落在**数字字形**的形状范围里（宽/高都按 §5.2 的 `_GLYPH_*` 口径）。

    括号与数字的分界就是这两组形状范围：括号是"更细更高"的字形（宽 ≤0.35 弦距、
    高 1.04 弦距左右），数字是宽 0.15–0.80、高 0.45–1.00 弦距。不能用 `_is_paren`
    只按"窄"来过滤——品数 `1` 也很窄（真图 15–16 px ≈0.28 弦距），会被误删。
    """
    _left, _right, top, bottom, _line_index, width = candidate
    height = bottom - top + 1
    return (
        _GLYPH_MIN_WIDTH_DEG * spacing <= width <= _GLYPH_MAX_WIDTH_DEG * spacing
        and _GLYPH_MIN_HEIGHT_DEG * spacing <= height <= _GLYPH_MAX_HEIGHT_DEG * spacing
    )


@dataclass(frozen=True)
class DigitGlyph:
    """TAB 带里的单个字形候选（**未并块**；R-20 补充 anchor 用）。

    `left/right/top/bottom` 是图像坐标（与 `DigitBlock` 同一坐标系），`x` 是字形中心，
    `string` 是按弦线换算的弦号，`width` 是像素宽。括号字形（`(3)` 的括号）不返回：
    它们不是 onset，只影响连音标记。
    """

    x: float
    left: int
    right: int
    top: int
    bottom: int
    string: int
    width: int


def _scan_candidates(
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
    输入不可用（空图/弦线不足/带太窄）时返回 `None`。调用方自己决定要不要并块。
    """
    image = np.asarray(image, dtype=np.float32)
    if image.ndim != 2 or len(tab_fracs) < 2 or string_count < 1:
        return None
    height, width = image.shape
    span = bottom_frac - top_frac
    if height <= 2 or width <= 2 or span <= 0.05:
        return None

    # 1) 弦线的大致位置（比例 → 行像素），据此定 TAB 带的范围。
    line_rows = [(top_frac + frac * span) * height for frac in tab_fracs]
    spacing = float(np.median(np.diff(line_rows)))
    if spacing <= 1.0:
        return None
    band_top = max(0, int(round(line_rows[0] - _BAND_PAD_DEG * spacing)))
    band_bottom = min(height, int(round(line_rows[-1] + _BAND_PAD_DEG * spacing)) + 1)
    start_col = max(0, int(round(strip_frac * width)))
    if band_bottom - band_top < 3 or width - start_col < 3:
        return None

    # 2) 带内连通域扫描。整个过程中不改动任何墨迹：没有掩码、没有擦线。
    ink = ink_mask(image)
    region = ink[band_top:band_bottom, start_col:].astype(np.uint8)
    count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    candidates = _candidates(stats, _labels, count, band_top, start_col, line_rows, spacing)
    if not candidates:
        return None
    return candidates, line_rows, spacing, band_top, band_bottom, start_col


def scan_digits(
    image: np.ndarray,
    tab_fracs: list[float],
    string_count: int,
    *,
    top_frac: float,
    bottom_frac: float,
    strip_frac: float = 0.0,
) -> list[DigitBlock]:
    """扫出 TAB 带里的数字块，按 x 升序返回。

    `tab_fracs`：弦线在"真边框"（五线谱上沿到 TAB 下沿）内的纵向比例，自上而下，
    所以第 0 条是最高音弦。`top_frac` / `bottom_frac`：真边框在裁片内的上下边界比例。
    `strip_frac`：裁片左端引用条（谱号/调号条）占宽度的比例，条内不算。
    """
    image = np.asarray(image, dtype=np.float32)
    scanned = _scan_candidates(
        image, tab_fracs, string_count,
        top_frac=top_frac, bottom_frac=bottom_frac, strip_frac=strip_frac,
    )
    if scanned is None:
        return []
    candidates, _line_rows, spacing, _band_top, _band_bottom, start_col = scanned
    width = image.shape[1]

    # 3) 同一条弦上挨得近的候选合并成块；左右各一个括号的块标 tied（括号不计字形数）。
    blocks = _assemble_blocks(candidates, spacing)

    # 4) 块中心 → 弦号。IR 约定第 1 弦是最低音弦，而 tab_fracs 自上而下，所以
    #    第 0 条线是最高音弦 = stringCount。
    main_width = max(1, width - start_col)
    out: list[DigitBlock] = []
    for left, right, top, bottom, line_index, glyph_count, tied in blocks:
        string = string_count - int(line_index)
        if string < 1:
            continue
        out.append(
            DigitBlock(
                x_frac=float((int(left) + int(right)) / 2.0 - start_col) / main_width,
                string=string,
                left=int(left),
                right=int(right),
                top=int(top),
                bottom=int(bottom),
                glyphs=int(glyph_count),
                tied=bool(tied),
            )
        )
    out.sort(key=lambda block: block.x_frac)
    return out


def scan_digit_glyphs(
    image: np.ndarray,
    tab_fracs: list[float],
    string_count: int,
    *,
    top_frac: float,
    bottom_frac: float,
    strip_frac: float = 0.0,
) -> list[DigitGlyph]:
    """扫出 TAB 带里的**逐字形**候选（未并块），按 x 升序返回（R-20 补充 anchor 用）。

    与 `scan_digits` 共用同一套连通域/候选/弦线判定，但**不做块合并**：密集 32 分音符处
    相邻数字字形的间隙小于 `_MERGE_GAP_DEG`（0.35 弦距）时，`_assemble_blocks` 会把
    3+ 字形组整组丢掉（读不出值），但逐字形 x 仍然可靠，验证层可以拿它当"去哪里找符头"
    的搜索提示（只提示位置，不改读值语义）。括号字形（"更细更高"、不满足数字字形范围）
    按同一套 `_GLYPH_*` 形状范围反选过滤：不能只按"窄"过滤，品数 `1` 也是窄字形。
    """
    image = np.asarray(image, dtype=np.float32)
    scanned = _scan_candidates(
        image, tab_fracs, string_count,
        top_frac=top_frac, bottom_frac=bottom_frac, strip_frac=strip_frac,
    )
    if scanned is None:
        return []
    candidates, _line_rows, spacing, _band_top, _band_bottom, _start_col = scanned
    out: list[DigitGlyph] = []
    for left, right, top, bottom, line_index, width in candidates:
        if not _is_glyph_shaped((left, right, top, bottom, line_index, width), spacing):
            # 括号不是 onset（`(3)` 的连音标记），不许变成 anchor；品数 `1` 仍是数字字形。
            continue
        string = string_count - int(line_index)
        if string < 1:
            continue
        out.append(
            DigitGlyph(
                x=float((int(left) + int(right)) / 2.0),
                left=int(left),
                right=int(right),
                top=int(top),
                bottom=int(bottom),
                string=string,
                width=int(width),
            )
        )
    out.sort(key=lambda glyph: glyph.x)
    return out

@dataclass(frozen=True)
class TabCropLayout:
    """一张裁片里 TAB 带的几何比例：扫块与字形切分共用同一份坐标。

    之前这段计算写在 cli._attach_digit_geometry 里，字形链再算一遍就会漂；
    下沉到这里，任何拿裁片数组的调用方都用同一份。
    """

    top_frac: float
    bottom_frac: float
    tab_fracs: tuple[float, ...]
    strip_frac: float

    def line_rows(self, height: int) -> list[float]:
        """TAB 弦线在裁片里的行坐标（裁片像素）。"""
        span = self.bottom_frac - self.top_frac
        return [(self.top_frac + frac * span) * height for frac in self.tab_fracs]

    def spacing(self, height: int) -> float:
        """弦距（裁片像素）；弦线少于两条时返回 0。"""
        if len(self.tab_fracs) < 2:
            return 0.0
        diffs = [b - a for a, b in zip(self.tab_fracs, self.tab_fracs[1:])]
        return float(np.median(diffs)) * (self.bottom_frac - self.top_frac) * height


def crop_layout(
    system,
    crop_box,
    *,
    image_width: int,
    has_strip: bool = False,
    strip_px: float = 0.0,
) -> TabCropLayout:
    """把页面坐标的系统/裁片框换算成裁片内的 TAB 带比例。

    image_width：裁片图宽（上采样后的像素）。strip_px 是拼进来的谱号引用条宽度，
    也是裁片像素；没有引用条时用 headerX1 在裁片内的位置当跳过区（防止 "TAB" 文字被当数字）。
    """
    left, top, right, bottom = (float(value) for value in crop_box)
    if right - left < 8 or bottom - top < 4:
        raise ValueError("裁片太小，算不出 TAB 带布局")
    top_frac = (float(system.y0) - top) / (bottom - top)
    bottom_frac = (float(system.tabY1) - top) / (bottom - top)
    tab_fracs = tuple(
        (float(line) - float(system.y0)) / (float(system.tabY1) - float(system.y0))
        for line in system.tabLines
    )
    if has_strip:
        strip_frac = float(strip_px) / float(image_width) if image_width > 0 else 0.0
    else:
        strip_frac = max(0.0, min(0.9, (float(system.headerX1) - left) / (right - left)))
    return TabCropLayout(
        top_frac=top_frac,
        bottom_frac=bottom_frac,
        tab_fracs=tab_fracs,
        strip_frac=strip_frac,
    )


def scan_blocks_in_crop(image: np.ndarray, layout: TabCropLayout, string_count: int) -> list[DigitBlock]:
    """按 TabCropLayout 扫一张裁片里的数字块（scan_digits 的裁片入口）。"""
    return scan_digits(
        image,
        list(layout.tab_fracs),
        string_count,
        top_frac=layout.top_frac,
        bottom_frac=layout.bottom_frac,
        strip_frac=layout.strip_frac,
    )
