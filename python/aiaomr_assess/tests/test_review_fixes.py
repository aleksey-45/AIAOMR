"""task-23：review 可用性修复的测试（record 状态 / truth_conflicts / review 根报告与 index 摘要）。"""
from __future__ import annotations

import json
from pathlib import Path
from types import SimpleNamespace

from aiaomr_assess import cli
from aiaomr_assess import report as report_mod
from test_measure_metrics import (  # type: ignore[import-not-found]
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
    assert evaluation["metrics"]["tab_note_f1"]["status"] == "pass"
    assert evaluation["metrics"]["fabrication"]["actual"] == 0
    # diff_cells 不包含冲突格（真实差异应为空）
    assert evaluation["diff_cells"] == []
    conflicts = evaluation["truth_conflicts"]
    assert conflicts["cells"] == [2]
    assert conflicts["printed"] == [2]
    assert conflicts["excluded_from"]
    detail = evaluation["conflicts_detail"]
    assert len(detail) == 1
    assert detail[0]["cell"] == 2
    assert detail[0]["overlay"] == "measure_002.overlay.png"
    # 计数口径：total = excluded + scored
    assert evaluation["total_notes"] == 3
    assert evaluation["excluded_conflict_notes"] == 1
    assert evaluation["actual_notes"] == 2


def test_record_metrics_status_and_failures_exclusion(tmp_path: Path) -> None:
    measures = actual_measures()
    measures[0]["columns"] = [column(0.2, [note(2, 5)]), column(0.5, [note(1, 3)])]
    evaluation = evaluate(tmp_path, measures)
    for name in ("tab_tie_notes", "tab_column_order_ok", "abstain_rate",
                 "columns", "notes"):
        metric = evaluation["metrics"][name]
        assert metric["status"] == "record", name
        assert metric["gate"] is False
        assert "observed" in metric, name
    # record 项不进 failures（即使 observed=fail）
    assert all("tab_column_order_ok" not in line for line in evaluation["failures"])
    assert all("tab_tie_notes" not in line for line in evaluation["failures"])
    assert evaluation["status"] == "pass"


def test_write_measure_conflicts_md(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path / "run", actual_measures(), _conflict_expected())
    unit = SimpleNamespace(cls="V", unit_id="hanabi")
    review_dir = tmp_path / "review"
    review_dir.mkdir()
    path = cli._write_measure_conflicts(review_dir, unit, evaluation)
    assert path is not None and path.is_file()
    text = path.read_text(encoding="utf-8")
    assert "truth_conflicts" in text
    assert "measure_002.overlay.png" in text
    assert "excluded_from" in text
    assert "| cell | printed |" in text


def test_write_measure_conflicts_md_none_without_conflicts(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path / "run", actual_measures())
    review_dir = tmp_path / "review"
    review_dir.mkdir()
    unit = SimpleNamespace(cls="P", unit_id="kletka")
    assert cli._write_measure_conflicts(review_dir, unit, evaluation) is None


def test_review_measure_review_md_has_conflicts_section(tmp_path: Path) -> None:
    evaluation = evaluate(tmp_path / "run", actual_measures(), _conflict_expected())
    review_dir = tmp_path / "review"
    review_dir.mkdir()
    unit = SimpleNamespace(cls="V", unit_id="hanabi")
    truth_info = {"gp5_measures": 2, "notes_total": 2, "tie_in_total": 0}
    conflicts_md = cli._write_measure_conflicts(review_dir, unit, evaluation)
    path = cli._write_measure_review(
        review_dir, unit, _conflict_expected(), truth_info, evaluation, 0, conflicts_md)
    text = path.read_text(encoding="utf-8")
    assert "## truth_conflicts" in text
    assert "total_notes" in text and "scored_new" in text and "excluded_conflict_notes" in text
    assert "真实差异格（已排除 truth_conflicts" in text
    assert "已被 truth_conflicts 排除的格已人工核对" in text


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
        "id": "hanabi", "class": "V", "status": "pass", "mode": "measure",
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
        "units": [{"class": "V", "id": "hanabi",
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
    assert unit["status"] == "pass"
    assert unit["stages"] == ["recognition", "purify", "skeleton", "measure"]
    measure = unit["measure"]
    assert measure["tab_note_f1"]["status"] == "pass"
    assert measure["tab_tie_notes"]["status"] == "record"
    assert measure["tab_tie_notes"]["observed"] == "fail"
    assert measure["truth_conflicts"] == [47, 51]


def test_render_markdown_record_and_conflicts() -> None:
    report = _fake_report(_fake_unit())
    text = report_mod.render_markdown(report)
    assert "| V | hanabi | pass |" in text
    assert "truth_conflicts" in text
    assert "## 记录项（record，不参与硬门" in text
    assert "record" in text
    # record 指标不应出现在失败项列表里
    failures_section = text.split("## 失败项")[1].split("## ")[0]
    assert "tab_tie_notes" not in failures_section
    assert "tab_column_order_ok" not in failures_section
    # 表头含 conflicts 列且显示冲突格数
    assert "conflicts" in text
    assert "2格" in text


def test_update_review_index_summary_preserves_units_and_stages(tmp_path: Path) -> None:
    review_root = tmp_path / "review" / "ts"
    review_root.mkdir(parents=True)
    report = _fake_report(_fake_unit())
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    assert len(index["units"]) == 1
    assert index["units"][0]["stages"] == [
        "recognition", "purify", "skeleton", "measure"]
