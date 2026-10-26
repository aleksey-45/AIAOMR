"""五线谱带里的临时记号字形：定位 + 分类（规格 §2.11 SP-05）。

只做几何与字形（SP-06）：定位用 SP-05 的窗口判据找独立墨迹块；分类把符头左侧画布与
解析几何模板做**掩码归一化互相关**（谱线行权重 0），再用竖笔结构分开升降还原号。
认不准一律 `unknown`，由调用方 abstain，这里**不输出**音高/调号语义。

常量与模板几何在 `accidental_shapes.py`，窗口定位在 `accidental_locator.py`；本模块继续
re-export 全部公开/私有名字，规格 §5.2 的 `accidentals.py::_GLYPH_*` 等引用保持成立。
"""

from __future__ import annotations

from .accidental_locator import (
    AccidentalMark,
    clean_lines as _clean_lines,
    find_accidentals,
    find_accidentals_for_heads,
    overlaps_any_head as _overlaps_any_head,
    window_fragments as _window_fragments,
)
from .accidental_shapes import (
    ACCIDENTAL_BACKGROUND_PERCENTILE as _ACCIDENTAL_BACKGROUND_PERCENTILE,
    ACCIDENTAL_CENTER_DY_DEG as _ACCIDENTAL_CENTER_DY_DEG,
    ACCIDENTAL_CONTRAST as _ACCIDENTAL_CONTRAST,
    ACCIDENTAL_DY_DEG as _ACCIDENTAL_DY_DEG,
    ACCIDENTAL_HEAD_CLEARANCE_DEG as _ACCIDENTAL_HEAD_CLEARANCE_DEG,
    ACCIDENTAL_LEFT_FAR_DEG as _ACCIDENTAL_LEFT_FAR_DEG,
    ACCIDENTAL_LEFT_NEAR_DEG as _ACCIDENTAL_LEFT_NEAR_DEG,
    ACCIDENTAL_LINE_SPAN_DEG as _ACCIDENTAL_LINE_SPAN_DEG,
    ACCIDENTAL_MAX_HEIGHT_DEG as _ACCIDENTAL_MAX_HEIGHT_DEG,
    ACCIDENTAL_MAX_WIDTH_DEG as _ACCIDENTAL_MAX_WIDTH_DEG,
    ACCIDENTAL_MIN_AREA_DEG2 as _ACCIDENTAL_MIN_AREA_DEG2,
    ACCIDENTAL_MIN_HEIGHT_DEG as _ACCIDENTAL_MIN_HEIGHT_DEG,
    ACCIDENTAL_MIN_WIDTH_DEG as _ACCIDENTAL_MIN_WIDTH_DEG,
    FLAT_NCC_MIN as _FLAT_NCC_MIN,
    FLAT_SHAPE as _FLAT_SHAPE,
    GLYPH_MAX_HEIGHT_DEG as _GLYPH_MAX_HEIGHT_DEG,
    GLYPH_MAX_WIDTH_DEG as _GLYPH_MAX_WIDTH_DEG,
    GLYPH_MIN_HEIGHT_DEG as _GLYPH_MIN_HEIGHT_DEG,
    GLYPH_OFFSETS_DEG as _GLYPH_OFFSETS_DEG,
    GLYPH_PATCH_DOWN_DEG as _GLYPH_PATCH_DOWN_DEG,
    GLYPH_PATCH_LEFT_DEG as _GLYPH_PATCH_LEFT_DEG,
    GLYPH_PATCH_RIGHT_DEG as _GLYPH_PATCH_RIGHT_DEG,
    GLYPH_PATCH_UP_DEG as _GLYPH_PATCH_UP_DEG,
    GLYPH_SCALES as _GLYPH_SCALES,
    INK_LEVEL as _INK_LEVEL,
    KIND_FLAT,
    KIND_NATURAL,
    KIND_SHARP,
    KIND_UNKNOWN,
    KINDS as _KINDS,
    LINE_IGNORE_EXTRA_PX as _LINE_IGNORE_EXTRA_PX,
    NATURAL_NCC_MIN as _NATURAL_NCC_MIN,
    NATURAL_SHAPE as _NATURAL_SHAPE,
    SHARP_NCC_MIN as _SHARP_NCC_MIN,
    SHARP_SHAPE as _SHARP_SHAPE,
    STAFF_LINE_IGNORE_DEG as _STAFF_LINE_IGNORE_DEG,
    STROKE_ALIGN_TOL_DEG as _STROKE_ALIGN_TOL_DEG,
    STROKE_COLUMN_MERGE_PX as _STROKE_COLUMN_MERGE_PX,
    STROKE_MAX_WIDTH_DEG as _STROKE_MAX_WIDTH_DEG,
    STROKE_MIN_WIDTH_DEG as _STROKE_MIN_WIDTH_DEG,
    STROKE_OFFSET_MIN_DEG as _STROKE_OFFSET_MIN_DEG,
    STROKE_X_MAX_DEG as _STROKE_X_MAX_DEG,
    STROKE_X_MIN_DEG as _STROKE_X_MIN_DEG,
    SUBSTANTIAL_COLUMN_FRAC as _SUBSTANTIAL_COLUMN_FRAC,
    TALL_STROKE_RATIO as _TALL_STROKE_RATIO,
    TEMPLATE_SUPERSAMPLE as _TEMPLATE_SUPERSAMPLE,
    classify_glyph,
    clusters as _clusters,
    extract_patch as _extract_patch,
    masked_ncc as _masked_ncc,
    render_template as _render_template,
    template_scores as _template_scores,
    vertical_strokes as _vertical_strokes,
)
