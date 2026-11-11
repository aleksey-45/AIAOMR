"""relations-{corpus}.json 的组装件：节点指标、匹配段、GT scope、ECE/校准（spec §5.1.3/§4.2）。"""

from __future__ import annotations

from .matching import EDGE_TYPES, NODE_KINDS, T_MATCH, has_note_key

#: artifact 里未匹配节点清单的截断上限（体积控制，不是检测阈值）。
MATCHING_ITEM_LIMIT = 50
#: ECE 分箱数与最小样本数：10 箱 × 每箱 ≥10 个样本（spec §4.2 样本足够才报）。
ECE_BINS = 10
ECE_MIN_SAMPLES = 100


def _ratio(numerator: int, denominator: int):
    return numerator / denominator if denominator else None


def base_artifact(corpus, source, gt_source) -> dict:
    return {
        "version": 1, "corpus": corpus or "unknown",
        "generator": "tools/relation_metrics.py", "mode": "internal",
        "gt": gt_source,
        "source": {"inputSha256": None, "codeState": None, "cacheVersions": None,
                   "generatedAt": None, **(source or {})},
    }


def node_metrics(match, det_nodes: dict, gt_nodes: dict) -> dict:
    by_kind = {}
    for kind in sorted(NODE_KINDS):
        detect_total = sum(1 for node in det_nodes.values() if node["kind"] == kind)
        gt_total = sum(1 for node in gt_nodes.values() if node["kind"] == kind)
        kind_matched = sum(1 for det_id in match.det_to_gt
                           if det_nodes[det_id]["kind"] == kind)
        kind_fp = sum(1 for det_id in match.unmatched_detect
                      if det_nodes[det_id]["kind"] == kind)
        kind_fn = sum(1 for gt_id in match.unmatched_gt if gt_nodes[gt_id]["kind"] == kind)
        by_kind[kind] = {"detect": detect_total, "gt": gt_total, "matched": kind_matched,
                         "fp": kind_fp, "fn": kind_fn,
                         "precision": _ratio(kind_matched, detect_total),
                         "recall": _ratio(kind_matched, gt_total)}
    matched = len(match.det_to_gt)
    fp = len(match.unmatched_detect)
    fn = len(match.unmatched_gt)
    return {"matched": matched, "fp": fp, "fn": fn,
            "precision": _ratio(matched, matched + fp),
            "recall": _ratio(matched, matched + fn), "byKind": by_kind}


def _node_items(node_ids, node_map: dict) -> list[dict]:
    return [{"id": node_id, "kind": node_map[node_id]["kind"],
             "bbox": node_map[node_id]["bbox"], "key": node_map[node_id]["key"]}
            for node_id in node_ids]


def matching_section(match, det_nodes: dict, gt_nodes: dict) -> dict:
    det_fp = len(match.unmatched_detect)
    gt_fn = len(match.unmatched_gt)
    matched = len(match.det_to_gt)
    return {
        "mode": match.mode, "T_match": T_MATCH,
        "nodes": {"matched": matched, "tp": matched, "fp": det_fp, "fn": gt_fn},
        "unmatchedDetections": _node_items(
            match.unmatched_detect[:MATCHING_ITEM_LIMIT], det_nodes),
        "unmatchedTruth": _node_items(match.unmatched_gt[:MATCHING_ITEM_LIMIT], gt_nodes),
        "unmatchedDetectionsCount": det_fp, "unmatchedTruthCount": gt_fn,
        "unmatchedDetectionsTruncated": det_fp > MATCHING_ITEM_LIMIT,
        "unmatchedTruthTruncated": gt_fn > MATCHING_ITEM_LIMIT,
        "multiToOne": match.multi_to_one,
    }


def gt_scope(gt: dict) -> dict:
    scope = gt.get("scope")
    if scope is None:
        return {"edgeTypes": list(EDGE_TYPES), "complete": True}
    if not isinstance(scope, dict):
        raise ValueError("GT.scope 必须是对象")
    edge_types = scope.get("edgeTypes", list(EDGE_TYPES))
    if not isinstance(edge_types, list) or any(item not in EDGE_TYPES for item in edge_types):
        raise ValueError(f"GT.scope.edgeTypes 含闭集外类型：{edge_types}")
    complete = scope.get("complete", True)
    if not isinstance(complete, bool):
        raise ValueError("GT.scope.complete 必须是布尔值")
    return {"edgeTypes": list(edge_types), "complete": complete}


def resolve_mode(match_mode: str, det_nodes: dict, gt_nodes: dict) -> str:
    if match_mode in ("bbox", "key"):
        return match_mode
    if match_mode != "auto":
        raise ValueError(f"未知匹配模式：{match_mode}")
    all_nodes = list(det_nodes.values()) + list(gt_nodes.values())
    return "key" if all(has_note_key(node) for node in all_nodes) else "bbox"


def expected_calibration_error(samples: list[tuple[float, bool]]) -> float:
    """等宽 10 箱 ECE：|平均分 - 实际正确率| 按样本数加权。"""
    buckets: list[list[tuple[float, bool]]] = [[] for _ in range(ECE_BINS)]
    for score, correct in samples:
        buckets[min(ECE_BINS - 1, int(score * ECE_BINS))].append((score, correct))
    total = len(samples)
    error = 0.0
    for bucket in buckets:
        if not bucket:
            continue
        mean_score = sum(score for score, _ in bucket) / len(bucket)
        accuracy = sum(1 for _, correct in bucket if correct) / len(bucket)
        error += len(bucket) / total * abs(mean_score - accuracy)
    return error


def calibration_report(samples: list[tuple[float, bool]]) -> dict:
    """样本不足只报排序分 + coverage，不报“已校准”（spec §4.2）。"""
    payload = {"object": "edge_exists", "samples": len(samples),
               "minSamples": ECE_MIN_SAMPLES, "bins": ECE_BINS}
    if len(samples) < ECE_MIN_SAMPLES:
        payload.update({"ece": None, "status": "not_calibrated",
                        "reason": f"样本不足（{len(samples)} < {ECE_MIN_SAMPLES}）；"
                                  "score 是排序分不是概率（spec §3.1/§4.2）"})
    else:
        payload.update({"ece": expected_calibration_error(samples),
                        "status": "provisional_not_calibrated",
                        "reason": "score 未做温度缩放，ECE 只作 provisional 参考（spec §4.2）"})
    return payload
