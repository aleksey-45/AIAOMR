"""P0 显式 cut：staff 检测器入口传 cut 时不再各自估 `adaptive_cut`（GRAYSCALE-MODELING D1/D2）。

真实 ND 裁片锁两件事：页面 cut 从入口一路透传时整条符号链照常出结果；cut 是**显式阈值**
而不是被忽略的装饰参数。
"""

from __future__ import annotations

from aiaomr.score.locate import preprocess
from aiaomr.score.locate.staff.beams import find_beams
from aiaomr.score.locate.staff.dots import find_dots
from aiaomr.score.locate.staff.flags import count_flag_hooks, find_flags
from aiaomr.score.locate.staff.heads import find_noteheads, find_noteheads_in_window
from aiaomr.score.locate.staff.rests import find_rests
from aiaomr.score.locate.staff.stems import find_stems
from aiaomr.score.locate.staff.ties import find_ties
from tests.fixtures.staff import load_cases


def _case():
    cases = load_cases()
    assert cases, "缺少 tests/fixtures/staff 真图样本"
    return cases[0]


def _boom(_arr):
    raise AssertionError("传了 cut 就不该再按窗口/条带重估 adaptive_cut")


def test_detector_entries_read_with_pinned_page_cut(monkeypatch) -> None:
    """整页 cut 从各检测器入口透传：不再按窗口估阈值，结果仍是一整条可读符号链。"""
    case = _case()
    arr, system, deg = case.arr, case.system, case.deg
    page_cut = preprocess.adaptive_cut(arr)
    monkeypatch.setattr(preprocess, "adaptive_cut", _boom)

    rests = find_rests(arr, system, deg, cut=page_cut)
    heads = find_noteheads(arr, system, deg, cut=page_cut)
    stems = find_stems(arr, system, deg, heads, cut=page_cut)
    beams = find_beams(arr, system, deg, stems, cut=page_cut)
    flags = find_flags(arr, system, deg, stems, beams, cut=page_cut)
    find_dots(arr, system, deg, heads, rests=rests, stems=stems, beams=beams,
              flags=flags, cut=page_cut)
    find_ties(arr, system, deg, heads, stems, cut=page_cut)
    find_noteheads_in_window(arr, system, deg, 0.0, 200.0, 0.0, 200.0, cut=page_cut)
    count_flag_hooks(arr[0:80, 0:80], 40, "up", deg, cut=page_cut)

    assert heads, "整页 cut 下仍应读出符头"


def test_cut_is_an_explicit_threshold_not_ignored() -> None:
    """cut=0 时没有墨迹、检不出符头（证明传进去的 cut 真参与二值化）。"""
    case = _case()
    assert find_noteheads(case.arr, case.system, case.deg)
    assert find_noteheads(case.arr, case.system, case.deg, cut=0.0) == []
