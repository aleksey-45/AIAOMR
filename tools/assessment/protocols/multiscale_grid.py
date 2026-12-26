"""CAL-1 多尺度网格协议：固定 V/P rotate×scale、V noise×scale 等组合的可重复回归。

只读 assessment 原图 → 派生输入到 build/tmp/calibration/multiscale/ → 当前 exe 跑
`run --until measure --dump --provider stub --stub-path tools/assessment/fixtures/stub/<class>`
（强制离线 stub，不跑真实网络）→ 复用 `common.score_run` 只读评分；不改生产阈值/判定，
不合成整页、不改原图。协议是 **C3 回归网格**，不是 C1 holdout 泛化证明。

固定矩阵（`GRID_SUITES`；「A×B」= 按 `order` 依次先 A 后 scale）：

| suite | scope | 单元 | 轴 | 单元数 |
|---|---|---|---|---|
| V_rotate_x_scale | core | hanabi, da_shi_sui_xiong_kou | rotation {-2,0,+2} × scale {0.70,1.00,1.40} | 2×9=18 |
| P_rotate_x_scale | core | kletka, night_dancer, old_man_and_sea, staff_gallery | rotation {-2,0,+2} × scale {0.70,1.00,1.40} | 4×9=36 |
| V_noise_x_scale | core | hanabi, da_shi_sui_xiong_kou | noise σ{8,15} × scale {0.70,1.00,1.40} | 2×6=12 |
| V_contrast_x_scale | full | hanabi, da_shi_sui_xiong_kou | contrast {0.90,1.10} × scale {0.70,1.00,1.40} | 2×6=12 |
| V_jpeg_x_scale | full | hanabi, da_shi_sui_xiong_kou | jpeg q{50,80} × scale {0.70,1.00,1.40} | 2×6=12 |
| V_screenshot_x_scale | full | hanabi, da_shi_sui_xiong_kou | screenshot(0.70,q70) × scale {0.70,1.00,1.40} | 2×3=6 |
| V_dpi_x_scale | full | hanabi, da_shi_sui_xiong_kou | dpi {150,200} × scale {0.70,1.00,1.40} | 2×6=12 |
| P_jpeg_x_scale | full | kletka, night_dancer, old_man_and_sea, staff_gallery | jpeg q{50,80} × scale {0.70,1.00,1.40} | 4×6=24 |
| P_contrast_x_scale | full | kletka, night_dancer, old_man_and_sea, staff_gallery | contrast {0.90,1.10} × scale {0.70,1.00,1.40} | 4×6=24 |

`core` = 前 3 个必需矩阵（66 次）；`full` = 全部 9 个矩阵（156 次）。
DPI 为**模拟分辨率**：以 300dpi 为基准，dpi150/200 = 0.5×/0.667× 重采样（PNG 无真实 DPI
元数据，不声称物理 DPI）。noise 种子由 `SEED|unit|page|condition_name` sha256 派生。

用法（仓库根，必须 .venv）：
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/multiscale_grid.py --plan-only
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/multiscale_grid.py \
        --suite core --out-root build/tmp/calibration/multiscale \
        --results build/tmp/calibration/multiscale/multiscale_grid.results.json \
        --summary-json build/tmp/calibration/multiscale/multiscale_grid.summary.json
结果：完整 records 只写 build/tmp（不入库）；`--summary-json` 是单行紧凑摘要（可入库）。
"""
from __future__ import annotations

import argparse
import itertools
import json
import statistics
import sys
from collections import Counter
from pathlib import Path
from typing import Any

from PIL import Image

try:  # 脚本方式运行时同目录可见
    from common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, UnitInfo, crash_list, display_path,
        exe_info, find_unit, git_state, harness_rows, library_versions, reject_archive_output,
        run_cli_measure, score_run, sha256_file, sha256_json, stitch_truth_status,
        thresholds_info, utc_now, write_json,
    )
    from transform import apply_condition
