"""`locate/system.py`：五线组配 TAB 组 → `System`（规格 §2.1 R-02、R-08；计划任务 4）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.system import find_systems
from tests.fixtures.pages import page_with_systems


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


