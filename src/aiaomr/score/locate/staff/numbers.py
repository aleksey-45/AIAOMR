"""印刷小节号链（M1）：五道闸找"谱线上方的小数字"，判据见 `docs/detectors.md`。

印刷号是**局部**证据（不读全局总数）；干扰数字靠判据排除，拿不准只记原因（原因码见下）。
class-5 视频尺度参数见 `_NUMBER_VIDEO_*`。

code-health: facade-reexports —— 实现拆到 `numbers_chain.py`；本文件保留 §5.2 的路径锚点、
全部 `_UPPER` 固定常量与公开/私有名字。实现模块不 import 本模块（避免 import 期回环与
跨模块私有名）；入口把本模块对象作为只读上下文传入，调参值另以公共别名供实现模块读取。
"""

from __future__ import annotations

import sys as _sys
from collections.abc import Sequence
from typing import Any

import numpy as np

from ....kernel.contracts import PageSet
from . import numbers_chain as _impl
from .numbers_chain import (
    PrintedChain,
    PrintedNumber,
    merge_multirest,
    multirest_from_chain,
)
from .numbers_chain import (
    center as _center,
)
from .numbers_chain import (
    reject as _reject,
)

#: 位置带：GP 导出实测号底边离谱线 0.45–0.51 格（四曲 + 花火），下界取 0.35 留余量，上界 3.0。
_NUMBER_BAND_MIN_GAP_DEG = 0.35
_NUMBER_BAND_MAX_GAP_DEG = 3.00
_NUMBER_SEARCH_MIN_GAP_DEG = 0.20
_NUMBER_SEARCH_MAX_GAP_DEG = 3.60
_NUMBER_FIRST_WINDOW_DEG = 4.00
_NUMBER_ANCHOR_TOL_DEG = 0.50
_NUMBER_GLYPH_MIN_H_DEG = 0.60
_NUMBER_GLYPH_MAX_H_DEG = 1.00
_NUMBER_GLYPH_SEARCH_MIN_H_DEG = 0.35
_NUMBER_GLYPH_SEARCH_MAX_H_DEG = 2.60
_NUMBER_GLYPH_MIN_ASPECT = 0.12
_NUMBER_GLYPH_MAX_ASPECT = 0.90
_NUMBER_GLYPH_MIN_AREA_DEG2 = 0.008
_NUMBER_MERGE_DY_DEG = 0.15
_NUMBER_MERGE_DH_RATIO = 0.10
_NUMBER_MERGE_GAP_DEG = 0.60
_NUMBER_MAX_DIGITS = 4
_NUMBER_DIGIT_ACCEPT = 0.75
_LINE_ROW_PAD_PX = 1
#: 视频尺度（class 5）：deg≈17，印刷号数字高 1.12–1.24 格（clean 导出 ≈0.93）；位置带下界 0.30。
_NUMBER_VIDEO_GLYPH_MIN_H_DEG = 0.95
_NUMBER_VIDEO_GLYPH_MAX_H_DEG = 1.45
_NUMBER_VIDEO_BAND_MIN_GAP_DEG = 0.30
#: 视频尺度的多位合并/锚点容差：17 px/格时两字高度可差 3 px、中心离小节线可到 9 px。
_NUMBER_VIDEO_DIGIT_ACCEPT = 0.62
_NUMBER_VIDEO_MERGE_GAP_DEG = 0.80
_NUMBER_VIDEO_MERGE_DY_DEG = 0.25
_NUMBER_VIDEO_MERGE_DH_RATIO = 0.25
_NUMBER_VIDEO_ANCHOR_TOL_DEG = 0.65

REASON_OFF_STAFF = "number_off_staff"
REASON_NO_BARLINE = "number_no_barline"
REASON_SIZE_OUT_OF_BAND = "number_size_out_of_band"
REASON_CHAIN_BROKEN = "number_chain_broken"
REASON_VS_COUNT_MISMATCH = "number_vs_count_mismatch"

