#!/usr/bin/env python3
"""校验 C4 校准 registry 与当前代码/配置/口径一致（只读；不构建、不跑流水线、不访问网络）。

检查项：
1) thresholds 覆盖：`SkeletonThresholds` 8 组 / 114 键全部登记，组/键 rule_id 与行序、默认值、
   类型、单位（由键名后缀推断）、`config_key`（22 个 TOML 键）与源码/api、`configs/skeleton.toml`
   一致；与 `tools/check_spec_counts.py` 的解析函数逐项对齐（组数、键数、键名与行序、spec 数字、
   config 键/options 口径），并复核 spec 数字与配置键关系（与 check_spec_counts 自身检查同义）。
2) measure 阈值结构（C4 第二阶段）：`measure/api.hpp` 的 AuditOptions / StaffSymbolOptions /
    RestThresholds / MeasureThresholds 中可解析标量默认值（4 结构 / 14 组 / 140 字段）全部登记；
   结构/组/字段 rule_id、默认值、类型、单位、源码行、注释与当前源码一致；`configs/measure.toml`
   `[measure.rests]` 9 键只映射到 `RestThresholds::global`；`measure_unregistered` 如实列出
   `RestThresholds::types` 的 14 组位置聚合值（7×12=84）并随源码快照校验；`out_of_scope` 同步。
3) constexpr：统一口径扫描结果的每条声明恰好落在 `constexpr_rules` 或 `constexpr_exemptions`
   之一（按 rule_id 与源码 file:line/name 双向核对）；登记规则的 default/type/unit/source 与源码
   一致；豁免项 category/reason/value/source 合法；计数（总数、唯一名、按层、按类别）一致。
4) 样本引用：逐行与源码一致（file/line/text/sample_names/tags），映射只指向已登记 constexpr
   规则或 measure 阈值字段/组（保守：注释块只映射其后第一个声明）；unmapped 必须有原因；
   未映射原因分布/按层计数一致。
5) 证据/状态：`evidence.status` ∈ {none, comment_only, measured}；非 measured 时
   `distribution=null` 且必须有 `reason`；measured 必须有 `{p25, median, n_pos, n_neg}` 分布；
   `status` 与 evidence 派生一致；`samples` 只含已知样本名，且与样本引用映射互证
   （none 无映射；comment_only 等于映射样本名并集；measured 覆盖映射样本名）。
6) rule_id 全局唯一（skeleton 组/键、measure 组/字段、constexpr 规则/豁免），样本引用 id 唯一；
   缺 `owner`/`selection_method`
   等字段报错。
7) `docs/spec/calibration_registry.md` 等于 `calibration_registry.render_markdown(registry)`。
8) `out_of_scope` 的剩余未覆盖/部分覆盖项与当前 `measure/api.hpp` 一致（防快照漂移）。
9) 证据准入（`--strict-evidence`，health 使用）：以 `tools/calibration_evidence_manifest.json`
   冻结的 legacy 基线为准（只减不增）：
   - 新增规则或 default/unit 变更的规则必须 `measured` 分布（`{p25, median, n_pos, n_neg}`，
     正负样本数 > 0；改值还须 `evidence.applies_to_default == 当前 default`）或显式几何推导
     `derivation`（unit ∈ deg/deg^2/ratio/score/count + owner + selection_method）；
     comment_only/uncalibrated 不得作为新/改默认门；新/改规则不得 unit=px；
   - `calibrated` 不得低于基线；`uncalibrated`/`comment_only`/`unmeasured`/`owner_unassigned`/
     `selection_unrecorded` 不得超过基线；
   - `unit=px` 规则/px 豁免的 rule_id 集合不得新增（只减不增），数量不超过基线；
     `px_threshold_manifest.json` 的 legacy 条目数不超过基线（默认 61）；
   - `measured`/`derived` 规则必须有 owner（非 unassigned）与 selection_method（非 unrecorded）。

退出码：0 通过（非 strict 模式缺 measured/owner/selection 只 warn；`--strict-evidence` 按上述
准入门 fail）；1 校验失败；2 参数/文件/解析环境错误（如 registry 不存在）。
"""
from __future__ import annotations

import argparse
import json
import math
import sys
from collections import Counter
from pathlib import Path
from typing import Any

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import calibration_registry as cr
import calibration_evidence as ce
import check_spec_counts as csc

ROOT = TOOLS_DIR.parent
KNOWN_SAMPLES = frozenset(canonical for _pattern, canonical in cr.SAMPLE_NAME_PATTERNS)


def _load_spec_counts(root: Path) -> dict[str, Any]:
    """用 check_spec_counts 自己的解析函数（临时指向 root）取口径数字，确保同源。"""
    saved = (csc.API_HEADER, csc.CONFIG, csc.SPEC)
    try:
        csc.API_HEADER = root / "include" / "aiaomr" / "skeleton" / "api.hpp"
        csc.CONFIG = root / "configs" / "skeleton.toml"
        csc.SPEC = root / "docs" / "spec" / "skeleton_spec.md"
        names, groups = csc.count_threshold_fields()
        config_options, runtime_only = csc.count_option_fields()
        config_keys = csc.config_key_names()
        spec = csc.spec_numbers()
    finally:
        csc.API_HEADER, csc.CONFIG, csc.SPEC = saved
    return {
        "names": names,
        "groups": groups,
        "config_options": config_options,
        "runtime_only": runtime_only,
        "config_keys": config_keys,
        "spec": spec,
    }


def _same_number(left: Any, right: Any) -> bool:
    if isinstance(left, list) or isinstance(right, list):
        return (
            isinstance(left, list)
            and isinstance(right, list)
            and len(left) == len(right)
            and all(_same_number(a, b) for a, b in zip(left, right))
        )
    if isinstance(left, bool) or isinstance(right, bool):
        return left is right
    if isinstance(left, (int, float)) and isinstance(right, (int, float)):
        return math.isclose(float(left), float(right), rel_tol=0.0, abs_tol=1e-12)
    return left == right


def _first_difference(left: Any, right: Any, path: str = "") -> str | None:
    """返回两棵 JSON 值第一处差异的简短描述；相等返回 None。"""
    if isinstance(left, dict) and isinstance(right, dict):
        for key in sorted(set(left) | set(right)):
            child = f"{path}.{key}" if path else key
            if key not in left:
                return f"{child}: 仅后者有"
            if key not in right:
                return f"{child}: 仅前者有"
            diff = _first_difference(left[key], right[key], child)
            if diff:
                return diff
        return None
    if isinstance(left, list) and isinstance(right, list):
        if len(left) != len(right):
            return f"{path}: 长度 {len(left)} != {len(right)}"
        for index, (left_item, right_item) in enumerate(zip(left, right)):
            diff = _first_difference(left_item, right_item, f"{path}[{index}]")
            if diff:
                return diff
        return None
    if _same_number(left, right):
        return None
    return f"{path}: {left!r} != {right!r}"


