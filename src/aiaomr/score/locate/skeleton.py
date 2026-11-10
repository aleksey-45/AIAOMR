"""骨架字形的定位与模板匹配（L3 locate）：印刷小节号 / 拍号 / 调号 / 谱号 / 休止计数。

模板全部来自**非留出真图**：`tests/fixtures/staff/gallery/export` 的 5 页 Guitar Pro 8
导出图（88 个印刷小节号、9 个印刷拍号、5 个调号实例）。模板解析几何生成：归一化画布
16×24 二值掩码按行打包成 hex。四首评测曲只做留出验证。
本模块只做"图 → 字形事实"，条数推导与骨架合并在 `score/skeleton_cv.py`。

code-health: facade-reexports —— 实现拆到 `skeleton_templates.py`（解码/模板分/孔洞/谱带）
与 `skeleton_printed.py`（印刷号/计数/拍号/调号/谱号）。§5.2 的路径锚点、全部固定常量与
派生模板（`TEXT_DIGITS` 等）按 `detectors.md` 的文件名口径留在这里；实现模块不 import
本模块（避免 import 期回环与跨模块私有名），入口把本模块对象作为只读上下文 `const` 传入。
"""

from __future__ import annotations

import sys as _sys
from typing import Any

import numpy as np

from . import skeleton_printed as _printed
from . import skeleton_templates as _templates
from .tab.glyphs import normalize

# ---- §5.2 登记的固定常量（改这些先改规格；判据与来源见 docs/detectors.md）------
TEXT_BAND_UP_DEG, TEXT_BAND_GAP_DEG = 2.2, 0.05
TEXT_GLYPH_MIN_H_DEG, TEXT_GLYPH_MAX_H_DEG = 0.70, 1.10
TEXT_GLYPH_MIN_ASPECT, TEXT_GLYPH_MAX_ASPECT = 0.10, 0.85
TEXT_GLYPH_MIN_AREA_DEG2 = 0.008
TEXT_TOKEN_GAP_DEG, TEXT_FIRST_ANCHOR_DEG = 0.35, 0.8
TEXT_ANCHOR_LEFT_DEG, TEXT_ANCHOR_WINDOW_DEG = 0.2, 2.0
TEXT_DIGIT_ACCEPT = 0.75
TIMESIG_RUN_MIN_W_DEG, TIMESIG_RUN_MAX_W_DEG = 0.55, 2.0
TIMESIG_MIN_H_DEG = 3.2
TIMESIG_DIGIT_ACCEPT = 0.75
KEYSIG_RUN_MIN_W_DEG, KEYSIG_RUN_MAX_W_DEG = 0.2, 2.2
STROKE_PEAK_RATIO, STROKE_MERGE_PX = 0.60, 2
STROKE_MIN_WIDTH_DEG, STROKE_MAX_WIDTH_DEG = 0.06, 0.40
STROKE_PAIR_MAX_GAP_DEG, STROKE_ALIGN_TOL_DEG = 0.9, 0.30
STROKE_OFFSET_MIN_DEG = 0.40
CLEF_MIN_WIDTH_DEG, CLEF_MIN_HEIGHT_DEG = 1.2, 3.3
CLEF_DOT_MAX_HEIGHT_DEG = 1.5
COUNT_BAND_UP_DEG = 3.3
COUNT_DIGIT_MIN_H_DEG, COUNT_DIGIT_MAX_H_DEG = 1.4, 3.2
COUNT_DIGIT_MIN_ASPECT, COUNT_DIGIT_MAX_ASPECT = 0.35, 1.05
COUNT_DIGIT_ACCEPT = 0.45
COUNT_HOLE_CENTROID_TOL = 0.18
LINE_ROW_PAD_PX = 1
CANVAS_WIDTH, CANVAS_HEIGHT = 16, 24

_TEXT_DIGITS_HEX = {
    "0": "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "1": "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "2": "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "3": "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "4": "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "5": "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "6": "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7": "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "8": "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "9": "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
}
_TIMESIG_DIGITS_HEX = {
    "2": "00000000000038fcf87ffc7ffc3ffe3ffe7ffc7f7c7f00fe01f007c00f803fc37ffffffffffffffee3fc000000000000",
    "4": "00000000000007e007e00fe00ff80ff81ff81ff81ff83cf879f8f9fcffffffffffff01f801f803fc07fe000000000000",
}

_this = _sys.modules[__name__]


