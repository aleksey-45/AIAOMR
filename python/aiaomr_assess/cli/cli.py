"""AIAOMR assessment 运行器。

发现 assessment 下所有有 truth 的 ready 单元，逐个调用 C++ CLI：

- 默认 `--until purify`：M1 smoke（页数/内容框/掩码尺寸/审核图），行为与旧版兼容；
- `--until skeleton`：P 单元跑骨架层，按 `expected/skeleton.json` + truth 计算
  plan §6.3 指标/门、写 report.json/report.md，并把 skeleton dump 拷进 review 目录；
- `--until measure`：再跑 measure 层（M3），按 `expected/measure.json` + truth 计算
  note_f1/bar_duration_ok/coverage/fabrication/multi_rest_expansion 等；P 与 V/hanabi 按 truth 门，
  无 truth 单元只 smoke。休止符 R5 也按 expected.gated 进硬门。

只做编排/校验/评分，不实现读谱业务；不新增 C++ truth 读取。
退出码：0 全部门 pass；1 有失败或有 pending（未接线 ≠ 通过）；2 工具/数据错误；3 参数错误。
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import traceback
from datetime import datetime
from pathlib import Path
from typing import Any

from ..core import expected as expected_loader
from ..measure import measure as measure_mod
from ..measure import measure_expected as measure_expected_loader
from ..measure import measure_truth as measure_truth_loader
from ..report import report as report_writer
from ..skeleton import skeleton as skeleton_mod
from ..staff import staff as staff_mod
from ..truth import truth as truth_loader
from .cli_io import display_path, file_info, parse_events, read_json
from .cli_measure import run_measure_smoke_unit, run_measure_unit, run_purify_unit
from .cli_measure_review import (
    _measure_result_dict,
    _measure_truth_info,
    _write_measure_conflicts,
    _write_measure_review,
    _write_measure_smoke_review,
)
from .cli_notes import (
    NOTES_MEASURE,
    NOTES_SKELETON,
    build_formal_notes,
    build_notes_detail,
    build_write_notes,
)
from .cli_pages import (
    PAGE_ID_RE,
    PAGE_SOURCE_RE,
    _page_checks_failed,
    check_purify,
    frame_order_checks,
    page_semantics_checks,
    parse_page_source_frames,
)
from .cli_prepare import (
    ArgumentParser,
    _DataError,
    _degraded_entries,
    _exit_code,
    _formalize_result,
    _gate_summary,
    _prepare_measure,
    _prepare_skeleton,
    _summarize,
    _truth_path_or_raise,
    _unit_metrics_summary,
    _update_review_index_summary,
    build_parser,
    default_run_name,
)
from .cli_run import (
    _CLI_HELP_CACHE,
    UnsafeCleanError,
    _attach_final_gp,
    _clean,
    _clean_review_root,
    _copy_if_absent,
    _exe_run_help,
    _exe_supports,
    _fast_path_enabled,
    allow_clean_root,
    controlled_roots,
    copy_measure_review,
    copy_skeleton_review,
    register_review_root,
    review_root_allowed,
    run_cli,
)
from .cli_skeleton import _truth_info, run_skeleton_unit
from .cli_units import (
    ASSESSMENT,
    CLASSES,
    DEFAULT_EXE,
    EXIT_BAD_ARGS,
    EXIT_FAILED,
    EXIT_OK,
    EXIT_TOOL_ERROR,
    INSTRUMENTS,
    MEASURE_JSON_NAMES,
    MEASURE_RENDER_NAMES,
    REVIEW_JSON_NAMES,
    REVIEW_RENDER_NAMES,
    ROOT,
    STITCH_DOMAINS,
    UNTIL_CHOICES,
    Unit,
    UnitError,
    default_temp_root,
    discover,
    manifest_stitch_domain,
    validate_stitch_domains,
)

__all__ = [
    "ASSESSMENT",
    "CLASSES",
    "DEFAULT_EXE",
    "EXIT_BAD_ARGS",
    "EXIT_FAILED",
    "EXIT_OK",
    "EXIT_TOOL_ERROR",
    "INSTRUMENTS",
    "MEASURE_JSON_NAMES",
    "MEASURE_RENDER_NAMES",
    "PAGE_ID_RE",
    "PAGE_SOURCE_RE",
    "REVIEW_JSON_NAMES",
    "REVIEW_RENDER_NAMES",
    "ROOT",
    "STITCH_DOMAINS",
    "UNTIL_CHOICES",
    "_CLI_HELP_CACHE",
    "ArgumentParser",
    "Unit",
    "UnitError",
    "UnsafeCleanError",
    "_DataError",
    "_attach_final_gp",
    "_clean",
    "_clean_review_root",
    "_copy_if_absent",
    "_degraded_entries",
    "_exe_run_help",
    "_exe_supports",
    "_exit_code",
    "_fast_path_enabled",
    "_formalize_result",
    "_gate_summary",
    "_measure_result_dict",
    "_measure_truth_info",
    "_page_checks_failed",
    "_prepare_measure",
    "_prepare_skeleton",
    "_select_units",
    "_summarize",
    "_truth_info",
    "_truth_path_or_raise",
    "_unit_metrics_summary",
    "_update_review_index_summary",
    "_write_measure_conflicts",
    "_write_measure_review",
    "_write_measure_smoke_review",
    "allow_clean_root",
    "build_parser",
    "check_purify",
    "controlled_roots",
    "copy_measure_review",
    "copy_skeleton_review",
    "default_temp_root",
    "discover",
    "display_path",
    "expected_loader",
    "file_info",
    "frame_order_checks",
    "main",
    "manifest_stitch_domain",
    "measure_expected_loader",
    "measure_mod",
    "measure_truth_loader",
    "page_semantics_checks",
    "parse_events",
    "parse_page_source_frames",
    "read_json",
    "register_review_root",
    "report_writer",
    "review_root_allowed",
    "run_cli",
    "run_measure_smoke_unit",
    "run_measure_unit",
    "run_purify_unit",
    "run_skeleton_unit",
    "run_staff_unit",
    "skeleton_mod",
    "staff_mod",
    "subprocess",
    "truth_loader",
    "validate_stitch_domains",
]


def run_staff_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                   timeout: int, expected: dict[str, Any] | None = None,
                   deterministic: bool = False,
                   keep_out: bool = False) -> dict[str, Any]:
    """staff truth 门；若单元还有 expected/measure.json，在同一次 CLI dump 上再跑 measure 门。

    staff_truth 与 expected/measure.json 同时存在的单元（P/kletka、P/night_dancer、
    P/old_man_and_sea、V/hanabi）此前只评 staff，measure 硬门（含 tab_slide_notes）从不执行；
    这里复用第一次 run_cli 的 out_dir/dump，measure 指标与 run_measure_unit 同口径。
    """
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir, allowed_root=out_root)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    staff_truth = unit.manifest.get("staff_truth") or {}
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "staff", "dev_only": False,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": {"type": "staff_symbols",
                  "path": display_path(unit.path / str(staff_truth.get("truth", "")))},
    }
    first = run_cli(exe, unit, out_dir, review_root, timeout, "write",
                    dump_level="eval" if expected is not None else "json",
                    review_level="full")
    if first["exit_code"] not in (0, None) and first["status"] != "timeout":
        first = run_cli(exe, unit, out_dir, review_root, timeout, "measure",
                        dump_level="eval" if expected is not None else "json",
                        review_level="full", review=False)
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")
    staff_path = out_dir / "dump" / "staff" / "staff.json"
    if skeleton_dump is None or not staff_path.is_file():
        return {**base, "status": "error", "events": events, "exit_code": exit_code,
                "error": "CLI 未产出 skeleton/staff dump",
                "duration_ms": first["duration_ms"]}
    staff_dump = json.loads(staff_path.read_text(encoding="utf-8"))
    truth = staff_mod.load_truth(unit.path, unit.manifest)
    accidental_bars = staff_truth.get("accidental_bars") or []
    accidental_range = ((int(accidental_bars[0]), int(accidental_bars[1]))
                        if len(accidental_bars) >= 2 else None)
    gated_counts = bool(staff_truth.get("counts_gated", True))
    evaluation = staff_mod.evaluate(truth, staff_dump, skeleton_dump,
                                    accidental_range, gated_counts, expected)

    # 同一次 CLI dump 上追加 measure 门；deterministic 与 measure 模式一致，
    # 默认再跑一遍 CLI 比对 hash（--no-deterministic 时该门 pending，不算通过）。
    measure_result: dict[str, Any] | None = None
    measure_evaluation: dict[str, Any] | None = None
    measure_error: str | None = None
    thresholds: dict[str, Any] | None = None
    second_run: dict[str, Any] | None = None
    if expected is not None:
        thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
        measure_dump = measure_mod.load_measure_dump(out_dir / "dump" / "measure")
        if measure_dump is None:
            measure_error = f"CLI 未产出 measure dump（exit={exit_code}）"
            measure_result = {
                "status": "error", "schema": "missing", "metrics": {},
                "failures": [measure_error], "pending": [], "error": measure_error,
                "record_only": measure_expected_loader.record_only(expected),
            }
        else:
            second_dump_dir: Path | None = None
            if deterministic:
                second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
                _clean(second_out_dir, allowed_root=out_root)
                second = run_cli(exe, unit, second_out_dir, review_root, timeout,
                                 "measure", dump_level="json", review=False)
                second_run = {
                    "duration_ms": second["duration_ms"],
                    "exit_code": second["exit_code"],
                    "status": second["status"],
                }
                second_dump = measure_mod.load_measure_dump(
                    second_out_dir / "dump" / "measure")
                if second_dump is not None:
                    second_dump_dir = second_dump.dump_dir
            measure_evaluation = measure_mod.evaluate_measure(
                expected, dump=measure_dump, skeleton_dump=skeleton_dump,
                second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
                exit_code=exit_code or 0, events=events, thresholds=thresholds)
            if deterministic and not keep_out:
                _clean(out_dir.parent / f"{out_dir.name}.run2", allowed_root=out_root)
            measure_result = _measure_result_dict(measure_evaluation, thresholds)
            measure_result["truth"] = _measure_truth_info(expected)
            measure_result["expected_path"] = display_path(
                measure_expected_loader.expected_measure_path(unit.path))
            measure_result["expected_pending"] = list(expected.get("pending") or [])

    purify = check_purify(unit, out_dir, review_dir)
    copy_skeleton_review(out_dir, review_dir)
    copy_measure_review(out_dir, review_dir)
    json_dir = review_dir / "json"
    json_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(staff_path, json_dir / "staff.json")
    pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks.update(evaluation["checks"])
    checks.update({
        "exit_ok": exit_code == 0,
        "events_ok": bool(events) and events[-1].get("event") == "run.finished",
        "staff_dump_present": True,
        "review_staff_json": (json_dir / "staff.json").is_file(),
        "review_page_review": any(
            list(review_dir.glob(f"page_*.{stage}.review.png"))
            for stage in ("purify", "skeleton", "staff", "measure")),
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    })
    if expected is not None:
        checks["measure_evaluated"] = measure_evaluation is not None
        checks["measure_dump_present"] = (measure_result or {}).get("schema") != "missing"
        checks["measure_schema_tab"] = (
            (measure_result or {}).get("schema") == measure_mod.SCHEMA_TAB)
    _attach_final_gp(out_dir, review_dir, unit, base, checks, events)

    # 单元 pass 需 staff 与 measure 组件都 pass；fail/pending/error 优先级沿用汇总口径。
    component_statuses = [evaluation["status"]]
    if measure_evaluation is not None:
        component_statuses.append(measure_evaluation["status"])
    if "error" in component_statuses:
        status = "error"
    elif "fail" in component_statuses:
        status = "fail"
    elif "pending" in component_statuses:
        status = "pending"
    else:
        status = "pass"
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif not checks["exit_ok"] or not checks["events_ok"]:
        status = "fail"
    elif measure_error is not None:
        status = "error"
    if _page_checks_failed(checks) and status != "error":
        status = "fail"

    failures = list(evaluation["failures"])
    pending: list[str] = [f"staff: {line}" for line in evaluation.get("pending") or []]
    if measure_result is not None:
        failures += [f"measure: {line}" for line in measure_result.get("failures") or []]
        if measure_result.get("status") == "pending":
            pending += [f"measure: {line}" for line in measure_result.get("pending") or []]
    result = {
        **base,
        "status": status,
        "second_run": second_run,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": len(skeleton_dump.systems),
        "cells": len(skeleton_dump.measures),
        "staff": {"status": evaluation["status"],
                  "gated_counts": evaluation["gated_counts"],
                  "metrics": evaluation["metrics"],
                  "count_mismatch": evaluation["count_mismatch"],
                  "accidental_checks": evaluation["accidental_checks"]},
        "metrics": evaluation["metrics"],
        "failures": failures,
        "pending": pending,
    }
    if measure_result is not None:
        result["measure"] = measure_result
    if expected is not None:
        result["expected_pending"] = list(expected.get("pending") or [])
    if measure_error is not None:
        result["error"] = measure_error
    return result


def _select_units(args: argparse.Namespace) -> list[Unit]:
    selected = {args.case} if args.case else None
    units = discover(selected, include_dev_only=args.until == "measure")
    if args.set:
        cls, instrument = _parse_set_selection(args.set)
        units = [unit for unit in units
                 if unit.cls == cls and (instrument is None or unit.instrument == instrument)]
    if args.instrument is not None:
        requested = [part.strip() for part in args.instrument.split(",") if part.strip()]
        if not requested:
            raise ValueError("--instrument 不能为空")
        unknown = [part for part in requested if part not in INSTRUMENTS]
        if unknown:
            raise ValueError(
                f"--instrument 未知: {', '.join(unknown)}"
                f"（可选 {', '.join(INSTRUMENTS)}）")
        units = [unit for unit in units if unit.instrument in requested]
    return units


def _parse_set_selection(value: str) -> tuple[str, str | None]:
    """解析 `--set`：assessment/P、assessment/P/piano、P/bass -> (class, instrument)。"""
    parts = [part for part in value.replace("\\", "/").strip("/").split("/")
             if part not in ("", ".")]
    cls_index = next((i for i, part in enumerate(parts) if part in CLASSES), None)
    if cls_index is None:
        raise ValueError(f"--set 缺少 class 目录（可选 {', '.join(CLASSES)}）: {value!r}")
    tail = parts[cls_index:]
    if len(tail) == 1:
        return tail[0], None
    if len(tail) == 2 and tail[1] in INSTRUMENTS:
        return tail[0], tail[1]
    raise ValueError(
        f"--set 只接受 assessment/<class> 或 assessment/<class>/<instrument>: {value!r}"
        f"（instrument 可选 {', '.join(INSTRUMENTS)}）")


def review_root_for(override: str | None, root: Path | None = None) -> Path:
    """review 根目录：默认 <root>/assessment/review；自定义根必须位于受控生成目录。

    受控范围：<root>/assessment/review（含自身/子目录）或 <root>/build/tmp 的严格子目录。
    拒绝仓库根、语料目录（assessment/P|V|S）、任意系统目录、含 '..' 的路径与空串；
    非法时抛 UnsafeCleanError（main 映射为参数错误退出码 3）。
    """
    base = Path(root).resolve() if root is not None else Path(ROOT).resolve()
    default_root = base / "assessment" / "review"
    if override is None:
        return register_review_root(default_root)
    raw = str(override).strip()
    if not raw:
        raise UnsafeCleanError("--review-root 不能为空")
    candidate_raw = Path(override)
    if any(part == ".." for part in candidate_raw.parts):
        raise UnsafeCleanError("--review-root 不允许包含 '..'")
    candidate = candidate_raw if candidate_raw.is_absolute() else base / candidate_raw
    candidate = candidate.resolve()
    if not review_root_allowed(candidate, base):
        _, tmp_root = controlled_roots(base)
        raise UnsafeCleanError(
            f"--review-root 必须在 {default_root} 或 {tmp_root} 下，拒绝: {override}")
    return register_review_root(candidate)


def _exception_result(unit: Any, exc: Exception) -> dict[str, Any]:
    """runner 未捕获异常 -> report 的 error 条目（A11/C5：异常也必须产出 report）。"""
    return {
        "id": unit.unit_id,
        "class": unit.cls,
        "instrument": getattr(unit, "instrument", None),
        "display_name": getattr(unit, "display_name", unit.unit_id),
        "mode": "error",
        "dev_only": bool(getattr(unit, "is_dev_only", False)),
        "status": "error",
        "error": f"{type(exc).__name__}: {exc}",
        "exception_type": type(exc).__name__,
        "events": [],
        "checks": {},
        "metrics": {},
        "failures": [],
        "pending": [],
        "review_dir": None,
        "out_dir": None,
        "duration_ms": 0,
    }


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    exe = Path(args.exe)
    if not exe.is_file():
        print(f"missing executable: {exe}", file=sys.stderr)
        return EXIT_TOOL_ERROR
    if args.timeout <= 0:
        print("--timeout must be positive", file=sys.stderr)
        return EXIT_BAD_ARGS

    # 参数期校验 review 根（P0-1）：早于发现/清理，非法时退出码 3，不删除任何目录。
    try:
        review_root = review_root_for(args.review_root)
    except UnsafeCleanError as exc:
        print(f"--review-root 非法: {exc}", file=sys.stderr)
        return EXIT_BAD_ARGS

    try:
        units = _select_units(args)
    except UnitError as exc:
        print(f"assessment 单元数据错误: {exc}", file=sys.stderr)
        return EXIT_TOOL_ERROR
    except ValueError as exc:
        print(f"参数错误: {exc}", file=sys.stderr)
        return EXIT_BAD_ARGS
    if not units:
        if args.case or args.set or args.instrument:
            print("no ready units with truth for --case/--set/--instrument selection",
                  file=sys.stderr)
            return EXIT_BAD_ARGS
        print("no ready units with truth found", file=sys.stderr)
        return EXIT_TOOL_ERROR
    domain_errors = validate_stitch_domains(units)
    if domain_errors:
        for line in domain_errors:
            print(f"manifest stitch_domain 非法: {line}", file=sys.stderr)
        return EXIT_TOOL_ERROR

    # --run-name 只作报告里的标签（默认取 case 名/set 目录名），不再参与目录命名。
    run_name = args.run_name or default_run_name(args.case, args.set)
    # 每次 review 直接覆盖上一次：review 目录是纯生成物（.gitignore），跑之前整体清空，
    # 保证目录里只有本次 run 的单元与报告（不会残留上次的 P/V 单元或累积 index）。
    # P0-1：只删已知产物子项（P/V/S/single、report/index），保留其它内容（如 other/keep）。
    try:
        _clean_review_root(review_root)
    except UnsafeCleanError as exc:
        print(f"review 清理被拒绝: {exc}", file=sys.stderr)
        return EXIT_BAD_ARGS
    review_root.mkdir(parents=True, exist_ok=True)
    out_is_temp = args.out is None
    if out_is_temp:
        out_root = Path(tempfile.mkdtemp(prefix="aiaomr_assess_", dir=default_temp_root()))
    else:
        out_root = Path(args.out)
        if not out_root.is_absolute():
            out_root = (ROOT / out_root).resolve()
        out_root.mkdir(parents=True, exist_ok=True)
    # --out 不限制位置；登记后只允许清理其下 <class>/<unit> 单元目录。
    allow_clean_root(out_root)
    if args.report is None:
        report_path = review_root / "report.json"
    else:
        report_path = Path(args.report)
        if not report_path.is_absolute():
            report_path = (ROOT / report_path).resolve()

    # 先加载 expected/truth，任何数据错误在跑之前失败（退出码 2）。
    prepared: list[tuple[Unit, dict[str, Any], Any]] = []
    try:
        if args.until == "skeleton":
            prepared = list(_prepare_skeleton(units))
        elif args.until == "measure":
            prepared = list(_prepare_measure(units))
    except _DataError as exc:
        print(f"expected/truth 数据错误: {exc}", file=sys.stderr)
        return EXIT_TOOL_ERROR

    prepared_ids = {item[0].unit_id for item in prepared}
    active_units = {item[0].unit_id for item in prepared if item[1]}
    dev_units = {unit.unit_id for unit in units if unit.is_dev_only}
    try:
        def run_unit(unit: Any) -> dict[str, Any]:
            """跑一个 unit 并返回 result（含 formal 降级与 stitch_domain）；异常转 error 条目。"""
            try:
                if args.until == "measure" and unit.unit_id in dev_units:
                    print(f"[assess] {unit.cls}/{unit.unit_id} (measure dev-only smoke)",
                          file=sys.stderr)
                    result = run_measure_smoke_unit(
                        exe, unit, out_root, review_root, args.timeout)
                elif args.until == "measure" and unit.manifest.get("staff_truth"):
                    expected = next((item[1] for item in prepared
                                     if item[0].unit_id == unit.unit_id), None)
                    label = "staff truth+measure" if expected is not None else "staff truth"
                    print(f"[assess] {unit.cls}/{unit.unit_id} ({label})",
                          file=sys.stderr)
                    result = run_staff_unit(
                        exe, unit, out_root, review_root, args.timeout,
                        expected=expected,
                        deterministic=not args.no_deterministic,
                        keep_out=args.keep_out)
                elif args.until == "skeleton" and unit.unit_id in active_units:
                    expected = next(item[1] for item in prepared
                                    if item[0].unit_id == unit.unit_id)
                    truth_source = next(item[2] for item in prepared
                                        if item[0].unit_id == unit.unit_id)
                    print(f"[assess] {unit.cls}/{unit.unit_id} (skeleton)", file=sys.stderr)
                    result = run_skeleton_unit(
                        exe, unit, expected, truth_source, out_root, review_root,
                        args.timeout, not args.no_deterministic, args.keep_out)
                elif args.until == "measure" and unit.unit_id in active_units:
                    expected = next(item[1] for item in prepared
                                    if item[0].unit_id == unit.unit_id)
                    print(f"[assess] {unit.cls}/{unit.unit_id} (measure)", file=sys.stderr)
                    result = run_measure_unit(
                        exe, unit, expected, out_root, review_root,
                        args.timeout, not args.no_deterministic, args.keep_out)
                else:
                    print(f"[assess] {unit.cls}/{unit.unit_id} (purify smoke)", file=sys.stderr)
                    result = run_purify_unit(exe, unit, out_root, review_root, args.timeout)
                result["stitch_domain"] = manifest_stitch_domain(unit)
            except Exception as exc:  # noqa: BLE001 - 任何 runner 异常都要进 report 的 error 条目
                traceback.print_exc(file=sys.stderr)
                print(f"[assess] {unit.cls}/{unit.unit_id}: unhandled exception: "
                      f"{type(exc).__name__}: {exc}", file=sys.stderr)
                result = _exception_result(unit, exc)
            if args.formal:
                result = _formalize_result(result)
            result["instrument"] = unit.instrument
            print(f"[assess] {unit.cls}/{unit.unit_id}: {result['status']}", file=sys.stderr)
            return result

        jobs = min(max(1, args.jobs), os.cpu_count() or 1)
        previous_threads = os.environ.get("AIAOMR_THREADS")
        try:
            if jobs > 1 and previous_threads is None:
                # 并行 unit 时下调每个子进程的格级线程数，避免 CPU 过订阅。jobs=4 是评估默认：
                # 干净窗口 sweep 实测 T=3 最划算（74.4 s / 728 s CPU；T=2 83.7 s / 636 s，
                # T=4 72.8 s / 813 s，T=4 多 28% CPU 只换 2% 墙钟）；其它 jobs 未实测，保持 8//jobs。
                os.environ["AIAOMR_THREADS"] = "3" if jobs == 4 else str(max(1, 8 // jobs))
            if jobs == 1 or len(units) <= 1:
                results: list[dict[str, Any]] = [run_unit(unit) for unit in units]
            else:
                from concurrent.futures import ThreadPoolExecutor

                with ThreadPoolExecutor(max_workers=min(jobs, len(units))) as pool:
                    results = list(pool.map(run_unit, units))
        finally:
            if previous_threads is None:
                os.environ.pop("AIAOMR_THREADS", None)
            else:
                os.environ["AIAOMR_THREADS"] = previous_threads

        summary = _summarize(results)
        gate_summary = _gate_summary(results)
        degraded_entries = _degraded_entries(results)
        exit_code = _exit_code(results)
        notes = (NOTES_SKELETON if args.until == "skeleton"
                 else NOTES_MEASURE)
        notes_detail = build_notes_detail(args.until, units, prepared_ids)
        notes_detail.extend(build_write_notes(results))
        if args.formal:
            notes_detail.extend(build_formal_notes(summary, gate_summary, degraded_entries))
        report = {
            "schema_version": 1,
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "mode": ("M1-smoke" if args.until == "purify" else args.until),
            "until": args.until,
            "run_name": run_name,
            "formal": bool(args.formal),
            "exe": file_info(exe),
            "out_root": str(out_root),
            "out_is_temp": out_is_temp,
            "review_root": display_path(review_root),
            "notes": notes,
            "notes_detail": notes_detail,
            "units": results,
            "summary": {**summary, "dev_only": len(dev_units)},
            "gate_summary": {**gate_summary, "dev_only": len(dev_units)},
            "degraded": degraded_entries,
            "dev_only_units": sorted(dev_units),
            "exit_code": exit_code,
        }
        review_report_path = review_root / "report.json"
        targets = [report_path]
        if review_report_path.resolve() != report_path.resolve():
            targets.append(review_report_path)
        if not out_is_temp:
            out_report_path = out_root / "report.json"
            if out_report_path.resolve() not in {target.resolve() for target in targets}:
                targets.append(out_report_path)
        report["report_paths"] = [display_path(target) for target in targets]
        index_path = None
        try:
            index_path = _update_review_index_summary(review_root, report)
        except Exception as exc:  # noqa: BLE001 - A9：index 写失败必须可见并返回非零
            index_error = f"{type(exc).__name__}: {exc}"
            print(f"[assess] review index summary failed: {index_error}", file=sys.stderr)
            report["index_error"] = index_error
            report["notes_detail"] = [
                *report["notes_detail"],
                f"review index 写失败：{index_error}（A9：退出码按工具错误处理）",
            ]
            if exit_code == EXIT_OK:
                exit_code = EXIT_TOOL_ERROR
            report["exit_code"] = exit_code
        for target in targets:
            report_writer.write_report(report, target)
        print("[assess] report: " +
              ", ".join(display_path(target) for target in targets) +
              (f"; index: {display_path(index_path)}" if index_path else ""),
              file=sys.stderr)
        if args.json:
            # Windows 控制台默认 GBK，报告里可能有箭头/特殊符号；stdout JSON 用 ASCII 转义保证可输出。
            print(json.dumps(report, ensure_ascii=True))
        return exit_code
    finally:
        if out_is_temp:
            if args.keep_out:
                print(f"[assess] temp out kept: {out_root}", file=sys.stderr)
            else:
                shutil.rmtree(out_root, ignore_errors=True)
                print(f"[assess] temp out removed: {out_root}", file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