def _check_evidence(
    rule: dict[str, Any], where: str, failures: list[str]
) -> None:
    evidence = rule.get("evidence")
    if not isinstance(evidence, dict):
        failures.append(f"{where}: 缺 evidence 对象")
        return
    status = evidence.get("status")
    if status not in cr.EVIDENCE_STATUSES:
        failures.append(f"{where}: evidence.status 非法 {status!r}")
        return
    distribution = evidence.get("distribution")
    samples = evidence.get("samples")
    if not isinstance(samples, list) or any(not isinstance(item, str) for item in samples):
        failures.append(f"{where}: evidence.samples 必须是字符串数组")
    else:
        unknown = sorted(set(samples) - KNOWN_SAMPLES)
        if unknown:
            failures.append(f"{where}: evidence.samples 含未知样本名 {unknown}")
        if samples != sorted(set(samples)):
            failures.append(f"{where}: evidence.samples 需去重并排序")
    if status == "measured":
        required = {"p25", "median", "n_pos", "n_neg"}
        if not isinstance(distribution, dict) or not required <= set(distribution):
            failures.append(f"{where}: measured 证据缺分布 {sorted(required)}")
        else:
            for key in ("p25", "median"):
                if not isinstance(distribution.get(key), (int, float)) or isinstance(
                    distribution.get(key), bool
                ):
                    failures.append(f"{where}: distribution.{key} 必须是数值")
            for key in ("n_pos", "n_neg"):
                value = distribution.get(key)
                if not isinstance(value, int) or isinstance(value, bool) or value < 0:
                    failures.append(f"{where}: distribution.{key} 必须是非负整数")
            if all(
                isinstance(distribution.get(key), (int, float))
                for key in ("p25", "median")
            ) and distribution["p25"] > distribution["median"]:
                failures.append(f"{where}: distribution.p25 > median")
    else:
        if distribution is not None:
            failures.append(f"{where}: {status} 证据的 distribution 必须为 null")
        if not evidence.get("reason"):
            failures.append(f"{where}: 无分布证据必须给 evidence.reason")
    expected_status = cr.STATUS_BY_EVIDENCE[status]
    if rule.get("status") != expected_status:
        failures.append(
            f"{where}: status={rule.get('status')!r} 与 evidence.status={status!r} "
            f"不一致（应为 {expected_status}）"
        )
    for field in (
        "selection_method",
        "owner",
        "effective_date",
        "code_introduced_date",
        "repro",
    ):
        value = rule.get(field)
        if not isinstance(value, str) or not value:
            failures.append(f"{where}: 缺字段/空 {field}")


# ---------------------------------------------------------------------------
# CAL-1 证据准入：基线只减不增 + 新/改规则必须 measured 或显式几何推导
# ---------------------------------------------------------------------------
EVIDENCE_BASELINE_REL = "tools/calibration_evidence_manifest.json"
PX_MANIFEST_REL = "tools/px_threshold_manifest.json"
ADMISSION_SECTIONS = (
    ("threshold_rules", "threshold"),
    ("measure_threshold_rules", "measure"),
    ("constexpr_rules", "constexpr"),
)
DERIVATION_UNITS = ("deg", "deg^2", "ratio", "score", "count")


def _valid_admission_distribution(distribution: Any) -> list[str]:
    """measured 准入分布校验（比基础 _check_evidence 更严：正负样本都要有）。"""
    problems: list[str] = []
    if not isinstance(distribution, dict):
        return ["缺 distribution 对象 {p25, median, n_pos, n_neg}"]
    for key in ("p25", "median"):
        value = distribution.get(key)
        if not isinstance(value, (int, float)) or isinstance(value, bool):
            problems.append(f"distribution.{key} 必须是数值")
    for key in ("n_pos", "n_neg"):
        value = distribution.get(key)
        if not isinstance(value, int) or isinstance(value, bool) or value <= 0:
            problems.append(f"distribution.{key} 必须为正整数（正负样本都要有）")
    p25, median = distribution.get("p25"), distribution.get("median")
    if isinstance(p25, (int, float)) and isinstance(median, (int, float)) and p25 > median:
        problems.append("distribution.p25 > median")
    return problems


def _has_owner(rule: dict[str, Any]) -> bool:
    owner = str(rule.get("owner", "")).strip()
    return bool(owner) and owner != cr.OWNER_UNASSIGNED


def _has_selection(rule: dict[str, Any]) -> bool:
    selection = str(rule.get("selection_method", "")).strip()
    return bool(selection) and selection != cr.SELECTION_METHOD_UNRECORDED


def _rule_derivation(rule: dict[str, Any]) -> str:
    value = rule.get("derivation")
    if not isinstance(value, str) or not value.strip():
        evidence = rule.get("evidence")
        if isinstance(evidence, dict):
            value = evidence.get("derivation")
    return value.strip() if isinstance(value, str) else ""


def _collect_admission_rules(registry: dict[str, Any]) -> list[dict[str, Any]]:
    """展开全部规则（与 cal.ce / cal.th / cal.mt 规则同口径；组/豁免不计）。"""
    rules: list[dict[str, Any]] = []
    for section, short in ADMISSION_SECTIONS:
        for rule in registry.get(section, []) or []:
            if not isinstance(rule, dict):
                continue
            entry = dict(rule)
            entry["section"] = short
            entry["evidence_status"] = (rule.get("evidence") or {}).get("status")
            rules.append(entry)
    return rules