def _decode(hex_text: str) -> np.ndarray:
    """hex 模板 → 归一化画布掩码（画布尺寸是本模块的固定常量）。"""
    return _templates.decode(hex_text, CANVAS_HEIGHT, CANVAS_WIDTH)


TEXT_DIGITS = {label: _decode(text) for label, text in _TEXT_DIGITS_HEX.items()}
TIMESIG_DIGITS = {label: _decode(text) for label, text in _TIMESIG_DIGITS_HEX.items()}
#: 升降号个数 → Guitar Pro 大调名（1–7 个升降号）。
KEY_NAMES_SHARP = ("CMajor", "GMajor", "DMajor", "AMajor", "EMajor", "BMajor", "F#Major", "C#Major")
KEY_NAMES_FLAT = ("CMajor", "FMajor", "BbMajor", "EbMajor", "AbMajor", "DbMajor", "GbMajor", "CbMajor")


def gray(image: Any) -> np.ndarray:
    return np.asarray(image.convert("L"), dtype=np.uint8)


def page_cut(arr: np.ndarray) -> float:
    return max(60.0, min(200.0, float(np.percentile(arr, 80)) - 60.0))


def page_region(image: Any) -> tuple[np.ndarray, float]:
    """一页只转一次：整页灰度 + 分位阈值，skeleton / 号链 / 休止计数共用。"""
    arr = gray(image)
    return arr, page_cut(arr)


score = _templates.score
_runs, _trim = _templates.runs, _templates.trim
_holes, _hole_centroid, _digit = _templates.holes, _templates.hole_centroid, _templates.digit
TEMPLATE_HOLES = {label: _holes((t > 0).astype(np.uint8)) for label, t in TEXT_DIGITS.items()}
TEMPLATE_HOLE_CENTROIDS = {label: _hole_centroid((t > 0).astype(np.uint8))
                           for label, t in TEXT_DIGITS.items()}


def _band(arr, top, bottom, left, right, cut, staff_lines=None):
    """一条带（墨迹掩码 0/1）；给了 `staff_lines` 就抹掉这些行 ±1 px。"""
    return _templates.band(arr, top, bottom, left, right, cut, LINE_ROW_PAD_PX, staff_lines)


def _text_glyphs(arr, system, deg, cut) -> list[dict]:
    return _printed.text_glyphs(arr, system, deg, cut, _this)


def _tokens(glyphs, deg) -> list[list[dict]]:
    return _printed.tokens(glyphs, deg, _this)


def _header_items(arr, system, deg, cut):
    return _printed.header_items(arr, system, deg, cut, _this)


def _clef_item(items, deg) -> tuple[dict | None, int]:
    return _printed.clef_item(items, deg, _this)


def _timesig_item(items, deg) -> dict | None:
    return _printed.timesig_item(items, deg, _this)


def _strokes(item, deg) -> list[dict]:
    return _printed.strokes(item, deg, _this)


def read_printed_measures(pageset, images, facts=None) -> dict[int, int]:
    """每个显示小节的印刷小节号（`index → 号`）；`facts` 为每页缓存，缺省现算。"""
    return _printed.read_printed_measures(pageset, images, facts, _this)


def read_count_glyph(arr, system, deg, cut, box) -> tuple[int | None, bool]:
    """休止条上方的大号计数字形：返回 `(数字 | None, 是否存在字形)`。"""
    return _printed.read_count_glyph(arr, system, deg, cut, box, _this)


def read_time_signature(arr, system, deg, cut) -> tuple[int, int] | None:
    """系统头部最右一个上下两半都有墨的列段 = 拍号，按第三线切两数字。"""
    return _printed.read_time_signature(arr, system, deg, cut, _this)


def read_key_signature(arr, system, deg, cut) -> tuple[str, int] | None:
    """系统头部的调号：谱号与拍号之间的升降号计数；有还原号/混类/未知即 abstain。"""
    return _printed.read_key_signature(arr, system, deg, cut, _this)


def detect_clef(arr, system, deg, cut) -> str | None:
    """低音谱号：头部第一条宽字形 + 右侧两个小圆点（F 谱号特征）。"""
    return _printed.detect_clef(arr, system, deg, cut, _this)


def stroke_kinds(strokes, deg) -> list[str]:
    """竖笔序列 → 升降号类别：单笔=降号、双笔齐平=升号、双笔错位=还原号。"""
    return _printed.stroke_kinds(strokes, deg, _this)
