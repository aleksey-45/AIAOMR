"""`locate/staff/symbol_evidence.py`：互相举证打分（support/penalty、定点迭代、硬锚）。"""

from __future__ import annotations

import time
from types import SimpleNamespace

import pytest

from aiaomr.score.locate.staff.symbol_evidence import (
    LOW_CREDIBILITY,
    build_graph,
    evaluate,
)

DEG = 10.0


def _head(index: int, x: float, y: float = 20.0, filled: bool | None = True):
    return SimpleNamespace(x=x, y=y, width=6.0, height=5.0, filled=filled, score=0.9)


def _stem(index: int, x: float, head_indices: tuple[int, ...] = (), length: float = 3.0):
    return SimpleNamespace(x=x, top=10.0, bottom=10.0 + length * DEG, thickness=1.0,
                           direction="up", head_indices=head_indices)


def _beam(x0: float, x1: float, stems: tuple[int, ...]):
    return SimpleNamespace(x0=x0, x1=x1, top=8.0, bottom=10.0, layer=1, stems=stems)


def _rest(x: float, y: float = 20.0, kind: str = "squiggle"):
    return SimpleNamespace(x=x, y=y, width=8.0, height=16.0, kind=kind, hooks=None)


def _flag(stem: int, bbox: tuple[float, float, float, float]):
    return SimpleNamespace(stem=stem, hooks=1, score=0.8, bbox=bbox, ink_bbox=bbox)


def _dot(anchor: str, anchor_index: int, bbox=(30.0, 20.0, 34.0, 24.0)):
    return SimpleNamespace(anchor=anchor, anchor_index=anchor_index, count=1, bbox=bbox)


def _symbols(**kwargs):
    return SimpleNamespace(heads=kwargs.get("heads", []), stems=kwargs.get("stems", []),
                           beams=kwargs.get("beams", []), flags=kwargs.get("flags", []),
                           rests=kwargs.get("rests", []), tied_heads=kwargs.get("ties", ()))


def _onset(x: float, measure: int = 1):
    return SimpleNamespace(measure=measure, x=x, strings=(1,), tied=(False,))


def test_stem_without_head_is_penalized_and_low_credit() -> None:
    """用户例子：没有符头的符干被打低分（扣分理由可读）。"""
    symbols = _symbols(stems=[_stem(0, 40.0)])
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(41.0)], deg=DEG))
    assert "stem:0" in result.low_credibility()
    assert result.scores["stem:0"] < LOW_CREDIBILITY
    assert any(penalty.reason == "stem_without_head" for penalty in result.penalties)


def test_filled_head_without_stem_penalized_hollow_not() -> None:
    """实心符头需要符干（无干降分）；空心可能是 whole，保守不罚。"""
    symbols = _symbols(heads=[_head(0, 20.0, filled=True), _head(1, 40.0, filled=False)])
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(21.0), _onset(41.0)], deg=DEG))
    assert "head:0" in result.low_credibility()
    assert "head:1" not in result.low_credibility()
    assert any(penalty.reason == "head_without_stem" for penalty in result.penalties)


def test_beam_needs_two_stems() -> None:
    """梁接的符干 <2 → 降分；正常两干支撑 → 保持高分。"""
    heads = [_head(0, 20.0), _head(1, 40.0), _head(2, 80.0)]
    attached = [_stem(0, 22.0, (0,)), _stem(1, 42.0, (1,))]
    symbols = _symbols(heads=heads, stems=attached,
                       beams=[_beam(20.0, 40.0, (0, 1)), _beam(70.0, 90.0, (2,))])
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(31.0), _onset(81.0)], deg=DEG))
    assert "beam:0" not in result.low_credibility()
    assert "beam:1" in result.low_credibility()


def test_rest_on_attack_slot_penalized() -> None:
    """休止中心与 TAB 攻击 onset 同槽 → 降分；空档休止不罚。"""
    symbols = _symbols(rests=[_rest(30.0), _rest(90.0)])
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(34.0)], deg=DEG))
    assert "rest:0" in result.low_credibility()
    assert "rest:1" not in result.low_credibility()
    assert any(penalty.reason == "rest_on_attack_slot" for penalty in result.penalties)


def test_dot_anchor_support_and_bad_anchor_penalty() -> None:
    """附点贴锚点有 support；锚点下标越界 → 降分。"""
    symbols = _symbols(heads=[_head(0, 20.0)], stems=[_stem(0, 22.0, (0,))])
    dots = [_dot("head", 0), _dot("head", 5)]
    result = evaluate(build_graph(symbols, dots=dots, deg=DEG))
    assert "dot:0" not in result.low_credibility()
    assert "dot:1" in result.low_credibility()


def test_tie_orphan_penalized_and_source_support() -> None:
    """tie 后半有左侧同音高前驱 → support；没有 → 降分。"""
    heads = [_head(0, 20.0, y=20.0), _head(1, 30.0, y=20.0), _head(2, 90.0, y=35.0)]
    stems = [_stem(0, 22.0, (0,)), _stem(1, 32.0, (1,))]
    symbols = _symbols(heads=heads, stems=stems, ties=(1, 2))
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(21.0)], deg=DEG))
    assert "head:1" not in result.low_credibility()
    assert "head:2" in result.low_credibility()
    assert any(penalty.reason == "tie_without_source" for penalty in result.penalties)


