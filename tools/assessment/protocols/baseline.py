"""C3 baseline：在当前 exe 上逐单元跑 measure，记录逐曲指标/truth/hash，供 LOO 与敏感性使用。

只读：不改生产代码/阈值/默认判定；每次运行写到 ``build/tmp/c3/<run>/baseline_out``。

用法（仓库根）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/baseline.py \
        --dev-units kletka night_dancer old_man_and_sea staff_gallery hanabi \
        --holdout-units da_shi_sui_xiong_kou stay_with_me yuai \
        --out-root build/tmp/c3/pilot \
        --result build/tmp/c3/results/baseline.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

try:
    from common import (
        BUILD_TMP, DEFAULT_DEV_UNITS, DEFAULT_HOLDOUT_UNITS, DEFAULT_OUT_ROOT,
        DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, UnitInfo, display_path,
        exe_info, find_unit, git_state, harness_rows, input_hashes, library_versions,
        load_units, reject_archive_output, reset_dir, run_cli_measure, score_run,
        thresholds_info, utc_now, write_json,
    )
except ImportError:  # pragma: no cover - 包方式导入
    from .common import (
        BUILD_TMP, DEFAULT_DEV_UNITS, DEFAULT_HOLDOUT_UNITS, DEFAULT_OUT_ROOT,
        DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, UnitInfo, display_path,
        exe_info, find_unit, git_state, harness_rows, input_hashes, library_versions,
        load_units, reject_archive_output, reset_dir, run_cli_measure, score_run,
        thresholds_info, utc_now, write_json,
    )


def _resolve(path_text: str) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _truth_meta(unit: UnitInfo) -> dict[str, Any]:
    meta: dict[str, Any] = {
        "measure_expected": None,
        "staff_truth": None,
        "audit_truth": unit.audit_truth_path.is_file(),
        "stitch_truth": unit.stitch_truth_path.is_file(),
        "stitch_domain": unit.stitch_domain,
    }
    if unit.has_measure_expected:
        meta["measure_expected"] = display_path(unit.measure_expected_path)
        expected = json.loads(unit.measure_expected_path.read_text(encoding="utf-8"))
        meta["measure_expected_meta"] = {
            "gated": bool(expected.get("gated")),
            "record_only": bool(expected.get("record_only")),
            "truth_scope": expected.get("truth_scope"),
            "cells": len(expected.get("cells") or []),
            "truth_conflicts": (expected.get("truth_conflicts") or {}).get("cells") or [],
        }
    if unit.has_staff_truth:
        meta["staff_truth"] = display_path(
            unit.path / str(unit.staff_truth_meta.get("truth")))
    return meta


def _truth_assessment(unit: UnitInfo, rows: list[dict[str, Any]]) -> dict[str, Any]:
    """holdout truth 的可用性判定：audit truth 已 skipped；stitch truth 可能因模式切换陈旧。"""
    audit_row = next((row for row in rows if row.get("kind") == "audit"), None)
    stitch_row = next((row for row in rows if row.get("kind") == "stitch"), None)
    assessment: dict[str, Any] = {
        "audit": None,
        "stitch": None,
    }
    if audit_row is not None:
        assessment["audit"] = {
            "truth_present": bool(audit_row.get("truth_present")),
            "scorable": not bool(audit_row.get("skipped")),
            "skipped": bool(audit_row.get("skipped")),
            "reason": audit_row.get("reason"),
            "truth_annotations_skipped": audit_row.get("truth_annotations_skipped"),
            "normalized": audit_row.get("normalized"),
            "truth_sha256": audit_row.get("truth_sha256"),
            "dump_sha256": audit_row.get("dump_sha256"),
        }
    if stitch_row is not None:
        truth_path = unit.stitch_truth_path
        truth_domain = None
        expected_unique = None
        if truth_path.is_file():
            truth = json.loads(truth_path.read_text(encoding="utf-8"))
            truth_domain = truth.get("domain")
            expected_unique = truth.get("expected_unique_rows")
        manifest_mode = unit.stitch_domain
        comparable = not (truth_domain == "V_row" and manifest_mode != "video_row")
        assessment["stitch"] = {
            "truth_present": bool(stitch_row.get("truth_present")),
            "truth_domain": truth_domain,
            "truth_expected_unique_rows": expected_unique,
            "manifest_stitch_domain": manifest_mode,
            "comparable": comparable,
            "reason": (None if comparable else
                       "truth 标注为 video_row（旧行模式）；当前 manifest 显式 "
                       f"stitch_domain={manifest_mode!r}（A1 后按页序拼接），"
                       "row_* observation 语义不再匹配；该行只作原始记录，不作准确率"),
            "raw": stitch_row,
        }
    return assessment


def run_baseline(*, dev_units: list[str] | tuple[str, ...] = DEFAULT_DEV_UNITS,
                 holdout_units: list[str] | tuple[str, ...] = DEFAULT_HOLDOUT_UNITS,
                 out_root: Path | str = DEFAULT_OUT_ROOT / "pilot",
                 exe: Path | str | None = None,
                 timeout: int = 300,
                 verbose: bool = True) -> dict[str, Any]:
    out_root = Path(out_root)
    out_root = out_root if out_root.is_absolute() else (ROOT / out_root).resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    thresholds = thresholds_info()
    thresholds_values = dict(thresholds["values"])
    exe_path = Path(exe) if exe else None
    exe_before = exe_info(exe_path)

    dev_records: list[dict[str, Any]] = []
    for unit_id in dev_units:
        unit = find_unit(unit_id)
        out_dir = reset_dir(out_root / "baseline_out" / unit_id, BUILD_TMP)
        run = run_cli_measure(unit, unit.images, out_dir, exe=exe_path,
                              timeout=timeout, dump_level="eval")
        scores = score_run(unit, out_dir, run, evaluate_staff=True,
                           thresholds=thresholds_values)
        rows = harness_rows(unit, out_dir / "dump")
        record = {
            "unit": unit_id, "class": unit.cls, "split": unit.split,
            "mode": "baseline", "truth": _truth_meta(unit),
            "inputs": input_hashes(unit),
            "out_dir": display_path(out_dir),
            "run": {key: run.get(key) for key in (
                "command", "exit_code", "duration_ms", "timed_out",
                "stdout_path", "stderr_path", "events_end", "stderr_tail")},
            "scores": scores,
            "harness_rows": rows,
        }
        dev_records.append(record)
        if verbose:
            m = scores.get("measure") or {}
            tab = m.get("tab") if isinstance(m, dict) else None
            staff = scores.get("staff") or {}
            print(f"[baseline] dev {unit_id}: exit={run.get('exit_code')} "
                  f"measure={m.get('content_status') if isinstance(m, dict) else None} "
                  f"tab_f1={tab.get('f1') if isinstance(tab, dict) else None} "
                  f"staff={staff.get('status')} duration_ms={run.get('duration_ms')}",
                  file=sys.stderr)

    holdout_records: list[dict[str, Any]] = []
    for unit_id in holdout_units:
        unit = find_unit(unit_id)
        out_dir = reset_dir(out_root / "baseline_out" / unit_id, BUILD_TMP)
        run = run_cli_measure(unit, unit.images, out_dir, exe=exe_path,
                              timeout=timeout, dump_level="json")
        scores = score_run(unit, out_dir, run, evaluate_staff=True,
                           thresholds=thresholds_values)
        rows = harness_rows(unit, out_dir / "dump")
        record = {
            "unit": unit_id, "class": unit.cls, "split": unit.split,
            "mode": "baseline_holdout", "truth": _truth_meta(unit),
            "inputs": input_hashes(unit),
            "out_dir": display_path(out_dir),
            "run": {key: run.get(key) for key in (
                "command", "exit_code", "duration_ms", "timed_out",
                "stdout_path", "stderr_path", "events_end", "stderr_tail")},
            "scores": scores,
            "harness_rows": rows,
            "truth_assessment": _truth_assessment(unit, rows),
        }
        holdout_records.append(record)
        if verbose:
            audit = record["truth_assessment"].get("audit") or {}
            stitch = record["truth_assessment"].get("stitch") or {}
            print(f"[baseline] holdout {unit_id}: exit={run.get('exit_code')} "
                  f"audit_skipped={audit.get('skipped')} "
                  f"stitch_present={stitch.get('truth_present')} "
                  f"stitch_comparable={stitch.get('comparable')} "
                  f"duration_ms={run.get('duration_ms')}", file=sys.stderr)

    exe_after = exe_info(exe_path)
    return {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_baseline",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "exe": exe_before,
        "exe_sha256_after": exe_after.get("sha256"),
        "exe_stable": exe_before.get("sha256") == exe_after.get("sha256"),
        "libraries": library_versions(),
        "thresholds": thresholds,
        "parameters": {
            "until": "measure",
            "dev_dump_level": "eval",
            "holdout_dump_level": "json",
            "deterministic": "not_run_single_pass",
            "staff_truth_for_geometry_changing_conditions": "skipped",
            "note": "run --until measure --dump（class-hint，跳过 AI）；与 assessment "
                    "--until write 的 measure/skeleton/staff/rests/audit dump 逐字节一致"
                    "（kletka pilot 对拍；purify/report.json 仅 duration_ms 不同）",
        },
        "dev": dev_records,
        "holdout": holdout_records,
    }


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 baseline runs (read-only)")
    parser.add_argument("--dev-units", nargs="+", default=list(DEFAULT_DEV_UNITS))
    # nargs="*"：允许显式 `--holdout-units`（空列表）只跑 dev 子集（C3 B6 续跑用）。
    parser.add_argument("--holdout-units", nargs="*", default=list(DEFAULT_HOLDOUT_UNITS))
    parser.add_argument("--out-root", default=str(DEFAULT_OUT_ROOT / "pilot"))
    parser.add_argument("--result", default=str(DEFAULT_RESULT_DIR / "baseline.json"))
    parser.add_argument("--exe", default=None)
    parser.add_argument("--timeout", type=int, default=300)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    result = run_baseline(
        dev_units=args.dev_units, holdout_units=args.holdout_units,
        out_root=_resolve(args.out_root), exe=args.exe, timeout=args.timeout)
    target = write_json(reject_archive_output(_resolve(args.result)), result)
    crashes = [record for record in result["dev"] + result["holdout"]
               if not (record.get("run") or {}).get("exit_code") == 0]
    print(f"[baseline] wrote {display_path(target)}; "
          f"dev={len(result['dev'])} holdout={len(result['holdout'])} "
          f"crash_or_nonzero={len(crashes)} exe_stable={result['exe_stable']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