# 实现模块按公共名读调参值；`_` 开头的名字只作 §5.2 的 `numbers.py::_NUMBER_*` 锚点。
NUMBER_BAND_MIN_GAP_DEG = _NUMBER_BAND_MIN_GAP_DEG
NUMBER_BAND_MAX_GAP_DEG = _NUMBER_BAND_MAX_GAP_DEG
NUMBER_SEARCH_MIN_GAP_DEG = _NUMBER_SEARCH_MIN_GAP_DEG
NUMBER_SEARCH_MAX_GAP_DEG = _NUMBER_SEARCH_MAX_GAP_DEG
NUMBER_FIRST_WINDOW_DEG = _NUMBER_FIRST_WINDOW_DEG
NUMBER_ANCHOR_TOL_DEG = _NUMBER_ANCHOR_TOL_DEG
NUMBER_GLYPH_MIN_H_DEG = _NUMBER_GLYPH_MIN_H_DEG
NUMBER_GLYPH_MAX_H_DEG = _NUMBER_GLYPH_MAX_H_DEG
NUMBER_GLYPH_SEARCH_MIN_H_DEG = _NUMBER_GLYPH_SEARCH_MIN_H_DEG
NUMBER_GLYPH_SEARCH_MAX_H_DEG = _NUMBER_GLYPH_SEARCH_MAX_H_DEG
NUMBER_GLYPH_MIN_ASPECT = _NUMBER_GLYPH_MIN_ASPECT
NUMBER_GLYPH_MAX_ASPECT = _NUMBER_GLYPH_MAX_ASPECT
NUMBER_GLYPH_MIN_AREA_DEG2 = _NUMBER_GLYPH_MIN_AREA_DEG2
NUMBER_MERGE_DY_DEG = _NUMBER_MERGE_DY_DEG
NUMBER_MERGE_DH_RATIO = _NUMBER_MERGE_DH_RATIO
NUMBER_MERGE_GAP_DEG = _NUMBER_MERGE_GAP_DEG
NUMBER_MAX_DIGITS = _NUMBER_MAX_DIGITS
NUMBER_DIGIT_ACCEPT = _NUMBER_DIGIT_ACCEPT
LINE_ROW_PAD_PX = _LINE_ROW_PAD_PX
NUMBER_VIDEO_GLYPH_MIN_H_DEG = _NUMBER_VIDEO_GLYPH_MIN_H_DEG
NUMBER_VIDEO_GLYPH_MAX_H_DEG = _NUMBER_VIDEO_GLYPH_MAX_H_DEG
NUMBER_VIDEO_BAND_MIN_GAP_DEG = _NUMBER_VIDEO_BAND_MIN_GAP_DEG
NUMBER_VIDEO_DIGIT_ACCEPT = _NUMBER_VIDEO_DIGIT_ACCEPT
NUMBER_VIDEO_MERGE_GAP_DEG = _NUMBER_VIDEO_MERGE_GAP_DEG
NUMBER_VIDEO_MERGE_DY_DEG = _NUMBER_VIDEO_MERGE_DY_DEG
NUMBER_VIDEO_MERGE_DH_RATIO = _NUMBER_VIDEO_MERGE_DH_RATIO
NUMBER_VIDEO_ANCHOR_TOL_DEG = _NUMBER_VIDEO_ANCHOR_TOL_DEG

_this = _sys.modules[__name__]


def _glyphs(arr, system, deg, cut, ui_mask=None) -> list[dict]:
    return _impl.glyphs(arr, system, deg, cut, ui_mask, _this)


def _digit(glyph, accept=_NUMBER_DIGIT_ACCEPT) -> tuple[str | None, float]:
    return _impl.digit(glyph, accept)


def _tokens(glyphs, deg, merge_gap_deg=_NUMBER_MERGE_GAP_DEG) -> list[list[dict]]:
    return _impl.tokens(glyphs, deg, merge_gap_deg)


def _token_ok(token, deg, dh_ratio=_NUMBER_MERGE_DH_RATIO, dy_deg=_NUMBER_MERGE_DY_DEG) -> bool:
    return _impl.token_ok(token, deg, dh_ratio, dy_deg, _NUMBER_MAX_DIGITS)


def _anchor_of(center, system, deg, anchor_tol_deg=_NUMBER_ANCHOR_TOL_DEG) -> int | None:
    return _impl.anchor_of(center, system, deg, anchor_tol_deg, _NUMBER_FIRST_WINDOW_DEG)


def _system_candidates(page, system, arr, cut, deg, video_scale=False,
                       ui_mask=None) -> list[PrintedNumber]:
    return _impl.system_candidates(page, system, arr, cut, deg, video_scale, ui_mask, _this)


def _chain_checked(entries) -> list[PrintedNumber]:
    return _impl.chain_checked(entries, _this)


def _structure_checked(entries, systems) -> list[PrintedNumber]:
    return _impl.structure_checked(entries, systems, _this)


def read_printed_chain(pageset: PageSet, images: Sequence[Any], video_scale: bool = False,
                       facts: dict[int, tuple[np.ndarray, float]] | None = None) -> PrintedChain:
    """读整页/整叠的印刷号链（确定性纯几何；读不出的只记原因）。"""
    return _impl.read_printed_chain(pageset, images, video_scale, facts, _this)
