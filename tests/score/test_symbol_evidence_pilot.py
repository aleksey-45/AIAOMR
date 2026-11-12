"""P4 evidence-graph pilot 适配测试：真实检测器 dataclass → 证据图、锚定/确定性/性能。"""

from __future__ import annotations

import time
from types import SimpleNamespace

from aiaomr.score.locate.staff.beam_geometry import Beam
from aiaomr.score.locate.staff.dots import DotMark
from aiaomr.score.locate.staff.flags import FlagMark
from aiaomr.score.locate.staff.head_candidates import NoteHead
from aiaomr.score.locate.staff.rest_types import RestMark
from aiaomr.score.locate.staff.stem_model import Stem
from aiaomr.score.locate.staff.symbol_evidence import build_graph, evaluate
from aiaomr.score.verify.onset_anchor import TabOnset

DEG = 14.75


def _symbols():
    symbols = SimpleNamespace()
    symbols.heads = [
        NoteHead(x=40.0, y=20.0, width=0.9 * DEG, height=0.75 * DEG, filled=True, score=0.9),
        NoteHead(x=120.0, y=20.0, width=0.9 * DEG, height=0.75 * DEG, filled=True, score=0.9),
        NoteHead(x=200.0, y=20.0, width=0.9 * DEG, height=0.75 * DEG, filled=True, score=0.9),
    ]
    symbols.stems = [
        Stem(x=46.0, top=10.0, bottom=26.0, thickness=1.5, direction="up", head_indices=(0,)),
        Stem(x=126.0, top=10.0, bottom=26.0, thickness=1.5, direction="up", head_indices=(1,)),
        Stem(x=201.0, top=10.0, bottom=26.0, thickness=1.5, direction="up", head_indices=()),
    ]
    symbols.beams = [Beam(x0=46.0, x1=126.0, top=8.0, bottom=11.0, layer=1, stems=(0, 1))]
    symbols.flags = [
        FlagMark(stem=0, hooks=1, score=0.8, bbox=(46.0, 6.0, 52.0, 14.0),
                 ink_bbox=(47.0, 7.0, 51.0, 13.0)),
        FlagMark(stem=0, hooks=0, score=0.9, bbox=(0.0, 0.0, 0.0, 0.0), ink_bbox=None),
    ]
    symbols.rests = [RestMark(x=260.0, y=12.0, width=8.0, height=18.0, kind="squiggle",
                              hooks=None)]
    symbols.tied_heads = frozenset({1})
    return symbols


def _dots():
    return [DotMark(anchor="head", anchor_index=2, count=1, bbox=(204.0, 24.0, 208.0, 28.0))]


def _onsets():
    return [TabOnset(measure=1, x=41.0, strings=(1,), tied=(False,)),
            TabOnset(measure=1, x=121.0, strings=(1,), tied=(True,)),
            TabOnset(measure=1, x=201.0, strings=(1,), tied=(False,))]


def test_real_dataclasses_build_and_evaluate() -> None:
    """真实 dataclass 走通：无头符干被罚、梁两干支撑、附点锚定、TAB 锚计数正确。"""
    graph = build_graph(_symbols(), dots=_dots(), tab_onsets=_onsets(), deg=DEG)
    result = evaluate(graph)
    assert graph.anchor["tabOnsets"] == 3
    assert graph.anchor["heads"] == 3
    assert "stem:2" in result.low_credibility()
    assert "beam:0" not in result.low_credibility()
    assert "dot:0" not in result.low_credibility()
    assert result.converged and result.rounds <= 3
    assert result.stats()["nodes"] == 10


def test_missing_head_candidate_surfaces_from_tab_anchor() -> None:
    """TAB 有 digit 但该 x 没有符头 → missing_head 候选（软分只排序，锚是硬 gate）。"""
    symbols = _symbols()
    extra = TabOnset(measure=1, x=300.0, strings=(1,), tied=(False,))
    graph = build_graph(symbols, dots=_dots(), tab_onsets=_onsets() + [extra], deg=DEG)
    missing_heads = [item for item in graph.missing if item.kind == "missing_head"]
    assert len(missing_heads) == 1
    assert missing_heads[0].tab_x == 300.0


def test_deterministic_and_inputs_untouched() -> None:
    """同一真实候选两次构图+评估：分数/统计一致，输入对象的字段未被改写。"""
    symbols = _symbols()
    snapshot = ([(head.x, head.y) for head in symbols.heads],
                [(stem.x, stem.top, stem.bottom) for stem in symbols.stems])
    first = evaluate(build_graph(symbols, dots=_dots(), tab_onsets=_onsets(), deg=DEG))
    second = evaluate(build_graph(symbols, dots=_dots(), tab_onsets=_onsets(), deg=DEG))
    assert first.scores == second.scores
    assert first.stats() == second.stats()
    assert ([(head.x, head.y) for head in symbols.heads],
            [(stem.x, stem.top, stem.bottom) for stem in symbols.stems]) == snapshot


def test_wide_system_graph_performance() -> None:
    """120 头 + 120 干 + 40 梁的系统级图：迭代耗时粗测在阈值内。"""
    heads, stems, beams = [], [], []
    for index in range(120):
        x = 20.0 + index * 8.0
        heads.append(NoteHead(x=x, y=20.0, width=0.9 * DEG, height=0.75 * DEG,
                              filled=True, score=0.9))
        stems.append(Stem(x=x + 4.0, top=10.0, bottom=26.0, thickness=1.5,
                          direction="up", head_indices=(index,)))
    for index in range(40):
        beams.append(Beam(x0=20.0 + index * 24, x1=40.0 + index * 24, top=8.0,
                          bottom=11.0, layer=1, stems=(index * 3, index * 3 + 1)))
    symbols = SimpleNamespace(heads=heads, stems=stems, beams=beams, flags=[],
                              rests=[], tied_heads=frozenset())
    onsets = [TabOnset(measure=1, x=21.0 + index * 8.0, strings=(1,), tied=(False,))
              for index in range(120)]
    started = time.perf_counter()
    result = evaluate(build_graph(symbols, tab_onsets=onsets, deg=DEG))
    assert time.perf_counter() - started < 1.0
    assert result.low_credibility() == ()
