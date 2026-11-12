"""关系指标 harness（spec-structural-scoring §5.1/§5.4）：边 TP/FP/FN、阈值扫描与 artifact 装配。

输入是纯数据 dict（nodes/edges 契约见 `.matching`），不 import score/locate 实现模块。
score 是排序分不是概率：未校准只报 coverage/排序分；ECE 只在样本足够时给 provisional 值。
"""

from __future__ import annotations

from .artifact import (
    base_artifact,
    calibration_report,
    gt_scope,
    matching_section,
    node_metrics,
    resolve_mode,
)
from .internal import internal_metrics
from .matching import (
    EDGE_TYPES,
    match_nodes,
    validate_edges,
    validate_nodes,
)

#: 阈值扫描锚点：0.0=接受全部 support 边（主操作点），0.5=固定工作点，1.0=只接受满分边。
PROBING_THRESHOLDS = (0.0, 0.5, 1.0)
#: 主操作点（artifact 里 byType 的默认 P/R 就在这一点）。
DEFAULT_THRESHOLD = 0.0


def _ratio(numerator: int, denominator: int):
    return numerator / denominator if denominator else None


def _f1(precision, recall):
    if precision is None or recall is None:
        return None
    if precision + recall == 0.0:
        return 0.0
    return 2.0 * precision * recall / (precision + recall)


def _pair_key(source_id: str, target_id: str) -> tuple[str, str]:
    return (source_id, target_id) if source_id <= target_id else (target_id, source_id)


def _conflict_keys(edges) -> set[tuple]:
    """同一 (edge_type, 节点对) 同时出现 support 与 negative 声明 → 决策冲突。"""
    claims: dict[tuple, set[str]] = {}
    for edge in edges:
        key = (edge["edge_type"],) + _pair_key(edge["source_id"], edge["target_id"])
        claims.setdefault(key, set()).add(edge["status"])
    return {key for key, statuses in claims.items() if {"support", "negative"} <= statuses}


def _decision(edge: dict, threshold: float, conflicts: set[tuple]) -> str:
    key = (edge["edge_type"],) + _pair_key(edge["source_id"], edge["target_id"])
    if key in conflicts:
        return "conflict"
    if edge["status"] == "support" and float(edge["score"] or 0.0) >= threshold:
        return "accepted"
    return "abstained"


def decide_relations(edges, *, threshold: float = DEFAULT_THRESHOLD) -> list[dict]:
    """图层 status（support/negative/neutral）→ 决策层 accepted/abstained/conflict。"""
    conflicts = _conflict_keys(edges)
    return [{**edge, "decision": _decision(edge, threshold, conflicts)} for edge in edges]


def _side_counts(edges, threshold: float, conflicts: set[tuple]) -> dict:
    side = {"edges": len(edges), "support": 0, "negative": 0, "neutral": 0,
            "accepted": 0, "abstained": 0, "conflict": 0}
    for edge in edges:
        side[edge["status"]] += 1
        side[_decision(edge, threshold, conflicts)] += 1
    return side


def _map_edge(edge: dict, det_to_gt: dict[str, str]):
    source_id = det_to_gt.get(edge["source_id"])
    target_id = det_to_gt.get(edge["target_id"])
    if source_id is None or target_id is None:
        return None
    return (edge["edge_type"], source_id, target_id)


def _edge_counts(edges, gt_keys: set, gt_neutral: set, det_to_gt, threshold: float,
                 conflicts: set[tuple]) -> dict:
    """某 edge_type 在阈值 threshold 下的 TP/FP/FN 与逐边校准样本。"""
    side = _side_counts(edges, threshold, conflicts)
    accepted = [edge for edge in edges
                if _decision(edge, threshold, conflicts) == "accepted"]
    accepted.sort(key=lambda item: (-float(item["score"] or 0.0), item["source_id"],
                                    item["target_id"]))
    seen: set[tuple] = set()
    samples: list[tuple[float, bool]] = []
    tp = fp = matched = duplicates = unscored = 0
    for edge in accepted:
        score = float(edge["score"] or 0.0)
        mapped = _map_edge(edge, det_to_gt)
        if mapped is None:
            fp += 1
            samples.append((score, False))
            continue
        matched += 1
        if mapped in gt_neutral:
            unscored += 1
            samples.append((score, False))
            continue
        if mapped in seen:
            duplicates += 1
            fp += 1
            samples.append((score, False))
            continue
        seen.add(mapped)
        correct = mapped in gt_keys
        samples.append((score, correct))
        tp += 1 if correct else 0
        fp += 1 if not correct else 0
    fn = sum(1 for key in gt_keys if key not in seen)
    detected = tp + fp
    precision = _ratio(tp, detected)
    recall = _ratio(tp, tp + fn)
    return {"tp": tp, "fp": fp, "fn": fn, "matched": matched, "detected": detected,
            "truth": len(gt_keys), "duplicates": duplicates, "unscored": unscored,
            "precision": precision, "recall": recall, "f1": _f1(precision, recall),
            "side": side, "samples": samples}


