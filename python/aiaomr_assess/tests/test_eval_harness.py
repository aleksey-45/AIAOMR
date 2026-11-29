"""V/P audit+stitch eval harness 测试：truth 校验、audit site P/R/F1、stitch 指标、holdout 划分。"""
from __future__ import annotations

import json
from pathlib import Path

from aiaomr_assess import audit_truth as audit_truth_mod
from aiaomr_assess import eval_harness
from aiaomr_assess import stitch_truth as stitch_truth_mod


def _write_audit(dump_dir: Path, candidates: list[dict]) -> None:
    path = dump_dir / "measure"
    path.mkdir(parents=True, exist_ok=True)
    payload = {
        "schema_version": 1, "layer": "measure",
        "cells": [{"index": 42, "uncovered_ink_ratio": 0.10,
                   "candidates": candidates,
                   "warnings": []}],
        "summary": {"cells": 1, "cells_with_candidates": 1,
                    "candidate_total": len(candidates), "warning_total": 0,
                    "sites_total": len(candidates),
                    "detected_symbols_total": 200,
                    "unexplained_ink_rate": 0.05,
                    "site_rate_per_100_symbols": 1.5,
                    "attachment_ratio": 0.5,
                    "explained_coverage": 0.9},
    }
    (path / "audit.json").write_text(json.dumps(payload), encoding="utf-8")


def _candidate(bbox: list[int], guess: str = "tab_digit") -> dict:
    return {"bbox": bbox, "area": 100, "ink_ratio": 0.5, "guess": guess}


def _audit_truth(annotations: list[dict], missed: int = 0) -> dict:
    return {
        "schema_version": 1, "layer": "measure_audit", "unit": "unit_a",
        "class": "V", "domain": "V_row", "sampled_cells": [42],
        "annotations": annotations,
        "audit_missed": [{"cell": 42, "kind": "arc", "evidence": "x"}] * missed,
        "notes": "synthetic",
    }


def test_audit_truth_validation_rejects_bad_label_and_kind() -> None:
    truth = _audit_truth([{"cell": 42, "kind": "tab_digit", "label": "maybe",
                           "bbox": [0, 0, 10, 10], "evidence": "x"}])
    errors = audit_truth_mod.validate_audit_truth(truth)
    assert any("label" in error for error in errors)
    truth["annotations"][0]["label"] = "true_miss"
    truth["annotations"][0]["kind"] = "banana"
    assert any("kind" in error for error in audit_truth_mod.validate_audit_truth(truth))
    truth["annotations"][0]["kind"] = "tab_digit"
    truth["annotations"][0]["content"] = {"area": "not-a-number"}
    assert any("content.area" in error
               for error in audit_truth_mod.validate_audit_truth(truth))


def test_audit_truth_accepts_legacy_verdict_field() -> None:
    truth = _audit_truth([{"cell": 42, "kind": "other", "verdict": "benign",
                           "benign_kind": "ui", "bbox": [0, 0, 10, 10],
                           "evidence": "ui"}])
    assert audit_truth_mod.validate_audit_truth(truth) == []


def test_evaluate_audit_label_aware_and_legacy_raw(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10]),
                            _candidate([20, 0, 30, 10]),
                            _candidate([40, 0, 50, 10])])
    # 不依赖 candidate_ref：bbox IoU 匹配；truth 只标部分候选
    truth = _audit_truth([
        {"cell": 42, "kind": "tab_digit", "label": "true_miss",
         "bbox": [0, 0, 10, 10], "content": {"guess": "tab_digit", "area": 100},
         "evidence": "miss"},
        {"cell": 42, "kind": "other", "label": "benign", "benign_kind": "ui",
         "bbox": [20, 0, 30, 10], "evidence": "ui"},
    ], missed=1)
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["tp"] == 1
    assert result["fp_benign"] == 1
    assert result["unlabeled_candidates"] == 1
    assert result["fn"] == 1  # audit_missed
    # label-aware：benign 不计 FP（只有 matched 的非 true_miss/benign 才计 FP）
    assert result["precision_label_aware"] == 1.0
    # legacy raw：benign + 未标注候选都算 FP
    assert result["precision_legacy_raw"] == 1 / 3
    assert result["precision"] == result["precision_label_aware"]
    assert result["recall"] == 1 / 2
    assert result["by_label"]["true_miss"] == 1
    assert result["by_label"]["benign"] == 1
    assert result["normalized"]["unexplained_ink_rate"] == 0.05
    assert result["normalized"]["site_rate_per_100_symbols"] == 1.5
    assert result["domain"] == "V_row" and result["split"] == "dev"


