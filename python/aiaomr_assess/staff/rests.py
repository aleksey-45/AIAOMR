"""休止符 assessment（R5）。

数据来源：

- actual：`<dump>/measure/rests.json`（C++ `to_json_rests`，每格 rests/evidence/abstain/warnings）
  + 可选 `annotations.rests.json`（消融 variant；C++ 目前只跑 template=no-op 的单一版本）。
- expected：`assessment/<class>/<instrument>/<unit>/expected/measure.json` 的 `cells[].beats[]`：
  `rest=true` 的 beat 按基类型映射，附点拍归到基类型（120=16、240=8、480=4、720=4、
  960=2、1440=2、1920=1）；单拍且 `duration_ticks == bar_ticks` 的休止按整小节记 whole；
  `multi_rest_count > 1` 的格不产生 expected rest（多小节休止条由 skeleton/M4 负责）。

指标按 expected 的 gated 状态决定：P 与显式 `gated=true` 的 V 单元（hanabi）进硬门；
无 truth/未 gated 的单元不评。阈值来自 `assessment/thresholds.toml [measure]` 的 rest_* 键
（缺文件/坏 TOML/缺键直接报错，不再静默回退默认值）。`rest_ablation` 固定标 unavailable：模板匹配目前
是 no-op，不跑 A0/A1。
"""
from __future__ import annotations

from ..measure import measure_expected as measure_expected_loader
from ..skeleton import skeleton as skeleton_mod
from .rests_dump import (
    _KIND_ALIASES,
    _LIMITATIONS,
    BASE_TICKS,
    DEFAULT_REST_THRESHOLDS,
    REST_ABLATION,
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
    TAB_PAD_DEG,
    TICK_TO_KIND,
    RestDump,
    RestDumpError,
    _box,
    _normalize_abstain,
    _normalize_actual_cell,
    _normalize_actual_rest,
    _read_json,
    annotation_variants,
    base_kind_from_ticks,
    load_rest_annotations,
    load_rest_dump,
    load_rest_thresholds,
    normalize_actual_kind,
)
from .rests_eval import evaluate_rests
from .rests_metrics import (
    _crop_geometry,
    _metric,
    _pending_metrics,
    _prf_multiset,
    _ratio_observed,
    _tab_clear_check,
    actual_rest_cells,
    expected_rest_cells,
)

__all__ = [
    "BASE_TICKS", "DEFAULT_REST_THRESHOLDS", "REST_ABLATION", "STATUS_FAIL", "STATUS_PASS", "STATUS_PENDING",
    "STATUS_RECORD", "TAB_PAD_DEG", "TICK_TO_KIND", "_KIND_ALIASES", "_LIMITATIONS", "RestDump",
    "RestDumpError", "_box", "_crop_geometry", "_metric", "_normalize_abstain", "_normalize_actual_cell",
    "_normalize_actual_rest", "_pending_metrics", "_prf_multiset", "_ratio_observed", "_read_json", "_tab_clear_check",
    "actual_rest_cells", "annotation_variants", "base_kind_from_ticks", "evaluate_rests", "expected_rest_cells", "load_rest_annotations",
    "load_rest_dump", "load_rest_thresholds", "measure_expected_loader", "normalize_actual_kind", "skeleton_mod",
]

