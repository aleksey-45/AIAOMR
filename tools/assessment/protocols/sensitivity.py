"""C3 敏感性协议：关键门槛 ±5%/±10% 扫描（只读、不改 thresholds.toml/生产阈值）。

范围：

1. 评估门槛（assessment/thresholds.toml [measure] 的 10 个门）在乘数
   {0.90, 0.95, 1.00, 1.05, 1.10} 下的通过率曲面（baseline + 扰动记录）；
   零容差门（fabrication=0 等）乘 0 仍为 0，显式标 invariant，不伪造斜率。
2. 算法关键阈值只做静态清单与 ±5%/±10% 数值换算；当前 dump 不含可重判的候选
   score/decision，task-46 又禁止改生产代码/重建，因此决策影响标 not_measured。

用法：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/sensitivity.py \
        --baseline docs/review/20261214_audit_evidence/calibration/baseline.json \
        --perturbation docs/review/20261214_audit_evidence/calibration/perturbation.json \
        --result docs/review/20261214_audit_evidence/calibration/sensitivity.json
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

try:
    from common import (
        PROTOCOL_SCHEMA_VERSION, RESULTS_DIR, ROOT, SEED, display_path,
        gate_passes, git_state, sha256_file, thresholds_info, utc_now, write_json,
    )
except ImportError:  # pragma: no cover
    from .common import (
        PROTOCOL_SCHEMA_VERSION, RESULTS_DIR, ROOT, SEED, display_path,
        gate_passes, git_state, sha256_file, thresholds_info, utc_now, write_json,
    )


MULTIPLIERS = (0.90, 0.95, 1.00, 1.05, 1.10)

# assessment/thresholds.toml [measure] 中参与内容门的键（recognition/purify/writers 门不在
# 本次 measure pilot 范围，README 列为未执行）。
GATE_DIRECTIONS: dict[str, str] = {
    "tab_note_f1": "ge",
    "fabrication": "le",
    "measure_coverage": "ge",
    "rest_glyph_f1": "ge",
    "rest_cell_exact": "ge",
    "rest_fabrication": "le",
    "whole_half_confusion": "le",
    "rest_tab_clear": "le",
    "rest_coverage": "ge",
    "rest_abstain_rate": "le",
}

# 关键算法阈值的静态清单（只读源码，不参与本次判定；供 C4 registry / 后续重建敏感性使用）。
ALGORITHM_THRESHOLDS: list[dict[str, str]] = [
    {"rule_id": "head.solid_ncc_min", "name": "kSolidNccMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid head family NCC"},
    {"rule_id": "head.hollow_ncc_min", "name": "kHollowNccMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "hollow head family NCC"},
    {"rule_id": "head.solid_wz_min", "name": "kSolidHeadWzMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid head WZNCC rescue"},
    {"rule_id": "head.whole_note_wz_min", "name": "kWholeNoteWzMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "whole-note WZNCC rescue"},
    {"rule_id": "head.solid_rescue_ncc_min", "name": "kSolidRescueNccMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid raw-NCC fallback rescue"},
    {"rule_id": "head.solid_interior_ink_min", "name": "kSolidInteriorInkMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid raw-NCC fallback interior ink"},
    {"rule_id": "head.hollow_geometry_rescue_ncc_min", "name": "kHollowGeometryRescueNccMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "hollow geometry rescue NCC"},
    {"rule_id": "head.off_staff_interior_ink_min", "name": "kOffStaffInteriorInkMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "off-staff head rescue interior ink"},
    {"rule_id": "head.solid_rescue_ring_white_min", "name": "kSolidRescueRingWhiteMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid rescue ring white"},
    {"rule_id": "head.solid_rescue_ring_horizontal_white_min",
     "name": "kSolidRescueRingHorizontalWhiteMin",
     "path": "src/measure/staff/head/internal.hpp", "target": "solid rescue horizontal ring white"},
    {"rule_id": "rest.rescue_wz_min", "name": "kRestRescueWzMin",
     "path": "src/measure/staff/rest/rest_template_match.cpp",
     "target": "rest WZNCC rescue"},
]


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _scale(value: float) -> dict[str, float]:
    return {f"{multiplier:.2f}": round(value * multiplier, 6) for multiplier in MULTIPLIERS}


def read_algorithm_thresholds() -> dict[str, Any]:
    """只读关键算法阈值：值从当前源码正则读取（找不到就标 null，不猜）。"""
    items: list[dict[str, Any]] = []
    for spec in ALGORITHM_THRESHOLDS:
        path = ROOT / spec["path"]
        entry: dict[str, Any] = dict(spec)
        entry["value"] = None
        entry["source_present"] = path.is_file()
        if path.is_file():
            text = path.read_text(encoding="utf-8", errors="replace")
            match = re.search(rf"\b{re.escape(spec['name'])}\s*=\s*([0-9]+(?:\.[0-9]+)?)\s*;",
                              text)
            if match:
                value = float(match.group(1))
                entry["value"] = value
                entry["scaled_values"] = _scale(value)
            entry["source_sha256"] = sha256_file(path)
        items.append(entry)
    return {
        "status": "listed_not_measured",
        "measured": False,
        "reason": ("当前 dump 不含可重判的候选级 score/decision（B6 decision trace 未进入"
                   "本次 exe）；task-46 禁止改生产阈值/重建，因此只给 ±5%/±10% 数值清单，"
                   "决策影响未测量，不能据此声称尖峰/平台"),
        "items": items,
    }


def _baseline_gate_values(baseline: dict[str, Any]) -> dict[str, dict[str, float]]:
    """unit -> {gate: measured value}（无 measure truth 的单元跳过）。"""
    out: dict[str, dict[str, float]] = {}
    for record in baseline.get("dev") or []:
        measure = (record.get("scores") or {}).get("measure") or {}
        if not isinstance(measure, dict) or not measure.get("available"):
            continue
        measured = measure.get("measured") or {}
        out[record["unit"]] = {
            gate: measured[gate] for gate in GATE_DIRECTIONS if measured.get(gate) is not None}
    return out


def _perturb_gate_values(perturbation: dict[str, Any]) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    for record in perturbation.get("records") or []:
        if record.get("role") != "dev_measure":
            continue
        measure = (record.get("scores") or {}).get("measure") or {}
        available = bool(isinstance(measure, dict) and measure.get("available"))
        measured = measure.get("measured") or {} if available else {}
        rows.append({
            "unit": record["unit"], "condition": record["condition"],
            "available": available,
            "values": {gate: measured[gate] for gate in GATE_DIRECTIONS
                       if measured.get(gate) is not None},
            "content_status": measure.get("content_status") if available else None,
        })
    return rows


def _gate_surface_baseline(gates: dict[str, dict[str, Any]],
                           baseline_values: dict[str, dict[str, float]]) -> None:
    for gate, spec in gates.items():
        threshold = spec["threshold"]
        direction = spec["direction"]
        units: dict[str, Any] = {}
        pass_count = {f"{m:.2f}": 0 for m in MULTIPLIERS}
        for unit, values in baseline_values.items():
            if gate not in values:
                continue
            value = values[gate]
            per_multiplier = {
                f"{m:.2f}": bool(gate_passes(value, threshold, direction, multiplier=m))
                for m in MULTIPLIERS}
            for key, passed in per_multiplier.items():
                pass_count[key] += int(passed)
            units[unit] = {"value": value, "pass": per_multiplier}
        spec["baseline"] = {
            "units": units,
            "pass_count": pass_count,
            "total_units": len(units),
        }


def _gate_surface_perturbation(gates: dict[str, dict[str, Any]],
                               rows: list[dict[str, Any]]) -> None:
    for gate, spec in gates.items():
        threshold = spec["threshold"]
        direction = spec["direction"]
        measured_rows = [row for row in rows if gate in row["values"]]
        per_multiplier: dict[str, Any] = {}
        for multiplier in MULTIPLIERS:
            key = f"{multiplier:.2f}"
            passed = [row for row in measured_rows
                      if gate_passes(row["values"][gate], threshold, direction,
                                     multiplier=multiplier)]
            by_unit: dict[str, Any] = {}
            for row in measured_rows:
                unit_entry = by_unit.setdefault(row["unit"], {"measured": 0, "passed": 0})
                unit_entry["measured"] += 1
                if row in passed:
                    unit_entry["passed"] += 1
            for unit_entry in by_unit.values():
                unit_entry["pass_rate"] = (
                    unit_entry["passed"] / unit_entry["measured"]
                    if unit_entry["measured"] else None)
            by_condition: dict[str, Any] = {}
            for row in measured_rows:
                entry = by_condition.setdefault(row["condition"], {"measured": 0, "passed": 0})
                entry["measured"] += 1
                if row in passed:
                    entry["passed"] += 1
            per_multiplier[key] = {
                "measured": len(measured_rows),
                "total_records": len(rows),
                "passed": len(passed),
                "pass_rate_measured": (len(passed) / len(measured_rows)
                                       if measured_rows else None),
                "pass_rate_all": (len(passed) / len(rows) if rows else None),
                "by_unit": by_unit,
                "by_condition": by_condition,
                "failing": [{"unit": row["unit"], "condition": row["condition"]}
                            for row in measured_rows if row not in passed][:20],
            }
        spec["perturbation"] = {
            "total_records": len(rows),
            "measured_records": len(measured_rows),
            "unmeasured_records": len(rows) - len(measured_rows),
            "multipliers": per_multiplier,
        }


def compute_sensitivity(baseline: dict[str, Any],
                        perturbation: dict[str, Any] | None = None,
                        thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    thresholds = thresholds or thresholds_info()
    values = thresholds["values"]
    gates: dict[str, dict[str, Any]] = {}
    for gate, direction in GATE_DIRECTIONS.items():
        if gate not in values:
            continue
        threshold = values[gate]
        gates[gate] = {
            "threshold": threshold,
            "direction": direction,
            "zero_threshold": float(threshold) == 0.0,
            "invariant_to_multiplier": float(threshold) == 0.0,
            "thresholds": {f"{m:.2f}": round(float(threshold) * m, 6) for m in MULTIPLIERS},
        }
    baseline_values = _baseline_gate_values(baseline)
    _gate_surface_baseline(gates, baseline_values)
    rows: list[dict[str, Any]] = []
    if perturbation is not None:
        rows = _perturb_gate_values(perturbation)
        _gate_surface_perturbation(gates, rows)

    # 自检：乘数 1.00 时，逐单元/逐记录合成门通过应与评估器 content_status 一致。
    mismatches: list[dict[str, Any]] = []
    for record in baseline.get("dev") or []:
        measure = (record.get("scores") or {}).get("measure") or {}
        if not isinstance(measure, dict) or not measure.get("available"):
            continue
        unit = record["unit"]
        values_by_gate = baseline_values.get(unit, {})
        composite = all(bool(gate_passes(values_by_gate[gate], gates[gate]["threshold"],
                                         gates[gate]["direction"], multiplier=1.0))
                        for gate in gates if gate in values_by_gate)
        expected = measure.get("content_status") == "pass"
        if composite != expected:
            mismatches.append({"unit": unit, "composite_all_pass": composite,
                               "content_status": measure.get("content_status")})
    for row in rows:
        if not row["available"]:
            continue
        composite = all(bool(gate_passes(row["values"][gate], gates[gate]["threshold"],
                                         gates[gate]["direction"], multiplier=1.0))
                        for gate in gates if gate in row["values"])
        expected = row["content_status"] == "pass"
        if composite != expected:
            mismatches.append({"unit": row["unit"], "condition": row["condition"],
                               "composite_all_pass": composite,
                               "content_status": row["content_status"]})

    return {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_sensitivity",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "thresholds": thresholds,
        "multipliers": list(MULTIPLIERS),
        "gates": gates,
        "algorithm_thresholds": read_algorithm_thresholds(),
        "self_check": {
            "composite_at_1.0_matches_content_status": not mismatches,
            "mismatches": mismatches,
        },
        "scope_note": ("baseline=5 dev units 的当前 exe 实测；perturbation 曲面仅 dev_measure "
                       "单元（kletka/night_dancer/old_man_and_sea/hanabi）逐条件记录；"
                       "staff_gallery 无 measure truth，不参与 measure 门曲面；"
                       "holdout 无 measure 门，单列于 baseline/perturbation。"),
    }


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 gate sensitivity (read-only)")
    parser.add_argument("--baseline", default=str(RESULTS_DIR / "baseline.json"))
    parser.add_argument("--perturbation", default=str(RESULTS_DIR / "perturbation.json"))
    parser.add_argument("--result", default=str(RESULTS_DIR / "sensitivity.json"))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    baseline = json.loads(_resolve(args.baseline).read_text(encoding="utf-8"))
    perturbation_path = _resolve(args.perturbation)
    perturbation = (json.loads(perturbation_path.read_text(encoding="utf-8"))
                    if perturbation_path.is_file() else None)
    result = compute_sensitivity(baseline, perturbation)
    target = write_json(_resolve(args.result), result)
    print(f"[sensitivity] wrote {display_path(target)}; gates={len(result['gates'])} "
          f"algorithm_thresholds={len(result['algorithm_thresholds']['items'])} "
          f"self_check={result['self_check']['composite_at_1.0_matches_content_status']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