def _point(score: float, counts: dict) -> dict:
    return {"score": score, "precision": counts["precision"], "recall": counts["recall"],
            "f1": counts["f1"], "tp": counts["tp"], "fp": counts["fp"], "fn": counts["fn"],
            "matched": counts["matched"], "detected": counts["detected"],
            "truth": counts["truth"]}


def _scored_block(edges, gt_keys: set, gt_neutral: set, det_to_gt, conflicts: set[tuple],
                  threshold: float, scores: tuple) -> tuple[dict, list]:
    counts = _edge_counts(edges, gt_keys, gt_neutral, det_to_gt, threshold, conflicts)
    block = {"scored": True, "matched": counts["matched"], "tp": counts["tp"],
             "fp": counts["fp"], "fn": counts["fn"], "precision": counts["precision"],
             "recall": counts["recall"], "f1": counts["f1"],
             "detected": counts["detected"], "truth": counts["truth"],
             "denominators": {"detected": counts["detected"], "truth": counts["truth"],
                              "matched": counts["matched"]},
             "duplicates": counts["duplicates"], "unscored": counts["unscored"],
             "detectSide": counts["side"],
             "thresholds": [_point(score, _edge_counts(edges, gt_keys, gt_neutral,
                                                       det_to_gt, score, conflicts))
                            for score in scores]}
    return block, counts["samples"]


def _unscored_block(edges, reason: str, threshold: float, conflicts: set[tuple]) -> dict:
    return {"scored": False, "reason": reason, "matched": None, "tp": None, "fp": None,
            "fn": None, "precision": None, "recall": None, "f1": None,
            "denominators": None, "duplicates": 0, "unscored": 0,
            "detectSide": _side_counts(edges, threshold, conflicts), "thresholds": []}


def _micro(by_type: dict, scored_types: list) -> dict:
    totals = {"tp": 0, "fp": 0, "fn": 0, "matched": 0, "detected": 0, "truth": 0}
    for edge_type in scored_types:
        block = by_type[edge_type]
        for field in totals:
            totals[field] += block[field]
    precision = _ratio(totals["tp"], totals["detected"])
    recall = _ratio(totals["tp"], totals["tp"] + totals["fn"])
    totals.update({"precision": precision, "recall": recall, "f1": _f1(precision, recall),
                   "typesScored": len(scored_types)})
    return totals


def _macro(by_type: dict, scored_types: list) -> dict:
    def mean(field):
        values = [by_type[edge_type][field] for edge_type in scored_types
                  if by_type[edge_type][field] is not None]
        return sum(values) / len(values) if values else None

    return {"precision": mean("precision"), "recall": mean("recall"), "f1": mean("f1"),
            "typesInMacro": len([edge_type for edge_type in scored_types
                                 if by_type[edge_type]["precision"] is not None])}


def _coverage(edges, threshold: float, conflicts: set[tuple]) -> dict:
    decisions = {"accepted": 0, "abstained": 0, "conflict": 0}
    for edge in edges:
        decisions[_decision(edge, threshold, conflicts)] += 1
    items = sum(decisions.values())
    return {"decisions": decisions, "items": items,
            "ratio": _ratio(decisions["accepted"], items)}


def _scores(edges) -> tuple:
    scores = set(PROBING_THRESHOLDS)
    for edge in edges:
        if edge["status"] == "support":
            scores.add(float(edge["score"] or 0.0))
    return tuple(sorted(scores))


def _edge_reports(det_edges, gt_positives: dict, gt_neutral: set, det_to_gt,
                  in_scope: set, complete: bool, threshold: float):
    conflicts = _conflict_keys(det_edges)
    scores = _scores(det_edges)
    by_type: dict[str, dict] = {}
    scored_types: list[str] = []
    samples: list[tuple[float, bool]] = []
    for edge_type in EDGE_TYPES:
        edges = [edge for edge in det_edges if edge["edge_type"] == edge_type]
        if complete and edge_type in in_scope:
            block, block_samples = _scored_block(
                edges, gt_positives.get(edge_type, set()), gt_neutral, det_to_gt,
                conflicts, threshold, scores)
            scored_types.append(edge_type)
            samples.extend(block_samples)
        else:
            reason = "out_of_scope" if edge_type not in in_scope else "gt_incomplete"
            block = _unscored_block(edges, reason, threshold, conflicts)
        by_type[edge_type] = block
    return by_type, scored_types, samples, scores, conflicts


