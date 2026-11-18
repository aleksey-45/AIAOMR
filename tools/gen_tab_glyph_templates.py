#!/usr/bin/env python3
"""从 assets/glyphs/*.svg 生成 TAB 数字字形软模板（C++ 数据文件）。

旧 Python v0 的 TAB 字形资产（本项目刻印样本矢量化，无第三方字体）迁入本仓库后，用与本仓库
C++ 分类器完全一致的归一化流程生成 16x24 模板：
  栅格化 64px -> 紧外接框 -> 面积平均缩放 letterbox -> 5 抽头高斯 -> 6bit 量化。
另生成一版 thin（64px 腐蚀 1 次）给 V 视频尺度（笔画更细）用。

用法：python tools/gen_tab_glyph_templates.py
输出：src/measure/tab/tab_glyph_svg_templates.cpp（生成文件，勿手改）
"""
from __future__ import annotations

import math
import re
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets" / "glyphs"
OUTPUT = ROOT / "src" / "measure" / "tab" / "tab_glyph_svg_templates.cpp"
RENDER_HEIGHT = 64
CANVAS_W, CANVAS_H = 16, 24
LEVELS = 63
LABELS = [str(d) for d in range(10)]


def parse_svg(text: str):
    paths = []
    for match in re.finditer(r'<path d="([^"]+)"\s+fill="([^"]+)"', text):
        polygons = [[]]
        for command, args in re.findall(r"([MLZ])\s*([-\d.,\s]*)", match.group(1)):
            if command == "Z":
                if len(polygons[-1]) >= 3:
                    polygons.append([])
                continue
            numbers = [float(v) for v in re.findall(r"-?\d+\.?\d*", args)]
            for x, y in zip(numbers[0::2], numbers[1::2]):
                polygons[-1].append((x, y))
        for polygon in polygons:
            if len(polygon) >= 3:
                paths.append((polygon, match.group(2)))
    return paths


def render(text: str, height: int = RENDER_HEIGHT) -> np.ndarray:
    scale = height / 100.0
    width = max(1, int(round(100 * scale)))
    canvas = np.full((height, width), 255, dtype=np.uint8)
    for polygon, fill in parse_svg(text):
        points = np.array([[int(round(x * scale)), int(round(y * scale))] for x, y in polygon],
                          dtype=np.int32)
        cv2.fillPoly(canvas, [points], 0 if fill == "#000" else 255)
    ink = (canvas < 128).astype(np.uint8)
    if ink.sum() == 0:
        return ink
    ys, xs = np.nonzero(ink)
    return ink[ys.min(): ys.max() + 1, xs.min(): xs.max() + 1]


def area_resize(src: np.ndarray, dst_w: int, dst_h: int) -> np.ndarray:
    src_h, src_w = src.shape
    dst = np.zeros((dst_h, dst_w), dtype=np.float64)
    for y in range(dst_h):
        sy0 = y * src_h / dst_h
        sy1 = (y + 1) * src_h / dst_h
        iy0, iy1 = int(math.floor(sy0)), min(src_h, int(math.ceil(sy1)))
        for x in range(dst_w):
            sx0 = x * src_w / dst_w
            sx1 = (x + 1) * src_w / dst_w
            ix0, ix1 = int(math.floor(sx0)), min(src_w, int(math.ceil(sx1)))
            total = 0.0
            weight = 0.0
            for iy in range(iy0, iy1):
                cy = min(iy + 1, sy1) - max(iy, sy0)
                if cy <= 0:
                    continue
                for ix in range(ix0, ix1):
                    cx = min(ix + 1, sx1) - max(ix, sx0)
                    if cx <= 0:
                        continue
                    total += float(src[iy, ix]) * cy * cx
                    weight += cy * cx
            dst[y, x] = total / weight if weight > 0 else 0.0
    return dst


def blur5(canvas: np.ndarray) -> np.ndarray:
    kernel = np.array([1, 4, 6, 4, 1], dtype=np.float64) / 16.0
    temp = np.zeros_like(canvas)
    h, w = canvas.shape
    for y in range(h):
        row = canvas[y]
        temp[y] = sum(kernel[d + 2] * row[np.clip(np.arange(w) + d, 0, w - 1)]
                      for d in range(-2, 3))
    out = np.zeros_like(canvas)
    for x in range(w):
        col = temp[:, x]
        out[:, x] = sum(kernel[d + 2] * col[np.clip(np.arange(h) + d, 0, h - 1)]
                        for d in range(-2, 3))
    return out


def normalize(mask: np.ndarray) -> np.ndarray:
    h, w = mask.shape
    scale = min(CANVAS_W / w, CANVAS_H / h)
    rw = max(1, min(CANVAS_W, int(round(w * scale))))
    rh = max(1, min(CANVAS_H, int(round(h * scale))))
    resized = area_resize(mask.astype(np.float64), rw, rh)
    canvas = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float64)
    ox, oy = (CANVAS_W - rw) // 2, (CANVAS_H - rh) // 2
    canvas[oy: oy + rh, ox: ox + rw] = resized
    return blur5(canvas)