def test_evaluate_audit_content_evidence_fallback(tmp_path: Path) -> None:
    """bbox 漂移（IoU<0.3）时用 content（guess+area+中心距）匹配，不依赖序号。"""
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10]),
                            _candidate([40, 0, 50, 10])])
    truth = _audit_truth([
        {"cell": 42, "kind": "tab_digit", "label": "true_miss",
         "bbox": [8, 0, 18, 10],  # 与候选 IoU<0.3，靠 content 证据兜底
         "content": {"guess": "tab_digit", "area": 100}, "evidence": "drift"},
        {"cell": 42, "kind": "tab_digit", "label": "true_miss",
         "bbox": [45, 5, 55, 15],
         "content": {"guess": "tab_digit", "area": 100}, "evidence": "drift2"},
    ])
    truth["sampled_cells"] = [42]
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["tp"] == 2
    assert result["precision_legacy_raw"] == 1.0


def test_evaluate_audit_missing_audit_json_is_skipped(tmp_path: Path) -> None:
    truth = _audit_truth([])
    result = eval_harness.evaluate_audit(tmp_path / "dump", truth)
    assert result["skipped"] is True
    assert result["audit_present"] is False


def test_evaluate_audit_corrupt_audit_json_is_skipped(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    path = dump_dir / "measure"
    path.mkdir(parents=True)
    (path / "audit.json").write_text("{bad json", encoding="utf-8")
    result = eval_harness.evaluate_audit(dump_dir, _audit_truth([]))
    assert result["skipped"] is True
    assert "不可解析" in result["reason"]


def _write_stitch_dump(dump_dir: Path, systems: int, warnings: list[dict]) -> None:
    (dump_dir / "purify").mkdir(parents=True, exist_ok=True)
    (dump_dir / "skeleton").mkdir(parents=True, exist_ok=True)
    (dump_dir / "purify" / "report.json").write_text(json.dumps({
        "layer": "purify", "input_frames": 17, "output_pages": 3,
        "pages": [], "warnings": warnings}), encoding="utf-8")
    (dump_dir / "skeleton" / "skeleton.json").write_text(json.dumps({
        "layer": "skeleton", "systems": [{"index": near} for near in range(systems)],
        "measures": []}), encoding="utf-8")


def test_parse_stitch_actual_relations() -> None:
    report = {"warnings": [
        {"code": "row_duplicate_dropped",
         "message": "row mode: frame 0 band 1 duplicate of frame 1 band 0 (content_ncc=0.98); kept"},
        {"code": "row_partial_merged",
         "message": ("row mode: merged partial row frame 6 band 3 [row 1,2) + frame 7 band 0 "
                     "[1,206); staff lines 1-5")},
        {"code": "row_partial_covered",
         "message": "row mode: partial row frame 3 band 3 covered by complete row frame 4 band 2"},
        {"code": "row_partial_unmerged",
         "message": "row mode: unmerged partial row frame 7 band 4 (reason)"},
    ]}
    actual = eval_harness.parse_stitch_actual(report)
    assert len(actual["pairs"]["duplicate"]) == 1
    assert len(actual["pairs"]["merged"]) == 1
    assert len(actual["pairs"]["covered"]) == 1
    assert actual["unmerged"] == {(7, 4)}


def test_evaluate_stitch_metrics(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_stitch_dump(dump_dir, systems=3, warnings=[
        {"code": "row_duplicate_dropped",
         "message": "row mode: frame 0 band 1 duplicate of frame 1 band 0 (ncc); kept"},
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 6 band 3 [a,b) + frame 7 band 0 [c,d)"},
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 1 band 2 [a,b) + frame 2 band 0 [c,d)"},
    ])
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 3,
        "relation_pairs": [
            {"relation": "duplicate", "a": {"frame": 0, "band": 1},
             "b": {"frame": 1, "band": 0}, "evidence": "dup"},
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
        ],
        "unmerged": [],
        "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["row_tp"] == 2
    assert result["row_fp"] == 1  # 多出的 merged pair
    assert result["row_fn"] == 0
    assert result["merge_precision"] == 0.5
    assert result["merge_expected"] == 1 and result["merge_detected"] == 2
    assert result["unmerged_correct"] is True
    assert result["unique_rows_match"] is True
    assert result["row_recall"] == 1.0


def _write_stitch_assembly(dump_dir: Path, systems: int,
                           assembly: dict) -> None:
    _write_stitch_dump(dump_dir, systems=systems, warnings=[])
    (dump_dir / "purify" / "stitch_assembly.json").write_text(
        json.dumps(assembly), encoding="utf-8")


def _assembly_payload(decisions: list[dict], output_rows: list[dict],
                      unique_rows: int) -> dict:
    return {
        "schema_version": 1, "layer": "purify_stitch_assembly",
        "domain": "video_row",
        "declared": {"staff_lines": 5, "tab_strings": 4, "source": "layout_prior"},
        "fragments": [
            {"frame": 0, "band": 0, "observation_id": "f0b0-11111111",
             "content_hash": "11111111"},
            {"frame": 1, "band": 0, "observation_id": "f1b0-22222222",
             "content_hash": "22222222"},
        ],
        "authoritative_rows": [], "decisions": decisions,
        "output_rows": output_rows,
        "metrics": {"unique_rows": unique_rows, "covered": 1, "merged": 1,
                    "unmerged": 0, "duplicate": 1},
    }


def test_evaluate_stitch_prefers_assembly_and_counts_leakage(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    assembly = _assembly_payload(
        decisions=[
            {"decision": "merged",
             "fragment_a": {"frame": 6, "band": 3},
             "fragment_b": {"frame": 7, "band": 0}},
            {"decision": "covered",
             "fragment": {"frame": 3, "band": 3},
             "partner": {"frame": 4, "band": 2}},
            {"decision": "duplicate",
             "fragment": {"frame": 0, "band": 1},
             "partner": {"frame": 1, "band": 0}},
        ],
        output_rows=[
            {"index": 0, "sources": [{"frame": 0, "band": 0}]},
            {"index": 1, "sources": [{"frame": 0, "band": 0}]},  # 复用 → leakage
        ],
        unique_rows=3,
    )
    _write_stitch_assembly(dump_dir, systems=3, assembly=assembly)
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 3,
        "relation_pairs": [
            {"relation": "duplicate", "a": {"frame": 0, "band": 1},
             "b": {"frame": 1, "band": 0}, "evidence": "dup"},
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
            {"relation": "covered", "a": {"frame": 3, "band": 3},
             "b": {"frame": 4, "band": 2}, "evidence": "covered"},
        ],
        "unmerged": [], "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["assembly_present"] is True
    assert result["assembly_schema_version"] == 1
    assert result["row_tp"] == 3 and result["row_fp"] == 0 and result["row_fn"] == 0
    assert result["row_precision"] == 1.0 and result["row_recall"] == 1.0
    assert result["merge_precision"] == 1.0
    assert result["unique_rows_match"] is True
    leakage = result["duplicate_leakage"]
    assert leakage["reused_observations"] == [(0, 0)]
    assert leakage["leakage"] >= 1
    assert result["observation_ids_sample"] == ["f0b0-11111111", "f1b0-22222222"]


def test_evaluate_stitch_falls_back_when_assembly_schema_bad(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_stitch_dump(dump_dir, systems=2, warnings=[
        {"code": "row_partial_merged",
         "message": "row mode: merged partial row frame 6 band 3 [a,b) + frame 7 band 0 [c,d)"},
    ])
    (dump_dir / "purify" / "stitch_assembly.json").write_text(
        json.dumps({"schema_version": 99}), encoding="utf-8")
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "unit_a",
        "class": "V", "domain": "V_row", "expected_unique_rows": 2,
        "relation_pairs": [
            {"relation": "merged", "a": {"frame": 6, "band": 3},
             "b": {"frame": 7, "band": 0}, "evidence": "merge"},
        ],
        "unmerged": [], "notes": "synthetic",
    }
    result = eval_harness.evaluate_stitch(dump_dir, truth)
    assert result["assembly_present"] is False
    assert result["row_tp"] == 1


def test_domain_and_split_rules() -> None:
    assert eval_harness.domain_of({"class": "P"}, None) == "P_scan"
    assert eval_harness.domain_of({"class": "V"}, {"warnings": []}) == "V_video"
    assert eval_harness.domain_of(
        {"class": "V"}, {"warnings": [{"code": "row_mode_packed"}]}) == "V_row"
    assert eval_harness.split_of("da_shi_sui_xiong_kou") == "holdout"
    assert eval_harness.split_of("kletka") == "dev"


def test_aggregate_micro_label_aware_and_legacy_raw() -> None:
    rows = [
        {"kind": "audit", "domain": "V_row", "split": "holdout",
         "tp": 2, "fp_other": 0, "fp_legacy_raw": 1, "fn": 0,
         "normalized": {"unexplained_ink_rate": 0.1},
         "merge_precision": None, "unmerged_correct": True,
         "unique_rows_match": True},
        {"kind": "audit", "domain": "P_scan", "split": "dev",
         "tp": 1, "fp_other": 0, "fp_legacy_raw": 0, "fn": 1,
         "normalized": {"unexplained_ink_rate": 0.2},
         "merge_precision": None, "unmerged_correct": True,
         "unique_rows_match": True},
    ]
    summary = eval_harness.aggregate(rows)
    assert summary["all"]["audit_label_aware"]["tp"] == 3
    assert summary["all"]["audit_label_aware"]["precision"] == 1.0
    assert summary["all"]["audit_legacy_raw"]["precision"] == 3 / 4
    assert summary["all"]["audit"]["recall"] == 3 / 4
    assert abs(summary["all"]["audit"]["mean_normalized"]["unexplained_ink_rate"] - 0.15) < 1e-9


def test_dump_hashes_fixed_identity(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, [_candidate([0, 0, 10, 10])])
    hashes = eval_harness.dump_hashes(dump_dir, "audit")
    assert hashes["sha256"]
    assert "measure/audit.json" in hashes["files"]
    assert len(hashes["files"]["measure/audit.json"]) == 64
    # 同文件两次 hash 稳定（可重复比较）
    assert eval_harness.dump_hashes(dump_dir, "audit")["sha256"] == hashes["sha256"]


def test_stitch_truth_validation_rejects_missing_evidence() -> None:
    truth = {
        "schema_version": 1, "layer": "purify_stitch", "unit": "u",
        "class": "V", "domain": "V_row", "relation_pairs": [
            {"relation": "duplicate", "a": {"frame": 0, "band": 1},
             "b": {"frame": 1, "band": 0}}],
        "unmerged": [], "expected_unique_rows": 3,
    }
    errors = stitch_truth_mod.validate_stitch_truth(truth)
    assert any("evidence" in error for error in errors)


def test_repo_truth_files_are_valid() -> None:
    root = Path(__file__).resolve().parents[3]
    for cls, unit in (("P", "kletka"), ("V", "hanabi"),
                      ("V", "da_shi_sui_xiong_kou")):
        truth = audit_truth_mod.load_audit_truth(root / "assessment" / cls / unit)
        assert truth is not None, unit
    da_shi = audit_truth_mod.load_audit_truth(
        root / "assessment" / "V" / "da_shi_sui_xiong_kou")
    assert da_shi is not None
    assert len(da_shi["annotations"]) == 37
    labels = {item["label"] for item in da_shi["annotations"]}
    assert labels == {"true_miss", "benign", "unknown"}
    assert len(da_shi["audit_missed"]) == 1
    stitch = stitch_truth_mod.load_stitch_truth(
        root / "assessment" / "V" / "da_shi_sui_xiong_kou")
    assert stitch is not None
    assert stitch["expected_unique_rows"] == 45
    assert len(stitch["relation_pairs"]) == 15
    assert {item["relation"] for item in stitch["relation_pairs"]} == {
        "duplicate", "merged", "covered"}
