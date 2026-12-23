#!/usr/bin/env python3
"""C4 证据准入基线（CAL-1）：冻结 legacy 未标定规则，生成分层数字与迁移清单。

背景：C4 registry 现有全部阈值/constexpr 规则里只有 2 条 measured（calibrated），
其余是存量 legacy（comment_only 22 / uncalibrated 420）。如果 `--strict-evidence`
机械要求“全部 measured”，当前树永远红；如果只 WARN，又没有准入门。CAL-1 采用
**基线只减不增**（与 PX-1 的 legacy 预算同思路）：

- `tools/calibration_evidence_manifest.json` 冻结当前每条规则的 `rule_id/section/status/
  unit/default` 与 budgets（uncalibrated / comment_only / unmeasured / owner_unassigned /
  selection_unrecorded / px_rules / px_exemptions / px_manifest_legacy）；
- `check_calibration_registry.py --strict-evidence`（health 使用）要求：
  * 新增规则或 default/unit 变更的规则必须 measured 分布或显式几何推导 + owner +
    selection_method；comment_only/uncalibrated 不能作为新/改默认门；
  * uncalibrated/comment_only/unmeasured/owner_unassigned/selection_unrecorded 计数
    不得超过基线（只减不增），calibrated 不得低于基线；
  * unit=px 规则与 px 豁免数量、`px_threshold_manifest.json` 的 legacy 条目数均只减不增；
  * 基线内、default/unit 未变的 legacy 规则继续作为 legacy（不被当作“已标定”）。
- 迁移后（删/改规则、补 measured/derivation）用 `--freeze` 下调预算；**拒绝任何上调**。

本脚本只读 registry/px manifest；`--freeze` 仅写证据基线 manifest（不改 registry/阈值）。

用法（仓库根）：
    python tools/calibration_evidence.py              # 打印分层数字与迁移清单
    python tools/calibration_evidence.py --freeze     # 迁移后下调基线（拒绝上调）
    python tools/calibration_evidence.py --json       # 机器可读分层摘要
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
REGISTRY_REL = "tools/calibration_registry.json"
MANIFEST_REL = "tools/calibration_evidence_manifest.json"
PX_MANIFEST_REL = "tools/px_threshold_manifest.json"
SCHEMA_VERSION = 1
KIND = "c4_evidence_baseline"
SNAPSHOT_DATE = "2026-12-23"
RULE_FIELDS = ["rule_id", "section", "status", "unit", "default", "owner", "selection_method"]
SECTION_SOURCES = (
    ("threshold_rules", "threshold"),
    ("measure_threshold_rules", "measure"),
    ("constexpr_rules", "constexpr"),
)
MAX_BUDGETS = (
    "uncalibrated",
    "comment_only",
    "unmeasured",
    "owner_unassigned",
    "selection_unrecorded",
    "px_rules",
    "px_exemptions",
    "px_manifest_legacy",
)
MIN_BUDGETS = ("calibrated",)
DERIVATION_UNITS = ("deg", "deg^2", "ratio", "score", "count")
PX_MANIFEST_LEGACY_CATEGORIES = ("legacy_threshold", "legacy_fixed_kernel")
PHOTOMETRIC_UNITS = ("luma8", "chroma8", "luma8^2")
MIGRATION = {
    "calibrated": {
        "priority": 0,
        "action": "已 measured：保持分布/owner/selection_method；改 default 前重新测量",
        "status": "ok",
    },
    "uncalibrated_px": {
        "priority": 1,
        "action": "px legacy 只减不增：相对化到 deg/ratio 或删除；不得新增 px 决策门",
        "status": "migrate_or_delete",
    },
    "comment_only_px": {
        "priority": 1,
        "action": "px legacy（仅注释证据）：先相对化，再补 measured/derivation",
        "status": "migrate_or_delete",
    },
    "comment_only_relative": {
        "priority": 2,
        "action": "补 C4 measured 分布（p25/median/n_pos/n_neg）或几何推导 + owner + selection_method",
        "status": "add_evidence",
    },
    "comment_only_unrecorded_unit": {
        "priority": 2,
        "action": "先确定单位（deg/ratio/…），再补 measured 分布或几何推导 + owner + selection_method",
        "status": "add_evidence",
    },
    "uncalibrated_unrecorded_unit": {
        "priority": 3,
        "action": "由源码/语义确定 unit；相对单位补 derivation 或 measured，禁止用于新默认门",
        "status": "needs_unit",
    },
    "comment_only_photometric": {
        "priority": 3,
        "action": "存量绝对光度阈值（仅注释）：先相对化，再补 measured/derivation",
        "status": "migrate_or_delete",
    },
    "uncalibrated_photometric": {
        "priority": 4,
        "action": "存量绝对光度阈值（luma/chroma）：补 measured 标定或相对化到噪声底/对比度；不得作为新默认门",
        "status": "migrate_or_delete",
    },
    "uncalibrated_relative": {
        "priority": 4,
        "action": "存量相对单位阈值：补 measured 分布或几何推导（新/改阈值前必须）",
        "status": "add_evidence",
    },
}


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def load_registry(root: Path) -> dict[str, Any]:
    return read_json(root / REGISTRY_REL)


def flatten_rules(registry: dict[str, Any]) -> list[dict[str, Any]]:
    """按 registry section 顺序展开全部规则（组/豁免不计；与 checker 的 all_rules 同口径）。"""
    rules: list[dict[str, Any]] = []
    for section, short in SECTION_SOURCES:
        for rule in registry.get(section, []) or []:
            if not isinstance(rule, dict):
                continue
            evidence = rule.get("evidence") or {}
            rules.append(
                {
                    "rule_id": rule.get("rule_id"),
                    "section": short,
                    "status": rule.get("status"),
                    "evidence_status": evidence.get("status"),
                    "unit": rule.get("unit"),
                    "default": rule.get("default"),
                    "owner": rule.get("owner"),
                    "selection_method": rule.get("selection_method"),
                    "derivation": rule.get("derivation"),
                }
            )
    return rules


def px_manifest_legacy_count(path: Path) -> int:
    data = read_json(path)
    entries = data.get("entries") or []
    return sum(1 for entry in entries if entry.get("category") in PX_MANIFEST_LEGACY_CATEGORIES)


def summarize(rules: list[dict[str, Any]]) -> dict[str, Any]:
    """当前分层计数（与 check_calibration_registry --strict-evidence 的 budget 同口径）。"""
    status = Counter(rule.get("status") for rule in rules)
    evidence = Counter(rule.get("evidence_status") for rule in rules)
    units = Counter(rule.get("unit") for rule in rules)
    buckets = Counter(bucket_of(rule) for rule in rules)
    owners = Counter(rule.get("owner") for rule in rules)
    selections = Counter(rule.get("selection_method") for rule in rules)
    return {
        "rules_total": len(rules),
        "calibrated": status.get("calibrated", 0),
        "comment_only": evidence.get("comment_only", 0),
        "uncalibrated": status.get("uncalibrated", 0),
        "unmeasured": sum(1 for rule in rules if rule["evidence_status"] != "measured"),
        "measured": evidence.get("measured", 0),
        "owner_unassigned": owners.get("unassigned", 0),
        "selection_unrecorded": selections.get("unrecorded", 0),
        "px_rules": units.get("px", 0),
        "unrecorded_unit": units.get("unrecorded", 0),
        "by_status": dict(status),
        "by_evidence": dict(evidence),
        "by_unit": dict(units),
        "by_section": dict(Counter(rule.get("section") for rule in rules)),
        "buckets": dict(buckets),
    }


def bucket_of(rule: dict[str, Any]) -> str:
    """迁移分桶（只用于分层/迁移清单，不参与判定）。"""
    status = rule.get("status")
    unit = rule.get("unit")
    if status == "calibrated":
        return "calibrated"
    if status == "comment_evidence":
        if unit == "px":
            return "comment_only_px"
        if unit == "unrecorded":
            return "comment_only_unrecorded_unit"
        if unit in PHOTOMETRIC_UNITS:
            return "comment_only_photometric"
        return "comment_only_relative"
    if unit == "px":
        return "uncalibrated_px"
    if unit == "unrecorded":
        return "uncalibrated_unrecorded_unit"
    if unit in PHOTOMETRIC_UNITS:
        return "uncalibrated_photometric"
    return "uncalibrated_relative"


def manifest_rules(rules: list[dict[str, Any]]) -> list[list[Any]]:
    return [
        [
            rule["rule_id"],
            rule["section"],
            rule["status"],
            rule["unit"],
            rule["default"],
            rule["owner"],
            rule["selection_method"],
        ]
        for rule in rules
    ]


def parse_manifest_rules(manifest: dict[str, Any]) -> list[dict[str, Any]]:
    fields = manifest.get("rule_fields") or RULE_FIELDS
    if fields != RULE_FIELDS:
        raise ValueError(f"evidence manifest rule_fields 应为 {RULE_FIELDS}，实际 {fields}")
    rules: list[dict[str, Any]] = []
    for row in manifest.get("rules") or []:
        if not isinstance(row, list) or len(row) != len(RULE_FIELDS):
            raise ValueError(f"evidence manifest 规则行形状非法: {row!r}")
        entry = dict(zip(RULE_FIELDS, row))
        entry["evidence_status"] = (
            "measured" if entry["status"] == "calibrated"
            else "comment_only" if entry["status"] == "comment_evidence"
            else "none"
        )
        rules.append(entry)
    return rules


def build_manifest(
    registry: dict[str, Any],
    *,
    existing: dict[str, Any] | None = None,
    px_manifest_path: Path | None = None,
    snapshot_date: str = SNAPSHOT_DATE,
) -> dict[str, Any]:
    """由当前 registry 生成基线；已有基线时 budgets 只减不增（calibrated 只增不减）。"""
    rules = flatten_rules(registry)
    current = summarize(rules)
    # 证据预算口径与 check_calibration_registry --strict-evidence 对齐：带 derivation 且
    # unit 可推导的新规则不计入 legacy uncalibrated/comment_only/unmeasured 预算。
    derived_ids = {
        str(rule.get("rule_id"))
        for rule in rules
        if str(rule.get("derivation") or "").strip()
        and rule.get("unit") in DERIVATION_UNITS
    }
    current["uncalibrated"] = sum(
        1
        for rule in rules
        if rule.get("status") == "uncalibrated" and str(rule.get("rule_id")) not in derived_ids
    )
    current["comment_only"] = sum(
        1
        for rule in rules
        if rule.get("evidence_status") == "comment_only"
        and str(rule.get("rule_id")) not in derived_ids
    )
    current["unmeasured"] = sum(
        1
        for rule in rules
        if rule.get("evidence_status") != "measured"
        and str(rule.get("rule_id")) not in derived_ids
    )
    px_path = px_manifest_path or (ROOT / PX_MANIFEST_REL)
    px_legacy = px_manifest_legacy_count(px_path) if px_path.is_file() else 0
    current["px_manifest_legacy"] = px_legacy
    exemptions = registry.get("constexpr_exemptions") or []
    px_exemptions = sorted(
        str(item.get("rule_id")) for item in exemptions if item.get("unit") == "px"
    )
    current["px_exemptions"] = len(px_exemptions)

    budgets: dict[str, int] = {}
    old_budgets = (existing or {}).get("budgets") or {}
    if old_budgets:
        for key in MIN_BUDGETS:
            old_value = int(old_budgets.get(key, 0))
            value = int(current.get(key, 0))
            if value < old_value:
                raise ValueError(
                    f"拒绝冻结：calibrated 从 {old_value} 降到 {value}（已有 measured 证据丢失）；"
                    "先恢复证据或显式说明"
                )
            budgets[key] = max(old_value, value)
        for key in MAX_BUDGETS:
            if key in ("px_rules", "px_exemptions"):
                continue
            old_value = int(old_budgets.get(key, 0))
            value = int(current.get(key, 0))
            if value > old_value:
                raise ValueError(
                    f"拒绝冻结：{key} 从 {old_value} 增至 {value}（只减不增）；"
                    "新/改规则须先补 measured/derivation + owner + selection_method，"
                    "或删除 legacy"
                )
            budgets[key] = min(old_value, value)
        # px 规则 → px 豁免的迁移允许“台账内转移”：px_rules 只减不增，且总 px 暴露
        # (px_rules + px_exemptions) 不得增加；两者仍各自计数、仍受 px 清单约束。
        old_px_rules = int(old_budgets.get("px_rules", 0))
        old_px_exemptions = int(old_budgets.get("px_exemptions", 0))
        px_rules_now = int(current.get("px_rules", 0))
        px_exemptions_now = int(current.get("px_exemptions", 0))
        if px_rules_now > old_px_rules:
            raise ValueError(
                f"拒绝冻结：px_rules 从 {old_px_rules} 增至 {px_rules_now}（只减不增）；"
                "新 px 决策门须相对化/删除"
            )
        if px_rules_now + px_exemptions_now > old_px_rules + old_px_exemptions:
            raise ValueError(
                f"拒绝冻结：px 总暴露从 {old_px_rules + old_px_exemptions} 增至 "
                f"{px_rules_now + px_exemptions_now}（px_rules + px_exemptions 只减不增）"
            )
        budgets["px_rules"] = px_rules_now
        budgets["px_exemptions"] = px_exemptions_now
    else:
        for key in MIN_BUDGETS:
            budgets[key] = int(current.get(key, 0))
        for key in MAX_BUDGETS:
            budgets[key] = int(current.get(key, 0))
    budgets["rules_total_baseline"] = len(rules)

    buckets: dict[str, dict[str, Any]] = {}
    bucket_rules: dict[str, list[dict[str, Any]]] = {}
    for rule in rules:
        bucket_rules.setdefault(bucket_of(rule), []).append(rule)
    for bucket, meta in MIGRATION.items():
        items = bucket_rules.get(bucket, [])
        if not items:
            continue
        buckets[bucket] = {
            "count": len(items),
            "priority": meta["priority"],
            "action": meta["action"],
            "status": meta["status"],
            "sample_rule_ids": [rule["rule_id"] for rule in items[:8]],
        }
    manifest = {
        "schema_version": SCHEMA_VERSION,
        "kind": KIND,
        "snapshot_date": snapshot_date,
        "registry_snapshot_date": registry.get("snapshot_date"),
        "description": (
            "CAL-1 C4 证据准入基线：冻结存量 legacy 规则的 rule_id/default/unit 与只减不增预算。"
            "check_calibration_registry.py --strict-evidence（health）据此放行未变的 legacy，"
            "但新/改规则必须有 measured 分布或显式几何推导 + owner + selection_method；"
            "uncalibrated/comment_only/owner/selection/px/legacy 预算超出即 fail。"
            "可用 tools/calibration_evidence.py --freeze 在迁移后下调预算（拒绝上调）。"
        ),
        "rule_fields": RULE_FIELDS,
        "budgets": budgets,
        "px_exemption_ids": px_exemptions,
        "buckets": buckets,
        "rules": manifest_rules(rules),
    }
    return manifest


def _fmt_rule(rule: dict[str, Any]) -> str:
    return f"{rule['rule_id']} [{rule['section']} {rule['unit']} {rule['status']}]"


def print_summary(manifest: dict[str, Any], *, limit: int = 8) -> None:
    budgets = manifest.get("budgets") or {}
    rules = parse_manifest_rules(manifest)
    current = summarize(rules)
    print(
        "C4 evidence layered: "
        f"rules={current['rules_total']} calibrated={current['calibrated']} "
        f"comment_only={current['comment_only']} uncalibrated={current['uncalibrated']} "
        f"unmeasured={current['unmeasured']} owner_unassigned={current['owner_unassigned']} "
        f"selection_unrecorded={current['selection_unrecorded']} "
        f"px_rules={current['px_rules']} unrecorded_unit={current['unrecorded_unit']}"
    )
    print(f"by_section: {current['by_section']}")
    print(f"by_unit: {current['by_unit']}")
    print(f"budgets: {budgets}")
    print(f"px_exemptions={len(manifest.get('px_exemption_ids') or [])} (budget {budgets.get('px_exemptions')})")
    print("migration buckets (priority -> count):")
    for bucket, info in sorted(
        (manifest.get("buckets") or {}).items(), key=lambda item: item[1]["priority"]
    ):
        print(f"  P{info['priority']} {bucket}: {info['count']} — {info['action']}")
        samples = info.get("sample_rule_ids") or []
        if samples:
            print(f"     e.g. {', '.join(samples[:limit])}")
    print("note: 分层来自 registry 当前 status/unit 与基线 budgets；不编造任何分布。")


def migration_buckets(manifest: dict[str, Any]) -> dict[str, list[str]]:
    """完整迁移清单：bucket -> rule_id 列表（按 manifest 规则顺序）。"""
    groups: dict[str, list[str]] = {}
    for rule in parse_manifest_rules(manifest):
        groups.setdefault(bucket_of(rule), []).append(str(rule["rule_id"]))
    return groups


def print_migration(manifest: dict[str, Any]) -> None:
    for bucket, rule_ids in sorted(
        migration_buckets(manifest).items(),
        key=lambda item: MIGRATION[item[0]]["priority"],
    ):
        info = MIGRATION[bucket]
        print(f"## P{info['priority']} {bucket} ({len(rule_ids)}) — {info['action']}")
        for rule_id in rule_ids:
            print(f"- {rule_id}")


def load_manifest(path: Path) -> dict[str, Any]:
    data = read_json(path)
    if not isinstance(data, dict) or data.get("kind") != KIND:
        raise ValueError(f"不是 C4 证据准入基线: {path}")
    if data.get("schema_version") != SCHEMA_VERSION:
        raise ValueError(f"evidence manifest schema_version 应为 {SCHEMA_VERSION}")
    return data


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(
        description="C4 证据准入基线：分层摘要 / 迁移清单 / 迁移后冻结（只减不增）"
    )
    parser.add_argument("--root", default=str(ROOT), help="仓库根（默认本脚本上级目录）")
    parser.add_argument("--manifest", default=None, help="证据基线 manifest 路径")
    parser.add_argument("--registry", default=None, help="registry JSON 路径")
    parser.add_argument("--px-manifest", default=None, help="px 阈值清单路径")
    parser.add_argument("--freeze", action="store_true", help="按当前 registry 重写基线（拒绝上调）")
    parser.add_argument("--json", action="store_true", help="只输出机器可读分层摘要")
    parser.add_argument("--migration", action="store_true",
                        help="输出完整规则迁移清单（bucket -> rule_id）")
    args = parser.parse_args(argv)
    root = Path(args.root).resolve()
    manifest_path = (
        Path(args.manifest) if args.manifest else root / "tools" / "calibration_evidence_manifest.json"
    )
    registry_path = Path(args.registry) if args.registry else root / REGISTRY_REL
    px_path = Path(args.px_manifest) if args.px_manifest else root / PX_MANIFEST_REL
    try:
        registry = read_json(registry_path)
        if args.freeze:
            existing = load_manifest(manifest_path) if manifest_path.is_file() else None
            manifest = build_manifest(
                registry, existing=existing, px_manifest_path=px_path
            )
            manifest_path.parent.mkdir(parents=True, exist_ok=True)
            manifest_path.write_text(
                json.dumps(manifest, ensure_ascii=False, separators=(",", ":")) + "\n",
                encoding="utf-8",
            )
            print(f"wrote {manifest_path}")
        else:
            manifest = load_manifest(manifest_path)
        if args.json:
            payload = summarize(parse_manifest_rules(manifest))
            if args.migration:
                payload["migration"] = migration_buckets(manifest)
            print(json.dumps(payload, ensure_ascii=False, sort_keys=True, separators=(",", ":")))
        elif args.migration:
            print_migration(manifest)
        else:
            print_summary(manifest)
        return 0
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        print(f"calibration_evidence: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
