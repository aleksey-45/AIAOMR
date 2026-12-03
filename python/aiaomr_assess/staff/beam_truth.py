"""横梁层数 truth 的规范化派生、加载与评估。

口径：
- truth 来自 `expected/measure.json` 的 beat 时值，不读检测器输出；
- 一个非休止 beat 视为一根 stem（和弦共享 stem）；
- 8 分 1 层、16 分 2 层、32 分 3 层，附点按 ×1.5 处理；
- 连续短音且首尾相接才属于同一梁组；单音短音是符尾，记为 0 层；
- 当前 expected 没有 voice/breakBeam，因此跨 voice 和强制断梁尚未建模；
  `BeamNote` 保留 `voice` 字段，后续可无痛接 GP5 的 `breakBeam`。
"""
from __future__ import annotations

import json
import math
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any

from ..measure import measure_expected as measure_expected_loader

SCHEMA_VERSION = 1
LAYER = "staff"
BEAMS_FILE = "beams.json"
MAX_LAYERS = 3
TICKS_PER_BEAT = 480


@dataclass(frozen=True)
class BeamNote:
    tick: int
    duration_ticks: int
    voice: int = 0
    beat: int = 0
    group: int = 0
    beamed: bool = False
    expected_layers: int = 0


@dataclass
class BeamTruth:
    unit: str
    source: str
    cells: dict[int, list[BeamNote]] = field(default_factory=dict)
    warnings: list[str] = field(default_factory=list)

    def to_json(self) -> dict[str, Any]:
        return {
            "schema_version": SCHEMA_VERSION,
            "layer": LAYER,
            "unit": self.unit,
            "source": self.source,
            "rules": {
                "eighth": 1,
                "sixteenth": 2,
                "thirty_second": 3,
                "dotted": "duration * 1.5",
                "group": "同一拍内连续短音且首尾相接",
                "single_short_note": 0,
            },
            "cells": [
                {"index": index, "notes": [asdict(note) for note in self.cells[index]]}
                for index in sorted(self.cells)
            ],
            "warnings": list(self.warnings),
        }


def beam_layers_for_duration(duration_ticks: int, ticks_per_beat: int = 480) -> int:
    """按四分音符 tick 数返回符尾/梁层数；四分及更长返回 0。"""
    if duration_ticks <= 0 or ticks_per_beat <= 0:
        return 0
    base = float(duration_ticks)
    # 附点优先：360 -> 240, 180 -> 120, 90 -> 60。
    for factor in (1.5, 1.0):
        candidate = base / factor
        if abs(candidate - round(candidate)) > 1e-6:
            continue
        ratio = ticks_per_beat / candidate
        if ratio < 1.0:
            return 0
        layers = round(math.log2(ratio))
        if abs(math.log2(ratio) - layers) > 1e-6:
            continue
        return max(0, min(MAX_LAYERS, layers))
    return 0


