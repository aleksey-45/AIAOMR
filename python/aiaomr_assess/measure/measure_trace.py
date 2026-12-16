"""B6 decision trace 读取与 rescue 统计（只观测；不改任何判定/阈值）。

C++ 在 ``dump/staff/head_decision_trace.json`` 与 ``dump/measure/rest_decision_trace.json``
（schema_version=1）写出 head/rest 的 rescue/override 规则评估；旧 ``staff.json`` /
``rests.json`` 的字段、schema 与字节保持不变。本模块只读这些 trace 文件做聚合：

- page 在 measure 层 trace 中固定 -1（不读 crop.page，遵守白名单）；这里按
  ``skeleton.json`` 的 ``measures[].page`` 回填并按页统计。
- attempts = rescue/override trace 条目数；hits = ``passed`` 且 ``accepted`` 的条目数；
  hit_rate = hits/attempts。
- B6-2 起 trace 文件顶层 ``rule_budgets`` 声明保留规则的
  ``budget_per_page/budget_source/enforced``（observed_max 监控阈值，enforced=false）。
  本模块按 rule_id 关联预算：全部观测规则都有声明 → budget_status=declared，聚合
  budget_per_page=各规则预算之和、budget_total=budget_per_page*pages；
  部分声明 → partial；旧/无声明 trace → not_declared（budget_* 为 None，不编造）。
- calibration 需要逐候选 score/correct 配对标签；trace 不携带逐候选正确性标签 → 不产出
  校准样本，C6 calibration 保持 N/A + reason。
"""

from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Any

TRACE_SCHEMA_VERSION = 1
HEAD_TRACE_NAME = "head_decision_trace.json"
REST_TRACE_NAME = "rest_decision_trace.json"


def _read_json(path: Path) -> dict[str, Any] | None:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def _as_float(value: Any) -> float | None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    result = float(value)
    return result if math.isfinite(result) else None


def _rate(hits: int, attempts: int) -> float | None:
    return hits / attempts if attempts > 0 else None


def _layout(dump_root: Path) -> dict[str, Any]:
    """定位 trace 文件：dump 根（staff/、measure/、skeleton/）或 review/json 平铺目录。"""
    root = Path(dump_root)
    if (root / "dump").is_dir():
        root = root / "dump"
    variants = [
        (root, root / "staff" / HEAD_TRACE_NAME, root / "measure" / REST_TRACE_NAME,
         root / "skeleton" / "skeleton.json"),
        (root, root / HEAD_TRACE_NAME, root / REST_TRACE_NAME, root / "skeleton.json"),
    ]
    for base, head, rest, skeleton in variants:
        if head.is_file() or rest.is_file():
            return {"base": base, "head": head if head.is_file() else None,
                    "rest": rest if rest.is_file() else None,
                    "skeleton": skeleton if skeleton.is_file() else None}
    return {"base": root, "head": None, "rest": None, "skeleton": None}


def _skeleton_pages(skeleton_path: Path | None) -> tuple[dict[int, int], list[int]]:
    if skeleton_path is None:
        return {}, []
    skel = _read_json(skeleton_path)
    if not isinstance(skel, dict):
        return {}, []
    cell_pages: dict[int, int] = {}
    for measure in skel.get("measures") or []:
        if not isinstance(measure, dict):
            continue
        index = measure.get("index")
        page = measure.get("page")
        if isinstance(index, int) and not isinstance(index, bool) \
                and isinstance(page, int) and not isinstance(page, bool):
            cell_pages[index] = page
    return cell_pages, sorted(set(cell_pages.values()))


