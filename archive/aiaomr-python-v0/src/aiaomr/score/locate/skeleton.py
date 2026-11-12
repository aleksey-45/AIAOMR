"""骨架字形的定位与模板匹配（L3 locate）：印刷小节号 / 拍号 / 调号 / 谱号 / 休止计数。

模板全部来自**非留出真图**：`tests/fixtures/staff/gallery/export` 的 5 页 Guitar Pro 8
导出图（88 个印刷小节号、9 个印刷拍号、5 个调号实例）。模板解析几何生成：归一化画布
16×24 二值掩码按行打包成 hex。四首评测曲只做留出验证。
本模块只做"图 → 字形事实"，条数推导与骨架合并在 `score/skeleton_cv.py`。

code-health: facade-reexports —— S-10：固定常量集中在 `skeleton_const.py`（`docs/detectors.md`
的锚点同步到该文件），实现拆到 `skeleton_templates.py`（模板构建/模板分/孔洞/谱带）与
`skeleton_printed.py`（印刷号/计数/拍号/调号/谱号）。本文件只 re-export 全部旧名（facade
兼容：现有 import 与 docs 迁移前的旧锚点仍可用），并保留 `gray`/`page_cut`/`page_region`
（灰度缓存入口，测试会 monkeypatch `gray`）。
"""

from __future__ import annotations

from typing import Any

import numpy as np

from . import skeleton_const as _const
from . import skeleton_printed as _printed
from . import skeleton_templates as _templates
from .skeleton_const import (
    CANVAS_HEIGHT,
    CANVAS_WIDTH,
    CLEF_DOT_MAX_HEIGHT_DEG,
    CLEF_MIN_HEIGHT_DEG,
    CLEF_MIN_WIDTH_DEG,
    COUNT_BAND_UP_DEG,
    COUNT_DIGIT_ACCEPT,
    COUNT_DIGIT_MAX_ASPECT,
    COUNT_DIGIT_MAX_H_DEG,
    COUNT_DIGIT_MIN_ASPECT,
    COUNT_DIGIT_MIN_H_DEG,
    COUNT_HOLE_CENTROID_TOL,
    KEY_NAMES_FLAT,
    KEY_NAMES_SHARP,
    KEYSIG_RUN_MAX_W_DEG,
    KEYSIG_RUN_MIN_W_DEG,
    LINE_ROW_PAD_PX,
    STROKE_ALIGN_TOL_DEG,
    STROKE_MAX_WIDTH_DEG,
    STROKE_MERGE_PX,
    STROKE_MIN_WIDTH_DEG,
    STROKE_OFFSET_MIN_DEG,
    STROKE_PAIR_MAX_GAP_DEG,
    STROKE_PEAK_RATIO,
    TEXT_ANCHOR_LEFT_DEG,
    TEXT_ANCHOR_WINDOW_DEG,
    TEXT_BAND_GAP_DEG,
    TEXT_BAND_UP_DEG,
    TEXT_DIGIT_ACCEPT,
    TEXT_FIRST_ANCHOR_DEG,
    TEXT_GLYPH_MAX_ASPECT,
    TEXT_GLYPH_MAX_H_DEG,
    TEXT_GLYPH_MIN_AREA_DEG2,
    TEXT_GLYPH_MIN_ASPECT,
    TEXT_GLYPH_MIN_H_DEG,
    TEXT_TOKEN_GAP_DEG,
    TIMESIG_DIGIT_ACCEPT,
    TIMESIG_MIN_H_DEG,
    TIMESIG_RUN_MAX_W_DEG,
    TIMESIG_RUN_MIN_W_DEG,
)
from .skeleton_templates import (
    TEMPLATE_HOLE_CENTROIDS,
    TEMPLATE_HOLES,
    TEXT_DIGITS,
    TIMESIG_DIGITS,
)
from .tab.glyphs import normalize as normalize

