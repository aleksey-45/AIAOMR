"""audit 评测（从 eval_harness.py 拆出）。"""
from __future__ import annotations

from collections import Counter
from pathlib import Path
from typing import Any

from ..measure import measure as measure_mod
from .harness_common import _f1, _iou, _ratio, _sha256_file, domain_of, split_of


def _audit_candidate_ink(candidate: dict[str, Any]) -> float:
    try:
        return float(candidate.get("area", 0) or 0) * float(
            candidate.get("ink_ratio", 0.0) or 0.0)
    except (TypeError, ValueError):
        return 0.0


def _bbox_center(bbox: list[int]) -> tuple[float, float]:
    return ((bbox[0] + bbox[2]) / 2.0, (bbox[1] + bbox[3]) / 2.0)


def _content_match(annotation: dict[str, Any], candidates: list[dict[str, Any]],
                   used: set[int]) -> int | None:
    """bbox IoU 失配时的内容证据回退：同 guess + area 相近 + 中心距 ≤60px。"""
    content = annotation.get("content")
    if not isinstance(content, dict):
        return None
    guess = content.get("guess") or annotation.get("guess")
    area = content.get("area")
    bbox = annotation.get("bbox")
    if not guess or not isinstance(bbox, list):
        return None
    center = _bbox_center([int(value) for value in bbox])
    best: tuple[float, int] | None = None
    for ordinal, candidate in enumerate(candidates):
        if ordinal in used or candidate.get("guess") != guess:
            continue
        candidate_bbox = candidate.get("bbox")
        if not isinstance(candidate_bbox, list):
            continue
        if area is not None:
            try:
                if not (0.5 * float(area) <= float(candidate.get("area", 0))
                        <= 2.0 * float(area)):
                    continue
            except (TypeError, ValueError):
                continue
        candidate_center = _bbox_center([int(value) for value in candidate_bbox])
        distance = ((center[0] - candidate_center[0]) ** 2
                    + (center[1] - candidate_center[1]) ** 2) ** 0.5
        if distance <= 60.0 and (best is None or distance < best[0]):
            best = (distance, ordinal)
    return best[1] if best is not None else None