except ImportError:  # pragma: no cover - 包方式导入
    from .common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, ROOT, SEED, UnitInfo, crash_list, display_path,
        exe_info, find_unit, git_state, harness_rows, library_versions, reject_archive_output,
        run_cli_measure, score_run, sha256_file, sha256_json, stitch_truth_status,
        thresholds_info, utc_now, write_json,
    )
    from .transform import apply_condition


GRID_SCHEMA_VERSION = PROTOCOL_SCHEMA_VERSION
GRID_ROOT = BUILD_TMP / "calibration"
DEFAULT_GRID_OUT_ROOT = GRID_ROOT / "multiscale"
V_UNITS = ("hanabi", "da_shi_sui_xiong_kou")
P_UNITS = ("kletka", "night_dancer", "old_man_and_sea", "staff_gallery")
SCALE_AXIS = (0.70, 1.00, 1.40)
ROTATION_AXIS = (-2.0, 0.0, 2.0)


def _axis_values(name: str) -> tuple[Any, ...]:
    return {
        "rotation": ROTATION_AXIS,
        "scale": SCALE_AXIS,
        "noise_sigma": (8.0, 15.0),
        "contrast": (0.90, 1.10),
        "jpeg_quality": (50, 80),
        "screenshot": ({"scale": 0.70, "quality": 70},),
        "dpi": (150, 200),
    }[name]


GRID_SUITES: list[dict[str, Any]] = [
    {"name": "V_rotate_x_scale", "scope": "core", "units": V_UNITS,
     "axes": ("rotation", "scale"), "purpose": "V 旋转 ±2° × 缩放 0.7–1.4"},
    {"name": "P_rotate_x_scale", "scope": "core", "units": P_UNITS,
     "axes": ("rotation", "scale"), "purpose": "P 旋转 ±2° × 缩放 0.7–1.4"},
    {"name": "V_noise_x_scale", "scope": "core", "units": V_UNITS,
     "axes": ("noise_sigma", "scale"), "purpose": "V 噪声 σ8/15 × 缩放 0.7–1.4"},
    {"name": "V_contrast_x_scale", "scope": "full", "units": V_UNITS,
     "axes": ("contrast", "scale"), "purpose": "V 对比度 ×0.90/1.10 × 缩放"},
    {"name": "V_jpeg_x_scale", "scope": "full", "units": V_UNITS,
     "axes": ("jpeg_quality", "scale"), "purpose": "V JPEG q50/q80 × 缩放"},
    {"name": "V_screenshot_x_scale", "scope": "full", "units": V_UNITS,
     "axes": ("screenshot", "scale"), "purpose": "V 截图(0.70,q70) × 缩放"},
    {"name": "V_dpi_x_scale", "scope": "full", "units": V_UNITS,
     "axes": ("dpi", "scale"), "purpose": "V 模拟 DPI 150/200 × 缩放"},
    {"name": "P_jpeg_x_scale", "scope": "full", "units": P_UNITS,
     "axes": ("jpeg_quality", "scale"), "purpose": "P JPEG q50/q80 × 缩放"},
    {"name": "P_contrast_x_scale", "scope": "full", "units": P_UNITS,
     "axes": ("contrast", "scale"), "purpose": "P 对比度 ×0.90/1.10 × 缩放"},
]
SUITE_BY_NAME = {suite["name"]: suite for suite in GRID_SUITES}
CORE_SUITE_NAMES = tuple(suite["name"] for suite in GRID_SUITES if suite["scope"] == "core")
FULL_SUITE_NAMES = tuple(suite["name"] for suite in GRID_SUITES)


def _value_label(axis: str, value: Any) -> str:
    if axis == "rotation":
        angle = float(value)
        if abs(angle) < 1e-9:
            return "rot-0"
        return f"rot-{'p' if angle > 0 else 'm'}{abs(angle):g}"
    if axis == "scale":
        return f"scale-{float(value):.2f}"
    if axis == "noise_sigma":
        return f"noise-sigma{float(value):g}"
    if axis == "contrast":
        return f"contrast-{float(value):.2f}"
    if axis == "jpeg_quality":
        return f"jpeg-q{int(value)}"
    if axis == "screenshot":
        return f"screenshot-s{float(value['scale']):.2f}q{int(value['quality'])}"
    if axis == "dpi":
        return f"dpi-{int(value)}"
    raise ValueError(f"unknown axis: {axis}")


