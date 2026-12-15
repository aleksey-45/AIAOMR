"""audit 评测：candidate pipeline 已删除，audit truth 只记 skipped 与归一化覆盖指标。"""
from __future__ import annotations

from pathlib import Path
from typing import Any

from ..measure import measure as measure_mod
from ..measure import measure_trace
from .harness_common import domain_of, split_of


def evaluate_audit(dump_dir: Path, truth: dict[str, Any],
                   unit_manifest: dict[str, Any] | None = None,
                   purify_report: dict[str, Any] | None = None) -> dict[str, Any]:
    """audit truth 不评分：C++ audit 不再产出 candidates，site P/R/F1 无法计算。

    P2-8：candidate pipeline 删除后 audit.json 无 candidates；旧 dump 的候选字段同样忽略。
    有 audit.json 时显式 skipped（避免拿空 candidates 制造假 FN/FP），并保留 audit.summary
    的归一化覆盖指标；缺失/坏文件只记 skipped 原因。
    """
    measure_dir = Path(dump_dir) / "measure"
    unit = str(truth.get("unit") or "")
    domain = str(truth.get("domain") or domain_of(unit_manifest, purify_report))
    result: dict[str, Any] = {
        "kind": "audit", "unit": unit, "domain": domain, "split": split_of(unit),
        "truth_present": True, "sampled_cells": len(truth.get("sampled_cells") or []),
    }
    # B6：只观测；从 dump 的 decision_trace 聚合 rescue 统计（旧 dump 无 trace → N/A）。
    result["rescue"] = measure_trace.load_trace_stats(Path(dump_dir))
    try:
        audit = measure_mod.load_audit_dump(measure_dir)
    except measure_mod.AuditDumpError as exc:
        result.update({"audit_present": False, "skipped": True,
                       "reason": f"audit.json 不可解析: {exc}"})
        return result
    result["audit_present"] = audit is not None
    if audit is None:
        result.update({"skipped": True, "reason": "audit.json 缺失"})
        return result
    summary = audit.summary or {}
    result.update({
        "skipped": True,
        "reason": "audit_candidates_removed",
        "truth_annotations_skipped": len(truth.get("annotations") or []),
        "normalized": {
            "unexplained_ink_rate": summary.get("unexplained_ink_rate"),
            "explained_coverage": summary.get("explained_coverage"),
        },
    })
    return result
