"""AIAOMR assessment 运行器。

发现 assessment 下所有有 truth 的 ready 单元，逐个调用 C++ CLI：

- 默认 `--until purify`：M1 smoke（页数/内容框/掩码尺寸/审核图），行为与旧版兼容；
- `--until skeleton`：P 单元跑骨架层，按 `expected/skeleton.json` + GP5 truth 计算
  plan §6.3 指标/门、写 report.json/report.md，并把 skeleton dump 拷进 review 目录；
- `--until measure`：再跑 measure 层（M3），按 `expected/measure.json` + GP5 truth 计算
  note_f1/bar_duration_ok/coverage/fabrication/multi_rest_expansion 等；P 硬门、V/hanabi 只记录。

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
from . import measure as measure_mod
from . import measure_expected as measure_expected_loader
from . import measure_truth as measure_truth_loader
from . import report as report_writer
from . import skeleton as skeleton_mod
from . import truth as truth_loader

ROOT = Path(__file__).resolve().parents[2]
ASSESSMENT = ROOT / "assessment"
DEFAULT_EXE = ROOT / "build" / "src" / "cli" / "Release" / "aiaomr.exe"
CLASSES = ("P", "V", "S")
UNTIL_CHOICES = ("purify", "skeleton", "measure")
REVIEW_RENDER_NAMES = (
    "page_*.systems.png",
    "page_*.measures.png",
    "systems_contact.png",
    "measures_contact.png",
    "annotations.skeleton.json",
    "skeleton_review.md",
)
MEASURE_RENDER_NAMES = (
    "measure_*.overlay.png",
    "annotations.measure.json",
    "measure_review.md",
    "page_*.measure.png",
    "measure_contact.png",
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

    @property
    def is_dev_only(self) -> bool:
        return self.manifest.get("truth") is None


def discover(selected: set[str] | None = None,
             include_dev_only: bool = False) -> list[Unit]:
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
            if manifest.get("truth") is None and not include_dev_only:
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


def copy_measure_review(out_dir: Path, review_dir: Path) -> list[str]:
    """review 目录平铺保留 measure dump（measure.json/overlay）+ skeleton 输入裁片与 C++ review 图。"""
    copied = copy_skeleton_review(out_dir, review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    measure_dump = out_dir / "dump" / "measure"
    if (measure_dump / "measure.json").is_file():
        shutil.copy2(measure_dump / "measure.json", review_dir / "measure.json")
        copied.append("measure.json")
    for pattern in MEASURE_RENDER_NAMES:
        for source in sorted(measure_dump.glob(pattern)):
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


def _measure_truth_info(expected: dict[str, Any]) -> dict[str, Any]:
    """measure truth 概要（从 expected/measure.json 的 truth/truth_scope 读；真值已对账）。"""
    scope = expected.get("truth_scope") or {}
    truth = expected.get("truth") or {}
    return {
        "path": truth.get("path"),
        "gp5_measures": truth.get("gp5_measures"),
        "string_count": truth.get("string_count"),
        "notes_total": truth.get("notes_total"),
        "rest_beats": truth.get("rest_beats"),
        "tie_in_total": truth.get("tie_in_total"),
        "scope_kind": scope.get("kind"),
        "scope_printed_from": scope.get("printed_from"),
        "scope_printed_to": scope.get("printed_to"),
        "scope_display_cells": scope.get("display_cells"),
        "scope_measure_sum": scope.get("sum_multi_rest"),
        "scope_notes": scope.get("note_count"),
        "record_only": bool(expected.get("record_only")),
        "pending": list(expected.get("pending") or []),
    }


def _write_measure_review(review_dir: Path, unit: Unit, expected: dict[str, Any],
                          truth_info: dict[str, Any], evaluation: dict[str, Any],
                          exit_code: int) -> Path:
    """review 目录平铺的 measure_review.md（TAB-only：列/音/tie/顺序/覆盖）。"""
    metrics = evaluation["metrics"]
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（TAB-only）",
        "",
        f"- status：**{evaluation['status']}**（CLI exit={exit_code}，schema={evaluation['schema']}）",
        (f"- expected：cells={evaluation['expected_cells']} 新弹响={evaluation['expected_notes']} "
         f"tie_in={evaluation['expected_ties']} record_only={evaluation['record_only']}"),
        (f"- truth：gp5 小节={truth_info.get('gp5_measures')} 音数={truth_info.get('notes_total')} "
         f"tie_in_total={truth_info.get('tie_in_total')}"),
        (f"- actual：非 abstain={evaluation['readable_cells']}/{evaluation['expected_cells']} "
         f"列={evaluation['actual_columns']} 新弹响={evaluation['actual_notes']} "
         f"tied={evaluation['actual_ties']}"),
        "",
        "| metric | status | value | actual | expected | detail |",
        "|---|---|---|---|---|---|",
    ]
    for name, metric in metrics.items():
        lines.append(
            f"| {name} | {metric.get('status')} | {metric.get('value')} | "
            f"{metric.get('actual')} | {metric.get('expected')} | {metric.get('detail', '')} |")
    lines.append("")
    if evaluation["abstain_reasons"]:
        lines.append(f"- abstain 原因：{evaluation['abstain_reasons']}")
    if evaluation["diff_cells"]:
        lines.append(f"- 前 5 个差异显示格：{evaluation['diff_cells']}")
    lines += [
        "",
        "## 人工检查清单（TAB-only）",
        "",
        "- [ ] measure.json 的 measure index 与 skeleton 显示格 index 对齐",
        "- [ ] columns 按 x_ratio 升序、和弦同列多音；x_ratio ∈ 0..1",
        "- [ ] (string,fret) 与裁片 TAB 数字一致；string 1=最低音弦",
        "- [ ] tied 括号块不重复计为新弹响；mute/不可读块有 evidence/label",
        "- [ ] 空列（休止/多小节格）不是 abstain；abstain 有原因码",
        "- [ ] overlay 中数字块框/列中心线与裁片对齐",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _write_measure_smoke_review(review_dir: Path, unit: Unit, smoke: dict[str, Any],
                                exit_code: int) -> Path:
    lines = [
        f"# measure review — {unit.cls}/{unit.unit_id}（dev-only smoke，无 truth）",
        "",
        (f"- status：smoke ok={smoke.get('ok')}"
         f"（CLI exit={exit_code}，schema={smoke.get('schema')}）"),
        (f"- cells={smoke.get('cells')} columns={smoke.get('columns')} "
         f"notes={smoke.get('notes')} abstained={smoke.get('abstained')} "
         f"overlays={smoke.get('overlays')}"),
        f"- problems={smoke.get('problems')}",
        "",
        "本单元无 truth：不比较准确率，只验证 TAB-only schema/overlay/计数（dev-only）。",
    ]
    path = review_dir / "measure_review.md"
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def run_measure_unit(exe: Path, unit: Unit, expected: dict[str, Any],
                     out_root: Path, review_root: Path, timeout: int,
                     deterministic: bool, keep_run2: bool) -> dict[str, Any]:
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)

    first = run_cli(exe, unit, out_dir, review_root, timeout, "measure")
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": False, "duration_ms": first["duration_ms"],
        "exit_code": exit_code, "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": _measure_truth_info(expected),
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
    }
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None}

    measure_dump_dir = out_dir / "dump" / "measure"
    dump = measure_mod.load_measure_dump(measure_dump_dir)
    if dump is None:
        return {
            **base, "status": "error", "events": events,
            "error": f"CLI 未产出 measure dump（exit={exit_code}）",
        }
    skeleton_dump = skeleton_mod.load_dump(out_dir / "dump" / "skeleton")

    second_dump_dir: Path | None = None
    second_run: dict[str, Any] | None = None
    second_out_dir: Path | None = None
    if deterministic:
        second_out_dir = out_dir.parent / f"{out_dir.name}.run2"
        _clean(second_out_dir)
        second = run_cli(exe, unit, second_out_dir, review_root, timeout, "measure")
        second_run = {
            "duration_ms": second["duration_ms"],
            "exit_code": second["exit_code"],
            "status": second["status"],
        }
        second_dump = measure_mod.load_measure_dump(second_out_dir / "dump" / "measure")
        if second_dump is not None:
            second_dump_dir = second_dump.dump_dir

    purify = check_purify(unit, out_dir, review_dir)
    copied = copy_measure_review(out_dir, review_dir)
    thresholds = measure_mod.load_measure_thresholds(ROOT / "assessment")
    evaluation = measure_mod.evaluate_measure(
        expected, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dump_dir, deterministic_enabled=deterministic,
        exit_code=exit_code or 0, events=events, thresholds=thresholds)
    if second_out_dir is not None and not keep_run2:
        _clean(second_out_dir)
    status = evaluation["status"]
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    truth_info = _measure_truth_info(expected)
    review_md = _write_measure_review(review_dir, unit, expected, truth_info,
                                      evaluation, exit_code or 0)

    skeleton_cells = len(skeleton_dump.measures) if skeleton_dump is not None else 0
    pages = 0
    systems = 0
    if skeleton_dump is not None:
        systems = len(skeleton_dump.systems)
        pages = len({int(system.get("page", 0)) for system in skeleton_dump.systems})
    checks = dict(purify["checks"])
    checks["exit_ok"] = exit_code == 0
    checks["events_ok"] = bool(events) and events[-1].get("event") == "run.finished"
    checks["measure_dump_present"] = True
    checks["measure_schema_tab"] = dump.schema == measure_mod.SCHEMA_TAB
    checks["review_measure_json"] = (review_dir / "measure.json").is_file()
    checks["review_measure_overlays"] = bool(list(review_dir.glob("measure_*.overlay.png")))
    checks["review_measure_review_md"] = review_md.is_file()
    checks["measure_review_copied"] = len(copied)
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {
        **base,
        "status": status,
        "second_run": second_run,
        "events": events,
        "checks": checks,
        "pages": pages,
        "systems": systems,
        "cells": skeleton_cells,
        "measure": {
            "status": evaluation["status"],
            "schema": evaluation["schema"],
            "metrics": evaluation["metrics"],
            "failures": evaluation["failures"],
            "pending": evaluation["pending"],
            "record_only": evaluation["record_only"],
            "expected_cells": evaluation["expected_cells"],
            "expected_notes": evaluation["expected_notes"],
            "expected_ties": evaluation["expected_ties"],
            "actual_notes": evaluation["actual_notes"],
            "actual_ties": evaluation["actual_ties"],
            "actual_columns": evaluation["actual_columns"],
            "abstained": evaluation["abstained"],
            "abstain_reasons": evaluation["abstain_reasons"],
            "diff_cells": evaluation["diff_cells"],
            "summary": evaluation["summary"],
            "readable_cells": evaluation["readable_cells"],
            "thresholds": thresholds,
        },
        "metrics": evaluation["metrics"],
        "failures": evaluation["failures"],
        "pending": evaluation["pending"],
        "expected_path": display_path(measure_expected_loader.expected_measure_path(unit.path)),
        "expected_pending": list(expected.get("pending") or []),
        "truth": truth_info,
    }


def run_measure_smoke_unit(exe: Path, unit: Unit, out_root: Path, review_root: Path,
                           timeout: int) -> dict[str, Any]:
    """dev-only smoke（无 truth）：只验证 CLI exit/schema/overlay/计数，不比较准确率。"""
    out_dir = out_root / unit.cls / unit.unit_id
    review_dir = review_root / unit.cls / unit.unit_id
    _clean(out_dir)
    _clean(review_dir)
    review_dir.mkdir(parents=True, exist_ok=True)
    base = {
        "id": unit.unit_id, "class": unit.cls, "display_name": unit.display_name,
        "mode": "measure", "dev_only": True,
        "review_dir": display_path(review_dir), "out_dir": display_path(out_dir),
        "truth": None,
    }
    missing_images = [str(image) for image in unit.images if not image.is_file()]
    if missing_images:
        return {**base, "status": "pass", "exit_code": None, "duration_ms": 0,
                "command": [], "stderr_tail": [],
                "smoke": {"ok": False, "problems": ["缺图（dev-only 不算失败）"],
                          "cells": 0, "columns": 0, "notes": 0, "abstained": 0,
                          "overlays": 0, "schema": "missing"},
                "warnings": [f"dev-only：缺 {len(missing_images)} 张图，跳过 smoke"]}
    first = run_cli(exe, unit, out_dir, review_root, timeout, "measure")
    events = parse_events(first["stdout"])
    exit_code = first["exit_code"]
    if first["status"] == "timeout":
        return {**base, "status": "error", "error": "timeout", "exit_code": None,
                "events": events, "duration_ms": first["duration_ms"]}
    smoke = measure_mod.smoke_measure_dump(out_dir / "dump" / "measure")
    copied = copy_measure_review(out_dir, review_dir)
    review_md = _write_measure_smoke_review(review_dir, unit, smoke, exit_code or 0)
    problems = list(smoke.get("problems") or [])
    if exit_code != 0:
        problems.append(f"CLI exit={exit_code}")
    checks = {
        "exit_ok": exit_code == 0,
        "measure_dump_present": smoke.get("schema") != "missing",
        "measure_schema_tab": smoke.get("schema") == measure_mod.SCHEMA_TAB,
        "overlays_decodable": int(smoke.get("overlays") or 0) > 0,
        "review_measure_json": (review_dir / "measure.json").is_file(),
        "review_measure_review_md": review_md.is_file(),
        "smoke_copied": copied,
        "review_no_mask_png": not any(review_dir.glob("page_*.mask.png")),
        "review_no_before_after": (
            not any(review_dir.glob("page_*.before.png"))
            and not any(review_dir.glob("page_*.after.png"))),
    }
    if exit_code == EXIT_TOOL_ERROR:
        status = "error"
    elif problems:
        status = "fail"
    else:
        status = "pass"
    return {
        **base,
        "status": status,
        "duration_ms": first["duration_ms"],
        "exit_code": exit_code,
        "command": first["command"],
        "stderr_tail": first["stderr"].strip().splitlines()[-8:],
        "events": events,
        "checks": checks,
        "smoke": smoke,
        "cells": smoke.get("cells"),
        "columns": smoke.get("columns"),
        "notes": smoke.get("notes"),
        "abstained": smoke.get("abstained"),
        "warnings": problems,
        "metrics": {},
        "failures": problems,
        "pending": [],
    }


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
                        help="purify (default, M1 smoke) | skeleton | measure (M3)")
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
    units = discover(selected, include_dev_only=args.until == "measure")
    if args.set:
        set_name = Path(args.set).name
        units = [unit for unit in units if unit.path.parent.name == set_name]
    return units


class _DataError(RuntimeError):
    """expected/truth 数据错误（assessment 退出码 2）。"""


def _truth_path_or_raise(unit: Unit) -> Path:
    truth_path = unit.truth_path
    if truth_path is None or not truth_path.is_file():
        raise _DataError(f"truth 缺失: {unit.cls}/{unit.unit_id} ({truth_path})")
    return truth_path


def _prepare_skeleton(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                       truth_loader.TruthSource]]:
    prepared: list[tuple[Unit, dict[str, Any], truth_loader.TruthSource]] = []
    for unit in units:
        expected = expected_loader.load_expected(unit.path)
        if expected is None:
            continue  # 无 expected：该模式退回 purify smoke
        truth_path = _truth_path_or_raise(unit)
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected.unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            truth_source = truth_loader.load_gp5(truth_path)
            errors = expected_loader.validate_expected(expected, truth_source)
        except (expected_loader.ExpectedError, truth_loader.TruthError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, truth_source))
    return prepared


def _prepare_measure(units: list[Unit]) -> list[tuple[Unit, dict[str, Any],
                                                      measure_truth_loader.MeasureTruth]]:
    prepared: list[tuple[Unit, dict[str, Any], measure_truth_loader.MeasureTruth]] = []
    for unit in units:
        expected = measure_expected_loader.load_measure_expected(unit.path)
        if expected is None:
            continue
        truth_path = _truth_path_or_raise(unit)
        if expected.get("unit") != unit.unit_id:
            raise _DataError(
                f"expected/measure unit={expected.get('unit')!r} 与目录 {unit.unit_id!r} 不一致")
        try:
            measure_truth = measure_truth_loader.load_measure_truth(truth_path)
            errors = measure_expected_loader.validate_measure_expected(expected, measure_truth)
        except (measure_expected_loader.MeasureExpectedError,
                measure_truth_loader.MeasureTruthError) as exc:
            raise _DataError(f"{unit.cls}/{unit.unit_id}: {exc}") from exc
        if errors:
            raise _DataError(f"{unit.cls}/{unit.unit_id} expected/measure 与 truth 对账失败: "
                             + "; ".join(errors[:6]))
        prepared.append((unit, expected, measure_truth))
    return prepared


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
        results: list[dict[str, Any]] = []
        for unit in units:
            if args.until == "measure" and unit.unit_id in dev_units:
                print(f"[assess] {unit.cls}/{unit.unit_id} (measure dev-only smoke)",
                      file=sys.stderr)
                result = run_measure_smoke_unit(
                    exe, unit, out_root, review_root, args.timeout)
            elif args.until == "skeleton" and unit.unit_id in active_units:
                expected = next(item[1] for item in prepared if item[0].unit_id == unit.unit_id)
                truth_source = next(item[2] for item in prepared
                                    if item[0].unit_id == unit.unit_id)
                print(f"[assess] {unit.cls}/{unit.unit_id} (skeleton)", file=sys.stderr)
                result = run_skeleton_unit(
                    exe, unit, expected, truth_source, out_root, review_root,
                    args.timeout, not args.no_deterministic, args.keep_out)
            elif args.until == "measure" and unit.unit_id in active_units:
                expected = next(item[1] for item in prepared if item[0].unit_id == unit.unit_id)
                print(f"[assess] {unit.cls}/{unit.unit_id} (measure)", file=sys.stderr)
                result = run_measure_unit(
                    exe, unit, expected, out_root, review_root,
                    args.timeout, not args.no_deterministic, args.keep_out)
            else:
                print(f"[assess] {unit.cls}/{unit.unit_id} (purify smoke)", file=sys.stderr)
                result = run_purify_unit(exe, unit, out_root, review_root, args.timeout)
            results.append(result)
            print(f"[assess] {unit.cls}/{unit.unit_id}: {result['status']}", file=sys.stderr)

        summary = _summarize(results)
        exit_code = _exit_code(results)
        notes = (
            "skeleton 模式硬门：measure_count（truth_scope 内 sum(multi_rest_count)）、"
            "structure_f1（expected 里人工确认过的 P0 marks）、clef_key_time_ok（P；V 记录）、"
            "multirest_exact、crop_ok、deterministic（两跑 hash）、fatal_free；"
            "system_count/system_cells/printed_coverage/整页 sum 为记录项；"
            "pending = C++ 字段未接线或图面布局未冻结（pending 不算通过）。"
            if args.until == "skeleton" else
            "measure 模式（M3-TAB，只评 TAB 读谱、不含节奏）：P 硬门 tab_note_f1>=0.95、"
            "fabrication=0、measure_coverage=1.0、crop_ok、deterministic、fatal_free；"
            "tab_tie_notes/tab_column_order_ok/abstain_rate 记录。V/hanabi 也按 truth 硬门"
            "（gated=true；expected.truth_conflicts 的 6 格视频/GP truth 内容冲突排除出准确率，"
            "coverage 仍算）；V/yuai、V/stay_with_me 无 truth 走 dev-only smoke"
            "（exit/schema/overlay/计数，不评准确率、不算失败）。"
            "recognition 以 --class 提示模式运行（无 DEEPSEEK_API_KEY，AI 路径未执行）；"
            "purify 只做结构 smoke（页数/内容框/掩码尺寸/审核图），没有像素或音符级 truth 门。")
        notes_detail: list[str] = []
        if args.until in ("skeleton", "measure"):
            uncovered = [unit for unit in units
                         if unit.unit_id not in prepared_ids
                         and not (args.until == "measure" and unit.is_dev_only)]
            if uncovered:
                expected_name = "skeleton" if args.until == "skeleton" else "measure"
                notes_detail.append(
                    f"以下单元没有 expected/{expected_name}.json，本次按 purify smoke 跑：" +
                    ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in uncovered))
            if args.until == "measure":
                dev = [unit for unit in units if unit.is_dev_only]
                if dev:
                    notes_detail.append(
                        "dev-only smoke（无 truth，不比较准确率、不算失败）：" +
                        ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in dev))
        if args.until == "skeleton":
            notes_detail.append(
                "measure_count 比较 sum(multi_rest_count)（展开后小节数）；truth_scope=printed_range "
                "的单元（old_man_and_sea）只取前 truth_scope.display_cells 个检测格进硬门，"
                "整页其余内容只记录。")
            notes_detail.append(
                "假格候选 = 系统内 box 宽度 < 3×deg 的碎格；逐系统 diff 见 report.md。")
        if args.until == "measure":
            notes_detail.extend([
                ("tab_note_f1 匹配键 (cell,string,fret) 多重集：expected=truth 新弹响"
                 "（tie_in=false），actual=检测 tied=false 块；string 1=最低音弦（GP5 TAB）。"),
                ("tab_column_order_ok 记录 expected 按 tick 分组的和弦（组内弦号排序）vs actual "
                 "按 x_ratio 升序的列（组内弦号排序）完全一致的比例；tab_tie_notes 记录 actual "
                 "tied 块 vs truth tie_in 数量。"),
                "节奏/时值/bar 自洽已从本模块删除（待新节奏设计）；expected/measure.json 不变。",
                "old_man_and_sea 只评测 truth_scope=印刷 1–38 的 17 个显示格；整页其余只记录。",
                ("V/hanabi 按 truth 硬门（gated）：expected.truth_conflicts 的 6 格 video/GP truth 冲突"
                 "已登记并从 tab_note_f1/fabrication/列顺序中排除，coverage 仍算；V/yuai、V/stay_with_me"
                 "无 truth → dev-only smoke，不算失败。"),
            ])
        report = {
            "schema_version": 1,
            "generated_at": datetime.now().isoformat(timespec="seconds"),
            "mode": ("M1-smoke" if args.until == "purify" else args.until),
            "until": args.until,
            "exe": file_info(exe),
            "out_root": str(out_root),
            "out_is_temp": out_is_temp,
            "review_root": display_path(review_root),
            "notes": notes,
            "notes_detail": notes_detail,
            "units": results,
            "summary": {**summary, "dev_only": len(dev_units)},
            "dev_only_units": sorted(dev_units),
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