def _step_for(axis: str, value: Any) -> dict[str, Any]:
    """把一个轴值展开成 transform.apply_condition 可消费的 condition + 几何元数据。"""
    if axis == "rotation":
        return {"axis": "rotation", "value": float(value), "name": "grid_rotation",
                "family": "rotation", "params": {"angle": float(value)}}
    if axis == "scale":
        return {"axis": "scale", "value": float(value), "name": "grid_scale",
                "family": "scale", "params": {"scale": float(value)}}
    if axis == "noise_sigma":
        return {"axis": "noise_sigma", "value": float(value),
                "name": f"grid_noise_sigma{float(value):g}",
                "family": "noise", "params": {"sigma": float(value)}}
    if axis == "contrast":
        return {"axis": "contrast", "value": float(value), "name": "grid_contrast",
                "family": "photometric", "params": {"factor": float(value)}}
    if axis == "jpeg_quality":
        return {"axis": "jpeg_quality", "value": int(value),
                "name": f"jpeg_q{int(value)}", "family": "compression",
                "params": {"quality": int(value)}}
    if axis == "screenshot":
        return {"axis": "screenshot", "value": dict(value),
                "name": f"screenshot_{float(value['scale']):.2f}_q{int(value['quality'])}",
                "family": "compression",
                "params": {"scale": float(value["scale"]), "quality": int(value["quality"])}}
    if axis == "dpi":
        return {"axis": "dpi", "value": int(value), "name": "grid_dpi", "family": "scale",
                "params": {"scale": float(value) / 300.0}}
    raise ValueError(f"unknown axis: {axis}")


def _step_geometry_preserving(step: dict[str, Any]) -> bool:
    if step["axis"] == "rotation":
        return abs(float(step["params"]["angle"])) < 1e-9
    if step["axis"] == "dpi":
        return abs(float(step["params"]["scale"]) - 1.0) < 1e-9
    if step["family"] == "scale":
        return abs(float(step["params"]["scale"]) - 1.0) < 1e-9
    if step["axis"] == "screenshot":
        return False
    return True


def _step_identity(step: dict[str, Any]) -> bool:
    if step["axis"] == "rotation":
        return abs(float(step["params"]["angle"])) < 1e-9
    if step["axis"] in ("scale", "dpi"):
        return abs(float(step["params"]["scale"]) - 1.0) < 1e-9
    return False


def expand_suite(suite: dict[str, Any], units: list[str] | None = None) -> list[dict[str, Any]]:
    """展开一个 suite 的 (unit, cell) 任务；units 可过滤（必须属于 suite.units）。"""
    selected = list(suite["units"]) if units is None else [u for u in suite["units"] if u in units]
    axes = tuple(suite["axes"])
    tasks: list[dict[str, Any]] = []
    for unit_id in selected:
        for combo in itertools.product(*(_axis_values(axis) for axis in axes)):
            values = dict(zip(axes, combo))
            steps = [_step_for(axis, values[axis]) for axis in axes]
            cell = "_".join(_value_label(axis, values[axis]) for axis in axes)
            tasks.append({
                "suite": suite["name"],
                "scope": suite["scope"],
                "unit": unit_id,
                "cell": cell,
                "axes": {axis: values[axis] for axis in axes},
                "steps": steps,
                "geometry_preserving": all(_step_geometry_preserving(step) for step in steps),
                "identity": all(_step_identity(step) for step in steps),
            })
    return tasks


def plan_grid(suite_scope: str = "core", units: list[str] | None = None) -> list[dict[str, Any]]:
    """按 scope（core/full/all）展开全部任务。"""
    if suite_scope == "core":
        names = CORE_SUITE_NAMES
    elif suite_scope in ("full", "all"):
        names = FULL_SUITE_NAMES
    else:
        raise ValueError(f"unknown suite scope: {suite_scope!r}")
    tasks: list[dict[str, Any]] = []
    for name in names:
        tasks.extend(expand_suite(SUITE_BY_NAME[name], units))
    return tasks


