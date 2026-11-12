"""梁组级层数投票（spec-structural-scoring §5.1.2「P2 组级层数投票口径」）。

组 = 共享符干的梁段连通块 + 平行兄弟组：视频尺度端点裁剪会让同一组的相邻两层梁各只
接到一根符干，按组合并后再算每根梁的覆盖（原接符干 ∪ 组内 x 落在扩边范围内的符干），
每符干层数 = 覆盖它的梁数。分类 uniform / legal_mixture / conflict；conflict 组的符干
层数返回 None（读链 abstain，不按入射计数猜）。纯函数，不改输入，输出确定性排序。
"""

from __future__ import annotations

from collections.abc import Sequence

from ..locate.staff.beam_geometry import Beam
from ..staff.duration import note_duration
from .candidates import (
    BeamGroupCandidate,
    BeamLayerVerdict,
    BeamSegmentCandidate,
    RelationEdge,
    SystemCandidates,
    make_id,
)

#: 两条梁 x 重叠 ≥ min(两条梁跨度)×该比例才算平行同组（视频尺度裁剪对实测重叠 ~0.8）。
BEAM_GROUP_OVERLAP_RATIO = 0.5
#: 平行梁中心 y 差（格）在该带内算同组相邻层；太近是同层碎段，太远是不同梁组。
BEAM_GROUP_LAYER_GAP_DEG = (0.5, 2.0)
#: 梁段 x 端点离符干 ≤ 该值（格）算覆盖，补偿视频尺度端点裁剪；合法部分梁缺口 ≥3 格，不会误吞。
BEAM_GROUP_END_TOL_DEG = 0.45


def _incident_text(values: tuple[int, ...]) -> str:
    return ",".join(str(value) for value in values)


def _center_y(beam: Beam) -> float:
    return (beam.top + beam.bottom) / 2.0


def _stem_groups(beams: list[Beam]) -> list[list[int]]:
    """按共享符干聚连通块（并查集；组按最小梁下标定序）。"""
    parent = list(range(len(beams)))

    def find(index: int) -> int:
        while parent[index] != index:
            parent[index] = parent[parent[index]]
            index = parent[index]
        return index

    by_stem: dict[int, int] = {}
    for index, beam in enumerate(beams):
        for stem in beam.stems:
            if stem not in by_stem:
                by_stem[stem] = index
                continue
            left, right = find(by_stem[stem]), find(index)
            if left != right:
                parent[max(left, right)] = min(left, right)
    groups: dict[int, list[int]] = {}
    for index in range(len(beams)):
        groups.setdefault(find(index), []).append(index)
    return [members for _root, members in sorted(groups.items())]


def _span(beams: list[Beam], group: list[int]) -> tuple[float, float]:
    return (min(beams[index].x0 for index in group),
            max(beams[index].x1 for index in group))


def _nearest_layer_gap(left: list[int], right: list[int], beams: list[Beam]) -> float | None:
    """两组梁里 x 重叠够大的梁对中，最近的中心 y 差（没有可比重叠时返回 None）。"""
    gaps: list[float] = []
    for first in left:
        for second in right:
            beam_a, beam_b = beams[first], beams[second]
            overlap = min(beam_a.x1, beam_b.x1) - max(beam_a.x0, beam_b.x0)
            shortest = min(beam_a.x1 - beam_a.x0, beam_b.x1 - beam_b.x0)
            if overlap <= 0.0 or overlap < BEAM_GROUP_OVERLAP_RATIO * shortest:
                continue
            gaps.append(abs(_center_y(beam_a) - _center_y(beam_b)))
    return min(gaps) if gaps else None


def _parallel_pair(left: list[int], right: list[int], beams: list[Beam],
                   deg: float) -> bool:
    """平行兄弟组：符干不交、x 重叠够、最近梁对中心 y 差落在层距带内。"""
    left_stems = {stem for index in left for stem in beams[index].stems}
    right_stems = {stem for index in right for stem in beams[index].stems}
    if left_stems & right_stems:
        return False
    left_x0, left_x1 = _span(beams, left)
    right_x0, right_x1 = _span(beams, right)
    overlap = min(left_x1, right_x1) - max(left_x0, right_x0)
    shortest = min(left_x1 - left_x0, right_x1 - right_x0)
    if overlap <= 0.0 or overlap < BEAM_GROUP_OVERLAP_RATIO * shortest:
        return False
    gap = _nearest_layer_gap(left, right, beams)
    low, high = BEAM_GROUP_LAYER_GAP_DEG
    return gap is not None and low * deg <= gap <= high * deg


def _merged_groups(beams: list[Beam], deg: float) -> list[list[int]]:
    """初始共享符干组 + 迭代合并平行兄弟组，直到不动点。"""
    groups = _stem_groups(beams)
    merged = True
    while merged:
        merged = False
        for first in range(len(groups)):
            for second in range(first + 1, len(groups)):
                if not _parallel_pair(groups[first], groups[second], beams, deg):
                    continue
                groups[first] = sorted(groups[first] + groups[second])
                groups.pop(second)
                merged = True
                break
            if merged:
                break
    return groups


