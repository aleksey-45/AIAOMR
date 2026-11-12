"""骨架字形判据的固定常量（§5.2 登记；`docs/detectors.md` 按文件名校验常量登记）。

S-10：常量从 `skeleton.py` 集中到这里，`skeleton.py` 仍 re-export 全部旧名（facade 兼容），
`skeleton_printed.py` / `skeleton_templates.py` 直接 import 本模块，不再把 facade 当 `const` 传参。
模板 hex 表按 detectors 的私有锚点保留 `_` 前缀，公共别名供模板模块构建，避免跨模块 import
私有名。
"""

from __future__ import annotations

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
#: class-5 视频尺度：抗锯齿会把相邻升降号粘成一个列 run（实测 5♯ 整组宽 5.06 格），
#: 允许更宽的调号区段；仍由竖笔配对/混类/还原号闸保证不猜。样本：打上花火视频页 1。
KEYSIG_VIDEO_RUN_MAX_W_DEG = 8.0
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

#: 16×24 归一化画布上的印刷数字 / 拍号数字模板（二值掩码按行打包成 hex）。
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
#: 公共别名：模板模块按公共名读取 hex 表（新模块不跨模块 import 私有名）。
TEXT_DIGITS_HEX = _TEXT_DIGITS_HEX
TIMESIG_DIGITS_HEX = _TIMESIG_DIGITS_HEX

#: 升降号个数 → Guitar Pro 大调名（1–7 个升降号）。
KEY_NAMES_SHARP = ("CMajor", "GMajor", "DMajor", "AMajor", "EMajor", "BMajor", "F#Major", "C#Major")
KEY_NAMES_FLAT = ("CMajor", "FMajor", "BbMajor", "EbMajor", "AbMajor", "DbMajor", "GbMajor", "CbMajor")
