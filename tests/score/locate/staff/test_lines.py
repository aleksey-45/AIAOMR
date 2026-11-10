"""`staff/lines.py`：五线组的等距判断（规格 §2.1 R-02）。

后半部分锁的是 R-12 动态扫描带用的"谱线外短横加线"检测：只认五线谱带外面、
长度 1.5–3.0 格、纵向 2–6 行、相邻行 x 区间重叠的孤立短横线；谱线、粗条、
文字笔画、超长/超短横线都不算。
"""

from __future__ import annotations

import numpy as np
import pytest

from aiaomr.score.locate.preprocess import LineRun
from aiaomr.score.locate.staff import lines as lines_module
from aiaomr.score.locate.staff.lines import (
    LedgerLine,
    StaffGroup,
    find_ledger_lines,
    find_staff_group,
)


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


# ---- 谱线外短横加线（R-12 的加线感知动态带）-----------------------------------
DEG = 30.0
STAFF = [300.0, 330.0, 360.0, 390.0, 420.0]
WIDTH = 900
HEIGHT = 700


def _page() -> np.ndarray:
    """白底 + 五条谱线；谱线画满内容区，谱线外留白。"""
    arr = np.full((HEIGHT, WIDTH), 255, dtype=np.uint8)
    for line in STAFF:
        row = int(round(line))
        arr[row : row + 1, 100:800] = 0
    return arr


def _stroke(arr: np.ndarray, y: float, x0: int, x1: int, thickness: int = 2) -> None:
    """画一条横墨线（1.5–3.0 格长、2–6 行厚才是加线）。"""
    row = int(round(y))
    arr[row : row + thickness, x0:x1] = 0


def _ledger(arr: np.ndarray) -> list[LedgerLine]:
    return find_ledger_lines(arr, STAFF, DEG, 100, 800)


def test_finds_short_ledger_lines_above_and_below_the_staff() -> None:
    """谱线外 1–2 格的一条 2.3 格短横线 = 一根加线；上下都要认。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 200, 269)  # 顶线上方 1 格（第一根加线）
    _stroke(arr, STAFF[0] - 2.0 * DEG, 400, 469)  # 顶线上方 2 格（第二根加线）
    _stroke(arr, STAFF[-1] + 1.0 * DEG, 300, 369)  # 下线下 1 格（低音加线）

    lines = _ledger(arr)

    assert len(lines) == 3, lines
    centres = sorted(lines, key=lambda line: line.y)
    assert abs(centres[0].y - (STAFF[0] - 2.0 * DEG)) <= 1.0
    assert abs(centres[1].y - (STAFF[0] - 1.0 * DEG)) <= 1.0
    assert abs(centres[2].y - (STAFF[-1] + 1.0 * DEG)) <= 1.0
    top_line = centres[1]
    assert abs(top_line.x0 - 200) <= 2 and abs(top_line.x1 - 269) <= 2


def test_two_ledger_lines_in_the_same_row_are_both_found() -> None:
    """同一 y 上不同小节的两根加线都要报（不能只取每行最长的一段）。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 150, 219)
    _stroke(arr, STAFF[0] - 1.0 * DEG, 500, 569)

    lines = _ledger(arr)

    assert len(lines) == 2, lines
    spans = sorted((line.x0, line.x1) for line in lines)
    assert abs(spans[0][0] - 150) <= 2 and abs(spans[0][1] - 219) <= 2
    assert abs(spans[1][0] - 500) <= 2 and abs(spans[1][1] - 569) <= 2


def test_long_or_short_horizontal_strokes_are_not_ledger_lines() -> None:
    """长度不在 1.5–3.0 格区间的横线不是加线：4 格太长、1 格太短。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 200, 320)  # 4 格
    _stroke(arr, STAFF[0] - 2.0 * DEG, 400, 430)  # 1 格

    assert _ledger(arr) == []


def test_thin_or_thick_horizontal_bars_are_not_ledger_lines() -> None:
    """纵向厚度不在 2–6 行区间的横条不是加线：1 行太薄（抗锯齿）、8 行太厚。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 200, 269, thickness=1)
    _stroke(arr, STAFF[0] - 2.0 * DEG, 400, 469, thickness=8)

    assert _ledger(arr) == []