def run_admission_checks(
    registry: dict[str, Any],
    baseline: dict[str, Any],
    *,
    px_manifest_path: Path | None = None,
) -> tuple[list[str], dict[str, Any]]:
    """返回 (violations, stats)。纯函数式只读；不抛异常（结构错误转 violation）。"""
    violations: list[str] = []
    rules = _collect_admission_rules(registry)
    try:
        baseline_rules = {
            row["rule_id"]: row for row in ce.parse_manifest_rules(baseline)
        }
    except (ValueError, KeyError, TypeError) as error:
        return [f"证据基线 manifest 结构非法: {error}"], {}
    budgets = baseline.get("budgets")
    if not isinstance(budgets, dict):
        return ["证据基线 manifest 缺 budgets 对象"], {}

    current = ce.summarize(rules)
    # 证据准入分类：derived = 显式 derivation + 相对单位；它不以 legacy uncalibrated 计预算，
    # 但 measured/derived 仍必须自洽（owner/selection/unit，见逐条检查）。
    derived_ids = {
        str(rule.get("rule_id")) for rule in rules
        if _rule_derivation(rule) and rule.get("unit") in DERIVATION_UNITS
    }
    # 预算口径：legacy 未标定/仅注释/未 measured 规则数（排除 derived 新门；measured 不计）。
    current["uncalibrated"] = sum(
        1 for rule in rules
        if rule.get("status") == "uncalibrated" and str(rule.get("rule_id")) not in derived_ids
    )
    current["comment_only"] = sum(
        1 for rule in rules
        if rule.get("evidence_status") == "comment_only"
        and str(rule.get("rule_id")) not in derived_ids
    )
    current["unmeasured"] = sum(
        1 for rule in rules
        if rule.get("evidence_status") != "measured"
        and str(rule.get("rule_id")) not in derived_ids
    )
    # ce.summarize 读的是 evidence_status；这里补上 flat rules 的字段（flatten 结构兼容）。
    current["px_manifest_legacy"] = None
    if px_manifest_path is None or not Path(px_manifest_path).is_file():
        violations.append(
            f"缺少 px 阈值清单 {px_manifest_path or PX_MANIFEST_REL}，无法核对 legacy 预算"
        )
    else:
        try:
            current["px_manifest_legacy"] = ce.px_manifest_legacy_count(Path(px_manifest_path))
        except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
            violations.append(f"px 阈值清单无法解析: {error}")
    exemptions = registry.get("constexpr_exemptions") or []
    px_exemptions = sorted(
        str(item.get("rule_id")) for item in exemptions
        if isinstance(item, dict) and item.get("unit") == "px"
    )
    current["px_exemptions"] = len(px_exemptions)

    # ---- 预算：max 预算只减不增；calibrated 不得回退 ----
    for key in ce.MIN_BUDGETS:
        budget = budgets.get(key)
        if not isinstance(budget, int) or isinstance(budget, bool):
            violations.append(f"证据基线 budgets.{key} 缺失/非整数")
            continue
        if int(current.get(key, 0)) < budget:
            violations.append(
                f"calibrated 从基线 {budget} 降到 {current.get(key, 0)}（已有 measured 证据不得丢失）"
            )
    for key in ce.MAX_BUDGETS:
        budget = budgets.get(key)
        if not isinstance(budget, int) or isinstance(budget, bool):
            violations.append(f"证据基线 budgets.{key} 缺失/非整数")
            continue
        if key == "px_manifest_legacy" and current.get(key) is None:
            continue  # 缺清单已在上面报
        value = int(current.get(key, 0))
        if value > budget:
            violations.append(
                f"证据预算超出：{key}={value} > 基线 {budget}（只减不增）"
            )

    # ---- px 只减不增：rule_id 集合不得新增（防止删一加一绕过计数） ----
    baseline_px_ids = {
        rule_id for rule_id, row in baseline_rules.items() if row.get("unit") == "px"
    }
    current_px_ids = {rule["rule_id"] for rule in rules if rule.get("unit") == "px"}
    added_px = sorted(current_px_ids - baseline_px_ids)
    if added_px:
        violations.append(
            f"新增 unit=px 规则 {len(added_px)} 条（px 只减不增，禁止新 px 决策门）: {added_px[:5]}"
        )
    baseline_px_exemptions = {
        str(item) for item in (baseline.get("px_exemption_ids") or [])
    }
    added_px_exemptions = sorted(set(px_exemptions) - baseline_px_exemptions)
    if added_px_exemptions:
        violations.append(
            f"新增 px 豁免 {len(added_px_exemptions)} 条（只减不增）: {added_px_exemptions[:5]}"
        )

    # ---- 逐条：新/改规则必须 measured 或几何推导；legacy 只放行 default/unit 未变的基线规则 ----
    measured_rules = 0
    derived_rules = 0
    legacy_rules = 0
    changed_rules: list[str] = []
    removed_from_baseline = sorted(set(baseline_rules) - {rule["rule_id"] for rule in rules})
    for rule in rules:
        rule_id = str(rule.get("rule_id"))
        evidence = rule.get("evidence") if isinstance(rule.get("evidence"), dict) else {}
        status = rule.get("status")
        unit = rule.get("unit")
        measured = evidence.get("status") == "measured"
        derivation = _rule_derivation(rule)
        derived = bool(derivation) and unit in DERIVATION_UNITS
        base = baseline_rules.get(rule_id)
        changed = (
            base is None
            or base.get("section") != rule.get("section")
            or base.get("unit") != unit
            or not _same_number(base.get("default"), rule.get("default"))
        )
        if changed:
            changed_rules.append(rule_id)
            if unit == "px":
                violations.append(
                    f"新/改阈值 {rule_id}: unit=px 不允许（px 只减不增；改相对化或删除）"
                )
            if measured:
                problems = _valid_admission_distribution(evidence.get("distribution"))
                for problem in problems:
                    violations.append(f"新/改阈值 {rule_id}: measured {problem}")
                applies = evidence.get("applies_to_default", evidence.get("default"))
                if applies is None or not _same_number(applies, rule.get("default")):
                    violations.append(
                        f"新/改阈值 {rule_id}: measured 证据未锚定当前默认值"
                        f"（evidence.applies_to_default 缺/≠ {rule.get('default')!r}）；"
                        "改值须重新测量"
                    )
                if not _has_owner(rule):
                    violations.append(
                        f"新/改阈值 {rule_id}: measured 需要 owner（不得 unassigned）"
                    )
                if not _has_selection(rule):
                    violations.append(
                        f"新/改阈值 {rule_id}: measured 需要 selection_method（不得 unrecorded）"
                    )
            elif derived:
                if not _has_owner(rule):
                    violations.append(
                        f"新/改阈值 {rule_id}: 几何推导需要 owner（不得 unassigned）"
                    )
                if not _has_selection(rule):
                    violations.append(
                        f"新/改阈值 {rule_id}: 几何推导需要 selection_method（不得 unrecorded）"
                    )
            else:
                violations.append(
                    f"新/改阈值 {rule_id}: 缺 measured 分布或几何推导"
                    f"（status={status!r} unit={unit!r}）；comment_only/uncalibrated "
                    "不得作为新/改默认门"
                )
            if measured:
                measured_rules += 1
            elif derived:
                derived_rules += 1
            continue

        # 基线内、default/unit 未变：允许 legacy；measured/derived 也必须自洽。
        if measured:
            measured_rules += 1
            for problem in _valid_admission_distribution(evidence.get("distribution")):
                violations.append(f"规则 {rule_id}: measured {problem}")
            if not _has_owner(rule):
                violations.append(f"规则 {rule_id}: measured 需要 owner（不得 unassigned）")
            if not _has_selection(rule):
                violations.append(
                    f"规则 {rule_id}: measured 需要 selection_method（不得 unrecorded）"
                )
        elif derived:
            derived_rules += 1
            if not _has_owner(rule):
                violations.append(f"规则 {rule_id}: 几何推导需要 owner（不得 unassigned）")
            if not _has_selection(rule):
                violations.append(
                    f"规则 {rule_id}: 几何推导需要 selection_method（不得 unrecorded）"
                )
        else:
            legacy_rules += 1
            if derivation and unit not in DERIVATION_UNITS:
                violations.append(
                    f"规则 {rule_id}: 几何推导不接受 unit={unit!r}（仅 {list(DERIVATION_UNITS)}）"
                )

    stats = {
        "rules_total": len(rules),
        "measured_rules": measured_rules,
        "derived_rules": derived_rules,
        "legacy_rules": legacy_rules,
        "new_or_changed_rules": len(changed_rules),
        "changed_rule_ids": changed_rules,
        "removed_from_baseline": removed_from_baseline,
        "baseline_rules": len(baseline_rules),
        "budgets": budgets,
        "current": {
            key: current.get(key)
            for key in (
                "rules_total", "calibrated", "comment_only", "uncalibrated", "unmeasured",
                "owner_unassigned", "selection_unrecorded", "px_rules", "px_exemptions",
                "px_manifest_legacy", "unrecorded_unit",
            )
        },
        "by_section": current["by_section"],
        "by_unit": current["by_unit"],
        "bucket_counts": current["buckets"],
        "violations": len(violations),
    }
    return violations, stats


