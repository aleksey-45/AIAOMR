"""M1 印刷小节号链单测：五道闸与负样本（合成图，模板与真图同一套）。"""

from __future__ import annotations

import cv2
import numpy as np
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score.locate.skeleton import TEXT_DIGITS
from aiaomr.score.locate.staff.numbers import (
    REASON_CHAIN_BROKEN,
    PrintedChain,
    read_printed_chain,
)

DEG = 20.0
WIDTH, HEIGHT = 1600, 600
STAFF_TOP = 200.0
STAFF_LINES = [STAFF_TOP, 220.0, 240.0, 260.0, 280.0]


def _system(system_id: int, boxes: list[tuple[int, int]], header_x1: float = 560.0,
            y_offset: float = 0.0) -> System:
    top = STAFF_TOP + y_offset
    lines = [top + position * 20.0 for position in range(5)]
    measures = [MeasureBox(index=system_id * 10 + position + 1, x0=float(x0), x1=float(x1),
                           width=float(x1 - x0))
                for position, (x0, x1) in enumerate(boxes)]
    return System(
        id=system_id, page=0, y0=top, y1=top + 80.0, staffLines=lines,
        tabY0=top + 130.0, tabY1=top + 190.0,
        tabLines=[top + 130.0, top + 150.0, top + 170.0, top + 190.0],
        measures=measures, headerX0=float(boxes[0][0]), headerX1=header_x1,
    )


def _page(systems: list[System]) -> tuple[PageSet, list[Image.Image]]:
    page = Page(path="synthetic.png", width=WIDTH, height=HEIGHT, deg=DEG, systems=systems)
    pageset = PageSet(pages=[page], **{"class": 3}, degGlobal=DEG)
    arr = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    return pageset, [Image.fromarray(arr).convert("RGB")]


def _paste_digits(arr: np.ndarray, text: str, center_x: float, bottom_y: float,
                  height_px: int = 16) -> None:
    """把模板数字（同真图字体）贴到图上；多位数按 0.25 deg 字距排。"""
    rendered = []
    for label in text:
        template = (TEXT_DIGITS[label] > 0.3).astype(np.uint8)
        digit_width = max(4, int(round(height_px * 0.55)))
        rendered.append(cv2.resize(template, (digit_width, height_px),
                                   interpolation=cv2.INTER_NEAREST))
    gap = max(1, int(round(0.25 * DEG)))
    total = sum(item.shape[1] for item in rendered) + gap * (len(rendered) - 1)
    x = int(round(center_x - total / 2.0))
    top = int(round(bottom_y)) - height_px
    for item in rendered:
        mask = item > 0
        arr[top:top + height_px, x:x + item.shape[1]][mask] = 0
        x += item.shape[1] + gap


def _add(arr: np.ndarray, text: str, center_x: float, *, gap_deg: float = 0.8,
         height_px: int = 16, staff_top: float = STAFF_TOP) -> None:
    _paste_digits(arr, text, center_x, staff_top - gap_deg * DEG, height_px)


def _chain(systems: list[System], draw) -> PrintedChain:
    pageset, images = _page(systems)
    arr = np.asarray(images[0].convert("L")).copy()
    draw(arr)
    return read_printed_chain(pageset, [Image.fromarray(arr).convert("RGB")])


def _numbers(system_id: int = 1, count: int = 3) -> list[tuple[int, int]]:
    xs = [(200, 700), (700, 1200), (1200, 1600)]
    return xs[:count] if system_id == 1 else xs[:count]


def _anchors(count: int = 3) -> list[float]:
    return [580.0] + [200.0 + position * 500 for position in range(1, count)]


def test_positive_chain_reads_three_numbers() -> None:
    systems = [_system(1, _numbers())]

    def draw(arr):
        for value, center in zip((1, 2, 3), _anchors()):
            _add(arr, str(value), center)

    chain = _chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [1, 2, 3]
    assert all(not entry.reasons for entry in chain.entries if entry.value is not None)


def test_outlier_number_does_not_destroy_chain() -> None:
    """误收的 `96` 卡在 `1,17,18` 中间：丢 96，保留 1/17/18。"""
    systems = [_system(1, [(200, 700), (700, 1200), (1200, 1600)])]

    def draw(arr):
        for value, center in zip((1, 96, 17), (580.0, 700.0, 1200.0)):
            _add(arr, str(value), center)

    chain = _chain(systems, draw)

    trusted = [entry.value for entry in chain.entries if entry.value is not None]
    rejected = {reason for entry in chain.entries if entry.value is None
                for reason in entry.reasons}
    assert trusted == [1, 17]
    assert REASON_CHAIN_BROKEN in rejected


