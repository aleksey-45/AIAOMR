"""report.json 写盘（从 report.py 拆出）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .report_c6 import enrich_report
from .report_markdown import render_markdown


def write_report(report: dict[str, Any], report_path: Path) -> None:
    report_path = Path(report_path)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    # C6：写盘前补齐 metric_contract 并迁移 schema_version（不改旧字段/判定）。
    enrich_report(report)
    report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                           encoding="utf-8")
    report_path.with_suffix(".md").write_text(render_markdown(report), encoding="utf-8")
