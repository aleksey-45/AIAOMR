"""休止符 assessment（R5）门控测试：合成 rests.json + expected/measure.json 派生。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from aiaomr_assess.staff import rests as rests_mod
from conftest import (
    PNG_1X1,
    expected_cells,
    note_beat,
    rest,
    rest_cell,
    synthetic_expected,
    write_rests,
)

# ---------------------------------------------------------------------------
# fixture builders
# ---------------------------------------------------------------------------


def write_measure_dump(root: Path, cells: list[dict]) -> Path:
    """最小 measure.json：每格 columns/evidence（rest_tab_clear 用）。"""
    dump = root / "dump" / "measure"
    dump.mkdir(parents=True, exist_ok=True)
    payload = {"schema_version": 1, "layer": "measure",
               "summary": {"cells": len(cells), "columns": 0, "notes": 0,
                           "abstained": sum(1 for cell in cells if cell.get("abstain"))},
               "measures": cells}
    (dump / "measure.json").write_text(json.dumps(payload, ensure_ascii=False),
                                       encoding="utf-8")
    return dump


def write_rest_skeleton_dump(root: Path, count: int, *, width: int = 200, deg: float = 10.0,
                             crops: bool = False) -> Path:
    dump = root / "dump" / "skeleton"
    dump.mkdir(parents=True, exist_ok=True)
    measures = [{"index": index + 1, "page": 0, "system": 1, "deg": deg,
                 "box": [0, 0, width, 100], "printed": index + 1,
                 "multi_rest_count": 1, "header_clipped": False,
                 "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                 "tab_lines": [120.0, 140.0, 160.0, 180.0]}
                for index in range(count)]
    (dump / "skeleton.json").write_text(json.dumps({
        "schema_version": 1, "layer": "skeleton",
        "systems": [{"index": 1, "page": 0, "band": [0, 0, 100, 200], "deg": deg,
                     "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                     "tab_lines": [120.0, 140.0, 160.0, 180.0]}],
        "measures": measures, "warnings": [],
    }), encoding="utf-8")
    if crops:
        for index in range(count):
            (dump / f"measure_{index + 1}.crop.png").write_bytes(PNG_1X1)
    return dump


def measure_cell(index: int, columns: list[dict] | None = None,
                 evidence: list[dict] | None = None, *, abstain: dict | None = None) -> dict:
    return {"index": index, "columns": columns or [], "evidence": evidence or [],
            "abstain": abstain, "warnings": []}


def column(x_ratio: float) -> dict:
    return {"x_ratio": x_ratio, "notes": [], "confidence": 0.9}


def synthetic_actual() -> list[dict]:
    return [
        rest_cell(1, [rest(1, "quarter", [10, 0, 30, 20]),
                      rest(2, "quarter", [50, 0, 70, 20])]),
        rest_cell(2, [rest(3, "whole", [120, 0, 150, 20])]),
        rest_cell(3, []),
    ]


def synthetic_measure_cells() -> list[dict]:
    return [
        measure_cell(1, [column(0.90)]),
        measure_cell(2, []),
        measure_cell(3, [column(0.90)]),
    ]


def evaluate_synthetic(root: Path, *, actual: list[dict] | None = None,
                       expected: dict | None = None,
                       measure_cells: list[dict] | None = None,
                       annotations_payload: dict | None = None,
                       skeleton: bool = True, schema_version: int = 1) -> dict:
    expected = expected or synthetic_expected()
    actual = synthetic_actual() if actual is None else actual
    measure_cells = synthetic_measure_cells() if measure_cells is None else measure_cells
    measure_dir = write_measure_dump(root, measure_cells)
    write_rests(measure_dir, actual, annotations=annotations_payload,
                schema_version=schema_version)
    rest_dump = rests_mod.load_rest_dump(measure_dir)
    assert rest_dump is not None
    measure_dump = measure_mod.load_measure_dump(measure_dir)
    skeleton_dump = None
    if skeleton:
        skeleton_dump = skeleton_mod.load_dump(write_rest_skeleton_dump(root, len(measure_cells)))
    return rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump,
        rest_annotations=rests_mod.load_rest_annotations(measure_dir),
        measure_dump=measure_dump, skeleton_dump=skeleton_dump)


# ---------------------------------------------------------------------------
# 映射
# ---------------------------------------------------------------------------


# ---------------------------------------------------------------------------
# 指标
# ---------------------------------------------------------------------------


def test_rest_fabrication_and_f1(tmp_path: Path) -> None:
    actual = synthetic_actual()
    actual[2]["rests"] = [rest(4, "half", [160, 0, 180, 20])]  # cell3 不该有休止
    result = evaluate_synthetic(tmp_path, actual=actual)
    metrics = result["metrics"]
    assert metrics["rest_fabrication"]["actual"] == 1
    assert metrics["rest_fabrication"]["observed"] == "fail"
    assert metrics["rest_glyph_f1"]["value"] < 1.0
    assert result["fabrication"] == 1


def test_whole_half_confusion(tmp_path: Path) -> None:
    actual = [
        rest_cell(1, [rest(1, "half", [10, 0, 30, 20]),
                      rest(2, "quarter", [50, 0, 70, 20])]),
        rest_cell(2, [rest(3, "half", [120, 0, 150, 20])]),
        rest_cell(3, []),
    ]
    result = evaluate_synthetic(tmp_path, actual=actual)
    # cell1: expected quarter×2, actual half+quarter -> 0 互换；cell2: whole->half = 1
    assert result["whole_half_confusion"] == 1
    assert result["metrics"]["whole_half_confusion"]["observed"] == "fail"
    # whole/half 算 fabrication，rest_glyph_f1 降低
    assert result["metrics"]["rest_fabrication"]["actual"] >= 1


def test_rest_tab_clear_column_violation(tmp_path: Path) -> None:
    # 列中心 x=0.1*200=20 落在休止框 [10,30]±3.5 内
    measure_cells = [measure_cell(1, [column(0.1)]), measure_cell(2, []),
                     measure_cell(3, [])]
    result = evaluate_synthetic(tmp_path, measure_cells=measure_cells)
    violations = result["tab_clear"]["violations"]
    assert result["metrics"]["rest_tab_clear"]["actual"] == 1  # 只有第一个休止压列
    assert result["metrics"]["rest_tab_clear"]["observed"] == "fail"
    assert violations[0]["reasons"][0]["reason"] == "tab_column"


def test_rest_tab_clear_evidence_violation(tmp_path: Path) -> None:
    measure_cells = [measure_cell(1, [], [{"kind": "tab_digit",
                                           "box": [12, 5, 25, 20],
                                           "label": "A:3", "confidence": 0.9}]),
                     measure_cell(2, []), measure_cell(3, [])]
    result = evaluate_synthetic(tmp_path, measure_cells=measure_cells)
    assert result["metrics"]["rest_tab_clear"]["actual"] == 1
    reasons = [entry["reasons"][0]["reason"]
               for entry in result["tab_clear"]["violations"]]
    assert reasons == ["tab_evidence"]


def test_abstain_coverage_and_rate(tmp_path: Path) -> None:
    actual = synthetic_actual()
    actual[0]["rests"] = []
    actual[0]["abstain"] = {"reason": "rest_tab_unavailable"}
    result = evaluate_synthetic(tmp_path, actual=actual)
    assert result["abstained"] == 1
    assert result["metrics"]["rest_coverage"]["actual"] == 1  # cell2 仍覆盖
    assert result["metrics"]["rest_coverage"]["expected"] == 2
    assert result["metrics"]["rest_abstain_rate"]["value"] == round(1 / 3, 4)


def test_zero_expected_rests_is_na_and_zero_false_rests_still_passes(tmp_path: Path) -> None:
    """expected 无休止（old_man 口径）：比率 0/0 记 N/A，不写 1.0/pass；零误报仍有效。"""
    expected = expected_cells([{
        "index": 1, "printed": 1, "multi_rest_count": 1,
        "source_measures": [1, 1], "bar_ticks": 1920,
        "beats": [note_beat(0, 1920)],
    }])
    measure_dir = write_measure_dump(tmp_path, [measure_cell(1, [])])
    write_rests(measure_dir, [rest_cell(1, [])])
    rest_dump = rests_mod.load_rest_dump(measure_dir)
    assert rest_dump is not None
    result = rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump,
        measure_dump=measure_mod.load_measure_dump(measure_dir),
        skeleton_dump=skeleton_mod.load_dump(write_rest_skeleton_dump(tmp_path, 1)))
    metrics = result["metrics"]
    for name in ("rest_glyph_f1", "rest_cell_exact", "rest_coverage", "rest_tab_clear"):
        metric = metrics[name]
        assert metric["status"] == "N/A", name
        assert metric.get("value") is None, name
        assert metric["observed"] == "N/A", name
    assert result["expected_rest_cells"] == 0 and result["expected_rest_glyphs"] == 0
    # 零误报语义不变：没有输出休止 = rest_fabrication 仍 pass。
    assert metrics["rest_fabrication"]["status"] == "pass"
    assert metrics["rest_fabrication"]["observed"] == "pass"


def test_rest_tab_clear_unverified_columns_is_pending_not_pass(tmp_path: Path) -> None:
    """有输出休止但缺 crop 宽/裁片：limitation 说不算通过，状态不得仍 pass。"""
    result = evaluate_synthetic(tmp_path, skeleton=False)
    metric = result["metrics"]["rest_tab_clear"]
    assert metric["status"] == "pending"
    assert metric["observed"] == "pending"
    assert "不算 tab_clear 通过" in metric["detail"]
    assert result["tab_clear"]["unverified_columns"] > 0
