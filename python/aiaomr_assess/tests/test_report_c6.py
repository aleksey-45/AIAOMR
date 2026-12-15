"""C6：报告指标契约（note F1/结构门/Abstain/lossy/strict/rescue/warnings/校准/分报/兼容）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

import pytest
from aiaomr_assess.harness import harness_report
from aiaomr_assess.report import report as report_mod
from aiaomr_assess.report import report_c6, report_io


@pytest.fixture(autouse=True)
def _isolate_report_root(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    """render_markdown/write_report 默认按仓库根回填 artifact；测试隔离到 tmp。"""
    monkeypatch.setattr(report_c6, "DEFAULT_ROOT", tmp_path)


def _write_json(path: Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")


def _night_dancer_unit(dropped: int = 6) -> dict[str, Any]:
    measures = [9, 35, 72, 74, 78, 80][:dropped]
    reasons = [{"code": "tie_dropped",
                "message": f"measure {measure}: 1 个 tie 的前一音已被降为普通音"}
               for measure in measures]
    return {
        "id": "night_dancer", "class": "P", "status": "pass", "mode": "staff",
        "dev_only": False, "exit_code": 0, "final_gp5": "review/P/night_dancer.gp5",
        "review_dir": "assessment/review/P/night_dancer", "pages": 4,
        "truth": {"type": "staff_symbols",
                  "path": "assessment/P/night_dancer/truth/staff_symbols_truth.json"},
        "measure": {
            "expected_ties": 6, "actual_ties": 6,
            "truth": {"gp5_measures": 102, "tie_in_total": 6, "scope_kind": "full",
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


def _report(units: list[dict[str, Any]], **extra: Any) -> dict[str, Any]:
    return {
        "schema_version": 1, "generated_at": "2026-12-15T00:00:00",
        "mode": "measure", "until": "measure", "exe": {}, "out_root": "out",
        "review_root": "assessment/review", "notes": "", "notes_detail": [],
        "units": units,
        "summary": {"units": len(units), "pass": len(units), "fail": 0,
                    "pending": 0, "error": 0},
        "exit_code": 0, **extra,
    }


def test_night_dancer_legacy_tie_retention_exposed_0_of_6(tmp_path: Path) -> None:
    """旧 report 形状（无 C6 字段）：night_dancer 6 条 tie 全丢必须暴露 0/6。"""
    report = _report([_night_dancer_unit(6)])
    contract = report_c6.derive_c6(report, root=tmp_path)
    entry = contract["units"]["P/night_dancer"]
    tie = entry["structure"]["tie"]
    assert tie["expected"] == 6 and tie["retained"] == 0 and tie["dropped"] == 6
    assert tie["retention"] == 0.0 and tie["status"] == "fail"
    assert tie["verdict_gate"] is False
    assert entry["lossy"]["value"] is True and entry["lossy"]["reason_counts"] == {
        "tie_dropped": 6}
    # strict 未启用：lossy=true → 反事实 strict 失败，标记 inferred
    assert entry["strict"]["status"] == "fail" and entry["strict"]["inferred"] is True
    assert contract["summary"]["tie"]["retained"] == 0
    assert contract["summary"]["tie"]["expected"] == 6
    text = report_mod.render_markdown(report)
    row = next(line for line in text.splitlines() if line.startswith("| `P/night_dancer` |"))
    assert "0/6 (0.0%)" in row
    assert "| pass | — | yes | fail | 1.000 |" in row


def test_night_dancer_tie_retention_regression_6_of_6(tmp_path: Path) -> None:
    report = _report([_night_dancer_unit(0)])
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


def test_legacy_report_readable_and_migrated_to_schema_v2(tmp_path: Path) -> None:
    report = _report([_night_dancer_unit(6)])
    # 渲染旧报告不修改输入、不要求新字段存在
    text = report_mod.render_markdown(report)
    assert "## C6 指标总览（gate / formal / lossy / strict 同框）" in text
    assert "0/6 (0.0%)" in text
    assert "metric_contract" not in report and report["schema_version"] == 1
    # 旧报告没有 formal/gate_summary：gate 取 status 汇总
    contract = report_c6.derive_c6(report, root=tmp_path)
    assert contract["verdict"]["formal"] is False
    assert contract["verdict"]["gate_summary"] == {"units": 1, "pass": 1, "fail": 0,
                                                   "pending": 0, "error": 0}
    assert "gate（降级前）pass=1" in text
    path = tmp_path / "report.json"
    report_io.write_report(report, path)
    assert report["schema_version"] == 2
    assert report["metric_contract"]["version"] == 1
    saved = json.loads(path.read_text(encoding="utf-8"))
    assert saved["schema_version"] == 2
    assert saved["metric_contract"]["units"]["P/night_dancer"]["structure"]["tie"]["retention"] == 0
    # 旧字段保留（不丢原 report 数据）
    assert saved["units"][0]["measure"]["expected_ties"] == 6
    assert saved["units"][0]["write"]["lossy_reasons"][0]["code"] == "tie_dropped"
    assert saved["summary"]["pass"] == 1 and saved["notes_detail"] == []
    md_once = path.with_suffix(".md").read_text(encoding="utf-8")
    # 重新写同一份（已迁移）report：md/JSON 稳定，不重复追加/降级 schema
    report_io.write_report(saved, path)
    assert saved["schema_version"] == 2
    assert path.with_suffix(".md").read_text(encoding="utf-8") == md_once
    assert json.loads(path.read_text(encoding="utf-8")) == saved


def test_formal_gate_lossy_strict_same_frame(tmp_path: Path) -> None:
    unit = {
        "id": "kletka", "class": "P", "status": "pass", "gate_status": "fail",
        "formal": True, "mode": "measure", "dev_only": False, "exit_code": 0,
        "final_gp5": "x.gp5", "review_dir": "assessment/review/P/kletka", "pages": 3,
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
    report = _report(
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
    assert "| fail | pass | yes | fail |" in row
    assert "口径分列：formal（交付）pass=1" in text
    assert "gate（降级前）pass=0" in text
    assert "degraded=P/kletka" in text
    # C5 的 failures 字段/notes 仍由原 report 提供，C6 不改写 verdict
    assert report["summary"]["pass"] == 1 and report["gate_summary"]["fail"] == 1


def _rich_units() -> list[dict[str, Any]]:
    kletka = {
        "id": "kletka", "class": "P", "status": "pass", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp5": "x.gp5",
        "review_dir": "assessment/review/P/kletka", "pages": 2,
        "source": {"kind": "scan"},
        "measure": {
            "expected_ties": 2, "actual_ties": 2,
            "truth": {"gp5_measures": 65, "tie_in_total": 2, "scope_kind": "full",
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
        "rescue": {"attempts": 10, "hits": 7, "budget_per_page": 4, "pages": 3},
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
        "dev_only": False, "exit_code": 0, "final_gp5": "y.gp5",
        "source": {"kind": "video_screenshot"},
        "review_dir": "assessment/review/V/hanabi", "pages": 3,
        "checks": {"page_semantics_mode": "ordered_scroll"},
        "measure": {
            "expected_ties": 0, "actual_ties": 0,
            "truth": {"gp5_measures": 107, "tie_in_total": 0, "scope_kind": "full"},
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
    report = _report(_rich_units())
    contract = report_c6.derive_c6(report, root=tmp_path)
    assert contract["units"]["P/kletka"]["split"] == "dev"
    assert contract["units"]["P/kletka"]["domain"] == "P_scan"
    assert contract["units"]["V/da_shi_sui_xiong_kou"]["split"] == "holdout"
    assert contract["units"]["V/da_shi_sui_xiong_kou"]["domain"] == "V_row"
    assert contract["units"]["V/hanabi"]["split"] == "dev"
    assert contract["units"]["V/hanabi"]["domain"] == "V_video"
    groups = contract["groups"]
    for key in ("source:scan", "source:video_screenshot", "domain:P_scan", "domain:V_row",
                "domain:V_video", "split:dev", "split:holdout", "class:P", "class:V"):
        assert key in groups, key
    assert groups["split:dev"]["units"] == 2
    assert groups["split:holdout"]["units"] == 1
    assert groups["domain:V_row"]["units"] == 1
    assert groups["source:video_screenshot"]["units"] == 2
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


def test_rescue_warnings_calibration_lossy_strict_fields(tmp_path: Path) -> None:
    report = _report(_rich_units())
    contract = report_c6.derive_c6(report, root=tmp_path)
    kletka = contract["units"]["P/kletka"]
    rescue = kletka["rescue"]
    assert rescue["status"] == "available"
    assert rescue["hits"] == 7 and rescue["attempts"] == 10
    assert rescue["hit_rate"] == 0.7
    assert rescue["budget_total"] == 12 and rescue["budget_utilization"] == 10 / 12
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
    # 分组 rescue / calibration / warnings 复算
    summary = contract["summary"]
    assert summary["rescue"]["hits"] == 7 and summary["rescue"]["attempts"] == 10
    assert summary["rescue"]["budget_total"] == 12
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
    # 缺失 calibration/rescue 的单元显式 N/A + reason
    holdout = contract["units"]["V/da_shi_sui_xiong_kou"]
    assert holdout["rescue"]["status"] == "N/A" and holdout["rescue"]["reason"]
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
    _write_json(tmp_path / "assessment/review/P/demo/json/skeleton.json", skeleton)
    _write_json(tmp_path / "assessment/P/demo/expected/measure.json", expected)
    unit = {
        "id": "demo", "class": "P", "status": "fail", "mode": "measure",
        "dev_only": False, "exit_code": 0, "final_gp5": "x.gp5",
        "review_dir": "assessment/review/P/demo", "pages": 1,
        "source": {"kind": "scan"},
        "measure": {
            "expected_ties": 3, "actual_ties": 2,
            "expected_path": "assessment/P/demo/expected/measure.json",
            "truth": {"gp5_measures": 4, "tie_in_total": 3, "scope_kind": "full",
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
    contract = report_c6.derive_c6(_report([unit]), root=tmp_path)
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


def test_structure_time_signature_missing_is_na(tmp_path: Path) -> None:
    expected = {
        "truth_scope": {"kind": "full"},
        "cells": [
            {"index": 1, "printed": 1, "multi_rest_count": 1,
             "time_signature": {"beats": 4, "beat_type": 4}},
            {"index": 2, "printed": 2, "multi_rest_count": 1,
             "time_signature": {"beats": 6, "beat_type": 8}},
        ],
    }
    skeleton = {"measures": [
        {"index": 1, "printed": 1, "multi_rest_count": 1},
        {"index": 2, "printed": 2, "multi_rest_count": 1},
    ]}
    _write_json(tmp_path / "assessment/review/V/demo/json/skeleton.json", skeleton)
    _write_json(tmp_path / "assessment/V/demo/expected/measure.json", expected)
    unit = {
        "id": "demo", "class": "V", "status": "pass", "mode": "measure",
        "dev_only": False, "exit_code": 0, "review_dir": "assessment/review/V/demo",
        "pages": 1, "checks": {"page_semantics_mode": "ordered_scroll"},
        "measure": {"expected_path": "assessment/V/demo/expected/measure.json",
                    "metrics": {"tab_note_f1": {"status": "pass", "gate": True,
                                                "value": 1.0, "actual": 2,
                                                "expected": 2}}},
    }
    contract = report_c6.derive_c6(_report([unit]), root=tmp_path)
    structure = contract["units"]["V/demo"]["structure"]
    time_sig = structure["time_signature"]
    assert time_sig["status"] == "N/A"
    assert "无 time" in time_sig["reason"]
    assert time_sig["expected_changes"] == 2 and time_sig["actual_changes"] is None
    assert structure["printed_chain"]["status"] == "pass"
    assert structure["measure_count"]["status"] == "pass"
    assert contract["units"]["V/demo"]["domain"] == "V_video"


def test_structure_staff_truth_fallback_without_measure_expected(tmp_path: Path) -> None:
    staff_truth = {"bars": [
        {"index": 1, "timeSignature": [4, 4], "beats": []},
        {"index": 2, "timeSignature": [6, 8], "beats": []},
        {"index": 3, "timeSignature": [6, 8], "beats": []},
    ]}
    skeleton = {"measures": [
        {"index": 1, "printed": 1, "multi_rest_count": 1,
         "time": {"beats": 4, "beat_type": 4, "source": "header"}},
        {"index": 2, "printed": 0, "multi_rest_count": 1,
         "time": {"beats": 6, "beat_type": 8, "source": "header"}},
        {"index": 3, "printed": 3, "multi_rest_count": 1,
         "time": {"beats": 6, "beat_type": 8, "source": "inherit"}},
    ]}
    _write_json(tmp_path / "assessment/review/P/gallery/json/skeleton.json", skeleton)
    _write_json(tmp_path / "assessment/P/gallery/truth/staff_symbols_truth.json", staff_truth)
    unit = {
        "id": "gallery", "class": "P", "status": "pass", "mode": "staff",
        "dev_only": False, "exit_code": 0, "final_gp5": "x.gp5",
        "review_dir": "assessment/review/P/gallery", "pages": 1,
        "source": {"kind": "synthetic"},
        "truth": {"type": "staff_symbols",
                  "path": "assessment/P/gallery/truth/staff_symbols_truth.json"},
        "write": {"measures": 3, "incomplete_beats": 0, "lossy": False,
                  "lossy_reasons": [], "strict": False},
    }
    contract = report_c6.derive_c6(_report([unit]), root=tmp_path)
    structure = contract["units"]["P/gallery"]["structure"]
    assert structure["measure_count"]["status"] == "pass"
    assert structure["measure_count"]["actual"] == 3
    assert structure["measure_count"]["expected"] == 3
    assert structure["printed_chain"]["status"] == "fail"
    assert structure["printed_chain"]["matched"] == 2
    assert structure["time_signature"]["status"] == "pass"
    assert structure["multirest"]["status"] == "N/A"
    assert "staff truth" in structure["printed_chain"]["source"]
    assert contract["units"]["P/gallery"]["source"] == "synthetic"


def test_structure_metrics_fallback_keeps_existing_gate_flags(tmp_path: Path) -> None:
    """skeleton 模式无 artifact 时复用既有 metrics，且保留它们是否参与 verdict。"""
    unit = {
        "id": "skel", "class": "P", "status": "pass", "mode": "skeleton",
        "dev_only": False, "review_dir": "assessment/review/P/skel", "pages": 2,
        "metrics": {
            "measure_count": {"status": "pass", "gate": True, "actual": 4, "expected": 4},
            "printed_coverage": {"status": "pass", "gate": False, "value": 0.8,
                                 "actual": "4/5", "expected": "printed==truth"},
            "clef_key_time_ok": {"status": "pass", "gate": True},
            "multirest_exact": {"status": "pass", "gate": True,
                                "actual": [1, 2], "expected": [1, 2]},
        },
    }
    contract = report_c6.derive_c6(_report([unit]), root=tmp_path)
    structure = contract["units"]["P/skel"]["structure"]
    assert structure["measure_count"]["actual"] == 4
    assert structure["measure_count"]["expected"] == 4
    assert structure["measure_count"]["verdict_gate"] is True
    assert structure["measure_count"]["source"] == "metrics.measure_count"
    assert structure["printed_chain"]["verdict_gate"] is False
    assert structure["printed_chain"]["value"] == 0.8
    assert structure["time_signature"]["verdict_gate"] is True
    assert "clef+key+time" in structure["time_signature"]["source"]
    assert structure["multirest"]["verdict_gate"] is True
    text = report_mod.render_markdown(_report([unit]))
    assert "4/4 pass" in text
    assert "pass（0.800）" in text


def test_strict_enabled_actual_run_and_group_calibration_pool(tmp_path: Path) -> None:
    units = _rich_units()
    units[0]["write"]["strict"] = True  # 实际 --strict 运行（非推断）
    units[1]["calibration"] = {"samples": [{"score": 0.95, "correct": False}]}
    units[2]["calibration"] = {"samples": [{"score": 0.55, "correct": True}]}
    contract = report_c6.derive_c6(_report(units), root=tmp_path)
    kletka = contract["units"]["P/kletka"]
    assert kletka["strict"]["status"] == "pass"
    assert kletka["strict"]["enabled"] is True and kletka["strict"]["inferred"] is False
    assert "实际 --strict" in kletka["strict"]["basis"]
    pooled = contract["summary"]["calibration"]
    assert pooled["samples"] == 6
    # 按分箱合并后重算：0.95 两个样本落在 [0.9,1.0)，mean=.95、acc=.5、gap=-.45；
    # 0.55 单独在 [0.5,0.6) gap=.45；kletka 其余三箱 |gap|=.05/.15/.15。
    expected_ece = (0.05 + 0.15 + 0.15 + 2 * 0.45 + 0.45) / 6
    assert abs(pooled["ece"] - expected_ece) < 1e-9
    holdout_cal = contract["groups"]["split:holdout"]["calibration"]
    assert holdout_cal["samples"] == 1
    assert abs(holdout_cal["ece"] - 0.95) < 1e-9


def test_missing_data_is_explicit_na_not_fake_zero(tmp_path: Path) -> None:
    unit = {
        "id": "empty", "class": "P", "status": "error", "mode": "error",
        "dev_only": False, "error": "boom", "review_dir": "assessment/review/P/empty",
        "calibration": {"samples": [
            {"score": 1.4, "correct": True}, {"score": "bad", "correct": True}]},
    }
    report = _report([unit])
    report["summary"] = {"units": 1, "pass": 0, "fail": 0, "pending": 0, "error": 1}
    contract = report_c6.derive_c6(report, root=tmp_path)
    entry = contract["units"]["P/empty"]
    for name in ("note_f1", "abstain", "lossy", "strict", "rescue", "calibration",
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
    assert summary["rescue"]["status"] == "N/A"
    assert summary["calibration"]["status"] == "N/A"
    assert contract["verdict"]["gate_summary"]["error"] == 1
    text = report_mod.render_markdown(report)
    row = next(line for line in text.splitlines() if line.startswith("| `P/empty` |"))
    assert "N/A" in row.replace("`P/empty`", "")


def test_harness_aggregate_source_and_unit_groups() -> None:
    rows = [
        {"kind": "audit", "unit": "kletka", "domain": "P_scan", "split": "dev",
         "source": "scan", "skipped": True,
         "normalized": {"unexplained_ink_rate": 0.1, "explained_coverage": 0.9}},
        {"kind": "audit", "unit": "da_shi_sui_xiong_kou", "domain": "V_row",
         "split": "holdout", "source": "video_screenshot", "skipped": True,
         "normalized": {"unexplained_ink_rate": 0.2, "explained_coverage": 0.8}},
        {"kind": "stitch", "unit": "da_shi_sui_xiong_kou", "domain": "V_row",
         "split": "holdout", "source": "video_screenshot",
         "row_tp": 3, "row_fp": 0, "row_fn": 0, "merge_precision": 1.0,
         "unmerged_correct": True, "unique_rows_match": True},
    ]
    summary = harness_report.aggregate(rows)
    assert summary["source:scan"]["audit"]["units"] == 1
    assert summary["source:video_screenshot"]["audit"]["units"] == 1
    assert summary["source:video_screenshot"]["stitch"]["precision"] == 1.0
    assert summary["unit:kletka"]["audit"]["units"] == 1
    assert summary["unit:da_shi_sui_xiong_kou"]["stitch"]["tp"] == 3
    assert summary["unit:da_shi_sui_xiong_kou"]["audit"]["units"] == 1
    # 旧行缺 source/unit 时不产生 None 桶（向后兼容）
    legacy = harness_report.aggregate([
        {"kind": "audit", "domain": "P_scan", "split": "dev", "skipped": True,
         "normalized": {"unexplained_ink_rate": 0.1, "explained_coverage": 0.9}},
    ])
    assert set(legacy) == {"all", "domain:P_scan", "split:dev"}


def test_harness_run_attaches_source_from_manifest(tmp_path: Path, monkeypatch) -> None:
    manifest = {"schema_version": 1, "id": "demo", "class": "P",
                "source": {"kind": "scan", "origin_name": "demo",
                           "license": "internal-only"}}
    _write_json(tmp_path / "P" / "demo" / "manifest.json", manifest)
    monkeypatch.setattr(harness_report, "ASSESSMENT", tmp_path)
    report = harness_report.run_harness(tmp_path / "dump", ["demo"], "dev")
    assert len(report["units"]) == 1
    row = report["units"][0]
    assert row["kind"] == "none" and row["source"] == "scan"
    assert row["domain"] == "P_scan" and row["split"] == "dev"
    text = harness_report.render_markdown(report)
    assert "本 harness 只覆盖 audit/stitch 子指标" in text
    assert "domain/split/source/unit" in text


def test_harness_markdown_has_source_columns() -> None:
    report = {
        "dump_root": "x", "split_filter": "all", "dev_units": [], "holdout_units": [],
        "selected_units": ["u", "v"],
        "units": [
            {"kind": "audit", "unit": "u", "domain": "P_scan", "split": "dev",
             "source": "scan", "skipped": True, "reason": "audit_candidates_removed",
             "audit_present": True, "truth_annotations_skipped": 0,
             "normalized": {"unexplained_ink_rate": 0.05, "explained_coverage": 0.95}},
            {"kind": "stitch", "unit": "v", "domain": "V_row", "split": "holdout",
             "source": "video_screenshot", "row_tp": 1, "row_fp": 0, "row_fn": 0,
             "row_precision": 1.0, "row_recall": 1.0, "row_f1": 1.0,
             "merge_precision": 1.0, "unmerged_correct": True,
             "unique_rows_actual": 1, "unique_rows_expected": 1,
             "duplicate_leakage": {"leakage": 0}},
        ],
        "aggregate": {},
    }
    text = harness_report.render_markdown(report)
    assert "| truth ann skipped | unexplained_ink | explained_cov | source |" in text
    assert "| dup leakage | source |" in text
    assert "| scan |" in text and "| video_screenshot |" in text


def test_report_io_write_report_adds_contract_without_changing_verdict(tmp_path: Path) -> None:
    unit = _rich_units()[0]
    report = _report([unit])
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
