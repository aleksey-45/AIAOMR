"""P1 关系边（spec-structural-scoring §1.2/§1.3）：从候选构建带分数/证据的边，不做决策。

分数公式一律用检测器已登记的格距常量归一化（dx/dy、梁带、onset 容差），
测试手算写死具体数字；`decision` 全部保持 None（P1 不做系统级约简）。
"""

from __future__ import annotations

import pytest

from aiaomr.score.structure.candidates import (
    BeamGroupCandidate,
    BeamSegmentCandidate,
    ChordCandidate,
    DotCandidate,
    FlagCandidate,
    HeadCandidate,
    RestCandidate,
    StemCandidate,
    SystemCandidates,
    TabBlockCandidate,
    TieCandidate,
    make_id,
)
from aiaomr.score.structure.relations import build_edges

_DEG = 10.0


def _head(index: int, x: float, y: float, measure: int = 1) -> HeadCandidate:
    return HeadCandidate(
        id=make_id("head", index), measure=measure,
        bbox=(x - 6.0, y - 5.0, x + 6.0, y + 5.0),
        score=0.9, margin=None, evidence=("notehead_ncc",), filled=True)


def _stem(index: int, x: float, top: float, bottom: float,
          head_ids: tuple[str, ...] = ()) -> StemCandidate:
    return StemCandidate(
        id=make_id("stem", index), measure=1,
        bbox=(x - 1.0, top, x + 1.0, bottom), score=None, margin=None,
        evidence=("stem_geometry",), x=x, thickness=2.0, direction="up",
        head_ids=head_ids)


def _edges_of(edges, edge_type: str):
    return [edge for edge in edges if edge.edge_type == edge_type]


def test_head_stem_support_score_and_negative_near_miss() -> None:
    """附着 = support（dx/dy 归一化乘积分）；同 x 但纵向超门 = negative 近失。"""
    heads = [_head(0, 100.0, 200.0), _head(1, 100.0, 350.0)]
    stems = [_stem(0, 100.0, 200.0, 300.0, head_ids=("head:0",))]

    edges, _groups, _chords = build_edges(
        SystemCandidates(heads=heads, stems=stems), _DEG)

    found = _edges_of(edges, "head-stem")
    assert [(edge.source_id, edge.target_id, edge.status) for edge in found] == [
        ("head:0", "stem:0", "support"),
        ("head:1", "stem:0", "negative"),
    ]
    assert found[0].score == pytest.approx(1.0)
    assert found[0].decision is None
    assert "dxDeg:0.00" in found[0].evidence
    assert found[1].score == pytest.approx(1.0)
    assert "dy_out_of_range" in found[1].evidence


def test_stem_beam_score_uses_attach_and_band_normalization() -> None:
    """beam 竖直带 2.0 格、横向容差 0.30 格：dy=7.5px/20px → score=(1-0)*(1-0.375)。"""
    stems = [_stem(0, 150.0, 100.0, 210.0)]
    beams = [BeamSegmentCandidate(
        id="beam_segment:0", measure=1, bbox=(100.0, 200.0, 200.0, 205.0),
        score=None, margin=None, evidence=("beam_geometry",), layer=1,
        stem_ids=("stem:0",))]

    edges, groups, _chords = build_edges(
        SystemCandidates(stems=stems, beam_segments=beams), _DEG)

    stem_beam = _edges_of(edges, "stem-beam")[0]
    assert (stem_beam.source_id, stem_beam.target_id) == ("stem:0", "beam_segment:0")
    assert stem_beam.status == "support"
    assert stem_beam.score == pytest.approx((1.0 - 0.0) * (1.0 - 7.5 / 20.0))
    assert groups[0].segment_ids == ("beam_segment:0",)
    assert groups[0].stem_ids == ("stem:0",)
    assert groups[0].bbox == (100.0, 200.0, 200.0, 205.0)


