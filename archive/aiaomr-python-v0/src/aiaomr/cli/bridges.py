"""编排层到 L3 的两条桥：几何数字挂到 hint、TAB 字形事实交给验算。

业务逻辑都在 L3（`score/`）；这里只负责打开裁片、按裁片坐标调用 L3 的纯函数，
所以拆包时单独放一个模块，避免和阶段编排混在一起。
"""

from __future__ import annotations

from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image

from ..kernel.contracts import PageSet


def materialize_crops(tasks, rendered, reuse: bool = True) -> int:
    """把内存里渲染好的 RGB 裁片写成 PNG（非几何模式才需要）；返回写出张数。

    `rendered` 是 `plan_in_memory()`/`render_crop_images()` 留下的 `{callId: PIL.Image}`；
    按 `crops.json` 指纹复用，命中 `reuse` 就不重复写盘。实现下沉在 `measure/crop_plan.py`。
    """
    from ..measure.crop_plan import write_crop_pngs

    return write_crop_pngs(tasks, rendered, reuse=reuse)


def load_crop_images(tasks, cache: dict[str, Any] | None = None) -> dict[str, Any]:
    """裁片 → 灰度浮点数组；同一 run 的多处消费共用，不再重复解 PNG。

    `cache` 传进来就直接复用（已加载的 callId 跳过），便于阶段之间共享同一份数组。
    """
    images: dict[str, Any] = {} if cache is None else cache
    for task in tasks:
        if task.callId in images:
            continue
        path = Path(task.crop.path)
        if not path.exists():
            continue
        images[task.callId] = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    return images


def attach_digit_geometry(
    tasks, pageset: PageSet, crop_images: dict[str, Any] | None = None
) -> None:
    """把每个裁片里 TAB 数字的弦号（几何线位置）挂到 hints 上，交给 L2 定弦。

    弦号是几何坐标，不是模型判的：模型只报数字原文与节奏（RD-13）。
    裁片 → 块坐标的换算下沉在 `score/locate/tab/digits.py`，字形链与这里共用同一份。
    `crop_images`：read 阶段已加载的裁片数组（callId → 灰度）；没传时按需打开文件。
    """
    from ..score.locate.tab.digits import crop_layout, scan_blocks_in_crop
    from ..score.tab.facts import page_x_to_crop_in_task

    systems = {
        (page_number, system.id): (page, system)
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    for task in tasks:
        page_number = int(task.hints.get("page", 1))
        key = (page_number, int(task.hints.get("system", task.system)))
        if key not in systems:
            continue
        page, system = systems[key]
        array = None if crop_images is None else crop_images.get(task.callId)
        if array is None:
            path = Path(task.crop.path)
            if not path.exists():
                continue
            array = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
        width = array.shape[1]
        try:
            layout = crop_layout(
                system,
                task.crop.box,
                image_width=width,
                has_strip=bool(task.hints.get("hasStrip")),
                strip_px=float(task.hints.get("stripPx", 0)),
            )
        except ValueError:
            continue
        blocks = scan_blocks_in_crop(array, layout, len(system.tabLines))
        per_measure: dict[int, list[Any]] = {box.index: [] for box in task.measures}
        for block in blocks:
            center = (block.left + block.right) / 2.0
            for box in task.measures:
                x0 = page_x_to_crop_in_task(box.x0, task, width)
                x1 = page_x_to_crop_in_task(box.x1, task, width)
                if x0 <= center < x1:
                    per_measure[box.index].append(
                        (block.left, {"string": int(block.string), "tied": bool(block.tied)})
                    )
                    break
        task.hints["digits"] = {
            index: [item for _, item in sorted(items, key=lambda item: item[0])]
            for index, items in per_measure.items()
        }


def collect_tab_facts(tasks, pageset: PageSet, reads, images: dict[str, Any] | None = None,
                      prepared: dict[str, Any] | None = None, derived: dict | None = None,
                      machine_labels: dict | None = None):
    """TAB 字形事实：中间流程在 `score/tab/read.py`，这里只负责打开裁片。

    返回 `TabFacts | None`；没有裁片/任务时返回 None（A8/A8b 不跑，行为与之前一致）。
    `images`：已加载的裁片数组（callId → 灰度），传了就不再重复解 PNG。
    `prepared`/`derived`/`machine_labels`：run 内两遍链共享的裁片预处理与 pass1 结果。
    """
    if not tasks:
        return None
    from inspect import signature

    from ..score.tab.read import read_tab_facts

    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    arrays = load_crop_images(tasks) if images is None else images
    if not arrays:
        return None
    if prepared is not None:
        params = signature(read_tab_facts).parameters
        if "prepared" in params:
            kwargs: dict[str, Any] = {"prepared": prepared}
            if "derived" in params:
                kwargs["derived"] = derived
            if "machine_labels" in params:
                kwargs["machine_labels"] = machine_labels
            return read_tab_facts(tasks, systems, arrays, reads, **kwargs)
    return read_tab_facts(tasks, systems, arrays, reads)


def fill_read_hints(skeleton, tasks) -> None:
    """把骨架里读到的拍号/调弦/调号塞进每个任务的提示（可疑小节复核用）。"""
    from ..score.verify.invariants import effective_ts

    for task in tasks:
        signature = effective_ts(skeleton.timeSignatures, task.measures[0].index)
        if signature is not None:
            task.hints["timeSignature"] = f"{signature.beats}/{signature.beatType}"
        key = None
        for event in skeleton.keySignatures:
            if event.measure <= task.measures[0].index:
                key = event.key
        if key:
            task.hints["keySignature"] = key
        task.hints["tuning"] = list(skeleton.tuning)
        task.hints["stringCount"] = len(skeleton.tuning)


def detect_slides(pageset: PageSet, crop_images, tasks) -> dict:
    """逐裁片检测 TAB 滑弦斜线（R-11），按小节汇总。"""
    from ..score.geometry_measures import slides_of_measure

    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    slides: dict = {}
    for task in tasks:
        page_number = int(task.hints.get("page", 1))
        system = systems.get((page_number, int(task.hints.get("system", task.system))))
        image = crop_images.get(task.callId)
        if system is None or image is None:
            continue
        for measure, items in slides_of_measure(image, task, system).items():
            slides.setdefault(measure, []).extend(items)
    return slides
