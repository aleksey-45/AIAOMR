"""C3 消融协议：基于现有 dump/trace/规则命中表聚合，不编造规则命中或 TP/FP/FN。

B6 之后 exe 的 dump 会写 ``staff/head_decision_trace.json`` 与
``measure/rest_decision_trace.json``（schema_version=2；cells[].decision_trace[]，字段
rule_id/rule/scope/target/evidence/check_kind/score/threshold/passed/accepted/reason/cell/page，
可选 box）。本脚本：

1. 探测 baseline dump 是否出现 trace/规则命中字段（文件 + JSON 顶层/cell 键）；
2. 汇总 dump 中真实存在的扩展判定标记（head 的 notehead_score evidence，仅 extended head）；
3. 记录 rest_ablation 实际字符串（当前为 unavailable/template no-op）；
4. 自动发现并解析 B6 trace（也支持显式 --trace）：按 rule_id 聚合
   attempts/hits（hits = passed 且 accepted，与 ``measure_trace`` 同口径）/passed/accepted/
   页数/cell 数/score 范围/阈值/原因；page=-1 用 skeleton.measures[].page 回填；
   输出逐单元与逐页 attempts/hits；B6-2 起 trace 顶层 ``rule_budgets`` 声明保留规则的
   budget_per_page/budget_source/enforced=false（observed_max 监控阈值），全部声明 →
   budget_status=declared；旧/无声明 trace → not_declared（不编造预算）；
5. 只有 trace 条目同时带 truth∈{tp,fp,fn} 与 accepted:bool 时才计算禁用具名检查后的
   accept→reject TP/FP/FN；B6 trace 无逐候选正确性标签 → 明确标 not executed，不填 0/不猜。
   rule kind 由 rule_id 前缀判定：`.check.`=check、`.placement.`=placement、
   `.template.`=template，其它=rule。

用法：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/ablation.py \
        --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline_b6.json \
        --out-root build/tmp/c3/b6 \
        --result build/tmp/c3/results/ablation_b6.json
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
        ARCHIVE_DIR, BUILD_TMP, DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED,
        display_path, exe_info, git_state, reject_archive_output, sha256_file,
        thresholds_info, utc_now, write_json,
    )
except ImportError:  # pragma: no cover
    from .common import (
        ARCHIVE_DIR, BUILD_TMP, DEFAULT_RESULT_DIR, PROTOCOL_SCHEMA_VERSION, ROOT, SEED,
        display_path, exe_info, git_state, reject_archive_output, sha256_file,
        thresholds_info, utc_now, write_json,
    )


TRACE_FILE_NAMES = (
    "decision_trace.json", "trace.json",
    "rule_hits.json", "ablation.json",
    "head_decision_trace.json", "rest_decision_trace.json",
)
B6_TRACE_NAMES = ("head_decision_trace.json", "rest_decision_trace.json")
TRACE_KEYS = (
    "decision_trace", "trace",
    "rule_hits", "rules", "ablation", "decision_trace_cells",
)
EXTENDED_EVIDENCE_KINDS = ("notehead_score",)


def _resolve(path_text: str | Path) -> Path:
    path = Path(path_text)
    return path if path.is_absolute() else (ROOT / path).resolve()


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _load_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None


def _extract_rule_budgets(data: Any) -> dict[str, dict[str, Any]]:
    """读取 trace 顶层 rule_budgets（list 或 {rule_id: body}）；无效项跳过。"""
    out: dict[str, dict[str, Any]] = {}
    if not isinstance(data, dict):
        return out
    raw = data.get("rule_budgets")
    if isinstance(raw, dict):
        items = [{"rule_id": rule_id, **body} for rule_id, body in raw.items()
                 if isinstance(rule_id, str) and isinstance(body, dict)]
    elif isinstance(raw, list):
        items = [item for item in raw if isinstance(item, dict)]
    else:
        items = []
    for item in items:
        rule_id = item.get("rule_id")
        budget = item.get("budget_per_page")
        if not isinstance(rule_id, str) or not _is_number(budget) or budget <= 0:
            continue
        source = item.get("budget_source")
        enforced = item.get("enforced")
        out[rule_id] = {
            "budget_per_page": budget,
            "budget_source": source if isinstance(source, str) else "unspecified",
            "enforced": enforced if isinstance(enforced, bool) else False,
        }
    return out


def _cell_page_map(dump_dir: Path) -> dict[int, int]:
    """skeleton measure index -> page；优先 measures[].page，其次 systems[].page。"""
    skeleton = _load_json(dump_dir / "skeleton" / "skeleton.json")
    if not isinstance(skeleton, dict):
        return {}
    systems = {int(item.get("index", 0)): item for item in skeleton.get("systems") or []
               if isinstance(item, dict)}
    mapping: dict[int, int] = {}
    for measure in skeleton.get("measures") or []:
        if not isinstance(measure, dict):
            continue
        index = measure.get("index")
        if not _is_int(index):
            continue
        page = measure.get("page")
        if _is_int(page):
            mapping[index] = page
            continue
        system = systems.get(int(measure.get("system", 0)))
        if system is not None and _is_int(system.get("page")):
            mapping[index] = int(system["page"])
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
    trace_files = sorted(trace_files)
    evidence: Counter = Counter()
    extended_cells: dict[int, int] = {}
    extended_labels = 0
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
                if kind in EXTENDED_EVIDENCE_KINDS and "raw=" in label and "wz=" in label:
                    extended_labels += 1
                    index = int(cell.get("index", 0))
                    extended_cells[index] = extended_cells.get(index, 0) + 1
            # 其它 evidence 只记 kind 计数（不作为规则命中）。
            for item in cell.get("warnings") or []:
                if isinstance(item, dict):
                    other_workflow_evidence[str(item.get("code") or item.get("kind") or "")] += 1
    page_map = _cell_page_map(dump_dir)
    extended_pages = Counter(page_map.get(cell, -1) for cell in extended_cells)
    return {
        "trace_files": trace_files,
        "trace_keys": trace_keys,
        "evidence_kinds": dict(sorted(evidence.items())),
        "extended_evidence": {
            "kind": "notehead_score",
            "evidence_count": extended_labels,
            "cells": len(extended_cells),
            "cell_counts": dict(sorted(extended_cells.items())),
            "pages": sorted(page for page in extended_pages if page >= 0),
            "page_counts": {str(page): count for page, count in sorted(extended_pages.items())},
            "note": "heads.cpp 只对 candidate.extended 写 notehead_score(raw/wz)；"
                    "无逐规则 rule_id，不能据此拆各条检查",
        },
    }


def _extract_entries(value: Any) -> list[dict[str, Any]]:
    """从 trace JSON 提取 dict 条目：B6 cells[].decision_trace[]、顶层 list、规则表等。"""
    entries: list[dict[str, Any]] = []
    if isinstance(value, list):
        for item in value:
            if isinstance(item, dict):
                entries.extend(_extract_entries(item))
        return entries
    if not isinstance(value, dict):
        return entries
    # B6 trace：{cells:[{index, decision_trace:[entry,...]}]}；cell 缺省时用外层 index。
    for cell in value.get("cells") or []:
        if not isinstance(cell, dict):
            continue
        cell_index = cell.get("index")
        for item in cell.get("decision_trace") or []:
            if not isinstance(item, dict) or not item.get("rule_id"):
                continue
            entry = dict(item)
            if not _is_int(entry.get("cell")) and _is_int(cell_index):
                entry["cell"] = cell_index
            entries.append(entry)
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


def _entry_is_hit(entry: dict[str, Any]) -> bool:
    """命中口径：B6 条目同时有 passed/accepted 时 = passed 且 accepted；
    合成条目/规则表沿用 passed|accepted|hit|decision 的任一正向标记。"""
    if isinstance(entry.get("passed"), bool) and isinstance(entry.get("accepted"), bool):
        return entry["passed"] and entry["accepted"]
    if entry.get("decision") in ("accept", "accepted", "hit"):
        return True
    return any(entry.get(key) is True for key in ("passed", "accepted", "hit"))


def _entry_kind(entry: dict[str, Any]) -> str:
    rule_id = str(entry.get("rule_id") or "")
    if ".placement." in rule_id:
        return "placement"
    if ".check." in rule_id:
        return "check"
    if ".template." in rule_id:
        return "template"
    return "rule"


def _entry_is_check_marked(entry: dict[str, Any]) -> bool:
    kind = entry.get("check_kind")
    return bool(entry.get("check")
                or entry.get("rule_kind") == "check"
                or (isinstance(kind, str) and kind not in ("", "none")))


def aggregate_trace_entries(entries: list[dict[str, Any]]) -> dict[str, Any]:
    """按 rule_id 聚合 trace/命中表（只统计条目实际携带的字段；不补默认值）。"""
    buckets: dict[str, dict[str, Any]] = {}
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        rule_id = str(entry.get("rule_id") or "")
        if not rule_id:
            continue
        rule = buckets.setdefault(rule_id, {
            "rule_id": rule_id,
            "scope": None, "target": None, "rule": None,
            "evidence": None, "check_kind": None,
            "kind": _entry_kind(entry),
            "attempts": 0, "hits": 0,
            "passed_count": 0, "accepted_count": 0,
            "passed_observed": False, "accepted_observed": False,
            "pages": set(), "cells": set(),
            "hit_pages": set(), "hit_cells": set(),
            "attempts_by_page": Counter(), "hits_by_page": Counter(),
            "budget_per_page": None,
            "budget_source": None, "enforced": None,
            "scores": [], "thresholds": [], "reasons": Counter(),
            "fields_observed": set(),
        })
        for key in ("scope", "rule", "evidence", "check_kind"):
            if rule[key] is None and isinstance(entry.get(key), str) and entry.get(key):
                rule[key] = entry[key]
        if rule["target"] is None:
            target = entry.get("target") or entry.get("category")
            if isinstance(target, str) and target:
                rule["target"] = target

        # 已聚合的规则命中表（{rule_id, attempts, hits, pages, budget_per_page}）：
        # 直接累加已有计数，不把一行规则表误当成一次 attempt。
        is_rule_row = (
            _is_int(entry.get("attempts"))
            and not any(key in entry for key in
                        ("passed", "accepted", "hit", "decision"))
            and "page" not in entry and "cell" not in entry)
        if is_rule_row:
            rule["attempts"] += int(entry.get("attempts") or 0)
            rule["hits"] += int(entry.get("hits") or 0)
            pages = entry.get("pages")
            if isinstance(pages, list):
                rule["pages"].update(item for item in pages if _is_int(item))
            elif _is_int(pages):
                rule["pages"].update(range(pages))
            cells = entry.get("cells")
            if _is_int(cells):
                rule["cells"].update(range(cells))
            elif isinstance(cells, list):
                rule["cells"].update(item for item in cells if _is_int(item))
            for key in ("budget_per_page", "budget", "budget_total"):
                if _is_number(entry.get(key)):
                    rule["budget_per_page"] = entry.get(key)
                    rule["fields_observed"].add(key)
            if isinstance(entry.get("budget_source"), str):
                rule["budget_source"] = entry["budget_source"]
                rule["fields_observed"].add("budget_source")
            if isinstance(entry.get("enforced"), bool):
                rule["enforced"] = entry["enforced"]
                rule["fields_observed"].add("enforced")
            for key in ("target", "attempts", "hits", "pages", "cells"):
                if key in entry:
                    rule["fields_observed"].add(key)
            continue

        rule["attempts"] += 1
        hit = _entry_is_hit(entry)
        if hit:
            rule["hits"] += 1
        if isinstance(entry.get("passed"), bool):
            rule["passed_observed"] = True
            if entry["passed"]:
                rule["passed_count"] += 1
        if isinstance(entry.get("accepted"), bool):
            rule["accepted_observed"] = True
            if entry["accepted"]:
                rule["accepted_count"] += 1
        page = entry.get("page")
        if _is_int(page):
            rule["pages"].add(page)
            rule["attempts_by_page"][page] += 1
            if hit:
                rule["hit_pages"].add(page)
                rule["hits_by_page"][page] += 1
        cell = entry.get("cell")
        if _is_int(cell):
            rule["cells"].add(cell)
            if hit:
                rule["hit_cells"].add(cell)
        for key in ("budget_per_page", "budget", "budget_total"):
            if _is_number(entry.get(key)):
                rule["budget_per_page"] = entry.get(key)
                rule["fields_observed"].add(key)
        if isinstance(entry.get("budget_source"), str):
            rule["budget_source"] = entry["budget_source"]
            rule["fields_observed"].add("budget_source")
        if isinstance(entry.get("enforced"), bool):
            rule["enforced"] = entry["enforced"]
            rule["fields_observed"].add("enforced")
        if _is_number(entry.get("score")):
            rule["scores"].append(float(entry["score"]))
        if _is_number(entry.get("threshold")):
            rule["thresholds"].append(float(entry["threshold"]))
        reason = entry.get("reason")
        if isinstance(reason, str) and reason:
            rule["reasons"][reason] += 1
        for key in ("passed", "accepted", "hit", "decision",
                    "score", "threshold", "reason", "truth", "label", "outcome",
                    "scope", "rule", "evidence", "check_kind", "target"):
            if key in entry:
                rule["fields_observed"].add(key)

    result: dict[str, Any] = {}
    for rule_id, rule in sorted(buckets.items()):
        budget = rule["budget_per_page"]
        page_count = len(rule["pages"])
        passed = rule["passed_count"] if rule["passed_observed"] else None
        accepted = rule["accepted_count"] if rule["accepted_observed"] else None
        passed_not_accepted = (passed - rule["hits"]
                               if rule["passed_observed"] and rule["accepted_observed"]
                               else None)
        scores = rule["scores"]
        result[rule_id] = {
            "rule_id": rule_id,
            "scope": rule["scope"],
            "target": rule["target"],
            "rule": rule["rule"],
            "evidence": rule["evidence"],
            "check_kind": rule["check_kind"],
            "kind": rule["kind"],
            "attempts": rule["attempts"],
            "hits": rule["hits"],
            "hit_rate": (rule["hits"] / rule["attempts"]) if rule["attempts"] else None,
            "passed": passed,
            "accepted": accepted,
            "passed_not_accepted": passed_not_accepted,
            "pages": sorted(rule["pages"]),
            "page_count": page_count,
            "hit_pages": sorted(rule["hit_pages"]),
            "hit_page_count": len(rule["hit_pages"]),
            "attempt_cells": sorted(rule["cells"]),
            "cell_count": len(rule["cells"]),
            "hit_cells": sorted(rule["hit_cells"]),
            "attempts_by_page": {str(page): count
                                 for page, count in sorted(rule["attempts_by_page"].items())},
            "hits_by_page": {str(page): count
                             for page, count in sorted(rule["hits_by_page"].items())},
            "budget_per_page": budget,
            "budget_source": rule["budget_source"],
            "enforced": rule["enforced"],
            "budget_total_observed": (
                budget * page_count if _is_number(budget) else None),
            "budget_status": "declared" if budget is not None else "not_declared",
            "score_min": min(scores) if scores else None,
            "score_max": max(scores) if scores else None,
            "thresholds": sorted(set(rule["thresholds"])),
            "reasons": dict(sorted(rule["reasons"].items())),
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
            "status": "not_computed",
            "reason": "trace 条目缺少逐候选 truth∈{tp,fp,fn} 标签（B6 trace 只有 rule_id/"
                      "passed/accepted/score/threshold/reason，不携带 correctness label，"
                      "C6 calibration 同为 N/A）；无法计算 accept→reject 的 TP/FP/FN；不编造。"
                      "已实测的 accepted 数见 rules/passed_not_accepted，仅表示规则命中量。",
            "tp": None, "fp": None, "fn": None,
        }
    before = {"tp": 0, "fp": 0, "fn": 0}
    after = {"tp": 0, "fp": 0, "fn": 0}
    for entry in labeled:
        truth = entry["truth"]
        accepted = bool(entry["accepted"])
        is_check = _entry_is_check_marked(entry)
        if accepted and truth == "tp":
            before["tp"] += 1
        elif accepted and truth == "fp":
            before["fp"] += 1
        elif not accepted and truth == "fn":
            before["fn"] += 1
        accepted_after = accepted and not is_check
        if accepted_after and truth == "tp":
            after["tp"] += 1
        elif accepted_after and truth == "fp":
            after["fp"] += 1
        elif not accepted_after and truth in ("tp", "fn"):
            after["fn"] += 1
    return {
        "executed": True,
        "status": "computed",
        "before": before, "after": after,
        "delta": {key: after[key] - before[key] for key in before},
        "labeled_entries": len(labeled),
        "definition": "仅把带具名检查标记（check_kind 非空或 check=True）的 accepted 条目"
                      "翻为 reject；truth 标签语义由 trace 生产者定义。",
    }


def _new_page_bucket() -> dict[str, Any]:
    return {
        "attempts": 0, "hits": 0,
        "check_attempts": 0, "check_hits": 0,
        "placement_attempts": 0, "placement_hits": 0,
        "template_attempts": 0, "template_hits": 0,
        "rules": {},
    }


def _per_page(entries: list[dict[str, Any]],
              known_pages: list[int]) -> list[dict[str, Any]]:
    buckets: dict[int, dict[str, Any]] = {page: _new_page_bucket() for page in known_pages}
    for entry in entries:
        page = entry.get("page")
        page = page if _is_int(page) and page >= 0 else -1
        bucket = buckets.setdefault(page, _new_page_bucket())
        hit = _entry_is_hit(entry)
        kind = _entry_kind(entry)
        bucket["attempts"] += 1
        if hit:
            bucket["hits"] += 1
        if kind in ("check", "placement", "template"):
            bucket[f"{kind}_attempts"] += 1
            if hit:
                bucket[f"{kind}_hits"] += 1
        rule_id = str(entry.get("rule_id") or "")
        rule = bucket["rules"].setdefault(rule_id, {"attempts": 0, "hits": 0})
        rule["attempts"] += 1
        if hit:
            rule["hits"] += 1
    rows: list[dict[str, Any]] = []
    for page in sorted(buckets):
        bucket = buckets[page]
        rows.append({
            "page": page,
            **{key: bucket[key] for key in (
                "attempts", "hits", "check_attempts", "check_hits",
                "placement_attempts", "placement_hits",
                "template_attempts", "template_hits")},
            "rules": dict(sorted(bucket["rules"].items())),
        })
    return rows


def run_ablation(*, baseline: dict[str, Any], out_root: Path | str,
                 traces: list[str] | None = None,
                 baseline_path: Path | str | None = None,
                 verbose: bool = True) -> dict[str, Any]:
    out_root = _resolve(out_root)
    probes: dict[str, Any] = {}
    unit_dumps: dict[str, Path] = {}
    rest_ablation: dict[str, Any] = {}
    for record in list(baseline.get("dev") or []) + list(baseline.get("holdout") or []):
        unit_id = record["unit"]
        out_dir = _resolve(record.get("out_dir") or "")
        dump_dir = out_dir / "dump"
        probe = scan_dump(dump_dir)
        probe["split"] = record.get("split")
        probe["has_staff_truth"] = bool(
            ((record.get("scores") or {}).get("staff") or {}).get("values"))
        if record.get("out_dir"):
            probe["out_dir"] = display_path(out_dir)
        probes[unit_id] = probe
        unit_dumps[unit_id] = dump_dir
        measure = (record.get("scores") or {}).get("measure") or {}
        if isinstance(measure, dict) and "rest_ablation" in measure:
            rest_ablation[unit_id] = measure.get("rest_ablation")
    trace_files = [path for probe in probes.values() for path in probe["trace_files"]]
    trace_keys = [item for probe in probes.values() for item in probe["trace_keys"]]
    extended_units = {
        unit: probe["extended_evidence"] for unit, probe in probes.items()
        if probe["extended_evidence"]["evidence_count"] > 0}
    staff_truth_units_with_extended = [
        unit for unit, probe in probes.items()
        if probe["extended_evidence"]["evidence_count"] > 0 and probe["has_staff_truth"]]
    extended_observed = sum(probe["extended_evidence"]["evidence_count"]
                          for probe in probes.values())

    explicit: dict[str, Any] = {}
    explicit_entries: list[dict[str, Any]] = []
    budget_declarations: dict[str, dict[str, Any]] = {}
    for trace_text in traces or []:
        path = _resolve(trace_text)
        data = _load_json(path) if path.is_file() else None
        if data is None:
            explicit[str(trace_text)] = {"error": "trace 文件缺失/不可解析"}
            continue
        budget_declarations.update(_extract_rule_budgets(data))
        entries = _extract_entries(data)
        explicit_entries.extend(entries)
        explicit[display_path(path)] = {
            "entries": len(entries),
            "rules": aggregate_trace_entries(entries),
            "accept_reject": _accept_reject(entries),
        }

    discovered_by_unit: dict[str, list[dict[str, Any]]] = {}
    discovered_entries: list[dict[str, Any]] = []
    for unit, probe in probes.items():
        page_map = _cell_page_map(unit_dumps[unit])
        entries: list[dict[str, Any]] = []
        versions: dict[str, int] = {}
        for relative in probe["trace_files"]:
            path = _resolve(relative)
            data = _load_json(path)
            if not isinstance(data, dict):
                continue
            budget_declarations.update(_extract_rule_budgets(data))
            version = data.get("schema_version")
            if _is_int(version):
                versions[path.name] = version
            for entry in _extract_entries(data):
                item = dict(entry)
                page = item.get("page")
                if not _is_int(page) or page < 0:
                    cell = item.get("cell")
                    if _is_int(cell) and cell in page_map:
                        item["page"] = page_map[cell]
                item["_unit"] = unit
                entries.append(item)
        discovered_by_unit[unit] = entries
        discovered_entries.extend(entries)
        probe["trace_schema_versions"] = versions
        probe["trace_entry_count"] = len(entries)
        probe["trace_hits"] = sum(1 for entry in entries if _entry_is_hit(entry))
        probe["trace_rule_ids"] = sorted(
            {str(entry.get("rule_id")) for entry in entries if entry.get("rule_id")})
        probe["trace_pages"] = sorted(
            {entry["page"] for entry in entries
             if _is_int(entry.get("page")) and entry["page"] >= 0})
        probe["trace_unknown_page_entries"] = sum(
            1 for entry in entries
            if not _is_int(entry.get("page")) or entry["page"] < 0)

    all_entries = explicit_entries + discovered_entries
    rules = aggregate_trace_entries(all_entries)
    rules_by_unit = {unit: aggregate_trace_entries(entries)
                     for unit, entries in discovered_by_unit.items()}
    # B6-2：把顶层 rule_budgets 声明挂到聚合后的规则上（未声明的保留 None → not_declared）。
    def _apply_budgets(rule_map: dict[str, dict[str, Any]]) -> None:
        for rule_id, rule in rule_map.items():
            decl = budget_declarations.get(rule_id)
            if decl is None:
                continue
            budget = decl["budget_per_page"]
            rule["budget_per_page"] = budget
            rule["budget_source"] = decl["budget_source"]
            rule["enforced"] = decl["enforced"]
            rule["budget_status"] = "declared"
            rule["budget_total_observed"] = (
                budget * len(rule.get("pages") or []) if _is_number(budget) else None)
    _apply_budgets(rules)
    for rule_map in rules_by_unit.values():
        _apply_budgets(rule_map)
    for item in explicit.values():
        if isinstance(item.get("rules"), dict):
            _apply_budgets(item["rules"])
    per_page = {unit: _per_page(entries, sorted(set(_cell_page_map(unit_dumps[unit]).values())))
                for unit, entries in discovered_by_unit.items()}

    by_scope: dict[str, dict[str, Any]] = {}
    for rule in rules.values():
        scope = rule.get("scope") or "unknown"
        bucket = by_scope.setdefault(scope, {
            "scope": scope, "attempts": 0, "hits": 0,
            "passed": 0, "accepted": 0, "rules": []})
        bucket["attempts"] += rule["attempts"]
        bucket["hits"] += rule["hits"]
        if rule["passed"] is not None:
            bucket["passed"] += rule["passed"]
        if rule["accepted"] is not None:
            bucket["accepted"] += rule["accepted"]
        bucket["rules"].append(rule["rule_id"])
    for bucket in by_scope.values():
        bucket["rules"].sort()
        bucket["hit_rate"] = (bucket["hits"] / bucket["attempts"]
                              if bucket["attempts"] else None)

    accept_reject = _accept_reject(all_entries)
    trace_present = bool(trace_files or trace_keys or explicit or rules)
    status = "executed" if (trace_present and rules) else "unavailable"
    budget_declared = any(rule["budget_per_page"] is not None for rule in rules.values())
    declared_budgets = {
        rule_id: {"budget_per_page": rule.get("budget_per_page"),
                  "budget_source": rule.get("budget_source"),
                  "enforced": rule.get("enforced")}
        for rule_id, rule in rules.items() if rule.get("budget_per_page") is not None}
    budget_sources = sorted({str(item["budget_source"]) for item in declared_budgets.values()
                             if item.get("budget_source")})
    budget_enforced = (
        any(bool(item.get("enforced")) for item in declared_budgets.values())
        if declared_budgets else None)

    baseline_sha = None
    if baseline_path is not None:
        resolved_baseline = _resolve(baseline_path)
        if resolved_baseline.is_file():
            baseline_sha = sha256_file(resolved_baseline)
    result: dict[str, Any] = {
        "schema_version": PROTOCOL_SCHEMA_VERSION,
        "kind": "c3_ablation",
        "generated_at": utc_now(),
        "seed": SEED,
        "git": git_state(),
        "exe": exe_info(),
        "thresholds": thresholds_info(),
        "invocation": {
            "argv": [display_path(Path(sys.argv[0])) if sys.argv and sys.argv[0] else "",
                     *sys.argv[1:]],
            "cwd": str(ROOT),
        },
        "status": status,
        "executed": status == "executed",
        "baseline": (display_path(_resolve(baseline_path))
                     if baseline_path is not None else None),
        "baseline_sha256": baseline_sha,
        "probe_roots": display_path(out_root),
        "trace_presence": {
            "present": trace_present,
            "trace_files": trace_files[:20],
            "trace_file_count": len(trace_files),
            "trace_keys": trace_keys[:20],
            "explicit_trace_inputs": [str(item) for item in traces or []],
        },
        "units": probes,
        "rules": rules,
        "rules_by_unit": rules_by_unit,
        "by_scope": dict(sorted(by_scope.items())),
        "per_page": per_page,
        "extended_markers_observed": {
            "total_evidence_count": extended_observed,
            "units": extended_units,
            "staff_truth_units_with_extended": staff_truth_units_with_extended,
            "note": "only extended heads emit notehead_score evidence (heads.cpp); "
                    "no per-rule rule_id; 无 staff truth 的 da_shi 不能算 TP/FP/FN",
        },
        "rest_ablation": {
            "values": rest_ablation,
            "status": "unavailable",
            "reason": "C++ 只跑单一 rest 版本；rests.json 无 annotation variant（A0/A1 对照不存在）",
        },
        "accept_reject_tp_fp_fn": accept_reject,
        "budget": {
            "executed": budget_declared,
            "budget_status": "declared" if budget_declared else "not_declared",
            "enforced": budget_enforced,
            "budget_source": "; ".join(budget_sources) if budget_sources else None,
            "declared_rules": sorted(declared_budgets),
            "per_rule": declared_budgets,
            "reason": (None if budget_declared else
                       "B6 trace 无 budget_per_page/budget/budget_total 字段：B6 第一阶段"
                       "只观测、无显式每页预算（与 C6 budget_status=not_declared 同口径）；"
                       "按页 attempts/hits 已实测，见 per_page"),
            "note": ("B6-2：trace 顶层 rule_budgets 声明保留规则的 budget_per_page"
                     "（observed_max 监控阈值，enforced=false，只观测、不截断、不改判定）；"
                     "budget_total_observed=budget_per_page*观测页数，仅监控口径"
                     if budget_declared else
                     "当前 trace 未携带 rule_budgets；只能记录 trace 若携带的预算字段"),
        },
        "explicit_traces": explicit,
        "coverage": {
            "units": list(probes),
            "units_with_trace": [unit for unit, probe in probes.items()
                                 if probe.get("trace_entry_count")],
            "units_without_trace": [unit for unit, probe in probes.items()
                                    if not probe.get("trace_entry_count")],
            "units_with_staff_truth": [unit for unit, probe in probes.items()
                                       if probe.get("has_staff_truth")],
            "baseline_dev_units": [record.get("unit") for record in baseline.get("dev") or []],
            "baseline_holdout_units": [record.get("unit")
                                       for record in baseline.get("holdout") or []],
            "notes": [
                "本次为选定 dev 子集的 baseline+ablation 续跑；未重跑扰动/OOD 与 holdout。",
                ("B6 trace 只有 rule/passed/accepted/score/reason，无逐候选 truth 标签："
                 "attempts/hits 可算，accept→reject 的 TP/FP/FN 不可算（未编造）。"),
                ("B6-2：rule_budgets 声明保留规则 budget_per_page（observed_max，"
                 "enforced=false，仅监控）；per_page 给实测 attempts/hits。"
                 if budget_declared else
                 "B6 无显式每页预算：budget_status=not_declared；per_page 给实测 attempts/hits。"),
            ],
        },
        "reason": None if status == "executed" else (
            "本次 baseline dump 未出现 B6 decision trace（head_decision_trace.json / "
            "rest_decision_trace.json）或 rule_id 条目；可能使用了旧 exe/旧 dump。"
            "无可归属到规则的 attempts/hits 与 accept→reject/TP/FP/FN，未编造；"
            "仅记录 dump 中真实存在的 notehead_score 扩展判定标记与 rest_ablation 字符串。"),
        "future_contract": {
            "accepted_trace_shapes": [
                ("B6/B6-2：{schema_version:2, rule_budgets:[{rule_id, budget_per_page, "
                 "budget_source, enforced}], cells:[{index, decision_trace:[{rule_id, rule, "
                 "scope, target, evidence, check_kind, score, threshold, passed, accepted, "
                 "reason, cell, page, box?}]}]}；page=-1 时由 skeleton.measures[].page 回填；"
                 "hits = passed 且 accepted；budget_status=declared 要求全部观测规则有声明；"),
                ("list[dict] / {entries|decisions|events:[dict]} 条目含 rule_id、page、cell、"
                 "passed|accepted|hit、score、threshold、reason、budget_per_page；"),
                ("{rules:[{rule_id, target, attempts, hits, pages, cells, budget_per_page}]} "
                 "可直接作为规则命中表；"),
                ("若条目含 truth∈{tp,fp,fn} 且 accepted:bool（具名检查标记 check_kind），"
                 "才计算禁用具名检查后的 accept→reject TP/FP/FN 前后变化；"
                 "B6 当前不携带逐候选 truth。"),
            ],
            "usage": ".\\.venv\\Scripts\\python.exe tools/assessment/protocols/ablation.py "
                     "--baseline <baseline.json> --out-root build/tmp/c3/b6 "
                     "--result build/tmp/c3/results/ablation_b6.json",
        },
    }
    if verbose:
        print(f"[ablation] status={status} trace_files={len(trace_files)} "
              f"trace_entries={len(all_entries)} rules={len(rules)} "
              f"extended_evidence={extended_observed} "
              f"staff_truth_extended_units={staff_truth_units_with_extended} "
              f"accept_reject={accept_reject['status']} "
              f"budget={result['budget']['budget_status']}", file=sys.stderr)
    return result


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="C3 rule ablation probe (read-only)")
    parser.add_argument("--baseline", default=str(ARCHIVE_DIR / "baseline.json"))
    parser.add_argument("--out-root", default=str(ROOT / "build" / "tmp" / "c3" / "pilot"))
    parser.add_argument("--trace", nargs="*", default=None,
                        help="附加的 trace/规则命中表 JSON（可多个；dump 内 B6 trace 自动发现）")
    parser.add_argument("--result", default=str(DEFAULT_RESULT_DIR / "ablation.json"))
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    baseline = json.loads(_resolve(args.baseline).read_text(encoding="utf-8"))
    result = run_ablation(baseline=baseline, out_root=args.out_root,
                          traces=args.trace, baseline_path=args.baseline)
    target = write_json(reject_archive_output(_resolve(args.result)), result)
    print(f"[ablation] wrote {display_path(target)}; status={result['status']} "
          f"rules={len(result['rules'])} "
          f"extended_evidence={result['extended_markers_observed']['total_evidence_count']} "
          f"accept_reject={result['accept_reject_tp_fp_fn']['status']} "
          f"budget={result['budget']['budget_status']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
