"""RESCUE-1 消融协议：用内部 env `AIAOMR_RESCUE_ABLATION` 跑 baseline5 / C3 12 / holdout3。

只读生产阈值；每个变体只通过 CLI 子进程 env 注入（显式 stub 回放，离线，不写真实网络）；
默认变体不注入 env（验证默认行为/字节不变）。输出只写 `--out-root`（默认 build/tmp/rescue1/runs）
与 `--result`；不修改 assessment 语料/golden。

用法（仓库根）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/rescue_ablation.py \
        --out-root build/tmp/rescue1/runs \
        --variants default all head.rescue.solid_interior \
        --result build/tmp/rescue1/rescue_ablation.json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Any

try:
    from common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, ROOT, display_path, exe_info, find_unit,
        git_state, reset_dir, run_cli_measure, score_run, thresholds_info, utc_now,
        write_json,
    )
except ImportError:  # pragma: no cover - 包方式导入
    from .common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, ROOT, display_path, exe_info, find_unit,
        git_state, reset_dir, run_cli_measure, score_run, thresholds_info, utc_now,
        write_json,
    )

ENV_NAME = "AIAOMR_RESCUE_ABLATION"
DEFAULT_EXE = ROOT / "build" / "ninja" / "src" / "cli" / "aiaomr.exe"
C3_INPUTS = ROOT / "build" / "tmp" / "c3" / "full" / "perturb_inputs"

# 与 PX-1 validate.py / calibration 固定矩阵一致：baseline5、C3 12 代表、holdout3。
BASELINE_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery", "hanabi")
C3_CONDITIONS = (
    ("kletka", "P", "contrast_p10"), ("kletka", "P", "scale_140"),
    ("kletka", "P", "screenshot_070_q70"), ("staff_gallery", "P", "contrast_p10"),
    ("staff_gallery", "P", "noise_sigma8"), ("hanabi", "V", "crop_in_2px"),
    ("hanabi", "V", "shift_x_p8"), ("hanabi", "V", "rotate_p2deg"),
    ("hanabi", "V", "noise_sigma8"), ("old_man_and_sea", "P", "shift_y_p8"),
    ("old_man_and_sea", "P", "screenshot_070_q70"),
    ("old_man_and_sea", "P", "rotate_p2deg"),
)
HOLDOUT_UNITS = ("da_shi_sui_xiong_kou", "stay_with_me", "yuai")
SUITES = ("baseline", "c3", "holdout")
SELECTED_METRICS = (
    "tab_note_f1", "rest_glyph_f1", "rest_coverage", "rest_cell_exact", "rest_fabrication",
    "rest_tab_clear", "whole_half_confusion", "rest_abstain_rate", "abstain_rate",
    "tab_column_order_ok", "measure_coverage", "fabrication", "fatal_free", "crop_ok",
    "tab_tie_notes", "tab_slide_notes", "audit_uncovered_ratio_max",
)


def variant_spec(name: str) -> str:
    """变体名 → env 值：default 不注入；all/rescue/guards 原样；其它按逗号 token 列表。"""
    if name.strip().lower() == "default":
        return ""
    return name.strip()


def run_key(suite: str, unit: str, condition: str) -> str:
    return f"{suite}/{unit}/{condition}"


def matrix_for(suites: list[str] | tuple[str, ...]) -> list[dict[str, str]]:
    """返回固定矩阵 run 描述（纯函数，便于自测）。"""
    runs: list[dict[str, str]] = []
    if "baseline" in suites:
        runs += [{"suite": "baseline", "unit": unit, "condition": "baseline"}
                 for unit in BASELINE_UNITS]
    if "c3" in suites:
        runs += [{"suite": "c3", "unit": unit, "condition": cond}
                 for unit, _cls, cond in C3_CONDITIONS]
    if "holdout" in suites:
        runs += [{"suite": "holdout", "unit": unit, "condition": "baseline"}
                 for unit in HOLDOUT_UNITS]
    return runs


def _run_dir(out_root: Path, variant: str, entry: dict[str, str]) -> Path:
    base = out_root / variant / entry["suite"] / entry["unit"]
    if entry["suite"] == "c3":
        return base / entry["condition"]
    return base


def _images_fixed(unit: Any) -> list[Path]:
    return [Path(p) for p in unit.images]


def _images_c3(unit_id: str, condition: str, c3_inputs: Path) -> list[Path]:
    directory = c3_inputs / unit_id / condition
    images = sorted(directory.glob("*.png"))
    if not images:
        raise FileNotFoundError(f"missing C3 perturb inputs: {directory}")
    return images


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def _sha256(path: Path) -> str | None:
    try:
        return hashlib.sha256(path.read_bytes()).hexdigest()
    except OSError:
        return None


def trace_counts(dump_dir: Path) -> dict[str, dict[str, int]]:
    """聚合 head/rest decision trace：attempts/passed/accepted/hits(=passed&&accepted)。"""
    counts: dict[str, dict[str, int]] = {}
    for relative in ("staff/head_decision_trace.json", "measure/rest_decision_trace.json"):
        data = _read_json(dump_dir / relative)
        if not isinstance(data, dict):
            continue
        for cell in data.get("cells") or []:
            for entry in cell.get("decision_trace") or []:
                rule = str(entry.get("rule_id", ""))
                row = counts.setdefault(
                    rule, {"attempts": 0, "passed": 0, "accepted": 0, "hits": 0})
                row["attempts"] += 1
                if entry.get("passed"):
                    row["passed"] += 1
                if entry.get("accepted"):
                    row["accepted"] += 1
                if entry.get("passed") and entry.get("accepted"):
                    row["hits"] += 1
    return counts


def selected_metrics(scores: dict[str, Any]) -> dict[str, Any]:
    measure = scores.get("measure")
    if not isinstance(measure, dict) or not measure.get("available"):
        return {}
    metrics = measure.get("metrics") or {}
    out: dict[str, Any] = {}
    for name in SELECTED_METRICS:
        metric = metrics.get(name)
        out[name] = metric.get("value") if isinstance(metric, dict) else metric
    return out


def collect_structure(dump_dir: Path) -> dict[str, Any]:
    """从 dump 读结构计数：staff 符头/空心，rest 分类/full_bar，skeleton，trace。"""
    staff = _read_json(dump_dir / "staff" / "staff.json") or {}
    staff_summary = staff.get("summary") or {}
    staff_cells = staff.get("cells") or []
    hollow = sum(
        1 for cell in staff_cells for head in (cell.get("noteheads") or [])
        if head.get("fill") == "hollow")
    rests_data = _read_json(dump_dir / "measure" / "rests.json") or {}
    by_kind: dict[str, int] = {}
    total = 0
    full_bar = 0
    for cell in rests_data.get("rests") or []:
        for rest in cell.get("rests") or []:
            kind = str(rest.get("kind", "unknown"))
            by_kind[kind] = by_kind.get(kind, 0) + 1
            total += 1
            if rest.get("full_bar"):
                full_bar += 1
    skeleton = _read_json(dump_dir / "skeleton" / "skeleton.json") or {}
    return {
        "staff": {
            "noteheads": staff_summary.get("noteheads"),
            "hollow": hollow,
            "stems": staff_summary.get("stems"),
            "flags": staff_summary.get("flags"),
            "cells": staff_summary.get("cells"),
            "summary": staff_summary,
        },
        "rests": {"total": total, "by_kind": dict(sorted(by_kind.items())), "full_bar": full_bar},
        "skeleton": {
            "systems": len(skeleton.get("systems") or []),
            "measures": len(skeleton.get("measures") or []),
            "pages": len({int(s.get("page", 0) or 0) for s in skeleton.get("systems") or []}),
            "warnings": len(skeleton.get("warnings") or []),
        },
        "trace": trace_counts(dump_dir),
    }


def _dump_files(out_dir: Path) -> dict[str, Path]:
    files: dict[str, Path] = {}
    for path in sorted(out_dir.rglob("*")):
        if not path.is_file():
            continue
        relative = path.relative_to(out_dir).as_posix()
        if relative.startswith("dump/") or relative.endswith(".gp5"):
            files[relative] = path
    return files


def _stable_json(path: Path) -> Any:
    def strip(value: Any) -> Any:
        if isinstance(value, dict):
            return {key: strip(item) for key, item in value.items()
                    if key != "duration_ms" and not key.endswith("_ms")}
        if isinstance(value, list):
            return [strip(item) for item in value]
        return value
    return strip(_read_json(path))


def diff_outputs(base_dir: Path, var_dir: Path) -> dict[str, Any]:
    """比较两版 measure 产物（dump + GP5）；purify/report.json 只忽略计时字段。"""
    base_files = _dump_files(base_dir)
    var_files = _dump_files(var_dir)
    diff: list[str] = []
    for name in sorted(set(base_files) - set(var_files)):
        diff.append(f"missing:{name}")
    for name in sorted(set(var_files) - set(base_files)):
        diff.append(f"extra:{name}")
    for name in sorted(set(base_files) & set(var_files)):
        left, right = base_files[name], var_files[name]
        if name == "dump/purify/report.json":
            if _stable_json(left) != _stable_json(right):
                diff.append(name)
        elif left.read_bytes() != right.read_bytes():
            diff.append(name)
    return {"identical": not diff, "n_diff": len(diff), "diff_files": diff}


def collect_run_metrics(entry: dict[str, str], out_dir: Path, run: dict[str, Any],
                        scores: dict[str, Any]) -> dict[str, Any]:
    dump_dir = out_dir / "dump"
    structure = collect_structure(dump_dir)
    measure = scores.get("measure") or {}
    staff_eval = scores.get("staff") or None
    return {
        "key": run_key(entry["suite"], entry["unit"], entry["condition"]),
        "suite": entry["suite"],
        "unit": entry["unit"],
        "condition": entry["condition"],
        "out_dir": display_path(out_dir),
        "run": {
            "exit_code": run.get("exit_code"),
            "timed_out": run.get("timed_out"),
            "duration_ms": run.get("duration_ms"),
            "stderr_tail": run.get("stderr_tail") or [],
            "env_extra": run.get("env_extra") or {},
        },
        "hashes": {
            "staff.json": _sha256(dump_dir / "staff" / "staff.json"),
            "rests.json": _sha256(dump_dir / "measure" / "rests.json"),
            "measure.json": _sha256(dump_dir / "measure" / "measure.json"),
            "audit.json": _sha256(dump_dir / "measure" / "audit.json"),
            "head_decision_trace.json": _sha256(dump_dir / "staff" / "head_decision_trace.json"),
            "rest_decision_trace.json": _sha256(
                dump_dir / "measure" / "rest_decision_trace.json"),
            "skeleton.json": _sha256(dump_dir / "skeleton" / "skeleton.json"),
            "gp5": {path.name: _sha256(path)
                    for path in sorted(out_dir.glob("*.gp5"))},
        },
        "measure": {
            "available": bool(measure.get("available")),
            "content_status": measure.get("content_status"),
            "gate_failures": measure.get("gate_failures") or [],
            "gate_pending": measure.get("gate_pending") or [],
            "tab_f1": (measure.get("tab") or {}).get("f1"),
            "metrics": selected_metrics(scores),
        },
        "staff_eval": {
            "status": staff_eval.get("status"),
            "values": staff_eval.get("values") or {},
            "failures": staff_eval.get("failures") or [],
        } if isinstance(staff_eval, dict) else None,
        "structure": structure,
        "errors": scores.get("errors") or [],
    }


def _delta_count(base: Any, variant: Any) -> int | None:
    if isinstance(base, (int, float)) and isinstance(variant, (int, float)):
        return int(variant - base)
    return None


def summarize_variant(base_runs: dict[str, Any], variant_runs: dict[str, Any],
                      base_dirs: dict[str, Path], var_dirs: dict[str, Path]) -> dict[str, Any]:
    """对照 default：逐 run 输出差异 + 聚合丢失（面向 keep/fold/delete 证据表）。"""
    rows: list[dict[str, Any]] = []
    trace_rules: dict[str, dict[str, int]] = {}
    for key, base in base_runs.items():
        other = variant_runs.get(key)
        if other is None:
            continue
        trace_delta: dict[str, Any] = {}
        for rule in sorted(set(base["structure"]["trace"]) | set(other["structure"]["trace"])):
            b = base["structure"]["trace"].get(
                rule, {"attempts": 0, "passed": 0, "accepted": 0, "hits": 0})
            v = other["structure"]["trace"].get(
                rule, {"attempts": 0, "passed": 0, "accepted": 0, "hits": 0})
            delta = {field: v[field] - b[field] for field in b}
            if any(delta.values()):
                trace_delta[rule] = {"base": b, "variant": v, "delta": delta}
            agg = trace_rules.setdefault(rule, {field: 0 for field in b})
            for field in b:
                agg[field] += v[field] - b[field]
        diff = diff_outputs(base_dirs[key], var_dirs[key])
        rows.append({
            "key": key,
            "identical": diff["identical"],
            "diff_files": diff["diff_files"],
            "base": base,
            "variant": other,
            "trace_delta": trace_delta,
            "delta": {
                "noteheads": _delta_count(base["structure"]["staff"]["noteheads"],
                                          other["structure"]["staff"]["noteheads"]),
                "hollow": _delta_count(base["structure"]["staff"]["hollow"],
                                       other["structure"]["staff"]["hollow"]),
                "rests_total": _delta_count(base["structure"]["rests"]["total"],
                                            other["structure"]["rests"]["total"]),
                "full_bar": _delta_count(base["structure"]["rests"]["full_bar"],
                                         other["structure"]["rests"]["full_bar"]),
                "staff_head_matched": _delta_count(
                    (base.get("staff_eval") or {}).get("values", {}).get("head_matched"),
                    (other.get("staff_eval") or {}).get("values", {}).get("head_matched")),
                "staff_hollow_matched": _delta_count(
                    (base.get("staff_eval") or {}).get("values", {}).get("hollow_matched"),
                    (other.get("staff_eval") or {}).get("values", {}).get("hollow_matched")),
                "tab_f1_changed": base["measure"].get("tab_f1") != other["measure"].get("tab_f1"),
                "gate_failures_changed": base["measure"].get("gate_failures")
                != other["measure"].get("gate_failures"),
            },
        })
    changed = [row for row in rows if not row["identical"]]
    return {
        "n_runs": len(rows),
        "n_diff_runs": len(changed),
        "changed_keys": [row["key"] for row in changed],
        "trace_diff": {rule: entry for rule, entry in sorted(trace_rules.items())
                       if any(entry.values())},
        "rows": rows,
    }


def _print_variant(name: str, summary: dict[str, Any], base_runs: dict[str, Any],
                   variant_runs: dict[str, Any]) -> None:
    def total(runs: dict[str, Any], *path: str) -> int:
        value = 0
        for record in runs.values():
            node: Any = record
            for part in path:
                node = (node or {}).get(part) if isinstance(node, dict) else None
            value += int(node or 0)
        return value

    exits_bad = [key for key, rec in variant_runs.items() if rec["run"]["exit_code"] not in (0, None)]
    print(f"[{name}] runs={summary['n_runs']} diff_runs={summary['n_diff_runs']} "
          f"exit_nonzero={len(exits_bad)}", flush=True)
    counts = (
        ("noteheads", ("structure", "staff", "noteheads")),
        ("hollow", ("structure", "staff", "hollow")),
        ("rests", ("structure", "rests", "total")),
        ("full_bar", ("structure", "rests", "full_bar")),
    )
    for label, path in counts:
        base_total, var_total = total(base_runs, *path), total(variant_runs, *path)
        print(f"  {label}: {base_total} -> {var_total} ({var_total - base_total:+d})", flush=True)
    kinds = sorted({kind for rec in base_runs.values()
                    for kind in rec["structure"]["rests"]["by_kind"]}
                   | {kind for rec in variant_runs.values()
                      for kind in rec["structure"]["rests"]["by_kind"]})
    parts = []
    for kind in kinds:
        base_kind = sum(rec["structure"]["rests"]["by_kind"].get(kind, 0)
                        for rec in base_runs.values())
        var_kind = sum(rec["structure"]["rests"]["by_kind"].get(kind, 0)
                       for rec in variant_runs.values())
        if base_kind != var_kind:
            parts.append(f"{kind} {base_kind}->{var_kind} ({var_kind - base_kind:+d})")
    if parts:
        print("  rests_by_kind: " + ", ".join(parts), flush=True)
    heads_base = sum(int((rec.get("staff_eval") or {}).get("values", {}).get("head_matched", 0) or 0)
                     for rec in base_runs.values())
    heads_exp = sum(int((rec.get("staff_eval") or {}).get("values", {}).get("head_expected", 0) or 0)
                    for rec in base_runs.values())
    heads_var = sum(int((rec.get("staff_eval") or {}).get("values", {}).get("head_matched", 0) or 0)
                    for rec in variant_runs.values())
    print(f"  staff_truth heads: {heads_base}/{heads_exp} -> {heads_var}/{heads_exp}", flush=True)
    if summary["trace_diff"]:
        trace_parts = []
        for rule, delta in summary["trace_diff"].items():
            trace_parts.append(
                f"{rule} acc{delta['accepted']:+d} pass{delta['passed']:+d} att{delta['attempts']:+d}")
        print("  trace_delta: " + "; ".join(trace_parts), flush=True)
    tab_changed = [row["key"] for row in summary["rows"] if row["delta"]["tab_f1_changed"]]
    gate_changed = [row["key"] for row in summary["rows"] if row["delta"]["gate_failures_changed"]]
    if tab_changed:
        print("  tab_f1_changed: " + ", ".join(tab_changed), flush=True)
    if gate_changed:
        print("  gate_failures_changed: " + ", ".join(gate_changed), flush=True)


def run_variant(variant: str, entries: list[dict[str, str]], *, exe: Path, out_root: Path,
                c3_inputs: Path, timeout: int, resume: bool,
                thresholds: dict[str, Any]) -> tuple[dict[str, Any], dict[str, Path]]:
    spec = variant_spec(variant)
    env_extra = {ENV_NAME: spec} if spec else None
    records: dict[str, Any] = {}
    dirs: dict[str, Path] = {}
    base_out = out_root / variant
    base_out.mkdir(parents=True, exist_ok=True)
    for entry in entries:
        unit = find_unit(entry["unit"])
        out_dir = _run_dir(out_root, variant, entry)
        key = run_key(entry["suite"], entry["unit"], entry["condition"])
        metrics_path = out_dir / "rescue_metrics.json"
        if resume and metrics_path.is_file():
            record = _read_json(metrics_path)
            if isinstance(record, dict) and record.get("key") == key:
                records[key] = record
                dirs[key] = out_dir
                print(f"[{variant}] resume {key}", flush=True)
                continue
        images = (sorted(_images_c3(entry["unit"], entry["condition"], c3_inputs))
                  if entry["suite"] == "c3" else _images_fixed(unit))
        until = "write" if entry["suite"] == "baseline" else "measure"
        reset_dir(out_dir, BUILD_TMP)
        try:
            run = run_cli_measure(
                unit, images, out_dir, exe=exe, timeout=timeout, dump_level="json",
                allowed_root=BUILD_TMP, until=until, env_extra=env_extra)
        except Exception as exc:  # noqa: BLE001 - 记录失败，不丢 run
            run = {"exit_code": None, "timed_out": False, "duration_ms": None,
                   "stderr_tail": [f"run_cli_measure: {type(exc).__name__}: {exc}"],
                   "env_extra": env_extra or {}, "events": []}
        scores = score_run(unit, out_dir, run, evaluate_staff=(entry["suite"] != "c3"),
                           thresholds=thresholds)
        record = collect_run_metrics(entry, out_dir, run, scores)
        metrics_path.write_text(json.dumps(record, ensure_ascii=False), encoding="utf-8")
        records[key] = record
        dirs[key] = out_dir
        print(f"[{variant}] {key} exit={run.get('exit_code')} "
              f"tab_f1={(record['measure'] or {}).get('tab_f1')} "
              f"staff={(record.get('staff_eval') or {}).get('status')} "
              f"ms={run.get('duration_ms')}", flush=True)
    return records, dirs


def load_variant(variant: str, entries: list[dict[str, str]],
                 out_root: Path) -> tuple[dict[str, Any], dict[str, Path]]:
    """复用已跑完的变体（只读每 run 的 rescue_metrics.json；不重跑 CLI）。"""
    records: dict[str, Any] = {}
    dirs: dict[str, Path] = {}
    for entry in entries:
        out_dir = _run_dir(out_root, variant, entry)
        path = out_dir / "rescue_metrics.json"
        record = _read_json(path) if path.is_file() else None
        key = run_key(entry["suite"], entry["unit"], entry["condition"])
        if not isinstance(record, dict) or record.get("key") != key:
            raise FileNotFoundError(f"missing reusable run: {path}")
        records[key] = record
        dirs[key] = out_dir
    return records, dirs


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--variants", nargs="+", default=["default"])
    parser.add_argument("--suites", nargs="+", default=list(SUITES), choices=list(SUITES))
    parser.add_argument("--out-root", default=str(BUILD_TMP / "rescue1" / "runs"))
    parser.add_argument("--exe", default=str(DEFAULT_EXE))
    parser.add_argument("--c3-inputs", default=str(C3_INPUTS))
    parser.add_argument("--result", default="")
    parser.add_argument("--timeout", type=int, default=1800)
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--reuse-default", action="store_true",
                        help="复用 out-root/default 已有 rescue_metrics.json 作对照，不重跑 default")
    args = parser.parse_args(argv)
    exe = Path(args.exe)
    if not exe.is_file():
        print(f"missing exe: {exe}", file=sys.stderr)
        return 2
    out_root = Path(args.out_root)
    out_root = out_root if out_root.is_absolute() else (ROOT / out_root).resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    thresholds = thresholds_info()["values"]
    entries = matrix_for(args.suites)
    base_name = "default"
    if args.reuse_default:
        all_variants = list(dict.fromkeys(args.variants))
        all_runs = {base_name: {}}
        all_dirs = {base_name: {}}
        all_runs[base_name], all_dirs[base_name] = load_variant(base_name, entries, out_root)
    else:
        all_variants = list(dict.fromkeys([base_name, *args.variants]))
        all_runs = {}
        all_dirs = {}
    for variant in all_variants:
        runs, dirs = run_variant(
            variant, entries, exe=exe, out_root=out_root, c3_inputs=Path(args.c3_inputs),
            timeout=args.timeout, resume=args.resume, thresholds=thresholds)
        all_runs[variant] = runs
        all_dirs[variant] = dirs
    base_runs = all_runs[base_name]
    result: dict[str, Any] = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "rescue_ablation",
        "generated_at": utc_now(),
        "git": git_state(),
        "exe": exe_info(exe),
        "env_name": ENV_NAME,
        "suites": list(args.suites),
        "matrix": entries,
        "variants": {name: {"spec": variant_spec(name), "runs": runs}
                     for name, runs in all_runs.items()},
        "comparison": {},
    }
    for variant, runs in all_runs.items():
        if variant == base_name:
            continue
        summary = summarize_variant(base_runs, runs, all_dirs[base_name], all_dirs[variant])
        result["comparison"][variant] = summary
        _print_variant(variant, summary, base_runs, runs)
    if base_name in all_runs:
        _print_variant(base_name, {"n_runs": len(base_runs), "n_diff_runs": 0, "changed_keys": [],
                                   "trace_diff": {}, "rows": []}, base_runs, base_runs)
    if args.result:
        write_json(Path(args.result), result)
        print(f"wrote {args.result}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
