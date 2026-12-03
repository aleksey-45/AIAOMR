"""横梁 truth 派生/加载/评估的 JSON 级测试（不生成图片）。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess.staff import beam_truth

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize(
    "duration, layers",
    [(480, 0), (360, 1), (240, 1), (180, 2), (120, 2), (90, 3), (60, 3), (30, 3)],
)
def test_beam_layers_for_duration(duration: int, layers: int) -> None:
    assert beam_truth.beam_layers_for_duration(duration) == layers


def test_derive_cell_groups_shared_and_single_stem() -> None:
    cell = {
        "index": 1,
        "beats": [
            {"tick": 0, "duration_ticks": 360, "rest": False, "notes": [{"string": 1}]},
            {"tick": 360, "duration_ticks": 120, "rest": False, "notes": [{"string": 1}]},
            {"tick": 480, "duration_ticks": 240, "rest": False, "notes": [{"string": 1}]},
            {"tick": 720, "duration_ticks": 240, "rest": True, "notes": []},
            {"tick": 960, "duration_ticks": 240, "rest": False, "notes": [{"string": 1}]},
            {"tick": 1200, "duration_ticks": 480, "rest": False, "notes": [{"string": 1}]},
        ],
    }
    notes = beam_truth.derive_cell_notes(cell)
    assert [note.expected_layers for note in notes] == [1, 2, 0, 0, 0]
    assert [note.beamed for note in notes[:3]] == [True, True, False]
    assert notes[2].group != notes[0].group
    assert notes[0].group == notes[1].group


def test_truth_json_round_trip(tmp_path: Path) -> None:
    truth = beam_truth.BeamTruth(
        unit="demo",
        source="expected/measure.json#duration_ticks",
        cells={2: [beam_truth.BeamNote(0, 120, 0, 0, 1, True, 2)]},
    )
    path = tmp_path / "beams.json"
    path.write_text(json.dumps(truth.to_json(), ensure_ascii=False), encoding="utf-8")
    loaded = beam_truth.load_beam_truth(path)
    assert loaded.unit == "demo"
    assert loaded.cells[2][0].expected_layers == 2
    assert loaded.cells[2][0].beamed is True


def test_evaluate_staff_dump_alignment() -> None:
    truth = beam_truth.BeamTruth(
        unit="demo", source="unit",
        cells={1: [
            beam_truth.BeamNote(0, 240, 0, 0, 1, True, 1),
            beam_truth.BeamNote(240, 120, 0, 0, 1, True, 2),
            beam_truth.BeamNote(360, 480, 0, 0, 0, False, 0),
        ]},
    )
    dump = {"cells": [{"index": 1, "stems": [
        {"x": 10.0, "beam_layers": 1},
        {"x": 20.0, "beam_layers": 2},
        {"x": 30.0, "beam_layers": 0},
    ]}]}
    metrics = beam_truth.evaluate_staff_dump(dump, truth)
    assert metrics["compared"] == 3
    assert metrics["exact_layers"] == 1.0
    assert metrics["precision"] == 1.0
    assert metrics["recall"] == 1.0


def test_evaluate_skips_count_mismatch() -> None:
    truth = beam_truth.BeamTruth(
        unit="demo", source="unit",
        cells={1: [beam_truth.BeamNote(0, 240, 0, 0, 1, True, 1)]},
    )
    dump = {"cells": [{"index": 1, "stems": []}]}
    metrics = beam_truth.evaluate_staff_dump(dump, truth)
    assert metrics["compared"] == 0
    assert metrics["skipped_cells"] == [{"index": 1, "expected": 1, "stems": 0}]


@pytest.mark.parametrize("unit", ["P/night_dancer", "V/hanabi"])
def test_frozen_beam_truth_matches_derivation(unit: str) -> None:
    unit_path = ROOT / "assessment" / unit
    frozen = unit_path / "expected" / "beams.json"
    if not frozen.is_file() or not (unit_path / "expected" / "measure.json").is_file():
        pytest.skip(f"缺 truth: {unit}")
    derived = beam_truth.derive_from_expected(unit_path)
    loaded = beam_truth.load_beam_truth(frozen)
    assert loaded.to_json()["cells"] == derived.to_json()["cells"]
