"""横梁候选（R-16）：常量/数据模型/碎段合并在 `beam_geometry.py`，白缝分层在
`beam_layers.py`，检测流程在 `beam_detect.py`。这里保留原来的模块路径与全部公开/私有
名字（含 `spec-v3.md` §5.2 的 `beams.py::_BEAM_*` 引用），外部 import 不用改。
"""

from __future__ import annotations

from .beam_geometry import (
    BEAM_ATTACH_TOL_DEG as _BEAM_ATTACH_TOL_DEG,
    BEAM_BAND_DEG as _BEAM_BAND_DEG,
    BEAM_EXPECTED_THICKNESS_RATIO as _BEAM_EXPECTED_THICKNESS_RATIO,
    BEAM_GAP_DEG as _BEAM_GAP_DEG,
    BEAM_MAX_LAYERS as _BEAM_MAX_LAYERS,
    BEAM_MERGE_GAP_DEG as _BEAM_MERGE_GAP_DEG,
    BEAM_MERGE_OVERLAP as _BEAM_MERGE_OVERLAP,
    BEAM_ROW_GAP_DEG as _BEAM_ROW_GAP_DEG,
    BEAM_SAME_LAYER_RATIO as _BEAM_SAME_LAYER_RATIO,
    BEAM_SMOOTH_KERNEL_PX as _BEAM_SMOOTH_KERNEL_PX,
    BEAM_STEM_ERASE_DEG as _BEAM_STEM_ERASE_DEG,
    BEAM_THICKNESS_RATIO as _BEAM_THICKNESS_RATIO,
    BEAM_EDGE_SLOPE_TOL as _BEAM_EDGE_SLOPE_TOL,
    BEAM_HOOK_MAX_ROW_GAP_DEG as _BEAM_HOOK_MAX_ROW_GAP_DEG,
    BEAM_HOOK_MAX_WIDTH_DEG as _BEAM_HOOK_MAX_WIDTH_DEG,
    BEAM_HOOK_MAX_WIDTH_RATIO as _BEAM_HOOK_MAX_WIDTH_RATIO,
    BEAM_HOOK_MIN_ASPECT_RATIO as _BEAM_HOOK_MIN_ASPECT_RATIO,
    BEAM_HOOK_VIDEO_DEG_MAX as _BEAM_HOOK_VIDEO_DEG_MAX,
    BEAM_HOOK_VIDEO_GAP_MIN_PX as _BEAM_HOOK_VIDEO_GAP_MIN_PX,
    BEAM_HOOK_VIDEO_MIN_THICKNESS_PX as _BEAM_HOOK_VIDEO_MIN_THICKNESS_PX,
    BEAM_MIN_ASPECT_RATIO as _BEAM_MIN_ASPECT_RATIO,
    BEAM_SINGLE_SLOPE_MAX as _BEAM_SINGLE_SLOPE_MAX,
    BEAM_WHITE_SUPPORT as _BEAM_WHITE_SUPPORT,
    Beam,
    Segment as _Segment,
    center_line as _center_line,
    collinear as _collinear,
    concat as _concat,
    merge_similar as _merge_similar,
    overlap_reference as _overlap_reference,
    segment_slope as _segment_slope,
)
from .beam_layers import (
    column_stroke_layers as _column_stroke_layers,
    layer_candidates as _layer_candidates,
)
from .beam_detect import (
    attach_segment as _attach_segment,
    candidate_mask as _candidate_mask,
    components_to_segments as _components_to_segments,
    find_beams,
    guard_same_layer as _guard_same_layer,
    incident_counts,
    layer_numbers as _layer_numbers,
    mean_free_distance as _mean_free_distance,
    median_stem_thickness as _median_stem_thickness,
)
