"""C4 calibration registry 自测：覆盖/值/单位/rule_id/口径对齐/样本映射/证据/文档同步。

运行：.venv\\Scripts\\python.exe -m pytest tools/tests -q
"""
from __future__ import annotations

import copy
import json
import os
import re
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

import calibration_evidence as ce
import calibration_registry as cr
import check_calibration_registry as checker
import check_spec_counts as csc

REGISTRY_PATH = REPO_ROOT / "tools" / "calibration_registry.json"
MD_PATH = REPO_ROOT / "docs" / "spec" / "calibration_registry.md"
TH_RULE = "cal.th.common.repeat_dot_max_deg"
BEAM_RULE = "cal.mt.staff_symbols.beams.thickness_max_deg"
_RULE_SECTIONS = (
    "threshold_rules",
    "measure_threshold_rules",
    "constexpr_rules",
    "threshold_groups",
    "measure_threshold_groups",
)


def _run(script: Path, *args: str, cwd: Path = REPO_ROOT) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ, PYTHONIOENCODING="utf-8")
    return subprocess.run(
        [sys.executable, str(script), *args], cwd=cwd, env=env, capture_output=True,
        text=True, encoding="utf-8", errors="replace", check=False,
    )


def _registry() -> dict[str, Any]:
    return json.loads(REGISTRY_PATH.read_text(encoding="utf-8"))


def _manifest() -> dict[str, Any]:
    return json.loads(
        (REPO_ROOT / "tools" / "calibration_evidence_manifest.json").read_text(encoding="utf-8")
    )


def _rule(registry: dict[str, Any], rule_id: str) -> dict[str, Any]:
    return next(
        rule for section in _RULE_SECTIONS for rule in registry[section]
        if rule["rule_id"] == rule_id
    )


def _calibrated(registry: dict[str, Any]) -> int:
    return sum(
        1 for section in ("threshold_rules", "measure_threshold_rules", "constexpr_rules")
        for rule in registry.get(section, [])
        if (rule.get("evidence") or {}).get("status") == "measured"
    )


def _total_rules(inventory: dict[str, Any]) -> int:
    return (
        inventory["thresholds"]["keys"]
        + inventory["measure_thresholds"]["keys"]
        + inventory["constexpr"]["registered_occurrences"]
    )


def _source_line(rule: dict[str, Any]) -> str:
    rel, line = rule["source"].rsplit(":", 1)
    return (REPO_ROOT / rel).read_text(encoding="utf-8").splitlines()[int(line) - 1]


def _run_mutated(
    tmp_path: Path, mutate: Callable[[dict[str, Any]], None]
) -> tuple[list[str], list[str], dict[str, Any]]:
    data = _registry()
    mutate(data)
    path = tmp_path / "registry.json"
    path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
    return checker.run_checks(REPO_ROOT, registry_path=path)


_COPIED_FILES = (
    "configs/skeleton.toml",
    "configs/measure.toml",
    "docs/spec/skeleton_spec.md",
    "docs/spec/calibration_registry.md",
    "tools/calibration_registry.json",
    "tools/calibration_evidence_manifest.json",
    "tools/px_threshold_manifest.json",
)


def _copy_data_root(tmp_path: Path) -> Path:
    """只复制 checker 需要的数据文件（src/include/configs/spec/registry），供 --root 漂移测试。"""
    root = tmp_path / "repo"
    for name in ("src", "include"):
        shutil.copytree(REPO_ROOT / name, root / name)
    for rel in _COPIED_FILES:
        dst = root / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(REPO_ROOT / rel, dst)
    return root


def test_current_tree_passes_with_warnings_only() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--verbose")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    out = proc.stdout
    inventory = cr.build_inventory(REPO_ROOT)
    thr, mthr = inventory["thresholds"], inventory["measure_thresholds"]
    ce_inv, samples = inventory["constexpr"], inventory["sample_references"]
    names, groups = csc.count_threshold_fields()
    config_options, runtime_only = csc.count_option_fields()
    registry = cr.load_json(REGISTRY_PATH)
    total_rules = _total_rules(inventory)
    calibrated = _calibrated(registry)
    expected = [
        f"thresholds: {thr['groups']} groups / {thr['keys']} keys (config_exposed={thr['config_exposed_keys']})",
        f"measure_thresholds: {mthr['structures']} structures / {mthr['groups']} groups / {mthr['keys']} keys (config_exposed={mthr['config_exposed_keys']}, unregistered={mthr['unregistered_members']} member/{mthr['unregistered_values']} values)",
        f"check_spec_counts: thresholds={len(names)} groups={groups} config_options={len(config_options)} runtime_only={len(runtime_only)} keys={len(csc.config_key_names())}",
        f"constexpr: {ce_inv['occurrences']} occurrences / {ce_inv['unique_names']} unique names; registered={ce_inv['registered_occurrences']} exempt={ce_inv['exempt_occurrences']}",
        f"sample_refs: {samples['lines']} lines; mapped={samples['mapped_lines']} ({samples['mapped_rule_count']} rules); unmapped={samples['unmapped_lines']}",
        f"WARN {total_rules - calibrated}/{total_rules} 条规则缺 measured 分布",
        f"calibrated={calibrated}",
        f"PASS: calibration registry 覆盖 thresholds {thr['groups']}/{thr['groups']} groups、{thr['keys']}/{thr['keys']} keys；measure {mthr['structures']}/{mthr['structures']} structures、{mthr['groups']}/{mthr['groups']} groups、{mthr['keys']}/{mthr['keys']} keys",
    ]
    for text in expected:
        assert text in out, text


