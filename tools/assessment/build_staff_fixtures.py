"""Build real-data staff fixtures from all P units + V/hanabi.

Runs only `--until skeleton` once per unit, then stores the skeleton dump
(`skeleton.json` + measure_<index>.crop.png) plus notehead truth derived from
`expected/measure.json`. The staff tests read the fixture and call
`read_staff_symbols`, without rerunning recognition/purify/skeleton.

Usage:
    python tools/assessment/build_staff_fixtures.py [--exe PATH] [--out DIR]
"""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))

from aiaomr_assess.core.exe import default_exe

DEFAULT_EXE = default_exe()
DEFAULT_OUT = ROOT / "build" / "tmp" / "staff_fixtures"
UNITS = (
    ("P", "bass", "kletka"),
    ("P", "bass", "night_dancer"),
    ("P", "bass", "old_man_and_sea"),
    ("V", "bass", "hanabi"),
)


def note_truth(expected_path: Path) -> dict[str, dict[str, object]]:
    expected = json.loads(expected_path.read_text(encoding="utf-8"))
    base_ticks = {"whole": 1920, "half": 960, "quarter": 480, "8th": 240, "16th": 120,
                  "32nd": 60, "64th": 30}
    cells: dict[str, dict[str, object]] = {}
    for cell in expected.get("cells", []):
        notes = 0
        long_notes = 0
        short_notes = 0
        columns = 0
        rests: dict[str, int] = {}
        for beat in cell.get("beats", []):
            beat_notes = beat.get("notes", [])
            if beat_notes:
                columns += 1
            for _note in beat_notes:
                notes += 1
                if int(beat.get("duration_ticks", 0)) >= 960:
                    long_notes += 1
                else:
                    short_notes += 1
            if beat.get("rest") and int(cell.get("multi_rest_count", 1)) <= 1:
                ticks = int(beat.get("duration_ticks", 0))
                kind = None
                for name, base in sorted(base_ticks.items(), key=lambda item: item[1]):
                    if base <= ticks:
                        kind = name
                if kind is not None:
                    rests[kind] = rests.get(kind, 0) + 1
        cells[str(int(cell["index"]))] = {
            "notes": notes,
            "long": long_notes,
            "short": short_notes,
            "columns": columns,
            "rests": rests,
            "multi_rest_count": int(cell.get("multi_rest_count", 1)),
        }
    return cells


def build_unit(exe: Path, out_root: Path, cls: str, instrument: str, unit: str) -> None:
    unit_dir = out_root / cls / unit
    images = ROOT / "assessment" / cls / instrument / unit / "images"
    expected = ROOT / "assessment" / cls / instrument / unit / "expected" / "measure.json"
    if not images.is_dir() or not expected.is_file():
        print(f"skip {cls}/{instrument}/{unit}: missing images/expected", file=sys.stderr)
        return
    if unit_dir.exists():
        shutil.rmtree(unit_dir)
    unit_dir.mkdir(parents=True)
    dump = unit_dir / "dump"
    cmd = [
        str(exe),
        "run",
        "--input",
        str(images),
        "--out",
        str(unit_dir / "out"),
        "--class",
        cls,
        "--until",
        "skeleton",
        "--dump",
        str(dump),
        "--json",
    ]
    completed = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=600, check=False)
    if completed.returncode != 0:
        raise RuntimeError(
            f"{cls}/{unit} failed ({completed.returncode}):\n"
            f"stdout:\n{completed.stdout[-3000:]}\nstderr:\n{completed.stderr[-3000:]}"
        )
    skeleton = dump / "skeleton" / "skeleton.json"
    if not skeleton.is_file():
        raise RuntimeError(f"{cls}/{unit}: missing {skeleton}")
    truth = {
        "unit": unit,
        "class": cls,
        "cells": note_truth(expected),
    }
    (unit_dir / "expected.json").write_text(
        json.dumps(truth, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(f"built {cls}/{unit}: {len(truth['cells'])} cells -> {unit_dir}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, default=DEFAULT_EXE)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args()
    if not args.exe.is_file():
        print(f"missing exe: {args.exe}", file=sys.stderr)
        return 2
    for cls, instrument, unit in UNITS:
        build_unit(args.exe, args.out, cls, instrument, unit)
    print(f"fixtures: {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
