"""V/P audit eval harness 测试：truth 校验、audit skip 语义、domain/split、聚合、dump hash。"""
from __future__ import annotations

import json
from pathlib import Path

import pytest
from aiaomr_assess.harness import eval_harness, harness_cli, harness_report
from aiaomr_assess.truth import audit_truth as audit_truth_mod
from aiaomr_assess.truth import stitch_truth as stitch_truth_mod
from conftest import _audit_truth, _write_audit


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


def test_evaluate_audit_skips_truth_with_candidate_pipeline_removed(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir, uncovered_ratio=0.12, warnings=2)
    truth = _audit_truth([
        {"cell": 42, "kind": "tab_digit", "label": "true_miss",
         "bbox": [0, 0, 10, 10], "evidence": "miss"},
        {"cell": 42, "kind": "other", "label": "benign", "benign_kind": "ui",
         "bbox": [20, 0, 30, 10], "evidence": "ui"},
    ])
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["skipped"] is True
    assert result["reason"] == "audit_candidates_removed"
    assert result["audit_present"] is True
    assert result["truth_annotations_skipped"] == 2
    assert result["normalized"] == {
        "unexplained_ink_rate": 0.05,
        "site_rate_per_100_symbols": 0.0,
        "attachment_ratio": 0.0,
        "explained_coverage": 0.95,
    }
    # 不计算 site P/R/F1，也不用空 candidates 造 FN/FP
    for key in ("tp", "fp_benign", "fn", "precision", "recall", "f1",
                "precision_label_aware", "precision_legacy_raw"):
        assert key not in result
    assert result["domain"] == "V_row" and result["split"] == "dev"


def test_evaluate_audit_ignores_legacy_candidate_fields(tmp_path: Path) -> None:
    """旧 dump 仍带 candidates/candidates_removed：字段忽略、不崩，同样 skipped。"""
    dump_dir = tmp_path / "dump"
    path = dump_dir / "measure"
    path.mkdir(parents=True)
    (path / "audit.json").write_text(json.dumps({
        "schema_version": 1, "layer": "measure",
        "cells": [{"index": 42, "uncovered_ink_ratio": 0.10,
                   "candidates": [{"bbox": [0, 0, 10, 10], "area": 100,
                                   "ink_ratio": 0.5, "guess": "tab_digit"}],
                   "warnings": []}],
        "summary": {"cells": 1, "candidates_removed": True, "candidate_total": 1,
                    "cells_with_candidates": 1, "unexplained_ink_rate": 0.05,
                    "explained_coverage": 0.95},
    }), encoding="utf-8")
    result = eval_harness.evaluate_audit(dump_dir, _audit_truth([
        {"cell": 42, "kind": "tab_digit", "label": "true_miss",
         "bbox": [0, 0, 10, 10], "evidence": "miss"}]))
    assert result["skipped"] is True
    assert result["reason"] == "audit_candidates_removed"
    assert result["truth_annotations_skipped"] == 1
    assert result["normalized"]["unexplained_ink_rate"] == 0.05
    assert "tp" not in result and "fn" not in result


def test_evaluate_audit_holdout_unit_is_skipped_too(tmp_path: Path) -> None:
    """C2：holdout 单元同样 skipped，不再有候选 site 评分公式。"""
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir)
    truth = _audit_truth([])
    truth["unit"] = "yuai"
    truth["domain"] = "V_row"
    result = eval_harness.evaluate_audit(dump_dir, truth)
    assert result["split"] == "holdout"
    assert result["skipped"] is True
    assert result["reason"] == "audit_candidates_removed"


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


def test_domain_and_split_rules() -> None:
    assert eval_harness.domain_of({"class": "P"}, None) == "P_scan"
    assert eval_harness.domain_of({"class": "V"}, {"warnings": []}) == "V_video"
    assert eval_harness.domain_of(
        {"class": "V"}, {"warnings": [{"code": "row_mode_packed"}]}) == "V_row"
    for unit in ("da_shi_sui_xiong_kou", "stay_with_me", "yuai"):
        assert eval_harness.split_of(unit) == "holdout"
    assert eval_harness.split_of("kletka") == "dev"
    assert eval_harness.HOLDOUT_UNITS == ("da_shi_sui_xiong_kou", "stay_with_me",
                                          "yuai")


def test_dev_holdout_lists_are_disjoint_with_expected_counts() -> None:
    """C2：DEV/HOLDOUT 显式互斥；yuai/stay_with_me 只在 holdout；总数 6+3=9。"""
    dev = set(eval_harness.DEV_UNITS)
    holdout = set(eval_harness.HOLDOUT_UNITS)
    assert dev & holdout == set()
    assert eval_harness.DEV_UNITS == (
        "kletka", "night_dancer", "old_man_and_sea", "staff_gallery", "hanabi", "parade")
    assert eval_harness.HOLDOUT_UNITS == (
        "da_shi_sui_xiong_kou", "stay_with_me", "yuai")
    assert len(dev) == 6 and len(holdout) == 3
    for unit in ("yuai", "stay_with_me"):
        assert eval_harness.split_of(unit) == "holdout"
        assert unit not in eval_harness.DEV_UNITS
    for unit in eval_harness.DEV_UNITS:
        assert eval_harness.split_of(unit) == "dev"
    assert eval_harness.all_units() == list(eval_harness.HOLDOUT_UNITS) + list(
        eval_harness.DEV_UNITS)
    assert eval_harness.select_units(None, "dev") == list(eval_harness.DEV_UNITS)
    assert eval_harness.select_units(None, "holdout") == list(
        eval_harness.HOLDOUT_UNITS)
    assert eval_harness.select_units(None, "all") == eval_harness.all_units()
    assert eval_harness.select_units(["kletka", "yuai", "stay_with_me"],
                                     "holdout") == ["yuai", "stay_with_me"]
    assert eval_harness.select_units(["kletka", "yuai"], "dev") == ["kletka"]
    with pytest.raises(ValueError):
        eval_harness.select_units(None, "bogus")