def test_beam_group_uniform_support_legal_mixture_support_conflict_neutral() -> None:
    """组级投票：各干层数相同 = uniform；合法部分梁 = legal_mixture（两者都 support/1.0）；
    rank 覆盖不嵌套 = conflict（neutral/0.5，符干时值 abstain）。"""
    stems = [_stem(0, 100.0, 100.0, 200.0), _stem(1, 200.0, 100.0, 200.0)]
    consistent = [
        BeamSegmentCandidate(id="beam_segment:0", measure=1,
                             bbox=(90.0, 200.0, 210.0, 206.0), score=None,
                             margin=None, evidence=(), layer=1,
                             stem_ids=("stem:0", "stem:1")),
        BeamSegmentCandidate(id="beam_segment:1", measure=1,
                             bbox=(90.0, 190.0, 210.0, 196.0), score=None,
                             margin=None, evidence=(), layer=2,
                             stem_ids=("stem:0", "stem:1")),
    ]
    legal_mixture = [
        consistent[0],
        BeamSegmentCandidate(id="beam_segment:1", measure=1,
                             bbox=(90.0, 190.0, 110.0, 196.0), score=None,
                             margin=None, evidence=(), layer=2, stem_ids=("stem:0",)),
    ]

    edges, groups, _chords = build_edges(
        SystemCandidates(stems=stems, beam_segments=consistent), _DEG)
    assert all(edge.status == "support" for edge in _edges_of(edges, "beam-group"))
    assert _edges_of(edges, "beam-group")[0].score == pytest.approx(1.0)
    assert groups[0].layers == (2, 2)
    assert groups[0].classification == "uniform"
    assert "classification:uniform" in _edges_of(edges, "beam-group")[0].evidence

    edges, groups, _chords = build_edges(
        SystemCandidates(stems=stems, beam_segments=legal_mixture), _DEG)
    assert all(edge.status == "support" for edge in _edges_of(edges, "beam-group"))
    assert _edges_of(edges, "beam-group")[0].score == pytest.approx(1.0)
    assert groups[0].layers == (2, 1)
    assert groups[0].classification == "legal_mixture"
    assert "classification:legal_mixture" in _edges_of(edges, "beam-group")[0].evidence


def test_beam_group_conflict_is_neutral_and_keeps_incidents_token() -> None:
    """rank1 跨 {0,1}、rank2 跨 {1,2}：每干层数 (1,2,1) 但覆盖不嵌套 → conflict。"""
    stems = [_stem(index, x, 100.0, 200.0) for index, x in
             enumerate((100.0, 200.0, 300.0))]
    conflicting = [
        BeamSegmentCandidate(id="beam_segment:0", measure=1,
                             bbox=(90.0, 200.0, 210.0, 206.0), score=None,
                             margin=None, evidence=(), layer=1,
                             stem_ids=("stem:0", "stem:1")),
        BeamSegmentCandidate(id="beam_segment:1", measure=1,
                             bbox=(190.0, 190.0, 310.0, 196.0), score=None,
                             margin=None, evidence=(), layer=2,
                             stem_ids=("stem:1", "stem:2")),
    ]
    edges, groups, _chords = build_edges(
        SystemCandidates(stems=stems, beam_segments=conflicting), _DEG)

    assert all(edge.status == "neutral" for edge in _edges_of(edges, "beam-group"))
    assert _edges_of(edges, "beam-group")[0].score == pytest.approx(0.5)
    assert groups[0].classification == "conflict"
    assert "inconsistent_incidents" in _edges_of(edges, "beam-group")[0].evidence
    assert "classification:conflict" in _edges_of(edges, "beam-group")[0].evidence


def test_flag_stem_support_and_neutral_when_hooks_unknown() -> None:
    flags = [
        FlagCandidate(id="flag:0", measure=1, bbox=(97.0, 132.0, 115.0, 196.0),
                      score=0.8, margin=None, evidence=("hooks:1",),
                      stem_id="stem:0", hooks=1),
        FlagCandidate(id="flag:1", measure=1, bbox=(97.0, 132.0, 115.0, 196.0),
                      score=0.8, margin=None, evidence=("hooks_unknown",),
                      stem_id="stem:0", hooks=None),
        FlagCandidate(id="flag:2", measure=1, bbox=(97.0, 132.0, 115.0, 196.0),
                      score=0.8, margin=None, evidence=(), stem_id=None, hooks=1),
    ]

    edges, _groups, _chords = build_edges(
        SystemCandidates(stems=[_stem(0, 100.0, 100.0, 200.0)], flags=flags), _DEG)

    found = _edges_of(edges, "flag-stem")
    assert [(edge.source_id, edge.status) for edge in found] == [
        ("flag:0", "support"),
        ("flag:1", "neutral"),
    ]
    assert found[0].score == pytest.approx(0.8)
    assert found[1].score == pytest.approx(0.8)
    assert "flag_score_uncalibrated" in found[0].evidence


def test_dot_attach_score_from_anchor_geometry() -> None:
    """宿主 bbox 归一：dx=3/12、dy=1/(10/2) → 1/(1+0.25+0.2)=0.689655…。"""
    dots = [DotCandidate(
        id="dot:0", measure=1, bbox=(108.0, 198.0, 110.0, 200.0),
        score=None, margin=None, evidence=("dot_geometry",),
        anchor_kind="head", anchor_id="head:0", count=1)]

    edges, _groups, _chords = build_edges(
        SystemCandidates(heads=[_head(0, 100.0, 200.0)], dots=dots), _DEG)

    attach = _edges_of(edges, "dot-attach")[0]
    assert (attach.source_id, attach.target_id) == ("dot:0", "head:0")
    assert attach.status == "support"
    assert attach.score == pytest.approx(1.0 / (1.0 + 3.0 / 12.0 + 1.0 / 5.0))