def generate_grid_inputs(
    unit: UnitInfo, task: dict[str, Any], dest_dir: Path, *, seed: int = SEED
) -> dict[str, Any]:
    """从 assessment 原图派生一个网格 cell 的输入；不改原图，返回输入 sha/尺寸记录。"""
    dest = Path(dest_dir)
    if dest.exists():
        for child in dest.iterdir():
            if child.is_file():
                child.unlink()
    dest.mkdir(parents=True, exist_ok=True)
    records: list[dict[str, Any]] = []
    output_images: list[str] = []
    for page_index, image_path in enumerate(unit.images):
        before = sha256_file(image_path)
        with Image.open(image_path) as opened:
            opened.load()
            image = opened.copy()
            for step in task["steps"]:
                condition = {
                    "name": step["name"], "family": step["family"], "params": step["params"],
                }
                image, _suffix = apply_condition(
                    image, condition, seed=seed, unit_id=unit.unit_id, page_index=page_index)
            output_path = dest / f"page_{page_index + 1:03d}.png"
            image.save(output_path, format="PNG")
        after = sha256_file(image_path)
        if before != after:
            raise RuntimeError(f"source image mutated during grid generation: {image_path}")
        with Image.open(output_path) as check:
            size, mode = check.size, check.mode
        records.append({
            "source": _display_source(image_path),
            "source_sha256": before,
            "output": _display_source(output_path),
            "output_sha256": sha256_file(output_path),
            "width": size[0],
            "height": size[1],
            "mode": mode,
        })
        output_images.append(str(output_path))
    return {
        "suite": task["suite"],
        "unit": task["unit"],
        "cell": task["cell"],
        "axes": task["axes"],
        "steps": [
            {key: step[key] for key in ("axis", "value", "name", "family", "params")}
            for step in task["steps"]
        ],
        "geometry_preserving": task["geometry_preserving"],
        "identity": task["identity"],
        "inputs": records,
        "images": output_images,
        "dest_dir": _display_source(dest),
    }


def _role_of(unit: UnitInfo) -> str:
    if unit.split == "holdout":
        return "holdout"
    if unit.has_measure_expected:
        return "dev_measure"
    if unit.has_staff_truth:
        return "dev_staff"
    return "dev_smoke"


def _cell_fingerprint(record: dict[str, Any]) -> dict[str, Any]:
    scores = record.get("scores") or {}
    measure = scores.get("measure") or {}
    staff = scores.get("staff") or {}
    return {
        "exit_code": (record.get("run") or {}).get("exit_code"),
        "measure_available": measure.get("available") if isinstance(measure, dict) else None,
        "measure_content_status": (
            measure.get("content_status") if isinstance(measure, dict) else None
        ),
        "tab": measure.get("tab") if isinstance(measure, dict) else None,
        "gate_failures": measure.get("gate_failures") if isinstance(measure, dict) else None,
        "staff_status": staff.get("status") if isinstance(staff, dict) else None,
        "staff_values": staff.get("values") if isinstance(staff, dict) else None,
        "audit": scores.get("audit"),
        "skeleton": scores.get("skeleton"),
    }


def _stat_block(values: list[float]) -> dict[str, Any]:
    if not values:
        return {"n": 0, "min": None, "median": None, "max": None}
    return {
        "n": len(values),
        "min": round(min(values), 6),
        "median": round(float(statistics.median(values)), 6),
        "max": round(max(values), 6),
    }


