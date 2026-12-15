"""stitch 评测（从 eval_harness.py 拆出）。"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from .harness_common import (
    _COVERED_RE,
    _DUPLICATE_RE,
    _MERGE_RE,
    _UNMERGED_RE,
    _f1,
    _ratio,
    split_of,
)


def _ref(frame: int, band: int) -> dict[str, int]:
    return {"frame": int(frame), "band": int(band)}


def _pair_key(left: dict[str, int], right: dict[str, int]) -> tuple:
    return tuple(sorted(((int(left["frame"]), int(left["band"])),
                         (int(right["frame"]), int(right["band"])))))


ASSEMBLY_SCHEMA_VERSION = 1


ASSEMBLY_FILE = "stitch_assembly.json"


def load_stitch_assembly(dump_dir: Path) -> dict[str, Any] | None:
    """读取 <dump>/purify/stitch_assembly.json（schema v1）；缺失/坏文件返回 None。"""
    path = Path(dump_dir) / "purify" / ASSEMBLY_FILE
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(data, dict) or data.get("schema_version") != ASSEMBLY_SCHEMA_VERSION:
        return None
    return data


def _observation_ref(value: Any) -> tuple[int, int] | None:
    if not isinstance(value, dict):
        return None
    frame, band = value.get("frame"), value.get("band")
    if not isinstance(frame, int) or not isinstance(band, int):
        return None
    return (frame, band)


def parse_stitch_actual_from_assembly(assembly: dict[str, Any]) -> dict[str, Any]:
    """从 assembly decisions 解析实际 duplicate/merged/covered/unmerged。

    与 parse_stitch_actual(report warnings) 返回同构结构；truth 以 observation 集合匹配，
    observation 的 frame/band 是稳定身份（content_hash 只用于跨跑稳定性）。
    """
    pairs: dict[str, dict[tuple, dict[str, Any]]] = {
        "duplicate": {}, "merged": {}, "covered": {}}
    unmerged: set[tuple[int, int]] = set()
    for decision in assembly.get("decisions") or []:
        if not isinstance(decision, dict):
            continue
        kind = str(decision.get("decision") or "")
        if kind == "unmerged":
            ref = _observation_ref(decision.get("fragment"))
            if ref is not None:
                unmerged.add(ref)
            continue
        if kind == "merged":
            left = _observation_ref(decision.get("fragment_a"))
            right = _observation_ref(decision.get("fragment_b"))
        elif kind in ("covered", "duplicate"):
            left = _observation_ref(decision.get("fragment"))
            right = _observation_ref(decision.get("partner"))
        else:
            continue
        if left is None or right is None:
            continue
        pairs[kind][_pair_key(_ref(*left), _ref(*right))] = {
            "a": _ref(*left), "b": _ref(*right)}
    return {"pairs": pairs, "unmerged": unmerged}


def _assembly_observation_ids(assembly: dict[str, Any], limit: int = 8) -> list[str]:
    ids: list[str] = []
    for fragment in assembly.get("fragments") or []:
        value = fragment.get("observation_id") if isinstance(fragment, dict) else None
        if isinstance(value, str) and value:
            ids.append(value)
        if len(ids) >= limit:
            break
    return ids


def assembly_duplicate_leakage(assembly: dict[str, Any],
                               expected_unique: int | None) -> dict[str, Any]:
    """输出里同一 observation 被两条 output_rows 复用 = 重复泄漏。"""
    counts: dict[tuple[int, int], int] = {}
    for row in assembly.get("output_rows") or []:
        if not isinstance(row, dict):
            continue
        for source in row.get("sources") or []:
            ref = _observation_ref(source)
            if ref is not None:
                counts[ref] = counts.get(ref, 0) + 1
    reused = sorted(ref for ref, count in counts.items() if count > 1)
    metrics = assembly.get("metrics") or {}
    unique_rows = metrics.get("unique_rows")
    extra = 0
    if isinstance(unique_rows, int) and isinstance(expected_unique, int):
        extra = max(0, unique_rows - expected_unique)
    return {"reused_observations": reused, "reused_count": len(reused),
            "extra_unique_rows": extra, "leakage": len(reused) + extra}


def parse_stitch_actual(purify_report: dict[str, Any]) -> dict[str, Any]:
    """从 purify report warnings 解析实际 duplicate/merged/covered/unmerged。

    优先按结构化 `warning.code` 分派（`row_duplicate_dropped` / `row_partial_merged` /
    `row_partial_covered` / `row_partial_unmerged`）；结构化坐标字段（`fragment`/`partner`、
    `fragment_a`/`fragment_b`、`a`/`b`、`frame`/`band`）可用时直接读取。旧 dump 没有 code
    或字段时回退到 message 文本正则（保持旧行为）；已知 code 时不再用其它关系的正则兜底，
    避免 message 里夹带的其它关系字样把 warning 归错类。
    """
    pairs: dict[str, dict[tuple, dict[str, Any]]] = {
        "duplicate": {}, "merged": {}, "covered": {}}
    unmerged: set[tuple[int, int]] = set()
    for warning in purify_report.get("warnings") or []:
        if not isinstance(warning, dict):
            continue
        parsed = _parse_stitch_warning(warning)
        if parsed is None:
            continue
        relation, value = parsed
        if relation == "unmerged":
            unmerged.add(value)
            continue
        left, right = value
        pairs[relation][_pair_key(left, right)] = {"a": left, "b": right}
    return {"pairs": pairs, "unmerged": unmerged}


_CODE_RELATIONS = {
    "row_duplicate_dropped": "duplicate",
    "row_partial_merged": "merged",
    "row_partial_covered": "covered",
    "row_partial_unmerged": "unmerged",
}


_RELATION_PATTERNS = {
    "duplicate": _DUPLICATE_RE,
    "merged": _MERGE_RE,
    "covered": _COVERED_RE,
}


def _pair_from_warning(warning: dict[str, Any],
                       relation: str) -> tuple[dict[str, int], dict[str, int]] | None:
    """结构化 pair 字段优先：duplicate/covered 用 fragment+partner，merged 用 fragment_a/b。"""
    if relation == "merged":
        keys = (("fragment_a", "fragment_b"), ("a", "b"))
    else:
        keys = (("fragment", "partner"), ("a", "b"))
    for left_key, right_key in keys:
        left = _observation_ref(warning.get(left_key))
        right = _observation_ref(warning.get(right_key))
        if left is not None and right is not None:
            return _ref(*left), _ref(*right)
    return None


def _unmerged_from_warning(warning: dict[str, Any]) -> tuple[int, int] | None:
    """结构化 unmerged 字段优先：fragment/a/自身 frame+band。"""
    for key in ("fragment", "a"):
        ref = _observation_ref(warning.get(key))
        if ref is not None:
            return ref
    frame, band = warning.get("frame"), warning.get("band")
    if isinstance(frame, int) and isinstance(band, int):
        return (frame, band)
    return None


def _parse_stitch_warning(
        warning: dict[str, Any]) -> tuple[str, Any] | None:
    """单条 warning -> (relation, pair|unmerged_ref)；无法解析返回 None。"""
    code = str(warning.get("code") or "")
    relation = _CODE_RELATIONS.get(code)
    if relation is not None:
        if relation == "unmerged":
            ref = _unmerged_from_warning(warning)
            if ref is not None:
                return "unmerged", ref
            match = _UNMERGED_RE.search(str(warning.get("message") or ""))
            if not match:
                return None
            return "unmerged", (int(match.group(1)), int(match.group(2)))
        pair = _pair_from_warning(warning, relation)
        if pair is not None:
            return relation, pair
        match = _RELATION_PATTERNS[relation].search(str(warning.get("message") or ""))
        if not match:
            return None
        return relation, (_ref(int(match.group(1)), int(match.group(2))),
                          _ref(int(match.group(3)), int(match.group(4))))
    # 旧 dump 没有可用 code：保持旧文本正则顺序（duplicate/merged/covered/unmerged）。
    message = str(warning.get("message") or "")
    legacy = (
        ("duplicate", _DUPLICATE_RE, "pair"),
        ("merged", _MERGE_RE, "pair"),
        ("covered", _COVERED_RE, "pair"),
        ("unmerged", _UNMERGED_RE, "unmerged"),
    )
    for name, pattern, kind in legacy:
        match = pattern.search(message)
        if not match:
            continue
        if kind == "unmerged":
            return name, (int(match.group(1)), int(match.group(2)))
        return name, (_ref(int(match.group(1)), int(match.group(2))),
                      _ref(int(match.group(3)), int(match.group(4))))
    return None


def evaluate_stitch(dump_dir: Path, truth: dict[str, Any],
                    unit_manifest: dict[str, Any] | None = None) -> dict[str, Any]:
    """stitch 指标（V row-mode）：row P/R/F1、merge precision、unmerged correctness、unique rows。"""
    dump_dir = Path(dump_dir)
    report_path = dump_dir / "purify" / "report.json"
    skeleton_path = dump_dir / "skeleton" / "skeleton.json"
    unit = str(truth.get("unit") or "")
    result: dict[str, Any] = {
        "kind": "stitch", "unit": unit,
        "domain": str(truth.get("domain") or "V_row"), "split": split_of(unit),
        "truth_present": True,
    }
    if not report_path.is_file() or not skeleton_path.is_file():
        result.update({"skipped": True, "reason": "purify report / skeleton.json 缺失"})
        return result
    purify_report = json.loads(report_path.read_text(encoding="utf-8"))
    skeleton = json.loads(skeleton_path.read_text(encoding="utf-8"))
    assembly = load_stitch_assembly(dump_dir)
    assembly_present = assembly is not None
    if assembly_present:
        actual = parse_stitch_actual_from_assembly(assembly)
    else:
        actual = parse_stitch_actual(purify_report)
    truth_pairs: dict[str, set[tuple]] = {"duplicate": set(), "merged": set(),
                                          "covered": set()}
    for item in truth.get("relation_pairs") or []:
        relation = str(item.get("relation"))
        if relation in truth_pairs:
            truth_pairs[relation].add(_pair_key(item["a"], item["b"]))
    truth_unmerged = {(int(item["frame"]), int(item["band"]))
                      for item in truth.get("unmerged") or []}
    per_relation: dict[str, Any] = {}
    row_tp = row_fp = row_fn = 0
    for relation in ("duplicate", "merged", "covered"):
        expected = truth_pairs[relation]
        detected = set(actual["pairs"][relation])
        matched = expected & detected
        precision = _ratio(len(matched), len(detected))
        recall = _ratio(len(matched), len(expected))
        row_tp += len(matched)
        row_fp += len(detected) - len(matched)
        row_fn += len(expected) - len(matched)
        per_relation[relation] = {
            "expected": len(expected), "detected": len(detected),
            "matched": len(matched),
            "missing": sorted(expected - detected),
            "extra": sorted(detected - expected),
            "precision": precision, "recall": recall,
        }
    row_precision = _ratio(row_tp, row_tp + row_fp)
    row_recall = _ratio(row_tp, row_tp + row_fn)
    merge = per_relation["merged"]
    unique_actual = len(skeleton.get("systems") or [])
    unique_expected = truth.get("expected_unique_rows")
    unmerged_correct = truth_unmerged == set(actual["unmerged"])
    duplicate_leakage = (assembly_duplicate_leakage(assembly, unique_expected)
                         if assembly_present else None)
    result.update({
        "assembly_present": assembly_present,
        "assembly_schema_version": (assembly.get("schema_version")
                                    if assembly_present else None),
        "observation_ids_sample": (_assembly_observation_ids(assembly)
                                   if assembly_present else []),
        "assembly_metrics": (assembly.get("metrics") if assembly_present else None),
        "duplicate_leakage": duplicate_leakage,
        "source_frames": purify_report.get("input_frames"),
        "output_pages": purify_report.get("output_pages"),
        "row_tp": row_tp, "row_fp": row_fp, "row_fn": row_fn,
        "row_precision": row_precision,
        "row_recall": row_recall,
        "row_f1": _f1(row_precision, row_recall),
        "merge_precision": merge["precision"],
        "merge_expected": merge["expected"], "merge_detected": merge["detected"],
        "unmerged_correct": unmerged_correct,
        "unmerged_actual": sorted(actual["unmerged"]),
        "unmerged_expected": sorted(truth_unmerged),
        "unique_rows_actual": unique_actual,
        "unique_rows_expected": unique_expected,
        "unique_rows_match": (unique_expected == unique_actual
                              if unique_expected is not None else None),
        "relations": per_relation,
    })
    return result
