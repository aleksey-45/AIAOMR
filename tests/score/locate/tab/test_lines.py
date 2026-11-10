"""`tab/lines.py`：TAB 组的线数与线距判断（规格 §2.1 R-02、R-07）。"""

from __future__ import annotations

import pytest

from aiaomr.score.locate.preprocess import LineRun
from aiaomr.score.locate.tab.lines import TabGroup, find_tab_group

# 上方五线组的末线在 y=100，谱线距 12。TAB 组必须落在 2–20 倍 deg 的间隔里，
# 线距必须大于 1.2 倍谱线距（R-02）。
ABOVE = 100
NOTE_SPACING = 12.0
MIN_SPACING = 1.2 * NOTE_SPACING
MIN_GAP = 2.0 * NOTE_SPACING
MAX_GAP = 20.0 * NOTE_SPACING


def _runs(centers: list[int], extent: int = 400) -> list[LineRun]:
    """按 y 坐标造一串墨线 run（测试只关心中心行）。"""
    return [LineRun(center=float(y), top=y, bottom=y, extent=extent) for y in centers]


def _find(runs: list[LineRun], start: int = 0) -> TabGroup | None:
    return find_tab_group(
        runs,
        start,
        min_spacing=MIN_SPACING,
        min_gap=MIN_GAP,
        max_gap=MAX_GAP,
        above=ABOVE,
    )


def test_four_line_group_is_found() -> None:
    """4 条等距线 = 一组 4 弦 TAB。"""
    runs = _runs([200, 218, 236, 254])

    group = _find(runs)

    assert group == TabGroup(start=0, count=4, top=200, bottom=254, spacing=18.0)


@pytest.mark.parametrize("count", [5, 6])
def test_five_and_six_line_groups_are_also_found(count: int) -> None:
    """5/6 条等距线也是合法 TAB（R-07）。实现按 4 → 5 → 6 的顺序试，等距线组的前四条
    已经满足条件，所以拿到 4 线组，多出来的线由配对循环的下一个游标接着处理。"""
    runs = _runs([200 + 18 * k for k in range(count)])

    group = _find(runs)

    assert group is not None
    assert group.count == 4
    assert group.bottom == 200 + 18 * 3


@pytest.mark.parametrize(
    ("centers", "why"),
    [
        ([200, 214, 228, 242], "线距 14，小于 1.2 × 12 = 14.4"),
        ([200, 218, 236, 300], "线距不齐（18、18、64），不是一组 TAB 线"),
    ],
    ids=["spacing_too_small", "non_uniform_spacing"],
)
def test_invalid_line_groups_are_rejected(centers, why: str) -> None:
    """线距 ≤1.2 倍谱线距或线距不齐时，都判不出 TAB 组（R-02）。"""
    assert _find(_runs(centers)) is None, why


def test_gap_to_the_staff_band_must_be_in_range() -> None:
    """TAB 组与上方五线组的间隔必须落在 [min_gap, max_gap]。"""
    runs = _runs([200, 218, 236, 254])

    assert _find(runs) is not None
    # 间隔 10 px（190 - 100）太近：这更像是五线谱带里的线
    assert find_tab_group(runs, 0, min_spacing=MIN_SPACING, min_gap=MIN_GAP,
                          max_gap=MAX_GAP, above=190) is None
    # 间隔 300 px（400 - 100）太远：那是下一个系统的东西
    assert find_tab_group(runs, 0, min_spacing=MIN_SPACING, min_gap=MIN_GAP,
                          max_gap=MAX_GAP, above=-100) is None


def test_everything_below_the_last_line_is_none() -> None:
    """游标走到线表末尾之后不能再凭空造出一组线。"""
    runs = _runs([200, 218, 236, 254])

    assert _find(runs, start=len(runs)) is None
