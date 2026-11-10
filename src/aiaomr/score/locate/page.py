"""一页图 → `PageSet`：找系统、切小节、填谱号区（规格 §2.1）。"""

from __future__ import annotations

import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageOps

from ...kernel.contracts import Page, PageSet
from ...kernel.config import Config
from . import preprocess
from .class5 import close_measure_boxes
from .system import find_systems
from .staff.headers import find_header_x1
from .tab.bars import find_bars


#: 彩度上限（RGB 最大-最小通道差，0–255）：印刷墨迹近无色；视频进度条/高亮底色/
#: 水印有彩度，不能当成墨迹参与定位（R-04 补充）。
_CHROMA_MAX = 40

#: 多页并行的最少页数：单页线程池没有收益，直接走串行。
_PARALLEL_MIN_PAGES = 2

#: 定位阶段整页事实的私有属性名：不进 `pageset.json`，`--resume` 读回时自然没有。
_PAGE_FACTS_ATTR = "_page_facts"


def page_facts_of(page: Page) -> preprocess.PageFacts | None:
    """取 `locate_page` 产出的整页事实；页从 JSON 读回（`--resume`）或旧调用时返回 None。"""
    return getattr(page, _PAGE_FACTS_ATTR, None)


def clear_page_facts(page: Page) -> None:
    """释放整页事实：画像用完即丢，整页数组不常驻到 read 阶段（§12 峰值内存）。"""
    if getattr(page, _PAGE_FACTS_ATTR, None) is not None:
        object.__setattr__(page, _PAGE_FACTS_ATTR, None)


def detection_gray(image: Image.Image) -> np.ndarray:
    """检测用灰度：彩色像素当白底，只有无彩墨迹参与系统/小节线检测。

    彩度用逐通道 `maximum/minimum` 归约（uint8，34.8 MP 页上比 `np.ptp(axis=2)` 快 12–13×，
    逐位相等）；RGB 输入直接 `np.asarray`，不走多余的 `convert("RGB")` 拷贝。"""
    rgb = np.asarray(image) if image.mode == "RGB" else np.asarray(image.convert("RGB"))
    chroma = (np.maximum(np.maximum(rgb[..., 0], rgb[..., 1]), rgb[..., 2])
              - np.minimum(np.minimum(rgb[..., 0], rgb[..., 1]), rgb[..., 2]))
    gray = np.asarray(image.convert("L")).copy()
    gray[chroma > _CHROMA_MAX] = 255
    return gray


def load_page(path: str) -> tuple[Image.Image, np.ndarray]:
    """读图：EXIF 先转正（R-01），检测用灰度去掉彩色覆盖物（PNG 走 imagecodecs 快解）。"""
    image = load_rgb_image(path)
    return image, detection_gray(image)


def _fast_png_image(path: str) -> Image.Image | None:
    """PNG 快速解码（imagecodecs，函数内懒 import）；不适用/缺包/失败返回 None。

    只在"8 位 RGB/RGBA/L 且无 EXIF"时启用：PNG 带 EXIF 方向或其它格式仍走 PIL，
    方向与像素语义一律以 PIL 路径为准（脚本内解码结果与 PIL 逐像素相等）。"""
    probe = Image.open(path)
    try:
        if (probe.format != "PNG" or len(probe.getexif()) > 0
                or probe.mode not in {"RGB", "RGBA", "L"}):
            return None
    finally:
        probe.close()
    try:
        import imagecodecs
    except ImportError:
        return None
    try:
        return Image.fromarray(imagecodecs.png_decode(Path(path).read_bytes()))
    except Exception:  # noqa: BLE001 - 解码失败一律回落 PIL
        return None


def load_rgb_image(path: str) -> Image.Image:
    """读图（EXIF 转正 + RGB）：PNG 先走 imagecodecs 快解，其余/失败回落 PIL。"""
    image = _fast_png_image(path)
    if image is None:
        image = Image.open(path)
    return ImageOps.exif_transpose(image).convert("RGB")


