"""V/P audit eval harness 测试：truth 校验、audit site P/R/F1、domain/split、聚合、dump hash。"""
from __future__ import annotations

from pathlib import Path

from conftest import _audit_truth, _candidate, _write_audit
from aiaomr_assess.harness import eval_harness
from aiaomr_assess.truth import audit_truth as audit_truth_mod
from aiaomr_assess.truth import stitch_truth as stitch_truth_mod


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


def test_load_unit_inputs_dump_override(tmp_path: Path) -> None:
    override = tmp_path / "custom_dump"
    manifest, unit_path, dump_dir = eval_harness.load_unit_inputs(
        "da_shi_sui_xiong_kou", tmp_path / "root", override)
    assert manifest is not None and unit_path is not None
    assert dump_dir == override
    _, _, dump_dir2 = eval_harness.load_unit_inputs(
        "da_shi_sui_xiong_kou", tmp_path / "root")
    assert dump_dir2 == tmp_path / "root" / "da_shi_sui_xiong_kou" / "dump"