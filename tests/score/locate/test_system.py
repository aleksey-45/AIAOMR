"""`locate/system.py`：五线组配 TAB 组 → `System`（规格 §2.1 R-02、R-08；计划任务 4）。"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.system import find_systems
from tests.fixtures.pages import page_with_systems, with_thick_band


def test_finds_three_systems() -> None:
    """一张画着三组谱表的页面，必须找到三个系统，且 TAB 带在谱带下方。"""
    arr = page_with_systems(n_systems=3, deg=12, tab_spacing=18)
    systems = find_systems(arr, arr.shape[1])

    assert len(systems) == 3
    for system in systems:
        assert len(system.tabLines) == 4
        assert system.tabY0 > system.y1
        spacing = float(np.mean(np.diff(system.tabLines)))
        assert abs(spacing - 18) <= 2


def test_short_last_line_is_found() -> None:
    """最后一行只画到页面三成四，仍然必须找到（评审重点第一条，R-08）。"""
    arr = page_with_systems(n_systems=3, last_frac=0.34)
    systems = find_systems(arr, arr.shape[1])

    assert len(systems) == 3
    last = systems[-1]
    assert last.y0 > systems[0].y1


def test_thick_black_band_does_not_break_system_pairing() -> None:
    """页首四十像素粗的黑边被厚度过滤丢掉，两个系统仍然配得出来。"""
    arr = with_thick_band(page_with_systems(n_systems=2), y=0, thickness=40)

    systems = find_systems(arr, arr.shape[1])

    assert len(systems) == 2


def test_staff_lines_carry_five_line_positions() -> None:
    """每个系统必须带出五条谱线各自的 y：按线定音高要用它，不能只留上下边。"""
    arr = page_with_systems(n_systems=2, deg=12)
    systems = find_systems(arr, arr.shape[1])

    assert len(systems) == 2
    for system in systems:
        assert len(system.staffLines) == 5
        assert system.staffLines[0] == system.y0
        assert system.staffLines[-1] == system.y1
        gaps = np.diff(system.staffLines)
        assert np.allclose(gaps, 12, atol=1)


def test_non_two_dimensional_input_is_rejected() -> None:
    """`find_systems` 只吃二维灰度数组，一维输入直接报错而不是瞎猜。"""
    with pytest.raises(ValueError):
        find_systems(np.zeros(100, dtype=np.uint8), 100)
