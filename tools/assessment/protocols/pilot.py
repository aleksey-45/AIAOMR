"""C3 pilot 一键编排：baseline → 扰动 → 敏感性 → LOO → 消融探测 → 摘要 → manifest。

默认参数即本次 pilot（seed=20261214）：

- dev measure：kletka / night_dancer / old_man_and_sea / hanabi（20 条件全量）
- dev staff：staff_gallery（几何保持的 9 个条件）
- holdout：da_shi_sui_xiong_kou（20 条件，audit/stale-stitch 观测）；baseline 另含
  stay_with_me / yuai

只读生产代码/阈值；不跑真实网络；输入仅由 assessment 原图派生到 build/tmp/c3。

完整复跑（清空 build/tmp/c3/pilot 后）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/pilot.py

复用已有 baseline/扰动 dump 并继续跑缺失 record（已完成的 record 不重跑）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/pilot.py --resume

只重算分析/摘要/manifest（不跑 baseline/扰动 CLI）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/pilot.py `
        --steps sensitivity loo ablation report manifest
"""
from __future__ import annotations

import argparse
import json
import shutil
import sys
import time
from pathlib import Path
from typing import Any

try:
    from ablation import run_ablation
    from baseline import run_baseline
    from common import (
        BUILD_TMP, DEFAULT_DEV_UNITS, DEFAULT_HOLDOUT_PERTURB_UNITS,
        DEFAULT_HOLDOUT_UNITS, DEFAULT_MEASURE_UNITS, DEFAULT_OUT_ROOT,
        DEFAULT_STAFF_PHOTOMETRIC_UNITS, PROTOCOL_SCHEMA_VERSION, RESULTS_DIR,
        ROOT, SEED, display_path, exe_info, git_state, input_hashes, load_units,
        sha256_file, thresholds_info, utc_now, write_json,
    )
    from loo import compute_loo
    from perturb import run_perturbation
    from report import render_report
    from sensitivity import compute_sensitivity
    from transform import ALL_CONDITION_NAMES, PHOTOMETRIC_CONDITION_NAMES
except ImportError:  # pragma: no cover
    from .ablation import run_ablation
    from .baseline import run_baseline
    from .common import (
        BUILD_TMP, DEFAULT_DEV_UNITS, DEFAULT_HOLDOUT_PERTURB_UNITS,
        DEFAULT_HOLDOUT_UNITS, DEFAULT_MEASURE_UNITS, DEFAULT_OUT_ROOT,
        DEFAULT_STAFF_PHOTOMETRIC_UNITS, PROTOCOL_SCHEMA_VERSION, RESULTS_DIR,
        ROOT, SEED, display_path, exe_info, git_state, input_hashes, load_units,
        sha256_file, thresholds_info, utc_now, write_json,
    )
    from .loo import compute_loo
    from .perturb import run_perturbation
    from .report import render_report
    from .sensitivity import compute_sensitivity
    from .transform import ALL_CONDITION_NAMES, PHOTOMETRIC_CONDITION_NAMES


STEPS = ("baseline", "perturb", "sensitivity", "loo", "ablation", "report", "manifest")


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _file_record(path: Path) -> dict[str, Any]:
    return {"path": display_path(path), "sha256": sha256_file(path),
            "bytes": path.stat().st_size}


def _canonical_commands(args: argparse.Namespace) -> list[dict[str, str]]:
    py = ".venv\\Scripts\\python.exe"
    root = "tools/assessment/protocols"
    res = display_path(_resolve(args.results_dir))
    out = display_path(_resolve(args.out_root))
    common_tail = f"--out-root {out}"
    return [
        {"step": "baseline",
         "command": f"{py} {root}/baseline.py {common_tail} --result {res}/baseline.json"},
        {"step": "perturb",
         "command": f"{py} {root}/perturb.py {common_tail} "
                    f"--baseline {res}/baseline.json --result {res}/perturbation.json"},
        {"step": "sensitivity",
         "command": f"{py} {root}/sensitivity.py --baseline {res}/baseline.json "
                    f"--perturbation {res}/perturbation.json --result {res}/sensitivity.json"},
        {"step": "loo",
         "command": f"{py} {root}/loo.py --baseline {res}/baseline.json "
                    f"--perturbation {res}/perturbation.json --result {res}/loo.json"},
        {"step": "ablation",
         "command": f"{py} {root}/ablation.py --baseline {res}/baseline.json "
                    f"--out-root {out} --result {res}/ablation.json"},
        {"step": "report",
         "command": f"{py} {root}/report.py --results-dir {res} "
                    f"--out {res}/pilot_summary.md"},
    ]


