"""无 GT 的内部自洽率（spec-structural-scoring §5.1.2）：只报率，不冒充 P/R。"""

from __future__ import annotations


def _rate(numerator: int, denominator: int):
    return numerator / denominator if denominator else None


def internal_metrics(node_map: dict, edges) -> dict:
    """未附着头率/无头符干率、梁组入射数不一致率、flag/tab/rest 自洽率。

    beam-group 的组归属边用 **support + neutral**：组内入射数不一致的组，生产者会把它
    标成 neutral（分歧留在图上），只用 support 会把非一致组整组漏掉、`inconsistent`
    恒为 0；negative 边仍排除。`beamGroup.byStatus/neutralEdges` 让不一致组来源可见。
    其它关系（附着/命中/冲突）仍只认 support 边。
    """
    support = [edge for edge in edges if edge["status"] == "support"]
    grouped = [edge for edge in edges if edge["status"] != "negative"]
    kinds = {node_id: node["kind"] for node_id, node in node_map.items()}

    def neighbours(edge_type: str, kind: str, source=None) -> dict[str, set[str]]:
        pool = support if source is None else source
        found = {node_id: set() for node_id, value in kinds.items() if value == kind}
        for edge in pool:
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
    groups = neighbours("beam-group", "beam_group", grouped)
    segments = neighbours("stem-beam", "beam_segment")
    beam_by_status = {"support": 0, "negative": 0, "neutral": 0}
    for edge in edges:
        if edge["edge_type"] == "beam-group":
            beam_by_status[edge["status"]] += 1
    attached_heads = sum(1 for values in heads.values() if values)
    stems_with_head = sum(1 for values in stems.values() if values)
    evaluable = inconsistent = 0
    for group_segments in groups.values():
        counts: dict[str, int] = {}
        for segment_id in group_segments:
            for stem_id in segments.get(segment_id, ()):
                counts[stem_id] = counts.get(stem_id, 0) + 1
        if not counts:
            continue
        evaluable += 1
        if len(set(counts.values())) > 1:
            inconsistent += 1
    attached_flags = sum(1 for values in flags.values() if values)
    onset_hits = sum(1 for values in tabs.values() if values)
    conflicts = sum(1 for values in rests.values() if values)
    return {
        "headStem": {"heads": len(heads), "attached": attached_heads,
                     "unattachedRate": _rate(len(heads) - attached_heads, len(heads)),
                     "stems": len(stems), "withHead": stems_with_head,
                     "headlessRate": _rate(len(stems) - stems_with_head, len(stems))},
        "beamGroup": {"groups": len(groups), "evaluable": evaluable,
                      "inconsistent": inconsistent, "rate": _rate(inconsistent, evaluable),
                      "byStatus": beam_by_status,
                      "neutralEdges": beam_by_status["neutral"]},
        "flagStem": {"flags": len(flags), "attached": attached_flags,
                     "rate": _rate(attached_flags, len(flags))},
        "tabNote": {"tabBlocks": len(tabs), "onsetHit": onset_hits,
                    "rate": _rate(onset_hits, len(tabs))},
        "restTab": {"rests": len(rests), "conflicts": conflicts,
                    "rate": _rate(conflicts, len(rests))},
    }
