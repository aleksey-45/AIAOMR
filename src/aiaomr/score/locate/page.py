"""一页图 → `PageSet`：找系统、切小节、填谱号区（规格 §2.1）。"""

from __future__ import annotations

import numpy as np
from PIL import Image, ImageOps

from ...kernel.contracts import Page, PageSet
from ...kernel.config import Config
from .system import find_systems
from .staff.headers import find_header_x1
from .tab.bars import find_bars


#: 彩度上限（RGB 最大-最小通道差，0–255）：印刷墨迹近无色；视频进度条/高亮底色/
#: 水印有彩度，不能当成墨迹参与定位（R-04 补充）。
_CHROMA_MAX = 40


def detection_gray(image: Image.Image) -> np.ndarray:
    """检测用灰度：彩色像素当白底，只有无彩墨迹参与系统/小节线检测。"""
    rgb = np.asarray(image.convert("RGB")).astype(np.int16)
    chroma = rgb.max(axis=2) - rgb.min(axis=2)
    gray = np.asarray(image.convert("L")).copy()
    gray[chroma > _CHROMA_MAX] = 255
    return gray


def load_page(path: str) -> tuple[Image.Image, np.ndarray]:
    """读图：EXIF 先转正（R-01），检测用灰度去掉彩色覆盖物。"""
    image = ImageOps.exif_transpose(Image.open(path)).convert("RGB")
    return image, detection_gray(image)


def locate_page(path: str, page_index: int = 0) -> tuple[Page, Image.Image]:
    """定位一页：系统、小节框、谱号区范围。"""
    image, arr = load_page(path)
    systems = find_systems(arr, arr.shape[1], page_index=page_index)
    for system in systems:
        deg = (system.y1 - system.y0) / 4.0
        system.measures = find_bars(arr, system, deg)
        if system.measures:
            # 谱号区右界取整组 header 字形（谱号 + 调号 + 首系统拍号）的右缘（R-12）：
            # 旧公式取到的是系统起始竖线，谱号上半会被符头模板误检。
            system.headerX0 = float(system.measures[0].x0)
            detected = find_header_x1(arr, system, deg)
            if detected is None:
                strip = min(100.0, max(40.0, 4.0 * deg))
                detected = system.headerX0 + strip
            system.headerX1 = float(
                min(system.measures[0].x1, max(system.headerX0, detected))
            )
        else:
            system.headerX0 = 0.0
            system.headerX1 = float(arr.shape[1])
    page = Page(
        path=str(path),
        width=int(image.width),
        height=int(image.height),
        deg=float(np.median([(s.y1 - s.y0) / 4.0 for s in systems])) if systems else 0.0,
        systems=systems,
    )
    return page, image


def locate(pages: list[str], class_: int) -> tuple[PageSet, list[Image.Image]]:
    """多页定位，返回 `PageSet` 和与页面同序的 PIL 图（裁片时要用原图）。"""
    located: list[Page] = []
    images: list[Image.Image] = []
    for index, path in enumerate(pages):
        page, image = locate_page(path, page_index=index)
        located.append(page)
        images.append(image)
    # 跨页统一编号：读谱层按这个号请求，装配层按这个号对齐（AS-03）。
    counter = 0
    for page in located:
        for system in page.systems:
            for box in system.measures:
                counter += 1
                box.index = counter
    deg = float(np.median([p.deg for p in located])) if located else 0.0
    return PageSet(pages=located, **{"class": class_}, degGlobal=deg), images
