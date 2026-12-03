"""符尾 truth 派生/加载/评估的 JSON 级测试（不生成图片）。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess.staff import beam_truth, flag_truth

ROOT = Path(__file__).resolve().parents[3]


def test_derive_from_beam_truth() -> None:
    beam = beam_truth.BeamTruth(
        unit="demo", source="unit",
        cells={1: [
            beam_truth.BeamNote(0, 240, 0, 0, 1, False, 0),
            beam_truth.BeamNote(240, 120, 0, 0, 2, True, 2),
            beam_truth.BeamNote(360, 480, 0, 1, 0, False, 0),
        ]},
    )
    flags = flag_truth.derive_from_beam_truth(beam)
    assert [note.expected_hooks for note in flags.cells[1]] == [1, 0, 0]


def test_flag_truth_round_trip(tmp_path: Path) -> None:
    truth = flag_truth.FlagTruth(
        unit="demo", source="unit",
        cells={2: [flag_truth.FlagNote(0, 120, False, 2)]},
    )
    path = tmp_path / "flags.json"
    path.write_text(json.dumps(truth.to_json(), ensure_ascii=False), encoding="utf-8")
    loaded = flag_truth.load_flag_truth(path)
    assert loaded.cells[2][0].expected_hooks == 2


def test_evaluate_staff_flags() -> None:
    truth = flag_truth.FlagTruth(
        unit="demo", source="unit",
        cells={1: [flag_truth.FlagNote(0, 240, False, 1),
                   flag_truth.FlagNote(240, 480, False, 0),
                   flag_truth.FlagNote(720, 120, False, 2)]},
    )
    dump = {"cells": [{"index": 1, "stems": [
        {"x": 10, "flag_hooks": 1},
        {"x": 20, "flag_hooks": 0},
        {"x": 30, "flag_hooks": 1},
    ]}]}
    metrics = flag_truth.evaluate_staff_dump(dump, truth)
    assert metrics["compared"] == 3
    assert metrics["exact_hooks"] == pytest.approx(2 / 3)
    assert metrics["precision"] == 1.0
    assert metrics["recall"] == 1.0


@pytest.mark.parametrize("unit", ["P/night_dancer", "V/hanabi"])
def test_frozen_flag_truth(unit: str) -> None:
    unit_path = ROOT / "assessment" / unit
    frozen = unit_path / "expected" / "flags.json"
    beams = unit_path / "expected" / "beams.json"
    if not frozen.is_file() or not beams.is_file():
        pytest.skip(f"缺 truth: {unit}")
    loaded = flag_truth.load_flag_truth(frozen)
    derived = flag_truth.derive_from_beam_truth(beam_truth.load_beam_truth(beams))
    assert loaded.to_json()["cells"] == derived.to_json()["cells"]