def load_trace_files(dump_root: Path | str) -> dict[str, Any]:
    """读 head/rest trace 文件并展开为带 cell/page 的条目列表（未知文件 → present=False）。"""
    layout = _layout(Path(dump_root))
    entries: list[dict[str, Any]] = []
    files: dict[str, str | None] = {"head": None, "rest": None}
    schema_versions: dict[str, int | None] = {"head": None, "rest": None}
    rule_budgets: dict[str, dict[str, Any]] = {}
    errors: list[str] = []
    present = False
    for scope in ("head", "rest"):
        path = layout[scope]
        if path is None:
            continue
        present = True
        files[scope] = str(path)
        raw = _read_json(path)
        if raw is None:
            errors.append(f"{path.name} 不可解析")
            continue
        version = raw.get("schema_version")
        if isinstance(version, int) and not isinstance(version, bool):
            schema_versions[scope] = version
        raw_budgets = raw.get("rule_budgets")
        if isinstance(raw_budgets, list):
            raw_budgets = {
                item.get("rule_id"): item for item in raw_budgets
                if isinstance(item, dict) and isinstance(item.get("rule_id"), str)
            }
        if isinstance(raw_budgets, dict):
            for rule_id, item in raw_budgets.items():
                if not isinstance(rule_id, str) or not isinstance(item, dict):
                    continue
                budget = _as_float(item.get("budget_per_page"))
                if budget is None or budget <= 0:
                    continue
                source = item.get("budget_source")
                enforced = item.get("enforced")
                rule_budgets[rule_id] = {
                    "scope": scope,
                    "budget_per_page": int(budget) if budget.is_integer() else budget,
                    "budget_source": source if isinstance(source, str) else "unspecified",
                    "enforced": enforced if isinstance(enforced, bool) else False,
                }
        for cell in raw.get("cells") or []:
            if not isinstance(cell, dict):
                continue
            cell_index = cell.get("index")
            items = cell.get("decision_trace")
            if not isinstance(items, list):
                continue
            for item in items:
                if not isinstance(item, dict):
                    continue
                entry = dict(item)
                if not isinstance(entry.get("cell"), int) or isinstance(entry.get("cell"), bool):
                    entry["cell"] = cell_index
                if not isinstance(entry.get("scope"), str) or not entry.get("scope"):
                    entry["scope"] = scope
                if not isinstance(entry.get("page"), int) or isinstance(entry.get("page"), bool):
                    entry["page"] = -1
                entries.append(entry)
    cell_pages, skeleton_pages = _skeleton_pages(layout["skeleton"])
    return {
        "present": present,
        "dump_root": str(layout["base"]),
        "files": files,
        "schema_versions": schema_versions,
        "errors": errors,
        "rule_budgets": rule_budgets,
        "entries": entries,
        "cell_pages": cell_pages,
        "skeleton_pages": skeleton_pages,
    }


def _is_rescue(entry: dict[str, Any]) -> bool:
    kind = entry.get("rescue_kind")
    return isinstance(kind, str) and kind not in ("", "none")


def _is_hit(entry: dict[str, Any]) -> bool:
    return entry.get("passed") is True and entry.get("accepted") is True


def _page_of(entry: dict[str, Any], cell_pages: dict[int, int]) -> int:
    page = entry.get("page")
    if isinstance(page, int) and not isinstance(page, bool) and page >= 0:
        return page
    cell = entry.get("cell")
    if isinstance(cell, int) and not isinstance(cell, bool) and cell in cell_pages:
        return cell_pages[cell]
    return -1


