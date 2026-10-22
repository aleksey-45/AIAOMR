"""`locate/preprocess.py`：谱线行 run 的数量、厚度过滤与墨迹跨度（规格 §2.1 R-02/R-03）。"""

from __future__ import annotations

import numpy as np

from aiaomr.score.locate.preprocess import adaptive_cut, ink_extents, line_runs
from tests.fixtures.pages import page_with_systems, with_thick_band


def test_all_staff_and_tab_lines_become_runs() -> None:
    """3 个系统 × (5 条谱线 + 4 条 TAB 线) = 27 条线，按 y 升序。"""
    arr = page_with_systems(n_systems=3, deg=12, tab_spacing=18)

    runs = line_runs(arr)

    assert len(runs) == 27
    assert [run.center for run in runs] == sorted(run.center for run in runs)
    assert all(run.bottom >= run.top for run in runs)


def test_thick_black_band_is_not_a_line() -> None:
    """一条四十像素粗、贯穿页面的黑边，不能被当成谱线（厚度过滤按线距的倍数算）。"""
    arr = with_thick_band(page_with_systems(n_systems=2), y=0, thickness=40)

    runs = line_runs(arr)

    assert len(runs) == 18  # 2 个系统 × (5 + 4) 条线，黑边被丢掉
    assert all(run.bottom - run.top < 40 for run in runs)


def test_max_thickness_argument_can_keep_thick_runs() -> None:
    """`max_thickness` 是外部给定的厚度上限；给够大时黑边就不再被丢掉。"""
    arr = with_thick_band(page_with_systems(n_systems=2), y=0, thickness=40)

    runs = line_runs(arr, max_thickness=1000)

    assert len(runs) == 19  # 18 条线 + 上面那条黑边
    assert runs[0].bottom - runs[0].top == 39


def test_short_last_system_keeps_its_own_extent() -> None:
    """短末行只画到页面三成四，仍然算谱线；它的 extent 就是自己那一行的墨迹跨度。"""
    width = 1600
    arr = page_with_systems(n_systems=3, width=width, last_frac=0.34)

    runs = line_runs(arr)

    assert len(runs) == 27  # 覆盖率按自己的墨迹跨度算，短末行不会因为不够宽被丢掉
    full_extent = width - 2 * 60  # 上面两个系统画到 margin..width-margin
    short_extent = int(round(width * 0.34))
    assert [run.extent for run in runs[:18]] == [full_extent] * 18
    assert [run.extent for run in runs[18:]] == [short_extent] * 9


def test_ink_extents_gives_one_value_per_row() -> None:
    """`ink_extents` 是逐行墨迹跨度，行数对齐页面高度；线行的跨度就是线画的长度。"""
    arr = page_with_systems(n_systems=2, deg=12, tab_spacing=18)

    extents = ink_extents(arr)

    assert len(extents) == arr.shape[0]
    assert extents[60] == 1600 - 2 * 60  # 第一个系统的第一条谱线：60..1539
    assert extents[0] == 1600  # 全白的行按旧实现的约定，跨度算整页宽


def test_adaptive_cut_is_stable_for_a_white_page() -> None:
    """阈值夹在 60..200 之间：全白页取 200 附近，不会固定成 128。"""
    arr = np.full((100, 100), 255, dtype=np.uint8)

    cut = adaptive_cut(arr)

    assert cut == 195.0