def run_checks(
    root: Path = ROOT,
    registry_path: Path | None = None,
    md_path: Path | None = None,
    strict_evidence: bool = False,
    verbose: bool = False,
    evidence_baseline_path: Path | None = None,
    px_manifest_path: Path | None = None,
) -> tuple[list[str], list[str], dict[str, Any]]:
    """返回 (failures, warnings, stats)。文件/解析错误以异常抛出由 main 转 exit 2。"""
    root = root.resolve()
    registry_path = registry_path or root / "tools" / "calibration_registry.json"
    md_path = md_path or root / "docs" / "spec" / "calibration_registry.md"
    registry = json.loads(registry_path.read_text(encoding="utf-8"))
    md_text = md_path.read_text(encoding="utf-8")
    failures: list[str] = []
    warnings: list[str] = []
    stats: dict[str, Any] = {}

    def fail(message: str) -> None:
        failures.append(message)

    if not isinstance(registry, dict):
        raise TypeError("registry 顶层必须是 JSON object")
    if registry.get("schema_version") != cr.SCHEMA_VERSION:
        fail(f"schema_version={registry.get('schema_version')!r} 应为 {cr.SCHEMA_VERSION}")
    if registry.get("registry_id") != cr.REGISTRY_ID:
        fail(f"registry_id={registry.get('registry_id')!r} 应为 {cr.REGISTRY_ID!r}")
    if registry.get("caliber_version") != cr.CALIBER_VERSION:
        fail(f"caliber_version={registry.get('caliber_version')!r} 应为 {cr.CALIBER_VERSION!r}")
    if registry.get("snapshot_date") != cr.SNAPSHOT_DATE:
        fail(f"snapshot_date={registry.get('snapshot_date')!r} 应为 {cr.SNAPSHOT_DATE!r}")
    for field in ("threshold_groups", "threshold_rules", "constexpr_rules",
                  "constexpr_exemptions", "sample_references", "caliber", "out_of_scope",
                  "measure_structures", "measure_threshold_groups",
                  "measure_threshold_rules", "measure_unregistered"):
        if field not in registry:
            fail(f"registry 缺顶层字段 {field}")
    if failures:
        return failures, warnings, stats

    groups = registry["threshold_groups"]
    threshold_rules = registry["threshold_rules"]
    measure_structures = registry["measure_structures"]
    measure_groups = registry["measure_threshold_groups"]
    measure_rules = registry["measure_threshold_rules"]
    measure_unregistered = registry["measure_unregistered"]
    constexpr_rules = registry["constexpr_rules"]
    exemptions = registry["constexpr_exemptions"]
    references = registry["sample_references"]
    caliber = registry["caliber"]
    if not isinstance(caliber, dict):
        fail("registry.caliber 必须是 JSON object")
        return failures, warnings, stats
    for name, value in (
        ("threshold_groups", groups),
        ("threshold_rules", threshold_rules),
        ("measure_structures", measure_structures),
        ("measure_threshold_groups", measure_groups),
        ("measure_threshold_rules", measure_rules),
        ("measure_unregistered", measure_unregistered),
        ("constexpr_rules", constexpr_rules),
        ("constexpr_exemptions", exemptions),
        ("sample_references", references),
    ):
        if not isinstance(value, list):
            fail(f"registry.{name} 必须是数组")
    if failures:
        return failures, warnings, stats

    # ---- rule_id 全局唯一 ----
    all_rule_ids = [
        entry.get("rule_id")
        for section in (
            groups,
            threshold_rules,
            measure_groups,
            measure_rules,
            constexpr_rules,
            exemptions,
        )
        for entry in section
    ]
    duplicates = sorted(
        rule_id for rule_id, count in Counter(all_rule_ids).items() if rule_id and count > 1
    )
    if duplicates:
        fail(f"rule_id 重复 {len(duplicates)} 个: {duplicates[:8]}")
    if any(not rule_id for rule_id in all_rule_ids):
        fail("存在空/缺 rule_id 的规则")
    sample_ids = [entry.get("id") for entry in references]
    duplicate_samples = sorted(
        sample_id for sample_id, count in Counter(sample_ids).items() if count > 1
    )
    if duplicate_samples:
        fail(f"样本引用 id 重复: {duplicate_samples[:8]}")

    # ---- check_spec_counts 口径对齐 ----
    try:
        spec_counts = _load_spec_counts(root)
    except (OSError, SystemExit, KeyError, ValueError) as error:
        fail(f"check_spec_counts 口径解析失败（{root}）: {error}")
        return failures, warnings, stats
    spec_names = spec_counts["names"]
    spec_groups = spec_counts["groups"]
    spec_config_options = spec_counts["config_options"]
    spec_runtime_only = spec_counts["runtime_only"]
    spec_config_keys = spec_counts["config_keys"]
    spec_numbers = spec_counts["spec"]

    fresh_groups = cr.parse_threshold_groups(root)
    fresh_flat_keys = [key["key"] for group in fresh_groups for key in group["keys"]]
    if fresh_flat_keys != spec_names:
        fail(
            "thresholds 口径漂移：calibration_registry 解析键与 check_spec_counts 不一致 "
            f"（{len(fresh_flat_keys)} vs {len(spec_names)}）"
        )
    if len(fresh_groups) != spec_groups:
        fail(
            f"thresholds 口径漂移：组数 {len(fresh_groups)} vs check_spec_counts {spec_groups}"
        )
    if spec_numbers.get("groups") != spec_groups:
        fail(
            f"check_spec_counts 口径不一致：spec 组数 {spec_numbers.get('groups')} vs "
            f"代码 {spec_groups}"
        )
    if spec_numbers.get("keys") != len(spec_config_keys):
        fail(
            f"check_spec_counts 口径不一致：spec 键数 {spec_numbers.get('keys')} vs "
            f"config {len(spec_config_keys)}"
        )
    if set(spec_config_options) - set(spec_config_keys):
        fail("check_spec_counts 口径不一致：config options 未全部映射到 TOML 键")
    if set(spec_runtime_only) & set(spec_config_keys):
        fail("check_spec_counts 口径不一致：runtime-only 字段不应出现在 TOML 键")
    valid_keys = set(spec_config_options) | set(spec_names)
    orphan_keys = sorted(set(spec_config_keys) - valid_keys)
    if orphan_keys:
        fail(f"check_spec_counts 口径不一致：TOML 孤儿键 {orphan_keys}")

    # ---- thresholds 覆盖 / 值 / 单位 / rule_id ----
    fresh_group_map = {group["field"]: group for group in fresh_groups}
    group_rules_by_group: dict[str, dict[str, Any]] = {}
    for rule in groups:
        if not isinstance(rule, dict) or rule.get("kind") != "threshold_group":
            fail(f"threshold_groups 条目 kind 应为 threshold_group: {rule!r:.120}")
            continue
        field = rule.get("group")
        if field in group_rules_by_group:
            fail(f"threshold 组重复登记: {field}")
            continue
        group_rules_by_group[field] = rule
        if rule.get("rule_id") != f"cal.th.group.{field}":
            fail(f"threshold 组 rule_id 不符: {rule.get('rule_id')!r} 应为 cal.th.group.{field}")
        if rule.get("key") is not None or rule.get("default") is not None or rule.get("unit") is not None:
            fail(f"threshold 组 {field}: key/default/unit 应为 null")
        if field not in fresh_group_map:
            fail(f"threshold_groups 含源码中不存在的组: {field}")
    missing_groups = sorted(set(fresh_group_map) - set(group_rules_by_group))
    if missing_groups:
        fail(f"threshold 组未覆盖 {len(missing_groups)} 个: {missing_groups}")
    if len(groups) != len(fresh_groups):
        fail(f"threshold 组数 {len(groups)} 应为 {len(fresh_groups)}")
    if len(fresh_groups) != spec_groups:
        fail(f"源码 threshold 组数 {len(fresh_groups)} 与 check_spec_counts {spec_groups} 不一致")

    expected_config_keys: dict[str, str] = {}
    fresh_config_groups, _fresh_config_options = cr.parse_config_groups(root)
    for group in fresh_groups:
        field = group["field"]
        for key in group["keys"]:
            if key["key"] in fresh_config_groups.get(field, []):
                expected_config_keys[key["key"]] = f"skeleton.{field}.{key['key']}"
    for field, keys in fresh_config_groups.items():
        if field not in fresh_group_map:
            fail(f"configs/skeleton.toml 含未知阈值组: {field}")
            continue
        unknown = sorted(set(keys) - {key["key"] for key in fresh_group_map[field]["keys"]})
        if unknown:
            fail(f"configs/skeleton.toml [{field}] 含未知键: {unknown}")
    expected_config_set = {f"skeleton.{field}.{key}" for field, keys in fresh_config_groups.items()
                           for key in keys}
    # check_spec_counts 口径：config 键（除 options 外）应恰为阈值键。
    spec_config_key_set = set(spec_config_keys)
    if spec_config_key_set != set(spec_config_options) | set(expected_config_keys):
        fail(
            "TOML 键与阈值/config options 不一致："
            f"spec={sorted(spec_config_key_set - set(spec_config_options))[:5]} "
            f"expected={sorted(expected_config_keys)[:5]}"
        )
    if expected_config_set != set(expected_config_keys.values()):
        fail("内部配置键映射不一致（阈值键名重复或 TOML 段名不符）")

    fresh_rules: dict[str, dict[str, Any]] = {}
    for group in fresh_groups:
        field = group["field"]
        group_rule_id = f"cal.th.group.{field}"
        group_rule = group_rules_by_group.get(field)
        if group_rule is not None:
            if group_rule.get("key_count") != len(group["keys"]):
                fail(
                    f"threshold 组 {field}: key_count={group_rule.get('key_count')} "
                    f"应为 {len(group['keys'])}"
                )
            exposed = any(
                key["key"] in fresh_config_groups.get(field, []) for key in group["keys"]
            )
            if group_rule.get("config_exposed") is not exposed:
                fail(
                    f"threshold 组 {field}: config_exposed={group_rule.get('config_exposed')} "
                    f"应为 {exposed}"
                )
            if group_rule.get("source") != f"{cr.THRESHOLD_SOURCE}:{group['line']}":
                fail(
                    f"threshold 组 {field}: source={group_rule.get('source')!r} 应为 "
                    f"{cr.THRESHOLD_SOURCE}:{group['line']}"
                )
            if group_rule.get("comment") != group["comment"]:
                fail(f"threshold 组 {field}: comment 与源码漂移")
            _check_evidence(group_rule, f"threshold 组 {field}", failures)
        for key in group["keys"]:
            rule_id = f"cal.th.{field}.{key['key']}"
            fresh_rules[rule_id] = {**key, "group": field, "group_rule_id": group_rule_id}
    registry_rules_by_id: dict[str, dict[str, Any]] = {}
    for rule in threshold_rules:
        if not isinstance(rule, dict) or rule.get("kind") != "threshold_key":
            fail(f"threshold_rules 条目 kind 应为 threshold_key: {rule!r:.120}")
            continue
        rule_id = rule.get("rule_id")
        if rule_id in registry_rules_by_id:
            fail(f"threshold 键重复登记: {rule_id}")
            continue
        registry_rules_by_id[rule_id] = rule
        if rule_id not in fresh_rules:
            fail(f"threshold_rules 含源码中不存在的键: {rule_id}（{rule.get('key')}）")
    missing_keys = sorted(set(fresh_rules) - set(registry_rules_by_id))
    if missing_keys:
        fail(f"threshold 键未覆盖 {len(missing_keys)} 个（如: {missing_keys[:6]}）")
    if len(threshold_rules) != len(fresh_rules):
        fail(f"threshold 键数 {len(threshold_rules)} 应为 {len(fresh_rules)}")
    for rule_id, fresh in fresh_rules.items():
        rule = registry_rules_by_id.get(rule_id)
        if rule is None:
            continue
        where = f"threshold 键 {rule_id}"
        field = fresh["group"]
        if rule.get("group") != field or rule.get("key") != fresh["key"]:
            fail(f"{where}: group/key 应为 {field}/{fresh['key']}")
        if rule.get("group_rule_id") != fresh["group_rule_id"]:
            fail(f"{where}: group_rule_id 应为 {fresh['group_rule_id']}")
        if rule.get("symbol") != f"{cr.THRESHOLD_SYMBOL}::{field}::{fresh['key']}":
            fail(f"{where}: symbol 不符")
        if rule.get("source") != f"{cr.THRESHOLD_SOURCE}:{fresh['line']}":
            fail(f"{where}: source={rule.get('source')!r} 应为 {cr.THRESHOLD_SOURCE}:{fresh['line']}")
        if rule.get("type") != fresh["type"]:
            fail(f"{where}: type={rule.get('type')!r} 应为 {fresh['type']!r}")
        if not _same_number(rule.get("default"), fresh["value"]):
            fail(f"{where}: default={rule.get('default')!r} 与源码 {fresh['value']!r} 不一致")
        expected_unit = cr.infer_threshold_unit(fresh["key"])
        if rule.get("unit") != expected_unit:
            fail(f"{where}: unit={rule.get('unit')!r} 应为 {expected_unit!r}")
        if rule.get("unit") not in cr.UNITS:
            fail(f"{where}: unit={rule.get('unit')!r} 不在单位词表")
        expected_config = expected_config_keys.get(fresh["key"])
        if rule.get("config_key") != expected_config:
            fail(
                f"{where}: config_key={rule.get('config_key')!r} 应为 {expected_config!r}"
            )
        if rule.get("comment") != fresh["comment"]:
            fail(f"{where}: comment 与源码漂移")
        _check_evidence(rule, where, failures)

    # thresholds 校准计数
    expected_thresholds = {
        "groups": len(fresh_groups),
        "keys": len(fresh_rules),
        "config_exposed_keys": len(expected_config_keys),
        "internal_keys": len(fresh_rules) - len(expected_config_keys),
        "per_group": {group["field"]: len(group["keys"]) for group in fresh_groups},
        "config_options": len(spec_config_options),
        "config_keys_total": len(spec_config_keys),
    }
    reg_thr = caliber.get("thresholds")
    if not isinstance(reg_thr, dict):
        fail("caliber.thresholds 缺对象")
        reg_thr = {}
    for field, expected in expected_thresholds.items():
        if reg_thr.get(field) != expected:
            fail(f"caliber.thresholds.{field}={reg_thr.get(field)!r} 应为 {expected!r}")
    if reg_thr.get("groups") != spec_groups or reg_thr.get("keys") != len(spec_names):
        fail(
            f"caliber.thresholds 与 check_spec_counts 不对齐: "
            f"{reg_thr.get('groups')}/{reg_thr.get('keys')} vs {spec_groups}/{len(spec_names)}"
        )
    if spec_numbers.get("groups") != len(fresh_groups):
        fail(f"spec 组数 {spec_numbers.get('groups')} != 源码 {len(fresh_groups)}")
    if spec_numbers.get("keys") != len(spec_config_keys):
        fail(f"spec 键数 {spec_numbers.get('keys')} != config {len(spec_config_keys)}")

    # ---- measure 阈值结构（C4 第二阶段） ----
    try:
        fresh_measure = cr.measure_records(root)
    except ValueError as error:
        fail(f"measure 阈值结构解析失败: {error}")
        return failures, warnings, stats
    if measure_structures != fresh_measure["structures"]:
        diff = _first_difference(measure_structures, fresh_measure["structures"],
                                 "measure_structures")
        fail(f"measure_structures 与当前 measure/api.hpp 漂移: {diff}")
    if measure_unregistered != fresh_measure["unregistered"]:
        diff = _first_difference(measure_unregistered, fresh_measure["unregistered"],
                                 "measure_unregistered")
        fail(f"measure_unregistered 与当前 measure/api.hpp 漂移: {diff}")
    fresh_mg = {entry["rule_id"]: entry for entry in fresh_measure["groups"]}
    fresh_mr = {entry["rule_id"]: entry for entry in fresh_measure["rules"]}
    reg_mg: dict[str, dict[str, Any]] = {}
    reg_mr: dict[str, dict[str, Any]] = {}
    for role, entries, target, kind, expected in (
        ("组", measure_groups, reg_mg, "measure_threshold_group", fresh_mg),
        ("字段", measure_rules, reg_mr, "measure_threshold_key", fresh_mr),
    ):
        for rule in entries:
            if not isinstance(rule, dict) or rule.get("kind") != kind:
                fail(f"measure_threshold_{'groups' if role == '组' else 'rules'} 条目 kind "
                     f"应为 {kind}: {rule!r:.120}")
                continue
            rule_id = rule.get("rule_id")
            if not rule_id:
                fail("measure 规则缺 rule_id")
                continue
            if rule_id in target or rule_id in reg_mg or rule_id in reg_mr:
                fail(f"measure {role}重复登记: {rule_id}")
                continue
            target[rule_id] = rule
            if rule_id not in expected:
                fail(f"measure_threshold_{'groups' if role == '组' else 'rules'} 含源码中不存在"
                     f"的{role}: {rule_id}")
    missing_mg = sorted(set(fresh_mg) - set(reg_mg))
    missing_mr = sorted(set(fresh_mr) - set(reg_mr))
    if missing_mg:
        fail(f"measure 组未覆盖 {len(missing_mg)} 个: {missing_mg}")
    if missing_mr:
        fail(f"measure 字段未覆盖 {len(missing_mr)} 个（如: {missing_mr[:6]}）")
    if len(measure_groups) != len(fresh_mg):
        fail(f"measure 组数 {len(measure_groups)} 应为 {len(fresh_mg)}")
    if len(measure_rules) != len(fresh_mr):
        fail(f"measure 字段数 {len(measure_rules)} 应为 {len(fresh_mr)}")
    for rule_id, fresh in fresh_mg.items():
        rule = reg_mg.get(rule_id)
        if rule is None:
            continue
        where = f"measure 组 {rule_id}"
        for field, expected in fresh.items():
            if rule.get(field) != expected:
                fail(f"{where}: {field}={rule.get(field)!r} 应为 {expected!r}")
        _check_evidence(rule, where, failures)
    for rule_id, fresh in fresh_mr.items():
        rule = reg_mr.get(rule_id)
        if rule is None:
            continue
        where = f"measure 字段 {rule_id}"
        for field, expected in fresh.items():
            if field == "default":
                if not _same_number(rule.get(field), expected):
                    fail(f"{where}: default={rule.get(field)!r} 与源码 {expected!r} 不一致")
                continue
            if rule.get(field) != expected:
                fail(f"{where}: {field}={rule.get(field)!r} 应为 {expected!r}")
        if rule.get("unit") not in cr.UNITS:
            fail(f"{where}: unit={rule.get('unit')!r} 不在单位词表")
        _check_evidence(rule, where, failures)
    expected_measure_cal = fresh_measure["caliber"]
    reg_measure_cal = caliber.get("measure_thresholds")
    if reg_measure_cal != expected_measure_cal:
        diff = _first_difference(reg_measure_cal, expected_measure_cal,
                                 "caliber.measure_thresholds")
        fail(f"caliber.measure_thresholds 与当前 measure/api.hpp 不一致: {diff}")

    # ---- constexpr 覆盖 / 值 / 单位 ----
    fresh_constexpr = cr.collect_constexpr(root)
    fresh_ce_rules = {rule["rule_id"]: rule for rule in fresh_constexpr["rules"]}
    fresh_exemptions = {item["rule_id"]: item for item in fresh_constexpr["exemptions"]}
    reg_ce_rules = {rule.get("rule_id"): rule for rule in constexpr_rules}
    reg_exemptions = {item.get("rule_id"): item for item in exemptions}
    missing_ce = sorted(set(fresh_ce_rules) - set(reg_ce_rules))
    extra_ce = sorted(set(reg_ce_rules) - set(fresh_ce_rules))
    if missing_ce:
        fail(f"constexpr 阈值候选未覆盖 {len(missing_ce)} 条（如: {missing_ce[:5]}）")
    if extra_ce:
        fail(f"constexpr_rules 含源码中不存在的规则 {len(extra_ce)} 条（如: {extra_ce[:5]}）")
    missing_ex = sorted(set(fresh_exemptions) - set(reg_exemptions))
    extra_ex = sorted(set(reg_exemptions) - set(fresh_exemptions))
    if missing_ex:
        fail(f"constexpr 豁免未登记 {len(missing_ex)} 条（如: {missing_ex[:5]}）")
    if extra_ex:
        fail(f"constexpr_exemptions 含源码中不存在的条目 {len(extra_ex)} 条（如: {extra_ex[:5]}）")
    if set(reg_ce_rules) & set(reg_exemptions):
        fail("同一 constexpr rule_id 同时出现在规则与豁免中")
    for rule_id, fresh in fresh_ce_rules.items():
        rule = reg_ce_rules.get(rule_id)
        if rule is None:
            continue
        where = f"constexpr 规则 {rule_id}"
        if rule.get("kind") != "constexpr":
            fail(f"{where}: kind 应为 constexpr")
        for field in ("layer", "module", "key", "symbol", "source", "type", "unit",
                      "config_key", "comment"):
            if rule.get(field) != fresh[field]:
                fail(f"{where}: {field}={rule.get(field)!r} 应为 {fresh[field]!r}")
        if not _same_number(rule.get("default"), fresh["default"]):
            fail(f"{where}: default={rule.get('default')!r} 与源码 {fresh['default']!r} 不一致")
        if rule.get("unit") != cr.infer_constexpr_unit(fresh["key"]):
            fail(f"{where}: unit={rule.get('unit')!r} 应为 {cr.infer_constexpr_unit(fresh['key'])!r}")
        if rule.get("unit") not in cr.UNITS:
            fail(f"{where}: unit={rule.get('unit')!r} 不在单位词表")
        _check_evidence(rule, where, failures)
    for rule_id, fresh in fresh_exemptions.items():
        item = reg_exemptions.get(rule_id)
        if item is None:
            continue
        where = f"constexpr 豁免 {rule_id}"
        if item.get("kind") != "constexpr_exempt":
            fail(f"{where}: kind 应为 constexpr_exempt")
        if item.get("category") != fresh["category"]:
            fail(f"{where}: category={item.get('category')!r} 应为 {fresh['category']!r}")
        if not item.get("reason"):
            fail(f"{where}: 缺 reason")
        for field in ("layer", "module", "name", "source", "type", "value", "unit"):
            if item.get(field) != fresh[field]:
                fail(f"{where}: {field}={item.get(field)!r} 应为 {fresh[field]!r}")
    fresh_ce_counts = fresh_constexpr["counts"]
    reg_ce_cal = caliber.get("constexpr")
    if not isinstance(reg_ce_cal, dict):
        fail("caliber.constexpr 缺对象")
        reg_ce_cal = {}
    for field, expected in fresh_ce_counts.items():
        if reg_ce_cal.get(field) != expected:
            fail(f"caliber.constexpr.{field}={reg_ce_cal.get(field)!r} 应为 {expected!r}")
    if reg_ce_cal.get("unclassified") != 0:
        fail(f"caliber.constexpr.unclassified={reg_ce_cal.get('unclassified')!r} 应为 0")
    if len(reg_ce_rules) + len(reg_exemptions) != fresh_ce_counts["occurrences"]:
        fail(
            f"constexpr 分区计数 {len(reg_ce_rules)}+{len(reg_exemptions)} "
            f"!= 声明数 {fresh_ce_counts['occurrences']}"
        )

    # ---- 样本引用 ----
    fresh_samples = cr.collect_sample_references(
        root,
        fresh_constexpr["rules"],
        fresh_constexpr["exemptions"],
        cr.measure_rule_lines(fresh_measure),
    )
    if references != fresh_samples["references"]:
        diff = _first_difference(references, fresh_samples["references"], "sample_references")
        fail(f"sample_references 与源码/映射漂移: {diff}")
    fresh_sample_counts = fresh_samples["counts"]
    reg_sample_cal = caliber.get("sample_references")
    if not isinstance(reg_sample_cal, dict):
        fail("caliber.sample_references 缺对象")
        reg_sample_cal = {}
    for field, expected in fresh_sample_counts.items():
        if reg_sample_cal.get(field) != expected:
            fail(f"caliber.sample_references.{field}={reg_sample_cal.get(field)!r} 应为 {expected!r}")
    known_rule_ids = (
        set(reg_ce_rules)
        | set(registry_rules_by_id)
        | set(group_rules_by_group)
        | set(reg_exemptions)
        | set(reg_mg)
        | set(reg_mr)
    )
    for reference in references:
        where = f"样本引用 {reference.get('id')}"
        if not isinstance(reference, dict) or not reference.get("id"):
            fail("样本引用条目不完整")
            continue
        mapped = reference.get("mapped_rule_ids", [])
        if not isinstance(mapped, list):
            fail(f"{where}: mapped_rule_ids 必须是数组")
            continue
        unknown = sorted(set(mapped) - known_rule_ids)
        if unknown:
            fail(f"{where}: mapped_rule_ids 指向不存在的 rule_id {unknown}")
        non_ce = sorted(
            set(mapped)
            & (set(registry_rules_by_id) | set(group_rules_by_group) | set(reg_exemptions))
        )
        if non_ce:
            fail(
                f"{where}: mapped_rule_ids 只能指向已登记 constexpr 规则或 measure 阈值字段/组，"
                f"含 {non_ce}"
            )
        mapping = reference.get("mapping")
        if mapping == "unmapped":
            if mapped:
                fail(f"{where}: mapping=unmapped 但 mapped_rule_ids 非空")
            if not reference.get("unmapped_reason"):
                fail(f"{where}: unmapped 缺 unmapped_reason")
        elif mapping in {"attached_comment", "inline_constexpr"}:
            if not mapped:
                fail(f"{where}: mapping={mapping} 但 mapped_rule_ids 为空")
            if reference.get("unmapped_reason") is not None:
                fail(f"{where}: 已映射条目不应有 unmapped_reason")
        else:
            fail(f"{where}: mapping 非法 {mapping!r}")
    # 证据与映射互证
    mapped_names: dict[str, set[str]] = {}
    for reference in references:
        if reference.get("mapping") == "unmapped":
            continue
        for rule_id in reference.get("mapped_rule_ids", []):
            mapped_names.setdefault(rule_id, set()).update(reference.get("sample_names", []))
    for rule in constexpr_rules:
        rule_id = rule.get("rule_id")
        names = mapped_names.get(rule_id, set())
        evidence = rule.get("evidence") or {}
        status = evidence.get("status")
        samples = set(evidence.get("samples") or [])
        if status == "none":
            if names:
                fail(f"constexpr 规则 {rule_id}: 有样本映射但 evidence.status=none")
            if samples:
                fail(f"constexpr 规则 {rule_id}: evidence.status=none 但 samples 非空")
        elif status == "comment_only":
            if names != samples:
                fail(
                    f"constexpr 规则 {rule_id}: comment_only samples={sorted(samples)} "
                    f"与映射样本名 {sorted(names)} 不一致"
                )
        elif status == "measured" and not names <= samples:
            fail(f"constexpr 规则 {rule_id}: measured samples 未覆盖映射样本名")
    for rule in list(reg_mr.values()) + list(reg_mg.values()):
        rule_id = rule.get("rule_id")
        names = mapped_names.get(rule_id, set())
        evidence = rule.get("evidence") or {}
        status = evidence.get("status")
        samples = set(evidence.get("samples") or [])
        if status == "none":
            if names:
                fail(f"measure 规则 {rule_id}: 有样本映射但 evidence.status=none")
            if samples:
                fail(f"measure 规则 {rule_id}: evidence.status=none 但 samples 非空")
        elif status == "comment_only":
            if names != samples:
                fail(
                    f"measure 规则 {rule_id}: comment_only samples={sorted(samples)} "
                    f"与映射样本名 {sorted(names)} 不一致"
                )
        elif status == "measured" and not names <= samples:
            fail(f"measure 规则 {rule_id}: measured samples 未覆盖映射样本名")
    for rule in threshold_rules + groups:
        evidence = rule.get("evidence") or {}
        if evidence.get("status") == "comment_only":
            fail(
                f"阈值规则 {rule.get('rule_id')}: 本阶段来源不含样本引用，不应为 comment_only"
            )
        if evidence.get("status") == "none" and (evidence.get("samples") or []):
            fail(f"阈值规则 {rule.get('rule_id')}: none 证据 samples 应为空")

    # ---- out_of_scope 快照 ----
    fresh_out = cr.parse_out_of_scope(root, fresh_measure)
    if registry.get("out_of_scope") != fresh_out:
        diff = _first_difference(registry.get("out_of_scope"), fresh_out, "out_of_scope")
        fail(f"out_of_scope 与当前 measure/api.hpp 漂移: {diff}")

    # ---- CAL-1 证据准入（strict-evidence；基线只减不增） ----
    admission_stats: dict[str, Any] = {}
    baseline_path = (
        Path(evidence_baseline_path)
        if evidence_baseline_path
        else root / EVIDENCE_BASELINE_REL
    )
    px_path = Path(px_manifest_path) if px_manifest_path else root / PX_MANIFEST_REL
    try:
        baseline = ce.load_manifest(baseline_path)
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        if strict_evidence:
            fail(f"--strict-evidence: 无法加载证据准入基线 {baseline_path}: {error}")
        else:
            warnings.append(
                f"证据准入基线不可用（{error}）；--strict-evidence 会 fail"
            )
        baseline = None
    if baseline is not None:
        admission_violations, admission_stats = run_admission_checks(
            registry, baseline, px_manifest_path=px_path
        )
        if strict_evidence:
            for violation in admission_violations:
                fail(f"--strict-evidence: {violation}")
        elif admission_violations:
            warnings.append(
                f"证据准入未满足 {len(admission_violations)} 项（--strict-evidence 会 fail；"
                f"首项: {admission_violations[0]}）"
            )
    # ---- 人读文档同步 ----
    if md_text != cr.render_markdown(registry):
        diff = _first_difference(md_text, cr.render_markdown(registry), "md")
        fail(f"docs/spec/calibration_registry.md 与 render(registry) 不一致，请重跑 --render（{diff}）")

    # ---- 统计 / 证据 warn / strict ----
    all_rules = threshold_rules + constexpr_rules + measure_rules
    evidence_counter = Counter(
        ((rule.get("evidence") or {}).get("status")) for rule in all_rules
    )
    status_counter = Counter(rule.get("status") for rule in all_rules)
    classification_counter = Counter(rule.get("classification") for rule in all_rules)
    px_decision = sum(
        1 for rule in all_rules
        if rule.get("unit") == "px" and rule.get("classification") == "decision"
    )
    px_support = sum(
        1 for rule in all_rules
        if rule.get("unit") == "px" and rule.get("classification") == "pipeline_support"
    )
    missing_measured = [
        rule.get("rule_id") for rule in all_rules
        if (rule.get("evidence") or {}).get("status") != "measured"
    ]
    unassigned_owner = [rule.get("rule_id") for rule in all_rules if rule.get("owner") == "unassigned"]
    unrecorded_selection = [
        rule.get("rule_id") for rule in all_rules
        if rule.get("selection_method") == "unrecorded"
    ]
    stats = {
        "threshold_groups": len(fresh_groups),
        "threshold_keys": len(fresh_rules),
        "threshold_config_exposed": len(expected_config_keys),
        "measure_structures": len(fresh_measure["structures"]),
        "measure_groups": len(fresh_mg),
        "measure_keys": len(fresh_mr),
        "measure_config_exposed": fresh_measure["caliber"]["config_exposed_keys"],
        "measure_unregistered_members": fresh_measure["caliber"]["unregistered_members"],
        "measure_unregistered_values": fresh_measure["caliber"]["unregistered_values"],
        "constexpr_occurrences": fresh_ce_counts["occurrences"],
        "constexpr_unique_names": fresh_ce_counts["unique_names"],
        "constexpr_registered": len(fresh_ce_rules),
        "constexpr_exempt": len(fresh_exemptions),
        "sample_lines": fresh_sample_counts["lines"],
        "sample_mapped": fresh_sample_counts["mapped_lines"],
        "sample_unmapped": fresh_sample_counts["unmapped_lines"],
        "sample_mapped_rules": fresh_sample_counts["mapped_rule_count"],
        "evidence": dict(evidence_counter),
        "status": dict(status_counter),
        "classification": dict(classification_counter),
        "px_decision": px_decision,
        "px_support": px_support,
        "rules_total": len(all_rules),
        "check_spec_counts": {
            "thresholds": len(spec_names),
            "groups": spec_groups,
            "config_options": len(spec_config_options),
            "runtime_only": len(spec_runtime_only),
            "keys": len(spec_config_keys),
        },
    }
    stats["admission"] = admission_stats
    if missing_measured:
        warnings.append(
            f"{len(missing_measured)}/{len(all_rules)} 条规则缺 measured 分布（当前 "
            f"calibrated={status_counter.get('calibrated', 0)}；CAL-1 准入按基线放行未变 "
            "legacy；新/改规则缺 measured/derivation 会 fail）"
        )
    if unassigned_owner:
        warnings.append(f"{len(unassigned_owner)}/{len(all_rules)} 条规则 owner=unassigned")
    if unrecorded_selection:
        warnings.append(
            f"{len(unrecorded_selection)}/{len(all_rules)} 条规则 selection_method=unrecorded"
        )
    return failures, warnings, stats


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(
        description="校验 C4 calibration registry（覆盖/值/单位/rule_id/口径/文档同步）"
    )
    parser.add_argument("--root", default=str(ROOT), help="仓库根（默认本脚本上级目录）")
    parser.add_argument("--registry", default=None, help="registry JSON 路径")
    parser.add_argument("--md", default=None, help="人读 registry md 路径")
    parser.add_argument(
        "--strict-evidence",
        action="store_true",
        help=(
            "C4 证据准入门（health 使用）：基线 legacy 之外的新/改规则必须 measured 分布"
            "或几何推导 + owner + selection_method；calibrated 不得回退，uncalibrated/"
            "comment_only/owner/selection/px/legacy 预算只减不增"
        ),
    )
    parser.add_argument(
        "--evidence-baseline",
        default=None,
        help="C4 证据准入基线 manifest（默认 tools/calibration_evidence_manifest.json）",
    )
    parser.add_argument(
        "--px-manifest",
        default=None,
        help="px 阈值清单（默认 tools/px_threshold_manifest.json；用于 legacy 预算核对）",
    )
    parser.add_argument("--verbose", action="store_true", help="打印逐项覆盖统计")
    args = parser.parse_args(argv)
    root = Path(args.root).resolve()
    try:
        failures, warnings, stats = run_checks(
            root=root,
            registry_path=Path(args.registry) if args.registry else None,
            md_path=Path(args.md) if args.md else None,
            strict_evidence=args.strict_evidence,
            verbose=args.verbose,
            evidence_baseline_path=(
                Path(args.evidence_baseline) if args.evidence_baseline else None
            ),
            px_manifest_path=Path(args.px_manifest) if args.px_manifest else None,
        )
    except (OSError, ValueError, TypeError, KeyError, json.JSONDecodeError) as error:
        print(f"check_calibration_registry: {error}", file=sys.stderr)
        return 2
    if stats:
        spec = stats["check_spec_counts"]
        print(
            f"thresholds: {stats['threshold_groups']} groups / {stats['threshold_keys']} keys "
            f"(config_exposed={stats['threshold_config_exposed']}); "
            f"check_spec_counts: thresholds={spec['thresholds']} groups={spec['groups']} "
            f"config_options={spec['config_options']} runtime_only={spec['runtime_only']} "
            f"keys={spec['keys']}"
        )
        print(
            f"measure_thresholds: {stats['measure_structures']} structures / "
            f"{stats['measure_groups']} groups / {stats['measure_keys']} keys "
            f"(config_exposed={stats['measure_config_exposed']}, "
            f"unregistered={stats['measure_unregistered_members']} member/"
            f"{stats['measure_unregistered_values']} values)"
        )
        print(
            f"constexpr: {stats['constexpr_occurrences']} occurrences / "
            f"{stats['constexpr_unique_names']} unique names; "
            f"registered={stats['constexpr_registered']} exempt={stats['constexpr_exempt']}"
        )
        print(
            f"sample_refs: {stats['sample_lines']} lines; mapped={stats['sample_mapped']} "
            f"({stats['sample_mapped_rules']} rules); unmapped={stats['sample_unmapped']}"
        )
        print(
            f"evidence: calibrated={stats['evidence'].get('measured', 0)} "
            f"comment_evidence={stats['evidence'].get('comment_only', 0)} "
            f"uncalibrated={stats['evidence'].get('none', 0)}"
        )
        print(
            f"rule_classification: decision={stats['classification'].get('decision', 0)} "
            f"pipeline_support={stats['classification'].get('pipeline_support', 0)} "
            "(support = UI mask/stitch/UI barline/review canvas/mechanical-operational px; "
            "still budgeted, not score-level decision)"
        )
        print(
            f"px_breakdown: decision={stats['px_decision']} support={stats['px_support']} "
            "(unit=px remains in px_rules budget; only decision px blocks are real decision debt)"
        )
        admission = stats.get("admission") or {}
        if admission:
            current = admission.get("current") or {}
            budgets = admission.get("budgets") or {}
            print(
                f"evidence_admission: measured={admission.get('measured_rules', 0)} "
                f"derived={admission.get('derived_rules', 0)} "
                f"legacy={admission.get('legacy_rules', 0)} "
                f"new_or_changed={admission.get('new_or_changed_rules', 0)} "
                f"uncalibrated={current.get('uncalibrated')}/{budgets.get('uncalibrated')} "
                f"comment_only={current.get('comment_only')}/{budgets.get('comment_only')} "
                f"owner_unassigned={current.get('owner_unassigned')}/"
                f"{budgets.get('owner_unassigned')} "
                f"selection_unrecorded={current.get('selection_unrecorded')}/"
                f"{budgets.get('selection_unrecorded')} "
                f"px_rules={current.get('px_rules')}/{budgets.get('px_rules')} "
                f"px_manifest_legacy={current.get('px_manifest_legacy')}/"
                f"{budgets.get('px_manifest_legacy')} "
                f"violations={admission.get('violations', 0)}"
            )
        if args.verbose:
            print(f"rules_total={stats['rules_total']} status={stats['status']}")
    for warning in warnings:
        print(f"WARN {warning}")
    for failure in failures:
        print(f"FAIL {failure}")
    if failures:
        print(f"FAILED: {len(failures)} 项校验失败")
        print(
            "HINT: 若源码/样本注释/阈值/TOML 刚有改动，先运行 "
            "`python tools/calibration_registry.py --build` 重建 registry 与 md 再校验。"
        )
        return 1
    print(
        "PASS: calibration registry 覆盖 thresholds "
        f"{stats.get('threshold_groups', 0)}/{stats.get('threshold_groups', 0)} groups、"
        f"{stats.get('threshold_keys', 0)}/{stats.get('threshold_keys', 0)} keys；measure "
        f"{stats.get('measure_structures', 0)}/{stats.get('measure_structures', 0)} structures、"
        f"{stats.get('measure_groups', 0)}/{stats.get('measure_groups', 0)} groups、"
        f"{stats.get('measure_keys', 0)}/{stats.get('measure_keys', 0)} keys；"
        "constexpr/样本引用/证据/口径/文档同步一致"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
