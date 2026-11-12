"""横梁候选（R-16）：常量/数据模型/碎段合并在 `beam_geometry.py`，白缝分层在
`beam_layers.py`，检测流程在 `beam_detect.py`。这里保留原来的模块路径与全部公开/私有
名字（含 `spec-v3.md` §5.2 的 `beams.py::_BEAM_*` 引用），外部 import 不用改。
"""

from __future__ import annotations

from .beam_detect import (
    attach_segment as _attach_segment,
)
from .beam_detect import (
    candidate_mask as _candidate_mask,
)
from .beam_detect import (
    components_to_segments as _components_to_segments,
)
from .beam_detect import (
    find_beams,
    incident_counts,
)
from .beam_detect import (
    guard_same_layer as _guard_same_layer,
)
from .beam_detect import (
    layer_numbers as _layer_numbers,
)
from .beam_detect import (
    mean_free_distance as _mean_free_distance,
)
from .beam_detect import (
    median_stem_thickness as _median_stem_thickness,
)
from .beam_geometry import (
    BEAM_ATTACH_TOL_DEG as _BEAM_ATTACH_TOL_DEG,
)
from .beam_geometry import (
    BEAM_BAND_DEG as _BEAM_BAND_DEG,
)
from .beam_geometry import (
    BEAM_EDGE_SLOPE_TOL as _BEAM_EDGE_SLOPE_TOL,
)
from .beam_geometry import (
    BEAM_EXPECTED_THICKNESS_RATIO as _BEAM_EXPECTED_THICKNESS_RATIO,
)
from .beam_geometry import (
    BEAM_GAP_DEG as _BEAM_GAP_DEG,
)
from .beam_geometry import (
    BEAM_HOOK_MAX_ROW_GAP_DEG as _BEAM_HOOK_MAX_ROW_GAP_DEG,
)
from .beam_geometry import (
    BEAM_HOOK_MAX_WIDTH_DEG as _BEAM_HOOK_MAX_WIDTH_DEG,
)
from .beam_geometry import (
    BEAM_HOOK_MAX_WIDTH_RATIO as _BEAM_HOOK_MAX_WIDTH_RATIO,
)
from .beam_geometry import (
    BEAM_HOOK_MIN_ASPECT_RATIO as _BEAM_HOOK_MIN_ASPECT_RATIO,
)
from .beam_geometry import (
    BEAM_HOOK_VIDEO_DEG_MAX as _BEAM_HOOK_VIDEO_DEG_MAX,
)
from .beam_geometry import (
    BEAM_HOOK_VIDEO_GAP_MIN_PX as _BEAM_HOOK_VIDEO_GAP_MIN_PX,
)
from .beam_geometry import (
    BEAM_HOOK_VIDEO_MIN_THICKNESS_PX as _BEAM_HOOK_VIDEO_MIN_THICKNESS_PX,
)
from .beam_geometry import (
    BEAM_MAX_LAYERS as _BEAM_MAX_LAYERS,
)
from .beam_geometry import (
    BEAM_MERGE_GAP_DEG as _BEAM_MERGE_GAP_DEG,
)
from .beam_geometry import (
    BEAM_MERGE_OVERLAP as _BEAM_MERGE_OVERLAP,
)
from .beam_geometry import (
    BEAM_MIN_ASPECT_RATIO as _BEAM_MIN_ASPECT_RATIO,
)
from .beam_geometry import (
    BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX as _BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX,
)
from .beam_geometry import (
    BEAM_ROW_GAP_DEG as _BEAM_ROW_GAP_DEG,
)
from .beam_geometry import (
    BEAM_SAME_LAYER_RATIO as _BEAM_SAME_LAYER_RATIO,
)
from .beam_geometry import (
    BEAM_SINGLE_SLOPE_MAX as _BEAM_SINGLE_SLOPE_MAX,
)
from .beam_geometry import (
    BEAM_SMOOTH_KERNEL_PX as _BEAM_SMOOTH_KERNEL_PX,
)
from .beam_geometry import (
    BEAM_STEM_ERASE_DEG as _BEAM_STEM_ERASE_DEG,
)
from .beam_geometry import (
    BEAM_THICKNESS_RATIO as _BEAM_THICKNESS_RATIO,
)
from .beam_geometry import (
    BEAM_WHITE_SUPPORT as _BEAM_WHITE_SUPPORT,
)
from .beam_geometry import (
    Beam,
)
from .beam_geometry import (
    Segment as _Segment,
)
from .beam_geometry import (
    center_line as _center_line,
)
from .beam_geometry import (
    collinear as _collinear,
)
from .beam_geometry import (
    concat as _concat,
)
from .beam_geometry import (
    merge_similar as _merge_similar,
)
from .beam_geometry import (
    overlap_reference as _overlap_reference,
)
from .beam_geometry import (
    segment_slope as _segment_slope,
)
from .beam_layers import (
    column_stroke_layers as _column_stroke_layers,
)
from .beam_layers import (
    layer_candidates as _layer_candidates,
)
