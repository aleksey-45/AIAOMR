"""C4 calibration registry 自测：覆盖/值/单位/rule_id/口径对齐/样本映射/证据/文档同步。

运行：.venv\\Scripts\\python.exe -m pytest tools/tests -q
"""
from __future__ import annotations

import copy
import json
import os
import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path
from typing import Any

import pytest

TOOLS_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = TOOLS_DIR.parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import calibration_registry as cr
import calibration_evidence as ce
import check_calibration_registry as checker
import check_spec_counts as csc

REGISTRY_PATH = REPO_ROOT / "tools" / "calibration_registry.json"
MD_PATH = REPO_ROOT / "docs" / "spec" / "calibration_registry.md"


def _run(script: Path, *args: str, cwd: Path = REPO_ROOT) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ, PYTHONIOENCODING="utf-8")
    return subprocess.run(
        [sys.executable, str(script), *args],
        cwd=cwd,
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )


def _registry() -> dict[str, Any]:
    return json.loads(REGISTRY_PATH.read_text(encoding="utf-8"))


def _write_registry(tmp_path: Path, data: dict[str, Any]) -> Path:
    path = tmp_path / "registry.json"
    path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
    return path


def _run_mutated(
    tmp_path: Path, mutate: Callable[[dict[str, Any]], None]
) -> tuple[list[str], list[str], dict[str, Any]]:
    data = _registry()
    mutate(data)
    return checker.run_checks(REPO_ROOT, registry_path=_write_registry(tmp_path, data))


def _rule(registry: dict[str, Any], rule_id: str) -> dict[str, Any]:
    for section in (
        "threshold_rules",
        "measure_threshold_rules",
        "constexpr_rules",
        "threshold_groups",
        "measure_threshold_groups",
    ):
        for rule in registry[section]:
            if rule["rule_id"] == rule_id:
                return rule
    raise AssertionError(f"rule not found: {rule_id}")


def _copy_data_root(tmp_path: Path) -> Path:
    """只复制 checker 需要的数据文件（src/include/configs/spec/registry），供 --root 漂移测试。"""
    root = tmp_path / "repo"
    shutil.copytree(REPO_ROOT / "src", root / "src")
    shutil.copytree(REPO_ROOT / "include", root / "include")
    (root / "configs").mkdir(parents=True)
    shutil.copy2(REPO_ROOT / "configs" / "skeleton.toml", root / "configs" / "skeleton.toml")
    shutil.copy2(REPO_ROOT / "configs" / "measure.toml", root / "configs" / "measure.toml")
    (root / "docs" / "spec").mkdir(parents=True)
    for name in ("skeleton_spec.md", "calibration_registry.md"):
        shutil.copy2(REPO_ROOT / "docs" / "spec" / name, root / "docs" / "spec" / name)
    (root / "tools").mkdir()
    shutil.copy2(REGISTRY_PATH, root / "tools" / "calibration_registry.json")
    for name in ("calibration_evidence_manifest.json", "px_threshold_manifest.json"):
        shutil.copy2(REPO_ROOT / "tools" / name, root / "tools" / name)
    return root


# ---- 当前树与 CLI 契约 ----


def test_current_tree_passes_with_warnings_only() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--verbose")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    out = proc.stdout
    assert "thresholds: 8 groups / 114 keys (config_exposed=22)" in out
    assert (
        "measure_thresholds: 4 structures / 14 groups / 125 keys "
        "(config_exposed=9, unregistered=1 member/84 values)"
    ) in out
    assert "check_spec_counts: thresholds=114 groups=8 config_options=2 runtime_only=3 keys=24" in out
    inventory = cr.build_inventory(REPO_ROOT)
    mthr = inventory["measure_thresholds"]
    ce = inventory["constexpr"]
    samples = inventory["sample_references"]
    assert (
        f"constexpr: {ce['occurrences']} occurrences / {ce['unique_names']} unique names; "
        f"registered={ce['registered_occurrences']} exempt={ce['exempt_occurrences']}"
    ) in out
    assert (
        f"sample_refs: {samples['lines']} lines; mapped={samples['mapped_lines']} "
        f"({samples['mapped_rule_count']} rules); unmapped={samples['unmapped_lines']}"
    ) in out
    total_rules = (
        inventory["thresholds"]["keys"] + mthr["keys"] + ce["registered_occurrences"]
    )
    registry = cr.load_json(REPO_ROOT / "tools" / "calibration_registry.json")
    calibrated = sum(
        1
        for section in (
            "threshold_rules",
            "measure_threshold_rules",
            "constexpr_rules",
        )
        for rule in registry.get(section, [])
        if (rule.get("evidence") or {}).get("status") == "measured"
    )
    assert f"WARN {total_rules - calibrated}/{total_rules} 条规则缺 measured 分布" in out
    assert f"calibrated={calibrated}" in out
    assert "PASS: calibration registry 覆盖 thresholds 8/8 groups、114/114 keys；measure " \
        "4/4 structures、14/14 groups、125/125 keys" in out
    assert "PASS: calibration registry" in out