def test_missing_head_and_digit_candidates_from_anchor() -> None:
    """TAB 有 digit 无 head → missing_head；head 无 digit → missing_digit；tie 后半不算。"""
    heads = [_head(0, 20.0), _head(1, 50.0), _head(2, 70.0)]
    symbols = _symbols(heads=heads, ties=(1,))
    graph = build_graph(symbols, tab_onsets=[_onset(21.0), _onset(90.0)], deg=DEG)
    kinds = [item.kind for item in graph.missing]
    assert "missing_head" in kinds
    assert "missing_digit" in kinds
    assert graph.anchor["tabOnsets"] == 2
    assert graph.anchor["heads"] == 3


def test_normal_chord_keeps_full_credit() -> None:
    """正常和弦（共享干多符头、两干梁）不扣分、credibility 饱和到 1.0。"""
    heads = [_head(0, 20.0, y=18.0), _head(1, 20.0, y=24.0), _head(2, 40.0, y=18.0)]
    stems = [_stem(0, 22.0, (0, 1)), _stem(1, 42.0, (2,))]
    symbols = _symbols(heads=heads, stems=stems, beams=[_beam(20.0, 42.0, (0, 1))])
    result = evaluate(build_graph(symbols, tab_onsets=[_onset(22.0), _onset(42.0)], deg=DEG))
    assert result.penalties == ()
    assert result.low_credibility() == ()
    assert all(score == pytest.approx(1.0) for score in result.scores.values())


def test_short_orphan_stem_stronger_penalty_than_long_orphan() -> None:
    """符干长度边：短+无头 = 强 penalty；正常长度+无头 = 普通 penalty（分开记理由）。"""
    short = _symbols(stems=[_stem(0, 40.0, length=1.5)])
    long = _symbols(stems=[_stem(0, 40.0, length=3.0)])
    short_result = evaluate(build_graph(short, tab_onsets=[_onset(41.0)], deg=DEG))
    long_result = evaluate(build_graph(long, tab_onsets=[_onset(41.0)], deg=DEG))
    assert any(penalty.reason == "stem_short_without_head"
               for penalty in short_result.penalties)
    assert any(penalty.reason == "stem_without_head" for penalty in long_result.penalties)
    assert short_result.penalty_weight["stem:0"] > long_result.penalty_weight["stem:0"]


def test_short_stem_with_head_is_weak_penalty_not_reject() -> None:
    """短+有头 = 弱 penalty（可能是线擦除断段），分数高于短+无头但仍留痕。"""
    heads = [_head(0, 20.0)]
    short = _symbols(heads=heads, stems=[_stem(0, 22.0, (0,), length=1.8)])
    orphan = _symbols(stems=[_stem(0, 22.0, length=1.8)])
    short_result = evaluate(build_graph(short, tab_onsets=[_onset(21.0)], deg=DEG))
    orphan_result = evaluate(build_graph(orphan, tab_onsets=[_onset(21.0)], deg=DEG))
    assert any(penalty.reason == "stem_short_with_head" for penalty in short_result.penalties)
    assert short_result.scores["stem:0"] > orphan_result.scores["stem:0"]


def test_normal_length_stem_with_head_gets_length_support() -> None:
    """正常长度（≥3 格）+ 有头 → stem_length_consistent support 边。"""
    heads = [_head(0, 20.0)]
    symbols = _symbols(heads=heads, stems=[_stem(0, 22.0, (0,))])
    graph = build_graph(symbols, tab_onsets=[_onset(21.0)], deg=DEG)
    assert any(edge.reason == "stem_length_consistent" for edge in graph.edges)


def test_deterministic_and_convergent() -> None:
    """同样输入两次评估：分数/轮次/收敛位一致；2–3 轮内到不动点。"""
    symbols = _symbols(heads=[_head(0, 20.0)], stems=[_stem(0, 22.0, (0,)),
                                                      _stem(1, 60.0)])
    graph = build_graph(symbols, deg=DEG)
    first, second = evaluate(graph), evaluate(graph)
    assert first.scores == second.scores
    assert first.rounds == second.rounds
    assert first.converged and first.rounds <= 3
    assert isinstance(graph.nodes, tuple)


def test_performance_on_wide_graph() -> None:
    """400 节点级图：确定性迭代耗时粗测在阈值内。"""
    heads, stems, beams = [], [], []
    for index in range(120):
        heads.append(_head(index, 20.0 + index * 8))
        stems.append(_stem(index, 22.0 + index * 8, (index,)))
    for index in range(40):
        beams.append(_beam(20.0 + index * 24, 40.0 + index * 24,
                           (index * 3, index * 3 + 1)))
    graph = build_graph(_symbols(heads=heads, stems=stems, beams=beams),
                        deg=DEG, tab_onsets=[_onset(22.0 + index * 8) for index in range(120)])
    started = time.perf_counter()
    result = evaluate(graph)
    assert time.perf_counter() - started < 1.5
    assert result.support_edges > 0
    assert result.low_credibility() == ()
