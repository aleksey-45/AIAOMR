"""P2 梁组级层数投票（spec-structural-scoring §5.1.2）：合成 Beam/stem_xs，不跑真图。

坐标与间隙取自雨爱 class-5 真图 P0 dump（deg=13.25）：m13 [1,1] 裁剪对、m15/m21 [2,1]
裁剪对、m13 合法混合 16+16+8。多干覆盖、rank 前缀/嵌套与 conflict 用合成用例。
"""

from __future__ import annotations

from aiaomr.score.locate.staff.beam_geometry import Beam
from aiaomr.score.structure.beam_groups import (
    group_beam_layers,
    group_beams,
    group_durations,
)
from aiaomr.score.structure.candidates import (
    BeamSegmentCandidate,
    StemCandidate,
    SystemCandidates,
    make_id,
)
from aiaomr.score.structure.dump import structure_payload
from aiaomr.score.structure.graph import build_system_graph, graphs_counts

_DEG = 13.25


def _beam(x0: float, x1: float, top: float, bottom: float, layer: int = 1,
          stems: tuple[int, ...] = ()) -> Beam:
    return Beam(x0=x0, x1=x1, top=top, bottom=bottom, layer=layer, stems=stems)


def _layers_of(verdict, indices: tuple[int, ...]) -> dict[int, int]:
    return dict(zip(verdict.stem_indices, verdict.layers))


def test_parallel_clipped_pair_merges_to_uniform_layers() -> None:
    """m13 [1,1] 裁剪对：两层梁各只接一根干、端点差 4/7.5 px → 合并成每干 2 层。"""
    beams = [
        _beam(976.0, 1008.0, 393.0, 408.0, stems=(0,)),
        _beam(984.0, 1014.0, 411.0, 425.0, stems=(1,)),
    ]
    stem_xs = [976.5, 1012.0]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert len(verdicts) == 1
    verdict = verdicts[0]
    assert verdict.beam_ids == ("beam_segment:0", "beam_segment:1")
    assert verdict.stem_indices == (0, 1)
    assert verdict.layers == (2, 2)
    assert verdict.classification == "uniform"
    assert "classification:uniform" in verdict.evidence
    assert "incidents:2,2" in verdict.evidence
    assert layers == {0: 2, 1: 2}


def test_second_layer_hook_is_not_extended_into_third_layer() -> None:
    """m21 [2,1]：第二层钩已给 stem0 两层；另一根 7.5 px 外的梁不能再补成第 3 层。"""
    beams = [
        _beam(310.0, 342.0, 1016.0, 1032.0, layer=1, stems=(0,)),
        _beam(310.0, 323.0, 1027.0, 1032.0, layer=2, stems=(0,)),
        _beam(319.0, 347.0, 1035.0, 1045.0, layer=1, stems=(1,)),
    ]
    stem_xs = [311.5, 346.0]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert [(verdict.layers, verdict.classification) for verdict in verdicts] == [
        ((2, 2), "uniform")]
    assert layers == {0: 2, 1: 2}


def test_endpoint_coverage_bridges_second_stem_side() -> None:
    """m15 [2,1]：主梁右端离 stem1 只差 4 px → stem1 也得到 2 层；不会多算第 3 层。"""
    beams = [
        _beam(1796.0, 1828.0, 393.0, 408.0, layer=1, stems=(0,)),
        _beam(1796.0, 1809.0, 403.0, 408.0, layer=2, stems=(0,)),
        _beam(1805.0, 1834.0, 411.0, 425.0, layer=1, stems=(1,)),
    ]
    stem_xs = [1796.5, 1832.0]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert len(verdicts) == 1
    assert verdicts[0].layers == (2, 2)
    assert verdicts[0].classification == "uniform"
    assert layers == {0: 2, 1: 2}


