"""staff 各检测器共用的光栅小工具：检测带、谱线行、连续段、墨迹强度。

这些函数原本是 `stems.py` 的私有实现，`beams.py`/`dots.py` 跨模块借用；抽成公共模块后
符干/横梁/附点/符头用同一套口径，改一处不会漂移。
"""

from __future__ import annotations

import numpy as np

from ....kernel.contracts import System

#: 一行在检测带里横向覆盖 ≥ 这个比例就算谱线行（只忽略，不抹整行）。
LINE_ROW_COVERAGE = 0.70


def band(
    system: System,
    deg: float,
    shape: tuple[int, int],
    pad_deg: float,
    tab_pad_deg: float,
) -> tuple[int, int, int, int] | None:
    """检测带的 `(y0, y1, x0, x1)`：谱线首末线上下各 `pad_deg` 格，有 TAB 带时下界让开 TAB。"""
    lines = [float(line) for line in system.staffLines]
    if len(lines) < 2 or deg <= 0 or not system.measures:
        return None
    height, width = shape
    y0 = max(0, int(np.floor(lines[0] - pad_deg * deg)))
    y1 = min(height, int(np.ceil(lines[-1] + pad_deg * deg)) + 1)
    if system.tabLines:
        y1 = min(y1, max(y0, int(np.floor(system.tabY0 - tab_pad_deg * deg))))
    x0 = max(system.headerX1, min(box.x0 for box in system.measures))
    x1 = max(box.x1 for box in system.measures)
    x0 = max(0, int(np.floor(x0)))
    x1 = min(width, int(np.ceil(x1)) + 1)
    if y1 <= y0 or x1 <= x0:
        return None
    return y0, y1, x0, x1


def line_rows(
    dark: np.ndarray,
    y0: int,
    y1: int,
    x0: int,
    x1: int,
    coverage: float = LINE_ROW_COVERAGE,
) -> np.ndarray:
    """检测带里横向覆盖 ≥ `coverage` 的行 = 谱线行（整行只忽略，不抹）。"""
    row_coverage = dark[y0:y1, x0:x1].mean(axis=1)
    return np.flatnonzero(row_coverage >= coverage) + y0


def runs(mask: np.ndarray) -> list[tuple[int, int]]:
    """一维布尔序列里的连续 True 段（含首尾，行号相对 mask 起点）。"""
    edges = np.flatnonzero(np.diff(np.concatenate(([0], mask.astype(np.int8), [0]))))
    return list(zip(edges[0::2].tolist(), (edges[1::2] - 1).tolist()))


def ink(arr: np.ndarray) -> np.ndarray:
    """灰度 → 墨迹强度（0 = 白纸，1 = 纯黑）；不二值化，保留抗锯齿与灰谱线。"""
    return (255.0 - arr.astype(np.float32)) / 255.0
