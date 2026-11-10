"""M1 印刷小节号链单测：五道闸与负样本（合成图，模板与真图同一套）。"""

from __future__ import annotations

import cv2
import numpy as np
import pytest
from PIL import Image

from aiaomr.kernel.contracts import MeasureBox, Page, PageSet, System
from aiaomr.score.locate.staff.numbers import (
    REASON_CHAIN_BROKEN,
    REASON_NO_BARLINE,
    REASON_OFF_STAFF,
    REASON_SIZE_OUT_OF_BAND,
    REASON_VS_COUNT_MISMATCH,
    PrintedChain,
    read_printed_chain,
)
from aiaomr.score.locate.skeleton import TEXT_DIGITS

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


def _video_chain(systems: list[System], draw) -> PrintedChain:
    """视频尺度号链：画在彩色页图上（UI 掩码要 RGB），按 `video_scale=True` 读。"""
    pageset, _images = _page(systems)
    rgb = np.full((HEIGHT, WIDTH, 3), 255, dtype=np.uint8)
    draw(rgb)
    image = Image.fromarray(rgb).convert("RGB")
    return read_printed_chain(pageset, [image], video_scale=True)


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


def test_multi_digit_numbers_are_merged() -> None:
    systems = [_system(1, [(200, 800), (800, 1200)])]

    def draw(arr):
        _add(arr, "12", 580.0)
        _add(arr, "13", 800.0)

    chain = _chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [12, 13]


@pytest.mark.parametrize("gap_deg", [0.20, 0.25, 0.30])
def test_rejects_number_out_of_staff_band(gap_deg: float) -> None:
    systems = [_system(1, [(200, 700)])]

    def draw(arr):
        _paste_digits(arr, "7", 580.0, STAFF_TOP - gap_deg * DEG)

    chain = _chain(systems, draw)

    assert chain.entries and chain.entries[0].value is None
    assert REASON_OFF_STAFF in chain.entries[0].reasons


@pytest.mark.parametrize("center_x", [450.0, 900.0, 1150.0])
def test_rejects_number_not_anchored_to_barline(center_x: float) -> None:
    systems = [_system(1, [(200, 700), (700, 1200)])]

    def draw(arr):
        _add(arr, "7", center_x)

    chain = _chain(systems, draw)

    assert chain.entries and chain.entries[0].value is None
    assert REASON_NO_BARLINE in chain.entries[0].reasons


@pytest.mark.parametrize("height_px", [24, 10, 21])
def test_rejects_number_size_out_of_band(height_px: int) -> None:
    systems = [_system(1, [(200, 700)])]

    def draw(arr):
        _add(arr, "7", 580.0, height_px=height_px)

    chain = _chain(systems, draw)

    reasons = {reason for entry in chain.entries for reason in entry.reasons}
    assert chain.entries
    assert REASON_SIZE_OUT_OF_BAND in reasons or not any(
        entry.value is not None for entry in chain.entries)


@pytest.mark.parametrize("values", [(1, 2, 2), (1, 3, 2), (2, 1, 3)])
def test_chain_broken_only_drops_conflicting_number(values: tuple[int, int, int]) -> None:
    systems = [_system(1, _numbers())]

    def draw(arr):
        for value, center in zip(values, _anchors()):
            _add(arr, str(value), center)

    chain = _chain(systems, draw)

    reasons = {reason for entry in chain.entries for reason in entry.reasons}
    assert REASON_CHAIN_BROKEN in reasons
    trusted = [entry.value for entry in chain.entries if entry.value is not None]
    assert trusted and trusted == sorted(trusted)


def test_unexplained_gap_is_kept_for_rest_reconciliation() -> None:
    """`1,17,18`（花火页首有 16 小节休止）不能因为差 >1 被丢：M1 留作待解释跳变。"""
    systems = [_system(1, _numbers())]

    def draw(arr):
        for value, center in zip((1, 17, 18), _anchors()):
            _add(arr, str(value), center)

    chain = _chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [1, 17, 18]
    assert (1, 17) in [(left, right) for _system_id, left, right in chain.deltas()]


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


def test_structure_mismatch_is_reported_on_next_system_first_number() -> None:
    systems = [_system(1, _numbers()),
               _system(2, [(200, 900), (900, 1600)], header_x1=560.0, y_offset=300.0)]

    def draw(arr):
        for value, center in zip((1, 2, 3), _anchors()):
            _add(arr, str(value), center)
        for value, center in ((5, 580.0), (6, 900.0)):
            _add(arr, str(value), center, gap_deg=1.0, staff_top=STAFF_TOP + 300.0)

    chain = _chain(systems, draw)

    flagged = [entry for entry in chain.entries
               if entry.value == 5 and entry.system == 2]
    assert flagged and REASON_VS_COUNT_MISMATCH in flagged[0].reasons


def test_first_measure_accepts_number_right_of_clef_window() -> None:
    systems = [_system(1, [(200, 700)])]

    def draw(arr):
        _add(arr, "1", 560.0 + 3.0 * DEG)

    chain = _chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [1]


def test_duplicate_anchor_keeps_only_nearest_number() -> None:
    systems = [_system(1, [(200, 700), (700, 1200)])]

    def draw(arr):
        _add(arr, "2", 700.0)
        _add(arr, "9", 760.0)

    chain = _chain(systems, draw)

    trusted = [entry.value for entry in chain.entries if entry.value is not None]
    assert trusted == [2]
    assert any(REASON_NO_BARLINE in entry.reasons for entry in chain.entries)


def test_chain_helpers_and_report_are_json_friendly() -> None:
    systems = [_system(1, _numbers())]

    def draw(arr):
        for value, center in zip((1, 2, 3), _anchors()):
            _add(arr, str(value), center)

    chain = _chain(systems, draw)
    report = chain.report()

    assert chain.system_start(1) is not None
    assert chain.deltas() == ((1, 1, 2), (1, 2, 3))
    assert report["trusted"] == 3
    assert report["values"] == [1, 2, 3]
    assert report["bySystem"] == {"1": [1, 2, 3]}


def test_empty_pageset_returns_empty_chain() -> None:
    pageset = PageSet(pages=[], **{"class": 3}, degGlobal=0.0)

    chain = read_printed_chain(pageset, [])

    assert chain.entries == ()
    assert chain.report()["trusted"] == 0


def test_video_scale_prefilter_drops_off_band_spot_before_grouping() -> None:
    """sys9 号 72：1x6 px 斑点被并进 token 后整号 size_out_of_band；先按字号带滤字形。"""
    systems = [_system(1, [(200, 700)])]

    def draw(rgb):
        _add(rgb, "72", 580.0, gap_deg=0.8, height_px=24)
        top = int(round(STAFF_TOP - 0.8 * DEG)) - 8
        rgb[top:top + 8, 606:607] = 0  # 1x8 px 斑点，离「2」仍在一个视频合并带内

    chain = _video_chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [72]


def test_video_scale_ui_mask_breaks_playhead_gluing_digits() -> None:
    """sys12 号 104：蓝色播放头把相邻数字粘成宽块（w/h>0.90）被丢；掩码只当无证据。"""
    systems = [_system(1, [(200, 700)])]

    def draw(rgb):
        _add(rgb, "14", 580.0, gap_deg=0.8, height_px=24)
        rgb[150:210, 575:584] = (100, 150, 160)  # 蓝播放头压在两字之间

    chain = _video_chain(systems, draw)

    assert [entry.value for entry in chain.entries if entry.value is not None] == [14]
