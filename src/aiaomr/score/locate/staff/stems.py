"""符干候选（R-15）。

实现拆到 `stem_model.py`（数据模型）与 `stem_detect.py`（检测与配头）；这里保留原来的
模块路径和全部公开/私有名字，`spec-v3.md` §5.2 的 `stems.py::_STEM_*` 引用与测试的
`from aiaomr.score.locate.staff.stems import ...` 都继续成立。
"""

from __future__ import annotations

from .raster import LINE_ROW_COVERAGE as _LINE_ROW_COVERAGE
from .raster import line_rows as _line_rows
from .raster import runs as _runs
from .stem_detect import (
    BARLINE_EDGE_DEG as _BARLINE_EDGE_DEG,
    BARLINE_LENGTH_RATIO as _BARLINE_LENGTH_RATIO,
    STEM_ATTACH_DX_DEG as _STEM_ATTACH_DX_DEG,
    STEM_ATTACH_DY_DEG as _STEM_ATTACH_DY_DEG,
    STEM_BAND_PAD_DEG as _STEM_BAND_PAD_DEG,
    STEM_COL_MERGE_DEG as _STEM_COL_MERGE_DEG,
    STEM_GAP_DEG as _STEM_GAP_DEG,
    STEM_HEADED_MAX_LENGTH_DEG as _STEM_HEADED_MAX_LENGTH_DEG,
    STEM_LENGTH_DEG as _STEM_LENGTH_DEG,
    STEM_PAGE_THICKNESS_FALLBACK_DEG as _STEM_PAGE_THICKNESS_FALLBACK_DEG,
    STEM_SLOPE_MAX as _STEM_SLOPE_MAX,
    STEM_TAB_PAD_DEG as _STEM_TAB_PAD_DEG,
    STEM_THICKNESS_DEG as _STEM_THICKNESS_DEG,
    STEM_WIDE_ROW_FACTOR as _STEM_WIDE_ROW_FACTOR,
    STEM_WIDTH_VS_PAGE as _STEM_WIDTH_VS_PAGE,
    THICKNESS_HIST_DEG as _THICKNESS_HIST_DEG,
    THICKNESS_HIST_PAD_DEG as _THICKNESS_HIST_PAD_DEG,
    attach as _attach,
    centerline_slope as _centerline_slope,
    column_candidates as _column_candidates,
    find_stems,
    group_columns as _group_columns,
    is_barline as _is_barline,
    merge_runs as _merge_runs,
    near_head_end as _near_head_end,
    page_thickness as _page_thickness,
    row_span as _row_span,
    stem_band as _band,
    trim_wide_rows as _trim_wide_rows,
)
from .stem_model import Stem

__all__ = ["Stem", "find_stems"]