def _single_sibling_pair(initial: list[list[int]], group: list[int]) -> bool:
    """合并组是否恰由两个初始子组构成、且两个子组各只有一根梁。

    一根梁单独成组只可能是"没有主梁可依附的孤钩"：正常同组的梁共享符干，不会再被拆开。
    两个这样的单梁子组被判为平行兄弟组时，它们就是同一梁结构被视频尺度端点裁剪拆开的
    两层（各只接到一根符干），互为补齐层；此时 x 容差区分不了"该补"（m13）与"不该补"
    （m21，补了会多算第 3 层），必须按组形态判定。两根梁以上一组的 [2,1] 形态仍走容差。
    """
    parts = [subset for subset in initial if set(subset) & set(group)]
    return len(parts) == 2 and all(len(subset) == 1 for subset in parts)


def _group_coverage(
    beams: list[Beam], group: list[int], stem_xs: Sequence[float], deg: float,
    *, paired: bool = False,
) -> tuple[tuple[int, ...], list[set[int]]]:
    """组内符干全集（按 x 升序）+ 每根梁的覆盖（原接符干 ∪ x 在扩边范围内的符干）。

    `paired=True`（该组是两个单梁子组的裁剪对）时两根梁互为补齐层，都覆盖组内全部符干；
    这是 x 容差区分不出的形态：m13 要补 7.5 px 到对侧符干，同一间距在 m21 补了会多出第 3 层。
    """
    stems = tuple(sorted({stem for index in group for stem in beams[index].stems},
                         key=lambda stem: (stem_xs[stem], stem)))
    tolerance = BEAM_GROUP_END_TOL_DEG * deg
    covers: list[set[int]] = []
    for index in group:
        beam = beams[index]
        if paired:
            covers.append(set(stems))
            continue
        cover = set(beam.stems)
        cover.update(stem for stem in stems
                     if beam.x0 - tolerance <= stem_xs[stem] <= beam.x1 + tolerance)
        covers.append(cover)
    return stems, covers


def _ordered_covers(beams: list[Beam], group: list[int],
                    covers: list[set[int]]) -> list[set[int]]:
    """按"到符干自由端的距离"排 rank：`Beam.layer` 就是检测器按该距离算的层号；
    端点裁剪对里层号可能并列，用覆盖广度、中心 y、梁下标做确定性兜底。"""
    entries = list(zip(group, covers))
    entries.sort(key=lambda item: (beams[item[0]].layer, -len(item[1]),
                                   _center_y(beams[item[0]]), item[0]))
    return [cover for _index, cover in entries]


def _contiguous(cover: set[int], positions: dict[int, int]) -> bool:
    indexes = sorted(positions[stem] for stem in cover)
    return bool(indexes) and indexes[-1] - indexes[0] + 1 == len(indexes)


def _nested_prefix(covers: list[set[int]], stems: tuple[int, ...]) -> bool:
    """rank r+1 的覆盖 ⊆ rank r 的覆盖，且每根符干被覆盖的 rank 是前缀 {1..n}。"""
    for upper, lower in zip(covers, covers[1:]):
        if not lower <= upper:
            return False
    for stem in stems:
        ranks = [rank for rank, cover in enumerate(covers) if stem in cover]
        if ranks != list(range(len(ranks))):
            return False
    return True


def _classify(stems: tuple[int, ...], covers: list[set[int]],
              layer_values: tuple[int, ...], ordered: list[set[int]]) -> str:
    positions = {stem: index for index, stem in enumerate(stems)}
    if not all(_contiguous(cover, positions) for cover in covers):
        return "conflict"
    if len(set(layer_values)) <= 1:
        return "uniform"
    return "legal_mixture" if _nested_prefix(ordered, stems) else "conflict"


def group_beam_layers(
    beams: Sequence[Beam], stem_xs: Sequence[float], deg: float
) -> tuple[list[BeamLayerVerdict], dict[int, int | None]]:
    """梁段 → 组级层数裁决 + 每符干层数（conflict 组的符干给 None = 读链 abstain）。

    `stem_xs` 与 `Beam.stems` 用同一套符干下标；未被任何梁覆盖的符干不出现在返回的
    dict 里。`deg <= 0`/空输入返回 `([], {})`；不修改任何输入。
    """
    beam_list = list(beams)
    if deg <= 0 or not beam_list:
        return [], {}
    items: list[tuple[int, Beam]] = []
    for index, beam in enumerate(beam_list):
        stems = tuple(stem for stem in beam.stems if 0 <= stem < len(stem_xs))
        if not stems or beam.x1 <= beam.x0:
            continue
        items.append((index, beam if stems == beam.stems else Beam(
            x0=beam.x0, x1=beam.x1, top=beam.top, bottom=beam.bottom,
            layer=beam.layer, stems=stems)))
    geometry = [beam for _index, beam in items]
    initial = _stem_groups(geometry)
    verdicts: list[BeamLayerVerdict] = []
    layers_by_stem: dict[int, int | None] = {}
    for group in _merged_groups(geometry, deg):
        stems, covers = _group_coverage(
            geometry, group, stem_xs, deg,
            paired=_single_sibling_pair(initial, group))
        layer_values = tuple(
            sum(1 for cover in covers if stem in cover) for stem in stems)
        ordered = _ordered_covers(geometry, group, covers)
        classification = _classify(stems, covers, layer_values, ordered)
        evidence = (f"classification:{classification}",
                    f"incidents:{_incident_text(layer_values)}")
        verdicts.append(BeamLayerVerdict(
            beam_ids=tuple(make_id("beam_segment", items[position][0])
                           for position in group),
            stem_indices=stems, layers=layer_values,
            classification=classification, evidence=evidence))
        for stem, layers in zip(stems, layer_values):
            layers_by_stem[stem] = None if classification == "conflict" else layers
    return verdicts, layers_by_stem