def derive_cell_notes(cell: dict[str, Any]) -> list[BeamNote]:
    """从一个 expected display cell 的 beats 派生 stem 级层数。"""
    raw = [
        beat for beat in cell.get("beats") or []
        if not beat.get("rest") and beat.get("notes")
    ]
    raw.sort(key=lambda beat: (int(beat.get("tick", 0)), int(beat.get("voice", 0))))
    notes: list[BeamNote] = []
    index = 0
    group = 0
    while index < len(raw):
        layers = beam_layers_for_duration(int(raw[index].get("duration_ticks", 0)))
        if layers == 0:
            notes.append(BeamNote(int(raw[index].get("tick", 0)),
                                  int(raw[index].get("duration_ticks", 0)),
                                  int(raw[index].get("voice", 0)),
                                  int(raw[index].get("tick", 0)) // TICKS_PER_BEAT, 0, False, 0))
            index += 1
            continue
        end = index + 1
        while end < len(raw):
            previous = raw[end - 1]
            current = raw[end]
            previous_tick = int(previous.get("tick", 0))
            previous_duration = int(previous.get("duration_ticks", 0))
            same_voice = int(previous.get("voice", 0)) == int(current.get("voice", 0))
            same_beat = previous_tick // TICKS_PER_BEAT == int(current.get("tick", 0)) // TICKS_PER_BEAT
            adjacent = previous_tick + previous_duration == int(current.get("tick", 0))
            if not same_voice or not same_beat or not adjacent:
                break
            if beam_layers_for_duration(int(current.get("duration_ticks", 0))) == 0:
                break
            end += 1
        group += 1
        beamed = end - index >= 2
        for beat in raw[index:end]:
            notes.append(BeamNote(int(beat.get("tick", 0)),
                                  int(beat.get("duration_ticks", 0)),
                                  int(beat.get("voice", 0)),
                                  int(beat.get("tick", 0)) // TICKS_PER_BEAT, group, beamed,
                                  beamed and beam_layers_for_duration(
                                      int(beat.get("duration_ticks", 0)))))
        index = end
    return notes


def derive_from_expected(unit_path: Path) -> BeamTruth:
    expected = measure_expected_loader.load_measure_expected(unit_path)
    if expected is None:
        raise ValueError(f"缺少 expected/measure.json: {unit_path}")
    cells: dict[int, list[BeamNote]] = {}
    for cell in expected.get("cells") or []:
        cells[int(cell["index"])] = derive_cell_notes(cell)
    return BeamTruth(unit=str(expected.get("unit", unit_path.name)),
                     source="expected/measure.json#duration_ticks",
                     cells=cells)


def load_beam_truth(path: Path) -> BeamTruth:
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("schema_version") != SCHEMA_VERSION or data.get("layer") != LAYER:
        raise ValueError(f"beams truth schema/layer 不匹配: {path}")
    cells: dict[int, list[BeamNote]] = {}
    for cell in data.get("cells") or []:
        cells[int(cell["index"])] = [
            BeamNote(int(note["tick"]), int(note["duration_ticks"]),
                     int(note.get("voice", 0)), int(note.get("beat", 0)),
                     int(note.get("group", 0)), bool(note.get("beamed")),
                     int(note.get("expected_layers", 0)))
            for note in cell.get("notes") or []
        ]
    return BeamTruth(unit=str(data.get("unit", path.parent.parent.name)),
                     source=str(data.get("source", path.name)),
                     cells=cells, warnings=list(data.get("warnings") or []))


def write_beam_truth(unit_path: Path) -> Path:
    truth = derive_from_expected(unit_path)
    path = unit_path / "expected" / BEAMS_FILE
    path.write_text(json.dumps(truth.to_json(), ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")
    return path


def evaluate_staff_dump(staff_dump: dict[str, Any], truth: BeamTruth) -> dict[str, Any]:
    """按 cell 内非休止 beat 顺序 ↔ stem x 顺序对齐，计算 stem 层数指标。"""
    total = exact = has_beam = 0
    expected_positive = detected_positive = true_positive = 0
    skipped_cells: list[dict[str, Any]] = []
    confusion: dict[str, int] = {}
    for cell in staff_dump.get("cells") or []:
        index = int(cell.get("index", -1))
        notes = truth.cells.get(index)
        if notes is None:
            continue
        stems = sorted(cell.get("stems") or [], key=lambda stem: float(stem.get("x", 0.0)))
        if len(notes) != len(stems):
            skipped_cells.append({"index": index, "expected": len(notes),
                                  "stems": len(stems)})
            continue
        for note, stem in zip(notes, stems):
            expected = int(note.expected_layers)
            actual = int(stem.get("beam_layers", 0))
            total += 1
            exact += expected == actual
            has_beam += (expected > 0) == (actual > 0)
            expected_positive += expected > 0
            detected_positive += actual > 0
            true_positive += expected > 0 and actual > 0
            key = f"{expected}->{actual}"
            confusion[key] = confusion.get(key, 0) + 1
    precision = true_positive / detected_positive if detected_positive else 0.0
    recall = true_positive / expected_positive if expected_positive else 0.0
    return {
        "compared": total,
        "exact_layers": exact / total if total else 0.0,
        "has_beam": has_beam / total if total else 0.0,
        "precision": precision,
        "recall": recall,
        "skipped_cells": skipped_cells,
        "confusion": dict(sorted(confusion.items())),
    }


if __name__ == "__main__":
    import sys

    if len(sys.argv) < 2:
        raise SystemExit("usage: python -m aiaomr_assess.staff.beam_truth <unit_dir> [...]")
    for raw in sys.argv[1:]:
        print(write_beam_truth(Path(raw)))
