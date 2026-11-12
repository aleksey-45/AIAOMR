"""无 GT 的内部自洽率（spec-structural-scoring §5.1.2/§5.2）：只报率，不冒充 P/R。"""

from __future__ import annotations

#: 梁组分类闭集（task-5 写入 beam-group 边 evidence 的 `classification:<值>` token）。
BEAM_GROUP_CLASSES = ("uniform", "legal_mixture", "conflict")


def _rate(numerator: int, denominator: int):
    return numerator / denominator if denominator else None


def _evidence_tokens(edge: dict) -> dict[str, str]:
    """把 evidence 里的 `key:value` token 拆成 dict（list[str] 或单个 str 都认）。"""
    evidence = edge.get("evidence")
    items = [evidence] if isinstance(evidence, str) else evidence
    if not isinstance(items, (list, tuple)):
        return {}
    tokens: dict[str, str] = {}
    for item in items:
        if not isinstance(item, str):
            continue
        name, separator, value = item.partition(":")
        if separator and name and name not in tokens:
            tokens[name] = value
    return tokens


def _incident_values(raw) -> list[int] | None:
    """`incidents:2,2,1` → [2, 2, 1]；缺失/非法返回 None。"""
    if not isinstance(raw, str) or not raw.strip():
        return None
    try:
        values = [int(part) for part in raw.split(",") if part.strip()]
    except ValueError:
        return None
    return values or None


def _endpoint(edge: dict, kinds: dict[str, str], kind: str) -> str | None:
    for field in ("source_id", "target_id"):
        if kinds.get(edge[field]) == kind:
            return edge[field]
    return None


def _beam_group_section(kinds: dict[str, str], edges) -> dict:
    """梁组分类计数 + 旧字段（组数/入射数不一致率/状态计数）。

    `inconsistent` 旧语义保留：组内各符干入射梁数不唯一。新 dump 有 `classification:`
    token 时以组级 `incidents:` token 为准（组级投票口径）；旧 dump（无 classification
    token）退回 stem-beam 覆盖计数，数字与 task-1 基线逐项一致。
    """
    status_counts = {"support": 0, "negative": 0, "neutral": 0}
    group_edges: dict[str, list[dict]] = {}
    for edge in edges:
        if edge["edge_type"] != "beam-group":
            continue
        status_counts[edge["status"]] += 1
        group_id = _endpoint(edge, kinds, "beam_group")
        if group_id is None or edge["status"] == "negative":
            continue
        group_edges.setdefault(group_id, []).append(edge)
    segment_stems: dict[str, set[str]] = {}
    for edge in edges:
        if edge["edge_type"] != "stem-beam" or edge["status"] != "support":
            continue
        segment_id = _endpoint(edge, kinds, "beam_segment")
        stem_id = _endpoint(edge, kinds, "stem")
        if segment_id is not None and stem_id is not None:
            segment_stems.setdefault(segment_id, set()).add(stem_id)
    classification = {"uniform": 0, "legal_mixture": 0, "conflict": 0, "missing": 0}
    evaluable = inconsistent = 0
    for group_id in sorted(group_edges):
        tokens = [_evidence_tokens(edge) for edge in group_edges[group_id]]
        classes = {token["classification"] for token in tokens if token.get("classification")}
        if "conflict" in classes:
            classification["conflict"] += 1
        elif "legal_mixture" in classes:
            classification["legal_mixture"] += 1
        elif "uniform" in classes:
            classification["uniform"] += 1
        else:
            classification["missing"] += 1
        incidents = None
        if classes:
            for token in tokens:
                incidents = _incident_values(token.get("incidents"))
                if incidents is not None:
                    break
        if incidents is None:
            counts: dict[str, int] = {}
            for edge in group_edges[group_id]:
                segment_id = _endpoint(edge, kinds, "beam_segment")
                if segment_id is None:
                    continue
                for stem_id in segment_stems.get(segment_id, ()):
                    counts[stem_id] = counts.get(stem_id, 0) + 1
            incidents = sorted(counts.values())
        if not incidents:
            continue
        evaluable += 1
        if len(set(incidents)) > 1:
            inconsistent += 1
    classified = sum(classification[name] for name in BEAM_GROUP_CLASSES)
    conflict_rate = _rate(classification["conflict"], classified)
    return {
        "groups": len(group_edges),
        "evaluable": evaluable,
        "inconsistent": inconsistent,
        "rate": _rate(inconsistent, evaluable),
        "byStatus": status_counts,
        "neutralEdges": status_counts["neutral"],
        "classification": classification,
        "classified": classified,
        "conflictRate": conflict_rate,
        "layerRate": None if conflict_rate is None else 1.0 - conflict_rate,
    }


def internal_metrics(node_map: dict, edges) -> dict:
    """未附着头率/无头符干率、梁组分类/入射数不一致率、flag/tab/rest 自洽率。

    beam-group 的组归属边用 support + neutral（冲突组本身标 neutral），negative 排除；
    其它关系（附着/命中/冲突）只认 support 边。
    """
    support = [edge for edge in edges if edge["status"] == "support"]
    kinds = {node_id: node["kind"] for node_id, node in node_map.items()}

    def neighbours(edge_type: str, kind: str) -> dict[str, set[str]]:
        found = {node_id: set() for node_id, value in kinds.items() if value == kind}
        for edge in support:
            if edge["edge_type"] != edge_type:
                continue
            source_id, target_id = edge["source_id"], edge["target_id"]
            if source_id in found:
                found[source_id].add(target_id)
            if target_id in found:
                found[target_id].add(source_id)
        return found

    heads = neighbours("head-stem", "head")
    stems = neighbours("head-stem", "stem")
    flags = neighbours("flag-stem", "flag")
    tabs = neighbours("tab-note", "tab_block")
    rests = neighbours("rest-tab", "rest")
    attached_heads = sum(1 for values in heads.values() if values)
    stems_with_head = sum(1 for values in stems.values() if values)
    attached_flags = sum(1 for values in flags.values() if values)
    onset_hits = sum(1 for values in tabs.values() if values)
    conflicts = sum(1 for values in rests.values() if values)
    return {
        "headStem": {"heads": len(heads), "attached": attached_heads,
                     "unattachedRate": _rate(len(heads) - attached_heads, len(heads)),
                     "stems": len(stems), "withHead": stems_with_head,
                     "headlessRate": _rate(len(stems) - stems_with_head, len(stems))},
        "beamGroup": _beam_group_section(kinds, edges),
        "flagStem": {"flags": len(flags), "attached": attached_flags,
                     "rate": _rate(attached_flags, len(flags))},
        "tabNote": {"tabBlocks": len(tabs), "onsetHit": onset_hits,
                    "rate": _rate(onset_hits, len(tabs))},
        "restTab": {"rests": len(rests), "conflicts": conflicts,
                    "rate": _rate(conflicts, len(rests))},
    }
