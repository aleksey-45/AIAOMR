"""TAB 数字块与逐字形的扫描入口：候选并块、按弦线定弦号（R-14、R-20）。"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from .digit_scan import (
    DigitBlock,
    DigitGlyph,
    assemble_blocks,
    drop_slide_marks,
    is_glyph_shaped,
    scan_candidates,
)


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
    所以第 0 条是最高音弦。`strip_frac`：裁片左端引用条占宽度的比例，条内不算。
    """
    image = np.asarray(image, dtype=np.float32)
    scanned = scan_candidates(
        image, tab_fracs, string_count,
        top_frac=top_frac, bottom_frac=bottom_frac, strip_frac=strip_frac,
    )
    if scanned is None:
        return []
    candidates, _line_rows, spacing, _band_top, _band_bottom, start_col = scanned
    width = image.shape[1]

    # 2b) 滑弦斜线不是品数；在并块前剔除，避免与 `11` 这类两位数连成 >2 字形组被整组丢弃。
    candidates = drop_slide_marks(list(candidates), spacing)

    # 3) 同一条弦上挨得近的候选合并成块；左右各一个括号的块标 tied。
    blocks = assemble_blocks(candidates, spacing)

    # 4) 块中心 → 弦号：IR 第 1 弦是最低音弦，而 tab_fracs 自上而下，所以第 0 条线是最高音弦。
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
    相邻字形间隙小于合并间隙时并块会把 3+ 字形组整组丢掉，但逐字形 x 仍然可靠。
    """
    image = np.asarray(image, dtype=np.float32)
    scanned = scan_candidates(
        image, tab_fracs, string_count,
        top_frac=top_frac, bottom_frac=bottom_frac, strip_frac=strip_frac,
    )
    if scanned is None:
        return []
    candidates, _line_rows, spacing, _band_top, _band_bottom, _start_col = scanned
    out: list[DigitGlyph] = []
    for left, right, top, bottom, line_index, width in drop_slide_marks(list(candidates), spacing):
        if not is_glyph_shaped((left, right, top, bottom, line_index, width), spacing):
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
    """一张裁片里 TAB 带的几何比例：扫块与字形切分共用同一份坐标。"""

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

    `strip_px` 是拼进来的谱号引用条宽度（裁片像素）；没有引用条时用 headerX1 在裁片内
    的位置当跳过区（防止 "TAB" 文字被当数字）。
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


def scan_blocks_in_crop(
    image: np.ndarray, layout: TabCropLayout, string_count: int
) -> list[DigitBlock]:
    """按 TabCropLayout 扫一张裁片里的数字块（scan_digits 的裁片入口）。"""
    return scan_digits(
        image,
        list(layout.tab_fracs),
        string_count,
        top_frac=layout.top_frac,
        bottom_frac=layout.bottom_frac,
        strip_frac=layout.strip_frac,
    )
