"""report markdown 单元格格式化工具（从 report.py 拆出）。"""
from __future__ import annotations

from typing import Any

STATUS_ORDER = ("pass", "pending", "fail", "error")


def _fmt(value: Any) -> str:
    if value is None:
        return "—"
    if isinstance(value, list):
        return "[" + ",".join(str(item) for item in value) + "]"
    return str(value)


def _metric_cell(unit: dict[str, Any], name: str) -> str:
    metric = (unit.get("metrics") or {}).get(name)
    if not metric:
        return "—"
    status = metric.get("status", "—")
    if name == "measure_count":
        return (f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}")
    if name == "structure_f1":
        value = metric.get("value")
        return f"{value} {status}" if value is not None else status
    if name == "crop_ok":
        return f"{metric.get('crop_count', '—')}/{metric.get('measure_count', '—')} {status}"
    if name == "deterministic":
        return status
    return status


def _systems_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("system_count") or {}
    return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"


def _cells_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("system_cells") or {}
    actual = metric.get("actual")
    expected = metric.get("expected")
    if isinstance(actual, list) and isinstance(expected, list):
        return f"{sum(actual)}/{sum(expected)}"
    if isinstance(actual, list):
        scope_cells = (unit.get("truth") or {}).get("scope_display_cells")
        return f"{sum(actual)}/{_fmt(scope_cells)}"
    return "—"


def _measure_sum_metric(unit: dict[str, Any]) -> str:
    metric = (unit.get("metrics") or {}).get("measure_count") or {}
    return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"


def _full_metric(unit: dict[str, Any], name: str) -> str:
    metric = (unit.get("metrics") or {}).get(name) or {}
    actual = metric.get("actual")
    expected = metric.get("expected")
    if actual is None and expected is None:
        return "—"
    return f"{_fmt(actual)}/{_fmt(expected)}"


def _truth_line(unit: dict[str, Any]) -> str:
    info = unit.get("truth") or {}
    return (f"gp5={info.get('gp5_measures')} empty_runs={len(info.get('empty_runs') or [])} "
            f"truth_scope_cells={info.get('scope_display_cells')} "
            f"truth_scope_sum={info.get('scope_measure_sum')}")


def _measure_metric(unit: dict[str, Any], name: str) -> str:
    measure = unit.get("measure") or {}
    metric = (measure.get("metrics") or {}).get(name) or {}
    if not metric:
        return "—"
    status = metric.get("status", "—")
    observed = metric.get("observed")
    value = metric.get("value")
    if name == "tab_slide_notes":
        # act/exp 计数 + 门状态；V 单元（truth 无滑音）与非 gated 单元只记录 → record
        suffix = "record" if status == "record" or not metric.get("gate") else status
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {suffix}"
    if status == "record":
        # 非门指标：不显示 pass/fail，只显示 record 与参考值（observed 见 review/JSON）
        suffix = "record"
        if name in ("tab_note_f1", "measure_coverage", "abstain_rate",
                    "tab_column_order_ok"):
            return f"{value} {suffix}" if value is not None else suffix
        if name in ("tab_tie_notes", "fabrication", "crop_ok"):
            return (f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} "
                    f"{suffix}")
        return suffix
    if name in ("tab_note_f1", "measure_coverage", "abstain_rate",
                "tab_column_order_ok"):
        return f"{value} {status}" if value is not None else status
    if name == "fabrication":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    if name == "tab_tie_notes":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    if name == "crop_ok":
        return f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))} {status}"
    del observed
    return status


def _audit_by_guess_text(by_guess: dict[str, Any]) -> str:
    return "/".join(f"{name}:{by_guess.get(name, 0)}"
                    for name in ("head", "rest", "tab_digit", "other")
                    if by_guess.get(name))


def _audit_cell(unit: dict[str, Any]) -> str:
    """measure 残差审计列（record-only）：candidates/基线 + 按 guess 分类。"""
    metric = ((unit.get("measure") or {}).get("metrics") or {}).get("audit_candidates") or {}
    if not metric:
        return "—"
    if metric.get("observed") == "pending":
        return "pending"
    text = f"{_fmt(metric.get('actual'))}/{_fmt(metric.get('expected'))}"
    by_guess_text = _audit_by_guess_text(metric.get("by_guess") or {})
    if by_guess_text:
        text += f"（{by_guess_text}）"
    return f"{text} record"


def _smoke_audit_cell(unit: dict[str, Any]) -> str:
    """dev-only smoke 的 residual audit 列：candidates（按 guess）+ 有候选格数/最大残差占比。"""
    audit = (unit.get("smoke") or {}).get("audit") or {}
    if not audit:
        return "—"
    if not audit.get("present"):
        return "pending"
    text = _fmt(audit.get("candidates"))
    by_guess_text = _audit_by_guess_text(audit.get("by_guess") or {})
    if by_guess_text:
        text += f"（{by_guess_text}）"
    text += (f" cells={_fmt(audit.get('cells_with_candidates'))}"
             f" ratio_max={_fmt(audit.get('uncovered_ratio_max'))}")
    return text


def _measure_conflicts_cell(unit: dict[str, Any]) -> str:
    measure = unit.get("measure") or {}
    conflicts = (measure.get("truth_conflicts") or {}).get("cells") or []
    if not conflicts:
        return "—"
    printed = (measure.get("truth_conflicts") or {}).get("printed") or []
    return f"{len(conflicts)}格" + (f"（printed {printed}）" if printed else "")


def _measure_kind(unit: dict[str, Any]) -> str:
    if unit.get("dev_only"):
        return "dev-only"
    measure = unit.get("measure") or {}
    return "record" if measure.get("record_only") else "truth"


def _measure_cells_cell(unit: dict[str, Any]) -> str:
    measure = unit.get("measure") or {}
    if unit.get("dev_only"):
        return f"{_fmt(unit.get('cells'))}"
    return f"{_fmt(measure.get('readable_cells'))}/{_fmt(measure.get('expected_cells'))}"


def _measure_notes_cell(unit: dict[str, Any]) -> str:
    if unit.get("dev_only"):
        return "—"  # dev-only 的 columns/notes 计数见 dev-only smoke 表
    measure = unit.get("measure") or {}
    return (f"{_fmt(measure.get('actual_notes'))}/{_fmt(measure.get('expected_notes'))}")


def _rest_metric_value(metrics: dict[str, Any], name: str,
                       key: str = "observed") -> str:
    metric = metrics.get(name) or {}
    value = metric.get(key)
    if key == "value" and value is None:
        value = metric.get("actual", metric.get("expected"))
    return _fmt(value)


def _page_gate_cell(unit: dict[str, Any]) -> str:
    """页语义门概要：ok/FAIL (mode)；老报告无 checks 时显示 —。"""
    checks = unit.get("checks") or {}
    if "page_gate_ok" not in checks:
        return "—"
    ok = bool(checks.get("page_gate_ok")) and bool(
        checks.get("frame_order_gate_ok", True))
    return f"{'ok' if ok else 'FAIL'} ({checks.get('page_semantics_mode', '?')})"


def _page_sources_text(unit: dict[str, Any]) -> str:
    sources = (unit.get("checks") or {}).get("page_sources") or []
    parts = []
    for entry in sources:
        frames = entry.get("frames")
        if isinstance(frames, list) and frames:
            text = f"{frames[0]}..{frames[-1]}" if len(frames) > 1 else str(frames[0])
        else:
            text = str(entry.get("source_id", ""))
        parts.append(f"p{entry.get('page')}:{text}")
    return "; ".join(parts) if parts else "—"
