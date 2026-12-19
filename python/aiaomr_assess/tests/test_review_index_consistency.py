"""A9：review index.json 与 report.units 的一致性断言（同 run 两者必须一一对应）。

实现由 ``cli_prepare._update_review_index_summary`` 提供（以 report.units 为准重建）；
本文件只锁定契约：顺序/集合一致、旧 unit 不残留、C++ 写的 stages 等字段保留。
"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess.cli import cli


def _unit(cls: str, unit_id: str, status: str = "pass") -> dict:
    return {
        "id": unit_id,
        "class": cls,
        "status": status,
        "mode": "measure",
        "dev_only": False,
        "review_dir": f"assessment/review/ts/{cls}/{unit_id}",
        "measure": {"schema": "tab_columns", "metrics": {}},
    }


def _report(units: list[dict], until: str = "measure") -> dict:
    return {
        "schema_version": 1,
        "generated_at": "2026-12-14T10:00:00",
        "mode": until,
        "until": until,
        "run_name": "ts",
        "units": units,
        "summary": {"units": len(units), "pass": len(units), "fail": 0, "pending": 0,
                    "error": 0},
        "exit_code": 0,
    }


def _assert_index_matches_report(index: dict, report: dict) -> None:
    """核心一致性断言：index.units 与 report.units 的 (class,id) 集合/顺序/status 完全一致。"""
    index_keys = [(u.get("class"), u.get("id")) for u in index["units"]]
    report_keys = [(u.get("class"), u.get("id")) for u in report["units"]]
    # 同一 unit 在 report 里重复时按首次出现去重（_update_review_index_summary 的契约）。
    deduped: list[tuple] = []
    for key in report_keys:
        if key not in deduped:
            deduped.append(key)
    assert index_keys == deduped
    assert len(index_keys) == len(set(index_keys))
    by_key = {(u.get("class"), u.get("id")): u for u in index["units"]}
    first_by_key: dict[tuple, dict] = {}
    for unit in report["units"]:
        first_by_key.setdefault((unit.get("class"), unit.get("id")), unit)
    for key, unit in first_by_key.items():
        assert by_key[key]["status"] == unit.get("status")


def test_index_rewrites_stage_default_by_until(tmp_path: Path) -> None:
    review_root = tmp_path / "review"
    review_root.mkdir(parents=True)
    report = _report([_unit("P", "kletka")], until="skeleton")
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    _assert_index_matches_report(index, report)
    assert index["units"][0]["stages"] == ["recognition", "purify", "skeleton"]


def test_index_deduplicates_report_units(tmp_path: Path) -> None:
    review_root = tmp_path / "review"
    review_root.mkdir(parents=True)
    report = _report([_unit("P", "kletka"), _unit("P", "kletka", "fail"), _unit("V", "hanabi")])
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    _assert_index_matches_report(index, report)
    assert [(u["class"], u["id"]) for u in index["units"]] == [("P", "kletka"), ("V", "hanabi")]


def test_index_empty_report_clears_units(tmp_path: Path) -> None:
    review_root = tmp_path / "review"
    review_root.mkdir(parents=True)
    (review_root / "index.json").write_text(json.dumps({
        "schema_version": 1,
        "units": [{"class": "V", "id": "stale_unit", "stages": ["recognition"]}],
    }), encoding="utf-8")
    report = _report([])
    path = cli._update_review_index_summary(review_root, report)
    index = json.loads(path.read_text(encoding="utf-8"))
    _assert_index_matches_report(index, report)
    assert index["units"] == []