def _tab(index: int, x: float, measure: int = 1, string: int = 1) -> TabBlockCandidate:
    return TabBlockCandidate(
        id=make_id("tab_block", index), measure=measure,
        bbox=(x - 5.0, 195.0, x + 5.0, 205.0), score=0.9, margin=0.1,
        evidence=("tab_glyph",), string=string, fret=3, mute=False, tied=False)


def test_tab_note_support_with_decreasing_score_and_negative_when_no_head() -> None:
    heads = [_head(0, 103.0, 200.0), _head(1, 160.0, 200.0)]
    blocks = [_tab(0, 100.0), _tab(1, 200.0, string=2)]

    edges, _groups, _chords = build_edges(
        SystemCandidates(heads=heads, tab_blocks=blocks), _DEG)

    found = _edges_of(edges, "tab-note")
    assert [(edge.source_id, edge.target_id, edge.status) for edge in found] == [
        ("tab_block:0", "head:0", "support"),
        ("tab_block:1", "head:1", "negative"),
    ]
    assert found[0].score == pytest.approx(1.0 - 3.0 / 9.0)
    assert found[0].margin is None  # 第二近的 head 在容差外，没有 top1-top2
    assert found[1].score == 0.0
    assert "no_head_within_tolerance" in found[1].evidence


def test_rest_tab_conflict_negative_and_gap_neutral() -> None:
    rests = [
        RestCandidate(id="rest:0", measure=1, bbox=(91.0, 110.0, 111.0, 120.0),
                      score=None, margin=None, evidence=("rest_kind:rect_sits",),
                      rest_kind="rect_sits", hooks=None, dots=0),
        RestCandidate(id="rest:1", measure=2, bbox=(390.0, 110.0, 410.0, 120.0),
                      score=None, margin=None, evidence=("rest_kind:rect_sits",),
                      rest_kind="rect_sits", hooks=None, dots=0),
    ]
    blocks = [_tab(0, 100.0, measure=1), _tab(2, 500.0, measure=2, string=2)]

    edges, _groups, _chords = build_edges(
        SystemCandidates(rests=rests, tab_blocks=blocks), _DEG)

    found = _edges_of(edges, "rest-tab")
    assert [(edge.source_id, edge.target_id, edge.status) for edge in found] == [
        ("rest:0", "tab_block:0", "negative"),
        ("rest:1", "tab_block:2", "neutral"),
    ]
    assert found[0].score == pytest.approx(1.0 - 1.0 / 9.0)
    assert "tab_presence_veto" in found[0].evidence
    assert found[1].score == 0.0
    assert "tab_gap_scope_only" in found[1].evidence


def test_tie_edge_needs_arc_evidence_and_chord_member_uses_virtual_chord() -> None:
    heads = [_head(0, 100.0, 200.0), _head(1, 110.0, 200.0),
             _head(2, 200.0, 200.0), _head(3, 230.0, 200.0)]
    stems = [_stem(0, 100.0, 120.0, 200.0, head_ids=("head:0", "head:1"))]
    ties = [TieCandidate(
        id="tie_arc:0", measure=1, bbox=None, score=0.88, margin=None,
        evidence=("from_unique",), from_head_id="head:2", to_head_id="head:3")]

    edges, _groups, chords = build_edges(
        SystemCandidates(heads=heads, stems=stems, ties=ties), _DEG)

    tie = _edges_of(edges, "tie")[0]
    assert (tie.source_id, tie.target_id) == ("head:2", "head:3")
    assert tie.status == "support"
    assert tie.score == pytest.approx(0.88)  # 弧线采样命中分（0..1）
    assert 0.0 <= tie.score <= 1.0
    assert "tie_hit_score" in tie.evidence
    assert "tie_arc:tie_arc:0" in tie.evidence

    assert len(chords) == 1
    chord = chords[0]
    assert (chord.id, chord.measure, chord.head_ids) == (
        "chord:0", 1, ("head:0", "head:1"))
    assert chord.bbox == (94.0, 195.0, 116.0, 205.0)
    members = _edges_of(edges, "chord-member")
    assert [(edge.source_id, edge.target_id) for edge in members] == [
        ("head:0", "chord:0"), ("head:1", "chord:0")]
    assert all(edge.status == "support" for edge in members)


def test_ambiguous_tie_source_emits_no_tie_edge() -> None:
    ties = [TieCandidate(
        id="tie_arc:0", measure=1, bbox=None, score=None, margin=None,
        evidence=("from_ambiguous:2",), from_head_id=None, to_head_id="head:1")]

    edges, _groups, _chords = build_edges(
        SystemCandidates(heads=[_head(0, 100.0, 200.0), _head(1, 130.0, 200.0)],
                         ties=ties), _DEG)

    assert _edges_of(edges, "tie") == []
    assert all(edge.status in {"support", "negative", "neutral"} for edge in edges)
    assert isinstance(BeamGroupCandidate, type) and isinstance(ChordCandidate, type)