def build_summary(result: dict[str, Any]) -> dict[str, Any]:
    """由完整结果生成紧凑摘要（单行 JSON 入库；records 只留 build/tmp）。"""
    records = list(result.get("records") or [])
    by_suite: dict[str, list[dict[str, Any]]] = {}
    for record in records:
        by_suite.setdefault(str(record["suite"]), []).append(record)
    suites_out: dict[str, Any] = {}
    for suite in GRID_SUITES:
        suite_records = by_suite.get(suite["name"])
        if not suite_records:
            continue
        units_sorted = sorted({record["unit"] for record in suite_records})
        cells_sorted = sorted({record["cell"] for record in suite_records})
        exit_codes = Counter()
        tab_f1: list[float] = []
        tab_f1_by_unit: dict[str, list[float]] = {}
        tab_failures: list[dict[str, Any]] = []
        staff_status = Counter()
        audit_values: list[float] = []
        audit_by_unit: dict[str, list[float]] = {}
        crashes: list[dict[str, Any]] = []
        gate_failures: list[dict[str, Any]] = []
        for record in suite_records:
            scores = record.get("scores") or {}
            run = record.get("run") or {}
            exit_codes[str(run.get("exit_code"))] += 1
            unit_id, cell = record["unit"], record["cell"]
            reasons: list[str] = []
            if run.get("timed_out"):
                reasons.append("timeout")
            if run.get("exit_code") not in (0, None):
                reasons.append(f"exit_code={run.get('exit_code')}")
            dump = scores.get("dump") or {}
            if not dump.get("skeleton"):
                reasons.append("missing skeleton.json")
            if reasons:
                crashes.append({"unit": unit_id, "cell": cell, "reasons": reasons})
            measure = scores.get("measure") or {}
            staff = scores.get("staff") or {}
            if isinstance(staff, dict) and staff.get("status"):
                staff_status[str(staff["status"])] += 1
            gate: list[str] = []
            if isinstance(measure, dict) and measure.get("available") \
                    and measure.get("content_status") == "fail":
                gate.append("measure_gate:" + ",".join(measure.get("gate_failures") or []))
            if isinstance(staff, dict) and staff.get("status") == "fail":
                gate.append("staff_truth")
            if gate:
                gate_failures.append({"unit": unit_id, "cell": cell, "reasons": gate})
            tab = measure.get("tab") if isinstance(measure, dict) else None
            f1 = tab.get("f1") if isinstance(tab, dict) else None
            if isinstance(f1, (int, float)) and not isinstance(f1, bool):
                tab_f1.append(float(f1))
                tab_f1_by_unit.setdefault(unit_id, []).append(float(f1))
                record_failed = (
                    isinstance(measure, dict) and measure.get("content_status") == "fail"
                ) or (isinstance(staff, dict) and staff.get("status") == "fail")
                if record_failed:
                    tab_failures.append({
                        "unit": unit_id, "cell": cell, "f1": round(float(f1), 6),
                        "content_status": measure.get("content_status") if isinstance(measure, dict) else None,
                        "gate_failures": measure.get("gate_failures") if isinstance(measure, dict) else None,
                        "staff_status": staff.get("status") if isinstance(staff, dict) else None,
                    })
            audit = scores.get("audit") or {}
            summary = audit.get("summary") if isinstance(audit, dict) else None
            rate = summary.get("unexplained_ink_rate") if isinstance(summary, dict) else None
            if isinstance(rate, (int, float)) and not isinstance(rate, bool):
                audit_values.append(float(rate))
                audit_by_unit.setdefault(unit_id, []).append(float(rate))
        suites_out[suite["name"]] = {
            "scope": suite["scope"],
            "purpose": suite["purpose"],
            "units": units_sorted,
            "cells": cells_sorted,
            "runs": len(suite_records),
            "exit_codes": dict(sorted(exit_codes.items())),
            "crashes": crashes,
            "gate_failures": gate_failures,
            "tab_f1": {**_stat_block(tab_f1),
                       "by_unit": {unit: _stat_block(values)
                                   for unit, values in sorted(tab_f1_by_unit.items())}},
            "tab_failures": tab_failures,
            "staff_status": dict(sorted(staff_status.items())),
            "audit_unexplained_ink_rate": {
                **_stat_block(audit_values),
                "by_unit": {unit: _stat_block(values)
                            for unit, values in sorted(audit_by_unit.items())},
            },
            "identity_cells": sorted({
                record["cell"] for record in suite_records if record.get("identity")
            }),
        }
    all_crashes = [item for info in suites_out.values() for item in info["crashes"]]
    all_gates = [item for info in suites_out.values() for item in info["gate_failures"]]
    return {
        "schema_version": GRID_SCHEMA_VERSION,
        "kind": "cal1_multiscale_grid_summary",
        "generated_at": result.get("generated_at"),
        "seed": result.get("seed"),
        "git": result.get("git"),
        "exe": result.get("exe"),
        "exe_sha256_after": result.get("exe_sha256_after"),
        "exe_stable": result.get("exe_stable"),
        "libraries": result.get("libraries"),
        "thresholds": result.get("thresholds"),
        "parameters": result.get("parameters"),
        "suites": suites_out,
        "totals": {
            "runs": len(records),
            "crashes": len(all_crashes),
            "gate_failures": len(all_gates),
        },
    }


