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


def _ink(mask, x: int, y: int, width: int = 3, height: int = 20) -> None:
    mask[y: y + height, x: x + width] = 1


def _clef_item() -> dict:
    mask = np.zeros((70, 30), np.uint8)
    _ink(mask, 5, 5, width=18, height=60)
    return {"x0": 40, "x1": 69, "w": 30, "top": 0, "bottom": 69, "mask": mask, "split": False}


def _timesig_item() -> dict:
    mask = np.zeros((60, 20), np.uint8)
    _ink(mask, 4, 2, width=12, height=22)
    _ink(mask, 4, 32, width=12, height=24)
    return {"x0": 300, "x1": 319, "w": 20, "top": 0, "bottom": 59, "mask": mask, "split": True}


def _accidental_item(count: int, *, kind: str = "sharp") -> dict:
    """一组合在一起的升降号（模拟视频帧抗锯齿把相邻字形粘成一个列 run）。"""
    step = 18
    mask = np.zeros((40, 4 + count * step), np.uint8)
    for index in range(count):
        x = 4 + index * step
        top = 0 if index % 2 == 0 else 10
        if kind == "flat":
            _ink(mask, x, top)
            continue
        _ink(mask, x, top)
        _ink(mask, x + 6, top + (8 if kind == "natural" else 0))
    width = mask.shape[1]
    return {"x0": 100, "x1": 100 + width - 1, "w": width, "top": 0, "bottom": 39,
            "mask": mask, "split": False}


def test_video_scale_merged_key_signature_group(monkeypatch) -> None:
    """视频尺度抗锯齿把相邻升降号粘成超宽列 run：class-5 用竖笔配对计数，class-3 行为不变。"""
    from types import SimpleNamespace

    from aiaomr.score.locate import skeleton_printed

    system = SimpleNamespace()
    items = [_clef_item(), _accidental_item(5), _timesig_item()]
    monkeypatch.setattr(skeleton_printed, "header_items", lambda *args, **kwargs: (items, 30))
    assert locate_skeleton.read_key_signature(
        None, system, 17.0, 200.0, video_scale=True) == ("BMajor", 5)

    items[1] = _accidental_item(7)
    assert locate_skeleton.read_key_signature(
        None, system, 17.0, 200.0, video_scale=True) == ("C#Major", 7)

    items[1] = _accidental_item(5, kind="flat")
    assert locate_skeleton.read_key_signature(
        None, system, 17.0, 200.0, video_scale=True) == ("DbMajor", 5)

    items[1] = _accidental_item(5, kind="natural")
    assert locate_skeleton.read_key_signature(
        None, system, 17.0, 200.0, video_scale=True) is None

    # 非 class-5：同宽度超宽块仍按旧上限拒收（class-3 行为不变）。
    items[1] = _accidental_item(5)
    assert locate_skeleton.read_key_signature(None, system, 17.0, 200.0) is None


