"""小节切分的测试（规格 §2.1 R-04；计划任务 5 的四个用例里前两个）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.tab.bars import find_bars
from tests.fixtures.pages import add_repeat_sign, one_system_page, system_of


def test_bars_are_found_and_clef_is_not_a_bar() -> None:
    """三条小节线把系统切成三段；谱号区里的短竖线不能凭空变成一个小节。"""
    bars = (60, 500, 940, 1380)
    arr, bands = one_system_page(bars=bars, clef_x=80)
    system = system_of(bands, tab_spacing=18)

    boxes = find_bars(arr, system, deg=12.0)

    assert len(boxes) == 3
    assert boxes[0].x0 == 60
    assert boxes[-1].x1 == 1380
    # 谱号区（60..500 这段里的 80）并进第一小节，没有多出一个小节
    assert [box.index for box in boxes] == [1, 2, 3]


def test_bars_ignore_short_vertical_ticks() -> None:
    """多小节休止条两端的短竖线不贯穿 TAB 带，不能算小节线。"""
    arr, bands = one_system_page(bars=(60, 500, 940, 1380))
    # 在 TAB 带里只画一小段竖线（模拟休止条端头），不该被认成小节线
    arr[int(bands[2]) : int(bands[2]) + 10, 300] = 0
    system = system_of(bands, tab_spacing=18)

    boxes = find_bars(arr, system, deg=12.0)

    assert len(boxes) == 3


def test_start_repeat_is_not_a_measure_boundary() -> None:
    """系统开头谱号区后面的 `|:` 是谱面装饰：不能切成"谱号岛 + 缝隙 + 第一小节"。"""
    arr, bands = one_system_page(bars=(60, 500, 940, 1380), clef_x=80)
    add_repeat_sign(arr, bands, lines=(120, 138), dots_side="right", deg=12)

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    assert [box.index for box in boxes] == [1, 2, 3]
    assert boxes[0].x0 == 60
    assert boxes[0].x1 == 500


def test_mid_system_repeat_pair_is_one_boundary() -> None:
    """小节中间的 `:|:` 四条竖线只表示一个小节边界，不能多出窄小节。"""
    arr, bands = one_system_page(bars=(60, 1000))
    add_repeat_sign(arr, bands, lines=(500, 518, 520, 538), dots_side="both", deg=12)

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    assert len(boxes) == 2
    assert boxes[0].x0 == 60
    # 四条竖线合成一条边界（取中间），不是 500..518 / 520..538 两个窄小节
    assert boxes[0].x1 == 519
    assert boxes[1].x1 == 1000
