"""skeleton 层 assessment：dump 解析 + plan §6.3 指标/门。

dump 契约见 src/skeleton/api.cpp::to_json。C++ 的 meta/marks 字段是后接线的一部分，
本模块对缺失/默认值保持容忍：字段还没接线时指标标 `pending`（附原因），不崩溃、
也不假装通过；字段一旦出现非默认值，对应门自动生效。
"""
from __future__ import annotations

from ..core import expected as expected_loader
from .skeleton_dump import (
    FALSE_CELL_DEG_RATIO,
    GATE_METRICS,
    RECORD_METRICS,
    STATUS_ERROR,
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    DumpError,
    SkeletonDump,
    _as_dict,
    _as_list,
    _measures_by_system,
    _metric,
    _png_size,
    _read_json,
    _system_deg,
    _width,
    canonical_digest,
    load_dump,
    system_cell_table,
)
from .skeleton_eval import evaluate_skeleton
from .skeleton_metrics import (
    _check_crops,
    _clef_key_time_ok,
    _deterministic,
    _fatal_free,
    _multirest_counts,
    _multirest_metric,
    _printed_metric,
    _scope_measures,
    _structure_f1,
)

__all__ = [
    "FALSE_CELL_DEG_RATIO", "GATE_METRICS", "RECORD_METRICS", "STATUS_ERROR", "STATUS_FAIL", "STATUS_PASS",
    "STATUS_PENDING", "DumpError", "SkeletonDump", "_as_dict", "_as_list", "_check_crops",
    "_clef_key_time_ok", "_deterministic", "_fatal_free", "_measures_by_system", "_metric", "_multirest_counts",
    "_multirest_metric", "_png_size", "_printed_metric", "_read_json", "_scope_measures", "_structure_f1",
    "_system_deg", "_width", "canonical_digest", "evaluate_skeleton", "expected_loader", "load_dump",
    "system_cell_table",
]