def summarize_trace_files(loaded: dict[str, Any], *,
                          page_count: int | None = None) -> dict[str, Any]:
    """把 load_trace_files 结果聚合成 C6 rescue 段（每规则 + 每页 + 预算口径）。"""
    if not loaded.get("present"):
        return {
            "status": "N/A",
            "reason": "dump 无 B6 decision_trace（旧 dump 或 trace 未接入）",
            "source": "staff/head_decision_trace.json + measure/rest_decision_trace.json",
        }
    all_entries = [entry for entry in (loaded.get("entries") or []) if isinstance(entry, dict)]
    cell_pages = loaded.get("cell_pages") or {}
    rescue_entries: list[dict[str, Any]] = []
    for entry in all_entries:
        if not isinstance(entry.get("rule_id"), str) or not entry.get("rule_id"):
            continue
        if not _is_rescue(entry):
            continue
        item = dict(entry)
        item["_page"] = _page_of(entry, cell_pages)
        rescue_entries.append(item)

    # B6-2：预算声明来自 trace 文件顶层 rule_budgets；兼容条目级字段（旧合成 trace）。
    declared_budgets: dict[str, dict[str, Any]] = dict(loaded.get("rule_budgets") or {})
    for entry in rescue_entries:
        rule_id = str(entry.get("rule_id") or "")
        budget = _as_float(entry.get("budget_per_page"))
        if rule_id and budget is not None and budget > 0 and rule_id not in declared_budgets:
            source = entry.get("budget_source")
            enforced = entry.get("enforced")
            declared_budgets[rule_id] = {
                "scope": str(entry.get("scope") or "?"),
                "budget_per_page": int(budget) if budget.is_integer() else budget,
                "budget_source": source if isinstance(source, str) else "unspecified",
                "enforced": enforced if isinstance(enforced, bool) else False,
            }

    attempts = len(rescue_entries)
    hits = sum(1 for entry in rescue_entries if _is_hit(entry))
    rule_buckets: dict[tuple[str, str, str], dict[str, Any]] = {}
    rule_page_attempts: dict[str, dict[int, int]] = {}
    for entry in rescue_entries:
        scope = str(entry.get("scope") or "?")
        rule_id = str(entry.get("rule_id") or "?")
        target = str(entry.get("target") or "?")
        bucket = rule_buckets.setdefault((scope, rule_id, target), {
            "rule_id": rule_id, "scope": scope, "target": target,
            "rule": str(entry.get("rule") or ""),
            "evidence": str(entry.get("evidence") or ""),
            "rescue_kind": str(entry.get("rescue_kind") or ""),
            "attempts": 0, "hits": 0, "passed": 0, "accepted": 0,
            "score_min": None, "score_max": None,
            "attempt_cells": set(), "hit_cells": set(),
            "attempt_pages": set(), "hit_pages": set(),
        })
        bucket["attempts"] += 1
        bucket["passed"] += 1 if entry.get("passed") is True else 0
        bucket["accepted"] += 1 if entry.get("accepted") is True else 0
        hit = _is_hit(entry)
        bucket["hits"] += 1 if hit else 0
        score = _as_float(entry.get("score"))
        if score is not None:
            bucket["score_min"] = score if bucket["score_min"] is None \
                else min(bucket["score_min"], score)
            bucket["score_max"] = score if bucket["score_max"] is None \
                else max(bucket["score_max"], score)
        cell = entry.get("cell")
        if isinstance(cell, int) and not isinstance(cell, bool):
            bucket["attempt_cells"].add(cell)
            if hit:
                bucket["hit_cells"].add(cell)
        page = entry["_page"]
        bucket["attempt_pages"].add(page)
        if hit:
            bucket["hit_pages"].add(page)
        if page >= 0:
            page_counts = rule_page_attempts.setdefault(rule_id, {})
            page_counts[page] = page_counts.get(page, 0) + 1

    by_rule: list[dict[str, Any]] = []
    for key in sorted(rule_buckets):
        bucket = rule_buckets[key]
        rule_id = bucket["rule_id"]
        decl = declared_budgets.get(rule_id)
        observed_max = max(rule_page_attempts.get(rule_id, {}).values(), default=0)
        budget_fields: dict[str, Any] = {
            "budget_per_page": None, "budget_source": None, "enforced": None,
            "budget_status": "not_declared", "observed_max_attempts_per_page": observed_max,
            "budget_exceeded": None,
        }
        if decl is not None:
            budget_fields.update({
                "budget_per_page": decl["budget_per_page"],
                "budget_source": decl["budget_source"],
                "enforced": decl["enforced"],
                "budget_status": "declared",
                "budget_exceeded": observed_max > decl["budget_per_page"],
            })
        by_rule.append({
            "rule_id": rule_id, "scope": bucket["scope"],
            "target": bucket["target"], "rule": bucket["rule"],
            "evidence": bucket["evidence"], "rescue_kind": bucket["rescue_kind"],
            "attempts": bucket["attempts"], "hits": bucket["hits"],
            "passed": bucket["passed"], "accepted": bucket["accepted"],
            "hit_rate": _rate(bucket["hits"], bucket["attempts"]),
            "score_min": bucket["score_min"], "score_max": bucket["score_max"],
            "attempt_cells": sorted(bucket["attempt_cells"]),
            "hit_cells": sorted(bucket["hit_cells"]),
            "negative_cells": sorted(bucket["attempt_cells"] - bucket["hit_cells"]),
            "attempt_pages": sorted(bucket["attempt_pages"]),
            "hit_pages": sorted(bucket["hit_pages"]),
            **budget_fields,
        })

    observed_pages = sorted({entry["_page"] for entry in rescue_entries
                             if entry["_page"] >= 0})
    known_pages = sorted(set(loaded.get("skeleton_pages") or []) | set(observed_pages))
    has_unknown_page = any(entry["_page"] < 0 for entry in rescue_entries)
    page_list = list(known_pages)
    if has_unknown_page:
        page_list.append(-1)
    by_page: list[dict[str, Any]] = []
    for page in page_list:
        page_entries = [entry for entry in rescue_entries if entry["_page"] == page]
        rules: dict[str, dict[str, Any]] = {}
        for rule_id in sorted({str(entry.get("rule_id") or "?") for entry in page_entries}):
            rule_entries = [entry for entry in page_entries
                            if str(entry.get("rule_id") or "?") == rule_id]
            rule_hits = sum(1 for entry in rule_entries if _is_hit(entry))
            rules[rule_id] = {"attempts": len(rule_entries), "hits": rule_hits,
                              "hit_rate": _rate(rule_hits, len(rule_entries))}
        page_attempts = len(page_entries)
        page_hits = sum(1 for entry in page_entries if _is_hit(entry))
        by_page.append({"page": page, "attempts": page_attempts, "hits": page_hits,
                        "hit_rate": _rate(page_hits, page_attempts), "rules": rules})

    by_scope: dict[str, dict[str, Any]] = {}
    for scope in sorted({str(entry.get("scope") or "?") for entry in rescue_entries}):
        scope_entries = [entry for entry in rescue_entries
                         if str(entry.get("scope") or "?") == scope]
        scope_hits = sum(1 for entry in scope_entries if _is_hit(entry))
        by_scope[scope] = {"attempts": len(scope_entries), "hits": scope_hits,
                           "hit_rate": _rate(scope_hits, len(scope_entries))}

    pages: int | None
    if isinstance(page_count, int) and not isinstance(page_count, bool) and page_count > 0:
        pages = page_count
        pages_source = "report.pages"
    elif loaded.get("skeleton_pages"):
        pages = len(loaded["skeleton_pages"])
        pages_source = "skeleton.measures[].page"
    elif observed_pages:
        pages = len(observed_pages)
        pages_source = "decision_trace.page"
    else:
        pages = None
        pages_source = None

    observed_rule_ids = sorted({item["rule_id"] for item in by_rule})
    declared_rules = {rule_id: declared_budgets[rule_id] for rule_id in observed_rule_ids
                      if rule_id in declared_budgets}
    undeclared_rules = [rule_id for rule_id in observed_rule_ids
                        if rule_id not in declared_rules]
    budget_per_page: int | float | None = None
    if declared_rules and not undeclared_rules:
        budget_status = "declared"
        total_budget = sum(float(item["budget_per_page"]) for item in declared_rules.values())
        budget_per_page = int(total_budget) if total_budget.is_integer() else total_budget
    elif declared_rules:
        budget_status = "partial"
    else:
        budget_status = "not_declared"
    budget_total: float | int | None = None
    budget_utilization: float | None = None
    if budget_per_page is not None and pages:
        budget_total = budget_per_page * pages
        budget_utilization = attempts / budget_total if budget_total else None
    budget_sources = sorted({str(item["budget_source"]) for item in declared_rules.values()})
    budget_enforced: bool | None = (
        any(bool(item.get("enforced")) for item in declared_rules.values())
        if declared_rules else None)
    if budget_status == "declared":
        budget_reason = (
            "per-rule observed_max budgets declared (enforced=false): monitoring only, "
            "not a decision gate; budget_per_page=sum(per-rule), "
            "budget_total=budget_per_page*pages")
    elif budget_status == "partial":
        budget_reason = ("部分观测规则无预算声明（未声明: " + ", ".join(undeclared_rules) +
                         "）；不编造聚合预算")
    else:
        budget_reason = ("trace 无 rule_budgets 声明（旧/合成 trace）；"
                         "不编造预算，实际 attempts/by_page 见下")
    budget_exceeded_pages = (
        [item["page"] for item in by_page if item["attempts"] > budget_per_page]
        if budget_per_page is not None else [])
    rule_budgets = [
        {"rule_id": rule_id, **declared_rules[rule_id]}
        for rule_id in observed_rule_ids if rule_id in declared_rules
    ]
    return {
        "status": "available",
        "attempts": attempts,
        "hits": hits,
        "hit_rate": _rate(hits, attempts),
        "budget_per_page": budget_per_page,
        "budget_total": budget_total,
        "budget_utilization": budget_utilization,
        "budget_status": budget_status,
        "budget_source": "; ".join(budget_sources) if budget_sources else None,
        "budget_enforced": budget_enforced,
        "budget_reason": budget_reason,
        "budget_exceeded_pages": budget_exceeded_pages,
        "budget_undeclared_rules": undeclared_rules,
        "rule_budgets": rule_budgets,
        "pages": pages,
        "pages_source": pages_source,
        "by_rule": by_rule,
        "by_page": by_page,
        "by_scope": by_scope,
        "trace_entries": len(all_entries),
        "rescue_entries": attempts,
        "trace_files": loaded.get("files") or {},
        "trace_schema_versions": loaded.get("schema_versions") or {},
        "trace_errors": loaded.get("errors") or [],
        "source": ("staff/head_decision_trace.json + measure/rest_decision_trace.json "
                   "(schema_version=1; page 由 skeleton.measures[].page 回填)"),
        "page_semantics": ("page=-1 表示 trace 未带页且 skeleton 无该 cell 映射；"
                           "该桶单列，不计入已知页"),
    }


