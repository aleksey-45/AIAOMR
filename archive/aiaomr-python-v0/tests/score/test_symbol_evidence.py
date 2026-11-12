"""P4-evidence-wire 单测：证据图审核位构建 / 统计 schema / caps / class-3 不写字段。"""

from __future__ import annotations

from types import SimpleNamespace

from aiaomr.score.structure.candidates import (
    BeamSegmentCandidate,
    DotCandidate,
    FlagCandidate,
    HeadCandidate,
    RestCandidate,
    StemCandidate,
    SystemCandidates,
    TieCandidate,
)
from aiaomr.score.structure.symbol_evidence import (
    MAX_MISSING_PER_SYSTEM,
    ReadEvidence,
    evidence_payload,
    evidence_stats,
    graph_of_candidates,
    system_evidence_of,
)
from aiaomr.score.verify.onset_anchor import TabOnset

DEG = 14.75


def _head(index: int, x: float, filled: bool = True) -> HeadCandidate:
    return HeadCandidate(id=f"head:{index}", measure=1,
                         bbox=(x - 0.45 * DEG, 10.0, x + 0.45 * DEG, 10.0 + 0.75 * DEG),
                         score=0.9, margin=0.2, filled=filled)


def _stem(index: int, x: float, head_ids: tuple[str, ...]) -> StemCandidate:
    return StemCandidate(id=f"stem:{index}", measure=1,
                         bbox=(x, 8.0, x + 1.5, 26.0), score=0.8, margin=None,
                         x=x, thickness=1.5, head_ids=head_ids)


def _beam(index: int, x0: float, x1: float, stem_ids: tuple[str, ...]) -> BeamSegmentCandidate:
    return BeamSegmentCandidate(id=f"beam:{index}", measure=1,
                                bbox=(x0, 6.0, x1, 9.0), score=None, margin=None,
                                layer=1, stem_ids=stem_ids)


def _candidates(*, extra_onset_ok: bool = False) -> SystemCandidates:
    """两音系统：head0/head1 + 两个 stem + 一条梁；是否给第三音取决于参数。"""
    heads = [_head(0, 100.0), _head(1, 200.0)]
    stems = [_stem(0, 104.0, ("head:0",)), _stem(1, 204.0, ("head:1",))]
    if extra_onset_ok:
        heads.append(_head(2, 300.0))
        stems.append(_stem(2, 304.0, ("head:2",)))
    return SystemCandidates(
        heads=heads, stems=stems,
        beam_segments=[_beam(0, 104.0, 204.0, ("stem:0", "stem:1"))],
        flags=[FlagCandidate(id="flag:0", measure=1, bbox=(104.0, 6.0, 110.0, 14.0),
                             score=0.8, margin=None, stem_id="stem:0", hooks=1)],
        rests=[RestCandidate(id="rest:0", measure=1,
                             bbox=(250.0, 12.0, 258.0, 30.0), score=None, margin=None,
                             rest_kind="squiggle", hooks=None, dots=0)],
        dots=[DotCandidate(id="dot:0", measure=1, bbox=(204.0, 24.0, 208.0, 28.0),
                           score=None, margin=None, anchor_kind="head",
                           anchor_id="head:1", count=1)],
        ties=[TieCandidate(id="tie:0", measure=1, bbox=None, score=0.7, margin=None,
                           from_head_id="head:0", to_head_id="head:1")],
    )


def _onsets(*xs: float) -> list:
    return [TabOnset(measure=1, x=x, strings=(1,), tied=(False,)) for x in xs]


def _system() -> SimpleNamespace:
    return SimpleNamespace(id=1, y0=40.0,
                           measures=[SimpleNamespace(index=1, x0=0.0, x1=400.0)])


def test_graph_of_candidates_surfaces_missing_head_from_onset_gap() -> None:
    """TAB 有 attack onset、附近没有 head → missing_head 审核位（只审核，不改输入）。"""
    graph, result, x_offset = graph_of_candidates(_candidates(), _onsets(101.0, 201.0, 301.0),
                                                  DEG)
    assert len(graph.nodes) == 8
    assert graph.anchor["tabOnsets"] == 3
    missing = [item for item in result.missing if item.kind == "missing_head"]
    assert len(missing) == 1
    assert abs(float(missing[0].tab_x) - 301.0) <= 1e-6
    assert abs(x_offset) < DEG


def test_system_evidence_maps_measure_and_is_deterministic() -> None:
    candidates = _candidates()
    first = system_evidence_of(candidates, _onsets(101.0, 201.0, 301.0), DEG,
                             system_id=1, page=1, system=_system())
    second = system_evidence_of(_candidates(), _onsets(101.0, 201.0, 301.0), DEG,
                              system_id=1, page=1, system=_system())
    assert first == second
    assert first.missing[0].measure == 1
    assert first.missing[0].tab_x == first.missing[0].x
    assert first.nodes == 8 and first.edges >= 1
    assert first.as_dict()["missingHeads"] == 1


def test_missing_head_cap_truncates_and_counts() -> None:
    """单系统审核位超过上限 → 截断，missing_total 保真（防单页爆炸）。"""
    onsets = _onsets(*[100.0 + index * 40.0 for index in range(MAX_MISSING_PER_SYSTEM + 5)])
    evidence = system_evidence_of(_candidates(), onsets, DEG, system_id=1, page=1,
                                system=_system())
    assert len(evidence.missing) == MAX_MISSING_PER_SYSTEM
    assert evidence.missing_total == len(onsets) - 1  # x=100 有 head，不算漏检


def test_evidence_stats_and_payload_shape() -> None:
    system = system_evidence_of(_candidates(), _onsets(101.0, 201.0, 301.0), DEG,
                              system_id=1, page=1, system=_system())
    evidence = ReadEvidence(systems=(system,), truncated={"systems": 0, "missingHeads": 0})
    stats = evidence.stats()
    assert stats["version"] == 1
    assert stats["systems"] == 1 and stats["missingHeads"] == 1
    assert stats["missingByReason"] == {"tab_digit_without_head": 1}
    assert isinstance(stats["missingHeads"], int)  # 事件只放计数，明细在 judgements 里
    payload = evidence.payload()
    assert payload["missingHeads"] == [{
        "system": 1, "page": 1, "measure": 1,
        "x": payload["missingHeads"][0]["x"], "y": 40.0,
        "tabX": payload["missingHeads"][0]["tabX"],
        "reason": "tab_digit_without_head"}]
    assert payload["systemsDetail"][0]["system"] == 1
    assert evidence_stats(evidence) == stats
    assert evidence_stats(None) is None and evidence_payload(None) is None


def test_judgement_is_class5_only_and_only_adds_field() -> None:
    from aiaomr.cli.stage_verify import _read_evidence_judgement

    system = system_evidence_of(_candidates(), _onsets(101.0, 201.0), DEG,
                              system_id=1, page=1, system=_system())
    evidence = ReadEvidence(systems=(system,))
    class5 = SimpleNamespace(args=SimpleNamespace(input_class=5), read_evidence=evidence)
    class3 = SimpleNamespace(args=SimpleNamespace(input_class=3), read_evidence=evidence)
    empty = SimpleNamespace(args=SimpleNamespace(input_class=5), read_evidence=None)
    assert _read_evidence_judgement(class5)["missingHeads"] == []
    assert _read_evidence_judgement(class3) is None
    assert _read_evidence_judgement(empty) is None


def test_system_evidence_without_onsets_has_no_missing_heads() -> None:
    system = system_evidence_of(_candidates(extra_onset_ok=True), [], DEG,
                              system_id=1, page=1, system=_system())
    assert system.missing == () and system.missing_total == 0
