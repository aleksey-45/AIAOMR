"""仓库内 SVG 字形数据 → 模板掩码（R-14）。

不引入 TTF、不读系统字体：`assets/glyphs/*.svg` 是本项目自己的字形数据（0–9 由本项目
刻印样本矢量化，X 与括号手工绘制），每个文件只含 `M/L/Z` 多边形路径。这里做两件事：

1. 解析 SVG（只认 M/L/Z + fill 颜色，够用且能单测）；
2. 按目标高度栅格化成二值掩码（紧外接框），交给 `glyphs.normalize` 统一画布。

纯函数：不碰网络、不调模型。
"""

from __future__ import annotations

import re
from dataclasses import dataclass
from pathlib import Path

import cv2
import numpy as np

# 仓库根：src/aiaomr/score/locate/tab/glyph_svg.py → parents[5]
DATA_DIR = Path(__file__).resolve().parents[5] / "assets" / "glyphs"
# 另一种刻印字体的字形集（Клетка）：同一套 SVG 格式，单独目录，避免跨字体混模板。
KLETKA_DIR = DATA_DIR / "kletka"

# 文件名 → 标签。括号标签不在字形库的主类别里（闷音块用 tied 表示），但资产要能加载。
LABEL_BY_FILE = {
    "0": "0", "1": "1", "2": "2", "3": "3", "4": "4",
    "5": "5", "6": "6", "7": "7", "8": "8", "9": "9",
    "x": "X", "paren-left": "(", "paren-right": ")",
}
# 栅格化时每个字形的高度（像素）。只在建模板时用，与产品裁片缩放无关。
RENDER_HEIGHT = 64
# SVG 画布边长（与 assets 里的 viewBox 一致）。
SVG_CANVAS = 100.0


@dataclass(frozen=True)
class SvgPath:
    points: tuple[tuple[float, float], ...]
    fill: str  # "#000"（墨迹）或 "#fff"（孔/背景）


def parse_paths(text: str) -> list[SvgPath]:
    """解析只含 `M x,y (L x,y)* Z` 的 path 元素；返回多边形与填充色。"""
    paths: list[SvgPath] = []
    for match in re.finditer(r'<path d="([^"]+)"\s+fill="([^"]+)"', text):
        points: list[list[tuple[float, float]]] = [[]]
        for command, args in re.findall(r"([MLZ])\s*([-\d.,\s]*)", match.group(1)):
            if command == "Z":
                if len(points[-1]) >= 3:
                    points.append([])
                continue
            numbers = [float(value) for value in re.findall(r"-?\d+\.?\d*", args)]
            for x, y in zip(numbers[0::2], numbers[1::2]):
                points[-1].append((x, y))
        for polygon in points:
            if len(polygon) >= 3:
                paths.append(SvgPath(points=tuple(polygon), fill=match.group(2)))
    return paths


def render(text: str, *, height: int = RENDER_HEIGHT) -> np.ndarray:
    """SVG → 紧外接框的二值掩码（0/1 uint8）；空字形返回全零。"""
    scale = height / SVG_CANVAS
    width = max(1, int(round(SVG_CANVAS * scale)))
    canvas = np.full((height, width), 255, dtype=np.uint8)
    for path in parse_paths(text):
        polygon = np.array(
            [[int(round(x * scale)), int(round(y * scale))] for x, y in path.points],
            dtype=np.int32,
        )
        cv2.fillPoly(canvas, [polygon], 0 if path.fill == "#000" else 255)
    ink = (canvas < 128).astype(np.uint8)
    if ink.sum() == 0:
        return np.zeros((height, width), dtype=np.uint8)
    ys, xs = np.nonzero(ink)
    return ink[ys.min() : ys.max() + 1, xs.min() : xs.max() + 1]


def load_glyph_svgs(directory: Path | None = None, *, height: int = RENDER_HEIGHT) -> dict[str, np.ndarray]:
    """加载 `assets/glyphs` 下所有字形，返回 `{标签: 紧外接框掩码}`。"""
    root = Path(directory) if directory is not None else DATA_DIR
    templates: dict[str, np.ndarray] = {}
    for path in sorted(root.glob("*.svg")):
        label = LABEL_BY_FILE.get(path.stem)
        if label is None:
            continue
        mask = render(path.read_text(encoding="utf-8"), height=height)
        if mask.sum() == 0:
            continue
        templates[label] = mask
    return templates
