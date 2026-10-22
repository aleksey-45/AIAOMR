"""`staff/lines.py`：五线组的等距判断（规格 §2.1 R-02）。"""

from __future__ import annotations

from aiaomr.score.locate.preprocess import LineRun
from aiaomr.score.locate.staff.lines import StaffGroup, find_staff_group


def _runs(centers: list[int], extent: int = 400) -> list[LineRun]:
    """按 y 坐标造一串墨线 run（测试只关心中心行）。"""
    return [LineRun(center=float(y), top=y, bottom=y, extent=extent) for y in centers]


def test_five_equal_runs_make_a_staff_group() -> None:
    """五条等距线 = 一组五线谱。"""
    runs = _runs([60, 72, 84, 96, 108])

    group = find_staff_group(runs, 0)

    assert group == StaffGroup(start=0, top=60, bottom=108, spacing=12.0)


def test_six_equal_lines_do_not_push_the_group_to_six() -> None:
    """六条等距线里只认前五条：五线谱固定是五条，第六条不并进来。"""
    runs = _runs([60, 72, 84, 96, 108, 120])

    group = find_staff_group(runs, 0)

    assert group is not None
    assert group.bottom == 108


def test_sixth_line_at_a_different_distance_is_not_part_of_the_group() -> None:
    """五条谱线下面再跟一条距离不同的线（TAB 首线），五线组不受影响。"""
    runs = _runs([60, 72, 84, 96, 108, 148])

    group = find_staff_group(runs, 0)

    assert group is not None
    assert group.spacing == 12.0
    # 从第二条起凑不出五条等距线：第六条不认
    assert find_staff_group(runs, 1) is None


def test_non_uniform_spacing_is_rejected() -> None:
    """线距不齐（12、12、12、20）就不是五线谱。"""
    runs = _runs([60, 72, 84, 96, 116])

    assert find_staff_group(runs, 0) is None


def test_spacing_within_tolerance_is_accepted() -> None:
    """印刷谱线的线距有 ±1 px 抖动，容差 25% 内仍然算等距。"""
    runs = _runs([60, 72, 85, 97, 109])

    group = find_staff_group(runs, 0)

    assert group is not None
    assert group.spacing == 12.0


def test_incomplete_window_is_rejected() -> None:
    """只有四条线时凑不出五线谱组。"""
    runs = _runs([60, 72, 84, 96])

    assert find_staff_group(runs, 0) is None
    assert find_staff_group(runs, 5) is None
