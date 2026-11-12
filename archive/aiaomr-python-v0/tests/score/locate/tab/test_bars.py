"""小节切分的测试（规格 §2.1 R-04；计划任务 5 的四个用例里前两个）。"""

from __future__ import annotations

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
    assert [box.index for box in boxes] == [1, 2, 3]


def test_mid_system_repeat_pair_is_one_boundary() -> None:
    """小节中间的 `:|:` 四条竖线只表示一个小节边界，不能多出窄小节。"""
    arr, bands = one_system_page(bars=(60, 1000))
    add_repeat_sign(arr, bands, lines=(500, 518, 520, 538), dots_side="both", deg=12)

    boxes = find_bars(arr, system_of(bands, tab_spacing=18), deg=12.0)

    assert len(boxes) == 2
    assert boxes[0].x0 == 60
    assert boxes[0].x1 == 519
    assert boxes[1].x1 == 1000


