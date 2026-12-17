"""C3 协议脚本自测（pytest；纯合成小 fixture，不读/不改 assessment 语料真值）。

运行：

    .\\.venv\\Scripts\\python.exe -m pytest tools/assessment/protocols/tests -q
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageDraw

PROTO_DIR = Path(__file__).resolve().parents[1]
if str(PROTO_DIR) not in sys.path:
    sys.path.insert(0, str(PROTO_DIR))

import ablation  # noqa: E402
import baseline  # noqa: E402
import holdout_audit  # noqa: E402
import loo  # noqa: E402
import multiscale_grid  # noqa: E402
import report  # noqa: E402
import rescue_ablation  # noqa: E402
import sensitivity  # noqa: E402
import transform  # noqa: E402
from common import SEED, gate_passes  # noqa: E402


def _thresholds() -> dict:
    return {
        "values": {
            "tab_note_f1": 0.95, "fabrication": 0, "measure_coverage": 1.0,
            "rest_glyph_f1": 0.95, "rest_cell_exact": 0.90,
            "rest_fabrication": 0, "whole_half_confusion": 0,
            "rest_tab_clear": 0, "rest_coverage": 1.0, "rest_abstain_rate": 0.05,
        },
        "path": "assessment/thresholds.toml", "sha256": "0" * 64,
    }


def _measured(f1=1.0, fab=0, cov=1.0, rest_f1=1.0, rest_exact=1.0,
              rest_cov=1.0, rest_abstain=0.0) -> dict:
    return {
        "tab_note_f1": f1, "fabrication": fab, "measure_coverage": cov,
        "rest_glyph_f1": rest_f1, "rest_cell_exact": rest_exact,
        "rest_coverage": rest_cov, "rest_abstain_rate": rest_abstain,
        "rest_fabrication": 0, "whole_half_confusion": 0, "rest_tab_clear": 0,
    }


def _baseline_record(unit: str, tp=10, fp=0, fn=0, measured=None) -> dict:
    f1 = 2 * tp / (2 * tp + fp + fn) if (2 * tp + fp + fn) else None
    return {
        "unit": unit, "split": "dev",
        "scores": {
            "measure": {
                "available": True, "content_status": "pass", "measured": measured or _measured(),
                "tab": {"tp": tp, "fp": fp, "fn": fn, "precision": 1.0, "recall": 1.0,
                        "f1": f1, "actual_new": tp + fp, "expected_new": tp + fn},
            },
            "staff": {"status": "pass", "values": {
                "head_matched": tp, "head_expected": tp, "head_extra": 0,
                "hollow_matched": 1, "hollow_expected": 1,
                "counts_mismatch_bars": 0, "accidental_failed": 0}},
            "audit": {"summary": {"unexplained_ink_rate": 0.01,
                                  "explained_coverage": 0.99}},
        },
    }


# ------------------------------ gate / LOO ------------------------------


def test_gate_passes_threshold_edges():
    assert gate_passes(0.95, 0.95, "ge", multiplier=1.0) is True
    assert gate_passes(0.9025, 0.95, "ge", multiplier=0.95) is True
    assert gate_passes(0.9024, 0.95, "ge", multiplier=0.95) is False
    assert gate_passes(1.0, 1.0, "ge", multiplier=1.05) is False
    assert gate_passes(0, 0, "le", multiplier=1.10) is True
    assert gate_passes(1, 0, "le", multiplier=0.90) is False
    assert gate_passes(None, 0.95, "ge") is None
    with pytest.raises(ValueError):
        gate_passes(1.0, 1.0, "ne")


def test_tab_micro_loo_contribution():
    baseline = {"dev": [
        _baseline_record("a", tp=8, fp=2, fn=0),   # P=.8 R=1 F1=.8889
        _baseline_record("b", tp=10, fp=0, fn=2),  # P=1 R=.8333 F1=.9091
    ]}
    result = loo.tab_loo(baseline)
    assert result["units"] == ["a", "b"]
    assert result["global"] == {"tp": 18, "fp": 2, "fn": 2,
                                "precision": 0.9, "recall": 0.9, "f1": 0.9}
    row_a = result["rows"][0]
    assert row_a["leave_one_out"]["tp"] == 10
    assert row_a["leave_one_out"]["f1"] == pytest.approx(20 / 22)
    assert row_a["leave_one_out"]["f1_delta_vs_global"] == pytest.approx(
        0.9 - 20 / 22)
    assert row_a["share"]["tp"] == 8 / 18
    assert row_a["macro"]["contribution_to_mean_f1"] == pytest.approx(
        result["macro_mean_f1"] - row_a["macro"]["loo_mean_f1"])


def test_staff_loo_micro():
    baseline = {"dev": [_baseline_record("a", tp=9), _baseline_record("b", tp=11)]}
    result = loo.staff_loo(baseline)
    assert result["global"]["head_matched"] == 20
    assert result["global"]["head_expected"] == 20
    assert result["rows"][0]["leave_one_out"]["head_matched"] == 11
    assert result["rows"][0]["contribution"]["head_expected_share"] == 0.45


def test_gate_selection_baseline_oracle_vs_global():
    # 两个单元：a 的 F1=1.0；b 的 F1=0.98 只能承受 k<=1.0。
    measured_a = _measured(f1=1.0)
    measured_b = _measured(f1=0.98)
    baseline = {"dev": [
        _baseline_record("a", tp=10, measured=measured_a),
        _baseline_record("b", tp=10, measured=measured_b),
    ]}
    result = loo.gate_selection_baseline(baseline, loo._gate_specs(_thresholds()))
    assert result["units"] == ["a", "b"]
    # k=1.05: a 过（tab_note 0.9975, coverage 1.05→1.0<1.05 不过！）——两个单元都不过。
    # 因为 measure_coverage=1.0 在 k>1.0 恒不过，global optimum 只能是 1.00。
    assert result["global_optimum"]["multiplier"] == 1.00
    assert result["global_optimum"]["passing_units"] == ["a", "b"]
    for row in result["loo"]:
        assert row["selected_multiplier"] == 1.00
        assert row["held_out_pass"] is True
        assert row["selection_regret"] == 0


def test_gate_selection_loo_detects_unit_regret():
    # 单元 a 在 k<=1.0 都过，b 只在 k=0.90 过；全局最优为 0.90（两首均过），
    # 但 LOO 在 a 上训练时按“最近 1.0”选 1.00，b 留出失败 -> regret=1。
    baseline = {"dev": [
        _baseline_record("a", tp=10, measured=_measured(f1=1.0)),
        _baseline_record("b", tp=10, measured=_measured(f1=0.90)),
    ]}
    result = loo.gate_selection_baseline(baseline, loo._gate_specs(_thresholds()))
    assert result["global_optimum"]["multiplier"] == 0.90
    assert result["global_optimum"]["passing_units"] == ["a", "b"]
    assert result["per_unit"]["a"]["oracle_multiplier"] == 1.00
    assert result["per_unit"]["b"]["oracle_multiplier"] == 0.90
    row = next(item for item in result["loo"] if item["held_out"] == "b")
    assert row["selected_multiplier"] == 1.00
    assert row["held_out_pass"] is False
    assert row["oracle_multiplier"] == 0.90
    assert row["selection_regret"] == 1
    assert "a" in result["per_unit_optimum_differs_from_global"]


def test_perturbation_robustness_and_selection():
    def rec(unit, condition, *, available=True, f1=1.0, fab=0):
        return {
            "unit": unit, "condition": condition, "role": "dev_measure",
            "scores": {"measure": ({"available": True,
                                    "content_status": "pass" if (available and f1 >= 0.95 and fab == 0)
                                    else "fail",
                                    "measured": _measured(f1=f1, fab=fab),
                                    "tab": {"f1": f1}}
                                  if available else {"available": False})},
        }
    perturbation = {"records": [
        rec("a", "baseline"), rec("a", "c1"), rec("a", "c2", available=False),
        rec("b", "baseline"), rec("b", "c1", f1=0.5, fab=2), rec("b", "c2"),
    ]}
    robustness = loo.robustness_loo(perturbation)
    assert robustness["per_unit"]["a"]["conditions_total"] == 2
    assert robustness["per_unit"]["a"]["measured"] == 1
    assert robustness["per_unit"]["a"]["crashes_or_unmeasured"] == 1
    assert robustness["per_unit"]["a"]["gate_pass_rate_all"] == 0.5
    assert robustness["per_unit"]["b"]["gate_failures"] == 1
    selection = loo.gate_selection_perturbation(
        perturbation, loo._gate_specs(_thresholds()))
    assert selection["units"] == ["a", "b"]
    # b 的 c1 在 0.90 下 F1=0.5 仍远低于 0.855 且 fab=2>0，所以 k 调整不改变结果。
    assert selection["global_optimum"]["multiplier"] == 1.00
    assert selection["global_optimum"]["passed"] == 4
    assert selection["global_optimum"]["records"] == 6
    assert len(selection["loo"]) == 2


# ------------------------------ sensitivity ------------------------------


def test_sensitivity_zero_invariant_and_surface():
    baseline = {"dev": [
        _baseline_record("a", measured=_measured(f1=1.0)),
        _baseline_record("b", measured=_measured(f1=0.96)),
    ]}
    result = sensitivity.compute_sensitivity(baseline, None, _thresholds())
    assert result["self_check"]["composite_at_1.0_matches_content_status"] is True
    zero_gate = result["gates"]["fabrication"]
    assert zero_gate["zero_threshold"] is True
    assert zero_gate["invariant_to_multiplier"] is True
    assert zero_gate["baseline"]["pass_count"] == {
        "0.90": 2, "0.95": 2, "1.00": 2, "1.05": 2, "1.10": 2}
    coverage = result["gates"]["measure_coverage"]
    # threshold=1.0, value=1.0：k=1.05/1.10 时均不过。
    assert coverage["baseline"]["pass_count"]["1.05"] == 0
    assert coverage["baseline"]["pass_count"]["0.95"] == 2
    assert result["algorithm_thresholds"]["status"] == "listed_not_measured"
    assert result["algorithm_thresholds"]["measured"] is False


# ------------------------------ ablation ------------------------------


def test_aggregate_trace_entries_and_accept_reject():
    entries = [
        {"rule_id": "head.solid_wz", "target": "head", "page": 0, "cell": 3,
         "passed": True, "rescue": True, "budget_per_page": 10, "truth": "tp",
         "accepted": True},
        {"rule_id": "head.solid_wz", "target": "head", "page": 0, "cell": 4,
         "passed": True, "rescue": True, "truth": "fp", "accepted": True},
        {"rule_id": "head.solid_wz", "target": "head", "page": 1, "cell": 5,
         "passed": False, "truth": "fn", "accepted": False},
    ]
    rules = ablation.aggregate_trace_entries(entries)
    rule = rules["head.solid_wz"]
    assert rule["attempts"] == 3
    assert rule["hits"] == 2
    assert rule["hit_rate"] == pytest.approx(2 / 3)
    assert rule["pages"] == [0, 1]
    assert rule["page_count"] == 2
    assert rule["cell_count"] == 3
    assert rule["budget_per_page"] == 10
    assert rule["budget_total_observed"] == 20
    ar = ablation._accept_reject(entries)
    assert ar["executed"] is True
    assert ar["before"] == {"tp": 1, "fp": 1, "fn": 1}
    # tp 被翻 reject 后转为漏检；被翻 reject 的 fp 只减少 fp；原本未接受的 fn 保持不变。
    assert ar["after"] == {"tp": 0, "fp": 0, "fn": 2}
    assert ar["delta"] == {"tp": -1, "fp": -1, "fn": 1}


def test_aggregate_rule_table_row():
    entries = [{"rule_id": "rest.wzncc", "target": "rest", "attempts": 5,
                "hits": 2, "pages": [0, 1], "cells": 4, "budget_per_page": 3}]
    rules = ablation.aggregate_trace_entries(entries)
    assert rules["rest.wzncc"]["attempts"] == 5
    assert rules["rest.wzncc"]["hits"] == 2
    assert rules["rest.wzncc"]["page_count"] == 2
    assert rules["rest.wzncc"]["cell_count"] == 4
    assert rules["rest.wzncc"]["budget_total_observed"] == 6


def test_scan_dump_and_ablation_unavailable(tmp_path):
    dump = tmp_path / "dump"
    (dump / "staff").mkdir(parents=True)
    (dump / "skeleton").mkdir(parents=True)
    (dump / "measure").mkdir(parents=True)
    (dump / "skeleton" / "skeleton.json").write_text(json.dumps({
        "systems": [{"index": 0, "page": 0}, {"index": 1, "page": 1}],
        "measures": [{"index": 3, "system": 1}],
    }), encoding="utf-8")
    (dump / "staff" / "staff.json").write_text(json.dumps({"cells": [
        {"index": 3, "evidence": [
            {"kind": "notehead_score", "label": "raw=0.60 wz=0.58"}]},
    ]}), encoding="utf-8")
    probe = ablation.scan_dump(dump)
    assert probe["rescue_evidence"]["evidence_count"] == 1
    assert probe["rescue_evidence"]["cells"] == 1
    assert probe["rescue_evidence"]["pages"] == [1]
    assert probe["trace_files"] == []
    baseline = {"dev": [{"unit": "synthetic_unit", "split": "dev",
                         "out_dir": str(tmp_path), "scores": {
                             "measure": {"rest_ablation": "unavailable (no-op)"},
                             "staff": {"values": {"head_matched": 1}}}}],
                "holdout": []}
    result = ablation.run_ablation(baseline=baseline, out_root=tmp_path, verbose=False)
    assert result["status"] == "unavailable"
    assert result["executed"] is False
    assert result["trace_presence"]["present"] is False
    assert result["rescue_markers_observed"]["total_evidence_count"] == 1
    assert result["rest_ablation"]["values"]["synthetic_unit"] == "unavailable (no-op)"
    assert result["accept_reject_tp_fp_fn"]["executed"] is False
    assert result["budget"]["executed"] is False


def test_b6_trace_tables_pages_and_hit_semantics(tmp_path):
    """B6 dump：cells[].decision_trace[] 自动发现；page 回填；hits=passed&&accepted。"""
    dump = tmp_path / "unit" / "dump"
    for sub in ("staff", "measure", "skeleton"):
        (dump / sub).mkdir(parents=True)
    (dump / "skeleton" / "skeleton.json").write_text(json.dumps({
        "systems": [{"index": 0, "page": 0}, {"index": 1, "page": 1}],
        "measures": [{"index": 1, "page": 0}, {"index": 2, "page": 1}],
    }), encoding="utf-8")

    def entry(rule_id, *, passed, accepted, page=-1, cell=1):
        return {"rule_id": rule_id, "rule": "synthetic", "scope": "head",
                "target": "notehead.filled", "evidence": "weighted_zncc",
                "rescue_kind": "wzncc", "score": 0.5, "threshold": 0.68,
                "passed": passed, "accepted": accepted,
                "reason": "synthetic_reason", "cell": cell, "page": page}
    head = {"schema_version": 1, "layer": "measure", "scope": "head", "cells": [
        {"index": 1, "decision_trace": [
            entry("head.rescue.solid_wzncc", passed=False, accepted=False),
            dict(entry("head.override.offstaff_tolerance", passed=True, accepted=True),
                 rescue_kind="off_staff_tolerance"),
        ]},
        {"index": 2, "decision_trace": [
            entry("head.rescue.solid_interior", passed=True, accepted=False, cell=2),
        ]},
    ]}
    rest = {"schema_version": 1, "layer": "measure", "scope": "rest", "cells": [
        {"index": 2, "decision_trace": [
            dict(entry("rest.template.extra_hook_gate", passed=True, accepted=True, cell=2),
                 scope="rest", target="rest.multi_hook", rescue_kind="hook_gate"),
        ]},
    ]}
    (dump / "staff" / "head_decision_trace.json").write_text(
        json.dumps(head), encoding="utf-8")
    (dump / "measure" / "rest_decision_trace.json").write_text(
        json.dumps(rest), encoding="utf-8")
    unit = tmp_path / "unit"
    baseline_payload = {"dev": [{
        "unit": "synthetic_unit", "split": "dev", "out_dir": str(unit),
        "scores": {"measure": {}, "staff": {"status": "pass",
                                            "values": {"head_matched": 1}}}}],
        "holdout": []}
    result = ablation.run_ablation(baseline=baseline_payload, out_root=tmp_path,
                                   verbose=False)
    assert result["status"] == "executed" and result["executed"] is True
    assert result["trace_presence"]["trace_file_count"] == 2
    rules = result["rules"]
    wzncc = rules["head.rescue.solid_wzncc"]
    assert (wzncc["attempts"], wzncc["passed"], wzncc["accepted"], wzncc["hits"]) == (
        1, 0, 0, 0)
    assert wzncc["pages"] == [0] and wzncc["kind"] == "rescue"
    override = rules["head.override.offstaff_tolerance"]
    assert (override["attempts"], override["hits"], override["hit_rate"]) == (1, 1, 1.0)
    assert override["kind"] == "override"
    interior = rules["head.rescue.solid_interior"]
    # passed=true 但 accepted=false：不是 hit，单列 passed_not_accepted。
    assert (interior["passed"], interior["accepted"], interior["hits"]) == (1, 0, 0)
    assert interior["passed_not_accepted"] == 1
    assert interior["pages"] == [1]
    gate = rules["rest.template.extra_hook_gate"]
    assert (gate["attempts"], gate["hits"], gate["kind"]) == (1, 1, "gate")
    assert gate["pages"] == [1]
    assert "head.rescue.hollow_gate" not in rules  # 不补缺失规则
    unit_rules = result["rules_by_unit"]["synthetic_unit"]
    assert set(unit_rules) == set(rules)
    pages = {row["page"]: row for row in result["per_page"]["synthetic_unit"]}
    assert pages[0]["attempts"] == 2 and pages[0]["hits"] == 1
    assert pages[1]["attempts"] == 2 and pages[1]["hits"] == 1
    assert pages[0]["rules"]["head.rescue.solid_wzncc"]["attempts"] == 1
    assert result["units"]["synthetic_unit"]["trace_unknown_page_entries"] == 0
    # B6 无逐候选 truth 标签、无显式预算：如实 not_computed / not_declared。
    assert result["accept_reject_tp_fp_fn"]["executed"] is False
    assert result["accept_reject_tp_fp_fn"]["tp"] is None
    assert result["budget"]["executed"] is False
    assert result["budget"]["budget_status"] == "not_declared"
    assert all(rule["budget_per_page"] is None for rule in rules.values())


def test_b6_rule_budgets_declared_from_trace(tmp_path):
    """B6-2：trace 顶层 rule_budgets → declared；enforced=false；per-rule 预算挂到规则。"""
    dump = tmp_path / "unit" / "dump"
    for sub in ("staff", "measure", "skeleton"):
        (dump / sub).mkdir(parents=True)
    (dump / "skeleton" / "skeleton.json").write_text(json.dumps({
        "systems": [{"index": 0, "page": 0}],
        "measures": [{"index": 1, "page": 0}],
    }), encoding="utf-8")
    entry = {"rule_id": "head.rescue.solid_interior", "rule": "interior", "scope": "head",
             "target": "notehead.filled", "evidence": "ellipse_interior_ink",
             "rescue_kind": "interior_ink", "score": 0.9, "threshold": 0.85,
             "passed": True, "accepted": True, "reason": "raw_and_interior_rescue_passed",
             "cell": 1, "page": -1}
    (dump / "staff" / "head_decision_trace.json").write_text(json.dumps({
        "schema_version": 1, "layer": "measure", "scope": "head",
        "rule_budgets": [{"rule_id": "head.rescue.solid_interior", "budget_per_page": 7,
                          "budget_source": "observed_max(test)", "enforced": False}],
        "cells": [{"index": 1, "decision_trace": [entry]}],
    }), encoding="utf-8")
    baseline_payload = {"dev": [{
        "unit": "synthetic_unit", "split": "dev", "out_dir": str(tmp_path / "unit"),
        "scores": {"measure": {}, "staff": {"status": "pass",
                                            "values": {"head_matched": 1}}}}],
        "holdout": []}
    result = ablation.run_ablation(baseline=baseline_payload, out_root=tmp_path,
                                   verbose=False)
    rule = result["rules"]["head.rescue.solid_interior"]
    assert rule["budget_status"] == "declared"
    assert rule["budget_per_page"] == 7 and rule["budget_source"] == "observed_max(test)"
    assert rule["enforced"] is False and rule["budget_total_observed"] == 7
    assert result["budget"]["executed"] is True
    assert result["budget"]["budget_status"] == "declared"
    assert result["budget"]["enforced"] is False
    assert result["budget"]["declared_rules"] == ["head.rescue.solid_interior"]
    assert result["budget"]["budget_source"] == "observed_max(test)"
    assert result["rules_by_unit"]["synthetic_unit"]["head.rescue.solid_interior"][
        "budget_status"] == "declared"


def test_baseline_parser_allows_empty_holdout_units():
    parser = baseline.build_parser()
    assert parser.parse_args(["--holdout-units"]).holdout_units == []
    assert len(parser.parse_args([]).holdout_units) == 3


def test_perturb_parser_allows_empty_staff_and_holdout_units():
    import perturb

    parser = perturb.build_parser()
    parsed = parser.parse_args(["--staff-units", "--holdout-units"])
    assert parsed.staff_units == []
    assert parsed.holdout_units == []
    default = parser.parse_args([])
    assert default.staff_units == ["staff_gallery"]
    assert default.holdout_units == ["da_shi_sui_xiong_kou"]
    assert len(default.units) == 4


def test_ablation_consumes_explicit_trace(tmp_path):
    trace = tmp_path / "decision_trace.json"
    trace.write_text(json.dumps({"rules": [
        {"rule_id": "head.solid_wz", "target": "head", "page": 0, "cell": 3,
         "passed": True, "rescue": True, "budget_per_page": 4, "truth": "tp",
         "accepted": True},
    ]}), encoding="utf-8")
    baseline = {"dev": [], "holdout": []}
    result = ablation.run_ablation(baseline=baseline, out_root=tmp_path,
                                   traces=[str(trace)], verbose=False)
    assert result["status"] == "executed"
    assert result["rules"]["head.solid_wz"]["hits"] == 1
    assert result["accept_reject_tp_fp_fn"]["executed"] is True
    assert result["accept_reject_tp_fp_fn"]["before"]["tp"] == 1


# ------------------------------ transforms ------------------------------


def _dot_image(mode="RGB"):
    image = Image.new(mode, (64, 48), (255, 255, 255) if mode == "RGB" else 255)
    fill = (0, 0, 0) if mode == "RGB" else 0
    ImageDraw.Draw(image).rectangle((20, 10, 24, 14), fill=fill)
    return image


def test_shift_and_crop_geometry():
    image = _dot_image()
    x_shifted, _ = transform.apply_condition(
        image, transform.CONDITION_BY_NAME["shift_x_p8"], seed=1, unit_id="t", page_index=0)
    assert x_shifted.size == image.size
    xs = np.where(np.asarray(x_shifted.convert("L")) < 128)[1]
    assert round(float(xs.mean())) == 30  # 原 centroid 22，右移 8
    y_shifted, _ = transform.apply_condition(
        image, transform.CONDITION_BY_NAME["shift_y_p8"], seed=1, unit_id="t", page_index=0)
    ys = np.where(np.asarray(y_shifted.convert("L")) < 128)[0]
    assert round(float(ys.mean())) == 20  # 原 centroid 12，下移 8
    cropped, _ = transform.apply_condition(
        image, transform.CONDITION_BY_NAME["crop_in_2px"], seed=1, unit_id="t", page_index=0)
    assert cropped.size == (60, 44)
    padded, _ = transform.apply_condition(
        image, transform.CONDITION_BY_NAME["crop_out_2px"], seed=1, unit_id="t", page_index=0)
    assert padded.size == (68, 52)
    scaled, _ = transform.apply_condition(
        image, transform.CONDITION_BY_NAME["scale_070"], seed=1, unit_id="t", page_index=0)
    assert scaled.size == (45, 34)


def test_noise_is_deterministic_per_seed_and_page():
    image = _dot_image()
    cond = transform.CONDITION_BY_NAME["noise_sigma8"]
    a, _ = transform.apply_condition(image, cond, seed=SEED, unit_id="u", page_index=0)
    b, _ = transform.apply_condition(image, cond, seed=SEED, unit_id="u", page_index=0)
    c, _ = transform.apply_condition(image, cond, seed=SEED, unit_id="u", page_index=1)
    assert np.array_equal(np.asarray(a), np.asarray(b))
    assert not np.array_equal(np.asarray(a), np.asarray(c))
    assert not np.array_equal(np.asarray(a), np.asarray(image))


def test_generate_condition_inputs_preserves_source(tmp_path):
    images_dir = tmp_path / "images"
    images_dir.mkdir()
    source = images_dir / "page_001.png"
    _dot_image("RGBA").convert("RGBA").save(source)
    before = source.read_bytes()
    unit = type("U", (), {"unit_id": "toy", "images": [source]})()
    dest = tmp_path / "derived" / "noise_sigma8"
    first = transform.generate_condition_inputs(unit, "noise_sigma8", dest, seed=SEED)
    second = transform.generate_condition_inputs(unit, "noise_sigma8", dest, seed=SEED)
    assert source.read_bytes() == before
    assert first["inputs"][0]["output_sha256"] == second["inputs"][0]["output_sha256"]
    assert first["inputs"][0]["source_sha256"] != first["inputs"][0]["output_sha256"]
    assert Path(first["images"][0]).is_file()
    baseline = transform.generate_condition_inputs(unit, "baseline", dest, seed=SEED)
    assert baseline["images"] == [str(source)]
    assert baseline["inputs"][0]["source_sha256"] == baseline["inputs"][0]["output_sha256"]


def test_jpeg_condition_writes_jpg(tmp_path):
    source = tmp_path / "page_001.png"
    _dot_image("RGB").save(source)
    unit = type("U", (), {"unit_id": "toy", "images": [source]})()
    result = transform.generate_condition_inputs(
        unit, "jpeg_q50", tmp_path / "derived" / "jpeg_q50", seed=SEED)
    output = Path(result["images"][0])
    assert output.suffix == ".jpg"
    with Image.open(output) as opened:
        assert opened.size == (64, 48)
    assert result["inputs"][0]["source_sha256"] == transform.sha256_file(source)


def test_condition_names_and_geometry_flags():
    names = [item["name"] for item in transform.CONDITIONS]
    assert len(names) == len(set(names)) == 20
    assert names[0] == "baseline"
    for required in ("scale_070", "scale_140", "rotate_p2deg", "rotate_m2deg",
                     "brightness_m10", "brightness_p10", "contrast_m10", "contrast_p10",
                     "noise_sigma8", "crop_in_2px", "crop_out_2px", "shift_x_p8",
                     "jpeg_q80", "jpeg_q50", "screenshot_070_q70"):
        assert required in transform.CONDITION_BY_NAME
    for name in ("brightness_m10", "contrast_p10", "noise_sigma8", "jpeg_q50"):
        assert transform.CONDITION_BY_NAME[name]["geometry_preserving"] is True
    for name in ("scale_070", "rotate_p2deg", "crop_in_2px", "shift_x_p8"):
        assert transform.CONDITION_BY_NAME[name]["geometry_preserving"] is False
    assert "screenshot_070_q70" not in transform.PHOTOMETRIC_CONDITION_NAMES
    assert "baseline" in transform.PHOTOMETRIC_CONDITION_NAMES


# ------------------------------ CAL-1 多尺度网格 ------------------------------


def test_multiscale_grid_plan_is_fixed_and_covers_required_matrices():
    core = multiscale_grid.plan_grid("core")
    full = multiscale_grid.plan_grid("full")
    assert len(core) == 66 and len(full) == 156
    assert [s["name"] for s in multiscale_grid.GRID_SUITES if s["scope"] == "core"] == [
        "V_rotate_x_scale", "P_rotate_x_scale", "V_noise_x_scale",
    ]
    from collections import Counter

    core_counts = Counter(task["suite"] for task in core)
    assert core_counts == {
        "V_rotate_x_scale": 18, "P_rotate_x_scale": 36, "V_noise_x_scale": 12,
    }
    full_counts = Counter(task["suite"] for task in full)
    for name in ("V_contrast_x_scale", "V_jpeg_x_scale", "V_screenshot_x_scale",
                 "V_dpi_x_scale", "P_jpeg_x_scale", "P_contrast_x_scale"):
        assert name in full_counts
    # 固定轴：scale 0.70/1.00/1.40；rotation ±2°/0；noise σ8/15
    for task in core:
        if task["suite"].endswith("rotate_x_scale"):
            assert set(task["axes"]) == {"rotation", "scale"}
            assert task["axes"]["rotation"] in (-2.0, 0.0, 2.0)
            assert task["axes"]["scale"] in (0.70, 1.00, 1.40)
        else:
            assert task["axes"]["noise_sigma"] in (8.0, 15.0)
            assert task["axes"]["scale"] in (0.70, 1.00, 1.40)
    # 同一 (suite, unit, cell) 唯一，顺序稳定
    keys = [(t["suite"], t["unit"], t["cell"]) for t in core]
    assert len(keys) == len(set(keys))
    assert keys == [(t["suite"], t["unit"], t["cell"]) for t in multiscale_grid.plan_grid("core")]


def test_multiscale_grid_geometry_identity_flags():
    tasks = {t["cell"]: t for t in multiscale_grid.expand_suite(
        multiscale_grid.SUITE_BY_NAME["P_rotate_x_scale"], ["kletka"])}
    assert tasks["rot-0_scale-1.00"]["identity"] is True
    assert tasks["rot-0_scale-1.00"]["geometry_preserving"] is True
    assert tasks["rot-0_scale-0.70"]["geometry_preserving"] is False
    assert tasks["rot-p2_scale-1.00"]["geometry_preserving"] is False
    assert tasks["rot-p2_scale-1.40"]["identity"] is False
    noise_tasks = {t["cell"]: t for t in multiscale_grid.expand_suite(
        multiscale_grid.SUITE_BY_NAME["V_noise_x_scale"], ["hanabi"])}
    assert noise_tasks["noise-sigma8_scale-1.00"]["geometry_preserving"] is True
    assert noise_tasks["noise-sigma8_scale-1.00"]["identity"] is False
    assert noise_tasks["noise-sigma15_scale-0.70"]["geometry_preserving"] is False


def _grid_unit(tmp_path):
    images_dir = tmp_path / "images"
    images_dir.mkdir()
    source = images_dir / "page_001.png"
    _dot_image("RGB").save(source)
    return type("U", (), {"unit_id": "toy", "images": [source]})(), source


def test_multiscale_grid_generate_is_deterministic_and_preserves_source(tmp_path):
    unit, source = _grid_unit(tmp_path)
    before = source.read_bytes()
    tasks = multiscale_grid.expand_suite(
        multiscale_grid.SUITE_BY_NAME["P_rotate_x_scale"], ["kletka"])
    by_cell = {task["cell"]: task for task in tasks}
    first = multiscale_grid.generate_grid_inputs(
        unit, by_cell["rot-p2_scale-0.70"], tmp_path / "a" / "rot", seed=SEED)
    second = multiscale_grid.generate_grid_inputs(
        unit, by_cell["rot-p2_scale-0.70"], tmp_path / "a" / "rot", seed=SEED)
    assert source.read_bytes() == before
    assert first["inputs"][0]["output_sha256"] == second["inputs"][0]["output_sha256"]
    assert first["inputs"][0]["source_sha256"] != first["inputs"][0]["output_sha256"]
    with Image.open(first["images"][0]) as opened:
        assert opened.size == (45, 34)  # 64x48 → rotate(-2°) 同尺寸 → ×0.70
    noise = multiscale_grid.generate_grid_inputs(
        unit, next(t for t in multiscale_grid.expand_suite(
            multiscale_grid.SUITE_BY_NAME["V_noise_x_scale"], ["hanabi"])
            if t["cell"] == "noise-sigma8_scale-1.40"),
        tmp_path / "a" / "noise", seed=SEED)
    with Image.open(noise["images"][0]) as opened:
        assert opened.size == (90, 67)
    # 同一噪声 cell 确定性（种子由 SEED|unit|page|step_name 派生）
    again = multiscale_grid.generate_grid_inputs(
        unit, next(t for t in multiscale_grid.expand_suite(
            multiscale_grid.SUITE_BY_NAME["V_noise_x_scale"], ["hanabi"])
            if t["cell"] == "noise-sigma8_scale-1.40"),
        tmp_path / "a" / "noise2", seed=SEED)
    assert noise["inputs"][0]["output_sha256"] == again["inputs"][0]["output_sha256"]


def test_multiscale_grid_summary_is_compact_and_aggregates():
    records = []
    for cell, f1, exit_code, staff, failed in (
        ("rot-0_scale-1.00", 1.0, 0, "pass", False),
        ("rot-p2_scale-0.70", 0.8, 0, "skipped", False),
        ("rot-p2_scale-1.00", 0.8, 0, None, True),
        ("rot-m2_scale-1.40", None, 1, None, False),
    ):
        records.append({
            "suite": "P_rotate_x_scale", "unit": "kletka", "cell": cell,
            "identity": cell == "rot-0_scale-1.00",
            "run": {"exit_code": exit_code, "timed_out": False},
            "scores": {
                "dump": {"skeleton": exit_code == 0},
                "measure": {
                    "available": f1 is not None,
                    "content_status": "fail" if failed else ("pass" if f1 is not None else "fail"),
                    "tab": {"f1": f1} if f1 is not None else None,
                    "gate_failures": ["tab_note_f1"] if (failed or f1 is None) else [],
                },
                "staff": {"status": staff} if staff else None,
                "audit": {"summary": {"unexplained_ink_rate": 0.02}},
            },
        })
    result = {
        "generated_at": "t", "seed": SEED, "git": {}, "exe": {}, "thresholds": {},
        "parameters": {}, "records": records,
    }
    summary = multiscale_grid.build_summary(result)
    assert summary["kind"] == "cal1_multiscale_grid_summary"
    assert summary["totals"] == {"runs": 4, "crashes": 1, "gate_failures": 1}
    suite = summary["suites"]["P_rotate_x_scale"]
    assert suite["runs"] == 4
    assert suite["tab_f1"]["n"] == 3 and suite["tab_f1"]["median"] == 0.8
    assert suite["tab_f1"]["min"] == 0.8 and suite["tab_f1"]["max"] == 1.0
    assert suite["staff_status"] == {"pass": 1, "skipped": 1}
    assert suite["identity_cells"] == ["rot-0_scale-1.00"]
    assert len(summary["suites"]) == 1


def test_multiscale_grid_plan_only_cli(capsys):
    assert multiscale_grid.main(["--plan-only", "--suite", "core"]) == 0
    payload = json.loads(capsys.readouterr().out)
    assert payload["runs"] == 66
    assert payload["kind"] == "cal1_multiscale_grid_plan"


# ------------------------------ C1 holdout 就绪度审计 ------------------------------


def _write_manifest(unit: Path, *, unit_id: str, cls: str, truth: dict | None,
                    staff: bool = False, expected: bool = False) -> None:
    unit.mkdir(parents=True, exist_ok=True)
    (unit / "images").mkdir(exist_ok=True)
    manifest = {
        "schema_version": 1, "id": unit_id, "display_name": unit_id, "class": cls,
        "instrument": "bass", "source": {"kind": "scan", "origin_name": unit_id,
                                         "license": "internal-only"},
        "images": ["images/page_001.png"], "truth": truth,
    }
    if staff:
        manifest["staff_truth"] = {"truth": "truth/staff_symbols_truth.json"}
        (unit / "truth").mkdir(exist_ok=True)
        (unit / "truth" / "staff_symbols_truth.json").write_text("{}", encoding="utf-8")
    if expected:
        (unit / "expected").mkdir(exist_ok=True)
        (unit / "expected" / "measure.json").write_text("{}", encoding="utf-8")
    (unit / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")


def _gp5(unit: Path, name: str) -> None:
    (unit / "truth").mkdir(exist_ok=True)
    (unit / "truth" / name).write_bytes(b"\x18FICHIER GUITAR PRO v5.10\x00\x00")


def test_holdout_audit_counts_only_true_gp5_holdout(tmp_path):
    root = tmp_path / "repo"
    assessment = root / "assessment"
    p1 = assessment / "P" / "p1"
    _write_manifest(p1, unit_id="p1", cls="P", truth={"type": "gp5", "path": "truth/p1.gp5"})
    _gp5(p1, "p1.gp5")
    p2 = assessment / "P" / "p2"
    _write_manifest(p2, unit_id="p2", cls="P", truth={"type": "gp5", "path": "truth/p2.gp5"})
    _gp5(p2, "p2.gp5")
    v1 = assessment / "V" / "v1"
    _write_manifest(v1, unit_id="v1", cls="V", truth=None)
    (v1 / "truth").mkdir(exist_ok=True)
    (v1 / "truth" / "audit_truth.json").write_text("{}", encoding="utf-8")
    bad = assessment / "S" / "s_bad"
    _write_manifest(bad, unit_id="s_bad", cls="S", truth={"type": "gp5", "path": "truth/s.gp5"})
    (bad / "truth").mkdir(exist_ok=True)
    (bad / "truth" / "s.gp5").write_bytes(b"not a gp5")

    result = holdout_audit.scan_holdout(
        root, holdout_units=("p1", "p2", "v1", "s_bad"), dev_units=())
    assert result["counts"] == {"P": 2, "V": 0, "S": 0}
    assert result["deficit"] == {"P": 0, "V": 1, "S": 1}
    assert result["satisfied"] is False
    v1_row = next(item for item in result["holdout_units"] if item["unit"] == "v1")
    assert v1_row["has_gp5_truth"] is False
    assert v1_row["audit_truth"] is True and v1_row["stitch_truth"] is False
    bad_row = next(item for item in result["units"] if item["unit"] == "s_bad")
    assert bad_row["has_gp5_truth"] is False
    text = holdout_audit.render_text(result)
    assert "P=2/2 V=0/1 S=0/1 satisfied=False" in text

    # 补齐 V≥1、S≥1（真 GP5 + staff/expected）→ satisfied；dev GP5 单元不计入 holdout
    v2 = assessment / "V" / "v2"
    _write_manifest(
        v2, unit_id="v2", cls="V",
        truth={"type": "gp5", "path": "truth/v2.gp5"}, staff=True, expected=True)
    _gp5(v2, "v2.gp5")
    s1 = assessment / "S" / "s1"
    _write_manifest(s1, unit_id="s1", cls="S", truth={"type": "gp5", "path": "truth/s1.gp5"})
    _gp5(s1, "s1.gp5")
    dev = assessment / "P" / "dev1"
    _write_manifest(dev, unit_id="dev1", cls="P", truth={"type": "gp5", "path": "truth/d.gp5"},
                    staff=True, expected=True)
    _gp5(dev, "d.gp5")
    result = holdout_audit.scan_holdout(
        root, holdout_units=("p1", "p2", "v1", "s_bad", "v2", "s1"), dev_units=("dev1",))
    assert result["counts"] == {"P": 2, "V": 1, "S": 1}
    assert result["satisfied"] is True
    assert result["dev_gp5_units"] == ["dev1"]
    assert "satisfied=True" in holdout_audit.render_text(result)


# ------------------------------ report ------------------------------


def test_render_report_on_minimal_results(tmp_path):
    for name, payload in {
        "baseline.json": {"dev": [], "holdout": [], "exe": {}, "git": {}, "seed": SEED},
        "perturbation.json": {"records": [], "summary": {
            "records": 0, "units": [], "conditions_used": [], "crashes": [],
            "gate_failures": [], "baseline_consistency": {"consistent": True}}},
        "loo.json": {"baseline": {}, "holdout": {}},
        "sensitivity.json": {"gates": {}, "self_check": {
            "composite_at_1.0_matches_content_status": True, "mismatches": []},
            "algorithm_thresholds": {"items": [], "status": "listed_not_measured"}},
        "ablation.json": {"status": "unavailable", "executed": False},
    }.items():
        (tmp_path / name).write_text(json.dumps(payload), encoding="utf-8")
    text = report.render_report(tmp_path)
    assert "# C3 pilot 输出摘要" in text
    assert "## 1. Baseline" in text
    assert "## 2. 扰动/OOD" in text
    assert "## 5. 消融" in text


def test_render_report_renders_b6_ablation(tmp_path):
    rule = {"rule_id": "head.override.offstaff_tolerance", "scope": "head",
            "target": "notehead.filled", "kind": "override", "attempts": 2,
            "hits": 1, "hit_rate": 0.5, "passed": 1, "accepted": 1,
            "passed_not_accepted": 0, "page_count": 1, "hit_page_count": 1,
            "budget_per_page": None, "score_min": 0.78, "score_max": 0.88,
            "thresholds": [0.78], "reasons": {"offstaff_tolerance_expanded": 1}}
    payload = {
        "status": "executed", "executed": True,
        "exe": {"sha256": "f" * 64}, "baseline": "baseline_b6.json",
        "baseline_sha256": "a" * 64,
        "trace_presence": {"trace_file_count": 2},
        "units": {"u": {"split": "dev", "has_staff_truth": True,
                        "trace_entry_count": 2, "trace_hits": 1,
                        "trace_pages": [0]}},
        "rules": {"head.override.offstaff_tolerance": rule},
        "rules_by_unit": {"u": {"head.override.offstaff_tolerance": rule}},
        "per_page": {"u": [{"page": 0, "attempts": 2, "hits": 1,
                            "rescue_attempts": 1, "rescue_hits": 0,
                            "override_attempts": 1, "override_hits": 1,
                            "gate_attempts": 0, "gate_hits": 0}]},
        "accept_reject_tp_fp_fn": {"executed": False, "reason": "no truth"},
        "budget": {"executed": False, "budget_status": "not_declared",
                   "reason": "no budget"},
        "rest_ablation": {"status": "unavailable", "reason": "single variant"},
    }
    (tmp_path / "ablation_b6.json").write_text(json.dumps(payload), encoding="utf-8")
    text = report.render_report(tmp_path)
    assert "### 5.2 B6 trace 消融复跑" in text
    assert "head.override.offstaff_tolerance" in text
    assert "accept→reject TP/FP/FN：executed=False" in text
    assert "budget_status=not_declared" in text


def test_render_report_renders_full_perturbation(tmp_path):
    """全量扰动章节：覆盖矩阵、F1 均值/最差、旋转核对、staff/holdout/门失败。"""

    def measure_record(unit, condition, f1=1.0, status="pass", exit_code=0,
                       staff_status="skipped", head=(0, 0)):
        record = {
            "unit": unit, "condition": condition, "role": "dev_measure",
            "run": {"exit_code": exit_code},
            "scores": {
                "measure": {"available": True, "content_status": status,
                            "tab": {"f1": f1}},
                "staff": {"status": staff_status, "values": {
                    "head_matched": head[0], "head_expected": head[1],
                    "hollow_matched": 0, "hollow_expected": 0}},
            },
        }
        return record

    full = {
        "schema_version": 1, "kind": "c3_perturbation", "seed": 20261214,
        "git": {"head": "a" * 40, "dirty": False},
        "exe": {"path": "build/ninja/src/cli/aiaomr.exe", "sha256": "b" * 64,
                "mtime": "2026-12-16T02:09:27", "size": 1},
        "exe_stable": True, "libraries": {"python": "3.10"},
        "thresholds": {"sha256": "c" * 64},
        "parameters": {
            "measure_units": ["u1"], "staff_units": ["s1"], "holdout_units": [],
            "dev_conditions": ["baseline", "rotate_p2deg", "scale_140"],
            "staff_conditions": ["baseline", "contrast_p10"],
            "holdout_conditions": [],
        },
        "conditions": [
            {"name": "baseline", "family": "baseline"},
            {"name": "rotate_p2deg", "family": "rotation"},
            {"name": "scale_140", "family": "scale"},
        ],
        "records": [
            measure_record("u1", "baseline", 1.0, "pass", 0, "pass", (10, 10)),
            measure_record("u1", "rotate_p2deg", 1.0, "pass", 0, "skipped"),
            measure_record("u1", "scale_140", 0.9, "fail", 0, "skipped"),
            {"unit": "s1", "condition": "baseline", "role": "dev_staff",
             "run": {"exit_code": 0},
             "scores": {"staff": {"status": "pass", "values": {
                 "head_matched": 5, "head_expected": 5, "head_extra": 0,
                 "hollow_matched": 1, "hollow_expected": 1,
                 "counts_mismatch_bars": 0, "accidental_failed": 0}},
                 "audit": {"summary": {"unexplained_ink_rate": 0.01}}}},
            {"unit": "s1", "condition": "contrast_p10", "role": "dev_staff",
             "run": {"exit_code": 0},
             "scores": {"staff": {"status": "fail", "values": {
                 "head_matched": 4, "head_expected": 5, "head_extra": 0,
                 "hollow_matched": 0, "hollow_expected": 1,
                 "counts_mismatch_bars": 1, "accidental_failed": 0}},
                 "audit": {"summary": {"unexplained_ink_rate": 0.02}}}},
        ],
        "summary": {
            "records": 5, "units": ["s1", "u1"], "conditions_used": [],
            "crashes": [],
            "gate_failures": [
                {"unit": "u1", "condition": "scale_140", "role": "dev_measure",
                 "reasons": ["measure_gate: rest_glyph_f1"]},
                {"unit": "s1", "condition": "contrast_p10", "role": "dev_staff",
                 "reasons": ["staff_truth"]},
            ],
            "baseline_consistency": {"consistent": True, "compared_units": ["u1"],
                                     "mismatches": []},
        },
        "partial": False,
    }
    (tmp_path / "perturbation_full.json").write_text(json.dumps(full), encoding="utf-8")
    text = report.render_report(tmp_path)
    assert "## 7. 全量扰动续跑" in text
    assert "### 7.2 覆盖" in text
    assert "### 7.8 旋转 ±2° 修复核对" in text
    assert "1/1" in text
    assert "0.900" in text and "0.950" in text
    assert "scale_140" in text and "staff_truth" in text
    assert "### 7.6 staff_gallery" in text
    assert "contrast_p10" in text
    assert "before (旧 exe)" in text


def test_cli_command_forces_stub_replay_per_class():
    """协议命令必须显式 stub 回放（离线），不得默认 deepseek。"""
    from common import STUB_ROOT, UnitInfo, cli_command

    for cls in ("P", "V", "S"):
        unit = UnitInfo(
            unit_id="synthetic_unit", cls=cls,
            path=Path("assessment") / cls / "synthetic_unit",
            manifest={}, images=[Path("assessment") / cls / "synthetic_unit" / "images" / "p.png"])
        cmd = cli_command(unit, unit.images, Path("build/tmp/c3/synthetic"),
                          exe=Path("aiaomr.exe"))
        assert cmd[cmd.index("--provider") + 1] == "stub"
        assert "deepseek" not in cmd
        stub = Path(cmd[cmd.index("--stub-path") + 1])
        assert stub.resolve() == (STUB_ROOT / cls).resolve()
        assert stub.is_dir()
        assert cmd[cmd.index("--class") + 1] == cls
        assert "--until" in cmd and cmd[cmd.index("--until") + 1] == "measure"

    bad = UnitInfo(unit_id="x", cls="X", path=Path("assessment/X/x"), manifest={}, images=[])
    with pytest.raises(ValueError):
        cli_command(bad, [], Path("build/tmp/c3/synthetic"), exe=Path("aiaomr.exe"))


def test_rescue_ablation_matrix_and_variant_spec():
    """RESCUE-1 消融矩阵固定：baseline5 + C3 12 代表 + holdout3；default 不注入 env。"""
    assert rescue_ablation.variant_spec("default") == ""
    assert rescue_ablation.variant_spec("all") == "all"
    assert rescue_ablation.variant_spec("head.rescue.solid_interior") == "head.rescue.solid_interior"
    runs = rescue_ablation.matrix_for(rescue_ablation.SUITES)
    assert len(runs) == 5 + 12 + 3
    by_suite = {suite: [r for r in runs if r["suite"] == suite]
                for suite in rescue_ablation.SUITES}
    assert [r["unit"] for r in by_suite["baseline"]] == list(rescue_ablation.BASELINE_UNITS)
    assert [r["unit"] for r in by_suite["holdout"]] == list(rescue_ablation.HOLDOUT_UNITS)
    assert len(by_suite["c3"]) == 12
    assert rescue_ablation.run_key("c3", "kletka", "rotate_p2deg") == "c3/kletka/rotate_p2deg"


def test_rescue_ablation_collect_structure_and_trace(tmp_path):
    """只从 dump 读结构计数：staff 符头/空心、rest 分类/full_bar、trace 聚合。"""
    dump = tmp_path / "dump"
    (dump / "staff").mkdir(parents=True)
    (dump / "measure").mkdir(parents=True)
    (dump / "skeleton").mkdir(parents=True)
    (dump / "staff" / "staff.json").write_text(json.dumps({
        "summary": {"noteheads": 3, "stems": 3, "flags": 0, "cells": 2},
        "cells": [
            {"noteheads": [{"fill": "filled"}, {"fill": "hollow"}]},
            {"noteheads": [{"fill": "filled"}]},
        ],
    }), encoding="utf-8")
    (dump / "measure" / "rests.json").write_text(json.dumps({
        "rests": [
            {"rests": [{"kind": "whole", "full_bar": True}, {"kind": "quarter"}]},
            {"rests": [{"kind": "16th"}]},
        ],
    }), encoding="utf-8")
    (dump / "skeleton" / "skeleton.json").write_text(json.dumps({
        "systems": [{"page": 0}, {"page": 1}], "measures": [{}, {}, {}], "warnings": [{}],
    }), encoding="utf-8")
    (dump / "staff" / "head_decision_trace.json").write_text(json.dumps({
        "cells": [{"index": 1, "decision_trace": [
            {"rule_id": "head.rescue.solid_interior", "passed": True, "accepted": True},
            {"rule_id": "head.rescue.solid_interior", "passed": True, "accepted": False},
            {"rule_id": "head.override.offstaff_tolerance", "passed": True, "accepted": True},
        ]}],
    }), encoding="utf-8")
    (dump / "measure" / "rest_decision_trace.json").write_text(json.dumps({
        "cells": [{"index": 2, "decision_trace": [
            {"rule_id": "rest.template.extra_hook_gate", "passed": True, "accepted": True},
        ]}],
    }), encoding="utf-8")
    counts = rescue_ablation.collect_structure(dump)
    assert counts["staff"]["noteheads"] == 3
    assert counts["staff"]["hollow"] == 1
    assert counts["rests"] == {"total": 3, "by_kind": {"16th": 1, "quarter": 1, "whole": 1},
                               "full_bar": 1}
    assert counts["skeleton"] == {"systems": 2, "measures": 3, "pages": 2, "warnings": 1}
    trace = counts["trace"]
    assert trace["head.rescue.solid_interior"] == {
        "attempts": 2, "passed": 2, "accepted": 1, "hits": 1}
    assert trace["head.override.offstaff_tolerance"]["accepted"] == 1
    assert trace["rest.template.extra_hook_gate"]["hits"] == 1


def test_rescue_ablation_diff_outputs_and_env_strip(tmp_path, monkeypatch):
    """输出差异：dump/GP5 逐字节；purify/report.json 仅计时差异不算；协议 env 会剥离内部开关。"""
    from common import _cli_env

    monkeypatch.setenv("AIAOMR_RESCUE_ABLATION", "all")
    monkeypatch.setenv("AIAOMR_DEBUG_BEAM", "1")
    env = _cli_env()
    assert "AIAOMR_RESCUE_ABLATION" not in env
    assert "AIAOMR_DEBUG_BEAM" not in env

    def write_run(root: Path, noteheads: int, elapsed: int) -> None:
        dump = root / "dump"
        (dump / "purify").mkdir(parents=True)
        (dump / "staff").mkdir(parents=True)
        (dump / "purify" / "report.json").write_text(
            json.dumps({"duration_ms": elapsed, "stage_ms": {"a": elapsed}}), encoding="utf-8")
        (dump / "staff" / "staff.json").write_text(
            json.dumps({"summary": {"noteheads": noteheads}}), encoding="utf-8")
        (root / "song.gp5").write_bytes(b"same-gp5")

    base = tmp_path / "base"
    same = tmp_path / "same"
    changed = tmp_path / "changed"
    write_run(base, 10, 100)
    write_run(same, 10, 999)
    write_run(changed, 9, 100)
    assert rescue_ablation.diff_outputs(base, same)["identical"]
    diff = rescue_ablation.diff_outputs(base, changed)
    assert not diff["identical"]
    assert diff["diff_files"] == ["dump/staff/staff.json"]