def test_strict_evidence_passes_with_frozen_legacy_baseline() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--strict-evidence")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    total_rules = _total_rules(cr.build_inventory(REPO_ROOT))
    registry = cr.load_json(REGISTRY_PATH)
    calibrated = _calibrated(registry)
    derived = sum(
        1
        for section in ("threshold_rules", "measure_threshold_rules", "constexpr_rules")
        for rule in registry[section]
        if rule.get("derivation") and rule.get("unit") in checker.DERIVATION_UNITS
    )
    budgets = _manifest()["budgets"]
    assert calibrated > 0 and budgets["calibrated"] == calibrated
    _, stats = checker.run_admission_checks(
        registry, _manifest(), px_manifest_path=REPO_ROOT / "tools" / "px_threshold_manifest.json"
    )
    current_uncalibrated = stats["current"]["uncalibrated"]
    px, legacy = budgets["px_rules"], budgets["px_manifest_legacy"]
    expected = [
        (
            f"evidence_admission: measured={calibrated} derived={derived} "
            f"legacy={total_rules - calibrated - derived} new_or_changed=0"
        ),
        f"uncalibrated={current_uncalibrated}/{budgets['uncalibrated']}",
        f"px_rules={px}/{px} px_manifest_legacy={legacy}/{legacy} violations=0",
    ]
    for text in expected:
        assert text in proc.stdout, text
    assert "FAIL" not in proc.stdout


# ---- CAL-1 证据准入：基线只减不增；新/改规则必须 measured 或显式几何推导 ----


def _assert_admission(data: dict[str, Any], *needles: str, **kwargs: Any) -> dict[str, Any]:
    violations, stats = checker.run_admission_checks(
        data,
        kwargs.get("baseline") or _manifest(),
        px_manifest_path=kwargs.get("px_manifest_path")
        or (REPO_ROOT / "tools" / "px_threshold_manifest.json"),
    )
    if not needles:
        assert violations == [], violations
    for needle in needles:
        assert any(needle in item for item in violations), violations
    return stats


def _new_rule(**overrides: Any) -> dict[str, Any]:
    rule: dict[str, Any] = {
        "rule_id": "cal.ce.test.newRule", "kind": "constexpr", "layer": "purify",
        "module": "purify.test", "key": "kNewRule", "symbol": "kNewRule",
        "source": "src/purify/test.cpp:1", "type": "double", "default": 0.5, "unit": "deg",
        "config_key": None, "comment": "",
        "evidence": {"status": "none", "samples": [], "distribution": None, "reason": "unit-test"},
        "status": "uncalibrated", "selection_method": "unrecorded", "owner": "unassigned",
        "effective_date": "2026-12-17", "code_introduced_date": "unrecorded", "repro": "unit-test",
    }
    rule.update(overrides)
    return rule


def test_admission_new_rule_requires_measured_or_derived() -> None:
    cases = [
        (_new_rule(), ("新/改阈值 cal.ce.test.newRule", "缺 measured 分布或几何推导")),
        (
            _new_rule(evidence={"status": "comment_only", "samples": ["hanabi"],
                                "distribution": None, "reason": "仅注释"},
                      status="comment_evidence", owner="purify", selection_method="from comment"),
            ("cal.ce.test.newRule", "comment_only"),
        ),
        (
            _new_rule(rule_id="cal.ce.test.unrecorded", key="kUnrecorded", unit="unrecorded",
                      owner="purify", selection_method="geometric: gap", derivation="gap based"),
            ("cal.ce.test.unrecorded", "缺 measured 分布或几何推导"),
        ),
    ]
    for rule, needles in cases:
        data = _registry()
        data["constexpr_rules"].append(rule)
        _assert_admission(data, *needles)

    base_derived = _assert_admission(_registry())["derived_rules"]
    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(owner="purify", selection_method="geometric: 2*band gap",
                  derivation="2 * band gap (deg)")
    )
    stats = _assert_admission(data)
    assert (stats["derived_rules"], stats["new_or_changed_rules"]) == (base_derived + 1, 1)


def test_admission_changed_measured_requires_applies_to_default_and_owner() -> None:
    # 改默认值的 legacy 规则必须补 measured 或显式几何推导，否则拒绝。
    data = _registry()
    rule = _rule(data, TH_RULE)
    rule["default"] = round(rule["default"] + 0.01, 4)
    _assert_admission(data, TH_RULE, "缺 measured 分布或几何推导")
    rule["derivation"] = "1.0 * staff spacing"
    rule["owner"] = "skeleton"
    rule["selection_method"] = "geometric: 1.0*deg"
    _assert_admission(data)

    # 以 measured 证据改阈值：applies_to_default 必须锚定新默认值，且需 owner。
    data = _registry()
    rule = _rule(data, TH_RULE)
    rule["default"] = round(rule["default"] + 0.01, 4)
    rule["status"] = "calibrated"
    rule["evidence"] = {
        "status": "measured", "samples": ["staff_gallery"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 10},
        "reason": "unit-test",
    }
    rule["owner"] = "skeleton"
    rule["selection_method"] = "measured on staff_gallery"
    _assert_admission(data, "measured 证据未锚定当前默认值")
    rule["evidence"]["applies_to_default"] = rule["default"]
    _assert_admission(data)
    rule["owner"] = "unassigned"
    _assert_admission(data, "measured 需要 owner")

    data = _registry()
    rule = _rule(data, "cal.ce.purify.video.frame_cleanup.kSolidRunMinPageFraction")
    rule["evidence"]["distribution"]["n_pos"] = 0
    _assert_admission(data, "n_pos 必须为正整数")


