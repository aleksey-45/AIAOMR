"""符尾 truth：从规范化 beam truth 派生每个 stem 的 expected_flag_hooks。

规则（与 docs/spec/beam_truth_spec.md 对齐）：
- beamed=true  -> flag_hooks=0（梁覆盖，不画符尾）
- beamed=false -> 时值对应层数（8分1、16分2、32分3）；长音=0
- 不读检测器输出；当前只覆盖 1 钩真实样本时，2/3 钩仍保留字段。
"""
from __future__ import annotations

import json
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any

from . import beam_truth

SCHEMA_VERSION = 1
LAYER = "staff"
FLAGS_FILE = "flags.json"


@dataclass(frozen=True)
class FlagNote:
    tick: int
    duration_ticks: int
    beamed: bool
    expected_hooks: int


@dataclass
class FlagTruth:
    unit: str
    source: str
    cells: dict[int, list[FlagNote]] = field(default_factory=dict)

    def to_json(self) -> dict[str, Any]:
        return {
            "schema_version": SCHEMA_VERSION,
            "layer": LAYER,
            "unit": self.unit,
            "source": self.source,
            "rules": {
                "beamed": 0,
                "eighth": 1,
                "sixteenth": 2,
                "thirty_second": 3,
                "dotted": "duration * 1.5",
            },
            "cells": [
                {"index": index, "notes": [asdict(note) for note in self.cells[index]]}
                for index in sorted(self.cells)
            ],
        }


def derive_from_beam_truth(truth: beam_truth.BeamTruth) -> FlagTruth:
    cells: dict[int, list[FlagNote]] = {}
    for index, notes in truth.cells.items():
        cells[index] = [
            FlagNote(note.tick, note.duration_ticks, note.beamed,
                     0 if note.beamed else beam_truth.beam_layers_for_duration(
                         note.duration_ticks))
            for note in notes
        ]
    return FlagTruth(unit=truth.unit, source=f"{truth.source}#flag_hooks", cells=cells)


def load_flag_truth(path: Path) -> FlagTruth:
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("schema_version") != SCHEMA_VERSION or data.get("layer") != LAYER:
        raise ValueError(f"flags truth schema/layer 不匹配: {path}")
    cells: dict[int, list[FlagNote]] = {}
    for cell in data.get("cells") or []:
        cells[int(cell["index"])] = [
            FlagNote(int(note["tick"]), int(note["duration_ticks"]),
                     bool(note.get("beamed")), int(note.get("expected_hooks", 0)))
            for note in cell.get("notes") or []
        ]
    return FlagTruth(unit=str(data.get("unit", "")),
                     source=str(data.get("source", "")), cells=cells)


def write_flag_truth(unit_path: Path) -> Path:
    beam = beam_truth.load_beam_truth(unit_path / "expected" / "beams.json")
    truth = derive_from_beam_truth(beam)
    path = unit_path / "expected" / FLAGS_FILE
    path.write_text(json.dumps(truth.to_json(), ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")
    return path


def evaluate_staff_dump(staff_dump: dict[str, Any], truth: FlagTruth) -> dict[str, Any]:
    total = exact = expected_positive = detected_positive = true_positive = 0
    skipped: list[dict[str, Any]] = []
    confusion: dict[str, int] = {}
    for cell in staff_dump.get("cells") or []:
        index = int(cell.get("index", -1))
        notes = truth.cells.get(index)
        if notes is None:
            continue
        stems = sorted(cell.get("stems") or [], key=lambda stem: float(stem.get("x", 0.0)))
        if len(notes) != len(stems):
            skipped.append({"index": index, "expected": len(notes), "stems": len(stems)})
            continue
        for note, stem in zip(notes, stems):
            expected = int(note.expected_hooks)
            actual = int(stem.get("flag_hooks", 0))
            total += 1
            exact += expected == actual
            expected_positive += expected > 0
            detected_positive += actual > 0
            true_positive += expected > 0 and actual > 0
            key = f"{expected}->{actual}"
            confusion[key] = confusion.get(key, 0) + 1
    precision = true_positive / detected_positive if detected_positive else 0.0
    recall = true_positive / expected_positive if expected_positive else 0.0
    return {
        "compared": total,
        "exact_hooks": exact / total if total else 0.0,
        "precision": precision,
        "recall": recall,
        "skipped": skipped,
        "confusion": dict(sorted(confusion.items())),
    }