def run_grid(
    *,
    suite_scope: str = "core",
    units: list[str] | None = None,
    out_root: Path | str = DEFAULT_GRID_OUT_ROOT,
    results_path: Path | str | None = None,
    summary_path: Path | str | None = None,
    exe: Path | str | None = None,
    timeout: int = 300,
    resume: bool = False,
    verbose: bool = True,
) -> dict[str, Any]:
    out_root = Path(out_root)
    if not out_root.is_absolute():
        out_root = (ROOT / out_root).resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    results_path = Path(results_path) if results_path else out_root / "multiscale_grid.results.json"
    if not results_path.is_absolute():
        results_path = (ROOT / results_path).resolve()
    summary_path = Path(summary_path) if summary_path else out_root / "multiscale_grid.summary.json"
    if not summary_path.is_absolute():
        summary_path = (ROOT / summary_path).resolve()
    exe_path = Path(exe) if exe else None
    exe_before = exe_info(exe_path)
    tasks = plan_grid(suite_scope, units)
    partial_path = out_root / "multiscale_grid.partial.json"
    previous: dict[tuple[str, str, str], dict[str, Any]] = {}
    if resume and partial_path.is_file():
        try:
            loaded = json.loads(partial_path.read_text(encoding="utf-8"))
            if loaded.get("exe_sha256") in (None, exe_before.get("sha256")):
                previous = {
                    (record["suite"], record["unit"], record["cell"]): record
                    for record in loaded.get("records") or []
                }
        except (OSError, ValueError, KeyError):
            previous = {}
    thresholds = thresholds_info()
    unit_cache: dict[str, UnitInfo] = {}
    expected_cache: dict[str, Any] = {}
    records: list[dict[str, Any]] = []
    for index, task in enumerate(tasks, start=1):
        unit_id, suite_name, cell = task["unit"], task["suite"], task["cell"]
        unit = unit_cache.get(unit_id)
        if unit is None:
            unit = find_unit(unit_id)
            unit_cache[unit_id] = unit
        out_dir = out_root / "grid_out" / suite_name / unit_id / cell
        input_dir = out_root / "grid_inputs" / suite_name / unit_id / cell
        cached = previous.get((suite_name, unit_id, cell))
        if cached is not None and out_dir.is_dir() \
                and (cached.get("run") or {}).get("exit_code") is not None:
            records.append(cached)
            if verbose:
                print(f"[grid] {index}/{len(tasks)} {suite_name}/{unit_id}/{cell}: resume skip",
                      file=sys.stderr)
            continue
        role = _role_of(unit)
        generated = generate_grid_inputs(unit, task, input_dir, seed=SEED)
        images = [Path(path) for path in generated["images"]]
        dump_level = "eval" if role in ("dev_measure", "dev_staff") else "json"
        evaluate_staff = (
            role in ("dev_measure", "dev_staff")
            and bool(task["geometry_preserving"])
            and unit.has_staff_truth
        )
        if unit.has_measure_expected and unit_id not in expected_cache:
            from aiaomr_assess.measure import measure_expected as expected_loader

            expected_cache[unit_id] = expected_loader.load_measure_expected(unit.path)
        expected = expected_cache.get(unit_id)
        run = run_cli_measure(
            unit, images, out_dir, exe=exe_path, timeout=timeout,
            dump_level=dump_level, allowed_root=out_root,
        )
        scores = score_run(
            unit, out_dir, run, evaluate_staff=evaluate_staff,
            expected=expected, thresholds=thresholds["values"],
        )
        record: dict[str, Any] = {
            "suite": suite_name,
            "unit": unit_id,
            "class": unit.cls,
            "split": unit.split,
            "role": role,
            "cell": cell,
            "axes": task["axes"],
            "steps": generated["steps"],
            "geometry_preserving": task["geometry_preserving"],
            "identity": task["identity"],
            "expects_measure": unit.has_measure_expected,
            "out_dir": display_path(out_dir),
            "input": {
                "dest_dir": generated["dest_dir"],
                "files": generated["inputs"],
                "digest": sha256_json([item["output_sha256"] for item in generated["inputs"]]),
            },
            "run": {
                key: run.get(key) for key in (
                    "command", "exit_code", "duration_ms", "timed_out",
                    "stdout_path", "stderr_path", "events_end", "stderr_tail",
                )
            },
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
            "schema_version": GRID_SCHEMA_VERSION,
            "kind": "cal1_multiscale_grid_partial",
            "exe_sha256": exe_before.get("sha256"),
            "records": records,
        })
        if verbose:
            measure = scores.get("measure") or {}
            staff = scores.get("staff") or {}
            audit = scores.get("audit") or {}
            f1 = (measure.get("tab") or {}).get("f1") if isinstance(measure, dict) else None
            print(
                f"[grid] {index}/{len(tasks)} {suite_name}/{unit_id}/{cell}: "
                f"exit={run.get('exit_code')} duration_ms={run.get('duration_ms')} "
                f"tab_f1={f1} staff={staff.get('status') if isinstance(staff, dict) else None} "
                f"unexplained={((audit.get('summary') or {}).get('unexplained_ink_rate')) if isinstance(audit, dict) else None}",
                file=sys.stderr,
            )
    exe_after = exe_info(exe_path)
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
                "suite": record["suite"], "unit": record["unit"], "cell": record["cell"],
                "role": record["role"], "reasons": reasons,
            })
    result: dict[str, Any] = {
        "schema_version": GRID_SCHEMA_VERSION,
        "kind": "cal1_multiscale_grid",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "exe": exe_before,
        "exe_sha256_after": exe_after.get("sha256"),
        "exe_stable": exe_before.get("sha256") == exe_after.get("sha256"),
        "libraries": library_versions(),
        "thresholds": thresholds,
        "parameters": {
            "suite_scope": suite_scope,
            "suites": [suite["name"] for suite in GRID_SUITES
                       if suite["scope"] == "core" or suite_scope in ("full", "all")],
            "units_filter": list(units) if units else None,
            "until": "measure",
            "deterministic": "not_run_single_pass",
            "stub": "explicit --provider stub --stub-path tools/assessment/fixtures/stub/<class>",
            "noise_seed_derivation": "sha256(f'{SEED}|{unit}|{page_index}|{step_name}')[:8] -> uint64",
            "dpi_note": "模拟 DPI：以 300dpi 为基准重采样（dpi150=0.5x、dpi200=0.667x）；PNG 无真实 DPI 元数据",
            "order_note": "每个 cell 按 suites.axes 顺序依次施加（非 scale 轴先，scale 最后）",
            "note": "输入仅由 assessment 原图派生到 build/tmp/calibration；原图不改；"
                    "几何变换条件不评像素坐标级 staff truth（报 skipped）；"
                    "这是 C3 回归网格，不是 C1 holdout 泛化证明；不改默认阈值",
        },
        "suites": [
            {key: suite[key] for key in ("name", "scope", "units", "axes", "purpose")}
            for suite in GRID_SUITES
        ],
        "records": records,
        "summary": {
            "records": len(records),
            "crashes": crashes,
            "gate_failures": gate_failures,
            "baseline_cells": [
                _cell_fingerprint(record) for record in records if record.get("identity")
            ],
            "by_unit": dict(Counter(record["unit"] for record in records)),
        },
    }
    write_json(results_path, result)
    summary = build_summary(result)
    summary_path.parent.mkdir(parents=True, exist_ok=True)
    summary_path.write_text(
        json.dumps(summary, ensure_ascii=False, separators=(",", ":")) + "\n",
        encoding="utf-8",
    )
    if verbose:
        print(
            f"[grid] wrote {display_path(results_path)}; records={len(records)} "
            f"crashes={len(crashes)} gate_failures={len(gate_failures)} "
            f"exe_stable={result['exe_stable']}; summary={display_path(summary_path)}",
            file=sys.stderr,
        )
    return result


