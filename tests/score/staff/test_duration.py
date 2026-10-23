"""`score/staff/duration.py`：符号类别 → 时值名（规格 §2.11 SP-09/SP-10）。

纯映射表：实心/空心 + 有无符干 + 横梁层数 + 符尾钩数 → 时值名 / `None`。判不出返回 `None`
（abstain），**禁止猜**。
"""

from __future__ import annotations

from aiaomr.score.staff.duration import note_duration


def test_filled_with_stem_is_quarter() -> None:
    assert note_duration(True, True, beams=0, flags=0) == "quarter"


def test_filled_with_one_level_is_eighth() -> None:
    assert note_duration(True, True, beams=1, flags=0) == "eighth"
    assert note_duration(True, True, beams=0, flags=1) == "eighth"


def test_filled_with_two_levels_is_16th_and_three_is_32nd() -> None:
    assert note_duration(True, True, beams=2, flags=0) == "16th"
    assert note_duration(True, True, beams=3, flags=0) == "32nd"
    assert note_duration(False, True, beams=0, flags=0) == "half"
    assert note_duration(False, False, beams=0, flags=0) == "whole"


def test_beams_and_flags_are_the_same_level_signal() -> None:
    """SP-10：横梁层数与符尾钩数相加才是层级（不是只看其中一个）。"""
    assert note_duration(True, True, beams=1, flags=0) == "eighth"
    assert note_duration(True, True, beams=0, flags=1) == "eighth"


def test_unknown_inputs_abstain() -> None:
    assert note_duration(None, True, 1, 0) is None       # 实心/空心判不出
    assert note_duration(True, False, 1, 0) is None      # 实心音符却没有符干
    assert note_duration(True, True, 1, 1) is None       # beam_flag_conflict
    assert note_duration(True, True, 4, 0) is None       # levels_gt_3
    assert note_duration(True, True, 4, 1) is None       # 冲突且超层级