def test_strict_evidence_passes_with_frozen_legacy_baseline() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--strict-evidence")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    inventory = cr.build_inventory(REPO_ROOT)
    total_rules = (
        inventory["thresholds"]["keys"]
        + inventory["measure_thresholds"]["keys"]
        + inventory["constexpr"]["registered_occurrences"]
    )
    registry = cr.load_json(REPO_ROOT / "tools" / "calibration_registry.json")
    calibrated = sum(
        1
        for section in (
            "threshold_rules",
            "measure_threshold_rules",
            "constexpr_rules",
        )
        for rule in registry.get(section, [])
        if (rule.get("evidence") or {}).get("status") == "measured"
    )
    assert calibrated > 0  # PX-1 迁移项已带 observed 分布（不再是 0）
    manifest = json.loads(
        (REPO_ROOT / "tools" / "calibration_evidence_manifest.json").read_text(encoding="utf-8")
    )
    budgets = manifest["budgets"]
    assert budgets["calibrated"] == calibrated
    assert (
        f"evidence_admission: measured={calibrated} derived=0 "
        f"legacy={total_rules - calibrated} new_or_changed=0"
    ) in proc.stdout
    assert f"uncalibrated={budgets['uncalibrated']}/{budgets['uncalibrated']}" in proc.stdout
    assert "px_rules=16/16 px_manifest_legacy=61/61 violations=0" in proc.stdout
    assert "FAIL" not in proc.stdout


# ---- CAL-1 证据准入：基线只减不增；新/改规则必须 measured 或显式几何推导 ----


def _manifest() -> dict[str, Any]:
    return json.loads(
        (REPO_ROOT / "tools" / "calibration_evidence_manifest.json").read_text(encoding="utf-8")
    )


def _admission(data: dict[str, Any], **kwargs: Any) -> tuple[list[str], dict[str, Any]]:
    return checker.run_admission_checks(
        data,
        kwargs.get("baseline") or _manifest(),
        px_manifest_path=kwargs.get("px_manifest_path")
        or (REPO_ROOT / "tools" / "px_threshold_manifest.json"),
    )


def _new_rule(**overrides: Any) -> dict[str, Any]:
    rule: dict[str, Any] = {
        "rule_id": "cal.ce.test.newRule",
        "kind": "constexpr",
        "layer": "purify",
        "module": "purify.test",
        "key": "kNewRule",
        "symbol": "kNewRule",
        "source": "src/purify/test.cpp:1",
        "type": "double",
        "default": 0.5,
        "unit": "deg",
        "config_key": None,
        "comment": "",
        "evidence": {
            "status": "none",
            "samples": [],
            "distribution": None,
            "reason": "unit-test",
        },
        "status": "uncalibrated",
        "selection_method": "unrecorded",
        "owner": "unassigned",
        "effective_date": "2026-12-17",
        "code_introduced_date": "unrecorded",
        "repro": "unit-test",
    }
    rule.update(overrides)
    return rule


def test_admission_budget_exceeded_fails(tmp_path: Path) -> None:
    manifest = _manifest()
    manifest["budgets"]["uncalibrated"] = 419
    path = tmp_path / "baseline.json"
    path.write_text(json.dumps(manifest, ensure_ascii=False), encoding="utf-8")
    proc = _run(
        TOOLS_DIR / "check_calibration_registry.py", "--strict-evidence",
        "--evidence-baseline", str(path),
    )
    assert proc.returncode == 1
    assert "FAIL --strict-evidence: 证据预算超出：uncalibrated=420 > 基线 419" in proc.stdout


def test_admission_new_unmeasured_rule_fails_but_derived_passes() -> None:
    data = _registry()
    data["constexpr_rules"].append(_new_rule())
    violations, _ = _admission(data)
    assert any("新/改阈值 cal.ce.test.newRule" in item and "缺 measured 分布或几何推导" in item
               for item in violations), violations

    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(owner="purify", selection_method="geometric: 2*band gap",
                  derivation="2 * band gap (deg)")
    )
    violations, stats = _admission(data)
    assert violations == [], violations
    assert stats["derived_rules"] == 1 and stats["new_or_changed_rules"] == 1


def test_admission_new_comment_only_cannot_be_default_gate() -> None:
    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(
            evidence={"status": "comment_only", "samples": ["hanabi"], "distribution": None,
                      "reason": "仅注释"},
            status="comment_evidence",
            owner="purify",
            selection_method="from comment",
        )
    )
    violations, _ = _admission(data)
    assert any("cal.ce.test.newRule" in item and "comment_only" in item for item in violations), (
        violations
    )


def test_admission_changed_default_requires_re_measurement_or_derivation() -> None:
    data = _registry()
    _rule(data, "cal.th.common.repeat_dot_max_deg")["default"] = 0.81
    violations, _ = _admission(data)
    assert any("cal.th.common.repeat_dot_max_deg" in item
               and "缺 measured 分布或几何推导" in item for item in violations), violations

    _rule(data, "cal.th.common.repeat_dot_max_deg")["derivation"] = "1.0 * staff spacing"
    _rule(data, "cal.th.common.repeat_dot_max_deg")["owner"] = "skeleton"
    _rule(data, "cal.th.common.repeat_dot_max_deg")["selection_method"] = "geometric: 1.0*deg"
    violations, _ = _admission(data)
    assert violations == [], violations


