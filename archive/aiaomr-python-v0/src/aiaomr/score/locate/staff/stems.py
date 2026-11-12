"""符干候选（R-15）。

实现拆到 `stem_model.py`（数据模型）与 `stem_detect.py`（检测与配头）；这里保留原来的
模块路径和全部公开/私有名字，`spec-v3.md` §5.2 的 `stems.py::_STEM_*` 引用与测试的
`from aiaomr.score.locate.staff.stems import ...` 都继续成立。
"""

from __future__ import annotations

from .raster import LINE_ROW_COVERAGE as _LINE_ROW_COVERAGE
from .stem_detect import (
    BARLINE_EDGE_DEG as _BARLINE_EDGE_DEG,
)
from .stem_detect import (
    BARLINE_LENGTH_RATIO as _BARLINE_LENGTH_RATIO,
)
from .stem_detect import (
    STEM_ATTACH_DX_DEG as _STEM_ATTACH_DX_DEG,
)
from .stem_detect import (
    STEM_ATTACH_DY_DEG as _STEM_ATTACH_DY_DEG,
)
from .stem_detect import (
    STEM_ATTACH_RELAX_DX_DEG as _STEM_ATTACH_RELAX_DX_DEG,
)
from .stem_detect import (
    STEM_BAND_PAD_DEG as _STEM_BAND_PAD_DEG,
)
from .stem_detect import (
    STEM_COL_LONG_RUN_OVERLAP as _STEM_COL_LONG_RUN_OVERLAP,
)
from .stem_detect import (
    STEM_COL_MERGE_DEG as _STEM_COL_MERGE_DEG,
)
from .stem_detect import (
    STEM_GAP_DEG as _STEM_GAP_DEG,
)
from .stem_detect import (
    STEM_HEADED_MAX_LENGTH_DEG as _STEM_HEADED_MAX_LENGTH_DEG,
)
from .stem_detect import (
    STEM_LENGTH_DEG as _STEM_LENGTH_DEG,
)
from .stem_detect import (
    STEM_PAGE_THICKNESS_FALLBACK_DEG as _STEM_PAGE_THICKNESS_FALLBACK_DEG,
)
from .stem_detect import (
    STEM_SLOPE_MAX as _STEM_SLOPE_MAX,
)
from .stem_detect import (
    STEM_TAB_PAD_DEG as _STEM_TAB_PAD_DEG,
)
from .stem_detect import (
    STEM_THICKNESS_DEG as _STEM_THICKNESS_DEG,
)
from .stem_detect import (
    STEM_VIDEO_DEG_MAX as _STEM_VIDEO_DEG_MAX,
)
from .stem_detect import (
    STEM_WIDE_ROW_FACTOR as _STEM_WIDE_ROW_FACTOR,
)
from .stem_detect import (
    STEM_WIDTH_VS_PAGE as _STEM_WIDTH_VS_PAGE,
)
from .stem_detect import (
    THICKNESS_HIST_DEG as _THICKNESS_HIST_DEG,
)
from .stem_detect import (
    THICKNESS_HIST_PAD_DEG as _THICKNESS_HIST_PAD_DEG,
)
from .stem_detect import (
    attach as _attach,
)
from .stem_detect import (
    centerline_slope as _centerline_slope,
)
from .stem_detect import (
    column_candidates as _column_candidates,
)
from .stem_detect import (
    find_stems,
)
from .stem_detect import (
    group_columns as _group_columns,
)
from .stem_detect import (
    is_barline as _is_barline,
)
from .stem_detect import (
    merge_runs as _merge_runs,
)
from .stem_detect import (
    near_head_end as _near_head_end,
)
from .stem_detect import (
    page_thickness as _page_thickness,
)
from .stem_detect import (
    row_span as _row_span,
)
from .stem_detect import (
    stem_band as _band,
)
from .stem_detect import (
    trim_wide_rows as _trim_wide_rows,
)
from .stem_model import Stem

__all__ = ["Stem", "find_stems"]
