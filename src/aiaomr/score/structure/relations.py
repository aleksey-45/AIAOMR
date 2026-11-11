"""从候选构建关系边（spec-structural-scoring §1.2/§1.3）：只暴露证据与排序分。

每条边带 `edge_type/source_id/target_id/status/score/margin/decision/evidence`；
`status` 是图层（support 有正证据 / negative 有反向证据 / neutral 证据不足），
`decision` 恒 None（系统级约简属 P2/P3）。分数一律是归一化特征的积或比，用检测器
已登记的格距常量做尺度（`STEM_ATTACH_*`、`BEAM_ATTACH_TOL_DEG`/`BEAM_BAND_DEG`、
`BLOCK_BEAT_DX_DEG`），不引入未登记魔数；检测器丢掉的分数写 None，不伪造。
"""

from __future__ import annotations

from ..geometry_measures import BLOCK_BEAT_DX_DEG
from ..locate.staff.beam_geometry import BEAM_ATTACH_TOL_DEG, BEAM_BAND_DEG
from ..locate.staff.stem_detect import STEM_ATTACH_DX_DEG, STEM_ATTACH_DY_DEG
from .beam_groups import group_beams
from .candidates import (
    EDGE_TYPES as _EDGE_TYPE_CLOSED_SET,
)
from .candidates import (
    BBox,
    ChordCandidate,
    RelationEdge,
    SystemCandidates,
    TabBlockCandidate,
    make_id,
)

_EDGE_RANK = {edge_type: index for index, edge_type in enumerate(_EDGE_TYPE_CLOSED_SET)}


def _clamp01(value: float) -> float:
    return max(0.0, min(1.0, value))


def _center(bbox: BBox) -> tuple[float, float]:
    return (bbox[0] + bbox[2]) / 2.0, (bbox[1] + bbox[3]) / 2.0


def _by_measure(candidates: SystemCandidates) -> dict[int, list]:
    heads: dict[int, list] = {}
    for head in candidates.heads:
        if head.measure is not None:
            heads.setdefault(head.measure, []).append(head)
    return heads


def edge_sort_key(edge: RelationEdge) -> tuple:
    """确定性 JSON 顺序：先边类型闭集序，再 source/target id。"""
    return (_EDGE_RANK.get(edge.edge_type, len(_EDGE_RANK)), edge.source_id, edge.target_id)


def head_stem_edges(candidates: SystemCandidates, deg: float) -> list[RelationEdge]:
    """符头-符干：已配上的给 support（dx/dy 归一化乘积分）；同 x 超纵向门给 negative。"""
    dx_tol = STEM_ATTACH_DX_DEG * deg
    dy_tol = STEM_ATTACH_DY_DEG * deg
    if dx_tol <= 0 or dy_tol <= 0:
        return []
    heads = {head.id: head for head in candidates.heads}
    edges: list[RelationEdge] = []
    attached: set[str] = set()
    for stem in candidates.stems:
        for head_id in stem.head_ids:
            head = heads.get(head_id)
            if head is None or head.bbox is None or stem.bbox is None:
                continue
            attached.add(head_id)
            center_x, center_y = _center(head.bbox)
            dx = abs(stem.x - center_x)
            dy = min(abs(center_y - stem.bbox[1]), abs(center_y - stem.bbox[3]))
            score = _clamp01(1.0 - dx / dx_tol) * _clamp01(1.0 - dy / dy_tol)
            edges.append(RelationEdge(
                edge_type="head-stem", source_id=head_id, target_id=stem.id,
                status="support", score=score,
                evidence=(f"dxDeg:{dx / deg:.2f}", f"dyDeg:{dy / deg:.2f}",
                          f"stem:{stem.id}")))
    for head in candidates.heads:
        if head.id in attached or head.bbox is None:
            continue
        best: tuple[float, object] | None = None
        for stem in candidates.stems:
            if stem.bbox is None or head.bbox is None:
                continue
            center_x, center_y = _center(head.bbox)
            dx = abs(stem.x - center_x)
            if dx > dx_tol:
                continue
            dy = min(abs(center_y - stem.bbox[1]), abs(center_y - stem.bbox[3]))
            if dy <= dy_tol:
                continue
            if best is None or dx < best[0]:
                best = (dx, stem)
        if best is not None:
            dx, stem = best
            edges.append(RelationEdge(
                edge_type="head-stem", source_id=head.id, target_id=stem.id,
                status="negative", score=_clamp01(1.0 - dx / dx_tol),
                evidence=("dy_out_of_range", f"dxDeg:{dx / deg:.2f}")))
    return edges


