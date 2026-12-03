"""休止符 assessment（R5）测试：合成 rests.json + expected/measure.json 派生。

覆盖：tick->基类型映射、附点归基类型、整小节 whole、逐格多重集 F1/cell exact/
fabrication/whole-half 混淆、rest_tab_clear（列/evidence/宽度缺失时 unverified）、
abstain/coverage、annotations variant、rests.json 缺失 pending、evaluate_measure 自动接线。
"""
from __future__ import annotations

import base64
import json
from pathlib import Path

import pytest
from aiaomr_assess.measure import measure as measure_mod
from aiaomr_assess.measure import measure_expected as measure_expected_loader
from aiaomr_assess.skeleton import skeleton as skeleton_mod
from aiaomr_assess.staff import rests as rests_mod

ROOT = Path(__file__).resolve().parents[3]
PNG_1X1 = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)


# ---------------------------------------------------------------------------
# fixture builders
# ---------------------------------------------------------------------------


def rest(index: int, kind: str, box: list[int] | None = None, *,
         full_bar: bool = False) -> dict:
    return {
        "index": index,
        "kind": kind,
        "box": box if box is not None else [10 + index * 20, 0, 30 + index * 20, 20],
        "x_ratio": 0.1,
        "line_index": 2,
        "anchor_line": -1,
        "full_bar": full_bar,
        "hook_boxes": [],
        "confidence": 0.8,
    }


def rest_cell(index: int, rest_list: list[dict], *, abstain: dict | None = None) -> dict:
    return {"index": index, "rests": rest_list, "evidence": [],
            "abstain": abstain, "warnings": []}


def write_rests(dump_dir: Path, cells: list[dict], *,
                annotations: dict | None = None,
                schema_version: int = 1) -> Path:
    dump_dir.mkdir(parents=True, exist_ok=True)
    rests_total = sum(len(cell.get("rests") or []) for cell in cells)
    payload = {
        "schema_version": schema_version,
        "layer": "measure",
        "summary": {"cells": len(cells), "rests": rests_total,
                    "abstained": sum(1 for cell in cells if cell.get("abstain"))},
        "rests": cells,
    }
    path = dump_dir / "rests.json"
    path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")
    if annotations is not None:
        (dump_dir / "annotations.rests.json").write_text(
            json.dumps(annotations, ensure_ascii=False), encoding="utf-8")
    return path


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


