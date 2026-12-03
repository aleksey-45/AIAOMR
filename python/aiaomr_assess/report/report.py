"""assessment 报告：report.json + report.md（skeleton 列、失败项、pending、逐系统 diff）。"""
from __future__ import annotations

from .report_cells import (
    STATUS_ORDER,
    _audit_by_guess_text,
    _audit_cell,
    _cells_metric,
    _fmt,
    _full_metric,
    _measure_cells_cell,
    _measure_conflicts_cell,
    _measure_kind,
    _measure_metric,
    _measure_notes_cell,
    _measure_sum_metric,
    _metric_cell,
    _page_gate_cell,
    _page_sources_text,
    _rest_metric_value,
    _smoke_audit_cell,
    _systems_metric,
    _truth_line,
)
from .report_io import write_report
from .report_markdown import render_markdown

__all__ = [
    "STATUS_ORDER", "_audit_by_guess_text", "_audit_cell", "_cells_metric", "_fmt", "_full_metric",
    "_measure_cells_cell", "_measure_conflicts_cell", "_measure_kind", "_measure_metric", "_measure_notes_cell", "_measure_sum_metric",
    "_metric_cell", "_page_gate_cell", "_page_sources_text", "_rest_metric_value", "_smoke_audit_cell", "_systems_metric",
    "_truth_line", "render_markdown", "write_report",
]



