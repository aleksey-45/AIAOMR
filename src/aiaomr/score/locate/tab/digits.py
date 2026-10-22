"""扫描法读 TAB 数字：不抹弦线，只把线的位置当参考（规格 §2.1、§2.4）。

**为什么不再抹掉弦线。** 品数数字正好画在弦线上，抹掉线所在的行就会把数字一起削掉；
削掉多少取决于线厚和抗锯齿，会随裁片缩放漂移，而"看起来还剩多少"是没法验证的。
这里一个墨迹像素都不动：只用 `tab_fracs` 做两件事——

1. 定出 TAB 带的上下边界（第一条弦上方半个弦距 ~ 最末弦下方半个弦距）；
2. 判断每个数字块落在哪条弦上（块中心离哪条线最近）。

数字本身由连通域扫描找：这些谱的弦线在数字处是断开的（Клетка / NIGHT DANCER
实图已确认），所以数字是独立的小连通域；弦线、小节线、谱号与文字按形状过滤掉。
所有形状阈值都以**弦距**为单位，不写绝对像素。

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
# 块里的字形数上限：品数最多两位（GP5 的品数上限），再多的当装饰扔掉。
_MAX_GLYPHS = 2
# 两个字形之间的横向间隙不超过这么多倍弦距，就算同一个两位数。
_MERGE_GAP_DEG = 0.35
# 块中心离最近的弦线超过半个弦距，就不算"落在弦上"，不猜。
_MAX_STRING_DIST_DEG = 0.50


@dataclass(frozen=True)
class DigitBlock:
    """TAB 带里的一个数字块（"12" 这类两位数合成一块，`glyphs` 记字形个数）。"""

    x_frac: float
    string: int
    left: int
    right: int
    top: int
    bottom: int
    glyphs: int


def _ink(image: np.ndarray) -> np.ndarray:
    """裁片自己的二值化：阈值取 (最小 + 最大) / 2，不依赖定位层的页面分位数。

    裁片是单个系统的一小块，页面级的百分位阈值在这里没有意义；裁片里一定同时
    有纸色和墨色，所以中点切分是自足的。
    """
    low, high = float(image.min()), float(image.max())
    if high - low < _MIN_GRAY_SPAN:
        return np.zeros(image.shape, dtype=bool)
    return image < (low + high) / 2.0


def _glyph_candidates(
    stats: np.ndarray,
    count: int,
    band_top: int,
    start_col: int,
    line_rows: list[float],
    spacing: float,
) -> list[tuple[int, int, int, int, int]]:
    """按形状挑出"像数字"的连通域，返回 (left, right, top, bottom, 弦线下标)。"""
    min_width = _GLYPH_MIN_WIDTH_DEG * spacing
    max_width = _GLYPH_MAX_WIDTH_DEG * spacing
    min_height = _GLYPH_MIN_HEIGHT_DEG * spacing
    max_height = _GLYPH_MAX_HEIGHT_DEG * spacing
    min_area = _GLYPH_MIN_AREA_DEG2 * spacing * spacing
    max_distance = _MAX_STRING_DIST_DEG * spacing

    glyphs: list[tuple[int, int, int, int, int]] = []
    for index in range(1, count):
        width = int(stats[index, cv2.CC_STAT_WIDTH])
        height = int(stats[index, cv2.CC_STAT_HEIGHT])
        area = int(stats[index, cv2.CC_STAT_AREA])
        # 长横条（弦线、连梁）太矮，竖条（小节线）太高，谱号/文字太大——都在这里被挡掉。
        if not (min_width <= width <= max_width):
            continue
        if not (min_height <= height <= max_height):
            continue
        if area < min_area:
            continue
        left = int(stats[index, cv2.CC_STAT_LEFT]) + start_col
        top = int(stats[index, cv2.CC_STAT_TOP]) + band_top
        center_y = top + height / 2.0
        line_index = min(range(len(line_rows)), key=lambda i: abs(line_rows[i] - center_y))
        if abs(line_rows[line_index] - center_y) > max_distance:
            continue
        glyphs.append((left, left + width - 1, top, top + height - 1, line_index))
    return glyphs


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
    if image.ndim != 2 or len(tab_fracs) < 2 or string_count < 1:
        return []
    height, width = image.shape
    span = bottom_frac - top_frac
    if height <= 2 or width <= 2 or span <= 0.05:
        return []

    # 1) 弦线的大致位置（比例 → 行像素），据此定 TAB 带的范围。
    line_rows = [(top_frac + frac * span) * height for frac in tab_fracs]
    spacing = float(np.median(np.diff(line_rows)))
    if spacing <= 1.0:
        return []
    band_top = max(0, int(round(line_rows[0] - _BAND_PAD_DEG * spacing)))
    band_bottom = min(height, int(round(line_rows[-1] + _BAND_PAD_DEG * spacing)) + 1)
    start_col = max(0, int(round(strip_frac * width)))
    if band_bottom - band_top < 3 or width - start_col < 3:
        return []

    # 2) 带内连通域扫描。整个过程中不改动任何墨迹：没有掩码、没有擦线。
    ink = _ink(image)
    region = ink[band_top:band_bottom, start_col:].astype(np.uint8)
    count, _labels, stats, _centroids = cv2.connectedComponentsWithStats(region, connectivity=8)
    glyphs = _glyph_candidates(stats, count, band_top, start_col, line_rows, spacing)
    if not glyphs:
        return []

    # 3) 同一条弦上挨得近的字形合并成一个数字块（"12" = 两个字形成一块）。
    glyphs.sort(key=lambda glyph: (glyph[4], glyph[0]))
    merge_gap = _MERGE_GAP_DEG * spacing
    blocks: list[list[int]] = []  # [弦线下标, left, right, top, bottom, 字形数]
    for left, right, top, bottom, line_index in glyphs:
        if (
            blocks
            and blocks[-1][0] == line_index
            and left - int(blocks[-1][2]) - 1 <= merge_gap
        ):
            blocks[-1][2] = right
            blocks[-1][3] = min(int(blocks[-1][3]), top)
            blocks[-1][4] = max(int(blocks[-1][4]), bottom)
            blocks[-1][5] = int(blocks[-1][5]) + 1
        else:
            blocks.append([line_index, left, right, top, bottom, 1])

    # 4) 块中心 → 弦号。IR 约定第 1 弦是最低音弦，而 tab_fracs 自上而下，所以
    #    第 0 条线是最高音弦 = stringCount。
    main_width = max(1, width - start_col)
    out: list[DigitBlock] = []
    for line_index, left, right, top, bottom, glyph_count in blocks:
        if int(glyph_count) > _MAX_GLYPHS:
            continue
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
            )
        )
    out.sort(key=lambda block: block.x_frac)
    return out
