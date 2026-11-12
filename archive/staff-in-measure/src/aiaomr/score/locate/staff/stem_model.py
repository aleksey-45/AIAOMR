"""符干的数据模型（R-15）：位置、厚度、方向与配到的符头下标。"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Literal


@dataclass(frozen=True, init=False)
class Stem:
    """一根符干候选：中心 x、上端、下端、厚度（像素）、方向、配到的符头下标（可多个）。

    `head_indices` 是这根干覆盖的全部符头下标（升序）：同 x 叠置和弦共享一根干时会有
    多个；单音符只有 1 个；没配到符头的干是 `()`。`head_index` 是**向后兼容属性**，
    返回第一个符头下标（没有则 `None`）——beams.py / 旧调用方还按单符头口径用。
    构造时两种写法都收：`Stem(..., head_indices=(0, 1))` 或旧的 `Stem(..., head_index=0)`。
    `direction` 由自由端相对所配符头的位置定：自由端在上方 = `"up"`，下方 = `"down"`；
    没有配到符头时方向与 `head_index` 都是 `None`（几何照交，不猜）。
    """

    x: float
    top: float
    bottom: float
    thickness: float
    direction: Literal["up", "down"] | None
    head_indices: tuple[int, ...]

    def __init__(
        self,
        x: float,
        top: float,
        bottom: float,
        thickness: float,
        direction: Literal["up", "down"] | None,
        head_indices: tuple[int, ...] = (),
        *,
        head_index: int | None = None,
    ) -> None:
        if head_index is not None:
            if head_indices:
                raise ValueError("Stem 不能同时给 head_index 与 head_indices")
            head_indices = (int(head_index),)
        indices = tuple(sorted(int(index) for index in head_indices))
        object.__setattr__(self, "x", float(x))
        object.__setattr__(self, "top", float(top))
        object.__setattr__(self, "bottom", float(bottom))
        object.__setattr__(self, "thickness", float(thickness))
        object.__setattr__(self, "direction", direction)
        object.__setattr__(self, "head_indices", indices)

    @property
    def head_index(self) -> int | None:
        """向后兼容：第一个符头下标（共享干时 beams.py / 旧调用方只用一个）。"""
        return self.head_indices[0] if self.head_indices else None
