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
