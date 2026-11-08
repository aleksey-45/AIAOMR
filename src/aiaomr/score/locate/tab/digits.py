"""TAB 数字扫描的公开入口（实现拆在 `digit_scan.py` / `digit_read.py`）。

这里保留规格 §5.2 与既有 import 引用的名字（含 `_scan_candidates`、`_TEMPLATE_*` 等
私有名），名字的含义与实现模块里的一致。

code-health: facade-reexports —— 本文件是 §5.2 的路径锚点，只做 re-export；实现与判据在
`digit_scan.py` / `digit_read.py`，请到那里改逻辑。
"""

from __future__ import annotations

from . import digit_scan as _impl
from .digit_read import (
    TabCropLayout,
    crop_layout,
    scan_blocks_in_crop,
    scan_digit_glyphs,
    scan_digits,
)

DigitBlock = _impl.DigitBlock
DigitGlyph = _impl.DigitGlyph
ink_mask = _impl.ink_mask
_scan_candidates = _impl.scan_candidates
# 旧私有实现名的兼容别名（§5.2 第 838 行按 `digits.py::_*` 通配引用）。
_mask_of = _impl._mask_of
_candidates = _impl._candidates
_assemble_blocks = _impl.assemble_blocks
_is_paren = _impl._is_paren
_is_glyph_shaped = _impl.is_glyph_shaped

# TAB 数字扫描的固定常量（§5.2 以 `digits.py::_*` 登记）。
_MIN_GRAY_SPAN = _impl._MIN_GRAY_SPAN
_BAND_PAD_DEG = _impl._BAND_PAD_DEG
_GLYPH_MIN_WIDTH_DEG = _impl._GLYPH_MIN_WIDTH_DEG
_GLYPH_MAX_WIDTH_DEG = _impl._GLYPH_MAX_WIDTH_DEG
_GLYPH_MIN_HEIGHT_DEG = _impl._GLYPH_MIN_HEIGHT_DEG
_GLYPH_MAX_HEIGHT_DEG = _impl._GLYPH_MAX_HEIGHT_DEG
_GLYPH_MIN_AREA_DEG2 = _impl._GLYPH_MIN_AREA_DEG2
_PAREN_MIN_HEIGHT_DEG = _impl._PAREN_MIN_HEIGHT_DEG
_PAREN_MAX_WIDTH_DEG = _impl._PAREN_MAX_WIDTH_DEG
_PAREN_MAX_HEIGHT_DEG = _impl._PAREN_MAX_HEIGHT_DEG
_MAX_GLYPHS = _impl._MAX_GLYPHS
_MERGE_GAP_DEG = _impl._MERGE_GAP_DEG
_MAX_STRING_DIST_DEG = _impl._MAX_STRING_DIST_DEG
_TEMPLATE_MIN_COVERAGE = _impl._TEMPLATE_MIN_COVERAGE
_TEMPLATE_MAX_WIDTH_DEG = _impl._TEMPLATE_MAX_WIDTH_DEG
_TEMPLATE_MAX_HEIGHT_DEG = _impl._TEMPLATE_MAX_HEIGHT_DEG
_TEMPLATE_MAX_AREA_DEG2 = _impl._TEMPLATE_MAX_AREA_DEG2
_TEMPLATE_NMS_DEG = _impl._TEMPLATE_NMS_DEG