def test_legal_mixture_partial_second_layer_is_not_conflict() -> None:
    """m13 x1050 组合法混合：主梁跨 3 干、第二层只跨 2 干 → 16+16+8，不是冲突。"""
    beams = [
        _beam(1050.0, 1126.0, 386.0, 393.0, layer=1, stems=(0, 1, 2)),
        _beam(1050.0, 1088.0, 397.0, 403.0, layer=2, stems=(0, 1)),
    ]
    stem_xs = [1050.5, 1088.0, 1125.5]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert len(verdicts) == 1
    assert verdicts[0].layers == (2, 2, 1)
    assert verdicts[0].classification == "legal_mixture"
    assert layers == {0: 2, 1: 2, 2: 1}


def test_legal_mixture_first_note_keeps_single_layer() -> None:
    """m77/m79 型尾部梁组：主梁跨 3 干、第二层只跨后两干 → (1,2,2) = 8+16+16。"""
    beams = [
        _beam(497.0, 575.0, 393.0, 408.0, layer=1, stems=(0, 1, 2)),
        _beam(543.0, 575.0, 411.0, 425.0, layer=2, stems=(1, 2)),
    ]
    stem_xs = [497.5, 542.5, 575.0]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert len(verdicts) == 1
    assert verdicts[0].layers == (1, 2, 2)
    assert verdicts[0].classification == "legal_mixture"
    assert layers == {0: 1, 1: 2, 2: 2}
    assert group_durations(verdicts) == {0: ("eighth",), 1: ("16th",), 2: ("16th",)}


def test_conflict_when_rank_coverage_not_nested_abstains() -> None:
    """rank2 覆盖 {1,2} 不嵌套于 rank1 {0,1} → conflict，组内符干层数全 None。"""
    beams = [
        _beam(95.0, 145.0, 200.0, 206.0, layer=1, stems=(0, 1)),
        _beam(135.0, 185.0, 190.0, 196.0, layer=2, stems=(1, 2)),
    ]
    stem_xs = [100.0, 140.0, 180.0]

    verdicts, layers = group_beam_layers(beams, stem_xs, _DEG)

    assert [(verdict.layers, verdict.classification) for verdict in verdicts] == [
        ((1, 2, 1), "conflict")]
    assert layers == {0: None, 1: None, 2: None}


def test_single_beam_and_empty_inputs() -> None:
    beams = [_beam(95.0, 150.0, 200.0, 206.0, stems=(0, 1))]

    verdicts, layers = group_beam_layers(beams, [100.0, 140.0], _DEG)
    assert verdicts[0].layers == (1, 1)
    assert verdicts[0].classification == "uniform"
    assert layers == {0: 1, 1: 1}

    # 未被任何梁覆盖的符干不出现在返回 dict 里。
    assert group_beam_layers(beams, [100.0, 140.0, 900.0], _DEG)[1] == {0: 1, 1: 1}
    assert group_beam_layers([], [100.0], _DEG) == ([], {})
    assert group_beam_layers(beams, [100.0, 140.0], 0.0) == ([], {})


def test_vote_is_deterministic_and_does_not_modify_inputs() -> None:
    beams = [
        _beam(976.0, 1008.0, 393.0, 408.0, stems=(0,)),
        _beam(984.0, 1014.0, 411.0, 425.0, stems=(1,)),
        _beam(1050.0, 1126.0, 386.0, 393.0, layer=1, stems=(2, 3, 4)),
        _beam(1050.0, 1088.0, 397.0, 403.0, layer=2, stems=(2, 3)),
    ]
    stem_xs = [976.5, 1012.0, 1050.5, 1088.0, 1125.5]
    beam_snapshot = [(beam.x0, beam.x1, beam.top, beam.bottom, beam.layer,
                      beam.stems) for beam in beams]

    first = group_beam_layers(beams, stem_xs, _DEG)
    second = group_beam_layers(beams, stem_xs, _DEG)

    assert first == second
    assert beam_snapshot == [(beam.x0, beam.x1, beam.top, beam.bottom, beam.layer,
                              beam.stems) for beam in beams]
    assert stem_xs == [976.5, 1012.0, 1050.5, 1088.0, 1125.5]
    assert [verdict.classification for verdict in first[0]] == ["uniform", "legal_mixture"]