def test_harness_cli_split_selects_units(monkeypatch, capsys) -> None:
    captured: dict = {}

    def fake_run_harness(dump_root, units, split, overrides):
        captured.update({"dump_root": dump_root, "units": units, "split": split,
                         "overrides": overrides})
        return {"split_filter": split, "units": [], "aggregate": {},
                "dev_units": list(eval_harness.DEV_UNITS),
                "holdout_units": list(eval_harness.HOLDOUT_UNITS),
                "selected_units": units}

    monkeypatch.setattr(harness_cli, "run_harness", fake_run_harness)
    assert harness_cli.main(["--split", "holdout", "--json"]) == 0
    assert captured["split"] == "holdout"
    assert captured["units"] == list(eval_harness.HOLDOUT_UNITS)
    assert json.loads(capsys.readouterr().out)["split_filter"] == "holdout"

    assert harness_cli.main(["--split", "dev", "--json"]) == 0
    assert captured["units"] == list(eval_harness.DEV_UNITS)
    capsys.readouterr()

    assert harness_cli.main(["--split", "all", "--json"]) == 0
    assert captured["units"] == eval_harness.all_units()
    capsys.readouterr()

    assert harness_cli.main(["--split", "holdout", "--units", "kletka", "yuai",
                             "--json"]) == 0
    assert captured["units"] == ["yuai"]
    capsys.readouterr()


def test_run_harness_reports_dev_holdout_and_selected(tmp_path: Path,
                                                      monkeypatch) -> None:
    monkeypatch.setattr(harness_report, "ASSESSMENT", tmp_path)
    report = eval_harness.run_harness(tmp_path, ["kletka", "yuai"], "all")
    assert report["dev_units"] == list(eval_harness.DEV_UNITS)
    assert report["holdout_units"] == list(eval_harness.HOLDOUT_UNITS)
    assert report["selected_units"] == ["kletka", "yuai"]
    assert [(row["unit"], row["split"]) for row in report["units"]] == [
        ("kletka", "dev"), ("yuai", "holdout")]
    holdout_only = eval_harness.run_harness(tmp_path, ["kletka", "yuai"], "holdout")
    assert holdout_only["split_filter"] == "holdout"
    assert [row["unit"] for row in holdout_only["units"]] == ["yuai"]


def test_aggregate_audit_normalized_and_stitch_micro() -> None:
    rows = [
        {"kind": "audit", "domain": "V_row", "split": "holdout", "skipped": True,
         "normalized": {"unexplained_ink_rate": 0.1, "site_rate_per_100_symbols": 0.0,
                        "attachment_ratio": 0.0, "explained_coverage": 0.9}},
        {"kind": "audit", "domain": "P_scan", "split": "dev", "skipped": True,
         "normalized": {"unexplained_ink_rate": 0.2, "site_rate_per_100_symbols": 0.0,
                        "attachment_ratio": 0.0, "explained_coverage": 0.8}},
        {"kind": "stitch", "domain": "V_row", "split": "holdout",
         "row_tp": 3, "row_fp": 1, "row_fn": 0,
         "merge_precision": 1.0, "unmerged_correct": True,
         "unique_rows_match": True},
    ]
    summary = eval_harness.aggregate(rows)
    all_entry = summary["all"]
    assert "audit_label_aware" not in all_entry and "audit_legacy_raw" not in all_entry
    assert all_entry["audit"]["units"] == 2
    assert abs(all_entry["audit"]["mean_normalized"]["unexplained_ink_rate"] - 0.15) < 1e-9
    assert all_entry["stitch"]["precision"] == 0.75
    assert all_entry["stitch"]["recall"] == 1.0
    assert summary["split:dev"]["audit"]["units"] == 1


def test_render_markdown_audit_skipped_row() -> None:
    report = {
        "dump_root": "x", "split_filter": "all", "dev_units": [], "holdout_units": [],
        "selected_units": ["u"],
        "units": [{
            "kind": "audit", "unit": "u", "domain": "P_scan", "split": "dev",
            "skipped": True, "reason": "audit_candidates_removed",
            "audit_present": True, "truth_annotations_skipped": 2,
            "normalized": {"unexplained_ink_rate": 0.05, "explained_coverage": 0.95},
        }],
        "aggregate": {"all": {"audit": {
            "units": 1,
            "mean_normalized": {"unexplained_ink_rate": 0.05,
                                "site_rate_per_100_symbols": 0.0,
                                "attachment_ratio": 0.0,
                                "explained_coverage": 0.95}},
        }},
    }
    text = harness_report.render_markdown(report)
    assert "| unit | domain | split | truth sha | dump sha | audit present | skip reason |" in text
    assert "audit_candidates_removed" in text
    assert "| group | audit units | unexplained_ink |" in text
    assert "label-aware" not in text


def test_dump_hashes_fixed_identity(tmp_path: Path) -> None:
    dump_dir = tmp_path / "dump"
    _write_audit(dump_dir)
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


def test_load_unit_inputs_dump_override(tmp_path: Path) -> None:
    override = tmp_path / "custom_dump"
    manifest, unit_path, dump_dir = eval_harness.load_unit_inputs(
        "da_shi_sui_xiong_kou", tmp_path / "root", override)
    assert manifest is not None and unit_path is not None
    assert dump_dir == override
    _, _, dump_dir2 = eval_harness.load_unit_inputs(
        "da_shi_sui_xiong_kou", tmp_path / "root")
    assert dump_dir2 == tmp_path / "root" / "da_shi_sui_xiong_kou" / "dump"
