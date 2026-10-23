"""符号类别 → 时值名（规格 §2.11 SP-09/SP-10）。

纯映射表：实心/空心 + 有无符干 + 入射横梁层数 + 符尾钩数。横梁层数与符尾钩数是**同一个**
"短音符层级"信号，按两者相加（SP-10）；判不出返回 `None`，**禁止猜**（SP-09）。
"""

from __future__ import annotations

# 层级 → 时值名；0 层（实心 + 有干）是四分音符。
_LEVEL_DURATION = {0: "quarter", 1: "eighth", 2: "16th", 3: "32nd"}


def note_duration(
    filled: bool | None, has_stem: bool, beams: int, flags: int
) -> str | None:
    """符号类别 → 时值名；判不出返回 `None`（调用方必须 abstain 并给原因）。

    - 空心 + 无干 = whole；空心 + 有干 = half；
    - 实心 + 无干 = `None`（实心音符必须有符干）；
    - 实心 + 有干：横梁层数 + 符尾钩数 0/1/2/3 → quarter/eighth/16th/32nd；
      两者同时非零（`beam_flag_conflict`）或层级 >3 → `None`。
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
