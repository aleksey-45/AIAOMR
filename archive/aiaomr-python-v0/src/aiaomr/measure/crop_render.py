"""裁片渲染：把 `crop_plan` 算好的裁片参数变成像素（写盘/内存两条路径共用）。

规划在 `crop_plan.py`，这里只做纯像素操作；`render_spec_image` 是唯一渲染入口，
磁盘 PNG 与内存数组逐字节同源。`write_crop_pngs()` 把内存 RGB 按指纹物化成 PNG。
"""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Protocol

import numpy as np
from PIL import Image

from .crop_manifest import manifest_path, read_manifest


class CropSpecLike(Protocol):
    """渲染需要的裁片几何字段；结构由 `crop_plan._CropSpec` 提供，避免跨模块私有名。"""

    left: int
    right: int
    top: int
    bottom: int
    has_strip: bool
    strip_width: int
    scale: float
    scaled_width: int
    scaled_height: int


def render_spec_image(
    page_image: Image.Image, spec: CropSpecLike, strip_image: Image.Image | None
) -> Image.Image:
    """按裁片参数渲染 RGB 图（与 `plan()` 写盘用的是同一份像素）。

    页面图与引用条同源（都是 RGB），拼条时不做同 mode 的 `convert("RGB")`。
    """
    main = page_image.crop((spec.left, spec.top, spec.right, spec.bottom))
    if spec.has_strip:
        canvas = Image.new("RGB", (spec.strip_width + main.width, main.height), "white")
        canvas.paste(strip_image, (0, 0))
        canvas.paste(main, (spec.strip_width, 0))
        main = canvas
    if spec.scale == 1.0:
        return main
    return main.resize((spec.scaled_width, spec.scaled_height), Image.LANCZOS)


def render_one(
    page_image: Image.Image, spec: CropSpecLike, strip: Image.Image | None
) -> tuple[Image.Image, np.ndarray]:
    """渲染一张裁片：返回 `(RGB 图, 灰度 float32 数组)`。"""
    image = render_spec_image(page_image, spec, strip)
    return image, np.asarray(image.convert("L"), dtype=np.float32)


def render_pending(
    page_image: Image.Image,
    pending: list[tuple[CropSpecLike, tuple[Image.Image | None, int]]],
    workers: int,
) -> list[tuple[Image.Image, np.ndarray]]:
    """并行渲染待渲染裁片，返回与 `pending` 同序的 `(RGB, 灰度)` 列表。

    只并行纯像素操作（产物逐字节不变，T27）；共享页图像素前先一次性 `load()`。
    """
    page_image.load()
    workers = min(workers, len(pending))
    if workers > 1:
        with ThreadPoolExecutor(max_workers=workers) as pool:
            return list(pool.map(
                lambda item: render_one(page_image, item[0], item[1][0]), pending))
    return [render_one(page_image, spec, strip[0]) for spec, strip in pending]


def write_crop_pngs(
    tasks: list, rendered: dict[str, Image.Image], reuse: bool = True
) -> int:
    """把内存里渲染好的 RGB 裁片按 `crops.json` 指纹写成 PNG；返回写出张数。

    前提：同一 run 内 `plan_in_memory()` 刚写过指纹清单；`reuse` 且文件在、条目在则跳过。
    """
    by_dir: dict[Path, list] = {}
    for task in tasks:
        by_dir.setdefault(Path(task.crop.path).parent, []).append(task)
    written = 0
    for directory, group in by_dir.items():
        manifest = read_manifest(manifest_path(directory))
        for task in group:
            path = Path(task.crop.path)
            if reuse and path.exists() and task.callId in manifest:
                continue
            image = rendered.get(task.callId)
            if image is None:
                continue
            directory.mkdir(parents=True, exist_ok=True)
            image.save(path)
            written += 1
    return written