def test_admission_px_new_rule_and_legacy_budget_fail(tmp_path: Path) -> None:
    data = _registry()
    data["constexpr_rules"].append(
        _new_rule(rule_id="cal.ce.test.newPx", key="kNewPx", symbol="kNewPx", unit="px",
                  owner="purify", selection_method="geometric: legacy", derivation="200px")
    )
    _assert_admission(data, "新增 unit=px 规则", "unit=px 不允许")

    manifest = _manifest()
    px_current = manifest["budgets"]["px_rules"]
    manifest["budgets"]["px_rules"] = px_current - 1
    _assert_admission(data, f"px_rules={px_current + 1} > 基线 {px_current - 1}", baseline=manifest)

    px_data = json.loads(
        (REPO_ROOT / "tools" / "px_threshold_manifest.json").read_text(encoding="utf-8")
    )
    legacy = manifest["budgets"]["px_manifest_legacy"]
    px_data["entries"].append(
        {"rule_id": "px.test.extra", "category": "legacy_threshold", "file": "src/x.cpp"}
    )
    tmp_px = tmp_path / "px_extra.json"
    tmp_px.write_text(json.dumps(px_data), encoding="utf-8")
    _assert_admission(_registry(), f"px_manifest_legacy={legacy + 1} > 基线 {legacy}",
                      px_manifest_path=tmp_px)

    # strict-evidence 证据预算超基线：CLI 退出 1 并报具体计数。
    budget_manifest = _manifest()
    _, stats = checker.run_admission_checks(
        _registry(), _manifest(), px_manifest_path=REPO_ROOT / "tools" / "px_threshold_manifest.json"
    )
    current = stats["current"]["uncalibrated"]
    budget_manifest["budgets"]["uncalibrated"] = current - 1
    path = tmp_path / "baseline.json"
    path.write_text(json.dumps(budget_manifest, ensure_ascii=False), encoding="utf-8")
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--strict-evidence",
                "--evidence-baseline", str(path))
    assert proc.returncode == 1
    assert (
        f"FAIL --strict-evidence: 证据预算超出：uncalibrated={current} > 基线 {current - 1}"
        in proc.stdout
    )


def test_cli_and_copied_root_sanity(tmp_path: Path) -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--registry",
                str(tmp_path / "nope.json"))
    assert proc.returncode == 2 and "check_calibration_registry:" in proc.stderr
    proc = _run(TOOLS_DIR / "check_spec_counts.py")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    names, groups = csc.count_threshold_fields()
    assert f"thresholds={len(names)} groups={groups}" in proc.stdout and "PASS" in proc.stdout
    failures, _, stats = checker.run_checks(_copy_data_root(tmp_path))
    assert failures == [], failures
    assert stats["threshold_keys"] == 114


def test_inventory_is_reproducible_and_reconciles() -> None:
    inventory = cr.build_inventory(REPO_ROOT)
    assert cr.build_inventory(REPO_ROOT) == inventory
    names, groups = csc.count_threshold_fields()
    thr, mthr = inventory["thresholds"], inventory["measure_thresholds"]
    assert (thr["groups"], thr["keys"], thr["config_exposed_keys"], thr["internal_keys"]) == (
        groups, len(names), 22, 92)
    assert (groups, len(names)) == (8, 114)
    assert (mthr["structures"], mthr["groups"], mthr["keys"], mthr["config_exposed_keys"],
            mthr["unregistered_members"], mthr["unregistered_values"],
            mthr["unit_unrecorded"]) == (4, 14, 125, 9, 1, 84, 0)
    assert mthr["per_structure"] == {
        "AuditOptions": {"groups": 1, "keys": 1},
        "StaffSymbolOptions": {"groups": 8, "keys": 95},
        "RestThresholds": {"groups": 1, "keys": 9},
        "MeasureThresholds": {"groups": 4, "keys": 20},
    }
    assert len(inventory["measure_structures"]) == 4
    assert [item["symbol"] for item in inventory["measure_unregistered"]] == [
        "measure::RestThresholds::types"]
    ce_inv, samples = inventory["constexpr"], inventory["sample_references"]
    assert ce_inv["unclassified"] == 0
    assert ce_inv["occurrences"] == ce_inv["registered_occurrences"] + ce_inv["exempt_occurrences"]
    assert (ce_inv["src_only"]["occurrences"] + ce_inv["api_only"]["occurrences"]) == (
        ce_inv["occurrences"])
    assert samples["lines"] == samples["mapped_lines"] + samples["unmapped_lines"]
    assert samples["src_only_lines"] + samples["api_only_lines"] == samples["lines"]
    # 登记 source 必须指向当前源码中含该 key 的声明行（不写死行号）。
    registry = _registry()
    for section in ("threshold_rules", "measure_threshold_rules", "constexpr_rules"):
        for rule in registry[section]:
            rel, line = rule["source"].rsplit(":", 1)
            lines = (REPO_ROOT / rel).read_text(encoding="utf-8").splitlines()
            assert rule["key"] in lines[int(line) - 1], (rule["rule_id"], rule["source"])
    expected = {
        "repeat_dot_max_deg": "deg", "repeat_dot_min_area_deg2": "deg^2",
        "text_glyph_min_aspect": "ratio", "digit_margin": "score",
        "navigation_min_glyphs": "count",
    }
    for key, unit in expected.items():
        assert cr.infer_threshold_unit(key) == unit
    assert cr.infer_threshold_unit("repeat_dot_max") is None
    for group in cr.parse_threshold_groups(REPO_ROOT):
        for key in group["keys"]:
            assert cr.infer_threshold_unit(key["key"]) == key["unit"] is not None
    assert cr.infer_constexpr_unit("kSolidNccMin") == "score"
    assert cr.infer_constexpr_unit("kAdjacentTolDeg") == "deg"
    assert cr.infer_constexpr_unit("kDarkThreshold") == "luma8"
    assert cr.infer_constexpr_unit("kUnknownNoUnit") == "unrecorded"