def test_admission_changed_measured_requires_applies_to_default_and_owner() -> None:
    data = _registry()
    rule = _rule(data, "cal.th.common.repeat_dot_max_deg")
    rule["default"] = 0.81
    rule["status"] = "calibrated"
    rule["evidence"] = {
        "status": "measured",
        "samples": ["staff_gallery"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 10},
        "reason": "unit-test",
    }
    rule["owner"] = "skeleton"
    rule["selection_method"] = "measured on staff_gallery"
    violations, _ = _admission(data)
    assert any("measured 证据未锚定当前默认值" in item for item in violations), violations

    rule["evidence"]["applies_to_default"] = 0.81
    violations, _ = _admission(data)
    assert violations == [], violations

    rule["owner"] = "unassigned"
    violations, _ = _admission(data)
    assert any("measured 需要 owner" in item for item in violations), violations


def test_admission_measured_distribution_needs_positive_counts() -> None:
    data = _registry()
    rule = _rule(data, "cal.ce.purify.video.frame_cleanup.kSolidRunMinPageFraction")
    rule["evidence"]["distribution"]["n_pos"] = 0
    violations, _ = _admission(data)
    assert any("n_pos 必须为正整数" in item for item in violations), violations


def test_admission_px_new_rule_and_legacy_budget_fail(tmp_path: Path) -> None:
    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(rule_id="cal.ce.test.newPx", key="kNewPx", symbol="kNewPx", unit="px",
                  owner="purify", selection_method="geometric: legacy", derivation="200px")
    )
    violations, _ = _admission(data)
    assert any("新增 unit=px 规则" in item for item in violations), violations
    assert any("unit=px 不允许" in item for item in violations), violations

    manifest = _manifest()
    manifest["budgets"]["px_rules"] = 15
    violations, _ = _admission(data, baseline=manifest)
    assert any("证据预算超出：px_rules=17 > 基线 15" in item for item in violations), violations

    px_data = json.loads(
        (REPO_ROOT / "tools" / "px_threshold_manifest.json").read_text(encoding="utf-8")
    )
    px_data["entries"].append(
        {"rule_id": "px.test.extra", "category": "legacy_threshold", "file": "src/x.cpp"}
    )
    tmp_px = tmp_path / "px_extra.json"
    tmp_px.write_text(json.dumps(px_data), encoding="utf-8")
    violations, _ = _admission(_registry(), px_manifest_path=tmp_px)
    assert any("px_manifest_legacy=62 > 基线 61" in item for item in violations), violations


def test_admission_derived_rejects_px_and_unrecorded_unit() -> None:
    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(rule_id="cal.ce.test.unrecorded", key="kUnrecorded", unit="unrecorded",
                  owner="purify", selection_method="geometric: gap", derivation="gap based")
    )
    violations, _ = _admission(data)
    assert any("cal.ce.test.unrecorded" in item and "缺 measured 分布或几何推导" in item
               for item in violations), violations


def test_merge_existing_drops_stale_measured_and_derivation_on_default_change() -> None:
    loaded = _registry()
    data = copy.deepcopy(loaded)
    rule = _rule(data, "cal.th.common.repeat_dot_max_deg")
    rule["default"] = 0.81  # 旧默认值（源码当前 0.8）：--build 后视为改阈值
    rule["evidence"] = {
        "status": "measured",
        "samples": ["staff_gallery"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 10},
        "reason": "unit-test stale",
    }
    rule["status"] = "calibrated"
    rule["owner"] = "skeleton"
    rule["selection_method"] = "measured on staff_gallery"
    rule["derivation"] = "stale derivation"
    rebuilt = cr.build_registry(REPO_ROOT, existing=data)
    rebuilt_rule = _rule(rebuilt, "cal.th.common.repeat_dot_max_deg")
    assert rebuilt_rule["default"] == 0.8
    assert rebuilt_rule["evidence"]["status"] == "none"  # 旧 measured 失效
    assert rebuilt_rule["status"] == "uncalibrated"
    assert "derivation" not in rebuilt_rule  # 旧推导失效
    assert rebuilt_rule["owner"] == "skeleton"  # owner/selection 保留供责任人补充
    assert rebuilt_rule["selection_method"] == "measured on staff_gallery"

    data = copy.deepcopy(loaded)
    rule = _rule(data, "cal.th.common.repeat_dot_max_deg")
    rule["derivation"] = "repeat_dot_max_deg = 2 * line gap"
    rebuilt = cr.build_registry(REPO_ROOT, existing=data)
    rebuilt_rule = _rule(rebuilt, "cal.th.common.repeat_dot_max_deg")
    assert rebuilt_rule["derivation"] == "repeat_dot_max_deg = 2 * line gap"


def test_calibration_evidence_freeze_refuses_budget_increase_and_lowers() -> None:
    registry = _registry()
    manifest = _manifest()
    lowered = copy.deepcopy(manifest)
    lowered["budgets"]["uncalibrated"] = 419
    with pytest.raises(ValueError, match="拒绝冻结：uncalibrated 从 419 增至 420"):
        ce.build_manifest(registry, existing=lowered)

    raised = copy.deepcopy(manifest)
    raised["budgets"]["uncalibrated"] = 421
    raised["budgets"]["comment_only"] = 23
    frozen = ce.build_manifest(registry, existing=raised)
    assert frozen["budgets"]["uncalibrated"] == 420
    assert frozen["budgets"]["comment_only"] == 22
    assert frozen["budgets"]["calibrated"] == 2
    assert frozen["budgets"]["px_manifest_legacy"] == 61


