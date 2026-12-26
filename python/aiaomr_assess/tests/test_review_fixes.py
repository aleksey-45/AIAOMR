"""review 可用性回归：truth_conflicts 评分排除与 index 摘要。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.cli import cli
from conftest import (  # type: ignore[import-not-found]
    actual_measures,
    column,
    evaluate,
    expected_two_cells,
    note,
)


def _conflict_expected() -> dict:
    expected = expected_two_cells()
    expected["truth_conflicts"] = {
        "cells": [2],
        "printed": [2],
        "kind": "page_vs_truth",
        "reason": "合成测试：视频 TAB 与 GP truth 冲突",
        "excluded_from": ["tab_note_f1", "fabrication", "tab_column_order_ok"],
    }
    return expected


def test_truth_conflicts_excluded_from_accuracy_and_diff(tmp_path: Path) -> None:
    measures = actual_measures()
    # 冲突格 2：实际多一个音（若未被排除会让 fabrication/note_f1 失败）
    measures[1]["columns"] = [column(0.3, [note(4, 12)])]
    evaluation = evaluate(tmp_path, measures, _conflict_expected())
    assert evaluation["status"] == "pass", evaluation["failures"]
    # diff_cells 不包含冲突格（真实差异应为空）
    assert evaluation["diff_cells"] == []
    conflicts = evaluation["truth_conflicts"]
    assert conflicts["cells"] == [2]
    assert conflicts["printed"] == [2]
    assert conflicts["excluded_from"]
    detail = evaluation["conflicts_detail"]
    assert len(detail) == 1
    assert detail[0]["cell"] == 2
    # 计数口径：total = excluded + scored
    assert evaluation["total_notes"] == 3
    assert evaluation["excluded_conflict_notes"] == 1
    assert evaluation["actual_notes"] == 2


def _fake_report(unit_entry: dict) -> dict:
    return {
        "schema_version": 1,
        "generated_at": "2026-11-18T09:30:00",
        "mode": "measure",
        "until": "measure",
        "exe": {"path": "x", "sha256": "abc"},
        "out_root": "out",
        "review_root": "assessment/review/ts",
        "notes": "",
        "notes_detail": [],
        "units": [unit_entry],
        "summary": {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0,
                    "dev_only": 0},
        "exit_code": 0,
    }


def _fake_unit() -> dict:
    return {
        "id": "hanabi", "class": "V", "instrument": "bass", "status": "pass", "mode": "measure",
        "dev_only": False, "review_dir": "assessment/review/ts/V/hanabi",
        "measure": {
            "schema": "tab_columns",
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                "actual": 218, "expected": 218},
                "fabrication": {"status": "pass", "gate": True, "actual": 0,
                                "expected": 0},
                "measure_coverage": {"status": "pass", "gate": True, "value": 1.0,
                                     "actual": 69, "expected": 69},
                "tab_tie_notes": {"status": "record", "observed": "fail", "gate": False,
                                  "actual": 1, "expected": 55},
                "tab_column_order_ok": {"status": "record", "observed": "fail",
                                        "gate": False, "value": 0.37,
                                        "actual": "26/69", "expected": "1.0"},
                "abstain_rate": {"status": "record", "observed": "pass",
                                 "gate": False, "value": 0.0,
                                 "actual": 0, "expected": 69},
            },
            "truth_conflicts": {"cells": [47, 51], "printed": [85, 89]},
            "excluded_conflict_notes": 29,
            "actual_notes": 218,
            "actual_ties": 1,
        },
        "smoke": None,
    }


def test_update_review_index_summary(tmp_path: Path) -> None:
    review_root = tmp_path / "review" / "ts"
    review_root.mkdir(parents=True)
    (review_root / "index.json").write_text(json.dumps({
        "mode": "assessment",
        "run": "ts",
        "schema_version": 1,
        "units": [{"class": "V", "instrument": "bass", "id": "hanabi",
                   "stages": ["recognition", "purify", "skeleton", "measure"]}],
    }, ensure_ascii=False), encoding="utf-8")
    report = _fake_report(_fake_unit())
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    assert index["summary"]["pass"] == 1
    assert index["exit_code"] == 0
    assert index["report"] == {"json": "report.json", "md": "report.md"}
    unit = index["units"][0]
    assert unit["id"] == "hanabi"
    assert unit["instrument"] == "bass"
    assert unit["status"] == "pass"
    assert unit["stages"] == ["recognition", "purify", "skeleton", "measure"]
    measure = unit["measure"]
    assert measure["tab_note_f1"]["status"] == "pass"
    assert measure["tab_tie_notes"]["status"] == "record"
    assert measure["tab_tie_notes"]["observed"] == "fail"
    assert measure["truth_conflicts"] == [47, 51]


def test_update_review_index_summary_merges_cpp_group_index(tmp_path: Path) -> None:
    """C++ 写的 group index（<review-root>/<class>/index.json）的 stages 必须并入根 index 重建，
    否则 until=write 重建后会退回默认阶段，丢掉 staff/measure/write。"""
    review_root = tmp_path / "review" / "ts"
    (review_root / "P").mkdir(parents=True)
    (review_root / "P" / "index.json").write_text(json.dumps({
        "schema_version": 1,
        "units": [{"class": "P", "instrument": "unknown", "id": "kletka",
                   "stages": ["recognition", "purify", "skeleton", "staff", "measure", "write"]}],
    }, ensure_ascii=False), encoding="utf-8")
    report = {
        "until": "write", "run_name": "ts", "generated_at": "now", "exit_code": 0,
        "summary": {"units": 1, "pass": 1},
        "units": [{"class": "P", "instrument": "bass", "id": "kletka", "status": "pass"}],
    }
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    unit = index["units"][0]
    assert unit["instrument"] == "bass"  # 语料 instrument 为准
    assert unit["stages"] == ["recognition", "purify", "skeleton", "staff", "measure", "write"]
