"""梁段聚组（spec §2.2 "梁段/梁组一致度"；plan P2 的候选分组，不做时值决策）。

组 = 共享符干的梁段连通块；组内层数只用"每根符干入射几条梁"的计数投票表达，
不在这里判时值、不改 `score/staff/rhythm.py` 的旧决策。组内计数一致 → 组边 support，
不一致 → neutral（合法 8+16 混合与错连目前不可分，如实留待人工标注）。
"""

from __future__ import annotations

from .candidates import (
    BeamGroupCandidate,
    BeamSegmentCandidate,
    RelationEdge,
    SystemCandidates,
    make_id,
)


def _union_bbox(boxes: list[tuple[float, float, float, float]]):
    return (
        min(box[0] for box in boxes),
        min(box[1] for box in boxes),
        max(box[2] for box in boxes),
        max(box[3] for box in boxes),
    )


def _groups_of(beams: list[BeamSegmentCandidate]) -> list[list[BeamSegmentCandidate]]:
    """按共享符干聚连通块（并查集；顺序确定：段的 id 升序做初值）。"""
    parent = list(range(len(beams)))

    def find(index: int) -> int:
        while parent[index] != index:
            parent[index] = parent[parent[index]]
            index = parent[index]
        return index

    def union(first: int, second: int) -> None:
        left, right = find(first), find(second)
        if left != right:
            parent[max(left, right)] = min(left, right)

    by_stem: dict[str, int] = {}
    for index, beam in enumerate(beams):
        for stem_id in beam.stem_ids:
            if stem_id in by_stem:
                union(by_stem[stem_id], index)
            else:
                by_stem[stem_id] = index
    groups: dict[int, list[BeamSegmentCandidate]] = {}
    for index, beam in enumerate(beams):
        groups.setdefault(find(index), []).append(beam)
    return [stones for _root, stones in sorted(groups.items())]


def group_beams(
    candidates: SystemCandidates,
) -> tuple[list[BeamGroupCandidate], list[RelationEdge]]:
    """梁段 → 梁组候选 + `beam-group` 边（段 → 组）；组内入射梁数不一致记 neutral。"""
    usable = [beam for beam in candidates.beam_segments
              if beam.bbox is not None and beam.stem_ids]
    groups: list[BeamGroupCandidate] = []
    edges: list[RelationEdge] = []
    for index, stones in enumerate(_groups_of(usable)):
        stem_ids = tuple(sorted({stem_id for beam in stones for stem_id in beam.stem_ids}))
        incidents = tuple(
            sum(1 for beam in stones if stem_id in beam.stem_ids) for stem_id in stem_ids)
        top = max(incidents) if incidents else 0
        score = min(incidents) / top if top else 0.0
        status = "support" if len(set(incidents)) <= 1 else "neutral"
        group_id = make_id("beam_group", index)
        proof = (f"layers:{top}", f"incidents:{','.join(str(n) for n in incidents)}")
        if status == "neutral":
            proof += ("inconsistent_incidents",)
        groups.append(BeamGroupCandidate(
            id=group_id,
            measure=min((beam.measure for beam in stones if beam.measure is not None),
                        default=None),
            bbox=_union_bbox([beam.bbox for beam in stones if beam.bbox is not None]),
            score=score,
            margin=None,
            evidence=proof,
            segment_ids=tuple(beam.id for beam in stones),
            stem_ids=stem_ids,
            layers=incidents,
        ))
        for beam in stones:
            edges.append(RelationEdge(
                edge_type="beam-group", source_id=beam.id, target_id=group_id,
                status=status, score=score, margin=None,
                evidence=(f"group:{group_id}",) + proof))
    groups.sort(key=lambda group: (group.bbox or (0.0,) * 4, group.id))
    return groups, edges