def test_missing_registry_returns_exit_2(tmp_path: Path) -> None:
    proc = _run(
        TOOLS_DIR / "check_calibration_registry.py", "--registry", str(tmp_path / "nope.json")
    )
    assert proc.returncode == 2
    assert "check_calibration_registry:" in proc.stderr


def test_check_spec_counts_still_passes() -> None:
    proc = _run(TOOLS_DIR / "check_spec_counts.py")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    assert "thresholds=114 groups=8 config_options=2 runtime_only=3 keys=24" in proc.stdout
    assert "PASS" in proc.stdout


def test_inventory_is_reproducible_and_reconciles() -> None:
    inventory = cr.build_inventory(REPO_ROOT)
    assert cr.build_inventory(REPO_ROOT) == inventory
    names, groups = csc.count_threshold_fields()
    assert inventory["thresholds"]["groups"] == groups == 8
    assert inventory["thresholds"]["keys"] == len(names) == 114
    assert inventory["thresholds"]["config_exposed_keys"] == 22
    assert inventory["thresholds"]["internal_keys"] == 92
    mthr = inventory["measure_thresholds"]
    assert mthr["structures"] == 4
    assert mthr["groups"] == 14
    assert mthr["keys"] == 125
    assert mthr["config_exposed_keys"] == 9
    assert mthr["per_structure"] == {
        "AuditOptions": {"groups": 1, "keys": 1},
        "StaffSymbolOptions": {"groups": 8, "keys": 95},
        "RestThresholds": {"groups": 1, "keys": 9},
        "MeasureThresholds": {"groups": 4, "keys": 20},
    }
    assert mthr["unregistered_members"] == 1
    assert mthr["unregistered_values"] == 84
    assert mthr["unit_unrecorded"] == 2
    assert len(inventory["measure_structures"]) == 4
    assert [item["symbol"] for item in inventory["measure_unregistered"]] == [
        "measure::RestThresholds::types"
    ]
    ce = inventory["constexpr"]
    assert ce["unclassified"] == 0
    assert ce["occurrences"] == ce["registered_occurrences"] + ce["exempt_occurrences"]
    assert ce["src_only"]["occurrences"] + ce["api_only"]["occurrences"] == ce["occurrences"]
    samples = inventory["sample_references"]
    assert samples["lines"] == samples["mapped_lines"] + samples["unmapped_lines"]
    assert samples["src_only_lines"] + samples["api_only_lines"] == samples["lines"]


def test_registry_rebuild_is_idempotent_and_preserves_manual_fields(tmp_path: Path) -> None:
    loaded = _registry()
    assert cr.build_registry(REPO_ROOT, existing=loaded) == loaded
    # 人工 measured 证据/owner 在 --build 时保留（不因重算 comment_only 被覆盖）。
    data = copy.deepcopy(loaded)
    rule = _rule(data, "cal.th.common.repeat_dot_max_deg")
    rule["evidence"] = {
        "status": "measured",
        "samples": ["staff_gallery"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 12},
        "reason": "unit-test synthetic manual evidence",
    }
    rule["status"] = "calibrated"
    rule["owner"] = "measure-owner"
    rule["selection_method"] = "p25/median split on staff_gallery"
    plain = _write_registry(tmp_path, data)
    rebuilt = cr.build_registry(REPO_ROOT, existing=json.loads(plain.read_text(encoding="utf-8")))
    rebuilt_rule = _rule(rebuilt, "cal.th.common.repeat_dot_max_deg")
    assert rebuilt_rule["evidence"] == rule["evidence"]
    assert rebuilt_rule["status"] == "calibrated"
    assert rebuilt_rule["owner"] == "measure-owner"
    assert rebuilt_rule["selection_method"] == "p25/median split on staff_gallery"


def test_unit_inference_and_units_are_consistent() -> None:
    assert cr.infer_threshold_unit("repeat_dot_max_deg") == "deg"
    assert cr.infer_threshold_unit("repeat_dot_min_area_deg2") == "deg^2"
    assert cr.infer_threshold_unit("text_glyph_min_aspect") == "ratio"
    assert cr.infer_threshold_unit("digit_margin") == "score"
    assert cr.infer_threshold_unit("navigation_min_glyphs") == "count"
    assert cr.infer_threshold_unit("repeat_dot_max") is None
    groups = cr.parse_threshold_groups(REPO_ROOT)
    for group in groups:
        for key in group["keys"]:
            assert cr.infer_threshold_unit(key["key"]) == key["unit"] is not None
    assert cr.infer_constexpr_unit("kSolidNccMin") == "score"
    assert cr.infer_constexpr_unit("kAdjacentTolDeg") == "deg"
    assert cr.infer_constexpr_unit("kDarkThreshold") == "unrecorded"


# ---- 真实失败模式：registry 变更 ----