def test_registry_rebuild_idempotent_and_preserves_manual_fields() -> None:
    loaded = _registry()
    assert cr.build_registry(REPO_ROOT, existing=loaded) == loaded
    for rule_id in (TH_RULE, BEAM_RULE):
        data = copy.deepcopy(loaded)
        rule = _rule(data, rule_id)
        rule["evidence"] = {
            "status": "measured", "samples": ["staff_gallery"],
            "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 12},
            "reason": "unit-test synthetic manual evidence",
        }
        rule["status"] = "calibrated"
        rule["owner"] = "measure-owner"
        rule["selection_method"] = "p25/median split on staff_gallery"
        rebuilt_rule = _rule(cr.build_registry(REPO_ROOT, existing=data), rule_id)
        assert rebuilt_rule["evidence"] == rule["evidence"]
        assert (rebuilt_rule["status"], rebuilt_rule["owner"], rebuilt_rule["selection_method"],
                rebuilt_rule["default"]) == (
            "calibrated", "measure-owner", "p25/median split on staff_gallery", rule["default"])
    # --build 遇默认值变化：旧 measured/derivation 失效，owner/selection 保留，再建不覆盖新推导。
    loaded = _registry()
    current_default = _rule(loaded, TH_RULE)["default"]
    data = copy.deepcopy(loaded)
    rule = _rule(data, TH_RULE)
    rule["default"] = round(current_default + 0.01, 4)  # 旧默认值：--build 后视为改阈值
    rule["evidence"] = {
        "status": "measured", "samples": ["staff_gallery"],
        "distribution": {"p25": 0.7, "median": 0.8, "n_pos": 10, "n_neg": 10},
        "reason": "unit-test stale",
    }
    rule["status"] = "calibrated"
    rule["owner"] = "skeleton"
    rule["selection_method"] = "measured on staff_gallery"
    rule["derivation"] = "stale derivation"
    rebuilt_rule = _rule(cr.build_registry(REPO_ROOT, existing=data), TH_RULE)
    assert rebuilt_rule["default"] == current_default
    assert rebuilt_rule["evidence"]["status"] == "none"  # 旧 measured 失效
    assert rebuilt_rule["status"] == "uncalibrated"
    assert "derivation" not in rebuilt_rule  # 旧推导失效
    assert rebuilt_rule["owner"] == "skeleton"  # owner/selection 保留供责任人补充
    assert rebuilt_rule["selection_method"] == "measured on staff_gallery"
    data = copy.deepcopy(loaded)
    _rule(data, TH_RULE)["derivation"] = "repeat_dot_max_deg = 2 * line gap"
    rebuilt_rule = _rule(cr.build_registry(REPO_ROOT, existing=data), TH_RULE)
    assert rebuilt_rule["derivation"] == "repeat_dot_max_deg = 2 * line gap"

    # 证据冻结：预算只减不增（uncalibrated 升则拒绝），comment_only/legacy 只降不升。
    registry, manifest = _registry(), _manifest()
    budgets = manifest["budgets"]
    uncalibrated, comment_only = budgets["uncalibrated"], budgets["comment_only"]
    lowered = copy.deepcopy(manifest)
    lowered["budgets"]["uncalibrated"] = uncalibrated - 1
    with pytest.raises(
        ValueError, match=f"拒绝冻结：uncalibrated 从 {uncalibrated - 1} 增至 {uncalibrated}"
    ):
        ce.build_manifest(registry, existing=lowered)
    raised = copy.deepcopy(manifest)
    raised["budgets"]["uncalibrated"] = uncalibrated + 1
    raised["budgets"]["comment_only"] = comment_only + 1
    frozen = ce.build_manifest(registry, existing=raised)
    assert frozen["budgets"]["uncalibrated"] == uncalibrated
    assert frozen["budgets"]["comment_only"] == comment_only
    assert frozen["budgets"]["calibrated"] == _calibrated(registry)
    assert frozen["budgets"]["px_manifest_legacy"] == budgets["px_manifest_legacy"]


# ---- 真实失败模式：registry 变更 ----


def _expect_failure(tmp_path: Path, mutate: Callable[[dict[str, Any]], None], *needles: str) -> None:
    failures, _, _ = _run_mutated(tmp_path, mutate)
    for needle in needles:
        assert any(needle in message for message in failures), failures


def _drop_rule(section: str, rule_id: str) -> Callable[[dict[str, Any]], None]:
    def mutate(data: dict[str, Any]) -> None:
        data[section] = [rule for rule in data[section] if rule["rule_id"] != rule_id]

    return mutate


def _drop_group(section: str, field: str, value: str) -> Callable[[dict[str, Any]], None]:
    def mutate(data: dict[str, Any]) -> None:
        data[section] = [group for group in data[section] if group[field] != value]

    return mutate


def _set_rule(rule_id: str, field: str, value: Any) -> Callable[[dict[str, Any]], None]:
    def mutate(data: dict[str, Any]) -> None:
        _rule(data, rule_id)[field] = value

    return mutate


def _drifted(rule_id: str, field: str, delta: float) -> Callable[[dict[str, Any]], None]:
    def mutate(data: dict[str, Any]) -> None:
        rule = _rule(data, rule_id)
        rule[field] = round(rule[field] + delta, 4)

    return mutate


_BASELINE = _registry()
_TH = _rule(_BASELINE, TH_RULE)
_TH_DEFAULT, _TH_UNIT = _TH["default"], _TH["unit"]
_NCC_RULE = "cal.ce.measure.staff.head.internal.kSolidNccMin"
_NCC_DEFAULT = _rule(_BASELINE, _NCC_RULE)["default"]
_TH_GROUPS = _BASELINE["caliber"]["thresholds"]["groups"]

