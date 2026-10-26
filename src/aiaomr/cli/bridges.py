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


def attach_digit_geometry(tasks, pageset: PageSet, images: list[Image.Image]) -> None:
    """把每个裁片里 TAB 数字的弦号（几何线位置）挂到 hints 上，交给 L2 定弦。

    弦号是几何坐标，不是模型判的：模型只报数字原文与节奏（RD-13）。
    裁片 → 块坐标的换算下沉在 `score/locate/tab/digits.py`，字形链与这里共用同一份。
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
        array = np.asarray(Image.open(task.crop.path).convert("L"), dtype=np.float32)
        left, top, right, bottom = task.crop.box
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
            index: [item for _, item in sorted(items)] for index, items in per_measure.items()
        }


def collect_tab_facts(tasks, pageset: PageSet, reads):
    """TAB 字形事实：中间流程在 `score/tab/read.py`，这里只负责打开裁片。

    返回 `TabFacts | None`；没有裁片/任务时返回 None（A8/A8b 不跑，行为与之前一致）。
    """
    if not tasks:
        return None
    from ..score.tab.read import read_tab_facts

    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    images: dict[str, Any] = {}
    for task in tasks:
        path = Path(task.crop.path)
        if not path.exists():
            continue
        images[task.callId] = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    if not images:
        return None
    return read_tab_facts(tasks, systems, images, reads)