def test_missing_threshold_key_fails_coverage(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        data["threshold_rules"] = [
            rule
            for rule in data["threshold_rules"]
            if rule["rule_id"] != "cal.th.common.repeat_dot_max_deg"
        ]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("threshold 键未覆盖 1 个" in message for message in failures), failures


def test_missing_threshold_group_fails_coverage(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        data["threshold_groups"] = [
            group for group in data["threshold_groups"] if group["group"] != "crop"
        ]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("threshold 组未覆盖 1 个: ['crop']" in message for message in failures), failures


def test_threshold_value_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.th.common.repeat_dot_max_deg")["default"] = 0.81

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("default=0.81 与源码 0.8 不一致" in message for message in failures), failures


def test_threshold_unit_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.th.common.repeat_dot_max_deg")["unit"] = "px"

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("unit='px' 应为 'deg'" in message for message in failures), failures


def test_duplicate_rule_id_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        rules = data["constexpr_rules"]
        rules[1]["rule_id"] = rules[0]["rule_id"]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("rule_id 重复" in message for message in failures), failures


def test_caliber_count_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        data["caliber"]["thresholds"]["groups"] = 7

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("caliber.thresholds.groups=7 应为 8" in message for message in failures), failures


def test_constexpr_value_via_source_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.ce.measure.staff.head.internal.kSolidNccMin")["default"] = 0.71

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any(
        "cal.ce.measure.staff.head.internal.kSolidNccMin" in message
        and "与源码 0.72 不一致" in message
        for message in failures
    ), failures


def test_sample_ref_to_unknown_rule_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        mapped = next(
            ref for ref in data["sample_references"] if ref["mapping"] != "unmapped"
        )
        mapped["mapped_rule_ids"] = ["cal.ce.no.such.rule"]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("mapped_rule_ids 指向不存在的 rule_id" in message for message in failures), failures


def test_unmapped_sample_ref_without_reason_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        unmapped = next(ref for ref in data["sample_references"] if ref["mapping"] == "unmapped")
        unmapped["unmapped_reason"] = None

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("unmapped 缺 unmapped_reason" in message for message in failures), failures


def test_evidence_cross_check_fails_when_comment_only_mapping_drifts(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.ce.measure.staff.head.internal.kSolidRescueRingHorizontalWhiteMin")[
            "evidence"
        ]["samples"] = []

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("comment_only samples=[]" in message for message in failures), failures


def test_measured_evidence_requires_distribution(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        rule = _rule(data, "cal.th.common.repeat_dot_max_deg")
        rule["evidence"] = {
            "status": "measured",
            "samples": [],
            "distribution": None,
            "reason": "invalid: measured without distribution",
        }
        rule["status"] = "calibrated"

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("measured 证据缺分布" in message for message in failures), failures


def test_missing_owner_field_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        del _rule(data, "cal.th.common.repeat_dot_max_deg")["owner"]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("缺字段/空 owner" in message for message in failures), failures


def test_markdown_out_of_sync_fails(tmp_path: Path) -> None:
    md = tmp_path / "calibration_registry.md"
    md.write_text(MD_PATH.read_text(encoding="utf-8") + "\n手工改动\n", encoding="utf-8")
    failures, _, _ = checker.run_checks(REPO_ROOT, md_path=md)
    assert any("calibration_registry.md 与 render(registry) 不一致" in message
               for message in failures), failures


# ---- 真实失败模式：源码/口径漂移（--root） ----


def test_copied_root_passes(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    failures, _, stats = checker.run_checks(root)
    assert failures == [], failures
    assert stats["threshold_keys"] == 114


def test_added_threshold_field_is_caught_by_caliber_alignment(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    api = root / "include" / "aiaomr" / "skeleton" / "api.hpp"
    text = api.read_text(encoding="utf-8")
    anchor = "        double repeat_dot_max_deg{0.8};   // 圆点外接框长边上限（deg）\n"
    assert anchor in text
    text = text.replace(anchor, anchor + "        double new_gap_deg{0.3};\n", 1)
    api.write_text(text, encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("threshold 键未覆盖 1 个" in message for message in failures), failures
    assert any("cal.th.common.new_gap_deg" in message for message in failures), failures


def test_changed_threshold_default_in_source_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    api = root / "include" / "aiaomr" / "skeleton" / "api.hpp"
    text = api.read_text(encoding="utf-8")
    assert "double repeat_dot_max_deg{0.8};" in text
    api.write_text(text.replace("double repeat_dot_max_deg{0.8};",
                                "double repeat_dot_max_deg{0.9};", 1), encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("default=0.8 与源码 0.9 不一致" in message for message in failures), failures


def test_spec_number_drift_is_caught_against_check_spec_counts(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    spec = root / "docs" / "spec" / "skeleton_spec.md"
    text = spec.read_text(encoding="utf-8")
    assert "8 组阈值" in text
    spec.write_text(text.replace("8 组阈值", "9 组阈值", 1), encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("check_spec_counts 口径不一致：spec 组数 9 vs 代码 8" in message
               for message in failures), failures


def test_toml_key_removed_is_caught_by_config_alignment(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    config = root / "configs" / "skeleton.toml"
    lines = config.read_text(encoding="utf-8").splitlines()
    kept = [line for line in lines if not line.strip().startswith("repeat_dot_max_deg")]
    assert len(kept) == len(lines) - 1
    config.write_text("\n".join(kept) + "\n", encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("check_spec_counts 口径不一致：spec 键数 24 vs config 23" in message
               for message in failures), failures


def test_sample_comment_change_in_source_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    head = root / "src" / "measure" / "staff" / "head" / "internal.hpp"
    text = head.read_text(encoding="utf-8")
    assert "（yuai M44 的厚梁端头" in text
    head.write_text(text.replace("（yuai M44 的厚梁端头", "（da_shi M44 的厚梁端头", 1),
                    encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("sample_references 与源码/映射漂移" in message for message in failures), failures


@pytest.mark.parametrize(
    ("rule_id", "key"),
    [
        ("th.common.merge_dh_ratio", "merge_dh_ratio"),
        ("th.marks.ending_bracket_min_thin_ratio", "ending_bracket_min_thin_ratio"),
        ("th.count.bar_max_glyph_ratio", "bar_max_glyph_ratio"),
    ],
)
def test_registry_rule_ids_follow_naming_contract(rule_id: str, key: str) -> None:
    registry = _registry()
    assert _rule(registry, f"cal.{rule_id}")["key"] == key


# ---- C4 第二阶段：measure 阈值结构 ----


def test_measure_structs_are_parsed_with_expected_shape() -> None:
    parsed = cr.parse_measure_structures(REPO_ROOT)
    by_name = {item["structure"]: item for item in parsed}
    assert set(by_name) == {
        "AuditOptions",
        "StaffSymbolOptions",
        "RestThresholds",
        "MeasureThresholds",
    }
    assert [(g["group"], len(g["keys"])) for g in by_name["StaffSymbolOptions"]["groups"]] == [
        ("noteheads", 9),
        ("stems", 10),
        ("beams", 22),
        ("flags", 2),
        ("slides", 12),
        ("connectors", 11),
        ("accidentals", 16),
        ("dots", 13),
    ]
    assert [g["group"] for g in by_name["RestThresholds"]["groups"]] == ["global"]
    assert [(g["group"], len(g["keys"])) for g in by_name["MeasureThresholds"]["groups"]] == [
        ("tab_digits", 10),
        ("tab_slides", 7),
        ("glyphs", 2),
        ("columns", 1),
    ]
    assert [g["group"] for g in by_name["AuditOptions"]["groups"]] == ["audit_options"]
    total_keys = sum(len(g["keys"]) for item in parsed for g in item["groups"])
    assert total_keys == 125
    assert [u["member"] for u in by_name["RestThresholds"]["unregistered"]] == ["types"]
    audit = by_name["AuditOptions"]["groups"][0]["keys"][0]
    assert audit["key"] == "min_uncovered_ratio"
    assert audit["value"] == 0.06 and audit["unit"] == "ratio"
    dots = by_name["StaffSymbolOptions"]["groups"][-1]["keys"]
    assert [key["key"] for key in dots][-1] == "max_dots_per_note"


def test_measure_rule_ids_defaults_units_and_config_keys() -> None:
    registry = _registry()
    audit = _rule(registry, "cal.mt.audit_options.min_uncovered_ratio")
    assert audit["kind"] == "measure_threshold_key"
    assert audit["structure"] == "AuditOptions"
    assert audit["default"] == 0.06
    assert audit["unit"] == "ratio"
    assert audit["source"] == "include/aiaomr/measure/api.hpp:363"
    assert audit["config_key"] is None
    beam = _rule(registry, "cal.mt.staff_symbols.beams.thickness_max_deg")
    assert beam["default"] == 0.8 and beam["unit"] == "deg"
    assert beam["evidence"]["status"] == "comment_only"
    assert beam["evidence"]["samples"] == ["yuai"]
    compact = _rule(registry, "cal.mt.staff_symbols.noteheads.compact_templates")
    assert compact["default"] is False and compact["unit"] == "unrecorded"
    layers = _rule(registry, "cal.mt.staff_symbols.beams.max_layers")
    assert layers["default"] == 3 and layers["type"] == "int" and layers["unit"] == "count"
    area = _rule(registry, "cal.mt.measure_thresholds.tab_digits.block_min_area_deg2")
    assert area["unit"] == "deg^2"
    rest = _rule(registry, "cal.mt.rest_thresholds.global.band_pad_deg")
    assert rest["config_key"] == "measure.rests.band_pad_deg"
    assert rest["unit"] == "deg"
    group = _rule(registry, "cal.mt.group.staff_symbols.beams")
    assert group["kind"] == "measure_threshold_group"
    assert group["key_count"] == 22
    assert group["source"] == "include/aiaomr/measure/api.hpp:410"
    for rule in registry["measure_threshold_rules"]:
        if rule["group_rule_id"] == "cal.mt.group.rest_thresholds.global":
            assert rule["config_key"] == f"measure.rests.{rule['key']}"
        else:
            assert rule["config_key"] is None


def test_measure_rest_types_are_listed_not_silently_dropped() -> None:
    registry = _registry()
    assert len(registry["measure_unregistered"]) == 1
    entry = registry["measure_unregistered"][0]
    assert entry["symbol"] == "measure::RestThresholds::types"
    assert entry["kind"] == "positional_aggregate_array"
    assert entry["source"] == "include/aiaomr/measure/api.hpp:572"
    assert (entry["rows"], entry["row_fields"], entry["values"]) == (7, 12, 84)
    assert entry["spec"] == "RestTypeSpec"
    assert len(entry["spec_fields"]) == 12
    out = registry["out_of_scope"]
    assert [item["symbol"] for item in out["items"]] == ["measure::RestThresholds::types"]
    assert out["items"][0]["values"] == 84
    assert all("StaffSymbolOptions" not in note for note in out["not_covered"])


def test_measure_sample_comments_map_only_to_attached_rules() -> None:
    registry = _registry()
    refs = {
        ref["line"]: ref
        for ref in registry["sample_references"]
        if ref["file"] == "include/aiaomr/measure/api.hpp"
    }
    assert refs[416]["mapped_rule_ids"] == ["cal.mt.staff_symbols.beams.thickness_max_deg"]
    assert refs[416]["mapping"] == "attached_comment"
    assert refs[467]["mapped_rule_ids"] == ["cal.mt.group.staff_symbols.connectors"]
    assert refs[481]["mapped_rule_ids"] == ["cal.mt.staff_symbols.connectors.max_point_step_deg"]
    assert refs[540]["mapping"] == "unmapped"
    assert refs[540]["unmapped_reason"] == (
        "api.hpp 注释：未紧贴已登记的阈值字段/constexpr 声明（类型/聚合说明）"
    )
    beam = _rule(registry, "cal.mt.staff_symbols.beams.thickness_max_deg")
    assert beam["evidence"] == {
        "status": "comment_only",
        "samples": ["yuai"],
        "distribution": None,
        "reason": cr.EVIDENCE_REASON_COMMENT_CONSTEXPR,
    }
    connector_group = _rule(registry, "cal.mt.group.staff_symbols.connectors")
    assert connector_group["evidence"]["status"] == "comment_only"
    assert connector_group["evidence"]["samples"] == ["staff_gallery"]
    step = _rule(registry, "cal.mt.staff_symbols.connectors.max_point_step_deg")
    assert step["evidence"]["samples"] == ["parade", "staff_gallery"]
    for rule in registry["measure_threshold_rules"]:
        if rule["evidence"]["status"] == "none":
            assert rule["evidence"]["distribution"] is None
            assert rule["evidence"]["samples"] == []


def test_measure_rebuild_preserves_manual_fields(tmp_path: Path) -> None:
    loaded = _registry()
    data = copy.deepcopy(loaded)
    rule = _rule(data, "cal.mt.staff_symbols.beams.thickness_max_deg")
    rule["evidence"] = {
        "status": "measured",
        "samples": ["yuai"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 8, "n_neg": 9},
        "reason": "unit-test synthetic manual evidence",
    }
    rule["status"] = "calibrated"
    rule["owner"] = "measure-owner"
    plain = _write_registry(tmp_path, data)
    rebuilt = cr.build_registry(REPO_ROOT, existing=json.loads(plain.read_text(encoding="utf-8")))
    rebuilt_rule = _rule(rebuilt, "cal.mt.staff_symbols.beams.thickness_max_deg")
    assert rebuilt_rule["evidence"] == rule["evidence"]
    assert rebuilt_rule["status"] == "calibrated"
    assert rebuilt_rule["owner"] == "measure-owner"
    assert rebuilt_rule["default"] == 0.8


def test_measure_missing_field_fails_coverage(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        data["measure_threshold_rules"] = [
            rule
            for rule in data["measure_threshold_rules"]
            if rule["rule_id"] != "cal.mt.staff_symbols.dots.max_dots_per_note"
        ]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("measure 字段未覆盖 1 个" in message for message in failures), failures
    assert any(
        "cal.mt.staff_symbols.dots.max_dots_per_note" in message for message in failures
    ), failures


def test_measure_missing_group_fails_coverage(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        data["measure_threshold_groups"] = [
            group
            for group in data["measure_threshold_groups"]
            if group["rule_id"] != "cal.mt.group.measure_thresholds.columns"
        ]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any(
        "measure 组未覆盖 1 个: ['cal.mt.group.measure_thresholds.columns']" in message
        for message in failures
    ), failures


def test_measure_field_default_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.mt.staff_symbols.beams.thickness_max_deg")["default"] = 0.81

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("default=0.81 与源码 0.8 不一致" in message for message in failures), failures


def test_measure_field_unit_mismatch_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.mt.audit_options.min_uncovered_ratio")["unit"] = "px"

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("unit='px' 应为 'ratio'" in message for message in failures), failures


def test_measure_group_key_count_drift_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.mt.group.staff_symbols.beams")["key_count"] = 21

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any(
        "measure 组 cal.mt.group.staff_symbols.beams: key_count=21 应为 22" in message
        for message in failures
    ), failures


def test_measure_structure_and_unregistered_snapshot_drift_fails(tmp_path: Path) -> None:
    def mutate_structure(data: dict[str, Any]) -> None:
        data["measure_structures"][1]["field_count"] = 94

    failures, _, _ = _run_mutated(tmp_path, mutate_structure)
    assert any("measure_structures 与当前 measure/api.hpp 漂移" in message for message in failures)

    def mutate_unregistered(data: dict[str, Any]) -> None:
        data["measure_unregistered"][0]["values"] = 83

    failures, _, _ = _run_mutated(tmp_path, mutate_unregistered)
    assert any(
        "measure_unregistered 与当前 measure/api.hpp 漂移" in message for message in failures
    ), failures


def test_measure_caliber_and_out_of_scope_drift_fails(tmp_path: Path) -> None:
    def mutate_caliber(data: dict[str, Any]) -> None:
        data["caliber"]["measure_thresholds"]["keys"] = 124

    failures, _, _ = _run_mutated(tmp_path, mutate_caliber)
    assert any("caliber.measure_thresholds" in message for message in failures), failures

    def mutate_out(data: dict[str, Any]) -> None:
        data["out_of_scope"]["items"][0]["values"] = 83

    failures, _, _ = _run_mutated(tmp_path, mutate_out)
    assert any("out_of_scope 与当前 measure/api.hpp 漂移" in message for message in failures)


def test_measure_evidence_cross_check_fails_when_samples_drift(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, "cal.mt.staff_symbols.beams.thickness_max_deg")["evidence"]["samples"] = []

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("comment_only samples=[]" in message for message in failures), failures


def test_measure_source_default_change_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    api = root / "include" / "aiaomr" / "measure" / "api.hpp"
    text = api.read_text(encoding="utf-8")
    assert "double min_uncovered_ratio{0.06};" in text
    api.write_text(
        text.replace(
            "double min_uncovered_ratio{0.06};", "double min_uncovered_ratio{0.07};", 1
        ),
        encoding="utf-8",
    )
    failures, _, _ = checker.run_checks(root)
    assert any("default=0.06 与源码 0.07 不一致" in message for message in failures), failures


def test_measure_added_field_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    api = root / "include" / "aiaomr" / "measure" / "api.hpp"
    text = api.read_text(encoding="utf-8")
    anchor = "        int max_dots_per_note{2};\n"
    assert anchor in text
    api.write_text(
        text.replace(anchor, anchor + "        double new_dot_gap_deg{0.1};\n", 1),
        encoding="utf-8",
    )
    failures, _, _ = checker.run_checks(root)
    assert any("measure 字段未覆盖 1 个" in message for message in failures), failures
    assert any(
        "cal.mt.staff_symbols.dots.new_dot_gap_deg" in message for message in failures
    ), failures


def test_measure_rest_toml_key_removed_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    config = root / "configs" / "measure.toml"
    lines = config.read_text(encoding="utf-8").splitlines()
    kept = [line for line in lines if not line.strip().startswith("tab_pad_deg")]
    assert len(kept) == len(lines) - 1
    config.write_text("\n".join(kept) + "\n", encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any(
        "measure 阈值结构解析失败" in message and "tab_pad_deg" in message
        for message in failures
    ), failures


def test_measure_rest_type_rows_change_is_caught(tmp_path: Path) -> None:
    root = _copy_data_root(tmp_path)
    api = root / "include" / "aiaomr" / "measure" / "api.hpp"
    text = api.read_text(encoding="utf-8")
    anchor = "        RestTypeSpec{0.7, 1.8, 2.0, 3.6, 0.20, 0.65, 1.0, 4.5, 0.20, 3.85, 4, 4},\n"
    assert anchor in text
    api.write_text(text.replace(anchor, anchor + "        RestTypeSpec{},\n", 1), encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    assert any("measure 阈值结构解析失败" in message for message in failures), failures
    assert any("实际解析到 8 行" in message for message in failures), failures


# ---- 并发源码引入的整型数组 constexpr：登记为数组 default，不静默跳过 ----


def _array_constexpr_rules(registry: dict[str, Any]) -> list[dict[str, Any]]:
    return [rule for rule in registry["constexpr_rules"] if isinstance(rule["default"], list)]


def test_int_array_constexpr_registered_with_list_default() -> None:
    registry = _registry()
    array_rules = _array_constexpr_rules(registry)
    if not array_rules:
        pytest.skip("当前树没有整型数组 constexpr（由并发 purify 改动引入）")
    parsed = cr.collect_constexpr(REPO_ROOT)
    parsed_arrays = [
        rule for rule in parsed["rules"] if isinstance(rule["default"], list)
    ]
    assert len(parsed_arrays) == len(array_rules)
    for rule in array_rules:
        assert rule["type"] == "int"
        assert rule["default"] and all(isinstance(value, int) for value in rule["default"])
        assert rule["unit"] in cr.UNITS
        assert rule["evidence"]["distribution"] is None


def test_int_array_constexpr_default_drift_fails(tmp_path: Path) -> None:
    def mutate(data: dict[str, Any]) -> None:
        array_rules = _array_constexpr_rules(data)
        assert array_rules, "registry 缺少整型数组 constexpr（并发源码可能已变更）"
        array_rules[0]["default"] = [*array_rules[0]["default"], 999]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("与源码" in message and "不一致" in message for message in failures), failures