REGISTRY_MUTATIONS = [
    ("test_missing_threshold_key_fails_coverage",
     _drop_rule("threshold_rules", TH_RULE), ("threshold 键未覆盖 1 个",)),
    ("test_missing_threshold_group_fails_coverage",
     _drop_group("threshold_groups", "group", "crop"), ("threshold 组未覆盖 1 个: ['crop']",)),
    ("test_threshold_value_mismatch_fails", _drifted(TH_RULE, "default", 0.01),
     (f"default={round(_TH_DEFAULT + 0.01, 4):g} 与源码 {_TH_DEFAULT:g} 不一致",)),
    ("test_threshold_unit_mismatch_fails", _set_rule(TH_RULE, "unit", "px"),
     (f"unit='px' 应为 '{_TH_UNIT}'",)),
    ("test_duplicate_rule_id_fails",
     lambda d: d["constexpr_rules"][1].update(rule_id=d["constexpr_rules"][0]["rule_id"]),
     ("rule_id 重复",)),
    ("test_caliber_count_mismatch_fails",
     lambda d: d["caliber"]["thresholds"].update(groups=_TH_GROUPS - 1),
     (f"caliber.thresholds.groups={_TH_GROUPS - 1} 应为 {_TH_GROUPS}",)),
    ("test_constexpr_value_via_source_mismatch_fails", _drifted(_NCC_RULE, "default", 0.01),
     (f"{_NCC_RULE}: default={round(_NCC_DEFAULT + 0.01, 4):g} 与源码 {_NCC_DEFAULT:g} 不一致",)),
    ("test_sample_ref_to_unknown_rule_fails",
     lambda d: next(r for r in d["sample_references"] if r["mapping"] != "unmapped").update(
         mapped_rule_ids=["cal.ce.no.such.rule"]),
     ("mapped_rule_ids 指向不存在的 rule_id",)),
    ("test_unmapped_sample_ref_without_reason_fails",
     lambda d: next(r for r in d["sample_references"] if r["mapping"] == "unmapped").update(
         unmapped_reason=None),
     ("unmapped 缺 unmapped_reason",)),
    ("test_evidence_cross_check_fails_when_comment_only_mapping_drifts",
     lambda d: _rule(d, "cal.ce.measure.staff.head.internal.kSolidCheckRingHorizontalWhiteMin")[
         "evidence"
     ].update(samples=[]),
     ("comment_only samples=[]",)),
    ("test_measured_evidence_requires_distribution",
     lambda d: _rule(d, TH_RULE).update(
         evidence={"status": "measured", "samples": [], "distribution": None,
                   "reason": "invalid: measured without distribution"},
         status="calibrated"),
     ("measured 证据缺分布",)),
    ("test_missing_owner_field_fails", lambda d: _rule(d, TH_RULE).pop("owner"),
     ("缺字段/空 owner",)),
]


@pytest.mark.parametrize(
    ("mutate", "needles"),
    [(mutate, needles) for _, mutate, needles in REGISTRY_MUTATIONS],
    ids=[name for name, _, _ in REGISTRY_MUTATIONS],
)
def test_registry_mutation_fails(
    tmp_path: Path, mutate: Callable[[dict[str, Any]], None], needles: tuple[str, ...]
) -> None:
    _expect_failure(tmp_path, mutate, *needles)


def test_markdown_out_of_sync_fails(tmp_path: Path) -> None:
    md = tmp_path / "calibration_registry.md"
    md.write_text(MD_PATH.read_text(encoding="utf-8") + "\n手工改动\n", encoding="utf-8")
    failures, _, _ = checker.run_checks(REPO_ROOT, md_path=md)
    assert any("calibration_registry.md 与 render(registry) 不一致" in message
               for message in failures), failures


# ---- 真实失败模式：源码/口径漂移（--root） ----


def _replace(old: str, new: str) -> Callable[[str], str]:
    return lambda text: text.replace(old, new, 1)


def _without_line(prefix: str) -> Callable[[str], str]:
    return lambda text: "\n".join(
        line for line in text.splitlines() if not line.strip().startswith(prefix)
    ) + "\n"


def _append_field_after(anchor: str, field: str) -> Callable[[str], str]:
    def edit(text: str) -> str:
        lines = text.splitlines()
        index = next(i for i, line in enumerate(lines) if anchor in line)
        lines.insert(index + 1, lines[index][: len(lines[index]) - len(lines[index].lstrip())] + field)
        return "\n".join(lines) + "\n"

    return edit


def _change_default(field: str, new_value: float) -> Callable[[str], str]:
    def edit(text: str) -> str:
        changed, count = re.subn(
            rf"({re.escape(field)}\{{)[^}}]+(\}})", rf"\g<1>{new_value:g}\g<2>", text, count=1
        )
        assert count == 1, field
        return changed

    return edit


def _root_drift_cases() -> list[tuple[str, str, Callable[[str], str], tuple[str, ...]]]:
    registry = _registry()
    th = _rule(registry, TH_RULE)
    th_key, th_default = th["key"], th["default"]
    th_prefix, th_new = TH_RULE.rsplit(".", 1)[0], round(th_default + 0.1, 4)
    audit = _rule(registry, "cal.mt.audit_options.min_uncovered_ratio")
    audit_key, audit_default = audit["key"], audit["default"]
    audit_new = round(audit_default + 0.01, 4)
    dots = _rule(registry, "cal.mt.staff_symbols.dots.max_dots_per_note")
    dots_key, dots_prefix = dots["key"], dots["rule_id"].rsplit(".", 1)[0]
    rest_rows = registry["measure_unregistered"][0]["rows"]
    tab_pad_key = _rule(registry, "cal.mt.rest_thresholds.global.tab_pad_deg")["key"]
    spec_groups = cr.build_inventory(REPO_ROOT)["thresholds"]["groups"]
    config_keys = len(csc.config_key_names())
    api = "include/aiaomr/measure/api.hpp"
    skel = "include/aiaomr/skeleton/api.hpp"
    return [
        ("skeleton_added_field", skel, _append_field_after(th_key, "double new_gap_deg{0.3};"),
         ("threshold 键未覆盖 1 个", f"{th_prefix}.new_gap_deg")),
        ("skeleton_default_changed", skel, _change_default(th_key, th_new),
         (f"default={th_default:g} 与源码 {th_new:g} 不一致",)),
        ("spec_number_drift", "docs/spec/skeleton_spec.md",
         _replace(f"{spec_groups} 组阈值", f"{spec_groups + 1} 组阈值"),
         (f"check_spec_counts 口径不一致：spec 组数 {spec_groups + 1} vs 代码 {spec_groups}",)),
        ("toml_key_removed", "configs/skeleton.toml", _without_line(th_key),
         (f"check_spec_counts 口径不一致：spec 键数 {config_keys} vs config {config_keys - 1}",)),
        ("sample_comment_changed", "src/measure/staff/head/internal.hpp",
         _replace("（yuai M44 的厚梁端头", "（da_shi M44 的厚梁端头"),
         ("sample_references 与源码/映射漂移",)),
        ("measure_default_changed", api, _change_default(audit_key, audit_new),
         (f"default={audit_default:g} 与源码 {audit_new:g} 不一致",)),
        ("measure_added_field", api, _append_field_after(dots_key, "double new_dot_gap_deg{0.1};"),
         ("measure 字段未覆盖 1 个", f"{dots_prefix}.new_dot_gap_deg")),
        ("measure_rest_toml_key_removed", "configs/measure.toml", _without_line(tab_pad_key),
         ("measure 阈值结构解析失败", tab_pad_key)),
        ("measure_rest_type_rows_changed", api, _append_field_after("RestTypeSpec{", "RestTypeSpec{},"),
         ("measure 阈值结构解析失败", f"实际解析到 {rest_rows + 1} 行")),
    ]


