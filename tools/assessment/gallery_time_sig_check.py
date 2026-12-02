#!/usr/bin/env python3
"""gallery 拍号回归：系统起点/中途变更 + 换行处不重复、不漏。

用法（仓库根目录，带 guitarpro 的 venv）：
    .venv/Scripts/python.exe tools/assessment/gallery_time_sig_check.py

做法：
1. 用 CLI 跑 archive gallery 的 5 页真实导出图（只读），输出到 build/tmp/gallery_ts_check；
2. 读 gallery.gp5 的逐小节拍号作为 truth；
3. 比较 skeleton.json 的 measures[].time（逐小节）与 meta.time_signatures（变更点）；
4. 检查换行边界：系统首小节的生效拍号必须等于 gp5；courtesy 事件只作提示、不得造成重复变更点。

退出码 0=通过；1=有差异（打印前 20 条）。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess.exe import default_exe  # noqa: E402

DEFAULT_EXE = default_exe()
GALLERY = (
    ROOT
    / "archive"
    / "aiaomr-python-v0"
    / "tests"
    / "fixtures"
    / "staff"
    / "gallery"
)
DEFAULT_OUT = ROOT / "build" / "tmp" / "gallery_ts_check"


def gp5_signatures(score_path: Path) -> list[tuple[int, int]]:
    sys.path.insert(0, str(ROOT / "python"))
    from guitarpro import parse  # noqa: PLC0415

    song = parse(str(score_path))
    signatures: list[tuple[int, int]] = []
    for header in song.measureHeaders:
        signature = header.timeSignature
        denominator = (
            signature.denominator.value
            if hasattr(signature.denominator, "value")
            else signature.denominator
        )
        signatures.append((int(signature.numerator), int(denominator)))
    return signatures


def expected_changes(signatures: list[tuple[int, int]]) -> list[tuple[int, int, int]]:
    changes: list[tuple[int, int, int]] = []
    previous: tuple[int, int] | None = None
    for index, signature in enumerate(signatures, start=1):
        if signature != previous:
            changes.append((index, signature[0], signature[1]))
            previous = signature
    return changes


def run_cli(exe: Path, out_dir: Path) -> dict:
    if out_dir.exists():
        for path in sorted(out_dir.rglob("*"), reverse=True):
            if path.is_file():
                path.unlink()
            else:
                path.rmdir()
    out_dir.mkdir(parents=True, exist_ok=True)
    command = [
        str(exe),
        "run",
        "--input",
        str(GALLERY / "export"),
        "--class",
        "P",
        "--rows",
        "staff,tab",
        "--until",
        "skeleton",
        "--out",
        str(out_dir / "run"),
        "--dump",
        str(out_dir),
        "--json",
    ]
    completed = subprocess.run(command, capture_output=True, text=True)
    if completed.returncode != 0:
        print("CLI failed:\n" + completed.stderr[-2000:])
        raise SystemExit(1)
    skeleton = out_dir / "skeleton" / "skeleton.json"
    if not skeleton.is_file():
        print(f"missing {skeleton}")
        raise SystemExit(1)
    return json.loads(skeleton.read_text(encoding="utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, default=DEFAULT_EXE)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args()

    signatures = gp5_signatures(GALLERY / "gallery.gp5")
    dump = run_cli(args.exe, args.out)
    measures = {measure["index"]: measure for measure in dump["measures"]}
    systems = dump["systems"]
    events = dump["meta"].get("time_sig_events") or []
    table = [
        (item["measure"], item["beats"], item["beat_type"])
        for item in dump["meta"].get("time_signatures") or []
    ]

    problems: list[str] = []
    if len(measures) != len(signatures):
        problems.append(f"measure count {len(measures)} != gp5 {len(signatures)}")
    for index, expected in enumerate(signatures, start=1):
        measure = measures.get(index)
        if measure is None:
            problems.append(f"m{index} missing")
            continue
        time = measure.get("time") or {}
        actual = (time.get("beats", 0), time.get("beat_type", 0))
        if actual == (0, 0):
            problems.append(f"m{index} time unknown, expected {expected}")
        elif actual != expected:
            problems.append(f"m{index} time {actual} != gp5 {expected}")

    expected_table = expected_changes(signatures)
    if table != expected_table:
        problems.append(f"meta.time_signatures {table} != gp5 {expected_table}")

    # 换行边界：每个系统首小节的生效拍号必须等于 gp5（header 优先；courtesy 不得覆盖）。
    for system in systems:
        first_measure = next(
            (m["index"] for m in dump["measures"] if m["system"] == system["index"]),
            None,
        )
        if first_measure is None:
            continue
        time = measures[first_measure].get("time") or {}
        actual = (time.get("beats", 0), time.get("beat_type", 0))
        if actual != signatures[first_measure - 1]:
            problems.append(
                f"system {system['index']} head m{first_measure} time {actual} "
                f"!= gp5 {signatures[first_measure - 1]}"
            )

    courtesy = [event for event in events if event.get("source") == "courtesy"]
    source_counts: dict[str, int] = {}
    for event in events:
        source = event.get("source", "?")
        source_counts[source] = source_counts.get(source, 0) + 1
    # gallery 的 GP8 导出不在行末印 courtesy；出现即检测假阳。
    if courtesy:
        problems.append(f"unexpected courtesy events on gallery: {courtesy[:3]}")

    print(
        f"measures={len(measures)} systems={len(systems)} "
        f"changes={len(expected_table)} events={len(events)} sources={source_counts} "
        f"courtesy={len(courtesy)}"
    )
    if problems:
        print(f"FAIL ({len(problems)} problems)")
        for problem in problems[:20]:
            print("  -", problem)
        return 1
    print("PASS: measures[].time == gp5; change table == gp5; system heads correct")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
