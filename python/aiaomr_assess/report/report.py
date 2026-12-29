"""assessment 报告：report.json + report.md（skeleton 列、失败项、pending、逐系统 diff）。"""
from __future__ import annotations

from .report_io import write_report
from .report_markdown import render_markdown

__all__ = ["render_markdown", "write_report"]