_ROOT_DRIFTS = _root_drift_cases()


@pytest.mark.parametrize(
    ("rel", "edit", "needles"),
    [(rel, edit, needles) for _, rel, edit, needles in _ROOT_DRIFTS],
    ids=[name for name, _, _, _ in _ROOT_DRIFTS],
)
def test_root_source_drift_fails(
    tmp_path: Path, rel: str, edit: Callable[[str], str], needles: tuple[str, ...]
) -> None:
    root = _copy_data_root(tmp_path)
    path = root / rel
    path.write_text(edit(path.read_text(encoding="utf-8")), encoding="utf-8")
    failures, _, _ = checker.run_checks(root)
    for needle in needles:
        assert any(needle in message for message in failures), failures


@pytest.mark.parametrize(
    ("rule_id", "key"),
    [
        ("th.common.merge_dh_ratio", "merge_dh_ratio"),
        ("th.marks.ending_bracket_min_thin_ratio", "ending_bracket_min_thin_ratio"),
        ("th.count.bar_max_glyph_ratio", "bar_max_glyph_ratio"),
    ],
)
def test_registry_rule_ids_follow_naming_contract(rule_id: str, key: str) -> None:
    assert _rule(_registry(), f"cal.{rule_id}")["key"] == key


# ---- C4 第二阶段：measure 阈值结构 ----


def test_measure_structs_are_parsed_with_expected_shape() -> None:
    parsed = cr.parse_measure_structures(REPO_ROOT)
    by_name = {item["structure"]: item for item in parsed}
    assert set(by_name) == {"AuditOptions", "StaffSymbolOptions", "RestThresholds", "MeasureThresholds"}
    assert [(g["group"], len(g["keys"])) for g in by_name["StaffSymbolOptions"]["groups"]] == [
        ("noteheads", 9), ("stems", 10), ("beams", 22), ("flags", 2), ("slides", 12),
        ("connectors", 11), ("accidentals", 16), ("dots", 13)]
    assert [g["group"] for g in by_name["RestThresholds"]["groups"]] == ["global"]
    assert [(g["group"], len(g["keys"])) for g in by_name["MeasureThresholds"]["groups"]] == [
        ("tab_digits", 10), ("tab_slides", 7), ("glyphs", 2), ("columns", 1)]
    assert [g["group"] for g in by_name["AuditOptions"]["groups"]] == ["audit_options"]
    assert [u["member"] for u in by_name["RestThresholds"]["unregistered"]] == ["types"]
    audit = by_name["AuditOptions"]["groups"][0]["keys"][0]
    assert (audit["key"], audit["value"], audit["unit"]) == ("min_uncovered_ratio", 0.06, "ratio")
    dots = by_name["StaffSymbolOptions"]["groups"][-1]["keys"]
    assert [key["key"] for key in dots][-1] == "max_dots_per_note"
    # 未登记的 RestThresholds::types 位置值必须显式列出，不静默丢弃。
    registry = _registry()
    entry = registry["measure_unregistered"][0]
    assert (entry["symbol"], entry["kind"], entry["rows"], entry["row_fields"], entry["values"], entry["spec"]) == (
        "measure::RestThresholds::types", "positional_aggregate_array", 7, 12, 84, "RestTypeSpec")
    assert len(entry["spec_fields"]) == 12
    assert "types{" in _source_line(entry)
    out = registry["out_of_scope"]
    assert [item["symbol"] for item in out["items"]] == ["measure::RestThresholds::types"]
    assert all("StaffSymbolOptions" not in note for note in out["not_covered"])
    audit = _rule(registry, "cal.mt.audit_options.min_uncovered_ratio")
    assert (audit["kind"], audit["structure"], audit["default"], audit["unit"],
            audit["config_key"]) == ("measure_threshold_key", "AuditOptions", 0.06, "ratio", None)
    assert "min_uncovered_ratio" in _source_line(audit)
    beam = _rule(registry, BEAM_RULE)
    assert (beam["default"], beam["unit"]) == (0.8, "deg")
    assert (beam["evidence"]["status"], beam["evidence"]["samples"]) == ("comment_only", ["yuai"])
    compact = _rule(registry, "cal.mt.staff_symbols.noteheads.compact_templates")
    assert (compact["default"], compact["unit"]) == (False, "bool")
    layers = _rule(registry, "cal.mt.staff_symbols.beams.max_layers")
    assert (layers["default"], layers["type"], layers["unit"]) == (3, "int", "count")
    area = _rule(registry, "cal.mt.measure_thresholds.tab_digits.block_min_area_deg2")
    assert area["unit"] == "deg^2"
    rest = _rule(registry, "cal.mt.rest_thresholds.global.band_pad_deg")
    assert (rest["config_key"], rest["unit"]) == ("measure.rests.band_pad_deg", "deg")
    group = _rule(registry, "cal.mt.group.staff_symbols.beams")
    assert (group["kind"], group["key_count"]) == ("measure_threshold_group", 22)
    assert "struct Beams" in _source_line(group)
    for rule in registry["measure_threshold_rules"]:
        expected = (f"measure.rests.{rule['key']}"
                    if rule["group_rule_id"] == "cal.mt.group.rest_thresholds.global" else None)
        assert rule["config_key"] == expected

    def mapped(rule_id: str) -> list[dict[str, Any]]:
        return [ref for ref in registry["sample_references"] if rule_id in ref["mapped_rule_ids"]]

    beam_refs = mapped(BEAM_RULE)
    assert len(beam_refs) == 1 and beam_refs[0]["mapping"] == "attached_comment"
    assert beam_refs[0]["sample_names"] == ["yuai"]
    group_refs = mapped("cal.mt.group.staff_symbols.connectors")
    assert group_refs and all(ref["mapping"] == "attached_comment" for ref in group_refs)
    step_refs = mapped("cal.mt.staff_symbols.connectors.max_point_step_deg")
    assert all(ref["mapping"] == "attached_comment" for ref in step_refs)
    assert {s for ref in step_refs for s in ref["sample_names"]} >= {"staff_gallery", "parade"}
    unmapped = [
        ref for ref in registry["sample_references"]
        if ref["file"] == "include/aiaomr/measure/api.hpp" and ref["mapping"] == "unmapped"
    ]
    assert unmapped
    assert all(ref["unmapped_reason"] and "api.hpp 注释" in ref["unmapped_reason"]
               for ref in unmapped)
    assert all(not ref["mapped_rule_ids"] for ref in unmapped)
    assert _rule(registry, BEAM_RULE)["evidence"] == {
        "status": "comment_only", "samples": ["yuai"], "distribution": None,
        "reason": cr.EVIDENCE_REASON_COMMENT_CONSTEXPR,
    }
    connector_group = _rule(registry, "cal.mt.group.staff_symbols.connectors")
    assert (connector_group["evidence"]["status"], connector_group["evidence"]["samples"]) == (
        "comment_only", ["staff_gallery"])
    step = _rule(registry, "cal.mt.staff_symbols.connectors.max_point_step_deg")
    assert step["evidence"]["samples"] == ["parade", "staff_gallery"]
    for rule in registry["measure_threshold_rules"]:
        if rule["evidence"]["status"] == "none":
            assert (rule["evidence"]["distribution"], rule["evidence"]["samples"]) == (None, [])