def locate_page(
    path: str, page_index: int = 0, image: Image.Image | None = None
) -> tuple[Page, Image.Image]:
    """定位一页：系统、小节框、谱号区范围。

    `image` 是调用方已解码的页图（preprocess 阶段产物）；给了就跳过 `load_page` 的
    按路径解码，检测灰度仍在本地算一次。"""
    if image is None:
        image, arr = load_page(path)
    else:
        arr = detection_gray(image)
    # 行分割阈值每页只算一次：系统配对、小节线、谱号区三步共用，不再每系统重算分位数。
    cut = preprocess.adaptive_cut(arr)
    systems = find_systems(arr, arr.shape[1], page_index=page_index, cut=cut)
    for system in systems:
        deg = (system.y1 - system.y0) / 4.0
        system.measures = find_bars(arr, system, deg, cut=cut)
        if system.measures:
            # 谱号区右界取整组 header 字形（谱号 + 调号 + 首系统拍号）的右缘（R-12）：
            # 旧公式取到的是系统起始竖线，谱号上半会被符头模板误检。
            system.headerX0 = float(system.measures[0].x0)
            detected = find_header_x1(arr, system, deg, cut=cut)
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
    # 整页事实挂在私有属性上（object.__setattr__ 绕开 pydantic 字段校验，model_dump/JSON 不含它）：
    # `locate()` 的返回签名保持不变，画像阶段直接复用这里的灰度/线扫描结果。
    object.__setattr__(page, _PAGE_FACTS_ATTR, preprocess.page_facts(image, arr, cut))
    return page, image


def _assemble_pageset(
    located: list[Page], images: list[Image.Image], class_: int
) -> tuple[PageSet, list[Image.Image]]:
    """列表 → 跨页统一编号（AS-03）→ `PageSet`；并行与串行共用同一收尾。"""
    counter = 0
    for page in located:
        for system in page.systems:
            for box in system.measures:
                counter += 1
                box.index = counter
    deg = float(np.median([p.deg for p in located])) if located else 0.0
    return PageSet(pages=located, **{"class": class_}, degGlobal=deg), images


def _locate_pages_serial(
    pages: list[str], images: list[Image.Image] | None = None
) -> tuple[list[Page], list[Image.Image]]:
    """逐页串行定位，返回顺序与输入一致；`images` 给了就复用（不按路径重新解码）。"""
    located: list[Page] = []
    decoded: list[Image.Image] = []
    for index, path in enumerate(pages):
        preloaded = images[index] if images is not None and index < len(images) else None
        page, image = locate_page(path, page_index=index, image=preloaded)
        located.append(page)
        decoded.append(image)
    return located, decoded


def _locate_serial(
    pages: list[str], class_: int = 3, images: list[Image.Image] | None = None
) -> tuple[PageSet, list[Image.Image]]:
    """纯串行实现：`locate` 的回退路径，也是并行结果的对比基准。"""
    located, decoded = _locate_pages_serial(pages, images)
    return _assemble_pageset(located, decoded, class_)


def _locate_parallel(
    pages: list[str], images: list[Image.Image] | None = None
) -> tuple[list[Page], list[Image.Image]]:
    """按页并行定位（线程池）：页间没有依赖，cv2/numpy 在 C 层释放 GIL。

    返回顺序与输入一致；任何异常向上抛，由 `locate` 回退串行。"""
    workers = min(len(pages), os.cpu_count() or 1)

    def locate_one(item: tuple[int, str]) -> tuple[Page, Image.Image]:
        index, path = item
        preloaded = images[index] if images is not None and index < len(images) else None
        return locate_page(path, page_index=index, image=preloaded)

    with ThreadPoolExecutor(max_workers=workers) as pool:
        results = list(pool.map(locate_one, enumerate(pages)))
    return [page for page, _image in results], [image for _page, image in results]


def _locate_all(
    pages: list[str], images: list[Image.Image] | None = None
) -> tuple[list[Page], list[Image.Image]]:
    """并行优先、任何异常回退串行定位；返回与输入同序的页与页图。"""
    if len(pages) >= _PARALLEL_MIN_PAGES:
        try:
            return _locate_parallel(pages, images)
        except Exception:  # noqa: BLE001 - 并行只是加速，失败必须回退串行
            pass
    return _locate_pages_serial(pages, images)


def locate(
    pages: list[str], class_: int, images: list[Image.Image] | None = None,
    class5_closures: bool = False,
) -> tuple[PageSet, list[Image.Image]]:
    """多页定位，返回 `PageSet` 和与页面同序的 PIL 图（裁片时要用原图）。

    `images` 是调用方已经解码好的同序页图（如 preprocess 阶段），给了就直接复用、不再
    按路径解码第二次。≥2 页时按页并行（线程池；cv2/numpy 在 C 层释放 GIL）。并行启动或
    运行中的任何异常都回退串行重算——结果与串行完全一致（页顺序、page_index、跨页小节
    编号相同），不半途失败。`class5_closures=True`（只给 `--class 5` 的 locate 阶段）在
    统一编号前把右端被白控件遮挡的闭合小节线补成小节框；帧对齐的内部定位不传。
    """
    located, decoded = _locate_all(pages, images)
    if class5_closures:
        for page, image in zip(located, decoded):
            close_measure_boxes(page, image)
    return _assemble_pageset(located, decoded, class_)
