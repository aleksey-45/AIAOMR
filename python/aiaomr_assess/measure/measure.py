"""measure 层 assessment（M3-TAB：只评 TAB 读谱，不含节奏）。

dump 契约（是并行 C++ task-20 的目标 schema，见 include/aiaomr/measure/api.hpp）：

    <dump>/measure/measure.json = {
        schema_version, layer="measure",
        summary: {cells, columns, notes, abstained},
        measures: [{
            index,
            columns: [{x_ratio, notes: [{string, fret, tied, mute,
                                         slide_in?, slide_out?}], confidence}],
            evidence: [{kind, box, label, confidence, points?}],
            abstain: null | {reason},
            warnings: [...]
        }]
    }
    x_ratio = 列中心相对裁片宽度（0..1）；string 1 = 最低音弦（GP5）。
    slide_in/slide_out 为可选字符串（GP5 SlideType 名，如 intoFromBelow/outDownwards）；
    检测端未判定时省略字段。expected/measure.json 的 note 用可选 slides 列表表达同一语义。

方向变更：节奏不做（bar/onset/时值待重新设计），本模块只评 TAB：
- `tab_note_f1`：expected=truth 每显示格新弹响（tie_in=false）的 (cell,string,fret) 多重集；
  actual=检测的 tied=false 块；多重集 P/R/F1。
- `tab_tie_notes`（记录）：actual tied 块 vs truth tie_in 数量。
- `tab_slide_notes`（门）：滑音 (cell,string,fret,slide) 多重集；actual 取 dump note 的
  slide_in/slide_out，expected 取 expected note 的 slides 列表。expected>0 的单元要求完全
  匹配（P=R=1）；expected=0 的单元要求 0 误报。仅 expected.gated 单元生效。
- `tab_column_order_ok`（记录）：每格 expected 按 tick 分组的和弦（弦号序列）vs actual 按
  x_ratio 升序的列（组内弦号排序），完全相同的格数 / 总格数。
- `fabrication`（门=0）：expected 范围内 actual 非 tied 音不在 expected 新弹响集合内的数量；
  truth_scope=full 时另计入 scope 外检测格的新弹响（局部 truth 的 scope 外只单独计数记录）。
- `measure_coverage`（门=1.0）：非 abstain 显示格 / expected cells（空列/休止/多小节格也算 covered）。
- `abstain_rate`（记录）、`crop_ok`/`deterministic`/`fatal_free`（门）。

loader 容忍：若 measure.json 还是旧 rhythm schema（beats 字段）或字段缺失 → TAB 指标标 pending
（不崩、不造假），crop/deterministic/fatal_free 仍按实际 dump 评估。
"""
from __future__ import annotations

from ..skeleton import skeleton as skeleton_mod
from ..staff import rests as rests_mod
from . import measure_expected as measure_expected_loader
from .measure_audit import (
    _audit_metrics,
    _normalize_audit_candidate,
    audit_summary,
    load_audit_dump,
)
from .measure_common import (
    AUDIT_CANDIDATES_BASELINE,
    AUDIT_GUESSES,
    AUDIT_SCHEMA_VERSION,
    DEFAULT_THRESHOLDS,
    GATE_METRICS,
    RECORD_METRICS,
    SCHEMA_LEGACY,
    SCHEMA_TAB,
    STATUS_ERROR,
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
    AuditDump,
    AuditDumpError,
    MeasureDump,
    MeasureDumpError,
    ThresholdError,
    _metric,
    _prf_multiset,
    _slide_entries,
)
from .measure_dump import (
    _as_dict,
    _as_list,
    _normalize_abstain,
    _normalize_columns,
    _normalize_measure,
    _normalize_slide,
    _normalize_tab_note,
    _read_json,
    canonical_digest,
    load_measure_dump,
    load_measure_thresholds,
)
from .measure_eval import evaluate_measure
from .measure_metrics import (
    _check_crops,
    _deterministic,
    _fatal_free,
    actual_tab_cells,
    expected_tab_cells,
    smoke_measure_dump,
)

__all__ = [
    "AUDIT_CANDIDATES_BASELINE", "AUDIT_GUESSES", "AUDIT_SCHEMA_VERSION", "DEFAULT_THRESHOLDS", "GATE_METRICS", "RECORD_METRICS",
    "SCHEMA_LEGACY", "SCHEMA_TAB", "STATUS_ERROR", "STATUS_FAIL", "STATUS_PASS", "STATUS_PENDING",
    "STATUS_RECORD", "AuditDump", "AuditDumpError", "MeasureDump", "MeasureDumpError", "ThresholdError", "_as_dict",
    "_as_list", "_audit_metrics", "_check_crops", "_deterministic", "_fatal_free", "_metric",
    "_normalize_abstain", "_normalize_audit_candidate", "_normalize_columns", "_normalize_measure", "_normalize_slide", "_normalize_tab_note",
    "_prf_multiset", "_read_json", "_slide_entries", "actual_tab_cells", "audit_summary", "canonical_digest",
    "evaluate_measure", "expected_tab_cells", "load_audit_dump", "load_measure_dump", "load_measure_thresholds", "measure_expected_loader",
    "rests_mod", "skeleton_mod", "smoke_measure_dump",
]