_BEAM_DEFAULT = _rule(_BASELINE, BEAM_RULE)["default"]
_BEAM_GROUP = "cal.mt.group.staff_symbols.beams"
_BEAM_KEY_COUNT = _rule(_BASELINE, _BEAM_GROUP)["key_count"]
_AUDIT_RULE = "cal.mt.audit_options.min_uncovered_ratio"
_AUDIT_UNIT = _rule(_BASELINE, _AUDIT_RULE)["unit"]


def _drift_measure_snapshots(data: dict[str, Any]) -> None:
    structure = next(
        item for item in data["measure_structures"] if item["structure"] == "StaffSymbolOptions")
    structure["field_count"] -= 1
    data["measure_unregistered"][0]["values"] -= 1


def _drift_measure_caliber_and_out(data: dict[str, Any]) -> None:
    data["caliber"]["measure_thresholds"]["keys"] -= 1
    data["out_of_scope"]["items"][0]["values"] -= 1


def _drop_measure_samples(data: dict[str, Any]) -> None:
    _rule(data, BEAM_RULE)["evidence"]["samples"] = []


MEASURE_MUTATIONS = [
    ("test_measure_missing_field_fails_coverage",
     _drop_rule("measure_threshold_rules", "cal.mt.staff_symbols.dots.max_dots_per_note"),
     ("measure 字段未覆盖 1 个", "cal.mt.staff_symbols.dots.max_dots_per_note")),
    ("test_measure_missing_group_fails_coverage",
     _drop_group("measure_threshold_groups", "rule_id", "cal.mt.group.measure_thresholds.columns"),
     ("measure 组未覆盖 1 个: ['cal.mt.group.measure_thresholds.columns']",)),
    ("test_measure_field_default_mismatch_fails", _drifted(BEAM_RULE, "default", 0.01),
     (f"default={round(_BEAM_DEFAULT + 0.01, 4):g} 与源码 {_BEAM_DEFAULT:g} 不一致",)),
    ("test_measure_field_unit_mismatch_fails", _set_rule(_AUDIT_RULE, "unit", "px"),
     (f"unit='px' 应为 '{_AUDIT_UNIT}'",)),
    ("test_measure_group_key_count_drift_fails", _drifted(_BEAM_GROUP, "key_count", -1),
     (f"measure 组 {_BEAM_GROUP}: key_count={_BEAM_KEY_COUNT - 1} 应为 {_BEAM_KEY_COUNT}",)),
    ("test_measure_structure_and_unregistered_snapshot_drift_fails", _drift_measure_snapshots,
     ("measure_structures 与当前 measure/api.hpp 漂移",
      "measure_unregistered 与当前 measure/api.hpp 漂移")),
    ("test_measure_caliber_and_out_of_scope_drift_fails", _drift_measure_caliber_and_out,
     ("caliber.measure_thresholds", "out_of_scope 与当前 measure/api.hpp 漂移")),
    ("test_measure_evidence_cross_check_fails_when_samples_drift", _drop_measure_samples,
     ("comment_only samples=[]",)),
]


@pytest.mark.parametrize(
    ("mutate", "needles"),
    [(mutate, needles) for _, mutate, needles in MEASURE_MUTATIONS],
    ids=[name for name, _, _ in MEASURE_MUTATIONS],
)
def test_measure_mutation_fails(
    tmp_path: Path, mutate: Callable[[dict[str, Any]], None], needles: tuple[str, ...]
) -> None:
    _expect_failure(tmp_path, mutate, *needles)


# ---- 并发源码引入的整型数组 constexpr：登记为数组 default，不静默跳过 ----


def _array_constexpr_rules(registry: dict[str, Any]) -> list[dict[str, Any]]:
    return [rule for rule in registry["constexpr_rules"] if isinstance(rule["default"], list)]


def test_int_array_constexpr_registered_and_drift_fails(tmp_path: Path) -> None:
    registry = _registry()
    array_rules = _array_constexpr_rules(registry)
    if not array_rules:
        pytest.skip("当前树没有整型数组 constexpr（由并发 purify 改动引入）")
    parsed_arrays = [
        rule for rule in cr.collect_constexpr(REPO_ROOT)["rules"]
        if isinstance(rule["default"], list)
    ]
    assert len(parsed_arrays) == len(array_rules)
    for rule in array_rules:
        assert rule["type"] == "int"
        assert rule["default"] and all(isinstance(value, int) for value in rule["default"])
        assert rule["unit"] in cr.UNITS
        assert rule["evidence"]["distribution"] is None

    def mutate(data: dict[str, Any]) -> None:
        array_rules = _array_constexpr_rules(data)
        assert array_rules, "registry 缺少整型数组 constexpr（并发源码可能已变更）"
        array_rules[0]["default"] = [*array_rules[0]["default"], 999]

    failures, _, _ = _run_mutated(tmp_path, mutate)
    assert any("与源码" in message and "不一致" in message for message in failures), failures


