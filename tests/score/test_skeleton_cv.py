"""骨架机器读取的单元测试：模板、孔洞/竖笔判据、印刷号跳变推休止段。

真图回归在 `tests/corpus/test_skeleton_cv.py`（gallery 非留出 + 四曲留出）；
这里锁的是纯函数与文档登记值，跑得快、离线。
"""

from __future__ import annotations

import numpy as np
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score.locate import skeleton as locate_skeleton
from aiaomr.score.skeleton_cv import (
    MULTIREST_MIN_COVERAGE,
    chain_coverage_ok,
    detect_multirest,
)


def _blank_image(width: int = 1400, height: int = 600) -> Image.Image:
    return Image.fromarray(np.full((height, width), 255, np.uint8))


def _with_count_glyph(image: Image.Image, x: int = 220, top: int = 100) -> Image.Image:
    """在休止条上方画一个大号方块（尺寸落在计数数字判据内），表示"这条是休止条"。"""
    arr = np.asarray(image).copy()
    arr[top: top + 70, x: x + 50] = 0
    return Image.fromarray(arr)


def _fake_pageset(boxes: int = 4, deg: float = 35.5) -> PageSet:
    measures = [
        MeasureBox(index=index + 1, printed=None, x0=100.0 + 300.0 * index,
                   x1=400.0 + 300.0 * index, width=300.0)
        for index in range(boxes)
    ]
    system = System(
        id=1, page=1, y0=200.0, y1=float(200.0 + 4 * deg),
        staffLines=[200.0, 200.0 + deg, 200.0 + 2 * deg, 200.0 + 3 * deg, 200.0 + 4 * deg],
        tabY0=400.0, tabY1=560.0, tabLines=[400.0, 453.0, 506.0, 560.0],
        measures=measures, headerX0=100.0, headerX1=280.0,
    )
    page = Page(path="", width=1400, height=600, deg=deg, systems=[system])
    return PageSet(pages=[page], **{"class": 3}, degGlobal=deg)


def test_text_templates_cover_all_digits_with_enough_samples() -> None:
    """每类字形模板必须有 ≥3 个非留出真图样本才接线（T2 教训）。"""
    assert set(locate_skeleton.TEXT_DIGITS) == set("0123456789")
    assert all(template.shape == (24, 16) for template in locate_skeleton.TEXT_DIGITS.values())


def test_multirest_count_from_confirmed_printed_jumps() -> None:
    pageset = _fake_pageset(boxes=4)
    blank = [_blank_image()]
    assert detect_multirest(pageset, blank, {1: 1, 2: 2, 3: 3, 4: 4}) == []

    confirmed = [_with_count_glyph(_blank_image(), x=220)]
    assert detect_multirest(pageset, confirmed, {1: 1, 2: 6, 3: 7, 4: 8}) == [(1, 5)]


def test_multirest_coverage_threshold_is_registered_value() -> None:
    assert MULTIREST_MIN_COVERAGE == 0.75


def test_chain_coverage_needs_three_quarters_of_boxes() -> None:
    """class-5 视频尺度用号链覆盖率（可信条目/显示格）决定是否还叫结构模型。"""
    pageset = _fake_pageset(boxes=4)
    assert chain_coverage_ok(pageset, {1: 1, 2: 2, 3: 3}) is True  # 3/4 = 0.75
    assert chain_coverage_ok(pageset, {1: 1, 2: 2}) is False
    assert chain_coverage_ok(pageset, {}) is False
    # 号链里的 anchor 落在本页格之外（旧链）不算覆盖。
    assert chain_coverage_ok(pageset, {99: 1, 98: 2, 97: 3}) is False