def write_skeleton_dump(root: Path, count: int, *, width: int = 200, deg: float = 10.0,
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


def note_beat(tick: int = 0, duration: int = 480) -> dict:
    return {"tick": tick, "duration_ticks": duration, "rest": False,
            "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]}


def rest_beat(duration: int, tick: int = 0) -> dict:
    return {"tick": tick, "duration_ticks": duration, "rest": True, "notes": []}


def expected_cells(cells: list[dict]) -> dict:
    return {
        "schema_version": 1, "layer": "measure", "unit": "synthetic", "class": "P",
        "record_only": False,
        "truth": {"path": "truth/synthetic.gp5", "gp5_measures": len(cells),
                  "notes_total": 1, "tie_in_total": 0},
        "truth_scope": {"kind": "full", "printed_from": 1, "printed_to": len(cells),
                        "display_cells": len(cells), "sum_multi_rest": len(cells),
                        "note_count": 1},
        "cells": cells,
        "pending": [],
    }


def synthetic_expected() -> dict:
    """cell1 两个四分休止；cell2 整小节 whole；cell3 只有音（无 expected rest）。"""
    return expected_cells([
        {"index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
         "bar_ticks": 1920, "beats": [rest_beat(480, 0), rest_beat(480, 480)]},
        {"index": 2, "printed": 2, "multi_rest_count": 1, "source_measures": [2, 2],
         "bar_ticks": 1920, "beats": [rest_beat(1920, 0)]},
        {"index": 3, "printed": 3, "multi_rest_count": 1, "source_measures": [3, 3],
         "bar_ticks": 1920, "beats": [note_beat(0)]},
    ])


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


def annotations(measures: list[int], variant: str = "structure_only") -> dict:
    return {
        "schema_version": 1, "layer": "measure", "variant": variant,
        "items": [{"id": f"r{index}", "kind": "rest", "measure": index,
                   "bbox": [0, 0, 10, 10], "variant": variant, "hook_bboxes": []}
                  for index in measures],
    }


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
        skeleton_dump = skeleton_mod.load_dump(write_skeleton_dump(root, len(measure_cells)))
    return rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump,
        rest_annotations=rests_mod.load_rest_annotations(measure_dir),
        measure_dump=measure_dump, skeleton_dump=skeleton_dump)


# ---------------------------------------------------------------------------
# 映射
# ---------------------------------------------------------------------------


def test_base_kind_from_ticks() -> None:
    mapping = {120: "16th", 240: "8th", 480: "quarter", 720: "quarter",
               960: "half", 1440: "half", 1920: "whole"}
    for ticks, kind in mapping.items():
        assert rests_mod.base_kind_from_ticks(ticks) == kind, ticks
    # 附点/其它时值归到不超过它的最大基类型
    assert rests_mod.base_kind_from_ticks(180) == "16th"
    assert rests_mod.base_kind_from_ticks(360) == "8th"
    assert rests_mod.base_kind_from_ticks(2880) == "whole"
    assert rests_mod.base_kind_from_ticks(60) == "32nd"
    assert rests_mod.base_kind_from_ticks(0) is None
    assert rests_mod.base_kind_from_ticks(None) is None


def test_normalize_actual_kind() -> None:
    assert rests_mod.normalize_actual_kind("whole") == "whole"
    assert rests_mod.normalize_actual_kind("8th") == "8th"
    assert rests_mod.normalize_actual_kind("quarter_dotted") == "quarter"
    assert rests_mod.normalize_actual_kind("rest_half") == "half"
    assert rests_mod.normalize_actual_kind("unknown") is None
    assert rests_mod.normalize_actual_kind(None) is None


def test_expected_rest_whole_bar_and_multirest() -> None:
    expected = expected_cells([
        {"index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
         "bar_ticks": 1440, "beats": [rest_beat(1440, 0)]},
        {"index": 2, "printed": 2, "multi_rest_count": 2, "source_measures": [2, 3],
         "bar_ticks": 1920, "beats": []},
        {"index": 3, "printed": 3, "multi_rest_count": 1, "source_measures": [4, 4],
         "bar_ticks": 1920, "beats": [rest_beat(720, 0)]},
    ])
    cells = rests_mod.expected_rest_cells(expected)
    assert cells[1]["rests"] == [{"kind": "whole", "duration_ticks": 1440,
                                  "tick": 0, "full_bar": True}]
    assert cells[2]["rests"] == [] and cells[2]["multi_rest"] is True
    assert cells[3]["rests"][0]["kind"] == "quarter"


def test_expected_rest_stats_on_real_units() -> None:
    expectations = {
        ("P", "night_dancer"): (58, 114),
        ("P", "kletka"): (4, 4),
        ("P", "old_man_and_sea"): (0, 0),
        ("V", "hanabi"): (10, 11),
    }
    for (cls, unit), (cells_expected, glyphs_expected) in expectations.items():
        unit_path = ROOT / "assessment" / cls / unit
        expected = measure_expected_loader.load_measure_expected(unit_path)
        assert expected is not None
        cells = rests_mod.expected_rest_cells(expected)
        rest_cells = [cell for cell in cells.values() if cell["rests"]]
        glyphs = sum(len(cell["rests"]) for cell in cells.values())
        assert len(rest_cells) == cells_expected, (unit, len(rest_cells))
        assert glyphs == glyphs_expected, (unit, glyphs)


# ---------------------------------------------------------------------------
# 指标
# ---------------------------------------------------------------------------


def test_perfect_rest_metrics_gated(tmp_path: Path) -> None:
    result = evaluate_synthetic(tmp_path, annotations_payload=annotations([1, 2]))
    metrics = result["metrics"]
    expected_names = ("rest_glyph_f1", "rest_cell_exact", "rest_fabrication",
                      "whole_half_confusion", "rest_tab_clear", "rest_coverage",
                      "rest_abstain_rate")
    for name in expected_names:
        metric = metrics[name]
        assert metric["status"] == "pass", name
        assert metric["gate"] is True, name
        assert metric["observed"] == "pass", name
    assert metrics["rest_glyph_f1"]["value"] == 1.0
    assert metrics["rest_glyph_f1"]["actual"] == 3
    assert metrics["rest_glyph_f1"]["expected"] == 3
    assert metrics["rest_cell_exact"]["value"] == 1.0
    assert metrics["rest_cell_exact"]["actual"] == 2
    assert metrics["rest_fabrication"]["actual"] == 0
    assert metrics["whole_half_confusion"]["actual"] == 0
    assert metrics["rest_tab_clear"]["actual"] == 0
    assert metrics["rest_coverage"]["value"] == 1.0
    assert metrics["rest_abstain_rate"]["value"] == 0.0
    assert result["rest_ablation"] == "unavailable (template matcher is no-op)"
    assert result["dump_present"] is True
    assert result["variant"] == "structure_only"
    assert result["cell_variants"] == {1: ["structure_only"], 2: ["structure_only"]}
    assert result["tab_clear"]["columns_checked"] == 3
    assert result["tab_clear"]["unverified_columns"] == 0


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


def test_rest_tab_clear_unverified_without_crop_width(tmp_path: Path) -> None:
    expected = synthetic_expected()
    measure_dir = write_measure_dump(tmp_path, synthetic_measure_cells())
    write_rests(measure_dir, synthetic_actual())
    rest_dump = rests_mod.load_rest_dump(measure_dir)
    measure_dump = measure_mod.load_measure_dump(measure_dir)
    result = rests_mod.evaluate_rests(
        expected, rest_dump=rest_dump, rest_annotations=None,
        measure_dump=measure_dump, skeleton_dump=None)
    tab_clear = result["tab_clear"]
    assert tab_clear["rests_total"] == 3
    assert tab_clear["columns_checked"] == 0
    assert tab_clear["unverified_columns"] == 3
    assert tab_clear["evidence_checked"] == 3
    assert result["metrics"]["rest_tab_clear"]["actual"] == 0
    assert result["warnings"]  # 限制写入 warnings，报告显式提示


def test_abstain_coverage_and_rate(tmp_path: Path) -> None:
    actual = synthetic_actual()
    actual[0]["rests"] = []
    actual[0]["abstain"] = {"reason": "rest_tab_unavailable"}
    result = evaluate_synthetic(tmp_path, actual=actual)
    assert result["abstained"] == 1
    assert result["metrics"]["rest_coverage"]["actual"] == 1  # cell2 仍覆盖
    assert result["metrics"]["rest_coverage"]["expected"] == 2
    assert result["metrics"]["rest_abstain_rate"]["value"] == round(1 / 3, 4)


def test_missing_rest_dump_is_record_pending(tmp_path: Path) -> None:
    result = rests_mod.evaluate_rests(synthetic_expected(), rest_dump=None,
                                      measure_dump=None, skeleton_dump=None)
    assert result["dump_present"] is False
    for name in ("rest_glyph_f1", "rest_cell_exact", "rest_fabrication",
                 "whole_half_confusion", "rest_tab_clear", "rest_coverage",
                 "rest_abstain_rate"):
        metric = result["metrics"][name]
        assert metric["status"] == "record"
        assert metric["gate"] is False
        assert metric["observed"] == "pending"
    assert result["rest_ablation"] == "unavailable (template matcher is no-op)"


def test_unmapped_actual_kind(tmp_path: Path) -> None:
    actual = synthetic_actual()
    actual[2]["rests"] = [rest(4, "weird_glyph", [160, 0, 180, 20])]
    result = evaluate_synthetic(tmp_path, actual=actual)
    assert result["unmapped_actual"] == {"weird_glyph": 1}
    assert result["metrics"]["rest_fabrication"]["actual"] == 1


def test_truth_conflicts_excluded_from_rest_scoring(tmp_path: Path) -> None:
    expected = synthetic_expected()
    expected["truth_conflicts"] = {"cells": [2], "printed": [2],
                                   "kind": "page_vs_truth", "reason": "合成测试",
                                   "excluded_from": ["rest_glyph_f1"]}
    actual = synthetic_actual()
    actual[1]["rests"] = []  # 冲突格缺失不影响准确率
    result = evaluate_synthetic(tmp_path, actual=actual, expected=expected)
    assert result["metrics"]["rest_glyph_f1"]["value"] == 1.0
    assert result["cell_exact_total"] == 1  # 只剩 cell1 参与 exact
    assert result["excluded_cells"] == [2]


# ---------------------------------------------------------------------------
# evaluate_measure 自动接线
# ---------------------------------------------------------------------------


def test_evaluate_measure_autoloads_rests(tmp_path: Path) -> None:
    """--until measure 的 evaluate_measure 自动从 dump/measure/rests.json 读 rest 指标。"""
    from test_measure_metrics import (  # type: ignore[import-not-found]
        actual_measures,
        expected_two_cells,
        write_tab_dump,
    )
    from test_measure_metrics import (
        write_skeleton_dump as write_tab_skeleton,
    )
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    write_rests(dump_dir, [
        rest_cell(1, [rest(1, "half", [40, 0, 60, 20])]),
        rest_cell(2, [rest(2, "whole", [60, 0, 90, 20])]),
    ], annotations=annotations([1, 2]))
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    # gated rest 指标会进入 pass/fail，但本用例全对
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["rest_ablation"] == "unavailable (template matcher is no-op)"
    rests_info = evaluation["rests"]
    assert rests_info["dump_present"] is True
    assert rests_info["gated"] is True
    assert rests_info["variant"] == "structure_only"
    metrics = evaluation["metrics"]
    assert metrics["rest_glyph_f1"]["status"] == "pass"
    assert metrics["rest_glyph_f1"]["gate"] is True
    assert metrics["rest_glyph_f1"]["value"] == 1.0
    assert metrics["rest_cell_exact"]["actual"] == 2
    assert metrics["rest_fabrication"]["actual"] == 0
    assert all("rest_" not in line for line in evaluation["failures"])


def test_evaluate_measure_without_rests_is_pending_not_failing(tmp_path: Path) -> None:
    from test_measure_metrics import (  # type: ignore[import-not-found]
        actual_measures,
        expected_two_cells,
        write_tab_dump,
    )
    from test_measure_metrics import (
        write_skeleton_dump as write_tab_skeleton,
    )
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "pass", evaluation["failures"]
    rests_info = evaluation["rests"]
    assert rests_info["dump_present"] is False
    assert evaluation["metrics"]["rest_glyph_f1"]["observed"] == "pending"


def test_bad_rests_json_does_not_crash_evaluate_measure(tmp_path: Path) -> None:
    from test_measure_metrics import (  # type: ignore[import-not-found]
        actual_measures,
        expected_two_cells,
        write_tab_dump,
    )
    from test_measure_metrics import (
        write_skeleton_dump as write_tab_skeleton,
    )
    measures = actual_measures()
    dump_dir = write_tab_dump(tmp_path, measures)
    (dump_dir / "rests.json").write_text("{bad json", encoding="utf-8")
    second_dir = write_tab_dump(tmp_path / "run2", measures)
    skeleton_dump = skeleton_mod.load_dump(write_tab_skeleton(tmp_path, 2))
    assert skeleton_dump is not None
    evaluation = measure_mod.evaluate_measure(
        expected_two_cells(), dump=measure_mod.load_measure_dump(dump_dir),
        skeleton_dump=skeleton_dump, second_dump_dir=second_dir,
        deterministic_enabled=True, exit_code=0, events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))
    assert evaluation["status"] == "pass", evaluation["failures"]
    assert evaluation["rests"]["dump_present"] is False
    assert any("不可解析" in note for note in evaluation["rests"]["warnings"])