# ---- 2026-12-18 C4 台账：同语义 constexpr 共享定义 + decision/pipeline_support 分类 ----


def test_rule_classification_and_shared_constexpr_definitions() -> None:
    registry = _registry()
    rules = [
        rule
        for section in ("threshold_rules", "measure_threshold_rules", "constexpr_rules")
        for rule in registry.get(section, [])
    ]
    assert len(rules) == 413
    classes = {rule.get("classification") for rule in rules}
    assert classes == {"decision", "pipeline_support"}
    support = [rule for rule in rules if rule["classification"] == "pipeline_support"]
    assert len(support) == 61
    assert sum(1 for rule in rules if rule["classification"] == "decision") == 352
    assert all(rule["unit"] != "unrecorded" for rule in rules)
    support_prefixes = (
        "cal.ce.purify.mask.ui.",
        "cal.ce.purify.stitch.",
        "cal.ce.skeleton.api.ui_barline.",
        "cal.ce.common.review.canvas.",
    )
    support_keys = set(cr.PIPELINE_SUPPORT_CONSTEXPR_NAMES)
    assert all(
        rule["rule_id"].startswith(support_prefixes) or rule["key"] in support_keys
        for rule in support
    )
    assert all(
        rule["classification"] == "decision"
        for rule in rules
        if rule["classification"] != "pipeline_support"
    )
    # UI mask / 拼接 / UI 竖线不再混入 decision 口径。
    for rule_id in (
        "cal.ce.purify.mask.ui.kDarkGray",
        "cal.ce.purify.stitch.system_internal.kRowDupContentNcc",
        "cal.ce.skeleton.api.ui_barline.kUiBarlineChromaMin",
    ):
        rule = next(item for item in rules if item["rule_id"] == rule_id)
        assert rule["classification"] == "pipeline_support"
    # px：15 条机械/运营/支持常量已移入 constexpr 豁免；最后一条决策 px 也已按 0.10×width 相对化。
    px_rules = [rule for rule in rules if rule["unit"] == "px"]
    assert px_rules == []
    assert all(rule["unit"] != "px" for rule in support)
    assert "kMaxLineShiftPx" not in {rule["key"] for rule in rules}
    assert "kHollowLargeCheckCentroidOffsetMax" not in {rule["key"] for rule in rules}
    # 仅存的 2 条 calibrated 不能被误删；kSpacingGapToleranceRatio 的自适应试验因此保留原规则。
    calibrated = [rule["key"] for rule in rules if rule.get("status") == "calibrated"]
    assert calibrated == ["kSpacingGapToleranceRatio", "kSolidRunMinPageFraction"]
    # 机械/布局/格式常量移入豁免（不进规则计数）。
    exemptions = {item["name"]: item for item in registry["constexpr_exemptions"]}
    for name in (
        "kAabbPad",
        "kShift",
        "kTemplateBlurSigma",
        "kMinStaffLines",
        "kMinTabLines",
        "kMaxMissingStaffLines",
        "kTabLineGapToDeg",
        "kDegRoundScale",
        "kPBudgetPx",
        "kVSBudgetPx",
        "kSoftLineBandPx",
        "kMinMeasurableStaffSpacingPx",
        "kMinLineThicknessPx",
        "kMinStaffSpacingPx",
        "kStaffLineEdgeTolPx",
        "kAdjacencyTolPx",
        "kExpandPx",
        "kEdgeBandPx",
        "kEdgeTouchPx",
        "kRowDupClippedPhasePx",
        "kRowNoiseSmoothHalfSpanPx",
        "kEdgeIgnorePx",
    ):
        assert name in exemptions
        assert exemptions[name]["rule_id"] not in {rule["rule_id"] for rule in rules}
    # 线行聚类 px 阈值已删除（改由观测线厚导出，见 purify 单测）；格式常量不再作为规则。
    assert "kLineClusterGap" not in {rule["key"] for rule in rules}
    assert "kStripMaxLines" not in {rule["key"] for rule in rules}
    # seam 行投影：固定 0.35×页宽门与 6 行空白容忍已删除；线行门改按整帧观测峰值派生
    # （kLineRowPeakFraction，有 derivation/owner/selection 的派生规则），内容块顶按观测
    # 线距的前导空白 + 块内首个空行确定（无新增校准规则）。
    keys = {rule["key"] for rule in rules}
    assert "kLinePixelFraction" not in keys
    assert "kContentBlankRun" not in keys
    seam_peak = next(rule for rule in rules if rule["key"] == "kLineRowPeakFraction")
    assert seam_peak["default"] == 0.5
    assert seam_peak["unit"] == "ratio"
    assert seam_peak["derivation"]
    assert seam_peak["owner"] != "unassigned"
    assert seam_peak["selection_method"] != "unrecorded"
    assert exemptions["kRowNoiseSmoothHalfSpanPx"]["category"] == "mechanical_pixel"
    assert exemptions["kPBudgetPx"]["category"] == "operational_limit"

    # 同语义副本合并为单一共享定义（数值未变）。
    expected_sources = {
        "kRowDupContentNcc": "src/purify/stitch/system_internal.hpp:",
        "kRowDupNumberNcc": "src/purify/stitch/system_internal.hpp:",
        "kMinGraySpan": "src/measure/tab/tab_digits.hpp:",
    }
    for key, source_prefix in expected_sources.items():
        matches = [rule for rule in registry["constexpr_rules"] if rule["key"] == key]
        assert len(matches) == 1, (key, [rule["source"] for rule in matches])
        assert matches[0]["source"].startswith(source_prefix)