def _threshold_points(scores, by_type: dict, scored_types: list, det_edges,
                      conflicts: set[tuple]) -> list[dict]:
    points = []
    for index, score in enumerate(scores):
        totals = {"tp": 0, "fp": 0, "fn": 0, "detected": 0, "truth": 0, "matched": 0}
        for edge_type in scored_types:
            block_point = by_type[edge_type]["thresholds"][index]
            for field in totals:
                totals[field] += block_point[field]
        precision = _ratio(totals["tp"], totals["detected"])
        recall = _ratio(totals["tp"], totals["tp"] + totals["fn"])
        coverage = _coverage(det_edges, score, conflicts)
        points.append({"score": score, "tp": totals["tp"], "fp": totals["fp"],
                       "fn": totals["fn"], "precision": precision, "recall": recall,
                       "f1": _f1(precision, recall), "matched": totals["matched"],
                       "detected": totals["detected"], "truth": totals["truth"],
                       "coverage": coverage["ratio"],
                       "acceptPrecision": precision})
    return points


def _detect_side(detect: dict):
    if not isinstance(detect, dict):
        raise ValueError("detect 必须是对象")
    nodes = validate_nodes(detect.get("nodes"), source="detect")
    edges = validate_edges(detect.get("edges"), nodes, source="detect")
    return nodes, edges


def evaluate_relations(detect: dict, gt: dict | None = None, *, match_mode: str = "auto",
                       threshold: float = DEFAULT_THRESHOLD, corpus: str | None = None,
                       source: dict | None = None, gt_source: dict | None = None) -> dict:
    """检测图 + 关系 GT → relations artifact；gt 为 None 时只报内部自洽率。"""
    det_nodes, det_edges = _detect_side(detect)
    internal = internal_metrics(det_nodes, det_edges)
    artifact = base_artifact(corpus, source, gt_source)
    artifact["internal"] = internal
    if gt is None:
        artifact["samples"] = {"detectNodes": len(det_nodes),
                               "detectEdges": len(det_edges)}
        return artifact
    if not isinstance(gt, dict):
        raise ValueError("GT 必须是对象")
    gt_nodes = validate_nodes(gt.get("nodes"), source="gt")
    gt_edges = validate_edges(gt.get("edges"), gt_nodes, source="gt", require_score=False)
    scope = gt_scope(gt)
    mode = resolve_mode(match_mode, det_nodes, gt_nodes)
    match = match_nodes(list(det_nodes.values()), list(gt_nodes.values()), mode=mode,
                        detect_edges=det_edges, gt_edges=gt_edges)
    gt_positives: dict[str, set] = {}
    gt_neutral: set = set()
    for edge in gt_edges:
        key = (edge["edge_type"], edge["source_id"], edge["target_id"])
        if edge["status"] == "support":
            gt_positives.setdefault(edge["edge_type"], set()).add(key)
        elif edge["status"] == "neutral":
            gt_neutral.add(key)
    by_type, scored_types, samples, scores, conflicts = _edge_reports(
        det_edges, gt_positives, gt_neutral, match.det_to_gt, set(scope["edgeTypes"]),
        scope["complete"], threshold)
    micro = _micro(by_type, scored_types)
    calibration = calibration_report(samples)
    artifact.update({
        "mode": mode,
        "gtScope": scope,
        "gtComplete": scope["complete"],
        "matching": matching_section(match, det_nodes, gt_nodes),
        "nodes": node_metrics(match, det_nodes, gt_nodes),
        "matched": len(match.det_to_gt),
        "tp": micro["tp"], "fp": micro["fp"], "fn": micro["fn"],
        "denominators": {"detected": micro["detected"], "truth": micro["truth"],
                         "matched": micro["matched"]},
        "thresholds": _threshold_points(scores, by_type, scored_types, det_edges, conflicts),
        "edges": {"operatingThreshold": threshold, "byType": by_type,
                  "micro": micro, "macro": _macro(by_type, scored_types)},
        "coverage": _coverage(det_edges, threshold, conflicts),
        "acceptPrecision": {"accepted": micro["detected"], "correct": micro["tp"],
                            "value": micro["precision"]},
        "ece": calibration["ece"],
        "calibration": calibration,
        "samples": {"detectNodes": len(det_nodes), "gtNodes": len(gt_nodes),
                    "detectEdges": len(det_edges), "gtEdges": len(gt_edges),
                    "supportEdges": sum(1 for edge in det_edges
                                        if edge["status"] == "support"),
                    "thresholdPoints": len(scores)},
    })
    return artifact
