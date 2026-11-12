"""符号类别 → 时值名（规格 §2.11 SP-09/SP-10）：纯映射，判不出返回 `None`，禁止猜。"""

from __future__ import annotations

_LEVEL_DURATION = {0: "quarter", 1: "eighth", 2: "16th", 3: "32nd"}


def note_duration(
    filled: bool | None, has_stem: bool, beams: int, flags: int
) -> str | None:
    """实心/空心 + 有无符干 + 横梁层数 + 符尾钩数 → 时值名；判不出返回 `None`。

    空心无干 = whole、空心有干 = half；实心按 0/1/2/3 层（0 = quarter）；其余情形判不出。
    """
    beams = int(beams)
    flags = int(flags)
    if filled is None:
        return None
    if not filled:
        return "half" if has_stem else "whole"
    if not has_stem:
        return None
    if beams and flags:
        return None
    levels = beams + flags
    if levels < 0 or levels > 3:
        return None
    return _LEVEL_DURATION[levels]