def run_pilot(*, out_root: Path | str = DEFAULT_OUT_ROOT / "pilot",
              results_dir: Path | str = RESULTS_DIR,
              exe: Path | str | None = None,
              timeout: int = 300,
              resume: bool = False,
              steps: list[str] | tuple[str, ...] = STEPS,
              dev_units: list[str] | tuple[str, ...] = DEFAULT_DEV_UNITS,
              holdout_units: list[str] | tuple[str, ...] = DEFAULT_HOLDOUT_UNITS,
              measure_units: list[str] | tuple[str, ...] = DEFAULT_MEASURE_UNITS,
              staff_units: list[str] | tuple[str, ...] = DEFAULT_STAFF_PHOTOMETRIC_UNITS,
              holdout_perturb_units: list[str] | tuple[str, ...] = DEFAULT_HOLDOUT_PERTURB_UNITS,
              verbose: bool = True) -> dict[str, Any]:
    out_root = _resolve(out_root)
    results_dir = _resolve(results_dir)
    out_root.mkdir(parents=True, exist_ok=True)
    results_dir.mkdir(parents=True, exist_ok=True)
    step_list = [step for step in STEPS if step in set(steps)]
    started_at = utc_now()
    t0 = time.perf_counter()
    exe_before = exe_info(exe)
    thresholds = thresholds_info()
    timings: dict[str, int] = {}
    outputs: dict[str, Any] = {}
    notes: list[str] = []

    baseline: dict[str, Any] | None = None
    baseline_path = results_dir / "baseline.json"
    if "baseline" in step_list:
        tick = time.perf_counter()
        baseline = run_baseline(
            dev_units=dev_units, holdout_units=holdout_units,
            out_root=out_root, exe=exe, timeout=timeout, verbose=verbose)
        write_json(baseline_path, baseline)
        timings["baseline"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["baseline"] = _file_record(baseline_path)
    elif baseline_path.is_file():
        baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
        outputs["baseline"] = _file_record(baseline_path)

    perturbation: dict[str, Any] | None = None
    perturbation_path = results_dir / "perturbation.json"
    if "perturb" in step_list:
        tick = time.perf_counter()
        perturbation = run_perturbation(
            measure_units=measure_units, staff_units=staff_units,
            holdout_units=holdout_perturb_units,
            out_root=out_root, baseline_path=baseline_path,
            exe=exe, timeout=timeout, resume=resume, verbose=verbose)
        write_json(perturbation_path, perturbation)
        timings["perturb"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["perturbation"] = _file_record(perturbation_path)
    elif perturbation_path.is_file():
        perturbation = json.loads(perturbation_path.read_text(encoding="utf-8"))
        outputs["perturbation"] = _file_record(perturbation_path)

    if baseline is None:
        raise RuntimeError("baseline.json missing; run baseline step first")
    if perturbation is None:
        raise RuntimeError("perturbation.json missing; run perturb step first")

    if "sensitivity" in step_list:
        tick = time.perf_counter()
        sensitivity = compute_sensitivity(baseline, perturbation, thresholds)
        path = results_dir / "sensitivity.json"
        write_json(path, sensitivity)
        timings["sensitivity"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["sensitivity"] = _file_record(path)
    if "loo" in step_list:
        tick = time.perf_counter()
        loo = compute_loo(baseline, perturbation, thresholds)
        path = results_dir / "loo.json"
        write_json(path, loo)
        timings["loo"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["loo"] = _file_record(path)
    if "ablation" in step_list:
        tick = time.perf_counter()
        ablation = run_ablation(
            baseline=baseline, out_root=out_root,
            baseline_path=baseline_path, verbose=verbose)
        path = results_dir / "ablation.json"
        write_json(path, ablation)
        timings["ablation"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["ablation"] = _file_record(path)
    if "report" in step_list:
        tick = time.perf_counter()
        text = render_report(results_dir)
        path = results_dir / "pilot_summary.md"
        path.write_text(text, encoding="utf-8")
        timings["report"] = int(round((time.perf_counter() - tick) * 1000))
        outputs["report"] = _file_record(path)

    exe_after = exe_info(exe)
    perturbation_summary = perturbation.get("summary") or {}
    measured_units = sorted({record["unit"] for record in
                             perturbation.get("records") or []})
    planned_units = list(dict.fromkeys(
        [*measure_units, *staff_units, *holdout_perturb_units]))
    coverage = {
        "baseline_dev": [record["unit"] for record in baseline.get("dev") or []],
        "baseline_holdout": [record["unit"] for record in baseline.get("holdout") or []],
        "perturbation_records": len(perturbation.get("records") or []),
        "perturbation_units": measured_units,
        "perturbation_conditions_used": perturbation_summary.get("conditions_used") or [],
        "perturbation_by_unit": perturbation_summary.get("by_unit") or {},
        "perturbation_partial": bool(perturbation.get("partial")),
        "perturbation_partial_reason": perturbation.get("partial_reason"),
        "perturbation_planned_units": planned_units,
        "perturbation_units_not_executed": [
            unit for unit in planned_units if unit not in measured_units],
    }
    manifest: dict[str, Any] = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_pilot_manifest",
        "name": "pilot",
        "seed": SEED,
        "started_at": started_at,
        "finished_at": utc_now(),
        "duration_ms": int(round((time.perf_counter() - t0) * 1000)),
        "invocation": {
            "argv": [display_path(Path(sys.argv[0])) if sys.argv and sys.argv[0] else "",
                     *sys.argv[1:]],
            "cwd": str(ROOT),
        },
        "git": git_state(),
        "exe": exe_before,
        "exe_sha256_after": exe_after.get("sha256"),
        "exe_stable": exe_before.get("sha256") == exe_after.get("sha256"),
        "thresholds": thresholds,
        "parameters": {
            "dev_units": list(dev_units),
            "holdout_units": list(holdout_units),
            "measure_units": list(measure_units),
            "staff_units": list(staff_units),
            "holdout_perturb_units": list(holdout_perturb_units),
            "dev_conditions": list(ALL_CONDITION_NAMES),
            "staff_conditions": list(PHOTOMETRIC_CONDITION_NAMES),
            "holdout_conditions": list(ALL_CONDITION_NAMES),
            "until": "measure",
            "deterministic": "not_run_single_pass",
            "resume": bool(resume),
        },
        "steps": step_list,
        "reused": {
            "baseline": "baseline" not in step_list,
            "perturbation": "perturb" not in step_list,
        },
        "timings_ms": timings,
        "outputs": outputs,
        "coverage": coverage,
        "component_commands": _canonical_commands(argparse.Namespace(
            out_root=str(out_root), results_dir=str(results_dir))),
        "reproduce": {
            "from_clean": "remove build/tmp/c3/pilot then run "
                          ".\\.venv\\Scripts\\python.exe tools/assessment/protocols/pilot.py",
            "continue_missing": ".\\.venv\\Scripts\\python.exe tools/assessment/protocols/"
                                "pilot.py --resume",
            "analysis_only": ".\\.venv\\Scripts\\python.exe tools/assessment/protocols/"
                             "pilot.py --steps sensitivity loo ablation report manifest",
            "original_inputs": "assessment/<class>/<unit>/images/*（sha256 见 baseline.json）",
            "large_artifacts": display_path(out_root),
        },
        "notes": [
            "实测以 exe sha256 为准；git dirty 含本任务新增脚本/证据与其他 agent 未提交 WIP。",
            "baseline 为单次跑；deterministic 门未跑（报 pending，content_status 忽略它）。",
            "holdout 无可用 accuracy truth：audit truth 被 skipped；da_shi stitch truth 陈旧"
            "（旧 V_row vs 当前 ordered_sequence），只作原始观测。",
            "扰动输入由 assessment 原图派生；原图 sha 前后核对未变。",
            "perturbation 为截断 pilot：按 lead 收尾要求停止扩量；未执行单元/条件见 coverage；"
            "partial=true 的 record 集合由 perturb.py --finalize-partial 固化。",
        ],
    }
    manifest_path = results_dir / "manifest.json"
    if "manifest" in step_list:
        write_json(manifest_path, manifest)
    return manifest


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 pilot orchestration (read-only)")
    parser.add_argument("--out-root", default=str(DEFAULT_OUT_ROOT / "pilot"))
    parser.add_argument("--results-dir", default=str(RESULTS_DIR))
    parser.add_argument("--exe", default=None)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--resume", action="store_true",
                        help="复用已有 baseline/扰动 dump（只重算分析/摘要）")
    parser.add_argument("--steps", nargs="+", default=list(STEPS),
                        choices=list(STEPS))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    manifest = run_pilot(
        out_root=_resolve(args.out_root), results_dir=_resolve(args.results_dir),
        exe=args.exe, timeout=args.timeout, resume=args.resume, steps=args.steps)
    print(f"[pilot] manifest={display_path(_resolve(args.results_dir) / 'manifest.json')} "
          f"steps={manifest['steps']} duration_ms={manifest['duration_ms']} "
          f"exe_stable={manifest['exe_stable']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