def test_strokes_inside_the_staff_or_outside_the_search_region_are_not_ledger_lines() -> None:
    """谱线本身、离谱线 0.4 格以内的近旁、以及 8.5 格以外的横线都不算。"""
    arr = _page()
    # 谱线自己
    assert all(
        abs(line.y - staff) > 0.5 for line in _ledger(arr) for staff in STAFF
    )
    # 离谱线 0.3 格：在 0.4 格内边距里
    _stroke(arr, STAFF[0] - 0.3 * DEG, 200, 269)
    # 离谱线 9 格：超出 8.5 格搜索区
    _stroke(arr, STAFF[0] - 9.0 * DEG, 400, 469)
    _stroke(arr, STAFF[-1] + 9.0 * DEG, 300, 369)

    assert _ledger(arr) == []


def test_content_x_range_limits_ledger_detection() -> None:
    """只在内容区 [x0, x1] 里找加线：谱号区/页边横幅不算。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 600, 669)

    assert find_ledger_lines(arr, STAFF, DEG, 100, 500) == []
    assert len(find_ledger_lines(arr, STAFF, DEG, 100, 800)) == 1


def test_stacked_strokes_without_x_overlap_do_not_merge_into_a_ledger_line() -> None:
    """两行 x 区间不重叠的短段不是同一根加线（相邻行重叠 ≥60% 才算）。"""
    arr = _page()
    _stroke(arr, STAFF[0] - 1.0 * DEG, 200, 269, thickness=1)
    _stroke(arr, STAFF[0] - 1.0 * DEG + 1, 300, 369, thickness=1)

    assert _ledger(arr) == []


def test_tab_band_below_the_staff_is_not_ledger_territory() -> None:
    """下方区域止于本系统 TAB 首线：TAB 带里的短段（被数字切开的 TAB 线）不是加线。"""
    arr = _page()
    tab_top = STAFF[-1] + 4.5 * DEG  # 与真图一致：谱线下 4.5 格起是 TAB 带
    _stroke(arr, STAFF[-1] + 1.0 * DEG, 300, 369)  # 谱线正下方的真加线
    _stroke(arr, tab_top + 1.0 * DEG, 200, 269)  # TAB 带里的横段：不是加线

    lines = find_ledger_lines(arr, STAFF, DEG, 100, 800, tab_top=tab_top)

    assert len(lines) == 1, lines
    assert abs(lines[0].y - (STAFF[-1] + 1.0 * DEG)) <= 1.0
    # 不传 tab_top 时两段都会被当成候选（默认保持通用检测语义）。
    assert len(find_ledger_lines(arr, STAFF, DEG, 100, 800)) == 2


@pytest.mark.parametrize(
    ("name", "value"),
    [
        ("_LEDGER_REGION_DEG", 8.5),
        ("_LEDGER_INNER_GAP_DEG", 0.4),
        ("_LEDGER_MIN_LENGTH_DEG", 1.5),
        ("_LEDGER_MAX_LENGTH_DEG", 3.0),
        ("_LEDGER_MIN_THICKNESS_DEG", 0.06),
        ("_LEDGER_MAX_THICKNESS_DEG", 0.17),
        ("_LEDGER_MIN_ROWS", 2),
        ("_LEDGER_ROW_OVERLAP", 0.60),
    ],
)
def test_ledger_constants_are_locked_to_spec_5_2(name: str, value: object) -> None:
    """§5.2 登记的加线检测常量必须逐字锁住，改阈值先改规格。"""
    assert getattr(lines_module, name) == value
