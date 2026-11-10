"""`score/staff/duration.py`：符号类别 → 时值名（规格 §2.11 SP-09/SP-10）；判不出返回 `None`，禁止猜。"""

from __future__ import annotations

import pytest

from aiaomr.score.staff.duration import note_duration


@pytest.mark.parametrize(
    ("filled", "stem", "beams", "flags", "expected"),
    [
        (True, True, 0, 0, "quarter"),
        (True, True, 1, 0, "eighth"),
        (True, True, 0, 1, "eighth"),  # 横梁层数与符尾钩数相加才是层级（SP-10）
        (True, True, 2, 0, "16th"),
        (True, True, 3, 0, "32nd"),
        (False, True, 0, 0, "half"),
        (False, False, 0, 0, "whole"),
    ],
    ids=["quarter", "eighth_beam", "eighth_flag", "16th", "32nd", "half", "whole"],
)
def test_note_duration_table(filled, stem, beams, flags, expected: str) -> None:
    assert note_duration(filled, stem, beams=beams, flags=flags) == expected


