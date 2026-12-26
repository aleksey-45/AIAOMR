"""C3 LOO 协议：逐曲贡献、逐曲最优 vs 全局最优（门槛乘数选择 + 扰动稳健性）。

输入：baseline.json / perturbation.json（由本包脚本在当前 exe 上实测生成）。
所有计算只读；不重新训练、不改阈值/判定。

用法：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/loo.py \
        --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json \
        --perturbation docs/archive/review/20261214_audit_evidence/calibration/perturbation.json \
        --result build/tmp/c3/results/loo.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from statistics import mean, median
from typing import Any

try:
    from common import (
        ARCHIVE_DIR, DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, display_path,
        gate_passes, git_state, reject_archive_output, thresholds_info, utc_now, write_json,
    )
    from sensitivity import GATE_DIRECTIONS, MULTIPLIERS
except ImportError:  # pragma: no cover
    from .common import (
        ARCHIVE_DIR, DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, display_path,
        gate_passes, git_state, reject_archive_output, thresholds_info, utc_now, write_json,
    )
    from .sensitivity import GATE_DIRECTIONS, MULTIPLIERS


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _mean(values: list[float | None]) -> float | None:
    present = [float(value) for value in values if value is not None]
    return sum(present) / len(present) if present else None


def _median(values: list[float | None]) -> float | None:
    present = [float(value) for value in values if value is not None]
    return median(present) if present else None


def _min(values: list[float | None]) -> float | None:
    present = [float(value) for value in values if value is not None]
    return min(present) if present else None


def _micro(tp: int, fp: int, fn: int) -> dict[str, Any]:
    precision = tp / (tp + fp) if (tp + fp) else None
    recall = tp / (tp + fn) if (tp + fn) else None
    f1 = (2 * precision * recall / (precision + recall)
          if precision is not None and recall is not None and precision + recall > 0 else None)
    return {"tp": tp, "fp": fp, "fn": fn, "precision": precision,
            "recall": recall, "f1": f1}


def _measure_units(baseline: dict[str, Any]) -> list[dict[str, Any]]:
    return [record for record in baseline.get("dev") or []
            if isinstance((record.get("scores") or {}).get("measure"), dict)
            and (record["scores"]["measure"] or {}).get("available")]


def tab_loo(baseline: dict[str, Any]) -> dict[str, Any] | None:
    records = [record for record in _measure_units(baseline)
               if (record["scores"]["measure"] or {}).get("tab")]
    if not records:
        return None
    totals = {"tp": 0, "fp": 0, "fn": 0}
    for record in records:
        tab = record["scores"]["measure"]["tab"]
        for key in totals:
            totals[key] += int(tab.get(key) or 0)
    global_micro = _micro(totals["tp"], totals["fp"], totals["fn"])
    global_f1 = global_micro["f1"]
    rows: list[dict[str, Any]] = []
    f1_values: list[float | None] = []
    for record in records:
        tab = record["scores"]["measure"]["tab"]
        unit = record["unit"]
        f1_values.append(tab.get("f1"))
        loo = {key: totals[key] - int(tab.get(key) or 0) for key in totals}
        loo_micro = _micro(loo["tp"], loo["fp"], loo["fn"])
        rows.append({
            "unit": unit,
            "tp": int(tab.get("tp") or 0), "fp": int(tab.get("fp") or 0),
            "fn": int(tab.get("fn") or 0),
            "precision": tab.get("precision"), "recall": tab.get("recall"),
            "f1": tab.get("f1"),
            "share": {
                "tp": (tab["tp"] / totals["tp"]) if totals["tp"] else None,
                "fp": (tab["fp"] / totals["fp"]) if totals["fp"] else None,
                "fn": (tab["fn"] / totals["fn"]) if totals["fn"] else None,
            },
            "leave_one_out": {**loo_micro,
                              "f1_delta_vs_global": (
                                  (global_f1 - loo_micro["f1"])
                                  if global_f1 is not None and loo_micro["f1"] is not None
                                  else None)},
        })
    global_macro = _mean(f1_values)
    for row, f1 in zip(rows, f1_values):
        others = [value for other, value in zip(rows, f1_values)
                  if other["unit"] != row["unit"]]
        loo_macro = _mean(others)
        row["macro"] = {
            "f1": f1,
            "loo_mean_f1": loo_macro,
            "contribution_to_mean_f1": (
                (global_macro - loo_macro)
                if global_macro is not None and loo_macro is not None else None),
        }
    return {
        "units": [row["unit"] for row in rows],
        "global": global_micro,
        "macro_mean_f1": global_macro,
        "rows": rows,
        "definition": "tab_note_f1 按 (cell,string,fret) 多重集；TP/FP/FN 按 evaluate_measure "
                      "同口径重算（expected 范围 ∩ 非 truth_conflicts 格）。"
                      "contribution = global - leave_one_out。",
    }


def staff_loo(baseline: dict[str, Any]) -> dict[str, Any] | None:
    records = []
    for record in baseline.get("dev") or []:
        staff = (record.get("scores") or {}).get("staff") or {}
        if isinstance(staff, dict) and staff.get("values"):
            records.append(record)
    if not records:
        return None
    keys = ("head_matched", "head_expected", "head_extra",
            "hollow_matched", "hollow_expected",
            "counts_mismatch_bars", "accidental_failed")
    totals = {key: 0 for key in keys}
    for record in records:
        values = record["scores"]["staff"]["values"]
        for key in keys:
            totals[key] += int(values.get(key) or 0)

    def summarize(counts: dict[str, int]) -> dict[str, Any]:
        head_recall = (counts["head_matched"] / counts["head_expected"]
                       if counts["head_expected"] else None)
        hollow_recall = (counts["hollow_matched"] / counts["hollow_expected"]
                         if counts["hollow_expected"] else None)
        return {**counts, "head_recall": head_recall, "hollow_recall": hollow_recall}

    global_summary = summarize(totals)
    rows: list[dict[str, Any]] = []
    for record in records:
        values = record["scores"]["staff"]["values"]
        unit_counts = {key: int(values.get(key) or 0) for key in keys}
        loo_counts = {key: totals[key] - unit_counts[key] for key in keys}
        unit_summary = summarize(unit_counts)
        loo_summary = summarize(loo_counts)
        rows.append({
            "unit": record["unit"],
            **unit_summary,
            "leave_one_out": loo_summary,
            "contribution": {
                "head_recall": (
                    (global_summary["head_recall"] - loo_summary["head_recall"])
                    if global_summary["head_recall"] is not None
                    and loo_summary["head_recall"] is not None else None),
                "head_expected_share": (
                    unit_counts["head_expected"] / totals["head_expected"]
                    if totals["head_expected"] else None),
            },
        })
    return {
        "units": [row["unit"] for row in rows],
        "global": global_summary,
        "rows": rows,
        "definition": "staff truth 微平均：head_recall=Σmatched/Σexpected，"
                      "head_extra/计数不符/临时记号失败为合计；"
                      "hollow_recall 在 expected=0 的单元不参与分母。",
    }


def audit_loo(records: list[dict[str, Any]], key: str) -> dict[str, Any] | None:
    rows = []
    for record in records:
        audit = (record.get("scores") or {}).get("audit") or {}
        summary = audit.get("summary") or {}
        value = summary.get(key)
        if value is None:
            continue
        rows.append((record["unit"], float(value)))
    if not rows:
        return None
    values = [value for _, value in rows]
    global_mean = mean(values) if values else None
    detail = []
    for unit, value in rows:
        others = [other for u, other in rows if u != unit]
        loo_mean = mean(others) if others else None
        detail.append({
            "unit": unit, "value": value, "leave_one_out_mean": loo_mean,
            "contribution": (global_mean - loo_mean
                             if global_mean is not None and loo_mean is not None else None),
        })
    return {"metric": key, "global_mean": global_mean, "rows": detail}


def _composite_pass(values: dict[str, float | int], gates: dict[str, dict[str, Any]],
                    multiplier: float) -> bool | None:
    relevant = [gate for gate in gates if gate in values]
    if not relevant:
        return None
    return all(bool(gate_passes(values[gate], gates[gate]["threshold"],
                                gates[gate]["direction"], multiplier=multiplier))
               for gate in relevant)


def _gate_specs(thresholds: dict[str, Any]) -> dict[str, dict[str, Any]]:
    values = thresholds.get("values") or {}
    return {
        gate: {"threshold": values[gate], "direction": direction}
        for gate, direction in GATE_DIRECTIONS.items() if gate in values
    }


def _select(candidates: list[float], score: dict[float, int | float]) -> float:
    """最大 score；并列优先最接近 1.00（再优先更高乘数，确定性）。"""
    return min(candidates, key=lambda k: (-score[k], abs(k - 1.0), -k))


def gate_selection_baseline(baseline: dict[str, Any],
                            gates: dict[str, dict[str, Any]]) -> dict[str, Any]:
    units = [record for record in _measure_units(baseline)]
    values_by_unit: dict[str, dict[str, float | int]] = {}
    for record in units:
        measured = record["scores"]["measure"].get("measured") or {}
        values_by_unit[record["unit"]] = {
            gate: measured[gate] for gate in gates if measured.get(gate) is not None}
    unit_ids = sorted(values_by_unit)
    passes: dict[str, dict[str, bool]] = {}
    for multiplier in MULTIPLIERS:
        key = f"{multiplier:.2f}"
        passes[key] = {
            unit: bool(_composite_pass(values_by_unit[unit], gates, multiplier))
            for unit in unit_ids}
    pass_count = {key: sum(passes[key].values()) for key in passes}
    global_key = _select(list(MULTIPLIERS), {m: pass_count[f"{m:.2f}"] for m in MULTIPLIERS})
    global_pass = {unit: passes[f"{global_key:.2f}"][unit] for unit in unit_ids}
    per_unit: dict[str, Any] = {}
    for unit in unit_ids:
        passing = [m for m in MULTIPLIERS if passes[f"{m:.2f}"][unit]]
        oracle = min(passing, key=lambda k: (abs(k - 1.0), -k)) if passing else None
        per_unit[unit] = {
            "passing_multipliers": passing,
            "oracle_multiplier": oracle,
            "passes_at_global_optimum": global_pass[unit],
            "differs_from_global_optimum": oracle != global_key,
        }
    loo_rows: list[dict[str, Any]] = []
    for held_out in unit_ids:
        others = [unit for unit in unit_ids if unit != held_out]
        others_count = {
            f"{m:.2f}": sum(1 for unit in others if passes[f"{m:.2f}"][unit])
            for m in MULTIPLIERS}
        selected = _select(MULTIPLIERS,
                           {m: others_count[f"{m:.2f}"] for m in MULTIPLIERS})
        oracle = per_unit[held_out]["oracle_multiplier"]
        loo_rows.append({
            "held_out": held_out,
            "train_units": others,
            "train_pass_counts": others_count,
            "selected_multiplier": selected,
            "held_out_pass": passes[f"{selected:.2f}"][held_out],
            "oracle_multiplier": oracle,
            "oracle_pass": (passes[f"{oracle:.2f}"][held_out]
                            if oracle is not None else None),
            "global_optimum_multiplier": global_key,
            "global_optimum_pass_on_held_out": global_pass[held_out],
            "selection_regret": (
                int(bool(passes[f"{oracle:.2f}"][held_out]))
                - int(passes[f"{selected:.2f}"][held_out])
                if oracle is not None else None),
        })
    return {
        "units": unit_ids,
        "gates": sorted(gates),
        "candidates": list(MULTIPLIERS),
        "passes_by_multiplier": passes,
        "pass_count_by_multiplier": pass_count,
        "global_optimum": {
            "multiplier": global_key,
            "pass_count": pass_count[f"{global_key:.2f}"],
            "passing_units": [unit for unit in unit_ids if global_pass[unit]],
            "failing_units": [unit for unit in unit_ids if not global_pass[unit]],
        },
        "per_unit": per_unit,
        "per_unit_optimum_differs_from_global": [
            unit for unit in unit_ids if per_unit[unit]["differs_from_global_optimum"]],
        "loo": loo_rows,
        "definition": "对全部门槛同时乘 k∈{0.90,0.95,1.00,1.05,1.10}；单元通过=所有可用门"
                      "在 k 下通过。global optimum 最大化通过单元数；逐曲最优=该曲通过的乘数"
                      "中最近 1.0；LOO 在其余曲目上选 k 再作用于留出曲。",
    }


def gate_selection_perturbation(perturbation: dict[str, Any],
                                gates: dict[str, dict[str, Any]]) -> dict[str, Any]:
    records = [record for record in perturbation.get("records") or []
               if record.get("role") == "dev_measure"]
    unit_ids = sorted({record["unit"] for record in records})
    rows_by_unit: dict[str, list[dict[str, Any]]] = {unit: [] for unit in unit_ids}
    for record in records:
        measure = (record.get("scores") or {}).get("measure") or {}
        available = bool(isinstance(measure, dict) and measure.get("available"))
        measured = measure.get("measured") or {} if available else {}
        values = {gate: measured[gate] for gate in gates if measured.get(gate) is not None}
        rows_by_unit[record["unit"]].append({
            "condition": record["condition"], "available": available,
            "values": values, "content_status": measure.get("content_status") if available else None,
        })

    def rate(units: list[str], multiplier: float) -> dict[str, Any]:
        total = passed = measured = 0
        for unit in units:
            for row in rows_by_unit[unit]:
                total += 1
                if not row["available"]:
                    continue
                measured += 1
                if _composite_pass(row["values"], gates, multiplier):
                    passed += 1
        return {
            "records": total, "measured": measured,
            "passed": passed,
            "pass_rate_all": (passed / total) if total else None,
            "pass_rate_measured": (passed / measured) if measured else None,
        }

    per_unit: dict[str, Any] = {}
    for unit in unit_ids:
        rates = {f"{m:.2f}": rate([unit], m) for m in MULTIPLIERS}
        best = max((rates[f"{m:.2f}"]["pass_rate_all"] or 0.0) for m in MULTIPLIERS)
        oracle = _select(MULTIPLIERS,
                         {m: rates[f"{m:.2f}"]["pass_rate_all"] or 0.0
                          for m in MULTIPLIERS})
        per_unit[unit] = {
            "records": len(rows_by_unit[unit]),
            "measured": sum(1 for row in rows_by_unit[unit] if row["available"]),
            "crash_or_unmeasured": sum(1 for row in rows_by_unit[unit] if not row["available"]),
            "pass_rate_all_by_multiplier": {
                key: value["pass_rate_all"] for key, value in rates.items()},
            "oracle_multiplier": oracle,
            "oracle_pass_rate": best,
        }
    global_rates = {m: rate(unit_ids, m) for m in MULTIPLIERS}
    global_opt = _select(MULTIPLIERS,
                         {m: global_rates[m]["pass_rate_all"] or 0.0 for m in MULTIPLIERS})
    loo_rows: list[dict[str, Any]] = []
    for held_out in unit_ids:
        others = [unit for unit in unit_ids if unit != held_out]
        train = {m: rate(others, m) for m in MULTIPLIERS}
        selected = _select(MULTIPLIERS,
                           {m: train[m]["pass_rate_all"] or 0.0 for m in MULTIPLIERS})
        held_rate = rate([held_out], selected)["pass_rate_all"]
        oracle = per_unit[held_out]["oracle_multiplier"]
        oracle_rate = per_unit[held_out]["oracle_pass_rate"]
        global_rate = rate([held_out], global_opt)["pass_rate_all"]
        loo_rows.append({
            "held_out": held_out,
            "train_units": others,
            "train_pass_rate_by_multiplier": {
                f"{m:.2f}": train[m]["pass_rate_all"] for m in MULTIPLIERS},
            "selected_multiplier": selected,
            "held_out_pass_rate": held_rate,
            "oracle_multiplier": oracle,
            "oracle_pass_rate": oracle_rate,
            "global_optimum_multiplier": global_opt,
            "global_optimum_pass_rate_on_held_out": global_rate,
            "selection_regret": (
                oracle_rate - held_rate
                if oracle_rate is not None and held_rate is not None else None),
        })
    return {
        "units": unit_ids,
        "candidates": list(MULTIPLIERS),
        "global_pass_rate_by_multiplier": {
            f"{m:.2f}": global_rates[m] for m in MULTIPLIERS},
        "global_optimum": {
            "multiplier": global_opt,
            **global_rates[global_opt],
        },
        "per_unit": per_unit,
        "per_unit_optimum_differs_from_global": [
            unit for unit in unit_ids
            if per_unit[unit]["oracle_multiplier"] != global_opt],
        "loo": loo_rows,
        "definition": "在全部 dev_measure 扰动记录（含 baseline 条件）上，对全部门槛同乘 k；"
                      "CLI 失败/缺 dump 计为不通过；global optimum 最大化总通过率；"
                      "逐曲最优最大化该曲通过率（并列取最近 1.0）；LOO 在其余曲上选择 k 后"
                      "作用于留出曲；regret=oracle_rate-held_out_rate。",
    }


def robustness_loo(perturbation: dict[str, Any]) -> dict[str, Any] | None:
    records = [record for record in perturbation.get("records") or []
               if record.get("role") == "dev_measure" and record.get("condition") != "baseline"]
    if not records:
        return None
    units = sorted({record["unit"] for record in records})
    per_unit: dict[str, Any] = {}
    for unit in units:
        rows = [record for record in records if record["unit"] == unit]
        measured_rows = []
        for record in rows:
            measure = (record.get("scores") or {}).get("measure") or {}
            if isinstance(measure, dict) and measure.get("available"):
                measured_rows.append(record)
        f1s = [(row["scores"]["measure"].get("tab") or {}).get("f1") for row in measured_rows]
        fabs = [(row["scores"]["measure"].get("measured") or {}).get("fabrication")
                for row in measured_rows]
        coverages = [(row["scores"]["measure"].get("measured") or {}).get("measure_coverage")
                     for row in measured_rows]
        residuals = [((row["scores"].get("audit") or {}).get("summary") or {}).get(
            "unexplained_ink_rate") for row in measured_rows]
        gate_pass = sum(
            1 for row in measured_rows
            if (row["scores"]["measure"] or {}).get("content_status") == "pass")
        per_unit[unit] = {
            "conditions_total": len(rows),
            "measured": len(measured_rows),
            "crashes_or_unmeasured": len(rows) - len(measured_rows),
            "gate_failures": len(measured_rows) - gate_pass,
            "gate_pass_rate_all": gate_pass / len(rows) if rows else None,
            "mean_tab_f1": _mean(f1s),
            "median_tab_f1": _median(f1s),
            "min_tab_f1": _min(f1s),
            "mean_fabrication": _mean(fabs),
            "max_fabrication": max([v for v in fabs if v is not None], default=None),
            "mean_measure_coverage": _mean(coverages),
            "mean_unexplained_ink_rate": _mean(residuals),
            "max_unexplained_ink_rate": max(
                [float(v) for v in residuals if v is not None], default=None),
            "conditions": {
                row["condition"]: {
                    "available": bool(
                        isinstance((row.get("scores") or {}).get("measure"), dict)
                        and (row["scores"]["measure"] or {}).get("available")),
                    "tab_f1": ((row.get("scores") or {}).get("measure") or {}).get(
                        "tab", {}).get("f1") if isinstance(
                        (row.get("scores") or {}).get("measure"), dict) else None,
                    "content_status": ((row.get("scores") or {}).get("measure") or {}).get(
                        "content_status") if isinstance(
                        (row.get("scores") or {}).get("measure"), dict) else None,
                }
                for row in rows
            },
        }
    # 微平均（按测量记录加权）与宏平均（按单元）F1 的 LOO。
    all_f1 = [value for unit in units for value in
              [((record["scores"]["measure"].get("tab") or {}).get("f1"))
               for record in records if record["unit"] == unit
               and isinstance((record.get("scores") or {}).get("measure"), dict)
               and (record["scores"]["measure"] or {}).get("available")]]
    global_micro = _mean(all_f1)
    unit_means = {unit: per_unit[unit]["mean_tab_f1"] for unit in units}
    global_macro = _mean(list(unit_means.values()))
    loo_rows = []
    for unit in units:
        others_f1 = [value for other in units if other != unit for value in
                     [((record["scores"]["measure"].get("tab") or {}).get("f1"))
                      for record in records if record["unit"] == other
                      and isinstance((record.get("scores") or {}).get("measure"), dict)
                      and (record["scores"]["measure"] or {}).get("available")]]
        loo_micro = _mean(others_f1)
        loo_macro = _mean([value for other, value in unit_means.items() if other != unit])
        loo_rows.append({
            "held_out": unit,
            "loo_micro_mean_f1": loo_micro,
            "micro_contribution": (global_micro - loo_micro
                                   if global_micro is not None and loo_micro is not None else None),
            "loo_macro_mean_f1": loo_macro,
            "macro_contribution": (global_macro - loo_macro
                                   if global_macro is not None and loo_macro is not None else None),
        })
    return {
        "units": units,
        "excluded_conditions": ["baseline"],
        "per_unit": per_unit,
        "micro_mean_f1": global_micro,
        "macro_mean_f1": global_macro,
        "loo": loo_rows,
        "definition": "仅扰动条件（不含 baseline）；mean_tab_f1 只对产出 measure dump 的"
                      "记录求均值；gate_pass_rate_all 把 CLI 失败/缺 dump 计为失败；"
                      "micro 按记录、macro 按单元。",
    }


def compute_loo(baseline: dict[str, Any],
                perturbation: dict[str, Any] | None = None,
                thresholds: dict[str, Any] | None = None) -> dict[str, Any]:
    thresholds = thresholds or thresholds_info()
    gates = _gate_specs(thresholds)
    result: dict[str, Any] = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_loo",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "thresholds": {"path": thresholds.get("path"),
                       "sha256": thresholds.get("sha256"),
                       "values": thresholds.get("values")},
        "baseline": {
            "tab_micro": tab_loo(baseline),
            "staff_micro": staff_loo(baseline),
            "gate_threshold_selection": gate_selection_baseline(baseline, gates),
            "audit_unexplained_ink_rate": audit_loo(
                list(baseline.get("dev") or []), "unexplained_ink_rate"),
        },
        "holdout": {
            "audit_unexplained_ink_rate": audit_loo(
                list(baseline.get("holdout") or []), "unexplained_ink_rate"),
            "audit_explained_coverage": audit_loo(
                list(baseline.get("holdout") or []), "explained_coverage"),
            "note": "holdout 无可用 accuracy truth：audit truth 已 skipped；da_shi stitch truth "
                    "为旧 video_row、当前 manifest 为 ordered_sequence（见 baseline.json "
                    "truth_assessment）。这里只做 audit 残差的 LOO 观测量。",
        },
    }
    if perturbation is not None:
        result["perturbation"] = {
            "robustness": robustness_loo(perturbation),
            "gate_threshold_selection": gate_selection_perturbation(
                perturbation, gates),
        }
    return result


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 leave-one-out analysis (read-only)")
    parser.add_argument("--baseline", default=str(ARCHIVE_DIR / "baseline.json"))
    parser.add_argument("--perturbation", default=str(ARCHIVE_DIR / "perturbation.json"))
    parser.add_argument("--result", default=str(DEFAULT_RESULT_DIR / "loo.json"))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    baseline = json.loads(_resolve(args.baseline).read_text(encoding="utf-8"))
    perturbation_path = _resolve(args.perturbation)
    perturbation = (json.loads(perturbation_path.read_text(encoding="utf-8"))
                    if perturbation_path.is_file() else None)
    result = compute_loo(baseline, perturbation)
    target = write_json(reject_archive_output(_resolve(args.result)), result)
    tab = (result["baseline"].get("tab_micro") or {})
    print(f"[loo] wrote {display_path(target)}; tab_units={tab.get('units')} "
          f"global_f1={(tab.get('global') or {}).get('f1')} "
          f"perturbation={'yes' if perturbation is not None else 'no'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
