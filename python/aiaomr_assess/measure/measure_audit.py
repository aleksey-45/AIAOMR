"""audit.json 读取与 residual audit 覆盖观测（从 measure.py 拆出）。

P2-8：candidate/site 兼容壳已从 C++ audit 删除，audit.json 不再有 candidates/
candidates_removed/candidate_total/cells_with_candidates；这里只读像素覆盖率与 warnings，
旧 dump 的候选字段忽略。
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .measure_common import (
    STATUS_PENDING,
    STATUS_RECORD,
    AuditDump,
    AuditDumpError,
    _metric,
)
from .measure_dump import _as_dict, _as_list


def load_audit_dump(dump_dir: Path) -> AuditDump | None:
    """读 <dump>/measure/audit.json；不存在返回 None，坏 JSON 抛 AuditDumpError（调用方转 record）。"""
    path = Path(dump_dir) / "audit.json"
    if not path.is_file():
        return None
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise AuditDumpError(f"audit dump 读取失败: {path}: {exc}") from exc
    if not isinstance(raw, dict):
        raise AuditDumpError(f"audit.json 顶层必须是 object: {path}")
    try:
        schema_version = int(raw.get("schema_version", 0) or 0)
    except (TypeError, ValueError):
        schema_version = 0
    cells: list[dict[str, Any]] = []
    for item in _as_list(raw.get("cells")):
        if not isinstance(item, dict):
            continue
        try:
            index = int(item.get("index", 0) or 0)
        except (TypeError, ValueError):
            continue
        try:
            ratio = float(item.get("uncovered_ink_ratio", 0.0) or 0.0)
        except (TypeError, ValueError):
            ratio = 0.0
        warnings = [warning for warning in _as_list(item.get("warnings"))
                    if isinstance(warning, dict)]
        cells.append({"index": index, "uncovered_ink_ratio": ratio, "warnings": warnings})
    cells.sort(key=lambda cell: cell["index"])
    return AuditDump(dump_dir=Path(dump_dir), schema_version=schema_version,
                     cells=cells, summary=_as_dict(raw.get("summary")))


def audit_summary(audit: AuditDump | None, error: str = "") -> dict[str, Any]:
    """audit 覆盖观测摘要（evaluate 指标与 dev-only smoke 共用）；缺失/坏文件给 present=False。"""
    if audit is None:
        return {"present": False, "error": error, "schema_version": None, "cells": 0,
                "uncovered_ratio_max": 0.0, "warnings": 0}
    warnings_total = 0
    ratio_max = 0.0
    for cell in audit.cells:
        warnings_total += len(cell["warnings"])
        ratio_max = max(ratio_max, float(cell["uncovered_ink_ratio"]))
    return {"present": True, "error": error, "schema_version": audit.schema_version,
            "cells": len(audit.cells),
            "uncovered_ratio_max": round(ratio_max, 6), "warnings": warnings_total}


def _audit_metrics(audit: AuditDump | None,
                   error: str = "") -> tuple[dict[str, dict[str, Any]], dict[str, Any]]:
    """residual audit 的 record-only 覆盖指标（不设门、不进 fail/pending 汇总）。"""
    info = audit_summary(audit, error)
    if not info["present"]:
        reason = ("audit.json 不可解析：" + error) if error else "audit.json 缺失（未 dump）"
        detail = f"{reason}；audit 只记录残差覆盖率与 warnings，record-only，当前 pending"
        metrics: dict[str, dict[str, Any]] = {}
        for name in ("audit_uncovered_ratio_max", "audit_warnings"):
            metrics[name] = _metric(STATUS_RECORD, gate=False,
                                    observed=STATUS_PENDING, detail=detail)
        return metrics, info
    metrics = {
        "audit_uncovered_ratio_max": _metric(
            STATUS_RECORD, gate=False,
            actual=info["uncovered_ratio_max"], value=info["uncovered_ratio_max"],
            detail=(f"残差墨迹/有效字形墨迹占比最大={info['uncovered_ratio_max']:.4f}"
                    "（只看最大格，记录项）")),
        "audit_warnings": _metric(
            STATUS_RECORD, gate=False, actual=int(info["warnings"]),
            detail=(f"audit warnings={info['warnings']}"
                    "（uncovered_ink/mask_blindspot/multi-rest skip 等，记录项）")),
    }
    return metrics, info