def stem_beam_edges(candidates: SystemCandidates, deg: float) -> list[RelationEdge]:
    """符干-梁段：横向 attach 容差与纵向梁带归一化，边只连检测器已归属的段。"""
    attach_tol = BEAM_ATTACH_TOL_DEG * deg
    band = BEAM_BAND_DEG * deg
    if attach_tol <= 0 or band <= 0:
        return []
    stems = {stem.id: stem for stem in candidates.stems}
    edges: list[RelationEdge] = []
    for beam in candidates.beam_segments:
        if beam.bbox is None:
            continue
        center_y = (beam.bbox[1] + beam.bbox[3]) / 2.0
        for stem_id in beam.stem_ids:
            stem = stems.get(stem_id)
            if stem is None or stem.bbox is None:
                continue
            gap_x = 0.0
            if not beam.bbox[0] <= stem.x <= beam.bbox[2]:
                gap_x = min(abs(stem.x - beam.bbox[0]), abs(stem.x - beam.bbox[2]))
            gap_y = min(abs(center_y - stem.bbox[1]), abs(center_y - stem.bbox[3]))
            dx_norm = gap_x / attach_tol
            dy_norm = gap_y / band
            if dx_norm > 1.0 or dy_norm > 1.0:
                continue
            edges.append(RelationEdge(
                edge_type="stem-beam", source_id=stem.id, target_id=beam.id,
                status="support", score=(1.0 - dx_norm) * (1.0 - dy_norm),
                evidence=(f"dxDeg:{gap_x / deg:.2f}", f"dyDeg:{gap_y / deg:.2f}",
                          f"layer:{beam.layer}")))
    return edges


def flag_stem_edges(candidates: SystemCandidates) -> list[RelationEdge]:
    """符尾-符干自由端：钩数判不出时 status=neutral（分数是检测器墨密度分，未校准）。"""
    edges: list[RelationEdge] = []
    for flag in candidates.flags:
        if flag.stem_id is None:
            continue
        proof = ["flag_score_uncalibrated"]
        proof.append("hooks_unknown" if flag.hooks is None else f"hooks:{flag.hooks}")
        if flag.score is None:
            proof.append("score_unavailable")
        edges.append(RelationEdge(
            edge_type="flag-stem", source_id=flag.id, target_id=flag.stem_id,
            status="support" if flag.hooks is not None else "neutral",
            score=flag.score, evidence=tuple(proof)))
    return edges


def dot_attach_edges(candidates: SystemCandidates) -> list[RelationEdge]:
    """附点-宿主：宿主 bbox 归一化间距 → `1/(1+dx/w+dy/(h/2))`（无新常量）。"""
    anchors = {head.id: head for head in candidates.heads}
    anchors.update({rest.id: rest for rest in candidates.rests})
    edges: list[RelationEdge] = []
    for dot in candidates.dots:
        anchor = anchors.get(dot.anchor_id)
        if dot.bbox is None or anchor is None or anchor.bbox is None:
            continue
        width = anchor.bbox[2] - anchor.bbox[0]
        height = anchor.bbox[3] - anchor.bbox[1]
        if anchor.id == "":
            continue
        center_x, center_y = _center(dot.bbox)
        gap_x = max(0.0, center_x - anchor.bbox[2])
        gap_y = abs(center_y - (anchor.bbox[1] + anchor.bbox[3]) / 2.0)
        dx_norm = gap_x / width if width > 0 else 0.0
        dy_norm = gap_y / (height / 2.0) if height > 0 else 0.0
        edges.append(RelationEdge(
            edge_type="dot-attach", source_id=dot.id, target_id=anchor.id,
            status="support", score=1.0 / (1.0 + dx_norm + dy_norm),
            evidence=(f"anchor:{dot.anchor_kind}", f"count:{dot.count}",
                      f"dxNorm:{dx_norm:.2f}", f"dyNorm:{dy_norm:.2f}")))
    return edges


def tab_note_edges(candidates: SystemCandidates, deg: float) -> list[RelationEdge]:
    """TAB 块-符头：同小节最近符头在 onset 容差内给 support（分数随距离降），否则 negative。"""
    tolerance = BLOCK_BEAT_DX_DEG * deg
    if tolerance <= 0:
        return []
    heads_by_measure = _by_measure(candidates)
    edges: list[RelationEdge] = []
    for block in candidates.tab_blocks:
        if block.bbox is None or block.measure is None:
            continue
        heads = heads_by_measure.get(block.measure) or []
        if not heads:
            continue
        block_x, _ = _center(block.bbox)
        ranked = sorted(
            ((abs(_center(head.bbox)[0] - block_x), head) for head in heads
             if head.bbox is not None),
            key=lambda item: (item[0], item[1].id))
        gap, head = ranked[0]
        if gap > tolerance:
            edges.append(RelationEdge(
                edge_type="tab-note", source_id=block.id, target_id=head.id,
                status="negative", score=0.0,
                evidence=("no_head_within_tolerance", f"dxDeg:{gap / deg:.2f}")))
            continue
        score = 1.0 - gap / tolerance
        margin = None
        if len(ranked) > 1 and ranked[1][0] <= tolerance:
            margin = score - (1.0 - ranked[1][0] / tolerance)
        edges.append(RelationEdge(
            edge_type="tab-note", source_id=block.id, target_id=head.id,
            status="support", score=score, margin=margin,
            evidence=(f"dxDeg:{gap / deg:.2f}", f"string:{block.string}",
                      f"fret:{block.fret if block.fret is not None else 'unknown'}")))
    return edges


