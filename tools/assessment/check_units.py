#!/usr/bin/env python3
"""静态检查 assessment 单元；不运行 C++ 流水线。"""
from __future__ import annotations

import argparse
import json
import zipfile
from dataclasses import dataclass
from pathlib import Path, PurePosixPath, PureWindowsPath

ROOT = Path(__file__).resolve().parents[2]
ASSESSMENT = ROOT / "assessment"
CLASSES = ("P", "V", "S")
INSTRUMENTS = ("bass", "piano", "guitar", "clarinet", "unknown")


@dataclass
class Result:
    unit: str
    status: str  # ready / dev-only / incomplete / invalid
    detail: str = ""


def ascii_rel(path: Path) -> bool:
    rel = path.as_posix()
    return all(ord(ch) < 128 for ch in rel)


def unit_path(unit: Path, rel: object) -> Path:
    """校验并返回 `unit / rel`；越界（绝对路径/`..`/软链接逃逸）抛 ValueError。

    与 python/aiaomr_assess/core/unit_paths.py 同口径；health 解释器可能没有评估包依赖，
    这里刻意不跨包 import。
    """
    if not isinstance(rel, str) or not rel:
        raise ValueError("path must be a non-empty string")
    posix = PurePosixPath(rel)
    windows = PureWindowsPath(rel)
    if posix.is_absolute() or windows.is_absolute() or windows.drive:
        raise ValueError(f"absolute path not allowed: {rel}")
    if ".." in posix.parts or ".." in windows.parts:
        raise ValueError(f"'..' not allowed: {rel}")
    root = unit.resolve()
    if root not in (unit / rel).resolve().parents:
        raise ValueError(f"path escapes unit directory: {rel}")
    return unit / rel


def check_unit(unit: Path) -> Result:
    instrument = unit.parent.name
    cls = unit.parent.parent.name
    name = f"{cls}/{instrument}/{unit.name}"
    manifest_path = unit / "manifest.json"
    if not manifest_path.is_file():
        return Result(name, "invalid", "missing manifest.json")
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return Result(name, "invalid", f"bad manifest: {exc}")
    required = ("schema_version", "id", "display_name", "class", "instrument", "source", "images", "truth")
    for key in required:
        if key not in data:
            return Result(name, "invalid", f"missing {key}")
    if data["id"] != unit.name:
        return Result(name, "invalid", "id != directory name")
    if data["class"] != cls:
        return Result(name, "invalid", "class != parent directory")
    if data["class"] not in CLASSES:
        return Result(name, "invalid", "bad class")
    if data["instrument"] not in INSTRUMENTS:
        return Result(name, "invalid", "bad instrument")
    if data["instrument"] != instrument:
        return Result(name, "invalid", "instrument != parent directory")
    source = data.get("source", {})
    if not isinstance(source, dict) or not source.get("origin_name") or not source.get("license"):
        return Result(name, "invalid", "source.origin_name/license required")
    rows = data.get("rows")
    if rows is not None:
        if not isinstance(rows, list) or not rows or len(rows) > 8:
            return Result(name, "invalid", "rows must be a non-empty list (<=8)")
        if any(row not in {"staff", "tab", "number"} for row in rows):
            return Result(name, "invalid", "rows entries must be staff|tab|number")
    instruments = data.get("instruments")
    if instruments is not None:
        if not isinstance(instruments, str) or not instruments.strip():
            return Result(name, "invalid", "instruments must be a non-empty string")
        if rows is not None:
            return Result(name, "invalid", "rows and instruments are mutually exclusive")
    images = data.get("images")
    if not isinstance(images, list) or not images:
        return Result(name, "incomplete", "no images")
    for rel in images:
        try:
            p = unit_path(unit, rel)
        except ValueError as exc:
            return Result(name, "invalid", f"bad image path: {exc}")
        if not p.is_file():
            return Result(name, "invalid", f"missing image {rel}")
    truth = data.get("truth")
    if truth is None:
        return Result(name, "dev-only", "truth=null")
    if not isinstance(truth, dict) or truth.get("type") not in {"gp", "json"}:
        return Result(name, "invalid", "bad truth")
    try:
        truth_path = unit_path(unit, truth.get("path", ""))
    except ValueError as exc:
        return Result(name, "invalid", f"bad truth path: {exc}")
    if not truth_path.is_file():
        return Result(name, "invalid", f"missing truth {truth_path}")
    if truth["type"] == "gp":
        if not zipfile.is_zipfile(truth_path):
            return Result(name, "invalid", "truth is not a GP ZIP")
        try:
            with zipfile.ZipFile(truth_path) as archive:
                names = archive.namelist()
                if "Content/score.gpif" not in names:
                    return Result(name, "invalid", "truth .gp has no Content/score.gpif")
                if "VERSION" not in names:
                    return Result(name, "invalid", "truth .gp has no VERSION")
        except (OSError, zipfile.BadZipFile):
            return Result(name, "invalid", "truth .gp is unreadable")
    else:
        try:
            json.loads(truth_path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            return Result(name, "invalid", f"bad truth JSON: {exc}")
    if not ascii_rel(unit.relative_to(ASSESSMENT)):
        return Result(name, "invalid", "non-ASCII path")
    return Result(name, "ready")


def duplicate_unit_ids(units: list[Path]) -> list[Result]:
    """unit id 必须全局唯一：同名单元（不同 class/instrument）会让 `--case`/`--unit` 与
    make_expected 按 id 解析时静默取第一个，必须判 invalid 并指出首次出现位置。"""
    first_seen: dict[str, Path] = {}
    errors: list[Result] = []
    for unit in units:
        first = first_seen.setdefault(unit.name, unit)
        if first is not unit:
            errors.append(Result(
                unit.name, "invalid",
                f"duplicate unit id; first at {first.relative_to(ASSESSMENT).as_posix()}"))
    return errors


def iter_units() -> tuple[list[Path], list[Result]]:
    units: list[Path] = []
    layout_errors: list[Result] = []
    for cls in CLASSES:
        base = ASSESSMENT / cls
        if not base.is_dir():
            continue
        for instrument_dir in sorted(p for p in base.iterdir() if p.is_dir()):
            if instrument_dir.name not in INSTRUMENTS:
                layout_errors.append(Result(
                    f"{cls}/{instrument_dir.name}", "invalid",
                    "unknown instrument directory; expected <class>/<instrument>/<unit>"))
                continue
            units.extend(sorted(p for p in instrument_dir.iterdir() if p.is_dir()))
    return units, layout_errors + duplicate_unit_ids(units)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--strict", action="store_true", help="incomplete 也返回非 0")
    args = parser.parse_args()
    units, layout_errors = iter_units()
    results = layout_errors + [check_unit(u) for u in units]
    for r in results:
        print(f"{r.status:10} {r.unit}" + (f"  # {r.detail}" if r.detail else ""))
    counts: dict[str, int] = {}
    for r in results:
        counts[r.status] = counts.get(r.status, 0) + 1
    print("summary:", ", ".join(f"{k}={v}" for k, v in sorted(counts.items())))
    if any(r.status == "invalid" for r in results):
        return 1
    if args.strict and any(r.status == "incomplete" for r in results):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
