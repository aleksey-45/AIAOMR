"""五线谱系统的网格换算：谱线 → 格距（deg）、x → 小节归属。

`score/staff/read.py`（音高读数）与 `score/staff/rhythm.py`（节奏读数）共用同一套
网格口径；放在独立模块是为了改一处不会只改一边（SP-06 的"小节归属"只此一份）。
"""

from __future__ import annotations

from ...kernel.contracts import System


def infer_deg(system: System) -> float | None:
    """不传 deg 时由五条谱线反算：deg = (last - first) / 4。"""
    lines = list(system.staffLines)
    if len(lines) < 5:
        return None
    deg = (float(lines[-1]) - float(lines[0])) / 4.0
    return deg if deg > 0 else None


def measure_of(x: float, system: System) -> int | None:
    """半开区间归属：`x0 <= x < x1`；落在所有小节框外面的候选丢掉。"""
    for box in system.measures:
        if box.x0 <= x < box.x1:
            return box.index
    return None
