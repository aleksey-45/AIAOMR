"""C6：报告指标契约（note F1/结构门/Abstain/lossy/strict/checks/warnings/校准/分报/兼容）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import pytest
from aiaomr_assess.report import report as report_mod
from aiaomr_assess.report import report_c6, report_io
from conftest import report_envelope, write_json


@pytest.fixture(autouse=True)
def _isolate_report_root(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    """render_markdown/write_report 默认按仓库根回填 artifact；测试隔离到 tmp。"""
    monkeypatch.setattr(report_c6, "DEFAULT_ROOT", tmp_path)


def _night_dancer_unit(dropped: int = 6) -> dict[str, Any]:
    measures = [9, 35, 72, 74, 78, 80][:dropped]
    reasons = [{"code": "tie_dropped",
                "message": f"measure {measure}: 1 个 tie 的前一音已被降为普通音"}
               for measure in measures]
    return {
        "id": "night_dancer", "class": "P", "status": "pass", "mode": "staff",
        "dev_only": False, "exit_code": 0, "final_gp": "review/P/night_dancer.gp",
        "review_dir": "assessment/review/P/night_dancer", "pages": 4,
        "truth": {"type": "staff_symbols",
                  "path": "assessment/P/bass/night_dancer/truth/staff_symbols_truth.json"},
        "measure": {
            "expected_ties": 6, "actual_ties": 6,
            "truth": {"truth_measures": 102, "tie_in_total": 6, "scope_kind": "full",
                      "scope_display_cells": 81, "scope_measure_sum": 102,
                      "scope_printed_from": 1, "scope_printed_to": 102},
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                "actual": 346, "expected": 346},
                "abstain_rate": {"status": "record", "gate": False, "value": 0.0,
                                 "actual": 0, "expected": 81},
                "audit_warnings": {"status": "record", "gate": False, "actual": 81},
            },
            "rests": {
                "dump_present": True, "gated": True, "variant": "with_templates",
                "expected_rest_cells": 58, "expected_rest_glyphs": 114,
                "actual_rest_glyphs": 114, "cell_exact_ok": 58, "cell_exact_total": 58,
                "fabrication": 0, "whole_half_confusion": 0, "tab_clear_violations": 0,
            },
        },
        "write": {
            "bytes": 6755, "measures": 102, "incomplete_beats": 0,
            "lossy": bool(dropped), "lossy_reasons": reasons, "strict": False,
        },
        "events": [
            {"event": "purify.done", "data": {"pages": 4, "warnings": 4}},
            {"event": "skeleton.done", "data": {"cells": 81, "expanded_measures": 102,
                                                "printed_read": 81, "warnings": 24}},
            {"event": "write.done", "data": {"warnings": ["w1", "w2", "w3"]}},
        ],
    }


def test_night_dancer_tie_retention_regression_6_of_6(tmp_path: Path) -> None:
    report = report_envelope([_night_dancer_unit(0)])
    contract = report_c6.derive_c6(report, root=tmp_path)
    tie = contract["units"]["P/night_dancer"]["structure"]["tie"]
    assert tie["expected"] == 6 and tie["retained"] == 6 and tie["dropped"] == 0
    assert tie["retention"] == 1.0 and tie["status"] == "pass"
    entry = contract["units"]["P/night_dancer"]
    assert entry["lossy"]["value"] is False
    assert entry["strict"]["status"] == "pass" and entry["strict"]["inferred"] is True
    text = report_mod.render_markdown(report)
    row = next(line for line in text.splitlines() if line.startswith("| `P/night_dancer` |"))
    assert "6/6 (100.0%)" in row
    assert contract["summary"]["tie"]["retention"] == 1.0


def test_formal_gate_lossy_strict_same_frame(tmp_path: Path) -> None:
    unit = {
        "id": "kletka", "class": "P", "status": "pass", "gate_status": "fail",
        "formal": True, "mode": "measure", "dev_only": False, "exit_code": 0,
        "final_gp": "x.gp", "review_dir": "assessment/review/P/kletka", "pages": 3,
        "measure": {"metrics": {
            "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                            "actual": 479, "expected": 479},
            "abstain_rate": {"status": "record", "gate": False, "value": 0.0,
                             "actual": 0, "expected": 65},
        }},
        "write": {"measures": 65, "incomplete_beats": 0, "lossy": True,
                  "lossy_reasons": [{"code": "repeat_count_defaulted", "message": "x"},
                                    {"code": "duration_overflow", "message": "y"}],
                  "strict": False},
        "warnings": ["formal: 已降级"],
        "events": [{"event": "write.done", "data": {"warnings": []}}],
    }
    report = report_envelope(
        [unit], formal=True,
        gate_summary={"units": 1, "pass": 0, "fail": 1, "pending": 0, "error": 0},
        degraded=[{"unit": "P/kletka", "gate_status": "fail", "formal_status": "pass",
                   "degraded": ["measure:status=fail"]}],
    )
    report["summary"] = {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0}
    contract = report_c6.derive_c6(report, root=tmp_path)
    entry = contract["units"]["P/kletka"]
    assert entry["gate"] == "fail" and entry["formal_status"] == "pass"
    assert contract["verdict"]["formal_summary"]["pass"] == 1
    assert contract["verdict"]["gate_summary"]["fail"] == 1
    assert contract["verdict"]["degraded_units"] == ["P/kletka"]
    assert contract["summary"]["lossy"]["rate"] == 1.0
    assert contract["summary"]["strict"]["rate"] == 0.0
    assert contract["summary"]["structure"]["durations"]["incomplete_beats"] == 0
    text = report_mod.render_markdown(report)
    row = next(line for line in text.splitlines() if line.startswith("| `P/kletka` |"))
    assert "| fail | pass | yes | fail* |" in row
    assert "口径分列：formal（交付）pass=1" in text
    assert "gate（降级前）pass=0" in text
    assert "gate truth_pass=0/1 dev_smoke_pass=0/0" in text
    assert "degraded=P/kletka" in text
    # C5 的 failures 字段/notes 仍由原 report 提供，C6 不改写 verdict
    assert report["summary"]["pass"] == 1 and report["gate_summary"]["fail"] == 1


def test_strict_inferred_marked_with_star_but_json_keeps_inferred(tmp_path: Path) -> None:
    """strict 表格：推断用 pass*/fail*，实际 --strict 运行不加星；JSON 保留 status+inferred。"""
    inferred_pass = dict(_rich_units()[0])
    inferred_pass["id"] = "inferred_pass"
    actual_pass = dict(inferred_pass)
    actual_pass["id"] = "actual_pass"
    actual_pass["write"] = {**inferred_pass["write"], "strict": True}
    inferred_fail = dict(inferred_pass)
    inferred_fail["id"] = "inferred_fail"
    inferred_fail["write"] = {**inferred_pass["write"], "lossy": True,
                              "lossy_reasons": [{"code": "tie_dropped", "message": "m1: 1"}]}
    report = report_envelope([inferred_pass, actual_pass, inferred_fail])
    contract = report_c6.derive_c6(report, root=tmp_path)
    assert contract["units"]["P/inferred_pass"]["strict"]["status"] == "pass"
    assert contract["units"]["P/inferred_pass"]["strict"]["inferred"] is True
    assert contract["units"]["P/actual_pass"]["strict"]["status"] == "pass"
    assert contract["units"]["P/actual_pass"]["strict"]["inferred"] is False
    assert contract["units"]["P/inferred_fail"]["strict"]["status"] == "fail"
    assert contract["units"]["P/inferred_fail"]["strict"]["inferred"] is True
    assert contract["summary"]["strict"]["inferred_units"] == 2
    text = report_mod.render_markdown(report)

    def overview_row(name: str) -> str:
        return next(line for line in text.splitlines()
                    if line.startswith(f"| `P/{name}` | dev | scan | P_scan |"))

    assert "| pass* |" in overview_row("inferred_pass")
    assert "| pass |" in overview_row("actual_pass")
    assert "| fail* |" in overview_row("inferred_fail")
    assert "strict 可过=2/3（inferred=2/3；* 为反事实推断，非实际 --strict）" in text
    assert "> strict 列：`pass*`/`fail*`" in text
    assert "*; inferred=2" in next(line for line in text.splitlines()
                                  if line.startswith("| all | 3 |"))


def _rich_units() -> list[dict[str, Any]]:
    kletka = {
        "id": "kletka", "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp": "x.gp",
        "review_dir": "assessment/review/P/kletka", "pages": 2,
        "source": {"kind": "scan"},
        "measure": {
            "expected_ties": 2, "actual_ties": 2,
            "truth": {"truth_measures": 65, "tie_in_total": 2, "scope_kind": "full",
                      "scope_display_cells": 65, "scope_measure_sum": 65},
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 0.8,
                                "actual": 8, "expected": 10},
                "abstain_rate": {"status": "record", "gate": False, "value": 0.1,
                                 "actual": 1, "expected": 10},
                "audit_warnings": {"status": "record", "gate": False, "actual": 3},
            },
        },
        "write": {"measures": 65, "incomplete_beats": 0, "lossy": False,
                  "lossy_reasons": [], "strict": False},
        "warnings": ["report warning"],
        "checks": {"attempts": 10, "hits": 7, "budget_per_page": 4, "pages": 3},
        "calibration": {"samples": [
            {"score": 0.95, "correct": True}, {"score": 0.85, "correct": True},
            {"score": 0.15, "correct": False}, {"score": 0.05, "correct": False},
        ]},
        "events": [
            {"event": "purify.done", "data": {"pages": 2, "warnings": 1}},
            {"event": "skeleton.done", "data": {"warnings": 2}},
            {"event": "write.done", "data": {"warnings": ["a", "b"]}},
        ],
    }
    holdout = {
        "id": "da_shi_sui_xiong_kou", "class": "V", "status": "pass",
        "mode": "measure", "dev_only": True, "exit_code": 0,
        "review_dir": "assessment/review/V/da_shi_sui_xiong_kou",
        "source": {"kind": "video_screenshot"},
        "checks": {"page_semantics_mode": "video_row", "page_count": 5},
        "smoke": {"cells": 100, "abstained": 2,
                  "audit": {"present": True, "warnings": 6}},
        "warnings": ["dev-only"],
    }
    hanabi = {
        "id": "hanabi", "class": "V", "status": "fail", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp": "y.gp",
        "source": {"kind": "video_screenshot"},
        "review_dir": "assessment/review/V/hanabi", "pages": 3,
        "checks": {"page_semantics_mode": "ordered_scroll"},
        "measure": {
            "expected_ties": 0, "actual_ties": 0,
            "truth": {"truth_measures": 107, "tie_in_total": 0, "scope_kind": "full"},
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 0.6,
                                "actual": 6, "expected": 10},
                "abstain_rate": {"status": "record", "gate": False, "value": 0.0,
                                 "actual": 0, "expected": 69},
            },
        },
        "write": {"measures": 107, "incomplete_beats": 0, "lossy": True,
                  "lossy_reasons": [{"code": "duration_overflow", "message": "x"}],
                  "strict": False},
        "events": [{"event": "write.done", "data": {"warnings": []}}],
    }
    return [kletka, holdout, hanabi]


def test_groups_by_source_domain_split_and_unit(tmp_path: Path) -> None:
    report = report_envelope(_rich_units())
    contract = report_c6.derive_c6(report, root=tmp_path)
    assert contract["units"]["P/kletka"]["split"] == "dev"
    assert contract["units"]["P/kletka"]["domain"] == "P_scan"
    assert contract["units"]["V/da_shi_sui_xiong_kou"]["split"] == "holdout"
    assert contract["units"]["V/da_shi_sui_xiong_kou"]["domain"] == "V_row"
    assert contract["units"]["V/hanabi"]["split"] == "dev"
    assert contract["units"]["V/hanabi"]["domain"] == "V_video"
    groups = contract["groups"]
    for key in ("source:scan", "source:video_screenshot", "domain:P_scan", "domain:V_row",
                "domain:V_video", "split:dev", "split:holdout", "class:P", "class:V",
                "dev_only:true", "dev_only:false"):
        assert key in groups, key
    assert groups["split:dev"]["units"] == 2
    assert groups["split:holdout"]["units"] == 1
    assert groups["domain:V_row"]["units"] == 1
    assert groups["source:video_screenshot"]["units"] == 2
    assert groups["dev_only:true"]["units"] == 1
    assert groups["dev_only:false"]["units"] == 2
    assert contract["units"]["V/da_shi_sui_xiong_kou"]["dev_only"] is True
    assert contract["units"]["P/kletka"]["dev_only"] is False
    # note F1：宏平均只算可得单元；dev-only/holdout 无 truth → N/A 计数
    assert abs(groups["split:dev"]["note_f1"]["value"] - 0.7) < 1e-9
    assert groups["split:dev"]["note_f1"]["units_available"] == 2
    assert groups["split:holdout"]["note_f1"]["units_available"] == 0
    assert groups["split:holdout"]["note_f1"]["units_na"] == 1
    assert contract["summary"]["note_f1"]["units_available"] == 2
    assert contract["summary"]["note_f1"]["units_na"] == 1
    # 分组 lossy/strict 率
    assert groups["split:dev"]["lossy"]["lossy_units"] == 1
    assert groups["split:dev"]["lossy"]["evaluated_units"] == 2
    assert groups["split:dev"]["lossy"]["rate"] == 0.5
    assert groups["split:dev"]["strict"]["passed_units"] == 1
    assert groups["split:dev"]["strict"]["evaluated_units"] == 2
    assert groups["split:dev"]["strict"]["rate"] == 0.5
    assert groups["split:holdout"]["lossy"]["rate"] is None
    assert groups["split:holdout"]["strict"]["rate"] is None
    # dev-only 不冒充 note F1 / lossy / strict
    holdout_entry = contract["units"]["V/da_shi_sui_xiong_kou"]
    assert holdout_entry["note_f1"]["status"] == "N/A"
    assert "dev-only" in holdout_entry["note_f1"]["reason"]
    assert holdout_entry["lossy"]["status"] == "N/A"
    assert holdout_entry["strict"]["status"] == "N/A"
    assert holdout_entry["abstain"]["rate"] == 0.02
    # 同框总览含分组/单元行与 gate/formal/lossy/strict 列
    text = report_mod.render_markdown(report)
    assert "### 分组（来源 / 域 / 单元 / dev / holdout）" in text
    assert "| split:holdout | 1 |" in text
    assert "| source:video_screenshot | 2 |" in text
    assert "| domain:V_video | 1 |" in text
    assert "| dev_only:true | 1 |" in text
    assert "| dev_only:false | 2 |" in text


def test_checks_warnings_calibration_lossy_strict_fields(tmp_path: Path) -> None:
    report = report_envelope(_rich_units())
    contract = report_c6.derive_c6(report, root=tmp_path)
    kletka = contract["units"]["P/kletka"]
    checks = kletka["checks"]
    assert checks["status"] == "available"
    assert checks["hits"] == 7 and checks["attempts"] == 10
    assert checks["hit_rate"] == 0.7
    assert checks["budget_total"] == 12 and checks["budget_utilization"] == 10 / 12
    warnings = kletka["warnings_per_page"]
    assert warnings["status"] == "available"
    assert warnings["sources"] == {"report": 1, "purify": 1, "skeleton": 2, "write": 2,
                                   "audit": 3}
    assert warnings["total"] == 9 and warnings["pages"] == 2
    assert warnings["value"] == 4.5
    calibration = kletka["calibration"]
    assert calibration["status"] == "available"
    assert calibration["samples"] == 4 and calibration["invalid_samples"] == 0
    assert abs(calibration["ece"] - 0.1) < 1e-9
    by_range = {(b["lo"], b["hi"]): b for b in calibration["bins"]}
    assert by_range[(0.0, 0.1)]["count"] == 1
    assert by_range[(0.0, 0.1)]["accuracy"] == 0.0
    assert by_range[(0.1, 0.2)]["count"] == 1
    assert by_range[(0.1, 0.2)]["accuracy"] == 0.0
    assert by_range[(0.8, 0.9)]["count"] == 1
    assert abs(by_range[(0.8, 0.9)]["gap"] - 0.15) < 1e-9
    assert by_range[(0.9, 1.0)]["count"] == 1
    assert abs(by_range[(0.9, 1.0)]["gap"] - 0.05) < 1e-9
    # 分组 checks / calibration / warnings 复算
    summary = contract["summary"]
    assert summary["checks"]["hits"] == 7 and summary["checks"]["attempts"] == 10
    assert summary["checks"]["budget_total"] == 12
    assert abs(summary["calibration"]["ece"] - 0.1) < 1e-9
    assert summary["warnings_per_page"]["warnings"] == 16
    assert summary["warnings_per_page"]["pages"] == 10
    assert summary["warnings_per_page"]["per_page"] == 1.6
    # hanabi: durations lossy code 计数、strict 失败、lossy reason_counts
    hanabi = contract["units"]["V/hanabi"]
    assert hanabi["lossy"]["reason_counts"] == {"duration_overflow": 1}
    assert hanabi["strict"]["status"] == "fail"
    assert hanabi["structure"]["durations"]["status"] == "fail"
    assert hanabi["structure"]["durations"]["lossy_code_counts"] == {"duration_overflow": 1}
    # 缺失 calibration/checks 的单元显式 N/A + reason
    holdout = contract["units"]["V/da_shi_sui_xiong_kou"]
    assert holdout["checks"]["status"] == "N/A" and holdout["checks"]["reason"]
    assert holdout["calibration"]["status"] == "N/A" and holdout["calibration"]["reason"]
    text = report_mod.render_markdown(report)
    assert "N/A" in text and "ECE=0.100" in text


def test_structure_from_skeleton_and_expected_artifacts(tmp_path: Path) -> None:
    expected = {
        "schema_version": 2, "layer": "measure", "truth_scope": {"kind": "full"},
        "cells": [
            {"index": 1, "printed": 1, "multi_rest_count": 1,
             "time_signature": {"beats": 4, "beat_type": 4}},
            {"index": 2, "printed": 2, "multi_rest_count": 2,
             "time_signature": {"beats": 6, "beat_type": 8}},
            {"index": 3, "printed": 3, "multi_rest_count": 1,
             "time_signature": {"beats": 6, "beat_type": 8}},
        ],
    }
    skeleton = {
        "schema_version": 1, "layer": "skeleton",
        "measures": [
            {"index": 1, "printed": 1, "multi_rest_count": 1,
             "time": {"beats": 4, "beat_type": 4, "source": "header"}},
            {"index": 2, "printed": 0, "multi_rest_count": 1,
             "time": {"beats": 6, "beat_type": 8, "source": "header"}},
            {"index": 3, "printed": 3, "multi_rest_count": 1,
             "time": {"beats": 6, "beat_type": 8, "source": "inherit"}},
        ],
    }
    write_json(tmp_path / "assessment/review/P/demo/json/skeleton.json", skeleton)
    write_json(tmp_path / "assessment/P/bass/demo/expected/measure.json", expected)
    unit = {
        "id": "demo", "class": "P", "status": "fail", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp": "x.gp",
        "review_dir": "assessment/review/P/demo", "pages": 1,
        "source": {"kind": "scan"},
        "measure": {
            "expected_ties": 3, "actual_ties": 2,
            "expected_path": "assessment/P/bass/demo/expected/measure.json",
            "truth": {"truth_measures": 4, "tie_in_total": 3, "scope_kind": "full",
                      "scope_measure_sum": 4, "scope_display_cells": 3},
            "metrics": {"tab_note_f1": {"status": "pass", "gate": True, "value": 0.5,
                                        "actual": 1, "expected": 2}},
        },
        "write": {"measures": 4, "incomplete_beats": 0, "lossy": True,
                  "lossy_reasons": [
                      {"code": "tie_dropped",
                       "message": "measure 9: 2 个 tie 的前一音已被降为普通音"},
                      {"code": "tie_dropped",
                       "message": "measure 10: 1 个 tie 的前一音已被降为普通音"},
                  ], "strict": False},
    }
    contract = report_c6.derive_c6(report_envelope([unit]), root=tmp_path)
    structure = contract["units"]["P/demo"]["structure"]
    tie = structure["tie"]
    assert tie["dropped"] == 3 and tie["retained"] == 0 and tie["retention"] == 0.0
    assert tie["expected"] == 3 and tie["actual"] == 2 and tie["tie_in_truth"] == 3
    count = structure["measure_count"]
    assert count["actual"] == 3 and count["expected"] == 4 and count["status"] == "fail"
    assert count["actual_cells"] == 3 and count["expected_cells"] == 3
    printed = structure["printed_chain"]
    assert (printed["matched"], printed["total"]) == (2, 3)
    assert printed["status"] == "fail"
    assert printed["mismatches"] == [{"cell": 2, "actual": 0, "expected": 2}]
    time_sig = structure["time_signature"]
    assert (time_sig["matched"], time_sig["total"]) == (3, 3)
    assert time_sig["status"] == "pass"
    assert time_sig["expected_changes"] == 2 and time_sig["actual_changes"] == 2
    assert time_sig["inherited_cells"] == 1 and time_sig["header_cells"] == 2
    multi = structure["multirest"]
    assert (multi["matched"], multi["total"]) == (2, 3)
    assert multi["status"] == "fail"
    assert multi["expected_expanded"] == 4 and multi["actual_expanded"] == 3
    assert structure["durations"]["measures_written"] == 4
    assert structure["durations"]["measures_expected"] == 4
    assert structure["durations"]["measures_match"] is True
    assert structure["durations"]["status"] == "pass"


def test_missing_data_is_explicit_na_not_fake_zero(tmp_path: Path) -> None:
    unit = {
        "id": "empty", "class": "P", "status": "error", "mode": "error",
        "dev_only": False, "error": "boom", "review_dir": "assessment/review/P/empty",
        "calibration": {"samples": [
            {"score": 1.4, "correct": True}, {"score": "bad", "correct": True}]},
    }
    report = report_envelope([unit])
    report["summary"] = {"units": 1, "pass": 0, "fail": 0, "pending": 0, "error": 1}
    contract = report_c6.derive_c6(report, root=tmp_path)
    entry = contract["units"]["P/empty"]
    for name in ("note_f1", "abstain", "lossy", "strict", "checks", "calibration",
                 "warnings_per_page"):
        assert entry[name]["status"] == "N/A", name
        assert entry[name].get("reason"), name
    assert entry["calibration"]["invalid_samples"] == 2
    assert entry["structure"]["tie"]["status"] == "N/A"
    assert entry["structure"]["time_signature"]["status"] == "N/A"
    assert entry["structure"]["measure_count"]["status"] == "N/A"
    assert entry["structure"]["printed_chain"]["status"] == "N/A"
    assert entry["structure"]["multirest"]["status"] == "N/A"
    assert entry["structure"]["rests"]["status"] == "N/A"
    assert entry["structure"]["durations"]["status"] == "N/A"
    summary = contract["summary"]
    assert summary["note_f1"]["value"] is None
    assert summary["note_f1"]["units_available"] == 0
    assert summary["abstain"]["rate"] is None
    assert summary["lossy"]["rate"] is None
    assert summary["strict"]["rate"] is None
    assert summary["tie"]["retention"] is None
    assert summary["warnings_per_page"]["per_page"] is None
    assert summary["checks"]["status"] == "N/A"
    assert summary["calibration"]["status"] == "N/A"
    assert contract["verdict"]["gate_summary"]["error"] == 1
    text = report_mod.render_markdown(report)
    row = next(line for line in text.splitlines() if line.startswith("| `P/empty` |"))
    assert "N/A" in row.replace("`P/empty`", "")


def test_report_io_write_report_adds_contract_without_changing_verdict(tmp_path: Path) -> None:
    unit = _rich_units()[0]
    report = report_envelope([unit])
    report["summary"] = {"units": 1, "pass": 1, "fail": 0, "pending": 0, "error": 0,
                         "dev_only": 0}
    before = json.loads(json.dumps(report))
    path = tmp_path / "report.json"
    report_io.write_report(report, path)
    saved = json.loads(path.read_text(encoding="utf-8"))
    assert saved["summary"] == before["summary"]
    assert saved["units"][0]["status"] == "pass"
    assert saved["schema_version"] == 2
    assert saved["metric_contract"]["units"]["P/kletka"]["note_f1"]["value"] == 0.8
    assert saved["metric_contract"]["verdict"]["formal"] is False
    # 写盘后原 report 被原地迁移（CLI --json stdout 与报告一致）
    assert report["schema_version"] == 2 and "metric_contract" in report


def test_check_ignores_non_trace_unit_checks_and_falls_back(tmp_path: Path) -> None:
    """unit.checks 常是 purify 页门字段；无 attempts/hits 时应落到 measure.checks / trace。"""
    unit = {
        "id": "demo", "class": "P",
        "checks": {"page_gate_ok": True, "recognition_auto_checked": False},
        "measure": {"checks": {"attempts": 4, "hits": 3, "pages": 1}},
    }
    entry = report_c6._check(unit, 1)
    assert entry["status"] == "available"
    assert entry["attempts"] == 4 and entry["hits"] == 3
    assert "measure.checks" in entry["source"]

    trace_dir = tmp_path / "review" / "P" / "demo" / "json"
    write_json(trace_dir / "head_decision_trace.json", {
        "schema_version": 2,
        "rule_budgets": [{"rule_id": "r1", "budget_per_page": 4,
                           "budget_source": "test", "enforced": False}],
        "cells": [{"index": 1, "decision_trace": [
            {"rule_id": "r1", "check_kind": "check", "target": "t",
             "passed": True, "accepted": True, "scope": "head",
             "page": -1, "cell": 1},
            {"rule_id": "r1", "check_kind": "check", "target": "t",
             "passed": False, "accepted": False, "scope": "head",
             "page": -1, "cell": 1},
        ]}],
    })
    unit_trace = {"id": "demo", "class": "P",
                  "checks": {"page_gate_ok": True},
                  "review_dir": "review/P/demo", "measure": {"metrics": {}}}
    derived = report_c6._check(unit_trace, 1, tmp_path)
    assert derived["status"] == "available"
    assert derived["attempts"] == 2 and derived["hits"] == 1
    assert "decision_trace" in derived["source"]


def test_check_zero_attempts_is_na_not_available() -> None:
    unit = {"id": "zero", "class": "P",
            "checks": {"attempts": 0, "hits": 0, "pages": 1}}
    entry = report_c6._check(unit, 1)
    assert entry["status"] == "N/A"
    assert "attempts=0" in entry["reason"]


def test_rest_na_rendering_consistent_between_report_and_c6(tmp_path: Path) -> None:
    unit = {
        "id": "old_man", "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp": "x.gp",
        "review_dir": "review/P/old_man", "pages": 1,
        "measure": {
            "metrics": {
                "tab_note_f1": {"status": "pass", "gate": True, "value": 1.0,
                                "actual": 2, "expected": 2},
                "abstain_rate": {"status": "record", "gate": False, "value": 0.0,
                                 "actual": 0, "expected": 17},
                "rest_glyph_f1": {"status": "N/A", "gate": True, "actual": 0,
                                  "expected": 0, "observed": "N/A"},
                "rest_cell_exact": {"status": "N/A", "gate": True, "actual": 0,
                                    "expected": 0, "observed": "N/A"},
                "rest_coverage": {"status": "N/A", "gate": True, "actual": 0,
                                  "expected": 0, "observed": "N/A"},
                "rest_tab_clear": {"status": "N/A", "gate": True, "actual": 0,
                                   "expected": 1, "observed": "N/A"},
                "rest_fabrication": {"status": "pass", "gate": True, "actual": 0,
                                     "expected": 0, "observed": "pass"},
            },
            "rests": {
                "dump_present": True, "gated": True, "variant": "structure_only",
                "expected_rest_cells": 0, "expected_rest_glyphs": 0,
                "actual_rest_glyphs": 0, "cell_exact_ok": 0, "cell_exact_total": 0,
                "fabrication": 0, "whole_half_confusion": 0,
                "tab_clear_violations": 0,
                "tab_clear": {"columns_checked": 0, "unverified_columns": 0},
            },
        },
        "events": [{"event": "write.done", "data": {"warnings": []}}],
    }
    report = report_envelope([unit])
    text = report_mod.render_markdown(report)
    rest_row = next(line for line in text.splitlines()
                    if line.startswith("| P/old_man | present |"))
    assert "N/A" in rest_row
    assert "1.000 pass" not in rest_row
    contract = report_c6.derive_c6(report, root=tmp_path)
    rests = contract["units"]["P/old_man"]["structure"]["rests"]
    assert rests["status"] == "N/A"
    assert rests["rest_glyph_f1"] is None
    c6_row = next(line for line in text.splitlines()
                  if line.startswith("| `P/old_man` | present | 0/0 | 0 |"))
    assert "0/0 | 0 |" in c6_row and "N/A" in c6_row