def load_trace_stats(dump_root: Path | str, *,
                     page_count: int | None = None) -> dict[str, Any]:
    """读某个 dump 根并聚合 rescue 统计；旧 dump 无 trace 文件 → N/A + reason。"""
    return summarize_trace_files(load_trace_files(dump_root), page_count=page_count)


def rescue_stats_for_unit(unit: dict[str, Any],
                          root: Path | str) -> dict[str, Any] | None:
    """C6 兜底：从 report unit 的 out_dir/review_dir 找 trace 并聚合；找不到返回 None。"""
    base = Path(root)
    page_count = unit.get("pages")
    if isinstance(page_count, bool) or not isinstance(page_count, int) or page_count <= 0:
        page_count = None
    candidates: list[Path] = []
    for key in ("out_dir", "review_dir"):
        raw = unit.get(key)
        if not isinstance(raw, str) or not raw.strip():
            continue
        path = Path(raw)
        if not path.is_absolute():
            path = base / path
        candidates.extend([path / "dump", path / "json", path])
    seen: set[str] = set()
    for candidate in candidates:
        text = str(candidate)
        if text in seen or not candidate.is_dir():
            continue
        seen.add(text)
        loaded = load_trace_files(candidate)
        if loaded["present"]:
            return summarize_trace_files(loaded, page_count=page_count)
    return None
