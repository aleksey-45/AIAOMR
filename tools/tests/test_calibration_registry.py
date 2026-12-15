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
    for section in ("threshold_rules", "constexpr_rules", "threshold_groups"):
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
    (root / "docs" / "spec").mkdir(parents=True)
    for name in ("skeleton_spec.md", "calibration_registry.md"):
        shutil.copy2(REPO_ROOT / "docs" / "spec" / name, root / "docs" / "spec" / name)
    (root / "tools").mkdir()
    shutil.copy2(REGISTRY_PATH, root / "tools" / "calibration_registry.json")
    return root


# ---- 当前树与 CLI 契约 ----


def test_current_tree_passes_with_warnings_only() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--verbose")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    out = proc.stdout
    assert "thresholds: 8 groups / 114 keys (config_exposed=22)" in out
    assert "check_spec_counts: thresholds=114 groups=8 config_options=2 runtime_only=3 keys=24" in out
    inventory = cr.build_inventory(REPO_ROOT)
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
    total_rules = inventory["thresholds"]["keys"] + ce["registered_occurrences"]
    assert f"WARN {total_rules}/{total_rules} 条规则缺 measured 分布" in out
    assert "PASS: calibration registry" in out


def test_strict_evidence_fails_on_current_phase1_registry() -> None:
    proc = _run(TOOLS_DIR / "check_calibration_registry.py", "--strict-evidence")
    assert proc.returncode == 1
    total_rules = (
        cr.build_inventory(REPO_ROOT)["thresholds"]["keys"]
        + cr.build_inventory(REPO_ROOT)["constexpr"]["registered_occurrences"]
    )
    assert f"FAIL --strict-evidence: {total_rules} 条规则缺 measured 分布" in proc.stdout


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
