"""P1 候选 API（spec-structural-scoring §1.1）：dataclass 契约 + 检测器输出→只读候选。

这里只用合成几何对象（检测器的 dataclass 直接手写），不跑 CV：转换是纯函数，
候选召回由 `tools/structure_dump.py` 在真实页上单独验证。
"""

from __future__ import annotations

import pytest

from aiaomr.kernel.contracts import MeasureBox, System
from aiaomr.score.locate.staff.beam_geometry import Beam
from aiaomr.score.locate.staff.dots import DotMark
from aiaomr.score.locate.staff.flags import FlagMark
from aiaomr.score.locate.staff.head_candidates import NoteHead
from aiaomr.score.locate.staff.rest_types import RestMark
from aiaomr.score.locate.staff.stem_model import Stem
from aiaomr.score.structure.adapters import (
    TabInputs,
    beam_candidates,
    dot_candidates,
    flag_candidates,
    head_candidates,
    rest_candidates,
    stem_candidates,
    tab_candidates,
    tie_candidates,
)
from aiaomr.score.structure.candidates import (
    KIND_ORDER,
    NODE_KINDS,
    SystemCandidates,
    make_id,
)

_DEG = 10.0


def _system() -> System:
    """deg=10、两个小节框的合成系统；TAB 弦线在 y=200..230。"""
    return System(
        id=1,
        page=0,
        y0=100.0,
        y1=140.0,
        staffLines=[100.0, 110.0, 120.0, 130.0, 140.0],
        tabY0=200.0,
        tabY1=230.0,
        tabLines=[200.0, 210.0, 220.0, 230.0],
        measures=[
            MeasureBox(index=1, x0=0.0, x1=300.0, width=300.0),
            MeasureBox(index=2, x0=300.0, x1=600.0, width=300.0),
        ],
        headerX0=0.0,
        headerX1=40.0,
    )


def _head(index: int, x: float, y: float, *, filled: bool = True) -> NoteHead:
    return NoteHead(x=x, y=y, width=12.0, height=10.0, filled=filled, score=0.9)


def test_node_kinds_and_id_convention() -> None:
    """节点类别闭集与 id 约定：`kind:序号`，同类内序号由 adapter 按检测器顺序给。"""
    expected = frozenset({
        "head", "stem", "beam_segment", "beam_group", "flag", "rest", "dot",
        "accidental", "tie_arc", "tab_block", "chord",
    })
    assert expected == NODE_KINDS
    assert KIND_ORDER[:3] == ("head", "stem", "beam_segment")
    assert make_id("head", 3) == "head:3"
    assert make_id("tab_block", 0) == "tab_block:0"


def test_heads_from_detector_notes_keep_bbox_score_and_measure() -> None:
    system = _system()

    candidates = head_candidates([_head(0, 100.0, 200.0)], system)

    head = candidates[0]
    assert head.kind == "head"
    assert head.id == "head:0"
    assert head.measure == 1
    assert head.bbox == (94.0, 195.0, 106.0, 205.0)
    assert head.score == 0.9
    assert head.margin is None  # 检测器没给 top1-top2 margin，不伪造
    assert head.filled is True
    assert head.evidence[0] == "notehead_ncc"
    assert "margin_unavailable" in head.evidence


def test_stems_link_head_ids_and_report_missing_score() -> None:
    system = _system()
    heads = [_head(0, 100.0, 200.0)]
    stem = Stem(x=100.0, top=160.0, bottom=205.0, thickness=2.0,
                direction="up", head_indices=(0,))

    stem_candidate = stem_candidates([stem], system)[0]

    assert stem_candidate.kind == "stem"
    assert stem_candidate.id == "stem:0"
    assert stem_candidate.measure == 1
    assert stem_candidate.bbox == (99.0, 160.0, 101.0, 205.0)
    assert stem_candidate.head_ids == ("head:0",)
    assert stem_candidate.thickness == 2.0
    assert stem_candidate.direction == "up"
    assert stem_candidate.score is None
    assert "score_unavailable" in stem_candidate.evidence
    assert len(heads) == 1


def test_beam_flag_rest_candidates_from_detector_marks() -> None:
    system = _system()
    stems = [Stem(x=100.0, top=150.0, bottom=200.0, thickness=2.0,
                  direction="up", head_indices=(0,))]
    beam = Beam(x0=90.0, x1=210.0, top=160.0, bottom=166.0, layer=1, stems=(0,))
    flag = FlagMark(stem=0, hooks=1, score=0.8, bbox=(97.0, 132.0, 115.0, 196.0))
    rest = RestMark(x=320.0, y=110.0, width=30.0, height=10.0,
                    kind="rect_sits", hooks=None, dots=1)

    beam_candidate = beam_candidates([beam], system)[0]
    flag_candidate = flag_candidates([flag], stems, system)[0]
    rest_candidate = rest_candidates([rest], system)[0]

    assert (beam_candidate.kind, beam_candidate.bbox, beam_candidate.layer) == (
        "beam_segment", (90.0, 160.0, 210.0, 166.0), 1)
    assert beam_candidate.stem_ids == ("stem:0",)
    assert "score_unavailable" in beam_candidate.evidence

    assert (flag_candidate.kind, flag_candidate.stem_id, flag_candidate.hooks) == (
        "flag", "stem:0", 1)
    assert flag_candidate.bbox == (97.0, 132.0, 115.0, 196.0)
    assert flag_candidate.score == 0.8
    assert "hooks:1" in flag_candidate.evidence
    assert "ink_density_score" in flag_candidate.evidence

    assert (rest_candidate.kind, rest_candidate.measure) == ("rest", 2)
    assert rest_candidate.bbox == (320.0, 110.0, 350.0, 120.0)
    assert (rest_candidate.rest_kind, rest_candidate.dots) == ("rect_sits", 1)
    assert rest_candidate.score is None


