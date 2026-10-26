"""骨架阶段的两张裁片：整页头部（标题/速度/拍号/调弦）与系统开头一小块（谱号/调号）。

裁片的几何取法属于编排层：它依赖定位结果（`PageSet`/`System`）与输出目录，不涉及模型。
"""

from __future__ import annotations

from pathlib import Path

from PIL import Image

from ..kernel.contracts import Crop, PageSet


def header_crop(page_image: Image.Image, pageset: PageSet, out_dir: Path) -> Crop:
    """首页头部裁片：标题、速度在上方，拍号/调号/调弦印在第一个系统的谱号区里，

    所以裁片要一直盖到第一个系统的 TAB 带下沿，否则拍号读不到（NIGHT DANCER 实测）。
    """
    page = pageset.pages[0]
    height = page_image.size[1]
    top = 0
    bottom = height
    if page.systems:
        bottom = min(height, int(round(page.systems[0].tabY1)) + 12)
    box = (0, top, int(page.width), bottom)
    if box[3] - box[1] < 8:
        box = (0, 0, int(page.width), min(height, 80))
    crop_dir = out_dir / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "header.png"
    page_image.crop(box).save(path)
    return Crop(
        path=str(path),
        box=[float(value) for value in box],
        kind="sheet",
        px=(box[2] - box[0]) * (box[3] - box[1]),
        deg=float(page.deg),
        has_clef=True,
    )


def keysig_crop(page_image: Image.Image, pageset: PageSet, out_dir: Path) -> Crop:
    """第一个系统开头那一小块：谱号、调号、拍号。调号的窄问题只喂这张图。"""
    page = pageset.pages[0]
    system = page.systems[0]
    deg = max(1.0, (system.y1 - system.y0) / 4.0)
    left = int(round(system.measures[0].x0)) if system.measures else 0
    width = int(round(max(150.0, 14.0 * deg)))
    right = min(page_image.size[0], left + width)
    top = max(0, int(round(system.y0 - 1.5 * deg)))
    bottom = min(page_image.size[1], int(round(system.y1 + 1.5 * deg)))
    box = (left, top, right, bottom)
    crop_dir = out_dir / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "keysig.png"
    page_image.crop(box).save(path)
    return Crop(
        path=str(path),
        box=[float(value) for value in box],
        kind="sheet",
        px=(box[2] - box[0]) * (box[3] - box[1]),
        deg=float(deg),
        has_clef=True,
    )
