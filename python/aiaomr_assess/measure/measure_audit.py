"""audit.json 读取与 residual audit 记录项（从 measure.py 拆出）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .measure_common import (
    AUDIT_CANDIDATES_BASELINE,
    AUDIT_GUESSES,
    STATUS_FAIL,
    STATUS_PASS,
    STATUS_PENDING,
    STATUS_RECORD,
    AuditDump,
    AuditDumpError,
    _metric,
)
from .measure_dump import _as_dict, _as_list


def _normalize_audit_candidate(raw: Any) -> dict[str, Any] | None:
    if not isinstance(raw, dict):
        return None
    guess = raw.get("guess")
    guess = guess if isinstance(guess, str) and guess else "other"
    try:
        area = int(raw.get("area", 0) or 0)
    except (TypeError, ValueError):
        area = 0
    try:
        ink_ratio = float(raw.get("ink_ratio", 0.0) or 0.0)
    except (TypeError, ValueError):
        ink_ratio = 0.0
    bbox: list[int] = []
    if isinstance(raw.get("bbox"), list):
        for value in raw["bbox"][:4]:
            try:
                bbox.append(int(value))
            except (TypeError, ValueError):
                bbox = []
                break
    return {"guess": guess, "area": area, "ink_ratio": ink_ratio, "bbox": bbox}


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
        candidates = [candidate for candidate in
                      (_normalize_audit_candidate(value)
                       for value in _as_list(item.get("candidates")))
                      if candidate is not None]
        warnings = [warning for warning in _as_list(item.get("warnings"))
                    if isinstance(warning, dict)]
        cells.append({"index": index, "uncovered_ink_ratio": ratio,
                      "candidates": candidates, "warnings": warnings})
    cells.sort(key=lambda cell: cell["index"])
    return AuditDump(dump_dir=Path(dump_dir), schema_version=schema_version,
                     cells=cells, summary=_as_dict(raw.get("summary")))


def audit_summary(audit: AuditDump | None, error: str = "") -> dict[str, Any]:
    """audit 观测摘要（evaluate 指标与 dev-only smoke 共用）；缺失/坏文件给 present=False。"""
    if audit is None:
        return {"present": False, "error": error, "schema_version": None, "cells": 0,
                "cells_with_candidates": 0, "candidates": 0,
                "candidates_removed": False,
                "by_guess": {guess: 0 for guess in AUDIT_GUESSES},
                "uncovered_ratio_max": 0.0, "warnings": 0}
    by_guess = {guess: 0 for guess in AUDIT_GUESSES}
    candidates_total = 0
    cells_with_candidates = 0
    warnings_total = 0
    ratio_max = 0.0
    for cell in audit.cells:
        if cell["candidates"]:
            cells_with_candidates += 1
        candidates_total += len(cell["candidates"])
        warnings_total += len(cell["warnings"])
        ratio_max = max(ratio_max, float(cell["uncovered_ink_ratio"]))
        for candidate in cell["candidates"]:
            guess = candidate["guess"]
            by_guess[guess] = by_guess.get(guess, 0) + 1
    summary = audit.summary or {}
    return {"present": True, "error": error, "schema_version": audit.schema_version,
            "cells": len(audit.cells), "cells_with_candidates": cells_with_candidates,
            "candidates": candidates_total,
            "candidates_removed": bool(summary.get("candidates_removed", False)),
            "by_guess": by_guess,
            "uncovered_ratio_max": round(ratio_max, 6), "warnings": warnings_total}


def _audit_metrics(audit: AuditDump | None,
                   error: str = "") -> tuple[dict[str, dict[str, Any]], dict[str, Any]]:
    """residual audit 的 record-only 指标（不设门、不进 fail/pending 汇总）。"""
    info = audit_summary(audit, error)
    if not info["present"]:
        reason = ("audit.json 不可解析：" + error) if error else "audit.json 缺失（未 dump）"
        detail = (f"{reason}；audit 是疑似漏检提示，record-only，当前 pending；"
                  "阈值标定后再开门（P/hanabi 基线候选 0）")
        metrics: dict[str, dict[str, Any]] = {}
        for name in ("audit_candidates", "audit_cells_with_candidates",
                     "audit_uncovered_ratio_max", "audit_candidates_by_guess",
                     "audit_warnings"):
            metrics[name] = _metric(STATUS_RECORD, gate=False,
                                    observed=STATUS_PENDING, detail=detail)
        metrics["audit_candidates"].update({"actual": None,
                                            "expected": AUDIT_CANDIDATES_BASELINE})
        return metrics, info
    candidates = int(info["candidates"])
    by_guess = info["by_guess"]
    observed = STATUS_PASS if candidates <= AUDIT_CANDIDATES_BASELINE else STATUS_FAIL
    by_guess_text = ", ".join(f"{guess}={by_guess.get(guess, 0)}"
                              for guess in AUDIT_GUESSES)
    detail = (f"疑似漏检候选={candidates}（cells_with_candidates="
              f"{info['cells_with_candidates']}；by_guess[{by_guess_text}]；"
              f"uncovered_ratio_max={info['uncovered_ratio_max']:.4f}；"
              f"warnings={info['warnings']}）；record-only，阈值标定后再开门；"
              "基线 P/hanabi 候选=0，da_shi 有已知候选（历史 TAB clef 误报，dev-review 待标定，不 fail）")
    metrics = {
        "audit_candidates": {
            **_metric(STATUS_RECORD, gate=False, observed=observed,
                      actual=candidates, expected=AUDIT_CANDIDATES_BASELINE,
                      detail=detail),
            "cells_with_candidates": int(info["cells_with_candidates"]),
            "by_guess": dict(by_guess),
            "uncovered_ratio_max": info["uncovered_ratio_max"],
            "warnings": int(info["warnings"]),
        },
        "audit_cells_with_candidates": _metric(
            STATUS_RECORD, gate=False, observed=observed,
            actual=int(info["cells_with_candidates"]),
            detail=(f"有候选的格={info['cells_with_candidates']}/{info['cells']}"
                    "（记录项，疑似漏检提示）")),
        "audit_uncovered_ratio_max": _metric(
            STATUS_RECORD, gate=False, observed=observed,
            actual=info["uncovered_ratio_max"], value=info["uncovered_ratio_max"],
            detail=(f"残差墨迹/有效字形墨迹占比最大={info['uncovered_ratio_max']:.4f}"
                    "（只看最大格，记录项）")),
        "audit_candidates_by_guess": {
            **_metric(STATUS_RECORD, gate=False, observed=observed,
                      actual=candidates,
                      detail=(f"按 guess 分类：{by_guess_text}（head/rest/tab_digit/other，"
                              "记录项）")),
            **{guess: int(by_guess.get(guess, 0)) for guess in AUDIT_GUESSES},
        },
        "audit_warnings": _metric(
            STATUS_RECORD, gate=False, actual=int(info["warnings"]),
            detail=(f"audit warnings={info['warnings']}"
                    "（含 multi-rest skip 等，记录项）")),
    }
    return metrics, info