def test_dot_candidate_keeps_anchor_and_count() -> None:
    system = _system()
    heads = [_head(0, 100.0, 200.0)]
    dot = DotMark(anchor="head", anchor_index=0, count=1, bbox=(112.0, 198.0, 114.0, 200.0))
    rest_dot = DotMark(anchor="rest", anchor_index=0, count=2, bbox=(352.0, 108.0, 354.0, 110.0))
    rests = [RestMark(x=320.0, y=110.0, width=30.0, height=10.0,
                      kind="rect_sits", hooks=None, dots=2)]

    candidates = dot_candidates([dot, rest_dot], heads, rests, system)

    assert (candidates[0].kind, candidates[0].anchor_id, candidates[0].count) == (
        "dot", "head:0", 1)
    assert candidates[0].measure == 1
    assert candidates[1].anchor_id == "rest:0"
    assert candidates[1].measure == 2
    assert "score_unavailable" in candidates[0].evidence


def test_tie_candidate_reconstructs_unique_source_or_flags_ambiguity() -> None:
    system = _system()
    heads = [_head(0, 100.0, 200.0), _head(1, 130.0, 200.0)]

    unique = tie_candidates({1: 0.82}, heads, system, _DEG)

    assert len(unique) == 1
    assert (unique[0].kind, unique[0].id) == ("tie_arc", "tie_arc:0")
    assert (unique[0].from_head_id, unique[0].to_head_id) == ("head:0", "head:1")
    assert unique[0].bbox is None  # find_ties 只返回后符头下标，没有弧线 bbox
    assert unique[0].score == 0.82  # 弧线采样命中分（find_ties_scored）
    assert "from_unique" in unique[0].evidence
    assert "arc_bbox_unavailable" in unique[0].evidence

    crowded = [_head(0, 100.0, 200.0), _head(1, 110.0, 201.0), _head(2, 130.0, 200.0)]
    ambiguous = tie_candidates({2: 0.7}, crowded, system, _DEG)

    assert ambiguous[0].from_head_id is None
    assert "from_ambiguous:2" in ambiguous[0].evidence
    assert ambiguous[0].to_head_id == "head:2"
    assert ambiguous[0].score == 0.7


def test_tab_blocks_keep_string_fret_tied_score_and_margin() -> None:
    system = _system()
    tab = TabInputs(
        blocks_by_measure={
            1: [
                {"string": 1, "tied": False, "glyphs": 1, "x": 100.0,
                 "xLeft": 95.0, "xRight": 105.0},
                {"string": 2, "tied": True, "glyphs": 1, "x": 160.0,
                 "xLeft": 155.0, "xRight": 165.0},
            ]
        },
        labels_by_measure={
            1: [
                {"labels": ["3"], "value": 3, "mute": False, "score": 0.91, "margin": 0.12},
                None,
            ]
        },
    )

    candidates = tab_candidates(tab, system)

    assert (candidates[0].id, candidates[0].measure) == ("tab_block:0", 1)
    assert (candidates[0].string, candidates[0].fret, candidates[0].mute) == (1, 3, False)
    assert candidates[0].bbox == (95.0, 195.0, 105.0, 205.0)
    assert (candidates[0].score, candidates[0].margin) == (0.91, 0.12)
    assert candidates[1].tied is True
    assert candidates[1].score is None
    assert "label_abstain" in candidates[1].evidence


def test_system_candidates_records_detector_gaps() -> None:
    """不可得的检测器数据必须显式记录在 `unavailable`，不能静默当 0。"""
    candidates = SystemCandidates(
        unavailable=("stem:score", "beam_segment:score", "tie_arc:bbox"),
        stats={"heads": 0},
    )

    assert "stem:score" in candidates.unavailable
    assert candidates.stats == {"heads": 0}
    assert list(candidates.iter_candidates()) == []


def test_candidate_bbox_must_be_four_numbers() -> None:
    with pytest.raises(ValueError, match="bbox"):
        head_candidates([NoteHead(x=100.0, y=200.0, width=12.0, height=10.0,
                                  filled=True, score=0.9)], _system())[0].__class__(
            id="head:0", measure=1, bbox=(1.0, 2.0, 3.0), score=0.9, margin=None,
            evidence=(), filled=True,
        )