#: facade 对外名字（ruff/IDE 可见；旧 docs 锚点在迁移完成前也靠这些名字解析）。
__all__ = [
    "CANVAS_HEIGHT", "CANVAS_WIDTH",
    "CLEF_DOT_MAX_HEIGHT_DEG", "CLEF_MIN_HEIGHT_DEG", "CLEF_MIN_WIDTH_DEG",
    "COUNT_BAND_UP_DEG", "COUNT_DIGIT_ACCEPT", "COUNT_DIGIT_MAX_ASPECT",
    "COUNT_DIGIT_MAX_H_DEG", "COUNT_DIGIT_MIN_ASPECT", "COUNT_DIGIT_MIN_H_DEG",
    "COUNT_HOLE_CENTROID_TOL", "KEYSIG_RUN_MAX_W_DEG", "KEYSIG_RUN_MIN_W_DEG",
    "KEY_NAMES_FLAT", "KEY_NAMES_SHARP", "LINE_ROW_PAD_PX",
    "STROKE_ALIGN_TOL_DEG", "STROKE_MAX_WIDTH_DEG", "STROKE_MERGE_PX",
    "STROKE_MIN_WIDTH_DEG", "STROKE_OFFSET_MIN_DEG", "STROKE_PAIR_MAX_GAP_DEG",
    "STROKE_PEAK_RATIO", "TEMPLATE_HOLE_CENTROIDS", "TEMPLATE_HOLES", "TEXT_ANCHOR_LEFT_DEG",
    "TEXT_ANCHOR_WINDOW_DEG", "TEXT_BAND_GAP_DEG", "TEXT_BAND_UP_DEG", "TEXT_DIGITS",
    "TEXT_DIGIT_ACCEPT", "TEXT_FIRST_ANCHOR_DEG", "TEXT_GLYPH_MAX_ASPECT",
    "TEXT_GLYPH_MAX_H_DEG", "TEXT_GLYPH_MIN_AREA_DEG2", "TEXT_GLYPH_MIN_ASPECT",
    "TEXT_GLYPH_MIN_H_DEG", "TEXT_TOKEN_GAP_DEG", "TIMESIG_DIGITS", "TIMESIG_DIGIT_ACCEPT",
    "TIMESIG_MIN_H_DEG", "TIMESIG_RUN_MAX_W_DEG", "TIMESIG_RUN_MIN_W_DEG",
    "detect_clef", "gray", "normalize", "page_cut", "page_region", "read_count_glyph",
    "read_key_signature", "read_printed_measures", "read_time_signature", "score",
    "stroke_kinds",
]

# `_UPPER` hex 表按 detectors 锚点定义在 skeleton_const.py；facade 用元组赋值保留旧私有名
# （rule2 只认单名赋值，docs 锚点迁到新文件后不会反过来要求 skeleton.py 重复登记）。
_TEXT_DIGITS_HEX, _TIMESIG_DIGITS_HEX = (
    _const._TEXT_DIGITS_HEX, _const._TIMESIG_DIGITS_HEX)

# 旧私有实现名（facade 兼容；实现与签名在 skeleton_templates.py / skeleton_printed.py）。
_decode, _band = _templates.decode, _templates.band
_runs, _trim = _templates.runs, _templates.trim
_holes, _hole_centroid, _digit = _templates.holes, _templates.hole_centroid, _templates.digit
_text_glyphs, _tokens = _printed.text_glyphs, _printed.tokens
_header_items, _clef_item = _printed.header_items, _printed.clef_item
_timesig_item, _strokes = _printed.timesig_item, _printed.strokes

# 公开读取入口（直接用实现，签名与原 facade 一致）。
score = _templates.score
read_printed_measures = _printed.read_printed_measures
read_count_glyph = _printed.read_count_glyph
read_time_signature = _printed.read_time_signature
read_key_signature = _printed.read_key_signature
detect_clef = _printed.detect_clef
stroke_kinds = _printed.stroke_kinds


def gray(image: Any) -> np.ndarray:
    return np.asarray(image.convert("L"), dtype=np.uint8)


def page_cut(arr: np.ndarray) -> float:
    return max(60.0, min(200.0, float(np.percentile(arr, 80)) - 60.0))


def page_region(image: Any) -> tuple[np.ndarray, float]:
    """一页只转一次：整页灰度 + 分位阈值，skeleton / 号链 / 休止计数共用。"""
    arr = gray(image)
    return arr, page_cut(arr)
