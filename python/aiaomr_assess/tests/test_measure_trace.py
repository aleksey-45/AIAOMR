"""B6：decision_trace 读取、page 回填、rescue 统计与 C6/audit 接线（只观测）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import pytest
from aiaomr_assess.harness import eval_harness
from aiaomr_assess.measure import measure_trace
from aiaomr_assess.report import report as report_mod
from aiaomr_assess.report import report_c6


@pytest.fixture(autouse=True)
def _isolate_report_root(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(report_c6, "DEFAULT_ROOT", tmp_path)


def _write_json(path: Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")


def _trace(rule_id: str, *, scope: str = "head", target: str = "notehead.filled",
           rescue_kind: str = "wzncc", score: float = 0.7, threshold: float = 0.68,
           passed: bool = True, accepted: bool = True, reason: str = "ok",
           cell: int = 1, page: int = -1, evidence: str = "weighted_zncc",
           rule: str = "test rule", box: list[int] | None = None) -> dict[str, Any]:
    payload: dict[str, Any] = {
        "rule_id": rule_id, "rule": rule, "scope": scope, "target": target,
        "evidence": evidence, "rescue_kind": rescue_kind, "score": score,
        "threshold": threshold, "passed": passed, "accepted": accepted,
        "reason": reason, "cell": cell, "page": page,
    }
    if box is not None:
        payload["box"] = box
    return payload


def _write_trace_dump(root: Path, *, head: dict[int, list[dict[str, Any]]],
                      rest: dict[int, list[dict[str, Any]]],
                      pages: dict[int, int],
                      head_budgets: list[dict[str, Any]] | None = None,
                      rest_budgets: list[dict[str, Any]] | None = None) -> Path:
    dump = root / "dump"
    if head is not None:
        payload: dict[str, Any] = {
            "schema_version": 1, "layer": "measure", "scope": "head",
            "summary": {"cells": len(head),
                        "trace_entries": sum(len(v) for v in head.values())},
            "cells": [{"index": index, "decision_trace": items}
                      for index, items in sorted(head.items())],
        }
        if head_budgets is not None:
            payload["rule_budgets"] = head_budgets
        _write_json(dump / "staff" / "head_decision_trace.json", payload)
    if rest is not None:
        payload = {
            "schema_version": 1, "layer": "measure", "scope": "rest",
            "summary": {"cells": len(rest),
                        "trace_entries": sum(len(v) for v in rest.values())},
            "cells": [{"index": index, "decision_trace": items}
                      for index, items in sorted(rest.items())],
        }
        if rest_budgets is not None:
            payload["rule_budgets"] = rest_budgets
        _write_json(dump / "measure" / "rest_decision_trace.json", payload)
    _write_json(dump / "skeleton" / "skeleton.json", {
        "schema_version": 1, "layer": "skeleton", "systems": [],
        "measures": [{"index": index, "page": page} for index, page in sorted(pages.items())],
        "warnings": [],
    })
    return dump


def _sample_trace_dump(root: Path) -> Path:
    return _write_trace_dump(
        root,
        head={
            1: [
                _trace("head.rescue.solid_interior", cell=1, score=0.5, threshold=0.85,
                       passed=False, accepted=False, rescue_kind="interior_ink",
                       evidence="ellipse_interior_ink",
                       reason="raw_below_interior_rescue_floor",
                       box=[0, 0, 20, 12]),
                _trace("head.rescue.solid_interior", cell=1, score=0.9, threshold=0.85,
                       passed=True, accepted=True, rescue_kind="interior_ink",
                       evidence="ellipse_interior_ink",
                       reason="raw_and_interior_rescue_passed"),
                _trace("head.override.offstaff_tolerance", cell=1, score=0.8, threshold=0.78,
                       passed=True, accepted=True, rescue_kind="off_staff_tolerance",
                       evidence="weighted_zncc+grid_gap",
                       reason="offstaff_tolerance_expanded"),
            ],
            5: [
                _trace("head.rescue.solid_interior", cell=5, score=0.91, threshold=0.85,
                       passed=True, accepted=True, rescue_kind="interior_ink",
                       evidence="ellipse_interior_ink",
                       reason="raw_and_interior_rescue_passed"),
            ],
        },
        rest={
            1: [
                _trace("rest.template.extra_hook_gate", scope="rest",
                       target="rest.multi_hook", rescue_kind="hook_gate",
                       evidence="shape_score_hook_gate", score=0.9, threshold=0.8,
                       passed=True, accepted=True, cell=1),
                _trace("rest.override.tab_unavailable", scope="rest", target="rest.glyph",
                       rescue_kind="override_tab_unavailable", score=0.0, threshold=0.0,
                       passed=True, accepted=False, cell=1, evidence="tab_abstain",
                       reason="tab_abstain_no_rest_output"),
            ],
            2: [
                _trace("rest.template.extra_hook_gate", scope="rest",
                       target="rest.multi_hook", rescue_kind="hook_gate",
                       evidence="shape_score_hook_gate", score=0.5, threshold=0.8,
                       passed=False, accepted=False, cell=2,
                       reason="extra_hook_gate_failed"),
            ],
        },
        head_budgets=[
            {"rule_id": "head.rescue.solid_interior", "budget_per_page": 100,
             "budget_source": "observed_max(unit-test)", "enforced": False},
            {"rule_id": "head.override.offstaff_tolerance", "budget_per_page": 10,
             "budget_source": "observed_max(unit-test)", "enforced": False},
        ],
        rest_budgets=[
            {"rule_id": "rest.template.extra_hook_gate", "budget_per_page": 10,
             "budget_source": "observed_max(unit-test)", "enforced": False},
            {"rule_id": "rest.override.tab_unavailable", "budget_per_page": 1,
             "budget_source": "observed_max(unit-test)", "enforced": False},
        ],
        pages={1: 0, 2: 0, 5: 1},
    )


def test_trace_loader_backfills_page_and_aggregates_by_rule_and_page(tmp_path: Path) -> None:
    dump = _sample_trace_dump(tmp_path)
    loaded = measure_trace.load_trace_files(dump)
    assert loaded["present"] is True
    assert loaded["schema_versions"] == {"head": 1, "rest": 1}
    assert loaded["cell_pages"] == {1: 0, 2: 0, 5: 1}
    assert [entry["page"] for entry in loaded["entries"]] == [-1] * 7  # trace 原值

    stats = measure_trace.load_trace_stats(dump, page_count=2)
    assert stats["status"] == "available"
    assert stats["attempts"] == 7 and stats["hits"] == 4
    assert abs(stats["hit_rate"] - 4 / 7) < 1e-9
    # B6-2：全部观测规则有 rule_budgets → declared；聚合预算=Σper-rule，enforced=false。
    assert stats["budget_status"] == "declared"
    assert stats["budget_per_page"] == 121 and stats["budget_total"] == 242
    assert abs(stats["budget_utilization"] - 7 / 242) < 1e-12
    assert stats["budget_enforced"] is False
    assert stats["budget_source"].startswith("observed_max")
    assert stats["budget_exceeded_pages"] == []
    assert len(stats["rule_budgets"]) == 4
    assert stats["pages"] == 2 and stats["pages_source"] == "report.pages"
    assert stats["trace_entries"] == 7 and stats["rescue_entries"] == 7

    rules = {(item["scope"], item["rule_id"], item["target"]): item
             for item in stats["by_rule"]}
    assert set(rules) == {
        ("head", "head.rescue.solid_interior", "notehead.filled"),
        ("head", "head.override.offstaff_tolerance", "notehead.filled"),
        ("rest", "rest.template.extra_hook_gate", "rest.multi_hook"),
        ("rest", "rest.override.tab_unavailable", "rest.glyph"),
    }
    interior = rules[("head", "head.rescue.solid_interior", "notehead.filled")]
    assert interior["attempts"] == 3 and interior["hits"] == 2
    assert abs(interior["hit_rate"] - 2 / 3) < 1e-9
    assert interior["attempt_cells"] == [1, 5] and interior["hit_cells"] == [1, 5]
    assert interior["negative_cells"] == []
    assert interior["attempt_pages"] == [0, 1] and interior["hit_pages"] == [0, 1]
    assert interior["score_min"] == 0.5 and interior["score_max"] == 0.91
    assert interior["budget_per_page"] == 100
    assert interior["budget_source"] == "observed_max(unit-test)"
    assert interior["enforced"] is False
    assert interior["budget_status"] == "declared"
    assert interior["observed_max_attempts_per_page"] == 2
    assert interior["budget_exceeded"] is False
    assert [item["rule_id"] for item in stats["by_rule"]] == sorted(
        item["rule_id"] for item in stats["by_rule"])

    assert stats["by_scope"]["head"] == {"attempts": 4, "hits": 3, "hit_rate": 0.75}
    assert stats["by_scope"]["rest"] == {"attempts": 3, "hits": 1, "hit_rate": 1 / 3}

    by_page = {item["page"]: item for item in stats["by_page"]}
    assert set(by_page) == {0, 1}
    assert by_page[0]["attempts"] == 6 and by_page[0]["hits"] == 3
    assert by_page[0]["rules"]["head.rescue.solid_interior"] == {
        "attempts": 2, "hits": 1, "hit_rate": 0.5}
    assert by_page[0]["rules"]["rest.template.extra_hook_gate"] == {
        "attempts": 2, "hits": 1, "hit_rate": 0.5}
    assert by_page[1]["attempts"] == 1 and by_page[1]["hits"] == 1
    assert set(by_page[1]["rules"]) == {"head.rescue.solid_interior"}

    # 两跑读取稳定：相同文件 → 相同统计。
    again = measure_trace.load_trace_stats(dump, page_count=2)
    assert again == stats


def test_trace_unknown_page_separate_and_skeleton_page_count(tmp_path: Path) -> None:
    dump = _write_trace_dump(
        tmp_path,
        head={7: [_trace("head.rescue.solid_interior", cell=7, score=0.7, passed=True,
                         accepted=True, box=[0, 0, 10, 10])]},
        rest={},
        pages={1: 0, 2: 1},
    )
    stats = measure_trace.load_trace_stats(dump)
    assert stats["status"] == "available"
    assert stats["pages"] == 2 and stats["pages_source"] == "skeleton.measures[].page"
    by_page = {item["page"]: item for item in stats["by_page"]}
    assert set(by_page) == {-1, 0, 1}
    assert by_page[-1]["attempts"] == 1 and by_page[-1]["hits"] == 1
    assert by_page[0]["attempts"] == 0 and by_page[0]["hit_rate"] is None
    assert by_page[1]["attempts"] == 0 and by_page[1]["hit_rate"] is None
    assert stats["by_rule"][0]["attempt_pages"] == [-1]
    assert stats["budget_status"] == "not_declared"
    assert stats["budget_per_page"] is None and stats["budget_total"] is None


def test_trace_old_dump_without_trace_is_explicit_na(tmp_path: Path) -> None:
    dump = tmp_path / "dump"
    (dump / "measure").mkdir(parents=True)
    loaded = measure_trace.load_trace_files(dump)
    assert loaded["present"] is False and loaded["entries"] == []
    stats = measure_trace.load_trace_stats(dump)
    assert stats["status"] == "N/A" and "decision_trace" in stats["reason"]
    assert measure_trace.rescue_stats_for_unit({"out_dir": str(tmp_path)}, tmp_path) is None


def test_trace_partial_budget_declaration_is_not_declared(tmp_path: Path) -> None:
    dump = _write_trace_dump(
        tmp_path,
        head={1: [_trace("head.rescue.solid_interior", cell=1, passed=True, accepted=True),
                  _trace("head.override.offstaff_tolerance", cell=1, passed=True,
                         accepted=True)]},
        rest={},
        pages={1: 0},
        head_budgets=[{"rule_id": "head.rescue.solid_interior", "budget_per_page": 5,
                       "budget_source": "observed_max(unit-test)", "enforced": False}],
    )
    stats = measure_trace.load_trace_stats(dump)
    assert stats["budget_status"] == "partial"
    assert stats["budget_per_page"] is None and stats["budget_total"] is None
    assert stats["budget_utilization"] is None
    assert stats["budget_undeclared_rules"] == ["head.override.offstaff_tolerance"]


def _report(units: list[dict[str, Any]]) -> dict[str, Any]:
    return {
        "schema_version": 1, "generated_at": "2026-12-16T00:00:00", "mode": "measure",
        "until": "measure", "exe": {}, "out_root": "out", "review_root": "assessment/review",
        "notes": "", "notes_detail": [], "units": units,
        "summary": {"units": len(units), "pass": len(units), "fail": 0, "pending": 0,
                    "error": 0},
        "exit_code": 0,
    }


def _unit(unit_id: str, out_dir: str) -> dict[str, Any]:
    return {
        "id": unit_id, "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "exit_code": 0, "out_dir": out_dir, "pages": 2,
        "measure": {"metrics": {}},
    }


def test_report_c6_reads_rescue_from_trace_files_and_keeps_n_plus_na(tmp_path: Path) -> None:
    # trace 放在 unit.out_dir/dump 下（相对 report root）；结构字段缺省。
    _sample_trace_dump(tmp_path / "out" / "P" / "u")
    (tmp_path / "out" / "P" / "old").mkdir(parents=True)
    report = _report([_unit("u", "out/P/u"), _unit("old", "out/P/old")])
    contract = report_c6.derive_c6(report, root=tmp_path)

    entry = contract["units"]["P/u"]
    rescue = entry["rescue"]
    assert rescue["status"] == "available"
    assert rescue["attempts"] == 7 and rescue["hits"] == 4
    assert abs(rescue["hit_rate"] - 4 / 7) < 1e-9
    assert rescue["budget_status"] == "declared"
    assert rescue["budget_per_page"] == 121 and rescue["budget_total"] == 242
    assert abs(rescue["budget_utilization"] - 7 / 242) < 1e-12
    assert rescue["budget_enforced"] is False
    assert rescue["budget_source"] == "observed_max(unit-test)"
    assert rescue["budget_exceeded_pages"] == []
    assert len(rescue["rule_budgets"]) == 4
    assert rescue["pages"] == 2
    assert len(rescue["by_rule"]) == 4 and len(rescue["by_page"]) == 2
    assert rescue["trace_schema_versions"] == {"head": 1, "rest": 1}
    assert "decision_trace" in rescue["source"]

    old = contract["units"]["P/old"]["rescue"]
    assert old["status"] == "N/A" and "decision_trace" in old["reason"]

    summary = contract["summary"]["rescue"]
    assert summary["status"] == "available"
    assert summary["attempts"] == 7 and summary["hits"] == 4
    assert summary["budget_status"] == "declared"
    assert summary["budget_total"] == 242
    assert summary["budget_enforced"] is False
    merged = {item["rule_id"]: item for item in summary["by_rule"]}
    assert merged["head.rescue.solid_interior"]["attempts"] == 3
    assert merged["head.rescue.solid_interior"]["hits"] == 2
    assert abs(merged["head.rescue.solid_interior"]["hit_rate"] - 2 / 3) < 1e-9
    assert merged["head.rescue.solid_interior"]["budget_per_page"] == 100
    assert merged["head.rescue.solid_interior"]["enforced"] is False

    # calibration 无逐候选正确性标签 → 保持 N/A + reason。
    assert entry["calibration"]["status"] == "N/A"
    assert "decision_trace" in entry["calibration"]["reason"]

    text = report_mod.render_markdown(report)
    assert "### rescue / override 规则命中" in text
    assert "`head.rescue.solid_interior`" in text
    assert "budget_status=declared" in text
    assert "enforced=false" in text
    assert "observed_max" in text


def test_report_c6_structured_rescue_preferred_over_trace(tmp_path: Path) -> None:
    _sample_trace_dump(tmp_path / "out" / "P" / "u")
    unit = _unit("u", "out/P/u")
    unit["rescue"] = {"attempts": 10, "hits": 7, "budget_per_page": 4, "pages": 3}
    contract = report_c6.derive_c6(_report([unit]), root=tmp_path)
    rescue = contract["units"]["P/u"]["rescue"]
    assert rescue["status"] == "available"
    assert rescue["attempts"] == 10 and rescue["hits"] == 7
    assert rescue["budget_total"] == 12 and rescue["budget_utilization"] == 10 / 12
    assert rescue["budget_status"] == "declared" and rescue["budget_enforced"] is False
    assert rescue["source"] == "unit.rescue（结构化字段）"


def test_harness_audit_attaches_rescue_trace_and_na_for_old_dumps(tmp_path: Path) -> None:
    dump = tmp_path / "dump"
    _write_json(dump / "measure" / "audit.json", {
        "schema_version": 1, "layer": "measure",
        "cells": [{"index": 1, "uncovered_ink_ratio": 0.05, "warnings": []}],
        "summary": {"cells": 1, "warning_total": 0, "unexplained_ink_rate": 0.05,
                    "explained_coverage": 0.95},
    })
    _write_trace_dump(
        tmp_path,
        head={1: [_trace("head.rescue.solid_interior", cell=1, score=0.7, passed=True,
                         accepted=True)]},
        rest={},
        pages={1: 0},
    )
    truth = {"unit": "kletka", "domain": "P_scan", "sampled_cells": [], "annotations": []}
    result = eval_harness.evaluate_audit(dump, truth)
    assert result["skipped"] is True and result["reason"] == "audit_candidates_removed"
    assert result["rescue"]["status"] == "available"
    assert result["rescue"]["attempts"] == 1 and result["rescue"]["hits"] == 1
    assert result["rescue"]["pages"] == 1

    old_dump = tmp_path / "old_dump"
    _write_json(old_dump / "measure" / "audit.json", {
        "schema_version": 1, "layer": "measure", "cells": [],
        "summary": {"cells": 0, "warning_total": 0, "unexplained_ink_rate": 0.0,
                    "explained_coverage": 1.0},
    })
    old = eval_harness.evaluate_audit(old_dump, truth)
    assert old["rescue"]["status"] == "N/A"
    assert "decision_trace" in old["rescue"]["reason"]


def test_evaluate_measure_includes_rescue_stats(tmp_path: Path) -> None:
    from conftest import actual_measures, evaluate, expected_two_cells

    root = tmp_path / "unit"
    evaluation = evaluate(root, actual_measures(), expected_two_cells())
    assert evaluation["rescue"]["status"] == "N/A"  # 旧 dump 无 trace
    _write_trace_dump(
        root,
        head={1: [_trace("head.rescue.solid_interior", cell=1, score=0.7, threshold=0.68,
                         passed=True, accepted=True)]},
        rest={},
        pages={1: 0, 2: 0},
    )
    evaluation = evaluate(root, actual_measures(), expected_two_cells())
    assert evaluation["rescue"]["status"] == "available"
    assert evaluation["rescue"]["attempts"] == 1
    assert evaluation["rescue"]["hits"] == 1
    assert evaluation["rescue"]["pages"] == 1
