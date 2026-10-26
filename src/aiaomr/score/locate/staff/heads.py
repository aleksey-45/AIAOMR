"""五线谱带里的符头候选：多尺度/多角度解析椭圆模板的滑动归一化互相关（R-12）。

只做几何（SP-06）：输出位置、外接框尺寸、实心/空心、模板分，**不输出**音高/时值/谱号语义。
核心做法照 R-12：**模板扫描，不是"先分割再分类"**——把解析几何生成的椭圆/椭圆环在整条
谱带上滑动（`cv2.matchTemplate` + `TM_CCOEFF_NORMED`），直接从响应里取候选；候选再过
线/间网格、形状/尺寸与 x 方向去重三道闸。模板不依赖任何字体文件，阈值一律以格（deg）表达。

实现拆到 `head_templates.py`（常量与模板生成）、`head_scan.py`（ROI 扫描与闸门）、
`head_measure.py`（外接框测量）、`head_candidates.py`（对外入口）；本模块继续 re-export
全部公开/私有名字，规格 §5.2 的 `heads.py::_HEAD_*` 等引用与外部 import 保持成立。
"""

from __future__ import annotations

from .head_candidates import (
    NoteHead,
    find_noteheads,
    find_noteheads_in_window,
    heads_from_accepted as _heads_from_accepted,
)
from .head_measure import longest_run as _longest_run
from .head_measure import measure_head as _measure_head
from .head_scan import (
    Accepted as _Accepted,
    Band as _Band,
    Candidate as _Candidate,
    accept_candidates as _accept_candidates,
    band_index as _band_index,
    grid_step as _grid_step,
    ledger_bands as _ledger_bands,
    local_maxima as _local_maxima,
    merge_ledger_heads as _merge_ledger_heads,
    patch_shape_ok as _patch_shape_ok,
    scan_band as _scan_band,
)
from .head_templates import (
    BAND_PAD_DEG as _BAND_PAD_DEG,
    DEDUP_EPS_DEG as _DEDUP_EPS_DEG,
    GRID_TOL_HALF as _GRID_TOL_HALF,
    HEAD_ANGLES_DEG as _HEAD_ANGLES_DEG,
    HEAD_FILL_MARGIN as _HEAD_FILL_MARGIN,
    HEAD_HEIGHT_SCALES as _HEAD_HEIGHT_SCALES,
    HEAD_MAX_HEIGHT_DEG as _HEAD_MAX_HEIGHT_DEG,
    HEAD_MAX_WIDTH_DEG as _HEAD_MAX_WIDTH_DEG,
    HEAD_MIN_HEIGHT_DEG as _HEAD_MIN_HEIGHT_DEG,
    HEAD_MIN_WIDTH_DEG as _HEAD_MIN_WIDTH_DEG,
    HEAD_PEAK_WIN_DEG as _HEAD_PEAK_WIN_DEG,
    HEAD_RING_DEG as _HEAD_RING_DEG,
    HEAD_WIDTH_SCALES as _HEAD_WIDTH_SCALES,
    HOLLOW_ACCEPT_WIDTH_DEG as _HOLLOW_ACCEPT_WIDTH_DEG,
    HOLLOW_MAX_WIDTH_DEG as _HOLLOW_MAX_WIDTH_DEG,
    HOLLOW_MINIM_ANGLES_DEG as _HOLLOW_MINIM_ANGLES_DEG,
    HOLLOW_MINIM_HOLE_DEG as _HOLLOW_MINIM_HOLE_DEG,
    HOLLOW_MINIM_SHAPES_DEG as _HOLLOW_MINIM_SHAPES_DEG,
    HOLLOW_NCC_MIN as _HOLLOW_NCC_MIN,
    HOLLOW_ONLINE_LINE_DEG as _HOLLOW_ONLINE_LINE_DEG,
    HOLLOW_WHOLE_ANGLES_DEG as _HOLLOW_WHOLE_ANGLES_DEG,
    HOLLOW_WHOLE_HOLE_DEG as _HOLLOW_WHOLE_HOLE_DEG,
    HOLLOW_WHOLE_SHAPES_DEG as _HOLLOW_WHOLE_SHAPES_DEG,
    LEDGER_SCAN_PAD_X_DEG as _LEDGER_SCAN_PAD_X_DEG,
    LEDGER_SCAN_PAD_Y_DEG as _LEDGER_SCAN_PAD_Y_DEG,
    NCC_MIN as _NCC_MIN,
    NMS_DX_DEG as _NMS_DX_DEG,
    ONSET_MERGED_WIDTH_MAX_DEG as _ONSET_MERGED_WIDTH_MAX_DEG,
    ONSET_STACK_DX_DEG as _ONSET_STACK_DX_DEG,
    ONSET_STACK_DY_DEG as _ONSET_STACK_DY_DEG,
    PATCH_INK_LEVEL as _PATCH_INK_LEVEL,
    PATCH_MAX_INK as _PATCH_MAX_INK,
    PATCH_MIN_INK as _PATCH_MIN_INK,
    PATCH_MIN_SPAN as _PATCH_MIN_SPAN,
    ellipse_template as _ellipse_template,
    templates as _templates,
)
from .raster import ink as _ink