def erode(mask: np.ndarray) -> np.ndarray:
    padded = np.pad(mask, 1, mode="constant")
    h, w = mask.shape
    out = np.ones_like(mask)
    for dy in range(3):
        for dx in range(3):
            out &= padded[dy: dy + h, dx: dx + w]
    return out


def quantize(canvas: np.ndarray) -> str:
    values = np.clip(np.rint(canvas * LEVELS), 0, LEVELS).astype(int)
    return "".join(f"{v:02x}" for v in values.ravel())


def main() -> None:
    heights = (48, 64, 80)
    text = (ASSETS / "x.svg").read_text(encoding="utf-8")
    mute_canvases = []
    mute_thin_canvases = []
    for height in heights:
        mute_mask = render(text, height)
        if mute_mask.sum() == 0:
            raise SystemExit("empty glyph: x")
        mute_canvases.append(normalize(mute_mask))
        mute_thin_mask = erode(mute_mask)
        mute_thin_canvases.append(
            normalize(mute_thin_mask if mute_thin_mask.sum() > 0 else mute_mask))
    # 同一 SVG 字形在多个栅格化高度/笔画粗细下生成变体：V 视频字形与印刷体在尺度/笔画上
    # 有差异，多尺度变体比单张模板更稳（旧 v0 也有膨胀/平移变体）。
    base, thin = {}, {}
    for label in LABELS:
        svg = (ASSETS / f"{label}.svg").read_text(encoding="utf-8")
        base[label], thin[label] = [], []
        for height in heights:
            mask = render(svg, height)
            if mask.sum() == 0:
                raise SystemExit(f"empty glyph: {label}")
            base[label].append(normalize(mask))
            thinned = erode(mask)
            thin[label].append(normalize(thinned if thinned.sum() > 0 else mask))
    lines = [
        "// 生成文件：由 tools/gen_tab_glyph_templates.py 从 assets/glyphs/*.svg 生成，勿手改。",
        "// SVG 字形来自本项目旧版 Python v0 的刻印样本矢量化（assets/glyphs/README.md），",
        "// 不含第三方字体；归一化流程与 tab_glyphs.cpp 一致（16x24 letterbox + 5 抽头高斯 + 6bit）。",
        "",
        '#include "tab_glyph_templates.hpp"',
        "",
        "#include <array>",
        "#include <vector>",
        "",
        "namespace aiaomr::measure::detail {",
        "namespace {",
        "",
        "// 与 C++ 分类器同口径的 TAB 字形软模板（0-9），几何来自本项目刻印 SVG 资产。",
        "constexpr std::array<SoftTemplateHex, 30> kSvgSoftDigitHex = {{",
    ]
    for digit, label in enumerate(LABELS):
        for canvas in base[label]:
            lines.append(f'    {{{digit}, "{quantize(canvas)}"}},')
    lines += [
        "}};",
        "",
        "// 细笔画变体（多高度 + 64px 腐蚀），供 V 视频尺度使用。",
        "constexpr std::array<SoftTemplateHex, 30> kSvgThinDigitHex = {{",
    ]
    for digit, label in enumerate(LABELS):
        for canvas in thin[label]:
            lines.append(f'    {{{digit}, "{quantize(canvas)}"}},')
    lines += [
        "}};",
        "",
        "// 闷音 X 字形（同一套 SVG 资产），标签 10 = muted。",
        "constexpr std::array<SoftTemplateHex, 3> kSvgMuteHex = {{",
    ]
    for canvas in mute_canvases:
        lines.append(f'    {{10, "{quantize(canvas)}"}},')
    lines += [
        "}};",
        "",
        "constexpr std::array<SoftTemplateHex, 3> kSvgMuteThinHex = {{",
    ]
    for canvas in mute_thin_canvases:
        lines.append(f'    {{10, "{quantize(canvas)}"}},')
    lines += [
        "}};",
        "",
        "}  // namespace",
        "",
        "const std::vector<SoftTemplateHex>& svg_mute_digit_hex() {",
        "    static const std::vector<SoftTemplateHex> templates(kSvgMuteHex.begin(),",
        "                                                        kSvgMuteHex.end());",
        "    return templates;",
        "}",
        "",
        "const std::vector<SoftTemplateHex>& svg_mute_thin_digit_hex() {",
        "    static const std::vector<SoftTemplateHex> templates(kSvgMuteThinHex.begin(),",
        "                                                            kSvgMuteThinHex.end());",
        "    return templates;",
        "}",
        "",
        "const std::vector<SoftTemplateHex>& svg_soft_digit_hex() {",
        "    static const std::vector<SoftTemplateHex> templates(kSvgSoftDigitHex.begin(),",
        "                                                        kSvgSoftDigitHex.end());",
        "    return templates;",
        "}",
        "",
        "const std::vector<SoftTemplateHex>& svg_thin_digit_hex() {",
        "    static const std::vector<SoftTemplateHex> templates(kSvgThinDigitHex.begin(),",
        "                                                        kSvgThinDigitHex.end());",
        "    return templates;",
        "}",
        "",
        "}  // namespace aiaomr::measure::detail",
        "",
    ]
    OUTPUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUTPUT} ({OUTPUT.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