def group_durations(
    verdicts: Sequence[BeamLayerVerdict],
) -> dict[int, tuple[str, ...]]:
    """每根符干的时值候选（filled head 前提；只给候选不判时值，conflict 组不给）。"""
    durations: dict[int, tuple[str, ...]] = {}
    for verdict in verdicts:
        if verdict.classification == "conflict":
            continue
        for stem, layers in zip(verdict.stem_indices, verdict.layers):
            duration = note_duration(True, True, layers, 0)
            durations[stem] = (duration,) if duration is not None else ()
    return durations


def _union_bbox(boxes: list[tuple[float, float, float, float]]):
    return (
        min(box[0] for box in boxes),
        min(box[1] for box in boxes),
        max(box[2] for box in boxes),
        max(box[3] for box in boxes),
    )


def group_beams(
    candidates: SystemCandidates, deg: float
) -> tuple[list[BeamGroupCandidate], list[RelationEdge]]:
    """梁段候选 → 梁组候选 + `beam-group` 边（段 → 组）。

    evidence 固定带 `classification:`/`incidents:` 两个 token（metrics internal 解析）；
    uniform/legal_mixture → support/1.0，conflict → neutral/0.5。
    """
    stem_index = {stem.id: index for index, stem in enumerate(candidates.stems)}
    stem_xs = [stem.x for stem in candidates.stems]
    beams: list[Beam] = []
    segments: list[BeamSegmentCandidate] = []
    for segment in candidates.beam_segments:
        if segment.bbox is None or segment.bbox[2] <= segment.bbox[0]:
            continue
        if not segment.stem_ids:
            continue
        stems = tuple(stem_index[stem_id] for stem_id in segment.stem_ids
                      if stem_id in stem_index)
        if not stems:
            continue
        beams.append(Beam(
            x0=segment.bbox[0], x1=segment.bbox[2],
            top=segment.bbox[1], bottom=segment.bbox[3],
            layer=segment.layer, stems=stems))
        segments.append(segment)
    verdicts, _layers = group_beam_layers(beams, stem_xs, deg)
    segment_of = {make_id("beam_segment", position): segment
                  for position, segment in enumerate(segments)}
    stem_id_of = {index: stem.id for index, stem in enumerate(candidates.stems)}
    groups: list[BeamGroupCandidate] = []
    edges: list[RelationEdge] = []
    for group_index, verdict in enumerate(verdicts):
        stones = [segment_of[beam_id] for beam_id in verdict.beam_ids]
        stem_ids = tuple(sorted(stem_id_of[stem] for stem in verdict.stem_indices))
        counts = dict(zip(verdict.stem_indices, verdict.layers))
        layers = tuple(counts[stem_index[stem_id]] for stem_id in stem_ids)
        top = max(layers) if layers else 0
        conflict = verdict.classification == "conflict"
        score = 0.5 if conflict else 1.0
        status = "neutral" if conflict else "support"
        group_id = make_id("beam_group", group_index)
        proof = (f"layers:{top}", f"incidents:{_incident_text(layers)}",
                 f"classification:{verdict.classification}")
        if conflict:
            proof += ("inconsistent_incidents",)
        groups.append(BeamGroupCandidate(
            id=group_id,
            measure=min((stone.measure for stone in stones
                         if stone.measure is not None), default=None),
            bbox=_union_bbox([stone.bbox for stone in stones if stone.bbox is not None]),
            score=score, margin=None, evidence=proof,
            segment_ids=tuple(stone.id for stone in stones),
            stem_ids=stem_ids, layers=layers,
            classification=verdict.classification))
        for stone in stones:
            edges.append(RelationEdge(
                edge_type="beam-group", source_id=stone.id, target_id=group_id,
                status=status, score=score, margin=None,
                evidence=(f"group:{group_id}",) + proof))
    groups.sort(key=lambda group: (group.bbox or (0.0,) * 4, group.id))
    return groups, edges
