"""skeleton 层 assessment：dump 解析 + plan §6.3 指标/门。

dump 契约见 src/skeleton/api.cpp::to_json。C++ 的 meta/marks 字段是后接线的一部分，
本模块对缺失/默认值保持容忍：字段还没接线时指标标 `pending`（附原因），不崩溃、
也不假装通过；字段一旦出现非默认值，对应门自动生效。
"""
from __future__ import annotations

from .skeleton_dump import SkeletonDump, _png_size, load_dump
from .skeleton_eval import evaluate_skeleton
from .skeleton_metrics import (
    _clef_key_time_ok,
    _multirest_metric,
    _signature_metrics,
    _structure_f1,
)

__all__ = [
    "SkeletonDump",
    "_clef_key_time_ok",
    "_multirest_metric",
    "_png_size",
    "_signature_metrics",
    "_structure_f1",
    "evaluate_skeleton",
    "load_dump",
]