def evaluate_audit(dump_dir: Path, truth: dict[str, Any],
                   unit_manifest: dict[str, Any] | None = None,
                   purify_report: dict[str, Any] | None = None) -> dict[str, Any]:
    """audit 指标：truth 标注的候选 site 级 P/R/F1 + label-aware/legacy raw P + 归一化指标。

    匹配口径（task-45）：bbox IoU≥0.3 或 candidate 内容证据（guess+area±+中心距），
    不依赖 candidate_ref 序号；允许 truth 只标注部分候选（未标注候选只进 legacy raw FP）。
    label-aware precision：benign 标注的 site 不计 FP（它们是已解释噪声）；unknown 与未标注
    候选不进入 label-aware 分母。legacy raw precision：所有非 TP 候选（benign/unknown/未标注）都算 FP。
    """
    measure_dir = Path(dump_dir) / "measure"
    unit = str(truth.get("unit") or "")
    domain = str(truth.get("domain") or domain_of(unit_manifest, purify_report))
    result: dict[str, Any] = {
        "kind": "audit", "unit": unit, "domain": domain, "split": split_of(unit),
        "truth_present": True, "sampled_cells": len(truth.get("sampled_cells") or []),
    }
    try:
        audit = measure_mod.load_audit_dump(measure_dir)
    except measure_mod.AuditDumpError as exc:
        result.update({"audit_present": False, "skipped": True,
                       "reason": f"audit.json 不可解析: {exc}"})
        return result
    result["audit_present"] = audit is not None
    if audit is None:
        result.update({"skipped": True, "reason": "audit.json 缺失"})
        return result
    # task-80：C++ audit 已删除 uncovered candidate/site 检测（candidates 恒空）。
    # 此时真值 P/R 无法计算（会变成假 FN/假 FP），必须显式 skipped 并保留像素指标。
    summary = audit.summary or {}
    if bool(summary.get("candidates_removed", False)):
        result.update({
            "audit_present": True,
            "skipped": True,
            "reason": "audit_candidates_removed",
            "truth_annotations_skipped": len(truth.get("annotations") or []),
            "audit_total_candidates": 0,
            "sites_total": 0,
            "tp": None,
            "fp_benign": None,
            "fp_unknown": None,
            "fp_other": None,
            "fn": None,
            "unknown": 0,
            "precision": None,
            "precision_label_aware": None,
            "precision_legacy_raw": None,
            "recall": None,
            "f1": None,
            "normalized": {
                "unexplained_ink_rate": summary.get("unexplained_ink_rate"),
                "site_rate_per_100_symbols": summary.get("site_rate_per_100_symbols"),
                "attachment_ratio": summary.get("attachment_ratio"),
                "explained_coverage": summary.get("explained_coverage"),
            },
        })
        return result
    cells = {int(cell["index"]): cell for cell in audit.cells}
    # ---- truth anchor 校验（task-56）：truth 记录 measure_crop_sha256；跨 dump 后 sha 不匹配
    # 的 cell/annotation 标 truth_anchor_stale，跳过而不是用错误 cell 制造假 FN。----
    crop_hashes: dict[int, str] = {}
    skeleton_dir = Path(dump_dir) / "skeleton"
    for crop in skeleton_dir.glob("measure_*.crop.png"):
        try:
            cell_index = int(crop.name.split("_")[1].split(".")[0])
        except (IndexError, ValueError):
            continue
        digest = _sha256_file(crop)
        if digest:
            crop_hashes[cell_index] = digest
    annotations = truth.get("annotations") or []
    sampled_refs = truth.get("sampled_cell_refs")
    anchor_required = bool(sampled_refs) or any(
        annotation.get("measure_crop_sha256") for annotation in annotations)
    anchor_available = bool(crop_hashes)
    stale_old_cells: set[int] = set()
    active_cells: set[int] = set()
    if anchor_required and anchor_available:
        if isinstance(sampled_refs, list) and sampled_refs:
            for ref in sampled_refs:
                if not isinstance(ref, dict):
                    continue
                old_cell = int(ref.get("old_cell", ref.get("cell", 0)) or 0)
                cell_index = int(ref.get("cell", old_cell) or 0)
                if ref.get("anchor_lost"):
                    stale_old_cells.add(old_cell)
                    continue
                expected = ref.get("measure_crop_sha256")
                if expected and crop_hashes.get(cell_index) != expected:
                    stale_old_cells.add(old_cell)
                    continue
                active_cells.add(cell_index)
        else:
            for annotation in annotations:
                cell_index = int(annotation.get("cell", 0) or 0)
                expected = annotation.get("measure_crop_sha256")
                if expected and crop_hashes.get(cell_index) == expected:
                    active_cells.add(cell_index)
    anchor_validated = anchor_required and anchor_available
    stale_annotations = 0
    lost_annotations = 0

    def annotation_anchor_state(annotation: dict[str, Any]) -> str:
        if annotation.get("anchor_lost"):
            return "lost"
        if not anchor_validated:
            return "ok"
        cell_index = int(annotation.get("cell", 0) or 0)
        expected = annotation.get("measure_crop_sha256")
        if expected:
            return "ok" if crop_hashes.get(cell_index) == expected else "stale"
        if sampled_refs:
            return "ok" if cell_index in active_cells else "stale"
        return "ok"

    sampled = [int(cell) for cell in truth.get("sampled_cells") or []]
    if anchor_validated:
        sampled = [cell for cell in sampled if cell in active_cells]
    used: dict[int, set[int]] = {cell: set() for cell in sampled}
    candidates_by_cell = {cell: list((cells.get(cell) or {}).get("candidates") or [])
                          for cell in sampled}

    def pick(annotation: dict[str, Any]) -> tuple[int, int, str] | None:
        cell = int(annotation["cell"])
        candidates = candidates_by_cell.get(cell) or []
        bbox = annotation.get("bbox")
        best: tuple[float, int] | None = None
        if isinstance(bbox, list):
            target = [int(value) for value in bbox]
            for ordinal, candidate in enumerate(candidates):
                if ordinal in used[cell]:
                    continue
                candidate_bbox = candidate.get("bbox")
                if not isinstance(candidate_bbox, list):
                    continue
                score = _iou(target, candidate_bbox)
                if score >= 0.3 and (best is None or score > best[0]):
                    best = (score, ordinal)
            if best is not None:
                used[cell].add(best[1])
                return cell, best[1], "bbox"
        ordinal = _content_match(annotation, candidates, used[cell])
        if ordinal is not None:
            used[cell].add(ordinal)
            return cell, ordinal, "content"
        return None

    tp = 0
    fp_benign = 0
    fp_unknown = 0
    fp_other = 0
    fn = 0
    unknown_matched = 0
    true_ink = 0.0
    by_kind: Counter = Counter()
    by_benign_kind: Counter = Counter()
    by_guess: Counter = Counter()
    by_label: Counter = Counter()
    matched_cells: set[int] = set()
    for annotation in truth.get("annotations") or []:
        anchor_state = annotation_anchor_state(annotation)
        if anchor_state != "ok":
            if anchor_state == "lost":
                lost_annotations += 1
            else:
                stale_annotations += 1
            by_label["anchor_stale"] += 1
            continue
        label = str(annotation.get("label", annotation.get("verdict")) or "")
        chosen = pick(annotation)
        if label == "true_miss":
            by_kind[str(annotation.get("kind"))] += 1
            if chosen is not None:
                tp += 1
                by_label["true_miss"] += 1
                matched_cells.add(chosen[0])
                true_ink += _audit_candidate_ink(candidates_by_cell[chosen[0]][chosen[1]])
                by_guess[str(candidates_by_cell[chosen[0]][chosen[1]].get("guess"))] += 1
            else:
                fn += 1
                by_label["true_miss_missing"] += 1
        elif label == "benign":
            by_benign_kind[str(annotation.get("benign_kind"))] += 1
            if chosen is not None:
                fp_benign += 1
                by_label["benign"] += 1
            else:
                by_label["benign_unmatched"] += 1
        else:  # unknown/other：truth 未判定；matched 时候选计入对应误报
            if chosen is not None:
                if label == "unknown":
                    fp_unknown += 1
                else:
                    fp_other += 1
                unknown_matched += 1
                by_label["unknown"] += 1
            else:
                by_label["unknown_unmatched"] += 1
    unlabeled = 0
    for cell in sampled:
        for ordinal, candidate in enumerate(candidates_by_cell.get(cell) or []):
            if ordinal not in used[cell]:
                unlabeled += 1
                by_guess[str(candidate.get("guess"))] += 1
    for missed in truth.get("audit_missed") or []:
        if not isinstance(missed, dict) or missed.get("anchor_lost"):
            continue
        if anchor_validated:
            cell_index = int(missed.get("cell", 0) or 0)
            expected = missed.get("measure_crop_sha256")
            if expected and crop_hashes.get(cell_index) != expected:
                stale_annotations += 1
                by_label["anchor_stale"] += 1
                continue
        fn += 1
        by_label["audit_missed"] += 1

    fp_legacy_raw = fp_benign + fp_unknown + fp_other + unlabeled
    precision_label_aware = _ratio(tp, tp + fp_other)
    precision_legacy_raw = _ratio(tp, tp + fp_legacy_raw)
    recall = _ratio(tp, tp + fn)
    ink_total = sum(_audit_candidate_ink(candidate)
                    for cell in sampled for candidate in candidates_by_cell.get(cell) or [])
    summary = audit.summary or {}
    normalized = {
        "unexplained_ink_rate": summary.get("unexplained_ink_rate"),
        "site_rate_per_100_symbols": summary.get("site_rate_per_100_symbols"),
        "attachment_ratio": summary.get("attachment_ratio"),
        "explained_coverage": summary.get("explained_coverage"),
    }
    result.update({
        "audit_total_candidates": int(summary.get("candidate_total",
                                                  sum(len(values) for values in
                                                      candidates_by_cell.values()))),
        "sites_total": int(summary.get("sites_total", 0) or 0),
        "labeled_candidates": tp + fp_benign + fp_unknown + fp_other,
        "unlabeled_candidates": unlabeled,
        "tp": tp, "fp_benign": fp_benign, "fp_unknown": fp_unknown,
        "fp_other": fp_other, "fp_legacy_raw": fp_legacy_raw,
        "fn": fn, "unknown": unknown_matched,
        "precision": precision_label_aware,
        "precision_label_aware": precision_label_aware,
        "precision_legacy_raw": precision_legacy_raw,
        "recall": recall,
        "f1": _f1(precision_label_aware, recall),
        "f1_legacy_raw": _f1(precision_legacy_raw, recall),
        "unexplained_ink_rate_truth": (true_ink / ink_total) if ink_total else None,
        "normalized": normalized,
        "by_kind": dict(sorted(by_kind.items())),
        "by_benign_kind": dict(sorted(by_benign_kind.items())),
        "by_label": dict(sorted(by_label.items())),
        "unmatched_candidates_by_guess": dict(sorted(by_guess.items())),
        "matched_cells": sorted(matched_cells),
        "anchor": {
            "required": anchor_required,
            "available": anchor_available,
            "validated": anchor_validated,
            "stale_cells": sorted(stale_old_cells),
            "stale_annotations": stale_annotations,
            "lost_annotations": lost_annotations,
            "scored_cells": len(sampled),
            "active_cells": len(active_cells) if anchor_validated else None,
            "reason": ("" if anchor_validated else
                       "dump 缺 measure crop 或 truth 未锚定：按旧 cell 计（未校验）"),
        },
        "truth_anchor_stale": bool(stale_old_cells or stale_annotations),
    })
    return result