def test_load_rest_dump_zero_based_indexes(tmp_path: Path) -> None:
    dump_dir = tmp_path / "measure"
    dump_dir.mkdir()
    (dump_dir / "rests.json").write_text(json.dumps({
        "schema_version": 1, "layer": "measure",
        "rests": [rest_cell(0, [rest(1, "whole")]), rest_cell(1, [])],
    }), encoding="utf-8")
    dump = rests_mod.load_rest_dump(dump_dir)
    assert dump is not None
    assert [cell["index"] for cell in dump.cells] == [1, 2]


def test_load_rest_dump_missing_returns_none(tmp_path: Path) -> None:
    assert rests_mod.load_rest_dump(tmp_path / "nope") is None


def test_load_rest_dump_bad_json_raises(tmp_path: Path) -> None:
    dump_dir = tmp_path / "measure"
    dump_dir.mkdir()
    (dump_dir / "rests.json").write_text("{bad json", encoding="utf-8")
    with pytest.raises(rests_mod.RestDumpError):
        rests_mod.load_rest_dump(dump_dir)


# ---------------------------------------------------------------------------
# report.md / review.md 接线
# ---------------------------------------------------------------------------


def _report_with_rests() -> dict:
    rest_result = rests_mod.evaluate_rests(synthetic_expected(), rest_dump=None)
    metrics = dict(rest_result["metrics"])
    return {
        "schema_version": 1, "generated_at": "2026-11-19T09:00:00",
        "mode": "measure", "until": "measure",
        "exe": {"path": "x", "sha256": "abc"}, "out_root": "out",
        "review_root": "review", "notes": "", "notes_detail": [],
        "summary": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0,
                    "dev_only": 0},
        "exit_code": 0,
        "units": [{
            "id": "synthetic", "class": "P", "status": "pass", "mode": "measure",
            "dev_only": False, "review_dir": "review/P/synthetic",
            "truth": {"gp5_measures": 3, "scope_display_cells": 3,
                      "scope_notes": 1, "tie_in_total": 0, "scope_kind": "full",
                      "scope_printed_from": 1, "scope_printed_to": 3},
            "measure": {
                "schema": "tab_columns", "metrics": metrics,
                "truth_conflicts": {}, "abstain_reasons": {}, "diff_cells": [],
                "rests": rest_result,
            },
            "smoke": None,
        }],
    }


