"""`tab/lines.py`：TAB 组的线数与线距判断（规格 §2.1 R-02、R-07）。"""

from __future__ import annotations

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


