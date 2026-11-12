"""休止字形的数据模型与 rest-first 屏蔽框（R-19）。"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Literal

import numpy as np

RestKind = Literal["bar", "rect_sits", "rect_hangs", "squiggle", "hook", "unknown"]

# 先于符头生成、值得从符头模板搜索里屏蔽的高置信休止字形：休止横条（半/全休止）与
# 多小节休止条。squiggle/hook 可能由"符头+符干+符尾"拼成，不参与屏蔽（R-19）。
CONFIDENT_REST_KINDS = frozenset({"bar", "rect_sits", "rect_hangs"})


@dataclass(frozen=True)
class RestMark:
    """一个休止字形候选：外接框左上角、宽高（裁片坐标）、类别、钩数、附点数。

    `kind` 认不准给 `unknown`；`hooks` 只对 `hook` 类有意义（1-3），其余 `None`；
    附点数由 Task 8 用 `find_dots(..., rests=...)` 回填，这里恒 0。
    """

    x: float
    y: float
    width: float
    height: float
    kind: RestKind
    hooks: int | None
    dots: int = 0


@dataclass
class Glyph:
    """合并后的一个墨迹块（裁片坐标）；bbox/面积构造时算一次（合并热路径反复用）。"""

    ys: np.ndarray
    xs: np.ndarray
    x0: float = field(init=False)
    x1: float = field(init=False)
    top: float = field(init=False)
    bottom: float = field(init=False)
    width: float = field(init=False)
    height: float = field(init=False)
    area: int = field(init=False)

    def __post_init__(self) -> None:
        self.x0 = float(self.xs.min())
        self.x1 = float(self.xs.max())
        self.top = float(self.ys.min())
        self.bottom = float(self.ys.max())
        self.width = self.x1 - self.x0 + 1.0
        self.height = self.bottom - self.top + 1.0
        self.area = int(len(self.xs))



def rest_box(mark: RestMark) -> tuple[float, float, float, float]:
    """休止候选的外接框 (x0, y0, x1, y1)。"""
    return mark.x, mark.y, mark.x + mark.width, mark.y + mark.height


def exclusion_boxes(marks: list[RestMark]) -> list[tuple[float, float, float, float]]:
    """rest-first 的符头屏蔽框：高置信休止字形（bar/rect_sits/rect_hangs）的外接框。"""
    return [rest_box(mark) for mark in marks if mark.kind in CONFIDENT_REST_KINDS]
