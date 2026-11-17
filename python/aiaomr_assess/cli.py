"""AIAOMR assessment 运行器。

发现 assessment 下所有有 truth 的 ready 单元，逐个调用 C++ CLI：

- 默认 `--until purify`：M1 smoke（页数/内容框/掩码尺寸/审核图），行为与旧版兼容；
- `--until skeleton`：P 单元跑骨架层，按 `expected/skeleton.json` + GP5 truth 计算
  plan §6.3 指标/门、写 report.json/report.md，并把 skeleton dump 拷进 review 目录。

只做编排/校验/评分，不实现读谱业务；不新增 C++ truth 读取。
退出码：0 全部门 pass；1 有失败或有 pending（未接线 ≠ 通过）；2 工具/数据错误；3 参数错误。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from typing import Any

from . import expected as expected_loader
from . import report as report_writer
from . import skeleton as skeleton_mod
from . import truth as truth_loader

ROOT = Path(__file__).resolve().parents[2]
ASSESSMENT = ROOT / "assessment"
DEFAULT_EXE = ROOT / "build" / "src" / "cli" / "Release" / "aiaomr.exe"
CLASSES = ("P", "V", "S")
UNTIL_CHOICES = ("purify", "skeleton")
REVIEW_RENDER_NAMES = (
    "page_*.systems.png",
    "page_*.measures.png",
    "systems_contact.png",
    "measures_contact.png",
    "annotations.skeleton.json",
    "skeleton_review.md",
)

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_TOOL_ERROR = 2
EXIT_BAD_ARGS = 3


def default_temp_root() -> Path:
    """临时输出根：优先 env，其次仓库内 build/tmp（DSH 沙箱下 CLI 不能写 %TEMP%）。"""
    override = os.environ.get("AIAOMR_ASSESS_TMPDIR")
    root = Path(override) if override else ROOT / "build" / "tmp"
    root.mkdir(parents=True, exist_ok=True)
    return root


@dataclass
class Unit:
    cls: str
    unit_id: str
    path: Path
    manifest: dict[str, Any]
    images: list[Path] = field(default_factory=list)

    @property
    def display_name(self) -> str:
        return self.manifest.get("display_name", self.unit_id)

    @property
    def truth_path(self) -> Path | None:
        truth = self.manifest.get("truth")
        if isinstance(truth, dict) and truth.get("path"):
            return self.path / truth["path"]
        return None


def discover(selected: set[str] | None = None) -> list[Unit]:
    units: list[Unit] = []
    for cls in CLASSES:
        base = ASSESSMENT / cls
        if not base.is_dir():
            continue
        for directory in sorted(p for p in base.iterdir() if p.is_dir()):
            manifest_path = directory / "manifest.json"
            if not manifest_path.is_file():
                continue
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            if manifest.get("truth") is None:
                continue
            if selected and manifest.get("id") not in selected:
                continue
            images = [directory / rel for rel in manifest.get("images", [])]
            units.append(Unit(cls=cls, unit_id=manifest["id"], path=directory,
                              manifest=manifest, images=images))
    return units


def parse_events(stdout: str) -> list[dict[str, Any]]:
    events: list[dict[str, Any]] = []
    for line in stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            events.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    return events


def read_json(path: Path) -> dict[str, Any] | None:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path.resolve())


def file_info(path: Path) -> dict[str, Any]:
    try:
        stat = path.stat()
    except OSError:
        return {"path": str(path)}
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return {
        "path": str(path),
        "sha256": digest,
        "size": stat.st_size,
        "mtime": datetime.fromtimestamp(stat.st_mtime).isoformat(timespec="seconds"),
    }


# ---------------------------------------------------------------------------
# purify smoke（默认模式，保持旧行为）
# ---------------------------------------------------------------------------


def check_purify(unit: Unit, out_dir: Path, review_dir: Path) -> dict[str, Any]:
    checks: dict[str, Any] = {}
    recognition_dir = out_dir / "dump" / "recognition"
    profiles: list[dict[str, Any]] = []
    if recognition_dir.is_dir():
        profiles = [read_json(p) or {} for p in sorted(recognition_dir.glob("*.profile.json"))]
    checks["profile_count_ok"] = len(profiles) == len(unit.images)
    checks["class_match"] = bool(profiles) and all(
        profile.get("class") == unit.cls for profile in profiles)

    render = read_json(out_dir / "dump" / "purify" / "report.json")
    pages = (render or {}).get("pages", [])
    checks["purify_report_present"] = render is not None
    checks["pages_present"] = len(pages) >= 1
    checks["page_sources_match"] = len(pages) == len(unit.images) or unit.cls in {"V", "S"}
    content_ok = True
    mask_ok = True
    for page in pages:
        content = page.get("content") or [0, 0, 0, 0]
        if content[2] <= content[0] or content[3] <= content[1]:
            content_ok = False
        mask = page.get("mask") or {}
        if mask.get("width") != page.get("width") or mask.get("height") != page.get("height"):
            mask_ok = False
    checks["content_box_valid"] = content_ok
    checks["mask_size_matches"] = mask_ok
    checks["review_recognition"] = any(review_dir.glob("page_*.profile.json"))
    checks["review_purify"] = (
        (review_dir / "annotations.json").is_file()
        and bool(list(review_dir.glob("page_*.purified.png")))
    )
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {"profiles": profiles, "report": render, "checks": checks}


# ---------------------------------------------------------------------------
# CLI 调用
# ---------------------------------------------------------------------------


def run_cli(exe: Path, unit: Unit, out_dir: Path, review_root: Path, timeout: int,
            until: str) -> dict[str, Any]:
    command = [
        str(exe),
        "run",
        "--input", str(unit.path / "images"),
        "--out", str(out_dir),
        "--song", unit.unit_id,
        "--class", unit.cls,
        "--until", until,
        "--provider", "stub",
        "--dump",
        "--review",
        "--review-root", str(review_root),
        "--review-group", unit.cls,
        "--json",
    ]
    started = time.perf_counter()
    try:
        process = subprocess.run(command, capture_output=True, text=True, timeout=timeout,
                                 cwd=str(ROOT), check=False)
    except subprocess.TimeoutExpired:
        return {
            "status": "timeout",
            "command": command,
            "duration_ms": timeout * 1000,
            "exit_code": None,
            "stdout": "",
            "stderr": "timeout",
        }
    duration_ms = int((time.perf_counter() - started) * 1000)
    return {
        "status": "done",
        "command": command,
        "duration_ms": duration_ms,
        "exit_code": process.returncode,
        "stdout": process.stdout,
        "stderr": process.stderr,
    }


def _clean(path: Path) -> None:
    if path.exists():
        shutil.rmtree(path, ignore_errors=True)


def copy_skeleton_review(out_dir: Path, review_dir: Path) -> list[str]:
    """review 目录平铺保留 skeleton dump（skeleton.json + measure_*.crop.png）与 C++ review 图。

    不建 stage 子目录；不写 mask/before-after/AI 建议（沿用 CLI 的 review 产物）。
    """
    copied: list[str] = []
    review_dir.mkdir(parents=True, exist_ok=True)
    skeleton_dump = out_dir / "dump" / "skeleton"
    for name in ("skeleton.json",):
        source = skeleton_dump / name
        if source.is_file():
            shutil.copy2(source, review_dir / name)
            copied.append(name)
    for crop in sorted(skeleton_dump.glob("measure_*.crop.png")):
        shutil.copy2(crop, review_dir / crop.name)
        copied.append(crop.name)
    for pattern in REVIEW_RENDER_NAMES:
        for source in sorted(skeleton_dump.glob(pattern)):
            target = review_dir / source.name
            if not target.exists():
                shutil.copy2(source, target)
                copied.append(source.name)
        for source in sorted(out_dir.glob(pattern)):
            target = review_dir / source.name
            if not target.exists():
                shutil.copy2(source, target)
                copied.append(source.name)
    return copied


# ---------------------------------------------------------------------------
# 单元执行
# ---------------------------------------------------------------------------


def _truth_info(expected: dict[str, Any], truth_source: truth_loader.TruthSource) -> dict[str, Any]:
    scope = expected_loader.truth_scope(expected)
    systems = expected_loader.expected_systems(expected)
    full_page = expected_loader.expected_full_page(expected)
    layout_pending = expected_loader.layout_pending(expected)
    if full_page.get("display_cells") is not None:
        full_cells: int | None = int(full_page["display_cells"])
    elif systems:
        full_cells = sum(int(system["display_cells"]) for system in systems)
    elif scope.get("kind") == "full":
        full_cells = expected_loader.expected_scope_display_cells(expected)
    else:
        full_cells = None
    if scope.get("kind") == "full":
        full_sum = expected_loader.expected_measure_sum(expected)
    else:
        full_sum = full_page.get("sum_multi_rest", full_page.get("measure_sum"))
    return {
        "path": truth_source.path,
        "gp5_measures": truth_source.gp5_measures,
        "tempo": truth_source.tempo,
        "string_count": truth_source.string_count,
        "empty_runs": truth_source.empty_runs,
        "scope_kind": scope.get("kind"),
        "scope_note": scope.get("note"),
        "scope_display_cells": expected_loader.expected_scope_display_cells(expected),
        "scope_measure_sum": expected_loader.expected_measure_sum(expected),
        "full_page_cells": full_cells,
        "full_page_measure_sum": full_sum,
        "layout_pending": layout_pending,
        "layout_note": expected.get("layout_note"),
        "time_signatures": truth_source.time_signatures,
        "key_changes": truth_source.key_changes,
        "repeats": truth_source.repeats,
        "endings": truth_source.endings,
        "marks_note": expected.get("marks_note"),
        "pending": list(truth_source.notes),
        "display_model": expected.get("display_model"),
        "full_page": full_page,
    }


def run_skeleton_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                      truth_source: truth_loader.TruthSource,
                      out_root: Path, review_root: Path, timeout: int,
                      deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "skeleton")
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error", "error": "timeout",
            "duration_ms": first["duration_ms"], "exit_code": None,
            "command": first["command"], "stderr_tail": ["timeout"],
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    dump_dir = out_dir / "dump" / "skeleton"
    dump = skeleton_mod.load_dump(dump_dir)
    if dump is None:
        return {
            "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
            "mode": "skeleton", "status": "error",
            "error": f"CLI 未产出 skeleton dump（exit={exit_code}）",
            "duration_ms": first["duration_ms"], "exit_code": exit_code,
            "command": first["command"],
            "stderr_tail": first["stderr"].strip().splitlines()[-8:],
            "events": events,
            "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        }

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "skeleton")
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = skeleton_mod.load_dump(second_out_dir / "dump" / "skeleton")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_skeleton_review(out_dir, review_dir)
    purify_report = read_json(out_dir / "dump" / "purify" / "report.json") or {}
    pages = purify_report.get("pages", [])

    evaluation = skeleton_mod.evaluate_skeleton(
        expected, truth_source=truth_source, dump=dump, second_dump_dir=second_dump_dir,
        deterministic_enabled=deterministic, exit_code=exit_code or 0, events=events,
        pages=pages)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    checks = dict(purify["checks"])
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["skeleton_dump_present"] = True
    checks["review_skeleton_present"] = (review_dir / "skeleton.json").is_file()
    checks["review_measure_crops"] = bool(list(review_dir.glob("measure_*.crop.png")))
    checks["skeleton_review_copied"] = copied
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    result = {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "skeleton",
        "status": status,
        "duration_ms": first["duration_ms"],
        "second_run": second_run,
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "pages": evaluation["pages"],
        "systems": evaluation["systems"],
        "measures": evaluation["measures"],
        "marks": evaluation["marks"],
        "wired": evaluation["wired"],
        "printed_coverage": evaluation["printed_coverage"],
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "system_cells": evaluation["system_cells"],
        "system_cell_mismatches": evaluation["system_cell_mismatches"],
        "false_cells": evaluation["false_cells"],
        "expected_path": display_path(expected_loader.expected_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": _truth_info(expected, truth_source),
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }
    return result


def run_purify_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                    timeout: int) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    run = run_cli(exe, unit, out_dir, review_root, timeout, "purify")
    events = parse_events(run["stdout"])
    details = check_purify(unit, out_dir, review_dir)
    checks = details["checks"]
    checks["exit_ok"] = run["exit_code"] == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    status = "pass" if all(bool(value) for value in checks.values() if not isinstance(value, list)) \
        else "fail"
    if run["status"] == "timeout" or run["exit_code"] == EXIT_TOOL_ERROR:
        status = "error"
    return {
        "id": unit.unit_id,
        "class": unit.cls,
        "display_name": unit.display_name,
        "mode": "purify",
        "status": status,
        "duration_ms": run["duration_ms"],
        "exit_code": run["exit_code"],
        "command": run["command"],
        "stderr_tail": run["stderr"].strip().splitlines()[-8:],
        "events": events,
        "recognition": {"class_hint_mode": True, "profiles": details["profiles"]},
        "purify": details["report"],
        "checks": checks,
        "review_dir": display_path(review_dir),
        "out_dir": display_path(out_dir),
    }


# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------


class ArgumentParser(argparse.ArgumentParser):
    """把 argparse 的参数错误映射为退出码 3（0 pass / 1 fail / 2 tool / 3 args）。"""

    def error(self, message: str):
        self.print_usage(sys.stderr)
        print(f"{self.prog}: error: {message}", file=sys.stderr)
        raise SystemExit(EXIT_BAD_ARGS)


def build_parser() -> ArgumentParser:
    parser = ArgumentParser(description="run truth-bearing assessment units")
    parser.add_argument("--set", default=None,
                        help="unit class directory such as assessment/P (default: all)")
    parser.add_argument("--case", default=None, help="single unit id")
    parser.add_argument("--exe", default=str(DEFAULT_EXE))
    parser.add_argument("--until", default="purify", choices=UNTIL_CHOICES,
                        help="purify (default, M1 smoke) | skeleton (P hard gates)")
    parser.add_argument("--out", default=None,
                        help="dump root; default: temporary dir under build/tmp, removed at exit")
    parser.add_argument("--keep-out", action="store_true",
                        help="keep the default temporary dump root and run2 dir")
    parser.add_argument("--no-deterministic", action="store_true",
                        help="skip second skeleton run (deterministic metric -> pending)")
    parser.add_argument("--review-root", default=None)
    parser.add_argument("--report", default=None,
                        help="report path; default: <review-root>/report.json or <out>/report.json")
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--json", action="store_true")
    return parser


def _summarize(results: list[dict[str, Any]]) -> dict[str, int]:
    summary = {"units": len(results), "pass": 0, "fail": 0, "pending": 0, "error": 0}
    for result in results:
        status = result.get("status")
        if status in summary:
            summary[status] += 1
        else:
            summary["fail"] += 1
    return summary


def _exit_code(results: list[dict[str, Any]]) -> int:
    if any(result.get("status") == "error" for result in results):
        return EXIT_TOOL_ERROR
    if any(result.get("status") == "fail" for result in results):
        return EXIT_FAILED
    if any(result.get("status") == "pending" for result in results):
        return EXIT_FAILED  # 未接线不算通过
    return EXIT_OK


def _select_units(args: argparse.Namespace) -> list[Unit]:
    selected = {args.case} if args.case else None
    units = discover(selected)
    if args.set:
        set_name = Path(args.set).name
        units = [unit for unit in units if unit.path.parent.name == set_name]
    return units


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

    units = _select_units(args)
    if not units:
        if args.case or args.set:
            print("no ready units with truth for --case/--set selection", file=sys.stderr)
            return EXIT_BAD_ARGS
        print("no ready units with truth found", file=sys.stderr)
        return EXIT_TOOL_ERROR

    timestamp = datetime.now().strftime("%Y%m%d%H%M")
    review_root = Path(args.review_root) if args.review_root else (
        ROOT / "assessment" / "review" / timestamp)
    if not review_root.is_absolute():
        review_root = (ROOT / review_root).resolve()
    review_root.mkdir(parents=True, exist_ok=True)
    out_is_temp = args.out is None
    if out_is_temp:
        out_root = Path(tempfile.mkdtemp(prefix="aiaomr_assess_", dir=default_temp_root()))
    else:
        out_root = Path(args.out)
        if not out_root.is_absolute():
            out_root = (ROOT / out_root).resolve()
        out_root.mkdir(parents=True, exist_ok=True)
    if args.report is None:
        report_path = (review_root if out_is_temp else out_root) / "report.json"
    else:
        report_path = Path(args.report)
        if not report_path.is_absolute():
            report_path = (ROOT / report_path).resolve()

    # 先加载 expected/truth，任何数据错误在跑之前失败（退出码 2）。
    prepared: list[tuple[Unit, dict[str, Any], truth_loader.TruthSource]] = []
    if args.until == "skeleton":
        for unit in units:
            expected = expected_loader.load_expected(unit.path)
            if expected is None:
                continue  # 无 expected：skeleton 模式退回 purify smoke
            truth_path = unit.truth_path
            if truth_path is None or not truth_path.is_file():
                print(f"expected 存在但 truth 缺失: {unit.cls}/{unit.unit_id} ({truth_path})",
                      file=sys.stderr)
                return EXIT_TOOL_ERROR
            if expected.get("unit") != unit.unit_id:
                print(f"expected.unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致",
                      file=sys.stderr)
                return EXIT_TOOL_ERROR
            try:
                truth_source = truth_loader.load_gp5(truth_path)
                errors = expected_loader.validate_expected(expected, truth_source)
            except (expected_loader.ExpectedError, truth_loader.TruthError) as exc:
                print(f"expected/truth 数据错误: {unit.cls}/{unit.unit_id}: {exc}",
                      file=sys.stderr)
                return EXIT_TOOL_ERROR
            if errors:
                print(f"expected 与 truth 对账失败: {unit.cls}/{unit.unit_id}", file=sys.stderr)
                for error in errors:
                    print(f"  - {error}", file=sys.stderr)
                return EXIT_TOOL_ERROR
            prepared.append((unit, expected, truth_source))

    prepared_ids = {unit.unit_id for unit, _, _ in prepared}
    skeleton_units = {unit.unit_id for unit, expected, _ in prepared if expected}
    try:
        results: list[dict[str, Any]] = []
        for unit in units:
            if args.until == "skeleton" and unit.unit_id in skeleton_units:
                expected = next(item[1] for item in prepared if item[0].unit_id == unit.unit_id)
                truth_source = next(item[2] for item in prepared
                                    if item[0].unit_id == unit.unit_id)
                print(f"[assess] {unit.cls}/{unit.unit_id} (skeleton)", file=sys.stderr)
                result = run_skeleton_unit(
                    exe, unit, expected, truth_source, out_root, review_root,
                    args.timeout, not args.no_deterministic, args.keep_out)
            else:
                print(f"[assess] {unit.cls}/{unit.unit_id} (purify smoke)", file=sys.stderr)
                result = run_purify_unit(exe, unit, out_root, review_root, args.timeout)
            results.append(result)
            print(f"[assess] {unit.cls}/{unit.unit_id}: {result['status']}", file=sys.stderr)

        summary = _summarize(results)
        exit_code = _exit_code(results)
        notes = ("skeleton 模式硬门：measure_count（truth_scope 内 sum(multi_rest_count)）、"
                 "structure_f1（expected 里人工确认过的 P0 marks）、clef_key_time_ok（P；V 记录）、"
                 "multirest_exact、crop_ok、deterministic（两跑 hash）、fatal_free；"
                 "system_count/system_cells/printed_coverage/整页 sum 为记录项；"
                 "pending = C++ 字段未接线或图面布局未冻结（pending 不算通过）。"
                 if args.until == "skeleton" else
                 "recognition 以 --class 提示模式运行（无 DEEPSEEK_API_KEY，AI 路径未执行）；"
                 "purify 只做结构 smoke（页数/内容框/掩码尺寸/审核图），没有像素或音符级 truth 门。")
        notes_detail: list[str] = []
        if args.until == "skeleton":
            uncovered = [unit for unit in units if unit.unit_id not in prepared_ids]
            if uncovered:
                notes_detail.append(
                    "以下单元没有 expected/skeleton.json，本次按 purify smoke 跑：" +
                    ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in uncovered))
            notes_detail.append(
                "measure_count 比较 sum(multi_rest_count)（展开后小节数）；truth_scope=printed_range "
                "的单元（old_man_and_sea）只取前 truth_scope.display_cells 个检测格进硬门，"
                "整页其余内容只记录。")
            notes_detail.append(
                "假格候选 = 系统内 box 宽度 < 3×deg 的碎格；逐系统 diff 见 report.md。")
        report = {
            "schema_version": 1,
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "mode": "skeleton" if args.until == "skeleton" else "M1-smoke",
            "until": args.until,
            "exe": file_info(exe),
            "out_root": str(out_root),
            "out_is_temp": out_is_temp,
            "review_root": display_path(review_root),
            "notes": notes,
            "notes_detail": notes_detail,
            "units": results,
            "summary": summary,
            "exit_code": exit_code,
        }
        report_writer.write_report(report, report_path)
        print(f"[assess] report: {report_path}", file=sys.stderr)
        if args.json:
            print(json.dumps(report, ensure_ascii=False))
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