def test_group_durations_only_for_evaluable_stems() -> None:
    verdicts, _layers = group_beam_layers(
        [
            _beam(1050.0, 1126.0, 386.0, 393.0, layer=1, stems=(0, 1, 2)),
            _beam(1050.0, 1088.0, 397.0, 403.0, layer=2, stems=(0, 1)),
        ],
        [1050.5, 1088.0, 1125.5], _DEG)

    assert group_durations(verdicts) == {0: ("16th",), 1: ("16th",), 2: ("eighth",)}

    conflict, _layers = group_beam_layers(
        [
            _beam(95.0, 145.0, 200.0, 206.0, layer=1, stems=(0, 1)),
            _beam(135.0, 185.0, 190.0, 196.0, layer=2, stems=(1, 2)),
        ], [100.0, 140.0, 180.0], _DEG)
    assert group_durations(conflict) == {}


def _stem_candidate(index: int, x: float) -> StemCandidate:
    return StemCandidate(
        id=make_id("stem", index), measure=1, bbox=(x - 1.0, 100.0, x + 1.0, 200.0),
        score=None, margin=None, evidence=("stem_geometry",), x=x, thickness=2.0,
        direction="up", head_ids=())


def _beam_candidate(index: int, x0: float, x1: float, top: float, bottom: float,
                    layer: int = 1, stems: tuple[int, ...] = ()) -> BeamSegmentCandidate:
    return BeamSegmentCandidate(
        id=make_id("beam_segment", index), measure=1, bbox=(x0, top, x1, bottom),
        score=None, margin=None, evidence=("beam_geometry",), layer=layer,
        stem_ids=tuple(make_id("stem", stem) for stem in stems))


def test_group_beams_evidence_tokens_status_and_graph_counts() -> None:
    uniform = SystemCandidates(
        stems=[_stem_candidate(0, 100.0), _stem_candidate(1, 140.0)],
        beam_segments=[_beam_candidate(0, 95.0, 150.0, 200.0, 206.0, stems=(0, 1)),
                       _beam_candidate(1, 95.0, 150.0, 190.0, 196.0, layer=2,
                                       stems=(0, 1))])
    groups, edges = group_beams(uniform, 10.0)
    assert [(group.layers, group.classification) for group in groups] == [
        ((2, 2), "uniform")]
    assert groups[0].evidence == ("layers:2", "incidents:2,2", "classification:uniform")
    assert all(edge.status == "support" and edge.score == 1.0 for edge in edges)
    assert "classification:uniform" in edges[0].evidence

    conflict = SystemCandidates(
        stems=[_stem_candidate(index, x) for index, x in
               enumerate((100.0, 140.0, 180.0))],
        beam_segments=[_beam_candidate(0, 95.0, 145.0, 200.0, 206.0, stems=(0, 1)),
                       _beam_candidate(1, 135.0, 185.0, 190.0, 196.0, layer=2,
                                       stems=(1, 2))])
    conflict_groups, conflict_edges = group_beams(conflict, 10.0)
    assert conflict_groups[0].classification == "conflict"
    assert "inconsistent_incidents" in conflict_groups[0].evidence
    assert all(edge.status == "neutral" and edge.score == 0.5 for edge in conflict_edges)

    graphs = [build_system_graph(uniform, system=1, page=0, deg=10.0),
              build_system_graph(conflict, system=2, page=0, deg=10.0)]
    assert graphs_counts(graphs)["beamGroups"] == {
        "groups": 2, "uniform": 1, "legalMixture": 0, "conflict": 1}
    assert structure_payload(graphs, corpus="synthetic")["stats"]["beamGroups"] == {
        "groups": 2, "uniform": 1, "legalMixture": 0, "conflict": 1}
    assert [graph.counts()["beamGroups"]["groups"] for graph in graphs] == [1, 1]
