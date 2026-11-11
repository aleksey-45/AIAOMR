"""灰度观测模型（P1a）：纸色背景归一化 + 相对对比度 + 双阈值迟滞 + 质量门。

替代 `adaptive_cut` 的"内容分位数硬切"（缺陷见 GRAYSCALE-MODELING.md D1/D3/D4/D8）：
每页一次估纸色，把墨定义成相对对比度 `(paper-gray)/paper`，再分强/弱两档做连通迟滞，并给出质量门。
数值都是文献初值（待标定）：没有用 truth 或评测指标调过，只由合成退化样本约束。

`contrast` 是 0..1 的物理量（满墨=1）；`normalized()` 为兼容旧检测器另给旧灰度约定（低值=墨）。
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass
from typing import Any

import cv2
import numpy as np

# 纸色背景块尺寸（px）：块内取高分位抗墨迹，块间平滑消除块边界。
INK_BLOCK_PX = 64
# 纸色背景分位：墨迹/faint 内容只占少数像素，高分位近似"这一带的纸有多亮"。
INK_BACKGROUND_PERCENTILE = 90.0
# 强墨/弱墨的相对对比度阈值（待标定）。
INK_STRONG_DEFAULT = 0.45
INK_WEAK_DEFAULT = 0.25
# 质量门：contrast 高分位低于此值说明纸墨分布重叠（低对比）；强墨占比低于此值说明没有可靠锚点。
INK_MIN_CONTRAST = 0.15
INK_MIN_STRONG_FRACTION = 5e-4
INK_MIN_INK_FRACTION = 2e-3
# 纸色可分性用的对比度高阶分位（比 P95 稳：稀疏墨迹页也能取到墨）。
INK_SEPARATION_PERCENTILE = 99.0
# paper 下限，避免除零。
INK_PAPER_FLOOR = 1.0
# 半高宽沿一个方向的扫描半径（px）。
INK_FWHM_SCAN_PX = 12
# 谱线半宽：按 deg 缩放并夹在 [1, 3] px；跨线字形靠"线外紧邻行仍有墨"判定。
INK_STAFF_HALF_DEG = 18.0
INK_STAFF_MAX_HALF_PX = 3
INK_STAFF_GLYPH_CONTRAST = 0.12


@dataclass(frozen=True)
class InkObservation:
    """一页一次的灰度观测结果；`contrast` 是 0..1 物理量，数组只读共享。

    `cut` 是**归一化灰度刻度**上的阈值（与 `normalized()` 同刻度）：`normalized() < cut` 判墨。
    """

    gray: np.ndarray
    paper: np.ndarray
    contrast: np.ndarray
    strong: np.ndarray
    weak: np.ndarray
    cut: float
    quality: dict[str, Any]

    def normalized(self) -> np.ndarray:
        """旧灰度约定的归一化图（0=满墨、255=纸），供旧检测器 `arr < cut` 直接复用。"""
        return np.clip(np.rint(255.0 - self.contrast * 255.0), 0, 255).astype(np.uint8)


def _paper_background(gray: np.ndarray, block_px: int, percentile: float) -> np.ndarray:
    """分块高分位纸色 + 中值去孤块 + 双线性上采样（块边界不硬跳）。"""
    height, width = gray.shape
    block = max(8, int(block_px))
    rows = max(1, int(round(height / block)))
    cols = max(1, int(round(width / block)))
    grid = np.empty((rows, cols), dtype=np.float32)
    for row in range(rows):
        y0, y1 = row * height // rows, (row + 1) * height // rows
        for col in range(cols):
            x0, x1 = col * width // cols, (col + 1) * width // cols
            grid[row, col] = np.percentile(gray[y0:y1, x0:x1], percentile)
    if rows >= 3 and cols >= 3:
        grid = cv2.medianBlur(grid, 3)
    paper = cv2.resize(grid, (width, height), interpolation=cv2.INTER_LINEAR)
    return np.maximum(paper, INK_PAPER_FLOOR)


def _hysteresis(weak_raw: np.ndarray, strong: np.ndarray) -> np.ndarray:
    """弱墨只保留 8 连通到强墨的连通域；没连到强墨的弱墨（噪声/水印/孤立抗锯齿）丢弃。"""
    count, labels = cv2.connectedComponents(weak_raw.astype(np.uint8), connectivity=8)
    anchored = np.zeros(count, dtype=bool)
    anchored[np.unique(labels[strong])] = True
    anchored[0] = False
    return anchored[labels]


def _quality(
    gray: np.ndarray,
    contrast: np.ndarray,
    strong: np.ndarray,
    ink_fraction: float,
    background_percentile: float,
) -> dict[str, Any]:
    """纸墨可分性：没有墨、纸墨同灰、或没有强墨锚点时 `bimodal=False` 并给 reason。"""
    strong_fraction = float(strong.mean())
    p5, p95, p99 = (
        float(np.percentile(contrast, value))
        for value in (5.0, 95.0, INK_SEPARATION_PERCENTILE)
    )
    if p99 < INK_MIN_CONTRAST:
        bimodal, reason = False, "low_contrast"
    elif strong_fraction < INK_MIN_STRONG_FRACTION:
        bimodal, reason = False, "no_strong_ink"
    elif ink_fraction < INK_MIN_INK_FRACTION:
        bimodal, reason = False, "no_ink"
    else:
        bimodal, reason = True, None
    return {
        "paperPercentile": float(np.percentile(gray, background_percentile)),
        "backgroundPercentile": float(background_percentile),
        "inkFraction": ink_fraction,
        "strongFraction": strong_fraction,
        "contrastP5": p5,
        "contrastP95": p95,
        "contrastP99": p99,
        "bimodal": bimodal,
        "reason": reason,
    }


def observe(
    gray: np.ndarray,
    *,
    block_px: int = INK_BLOCK_PX,
    background_percentile: float = INK_BACKGROUND_PERCENTILE,
    strong: float = INK_STRONG_DEFAULT,
    weak: float = INK_WEAK_DEFAULT,
) -> InkObservation:
    """一页一次：估纸色、算相对对比度、强/弱双阈值迟滞、质量门。"""
    pixels = np.asarray(gray)
    if pixels.ndim != 2:
        raise ValueError("observe 需要单通道灰度图")
    gray_u8 = np.clip(pixels, 0, 255).astype(np.uint8)
    paper = _paper_background(gray_u8, block_px, background_percentile)
    contrast = np.clip(
        (paper - gray_u8.astype(np.float32)) / np.maximum(paper, INK_PAPER_FLOOR), 0.0, 1.0
    )
    strong_mask = contrast >= float(strong)
    weak_raw = contrast >= float(weak)
    weak_mask = _hysteresis(weak_raw, strong_mask)
    quality = _quality(gray_u8, contrast, strong_mask, float(weak_raw.mean()), background_percentile)
    cut = float(round(255.0 * (1.0 - float(weak))))
    return InkObservation(
        gray=gray_u8,
        paper=paper,
        contrast=contrast,
        strong=strong_mask,
        weak=weak_mask,
        cut=cut,
        quality=quality,
    )


def _half_width(profile: np.ndarray, left: int, right: int, level: float) -> float:
    """半高宽：两端按线性插值取亚像素边界（profile 是沿扫描方向的一维 contrast）。"""
    if left > 0 and float(profile[left]) > float(profile[left - 1]):
        low = float(profile[left - 1])
        left_edge = (left - 1) + (level - low) / (float(profile[left]) - low)
    else:
        left_edge = float(left)
    if right + 1 < profile.size and float(profile[right]) > float(profile[right + 1]):
        low = float(profile[right + 1])
        right_edge = right + (float(profile[right]) - level) / (float(profile[right]) - low)
    else:
        right_edge = float(right)
    return right_edge - left_edge


def thickness_fwhm(
    contrast: np.ndarray, x: int, y: int, axis: str = "vertical"
) -> float | None:
    """灰度半高宽：量细笔画厚度（梁/符干），不依赖二值 mask。

    `axis` 是扫描方向：`vertical` 沿列量横向笔画（梁）的竖向厚度，`horizontal` 沿行量竖向笔画宽度。
    (x, y) 不在墨上或该方向没有墨时返回 None。
    """
    field = np.asarray(contrast, dtype=np.float32)
    if field.ndim != 2:
        raise ValueError("thickness_fwhm 需要单通道 contrast 图")
    height, width = field.shape
    if not (0 <= x < width and 0 <= y < height):
        return None
    half = INK_FWHM_SCAN_PX
    if axis == "vertical":
        top, bottom = max(0, y - half), min(height, y + half + 1)
        profile, centre = field[top:bottom, x], y - top
    elif axis == "horizontal":
        left, right = max(0, x - half), min(width, x + half + 1)
        profile, centre = field[y, left:right], x - left
    else:
        raise ValueError("thickness_fwhm 的 axis 只支持 vertical / horizontal")
    peak = float(profile.max())
    if peak < INK_WEAK_DEFAULT or float(profile[centre]) < 0.5 * peak:
        return None
    level = 0.5 * peak
    left, right = centre, centre
    while left > 0 and float(profile[left - 1]) >= level:
        left -= 1
    while right + 1 < profile.size and float(profile[right + 1]) >= level:
        right += 1
    return _half_width(profile, left, right, level)


def remove_staff_lines(gray: np.ndarray, staff_lines: Sequence[float], deg: float) -> np.ndarray:
    """灰度域谱线减除：按线行中值估线模板，只在"线外没有连续墨迹"的列恢复纸色。

    跨线字形（符干/符头/休止钩）在线外紧邻行仍有墨，保留不动；不依赖二值 mask。
    """
    pixels = np.asarray(gray)
    if pixels.ndim != 2:
        raise ValueError("remove_staff_lines 需要单通道灰度图")
    out = pixels.astype(np.float32).copy()
    height, _ = out.shape
    paper = float(np.percentile(out, 90.0))
    half = max(1, min(INK_STAFF_MAX_HALF_PX, int(round(float(deg) / INK_STAFF_HALF_DEG))))
    for center in staff_lines:
        row = int(round(float(center)))
        top, bottom = row - half, row + half
        if top - 1 < 0 or bottom + 1 >= height:
            continue
        band = out[top : bottom + 1]
        template = np.median(band, axis=1)[:, None]
        upper, lower = out[top - 1], out[bottom + 1]
        glyph = np.minimum(upper, lower) <= paper - INK_STAFF_GLYPH_CONTRAST * paper
        erase = (band <= template) & ~glyph[None, :]
        fill = np.broadcast_to(np.maximum(upper, lower), band.shape)
        band[erase] = fill[erase]
    return np.clip(out, 0, 255).astype(pixels.dtype)
