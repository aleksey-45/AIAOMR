"""检测器输出 → 结构候选的只读 adapter（稳定 import 面）。

code-health: facade-reexports —— 实现拆在 `convert.py`（数据转换）与 `extract.py`
（谱带裁切 + 检测器串联）；本文件只 re-export，调用方 import 路径保持不变。
"""

from __future__ import annotations

from .candidates import TIE_RECONSTRUCT_DY_DEG, TIE_RECONSTRUCT_GAP_DEG
from .convert import (
    UNAVAILABLE,
    TabInputs,
    beam_candidates,
    dot_candidates,
    flag_candidates,
    head_candidates,
    rest_candidates,
    stem_candidates,
    tab_candidates,
    tab_inputs,
    tie_candidates,
)
from .extract import BandView, extract_system_candidates, system_band

__all__ = [
    "TIE_RECONSTRUCT_DY_DEG",
    "TIE_RECONSTRUCT_GAP_DEG",
    "UNAVAILABLE",
    "BandView",
    "TabInputs",
    "beam_candidates",
    "dot_candidates",
    "extract_system_candidates",
    "flag_candidates",
    "head_candidates",
    "rest_candidates",
    "stem_candidates",
    "system_band",
    "tab_candidates",
    "tab_inputs",
    "tie_candidates",
]
