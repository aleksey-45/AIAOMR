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


def test_system_start_header_pair_is_not_a_measure() -> None:
    """R-04：系统开头谱号区两条竖线间距 < 0.45×中位小节宽 → 不产生假小节。

    gallery 实测每系统开头有一对竖线 x=206/236（间隔 30 px ≈ 0.85 格），旧实现切出
    假盒 [206, 236]，小节号整体错位。修法：第一条竖线是系统左框装饰，第一小节从
    系统边线（第二条竖线）开始。
    """
    # 60/90 是系统开头的装饰对（间隔 30），真实小节从 90 开始。
    arr, bands = one_system_page(bars=(60, 90, 500, 940, 1380))

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    # 假盒 [60, 90] 不再产生；真实小节数 = 3，第一小节从系统边线 90 开始。
    assert [(box.x0, box.x1) for box in boxes] == [
        (90.0, 500.0), (500.0, 940.0), (940.0, 1380.0)]
    assert [box.index for box in boxes] == [1, 2, 3]


def test_normal_first_measure_is_unchanged() -> None:
    """R-04 不触发（首间隔正常）时行为与旧实现一致：第一小节从系统首条竖线开始。"""
    arr, bands = one_system_page(bars=(60, 500, 940, 1380))

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    assert [(box.x0, box.x1) for box in boxes] == [
        (60.0, 500.0), (500.0, 940.0), (940.0, 1380.0)]


def test_r04_only_applies_to_the_system_start() -> None:
    """R-04 只看系统开头的间隔：中间窄间隔不被这条规则并掉。"""
    # 结尾窄间隔（15 px）：R-04 的结尾对称规则把它当终止双纵线并成一个边界（取内线 940），
    # 不产生 940..955 的假小节；中间窄间隔（10/20 px）仍只由多小节休止端头逻辑决定。
    arr, bands = one_system_page(bars=(60, 500, 940, 955))
    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)
    assert [(box.x0, box.x1) for box in boxes] == [(60.0, 500.0), (500.0, 940.0)]

    # 中间窄间隔（10/20 px）：同样只由旧的多小节休止端头逻辑决定，结尾对称规则不参与。
    arr, bands = one_system_page(bars=(60, 500, 540, 550, 940, 1380))
    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)
    assert [(box.x0, box.x1) for box in boxes] == [
        (60.0, 550.0), (550.0, 940.0), (940.0, 1380.0)]


def test_system_end_terminating_double_barline_is_one_boundary() -> None:
    """R-04 结尾对称：系统最后一对近邻竖线（终止双纵线）合成一个边界，不多出窄小节。

    gallery 第 5 页实测：系统首尾各有一对竖线。开头对由 R-04 处理；结尾对 828/854
    （间隔 26 px ≈ 0.73 格）过去被切成宽 26 px 的假小节，产品 measureCount 多算 1。
    修法：结尾间隔 < 0.45×中位小节宽时，外侧那条是系统右框装饰，去掉、取内线。
    """
    arr, bands = one_system_page(bars=(90, 500, 940, 962))

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    assert [(box.x0, box.x1) for box in boxes] == [(90.0, 500.0), (500.0, 940.0)]
    assert [box.index for box in boxes] == [1, 2]
