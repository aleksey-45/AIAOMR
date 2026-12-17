"""pytest 共享配置：把 python/ 放进 sys.path；缺真值/产物时跳过而不是假通过。

同时集中多个测试模块共用的 dump 构造 helpers（TAB / 休止符 / audit）。
"""
from __future__ import annotations

import base64
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "python"))

PNG_1X1 = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)


# ---------------------------------------------------------------------------
# 通用 JSON / report 信封 helpers（C6 / trace 等测试共用）
# ---------------------------------------------------------------------------


def write_json(path: Path, payload: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")


def report_envelope(units: list[dict], **extra: object) -> dict:
    return {
        "schema_version": 1, "generated_at": "2026-12-15T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review", "notes": "", "notes_detail": [],
        "units": units,
        "summary": {"units": len(units), "pass": len(units), "fail": 0,
                    "pending": 0, "error": 0},
        "exit_code": 0, **extra,
    }


# ---------------------------------------------------------------------------
# measure / TAB dump builders
# ---------------------------------------------------------------------------


def write_skeleton_dump(root: Path, count: int) -> Path:
    dump = root / "dump" / "skeleton"
    dump.mkdir(parents=True, exist_ok=True)
    measures = [{"index": index + 1, "page": 0, "system": 1, "deg": 20.0,
                 "box": [0, 0, 100, 100], "printed": index + 1,
                 "multi_rest_count": 1, "header_clipped": index == 0,
                 "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                 "tab_lines": [120.0, 140.0, 160.0, 180.0]}
                for index in range(count)]
    (dump / "skeleton.json").write_text(json.dumps({
        "schema_version": 1, "layer": "skeleton",
        "systems": [{"index": 1, "page": 0, "band": [0, 0, 100, 200], "deg": 20.0,
                     "staff_lines": [10.0, 30.0, 50.0, 70.0, 90.0],
                     "tab_lines": [120.0, 140.0, 160.0, 180.0]}],
        "measures": measures, "warnings": [],
    }), encoding="utf-8")
    for index in range(count):
        (dump / f"measure_{index + 1}.crop.png").write_bytes(PNG_1X1)
    return dump


def write_tab_dump(root: Path, measures: list[dict], *, legacy: bool = False) -> Path:
    import copy
    dump = root / "dump" / "measure"
    dump.mkdir(parents=True, exist_ok=True)
    payload_measures = copy.deepcopy(measures)
    columns_total = sum(len(measure.get("columns") or []) for measure in payload_measures)
    notes_total = sum(len(column.get("notes") or [])
                      for measure in payload_measures
                      for column in measure.get("columns") or [])
    summary = {"cells": len(payload_measures), "columns": columns_total,
               "notes": notes_total,
               "abstained": sum(1 for measure in payload_measures if measure.get("abstain"))}
    if legacy:
        summary = {"measures": len(payload_measures),
                   "abstained": summary["abstained"], "beats": 1, "notes": notes_total}
        for measure in payload_measures:
            measure.pop("columns", None)
            measure["beats"] = []
    payload: dict = {"schema_version": 1, "layer": "measure", "summary": summary,
                     "measures": payload_measures}
    (dump / "measure.json").write_text(json.dumps(payload, ensure_ascii=False),
                                       encoding="utf-8")
    return dump


def note(string: int, fret: int, tied: bool = False, mute: bool = False, *,
         slide_in: str | None = None, slide_out: str | None = None) -> dict:
    payload = {"string": string, "fret": fret, "tied": tied, "mute": mute}
    if slide_in is not None:
        payload["slide_in"] = slide_in
    if slide_out is not None:
        payload["slide_out"] = slide_out
    return payload


def column(x_ratio: float, notes: list[dict]) -> dict:
    return {"x_ratio": x_ratio, "notes": notes, "confidence": 0.9}


def expected_two_cells() -> dict:
    """expected/measure.json 同 schema 的子集（beats 仍在；TAB 指标从 beats 派生）。"""
    return {
        "schema_version": 1, "layer": "measure", "unit": "synthetic", "class": "P",
        "record_only": False,
        "truth": {"path": "truth/synthetic.gp5", "gp5_measures": 2, "notes_total": 2,
                  "tie_in_total": 0},
        "truth_scope": {"kind": "full", "printed_from": 1, "printed_to": 2,
                        "display_cells": 2, "sum_multi_rest": 2, "note_count": 2},
        "cells": [
            {"index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
             "bar_ticks": 1920,
             "beats": [
                 {"tick": 0, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]},
                 {"tick": 480, "duration_ticks": 480, "rest": False,
                  "notes": [{"string": 2, "fret": 5, "tie_in": False, "tie_out": False}]},
                 {"tick": 960, "duration_ticks": 960, "rest": True, "notes": []},
             ]},
            {"index": 2, "printed": 2, "multi_rest_count": 1, "source_measures": [2, 2],
             "bar_ticks": 1920,
             "beats": [{"tick": 0, "duration_ticks": 1920, "rest": True, "notes": []}]},
        ],
        "pending": [],
    }


def actual_measures() -> list[dict]:
    return [
        {"index": 1, "abstain": None, "evidence": [], "warnings": [],
         "columns": [column(0.2, [note(1, 3)]), column(0.5, [note(2, 5)])]},
        {"index": 2, "abstain": None, "evidence": [], "warnings": [], "columns": []},
    ]


def evaluate(root: Path, measures: list[dict], expected: dict | None = None, *,
             second: bool = True, enabled: bool = True, legacy: bool = False,
             skeleton_count: int = 2) -> dict:
    from aiaomr_assess.measure import measure as measure_mod

    expected = expected or expected_two_cells()
    dump_dir = write_tab_dump(root, measures, legacy=legacy)
    dump = measure_mod.load_measure_dump(dump_dir)
    assert dump is not None
    second_dir = None
    if second:
        second_dir = write_tab_dump(root / "run2", measures, legacy=legacy)
    skeleton_dump = measure_mod.skeleton_mod.load_dump(
        write_skeleton_dump(root, skeleton_count))
    assert skeleton_dump is not None
    return measure_mod.evaluate_measure(
        expected, dump=dump, skeleton_dump=skeleton_dump,
        second_dump_dir=second_dir, deterministic_enabled=enabled, exit_code=0,
        events=[{"event": "run.finished"}],
        thresholds=dict(measure_mod.DEFAULT_THRESHOLDS))


# ---------------------------------------------------------------------------
# 休止符 dump / expected builders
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


def note_beat(tick: int = 0, duration: int = 480) -> dict:
    return {"tick": tick, "duration_ticks": duration, "rest": False,
            "notes": [{"string": 1, "fret": 3, "tie_in": False, "tie_out": False}]}


def rest_beat(duration: int, tick: int = 0) -> dict:
    return {"tick": tick, "duration_ticks": duration, "rest": True, "notes": []}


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


def annotations(measures: list[int], variant: str = "structure_only") -> dict:
    return {
        "schema_version": 1, "layer": "measure", "variant": variant,
        "items": [{"id": f"r{index}", "kind": "rest", "measure": index,
                   "bbox": [0, 0, 10, 10], "variant": variant, "hook_bboxes": []}
                  for index in measures],
    }


# ---------------------------------------------------------------------------
# audit dump / truth builders
# ---------------------------------------------------------------------------


def _write_audit(dump_dir: Path, uncovered_ratio: float = 0.10,
                 warnings: int = 0) -> None:
    path = dump_dir / "measure"
    path.mkdir(parents=True, exist_ok=True)
    payload = {
        "schema_version": 1, "layer": "measure",
        "cells": [{"index": 42, "uncovered_ink_ratio": uncovered_ratio,
                   "warnings": [{"code": "uncovered_ink", "message": "x",
                                 "where": None}] * warnings}],
        "summary": {"cells": 1, "warning_total": warnings,
                    "detected_symbols_total": 200,
                    "unexplained_ink_rate": 0.05,
                    "explained_coverage": 0.95},
    }
    (path / "audit.json").write_text(json.dumps(payload), encoding="utf-8")


def _audit_truth(annotations: list[dict], missed: int = 0) -> dict:
    return {
        "schema_version": 1, "layer": "measure_audit", "unit": "unit_a",
        "class": "V", "domain": "V_row", "sampled_cells": [42],
        "annotations": annotations,
        "audit_missed": [{"cell": 42, "kind": "arc", "evidence": "x"}] * missed,
        "notes": "synthetic",
    }

def expected_slide_cells() -> dict:
    """一格两条 slide（对应 old_man m32）：string2 fret12 intoFromBelow、string2 fret8 outDownwards。"""
    expected = expected_two_cells()
    expected["cells"] = [{
        "index": 1, "printed": 1, "multi_rest_count": 1, "source_measures": [1, 1],
        "bar_ticks": 1920,
        "beats": [
            {"tick": 0, "duration_ticks": 240, "rest": False,
             "notes": [{"string": 2, "fret": 12, "tie_in": False, "tie_out": False,
                        "slides": ["intoFromBelow"]}]},
            {"tick": 240, "duration_ticks": 1680, "rest": False,
             "notes": [{"string": 2, "fret": 8, "tie_in": False, "tie_out": False,
                        "slides": ["outDownwards"]}]},
        ]}]
    expected["truth"]["notes_total"] = 2
    expected["truth_scope"] = {"kind": "full", "printed_from": 1, "printed_to": 1,
                               "display_cells": 1, "sum_multi_rest": 1, "note_count": 2}
    return expected


def actual_slide_measures() -> list[dict]:
    """与 expected_slide_cells 完全匹配的 dump：12 左侧 intoFromBelow、8 右侧 outDownwards。"""
    return [{"index": 1, "abstain": None, "evidence": [], "warnings": [],
             "columns": [column(0.2, [note(2, 12, slide_in="intoFromBelow")]),
                         column(0.5, [note(2, 8, slide_out="outDownwards")])]}]