def rest_tab_edges(candidates: SystemCandidates, deg: float) -> list[RelationEdge]:
    """休止-TAB：同位置 TAB presence 否决休止（negative）；空档只约束范围（neutral）。"""
    tolerance = BLOCK_BEAT_DX_DEG * deg
    if tolerance <= 0:
        return []
    blocks_by_measure: dict[int, list[TabBlockCandidate]] = {}
    for block in candidates.tab_blocks:
        if block.bbox is not None and block.measure is not None:
            blocks_by_measure.setdefault(block.measure, []).append(block)
    edges: list[RelationEdge] = []
    for rest in candidates.rests:
        if rest.bbox is None or rest.measure is None:
            continue
        blocks = blocks_by_measure.get(rest.measure) or []
        if not blocks:
            continue
        rest_x, _ = _center(rest.bbox)
        ranked = sorted(
            ((abs(_center(block.bbox)[0] - rest_x), block) for block in blocks),
            key=lambda item: (item[0], item[1].id))
        gap, block = ranked[0]
        if gap <= tolerance:
            edges.append(RelationEdge(
                edge_type="rest-tab", source_id=rest.id, target_id=block.id,
                status="negative", score=1.0 - gap / tolerance,
                evidence=("tab_presence_veto", f"dxDeg:{gap / deg:.2f}")))
        else:
            edges.append(RelationEdge(
                edge_type="rest-tab", source_id=rest.id, target_id=block.id,
                status="neutral", score=0.0, evidence=("tab_gap_scope_only",)))
    return edges


def tie_edges(candidates: SystemCandidates) -> list[RelationEdge]:
    """tie：两端符头都在才连边；边分 = 弧线采样命中分（`find_ties_scored`，0..1）。"""
    edges: list[RelationEdge] = []
    for arc in candidates.ties:
        if arc.from_head_id is None or arc.to_head_id is None:
            continue
        edges.append(RelationEdge(
            edge_type="tie", source_id=arc.from_head_id, target_id=arc.to_head_id,
            status="support", score=arc.score,
            evidence=(f"tie_arc:{arc.id}", "tie_hit_score") + arc.evidence))
    return edges


def chord_edges(
    candidates: SystemCandidates,
) -> tuple[list[ChordCandidate], list[RelationEdge]]:
    """和弦：共享同一符干的多个符头 → 虚拟 `chord` 节点 + `chord-member` 边。"""
    heads = {head.id: head for head in candidates.heads}
    chords: list[ChordCandidate] = []
    edges: list[RelationEdge] = []
    for stem in candidates.stems:
        member_ids = sorted(
            head_id for head_id in stem.head_ids
            if head_id in heads and heads[head_id].bbox is not None)
        if len(member_ids) < 2:
            continue
        boxes = [heads[head_id].bbox for head_id in member_ids]
        scores = [heads[head_id].score for head_id in member_ids]
        known = [score for score in scores if score is not None]
        chord_id = make_id("chord", len(chords))
        chords.append(ChordCandidate(
            id=chord_id, measure=heads[member_ids[0]].measure,
            bbox=(min(box[0] for box in boxes), min(box[1] for box in boxes),
                  max(box[2] for box in boxes), max(box[3] for box in boxes)),
            score=min(known) if known else None, margin=None,
            evidence=("shared_stem", f"stem:{stem.id}", "beat_unavailable"),
            head_ids=tuple(member_ids)))
        for head_id in member_ids:
            edges.append(RelationEdge(
                edge_type="chord-member", source_id=head_id, target_id=chord_id,
                status="support", score=min(known) if known else None,
                evidence=(f"chord:{chord_id}", "shared_stem")))
    chords.sort(key=lambda chord: (chord.bbox or (0.0,) * 4, chord.id))
    return chords, edges


def build_edges(candidates: SystemCandidates, deg: float) -> tuple[list, list, list]:
    """构建一个系统的全部关系边；返回 `(edges, beam_groups, chords)`（后两者是组级节点）。"""
    edges: list[RelationEdge] = []
    edges += head_stem_edges(candidates, deg)
    edges += stem_beam_edges(candidates, deg)
    groups, group_edges = group_beams(candidates, deg)
    edges += group_edges
    edges += flag_stem_edges(candidates)
    edges += tab_note_edges(candidates, deg)
    edges += rest_tab_edges(candidates, deg)
    edges += dot_attach_edges(candidates)
    edges += tie_edges(candidates)
    chords, chord_member_edges = chord_edges(candidates)
    edges += chord_member_edges
    edges.sort(key=edge_sort_key)
    return edges, groups, chords