def plan_only_payload(suite_scope: str = "core", units: list[str] | None = None) -> dict[str, Any]:
    tasks = plan_grid(suite_scope, units)
    by_suite: dict[str, dict[str, Any]] = {}
    for task in tasks:
        entry = by_suite.setdefault(task["suite"], {
            "scope": task["scope"], "cells": [], "units": [], "runs": 0,
        })
        if task["cell"] not in entry["cells"]:
            entry["cells"].append(task["cell"])
        if task["unit"] not in entry["units"]:
            entry["units"].append(task["unit"])
        entry["runs"] += 1
    return {
        "schema_version": GRID_SCHEMA_VERSION,
        "kind": "cal1_multiscale_grid_plan",
        "suite_scope": suite_scope,
        "runs": len(tasks),
        "suites": by_suite,
        "tasks": [
            {key: task[key] for key in ("suite", "unit", "cell", "axes", "identity",
                                        "geometry_preserving")}
            for task in tasks
        ],
    }


def _display_source(path: Path) -> str:
    try:
        return Path(path).resolve().relative_to(ROOT.resolve()).as_posix()
    except ValueError:
        return str(path)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="CAL-1 multi-scale grid protocol (V/P rotate×scale, V noise×scale, ...; stub only)"
    )
    parser.add_argument("--suite", default="core", choices=["core", "full", "all"],
                        help="core = 3 required matrices (66 runs); full/all = all 9 matrices (156 runs)")
    parser.add_argument("--units", nargs="*", default=None,
                        help="restrict units (must be in suite units); default all suite units")
    parser.add_argument("--plan-only", action="store_true",
                        help="print fixed plan (no CLI runs, no files written)")
    parser.add_argument("--out-root", default=str(DEFAULT_GRID_OUT_ROOT))
    parser.add_argument("--results", default=None,
                        help="full records JSON (default <out-root>/multiscale_grid.results.json)")
    parser.add_argument("--summary-json", default=None,
                        help="single-line compact summary (default <out-root>/multiscale_grid.summary.json)")
    parser.add_argument("--exe", default=None)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--resume", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    args = build_parser().parse_args(argv)
    try:
        if args.plan_only:
            payload = plan_only_payload(args.suite, args.units)
            print(json.dumps(payload, ensure_ascii=False, indent=2))
            return 0
        result = run_grid(
            suite_scope=args.suite,
            units=args.units,
            out_root=args.out_root,
            results_path=reject_archive_output(args.results) if args.results else None,
            summary_path=(reject_archive_output(args.summary_json)
                          if args.summary_json else None),
            exe=args.exe,
            timeout=args.timeout,
            resume=args.resume,
        )
        print(json.dumps({
            "runs": result["summary"]["records"],
            "crashes": len(result["summary"]["crashes"]),
            "gate_failures": len(result["summary"]["gate_failures"]),
            "exe_stable": result["exe_stable"],
            "results": _display_source(Path(args.results)) if args.results else None,
            "summary": _display_source(Path(args.summary_json)) if args.summary_json else None,
        }, ensure_ascii=False))
        return 0
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        print(f"multiscale_grid: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