def test_report_markdown_has_rest_section() -> None:
    from aiaomr_assess.report import report as report_mod
    text = report_mod.render_markdown(_report_with_rests())
    assert "## 休止符（R5）" in text
    assert "门：expected.gated=true" in text
    assert "rest_glyph_f1" in text
    assert "template matcher is no-op" in text


def test_measure_review_md_has_rest_section(tmp_path: Path) -> None:
    from types import SimpleNamespace

    from aiaomr_assess.cli import cli
    rest_result = rests_mod.evaluate_rests(synthetic_expected(), rest_dump=None)
    evaluation = {
        "status": "pass", "schema": "tab_columns",
        "expected_cells": 3, "expected_notes": 1, "expected_ties": 0,
        "record_only": False, "truth_conflicts": {"cells": []},
        "abstain_reasons": {}, "diff_cells": [], "total_notes": 0,
        "total_ties": 0, "total_columns": 0, "excluded_conflict_notes": 0,
        "excluded_conflict_ties": 0, "excluded_conflict_columns": 0,
        "scored_columns": 0, "readable_cells": 3,
        "metrics": rest_result["metrics"], "rests": rest_result,
    }
    review_dir = tmp_path / "review"
    review_dir.mkdir()
    unit = SimpleNamespace(cls="P", unit_id="synthetic")
    path = cli._write_measure_review(
        review_dir, unit, synthetic_expected(),
        {"gp5_measures": 3, "notes_total": 1, "tie_in_total": 0},
        evaluation, 0, None)
    text = path.read_text(encoding="utf-8")
    assert "## 休止符（R5）" in text
    assert "rest_ablation=unavailable (template matcher is no-op)" in text
    assert "rest_glyph_f1" in text
