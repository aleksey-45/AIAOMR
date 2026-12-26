"""C3 扰动/OOD 协议：固定种子派生输入 → 当前 exe 跑 measure → 只读评分。

输入全部由 assessment/ 原图派生到 build/tmp/c3/<run>/perturb_inputs/；
不合成新页、不改原图；不跑真实网络（class hint，跳过 AI）；不修改生产阈值/判定。

用法（仓库根）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/perturb.py \
        --units kletka night_dancer old_man_and_sea hanabi \
        --staff-units staff_gallery --holdout-units da_shi_sui_xiong_kou \
        --out-root build/tmp/c3/pilot \
        --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json \
        --result build/tmp/c3/results/perturbation.json
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

try:
    from common import (
        BUILD_TMP, DEFAULT_HOLDOUT_PERTURB_UNITS, DEFAULT_MEASURE_UNITS,
        DEFAULT_OUT_ROOT, DEFAULT_STAFF_PHOTOMETRIC_UNITS, PROTOCOL_SCHEMA_VERSION,
        ARCHIVE_DIR, DEFAULT_RESULT_DIR, ROOT, SEED, UnitInfo, audit_truth_status,
        crash_list, display_path, exe_info, find_unit, git_state, harness_rows,
        input_hashes, library_versions, load_units, reject_archive_output, reset_dir,
        run_cli_measure, score_run, sha256_json, stitch_truth_status, thresholds_info,
        utc_now, write_json,
    )
    from transform import (
        ALL_CONDITION_NAMES, CONDITIONS, PHOTOMETRIC_CONDITION_NAMES,
        select_conditions,
    )
except ImportError:  # pragma: no cover - 包方式导入
    from .common import (
        BUILD_TMP, DEFAULT_HOLDOUT_PERTURB_UNITS, DEFAULT_MEASURE_UNITS,
        DEFAULT_OUT_ROOT, DEFAULT_STAFF_PHOTOMETRIC_UNITS, PROTOCOL_SCHEMA_VERSION,
        ARCHIVE_DIR, DEFAULT_RESULT_DIR, ROOT, SEED, UnitInfo, audit_truth_status,
        crash_list, display_path, exe_info, find_unit, git_state, harness_rows,
        input_hashes, library_versions, load_units, reject_archive_output, reset_dir,
        run_cli_measure, score_run, sha256_json, stitch_truth_status, thresholds_info,
        utc_now, write_json,
    )
    from .transform import (
        ALL_CONDITION_NAMES, CONDITIONS, PHOTOMETRIC_CONDITION_NAMES,
        select_conditions,
    )


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _condition_list(value: list[str] | None, *, default_all: bool = True) -> list[str]:
    if value is None or list(value) == ["all"]:
        return list(ALL_CONDITION_NAMES) if default_all else list(PHOTOMETRIC_CONDITION_NAMES)
    return list(value)


def plan_tasks(measure_units: list[str], staff_units: list[str], holdout_units: list[str],
               dev_conditions: list[str], staff_conditions: list[str],
               holdout_conditions: list[str]) -> list[dict[str, Any]]:
    """按 (unit, condition) 去重；role 优先级 measure > staff > holdout。"""
    tasks: list[dict[str, Any]] = []
    seen: set[tuple[str, str]] = set()

    def add(unit_id: str, role: str, names: list[str]) -> None:
        for name in names:
            key = (unit_id, name)
            if key in seen:
                continue
            seen.add(key)
            tasks.append({"unit": unit_id, "role": role, "condition": name})

    for unit_id in measure_units:
        add(unit_id, "dev_measure", dev_conditions)
    for unit_id in staff_units:
        add(unit_id, "dev_staff", staff_conditions)
    for unit_id in holdout_units:
        add(unit_id, "holdout", holdout_conditions)
    return tasks


def _baseline_fingerprint(record: dict[str, Any]) -> dict[str, Any]:
    """baseline 一致性对拍：只取稳定字段（排除耗时/时间戳/路径）。"""
    scores = record.get("scores") or {}
    measure = scores.get("measure") or {}
    staff = scores.get("staff") or {}
    return {
        "exit_code": (record.get("run") or {}).get("exit_code"),
        "measure_available": measure.get("available") if isinstance(measure, dict) else None,
        "measure_content_status": measure.get("content_status") if isinstance(measure, dict) else None,
        "tab": measure.get("tab") if isinstance(measure, dict) else None,
        "gate_failures": measure.get("gate_failures") if isinstance(measure, dict) else None,
        "measured": measure.get("measured") if isinstance(measure, dict) else None,
        "staff_status": staff.get("status") if isinstance(staff, dict) else None,
        "staff_values": staff.get("values") if isinstance(staff, dict) else None,
        "audit": scores.get("audit"),
        "skeleton": scores.get("skeleton"),
    }


def _baseline_consistency(records: list[dict[str, Any]],
                          baseline_path: Path | None) -> dict[str, Any] | None:
    if baseline_path is None or not Path(baseline_path).is_file():
        return None
    baseline = json.loads(Path(baseline_path).read_text(encoding="utf-8"))
    by_unit = {record["unit"]: record for record in baseline.get("dev") or []}
    compared: list[str] = []
    mismatches: list[dict[str, Any]] = []
    for record in records:
        if record.get("condition") != "baseline" or record.get("unit") not in by_unit:
            continue
        unit_id = record["unit"]
        compared.append(unit_id)
        left = _baseline_fingerprint(by_unit[unit_id])
        right = _baseline_fingerprint(record)
        if left != right:
            diff_keys = sorted(key for key in left if left.get(key) != right.get(key))
            mismatches.append({"unit": unit_id, "diff_keys": diff_keys})
    return {
        "baseline_path": display_path(Path(baseline_path)),
        "compared_units": sorted(compared),
        "mismatches": mismatches,
        "consistent": not mismatches,
    }


def _derive_baseline_fingerprint_doc(record: dict[str, Any]) -> dict[str, Any]:
    # 仅用于文档摘要：不参与一致性判定。
    return _baseline_fingerprint(record)


def run_perturbation(
    *,
    measure_units: list[str] | tuple[str, ...] = DEFAULT_MEASURE_UNITS,
    staff_units: list[str] | tuple[str, ...] = DEFAULT_STAFF_PHOTOMETRIC_UNITS,
    holdout_units: list[str] | tuple[str, ...] = DEFAULT_HOLDOUT_PERTURB_UNITS,
    dev_conditions: list[str] | None = None,
    staff_conditions: list[str] | None = None,
    holdout_conditions: list[str] | None = None,
    out_root: Path | str = DEFAULT_OUT_ROOT / "pilot",
    baseline_path: Path | str | None = None,
    exe: Path | str | None = None,
    timeout: int = 300,
    resume: bool = False,
    verbose: bool = True,
) -> dict[str, Any]:
    out_root = _resolve(out_root)
    out_root.mkdir(parents=True, exist_ok=True)
    exe_path = Path(exe) if exe else None
    thresholds = thresholds_info()
    thresholds_values = dict(thresholds["values"])
    dev_condition_names = _condition_list(dev_conditions)
    staff_condition_names = _condition_list(staff_conditions, default_all=False)
    holdout_condition_names = _condition_list(holdout_conditions)
    tasks = plan_tasks(list(measure_units), list(staff_units), list(holdout_units),
                       dev_condition_names, staff_condition_names,
                       holdout_condition_names)
    partial_path = out_root / "perturbation.partial.json"
    exe_before = exe_info(exe_path)
    previous: dict[tuple[str, str], dict[str, Any]] = {}
    if resume and partial_path.is_file():
        try:
            import json
            loaded = json.loads(partial_path.read_text(encoding="utf-8"))
            # --resume 只复用同一 exe sha 的已完成记录；exe 变了必须重跑，避免混合结果。
            # 旧 partial 无 exe_sha256（本脚本早期运行）时按当前 exe 兼容读取，
            # 最终 manifest 会记录 exe_stable / 输出 exe sha 供核对。
            loaded_exe = loaded.get("exe_sha256")
            if loaded_exe is None or loaded_exe == exe_before.get("sha256"):
                previous = {(record["unit"], record["condition"]): record
                            for record in loaded.get("records") or []}
        except Exception:  # noqa: BLE001 - 损坏的 partial 当空
            previous = {}

    expected_cache: dict[str, Any] = {}
    unit_cache: dict[str, UnitInfo] = {}
    records: list[dict[str, Any]] = []
    for index, task in enumerate(tasks, start=1):
        unit_id = task["unit"]
        condition_name = task["condition"]
        role = task["role"]
        unit = unit_cache.get(unit_id)
        if unit is None:
            unit = find_unit(unit_id)
            unit_cache[unit_id] = unit
        out_dir = out_root / "perturb_out" / unit_id / condition_name
        input_dir = out_root / "perturb_inputs" / unit_id / condition_name
        cached = previous.get((unit_id, condition_name))
        # 已完成的 record（含非 0 退出/崩溃）可复用：out_dir 存在且 exit_code 非 None；
        # timeout（exit_code None）不复用，下次重跑。
        if cached is not None and Path(out_dir).is_dir() \
                and (cached.get("run") or {}).get("exit_code") is not None:
            records.append(cached)
            if verbose:
                print(f"[perturb] {index}/{len(tasks)} {unit_id}/{condition_name}: resume skip",
                      file=sys.stderr)
            continue
        from transform import generate_condition_inputs

        generated = generate_condition_inputs(unit, condition_name, input_dir, seed=SEED)
        images = [Path(path) for path in generated["images"]]
        dump_level = "eval" if role in ("dev_measure", "dev_staff") else "json"
        condition_meta = next(
            (item for item in CONDITIONS if item["name"] == condition_name), None)
        geometry_preserving = bool(condition_meta["geometry_preserving"])
        evaluate_staff = (role in ("dev_measure", "dev_staff")
                          and geometry_preserving and unit.has_staff_truth)
        if unit.has_measure_expected and unit_id not in expected_cache:
            from aiaomr_assess.measure import measure_expected as expected_loader

            expected_cache[unit_id] = expected_loader.load_measure_expected(unit.path)
        expected = expected_cache.get(unit_id)
        run = run_cli_measure(unit, images, out_dir, exe=exe_path, timeout=timeout,
                              dump_level=dump_level)
        scores = score_run(unit, out_dir, run, evaluate_staff=evaluate_staff,
                           expected=expected, thresholds=thresholds_values)
        record: dict[str, Any] = {
            "unit": unit_id,
            "class": unit.cls,
            "split": unit.split,
            "role": role,
            "condition": condition_name,
            "family": condition_meta["family"],
            "description": condition_meta["description"],
            "geometry_preserving": geometry_preserving,
            "expects_measure": unit.has_measure_expected,
            "out_dir": display_path(out_dir),
            "input": {
                "dest_dir": generated["dest_dir"],
                "files": generated["inputs"],
                "digest": sha256_json([item["output_sha256"] for item in generated["inputs"]]),
            },
            "run": {key: run.get(key) for key in (
                "command", "exit_code", "duration_ms", "timed_out",
                "stdout_path", "stderr_path", "events_end", "stderr_tail")},
            "scores": scores,
        }
        if role == "holdout":
            rows = harness_rows(unit, out_dir / "dump")
            audit_row = next((row for row in rows if row.get("kind") == "audit"), None)
            stitch_row = next((row for row in rows if row.get("kind") == "stitch"), None)
            record["harness"] = {
                "audit": None if audit_row is None else {
                    "skipped": bool(audit_row.get("skipped")),
                    "reason": audit_row.get("reason"),
                    "truth_annotations_skipped": audit_row.get("truth_annotations_skipped"),
                    "normalized": audit_row.get("normalized"),
                },
                "stitch_status": stitch_truth_status(unit),
                "stitch_raw": None if stitch_row is None else {
                    key: stitch_row.get(key) for key in (
                        "row_tp", "row_fp", "row_fn", "row_precision", "row_recall",
                        "row_f1", "merge_precision", "unmerged_correct",
                        "unique_rows_actual", "unique_rows_expected",
                        "duplicate_leakage")
                },
            }
        records.append(record)
        write_json(partial_path, {
            "schema_version": PROTOCOL_SCHEMA_VERSION, "kind": "c3_perturbation_partial",
            "exe_sha256": exe_before.get("sha256"),
            "records": records,
        })
        if verbose:
            m = scores.get("measure") or {}
            staff = scores.get("staff") or {}
            detail = ""
            if role != "holdout":
                detail = (f" measure={m.get('content_status') if isinstance(m, dict) else None}"
                          f" tab_f1={(m.get('tab') or {}).get('f1') if isinstance(m, dict) else None}"
                          f" staff={staff.get('status') if isinstance(staff, dict) else None}")
            else:
                audit = scores.get("audit") or {}
                detail = f" audit={audit.get('summary', {}).get('unexplained_ink_rate')}"
            print(f"[perturb] {index}/{len(tasks)} {unit_id}/{condition_name}: "
                  f"exit={run.get('exit_code')} duration_ms={run.get('duration_ms')}{detail}",
                  file=sys.stderr)

    crashes = crash_list(records)
    gate_failures: list[dict[str, Any]] = []
    for record in records:
        scores = record.get("scores") or {}
        reasons: list[str] = []
        measure = scores.get("measure") or {}
        staff = scores.get("staff") or {}
        if isinstance(measure, dict) and measure.get("available") \
                and measure.get("content_status") == "fail":
            reasons.append("measure_gate: " + ",".join(measure.get("gate_failures") or []))
        if isinstance(staff, dict) and staff.get("status") == "fail":
            reasons.append("staff_truth")
        if reasons:
            gate_failures.append({
                "unit": record["unit"], "condition": record["condition"],
                "role": record["role"], "reasons": reasons,
            })
    by_unit: dict[str, dict[str, Any]] = {}
    for record in records:
        unit_id = record["unit"]
        entry = by_unit.setdefault(unit_id, {
            "role": record["role"], "records": 0, "crashes": 0,
            "measure_gate_failed": 0, "staff_failed": 0,
        })
        entry["records"] += 1
        if any(crash["unit"] == unit_id and crash["condition"] == record["condition"]
               for crash in crashes):
            entry["crashes"] += 1
        measure = (record.get("scores") or {}).get("measure") or {}
        staff = (record.get("scores") or {}).get("staff") or {}
        if isinstance(measure, dict) and measure.get("content_status") == "fail":
            entry["measure_gate_failed"] += 1
        if isinstance(staff, dict) and staff.get("status") == "fail":
            entry["staff_failed"] += 1

    exe_after = exe_info(exe_path)
    baseline_consistency = _baseline_consistency(
        records, _resolve(baseline_path) if baseline_path else None)
    used_conditions = sorted({record["condition"] for record in records},
                             key=lambda name: ALL_CONDITION_NAMES.index(name)
                             if name in ALL_CONDITION_NAMES else 999)
    return {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_perturbation",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "exe": exe_before,
        "exe_sha256_after": exe_after.get("sha256"),
        "exe_stable": exe_before.get("sha256") == exe_after.get("sha256"),
        "libraries": library_versions(),
        "thresholds": thresholds,
        "parameters": {
            "measure_units": list(measure_units),
            "staff_units": list(staff_units),
            "holdout_units": list(holdout_units),
            "dev_conditions": dev_condition_names,
            "staff_conditions": staff_condition_names,
            "holdout_conditions": holdout_condition_names,
            "until": "measure",
            "deterministic": "not_run_single_pass",
            "noise_seed_derivation": "sha256(f'{SEED}|{unit}|{page_index}|{condition}')[:8] -> uint64",
            "noise_rng": "numpy.random.default_rng (PCG64)",
            "note": "输入仅由 assessment 原图派生到 build/tmp/c3；原图不改；"
                    "几何变换条件不评像素坐标级 staff truth（报 skipped）",
        },
        "conditions": [
            {key: item[key] for key in
             ("name", "family", "geometry_preserving", "description", "params")}
            for item in CONDITIONS if item["name"] in used_conditions
        ],
        "records": records,
        "summary": {
            "records": len(records),
            "units": sorted(by_unit),
            "conditions_used": used_conditions,
            "crashes": crashes,
            "gate_failures": gate_failures,
            "by_unit": by_unit,
            "baseline_consistency": baseline_consistency,
        },
    }


def finalize_partial(
    *,
    out_root: Path | str = DEFAULT_OUT_ROOT / "pilot",
    baseline_path: Path | str | None = None,
    exe: Path | str | None = None,
    reason: str = "pilot 按 lead 收尾要求停止继续扩量；仅保留已完成 record",
    verbose: bool = True,
) -> dict[str, Any]:
    """从 perturbation.partial.json 收尾生成 perturbation.json（不再跑任何 CLI）。"""
    out_root = _resolve(out_root)
    partial_path = out_root / "perturbation.partial.json"
    loaded = json.loads(partial_path.read_text(encoding="utf-8"))
    records = list(loaded.get("records") or [])
    baseline_file = _resolve(baseline_path) if baseline_path else None
    baseline = (json.loads(baseline_file.read_text(encoding="utf-8"))
                if baseline_file and baseline_file.is_file() else {})
    exe_path = Path(exe) if exe else None
    exe_now = exe_info(exe_path)
    exe_ref = baseline.get("exe") or exe_now
    crashes = crash_list(records)
    gate_failures: list[dict[str, Any]] = []
    for record in records:
        scores = record.get("scores") or {}
        reasons: list[str] = []
        measure = scores.get("measure") or {}
        staff = scores.get("staff") or {}
        if isinstance(measure, dict) and measure.get("available") \
                and measure.get("content_status") == "fail":
            reasons.append("measure_gate: " + ",".join(measure.get("gate_failures") or []))
        if isinstance(staff, dict) and staff.get("status") == "fail":
            reasons.append("staff_truth")
        if reasons:
            gate_failures.append({"unit": record["unit"],
                                  "condition": record["condition"],
                                  "role": record["role"], "reasons": reasons})
    by_unit: dict[str, dict[str, Any]] = {}
    for record in records:
        unit_id = record["unit"]
        entry = by_unit.setdefault(unit_id, {
            "role": record["role"], "records": 0, "crashes": 0,
            "measure_gate_failed": 0, "staff_failed": 0,
        })
        entry["records"] += 1
        if any(crash["unit"] == unit_id and crash["condition"] == record["condition"]
               for crash in crashes):
            entry["crashes"] += 1
        measure = (record.get("scores") or {}).get("measure") or {}
        staff = (record.get("scores") or {}).get("staff") or {}
        if isinstance(measure, dict) and measure.get("content_status") == "fail":
            entry["measure_gate_failed"] += 1
        if isinstance(staff, dict) and staff.get("status") == "fail":
            entry["staff_failed"] += 1
    used_conditions = sorted({record["condition"] for record in records},
                             key=lambda name: ALL_CONDITION_NAMES.index(name)
                             if name in ALL_CONDITION_NAMES else 999)
    role_units: dict[str, list[str]] = {}
    for record in records:
        units = role_units.setdefault(record["role"], [])
        if record["unit"] not in units:
            units.append(record["unit"])
    baseline_consistency = _baseline_consistency(records, baseline_file)
    result = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_perturbation",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "exe": exe_ref,
        "exe_sha256_after": exe_now.get("sha256"),
        "exe_stable": exe_ref.get("sha256") == exe_now.get("sha256"),
        "libraries": library_versions(),
        "thresholds": baseline.get("thresholds") or thresholds_info(),
        "partial": True,
        "partial_reason": reason,
        "parameters": {
            "measure_units": role_units.get("dev_measure", []),
            "staff_units": role_units.get("dev_staff", []),
            "holdout_units": role_units.get("holdout", []),
            "dev_conditions": sorted({record["condition"] for record in records
                                      if record["role"] == "dev_measure"},
                                     key=lambda name: ALL_CONDITION_NAMES.index(name)),
            "staff_conditions": sorted({record["condition"] for record in records
                                        if record["role"] == "dev_staff"},
                                       key=lambda name: ALL_CONDITION_NAMES.index(name)),
            "holdout_conditions": sorted({record["condition"] for record in records
                                          if record["role"] == "holdout"},
                                         key=lambda name: ALL_CONDITION_NAMES.index(name)),
            "until": "measure",
            "deterministic": "not_run_single_pass",
            "noise_seed_derivation": "sha256(f'{SEED}|{unit}|{page_index}|{condition}')[:8] -> uint64",
            "noise_rng": "numpy.random.default_rng (PCG64)",
            "note": reason,
        },
        "conditions": [
            {key: item[key] for key in
             ("name", "family", "geometry_preserving", "description", "params")}
            for item in CONDITIONS if item["name"] in used_conditions
        ],
        "records": records,
        "summary": {
            "records": len(records),
            "units": sorted(by_unit),
            "conditions_used": used_conditions,
            "crashes": crashes,
            "gate_failures": gate_failures,
            "by_unit": by_unit,
            "baseline_consistency": baseline_consistency,
            "partial": True,
        },
    }
    if verbose:
        print(f"[perturb] finalized partial records={len(records)} "
              f"units={sorted(by_unit)} conditions={len(used_conditions)} "
              f"crashes={len(crashes)} gate_failures={len(gate_failures)}", file=sys.stderr)
    return result


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 perturbation/OOD runs (read-only)")
    parser.add_argument("--units", nargs="+", default=list(DEFAULT_MEASURE_UNITS),
                        help="measure-truth units for the full perturbation suite")
    # nargs="*"：允许显式传空 `--staff-units`（分阶段补跑时只跑 measure/holdout）；省略仍用默认。
    parser.add_argument("--staff-units", nargs="*", default=list(DEFAULT_STAFF_PHOTOMETRIC_UNITS),
                        help="staff-truth-only units (photometric conditions only)")
    parser.add_argument("--holdout-units", nargs="*", default=list(DEFAULT_HOLDOUT_PERTURB_UNITS),
                        help="holdout units (audit/stale-stitch observations; not accuracy)")
    parser.add_argument("--conditions", nargs="+", default=["all"])
    parser.add_argument("--staff-conditions", nargs="+", default=None)
    parser.add_argument("--holdout-conditions", nargs="+", default=["all"])
    parser.add_argument("--out-root", default=str(DEFAULT_OUT_ROOT / "pilot"))
    parser.add_argument("--baseline", default=str(ARCHIVE_DIR / "baseline.json"))
    parser.add_argument("--result", default=str(DEFAULT_RESULT_DIR / "perturbation.json"))
    parser.add_argument("--exe", default=None)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--finalize-partial", action="store_true",
                        help="不跑 CLI：从 perturbation.partial.json 收尾生成 result")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.finalize_partial:
        result = finalize_partial(
            out_root=_resolve(args.out_root),
            baseline_path=_resolve(args.baseline) if args.baseline else None,
            exe=args.exe)
        target = write_json(reject_archive_output(_resolve(args.result)), result)
        print(f"[perturb] finalized {display_path(target)}; records="
              f"{result['summary']['records']} crashes={len(result['summary']['crashes'])}")
        return 0
    result = run_perturbation(
        measure_units=args.units, staff_units=args.staff_units,
        holdout_units=args.holdout_units,
        dev_conditions=args.conditions, staff_conditions=args.staff_conditions,
        holdout_conditions=args.holdout_conditions,
        out_root=_resolve(args.out_root),
        baseline_path=_resolve(args.baseline) if args.baseline else None,
        exe=args.exe, timeout=args.timeout, resume=args.resume)
    target = write_json(reject_archive_output(_resolve(args.result)), result)
    summary = result["summary"]
    print(f"[perturb] wrote {display_path(target)}; records={summary['records']} "
          f"crashes={len(summary['crashes'])} "
          f"gate_failures={len(summary['gate_failures'])} "
          f"exe_stable={result['exe_stable']} "
          f"baseline_consistent={(summary.get('baseline_consistency') or {}).get('consistent')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
