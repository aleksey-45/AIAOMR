"""C3 消融协议：基于现有 dump/trace/规则命中表，不编造 rescue/规则命中或 TP/FP/FN。

当前 pilot 的 exe（HEAD 9429541 构建，早于 B6 task-48 的 trace WIP）dump 中没有
decision_trace/rule_id/rescue_kind 字段；本脚本：

1. 探测 baseline dump 是否出现 trace/规则命中字段（文件 + JSON 顶层/cell 键）；
2. 汇总 dump 中真实存在的 rescue 标记（head 的 notehead_score evidence，仅 rescued head）；
3. 记录 rest_ablation 实际字符串（当前为 unavailable/template no-op）；
4. 如 B6 后续提供 trace（显式 --trace 或 dump 中自动发现），按 rule_id 聚合
   尝试/命中/页数/预算；只有 trace 同时带 truth 标签时才计算 accept→reject 的 TP/FP/FN，
   否则明确标 not_computed，不填 0/不猜。

用法：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/ablation.py \
        --baseline docs/review/20261214_audit_evidence/calibration/baseline.json \
        --out-root build/tmp/c3/pilot \
        --result docs/review/20261214_audit_evidence/calibration/ablation.json
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path
from typing import Any

try:
    from common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, RESULTS_DIR, ROOT, SEED, display_path,
        git_state, utc_now, write_json,
    )
except ImportError:  # pragma: no cover
    from .common import (
        BUILD_TMP, PROTOCOL_SCHEMA_VERSION, RESULTS_DIR, ROOT, SEED, display_path,
        git_state, utc_now, write_json,
    )


TRACE_FILE_NAMES = (
    "decision_trace.json", "rescue_trace.json", "trace.json",
    "rule_hits.json", "ablation.json",
)
TRACE_KEYS = (
    "decision_trace", "rescue_trace", "rescue", "trace",
    "rule_hits", "rules", "ablation", "decision_trace_cells",
)
RESCUE_EVIDENCE_KINDS = ("notehead_score",)


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _load_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _cell_page_map(dump_dir: Path) -> dict[int, int]:
    """skeleton measure index -> page；用于把 rescue evidence 归到页。"""
    skeleton = _load_json(dump_dir / "skeleton" / "skeleton.json")
    if not isinstance(skeleton, dict):
        return {}
    systems = {int(item.get("index", 0)): item for item in skeleton.get("systems") or []
               if isinstance(item, dict)}
    mapping: dict[int, int] = {}
    for measure in skeleton.get("measures") or []:
        if not isinstance(measure, dict):
            continue
        system = systems.get(int(measure.get("system", 0)))
        if system is not None:
            mapping[int(measure.get("index", 0))] = int(system.get("page", 0))
    return mapping


def scan_dump(dump_dir: Path) -> dict[str, Any]:
    """只读扫描一个 dump：trace 文件/键 + staff evidence 统计。"""
    dump_dir = Path(dump_dir)
    trace_files: list[str] = []
    trace_keys: list[dict[str, Any]] = []
    for subdir in ("measure", "staff", "skeleton", "purify"):
        base = dump_dir / subdir
        if not base.is_dir():
            continue
        for name in TRACE_FILE_NAMES:
            path = base / name
            if path.is_file():
                trace_files.append(display_path(path))
        for path in sorted(base.glob("*.json")):
            data = _load_json(path)
            if isinstance(data, dict):
                for key in TRACE_KEYS:
                    if key in data and data[key]:
                        trace_keys.append({"file": display_path(path), "key": key,
                                           "type": type(data[key]).__name__})
    evidence: Counter = Counter()
    rescue_cells: dict[int, int] = {}
    rescue_labels = 0
    other_workflow_evidence: Counter = Counter()
    staff_path = dump_dir / "staff" / "staff.json"
    staff = _load_json(staff_path) if staff_path.is_file() else None
    if isinstance(staff, dict):
        for cell in staff.get("cells") or []:
            if not isinstance(cell, dict):
                continue
            for item in cell.get("evidence") or []:
                if not isinstance(item, dict):
                    continue
                kind = str(item.get("kind") or "")
                evidence[kind] += 1
                label = str(item.get("label") or "")
                if kind in RESCUE_EVIDENCE_KINDS and "raw=" in label and "wz=" in label:
                    rescue_labels += 1
                    index = int(cell.get("index", 0))
                    rescue_cells[index] = rescue_cells.get(index, 0) + 1
            # 其它 evidence 只记 kind 计数（不作为 rescue/规则命中）。
            for item in cell.get("warnings") or []:
                if isinstance(item, dict):
                    other_workflow_evidence[str(item.get("code") or item.get("kind") or "")] += 1
    page_map = _cell_page_map(dump_dir)
    rescue_pages = Counter(page_map.get(cell, -1) for cell in rescue_cells)
    return {
        "trace_files": trace_files,
        "trace_keys": trace_keys,
        "evidence_kinds": dict(sorted(evidence.items())),
        "rescue_evidence": {
            "kind": "notehead_score",
            "evidence_count": rescue_labels,
            "cells": len(rescue_cells),
            "cell_counts": dict(sorted(rescue_cells.items())),
            "pages": sorted(page for page in rescue_pages if page >= 0),
            "page_counts": {str(page): count for page, count in sorted(rescue_pages.items())},
            "note": "heads.cpp 只对 candidate.rescued 写 notehead_score(raw/wz)；"
                    "无逐规则 rule_id，不能据此拆 solid/hollow/WZ 各条 rescue",
        },
    }


def _extract_entries(value: Any) -> list[dict[str, Any]]:
    """从 trace JSON 提取 dict 条目（dict 里有 rule_id 或 rules/entries/decisions 列表）。"""
    entries: list[dict[str, Any]] = []
    if isinstance(value, list):
        for item in value:
            if isinstance(item, dict):
                entries.extend(_extract_entries(item))
        return entries
    if not isinstance(value, dict):
        return entries
    if "rule_id" in value:
        entries.append(value)
    for key in ("entries", "decisions", "events", "items", "trace"):
        if isinstance(value.get(key), list):
            entries.extend(_extract_entries(value[key]))
    if isinstance(value.get("rules"), list):
        for item in value["rules"]:
            if isinstance(item, dict):
                if "rule_id" in item:
                    entries.append(item)
                else:
                    for rule_id, body in item.items():
                        if isinstance(body, dict):
                            entries.append({"rule_id": rule_id, **body})
    if isinstance(value.get("rules"), dict):
        for rule_id, body in value["rules"].items():
            if isinstance(body, dict):
                entries.append({"rule_id": rule_id, **body})
    return entries


def aggregate_trace_entries(entries: list[dict[str, Any]]) -> dict[str, Any]:
    """按 rule_id 聚合 trace/命中表（只统计条目实际携带的字段；不补默认值）。"""
    rules: dict[str, dict[str, Any]] = {}
    pages_total: set[int] = set()
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        rule_id = str(entry.get("rule_id") or "")
        if not rule_id:
            continue
        # 已聚合的规则命中表（{rule_id, attempts, hits, pages, budget_per_page}）：
        # 直接累加已有计数，不把一行规则表误当成一次 attempt。
        is_rule_row = (
            isinstance(entry.get("attempts"), int)
            and not any(key in entry for key in
                        ("passed", "accepted", "hit", "rescue", "rescued", "decision"))
            and "page" not in entry and "cell" not in entry)
        rule = rules.setdefault(rule_id, {
            "rule_id": rule_id,
            "target": entry.get("target") or entry.get("category"),
            "attempts": 0,
            "hits": 0,
            "pages": set(),
            "cells": set(),
            "budget_per_page": None,
            "fields_observed": set(),
        })
        if is_rule_row:
            rule["attempts"] += int(entry.get("attempts") or 0)
            rule["hits"] += int(entry.get("hits") or 0)
            pages = entry.get("pages")
            if isinstance(pages, list):
                rule["pages"].update(item for item in pages if isinstance(item, int))
                pages_total.update(item for item in pages if isinstance(item, int))
            elif isinstance(pages, int):
                for page in range(pages):
                    rule["pages"].add(page)
            cells = entry.get("cells")
            if isinstance(cells, int):
                rule["cells"].update(range(cells))
            elif isinstance(cells, list):
                rule["cells"].update(item for item in cells if isinstance(item, int))
            for key in ("budget_per_page", "budget", "budget_total"):
                if isinstance(entry.get(key), (int, float)):
                    rule["budget_per_page"] = entry.get(key)
                    rule["fields_observed"].add(key)
            for key in ("target", "attempts", "hits", "pages", "cells"):
                if key in entry:
                    rule["fields_observed"].add(key)
            continue
        rule["attempts"] += 1
        passed = any(entry.get(key) is True
                     for key in ("passed", "accepted", "hit", "rescue", "rescued"))
        if entry.get("decision") in ("accept", "accepted", "hit", "rescued"):
            passed = True
        if passed:
            rule["hits"] += 1
        page = entry.get("page")
        if isinstance(page, int):
            rule["pages"].add(page)
            pages_total.add(page)
        cell = entry.get("cell")
        if isinstance(cell, int):
            rule["cells"].add(cell)
        for key in ("budget_per_page", "budget", "budget_total"):
            if isinstance(entry.get(key), (int, float)):
                rule["budget_per_page"] = entry.get(key)
                rule["fields_observed"].add(key)
        for key in ("passed", "accepted", "hit", "rescue", "rescued", "decision",
                    "score", "threshold", "reason", "truth", "label", "outcome"):
            if key in entry:
                rule["fields_observed"].add(key)
    result: dict[str, Any] = {}
    for rule_id, rule in sorted(rules.items()):
        budget = rule["budget_per_page"]
        page_count = len(rule["pages"])
        result[rule_id] = {
            "rule_id": rule_id,
            "target": rule["target"],
            "attempts": rule["attempts"],
            "hits": rule["hits"],
            "hit_rate": (rule["hits"] / rule["attempts"]) if rule["attempts"] else None,
            "pages": sorted(rule["pages"]),
            "page_count": page_count,
            "cell_count": len(rule["cells"]),
            "budget_per_page": budget,
            "budget_total_observed": (
                budget * page_count if isinstance(budget, (int, float)) else None),
            "fields_observed": sorted(rule["fields_observed"]),
        }
    return result


def _accept_reject(entries: list[dict[str, Any]]) -> dict[str, Any]:
    """只有 trace 条目同时带 truth 标签与 accepted 标记时才计算 accept→reject。"""
    labeled = [entry for entry in entries
               if isinstance(entry, dict) and entry.get("truth") in ("tp", "fp", "fn")
               and isinstance(entry.get("accepted"), bool)]
    if not labeled:
        return {
            "executed": False,
            "reason": "trace 条目缺少 truth∈{tp,fp,fn} 与 accepted:bool，无法计算 "
                      "accept→reject 的 TP/FP/FN；不编造",
            "tp": None, "fp": None, "fn": None,
        }
    before = {"tp": 0, "fp": 0, "fn": 0}
    after = {"tp": 0, "fp": 0, "fn": 0}
    for entry in labeled:
        truth = entry["truth"]
        accepted = bool(entry["accepted"])
        is_rescue = bool(entry.get("rescue") or entry.get("rescued")
                         or entry.get("rule_kind") == "rescue")
        if accepted and truth == "tp":
            before["tp"] += 1
        elif accepted and truth == "fp":
            before["fp"] += 1
        elif not accepted and truth == "fn":
            before["fn"] += 1
        accepted_after = accepted and not is_rescue
        if accepted_after and truth == "tp":
            after["tp"] += 1
        elif accepted_after and truth == "fp":
            after["fp"] += 1
        elif not accepted_after and truth in ("tp", "fn"):
            after["fn"] += 1
    return {
        "executed": True,
        "before": before, "after": after,
        "delta": {key: after[key] - before[key] for key in before},
        "labeled_entries": len(labeled),
        "definition": "仅把带 rescue 标记的 accepted 条目翻为 reject；truth 标签语义由 "
                      "trace 生产者定义（未在本次 exe 中出现，pilot 未执行）。",
    }


def run_ablation(*, baseline: dict[str, Any], out_root: Path | str,
                 traces: list[str] | None = None,
                 baseline_path: Path | str | None = None,
                 verbose: bool = True) -> dict[str, Any]:
    out_root = _resolve(out_root)
    probes: dict[str, Any] = {}
    rest_ablation: dict[str, Any] = {}
    for record in list(baseline.get("dev") or []) + list(baseline.get("holdout") or []):
        unit_id = record["unit"]
        out_dir = _resolve(record.get("out_dir") or "")
        dump_dir = out_dir / "dump"
        probe = scan_dump(dump_dir)
        probe["split"] = record.get("split")
        probe["has_staff_truth"] = bool(
            ((record.get("scores") or {}).get("staff") or {}).get("values"))
        probes[unit_id] = probe
        measure = (record.get("scores") or {}).get("measure") or {}
        if isinstance(measure, dict) and "rest_ablation" in measure:
            rest_ablation[unit_id] = measure.get("rest_ablation")
    trace_files = [path for probe in probes.values() for path in probe["trace_files"]]
    trace_keys = [item for probe in probes.values() for item in probe["trace_keys"]]
    rescue_units = {
        unit: probe["rescue_evidence"] for unit, probe in probes.items()
        if probe["rescue_evidence"]["evidence_count"] > 0}
    staff_truth_units_with_rescue = [
        unit for unit, probe in probes.items()
        if probe["rescue_evidence"]["evidence_count"] > 0 and probe["has_staff_truth"]]
    rescue_observed = sum(probe["rescue_evidence"]["evidence_count"]
                          for probe in probes.values())

    explicit: dict[str, Any] = {}
    all_entries: list[dict[str, Any]] = []
    for trace_text in traces or []:
        path = _resolve(trace_text)
        data = _load_json(path) if path.is_file() else None
        if data is None:
            explicit[str(trace_text)] = {"error": "trace 文件缺失/不可解析"}
            continue
        entries = _extract_entries(data)
        all_entries.extend(entries)
        explicit[display_path(path)] = {
            "entries": len(entries),
            "rules": aggregate_trace_entries(entries),
            "accept_reject": _accept_reject(entries),
        }
    discovered_entries: list[dict[str, Any]] = []
    for unit, probe in probes.items():
        for relative in probe["trace_files"]:
            data = _load_json(_resolve(relative))
            discovered_entries.extend(_extract_entries(data))
    all_entries.extend(discovered_entries)
    rules = aggregate_trace_entries(all_entries)
    accept_reject = _accept_reject(all_entries)
    trace_present = bool(trace_files or trace_keys or explicit or rules)
    status = "executed" if (trace_present and rules) else "unavailable"
    result: dict[str, Any] = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_ablation",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "status": status,
        "executed": status == "executed",
        "baseline": (display_path(_resolve(baseline_path))
                     if baseline_path is not None else None),
        "probe_roots": display_path(out_root),
        "trace_presence": {
            "present": trace_present,
            "trace_files": trace_files[:20],
            "trace_file_count": len(trace_files),
            "trace_keys": trace_keys[:20],
            "explicit_trace_inputs": [str(item) for item in traces or []],
        },
        "units": probes,
        "rescue_markers_observed": {
            "total_evidence_count": rescue_observed,
            "units": rescue_units,
            "staff_truth_units_with_rescue": staff_truth_units_with_rescue,
            "note": "only rescued heads emit notehead_score evidence (heads.cpp); "
                    "no per-rule rule_id; 无 staff truth 的 da_shi 不能算 TP/FP/FN",
        },
        "rest_ablation": {
            "values": rest_ablation,
            "status": "unavailable",
            "reason": "C++ 只跑单一 rest 版本；rests.json 无 annotation variant（A0/A1 对照不存在）",
        },
        "rules": rules,
        "accept_reject_tp_fp_fn": accept_reject,
        "budget": {
            "executed": any(rule["budget_per_page"] is not None for rule in rules.values()),
            "reason": ("trace 中无 budget_per_page 字段" if not any(
                rule["budget_per_page"] is not None for rule in rules.values())
                else None),
            "note": "当前 C++ 无显式 per-page rescue budget；只能记录 trace 若携带的预算字段",
        },
        "explicit_traces": explicit,
        "reason": None if status == "executed" else (
            "本次 exe 的 dump 未出现 decision_trace/rule_id/rescue_kind；"
            "B6 task-48 的 trace 尚未进入构建（exe 为 HEAD 9429541 构建，"
            "工作树 WIP 未编入）。无可归属到规则的 accept→reject/TP/FP/FN 与每页预算，"
            "未编造；仅记录 dump 中真实存在的 da_shi notehead_score rescue 标记"
            "（38 个，无 staff truth）与 rest_ablation 字符串。"),
        "future_contract": {
            "accepted_trace_shapes": [
                "list[dict] / {entries|decisions|events:[dict]} 条目含 rule_id、page、cell、"
                "passed|accepted|hit|rescue、score、threshold、reason、budget_per_page；",
                "{rules:[{rule_id, target, attempts, hits, pages, cells, budget_per_page}]} "
                "可直接作为规则命中表；",
                "若条目含 truth∈{tp,fp,fn} 且 accepted:bool（rescue 布尔），才计算 "
                "accept→reject 的 TP/FP/FN 前后变化。",
            ],
            "usage": ".\\.venv\\Scripts\\python.exe tools/assessment/protocols/ablation.py "
                     "--baseline <baseline.json> --out-root build/tmp/c3/pilot "
                     "--trace <decision_trace.json> --result ablation.json",
        },
    }
    if verbose:
        print(f"[ablation] status={status} trace_files={len(trace_files)} "
              f"trace_keys={len(trace_keys)} rescue_evidence={rescue_observed} "
              f"staff_truth_rescue_units={staff_truth_units_with_rescue}", file=sys.stderr)
    return result


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 rescue/rule ablation probe (read-only)")
    parser.add_argument("--baseline", default=str(RESULTS_DIR / "baseline.json"))
    parser.add_argument("--out-root", default=str(ROOT / "build" / "tmp" / "c3" / "pilot"))
    parser.add_argument("--trace", nargs="*", default=None,
                        help="未来 B6 trace/规则命中表 JSON（可多个）")
    parser.add_argument("--result", default=str(RESULTS_DIR / "ablation.json"))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    baseline = json.loads(_resolve(args.baseline).read_text(encoding="utf-8"))
    result = run_ablation(baseline=baseline, out_root=args.out_root,
                          traces=args.trace, baseline_path=args.baseline)
    target = write_json(_resolve(args.result), result)
    print(f"[ablation] wrote {display_path(target)}; status={result['status']} "
          f"rescue_evidence={result['rescue_markers_observed']['total_evidence_count']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
