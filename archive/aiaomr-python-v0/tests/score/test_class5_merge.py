"""C1b + P3a：class-5 合并的几何优先/硬约束/模型兜底/无解 abstain（合成用例；class-3 no-op）。"""

from __future__ import annotations

from types import SimpleNamespace

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Evidence, Note, TimeSignature
from aiaomr.score.read_merge import merge_class5_reads, merge_class5_stage
from aiaomr.score.structure.rhythm_parse import (
    NO_VALID_CANDIDATE,
    ParsedBeat,
)
from tests.fixtures.ir import beat as make_beat
from tests.fixtures.ir import note as make_note
from tests.fixtures.ir import read_of

_EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="test")
_TIME_44 = [TimeSignature(measure=1, beats=4, beatType=4)]


def _note(string: int = 2, fret: int = 4, *, digit: bool = True) -> Note:
    return make_note(string=string, fret=fret, digit=str(fret) if digit else None,
                     pitch=None)


def _beat(duration: str = "quarter", dots: int = 0, *, rest: bool = False,
          notes: list[Note] | None = None) -> Beat:
    return make_beat(duration, dots=dots, rest=rest, notes=notes, evidence=_EVIDENCE)


def _read(index: int, beats: list[Beat], **fields) -> MeasureRead:
    return read_of(index, *beats, **fields)


def _merge(reads, suspicious, model_reads, **kwargs):
    return merge_class5_reads(
        reads, suspicious, model_reads, time_signatures=_TIME_44, **kwargs)


def test_complete_geometry_is_kept_even_when_model_is_wrong() -> None:
    geometry = _read(2, [_beat("half", notes=[_note(2, 2)]),
                         _beat("eighth", notes=[_note(2, 2)]),
                         _beat("quarter", dots=1, notes=[_note(2, 4)])])
    model = _read(2, [_beat("half", notes=[_note(2, 4)]),
                      _beat("quarter", rest=True),
                      _beat("eighth", notes=[_note(2, 2)]),
                      _beat("eighth", notes=[_note(2, 2)])])

    merged, info = _merge([geometry], {}, {2: model})

    assert merged[0] is geometry
    assert [beat.duration for beat in merged[0].beats] == ["half", "eighth", "quarter"]
    assert merged[0].beats[0].notes[0].fret == 2
    assert info["kept"] == [2] and info["fallback"] == []
    assert info["acceptedGeometry"] == [2] and info["acceptedModel"] == []


def test_sum_mismatch_falls_back_to_model() -> None:
    geometry = _read(6, [_beat("half", notes=[_note(2, 4)]),
                        _beat("eighth", notes=[_note(2, 4)])])
    model = _read(6, [_beat("half", notes=[_note(2, 4)]),
                      _beat("eighth", notes=[_note(2, 4)]),
                      _beat("quarter", dots=1, notes=[_note(2, 4)])])

    merged, info = _merge([geometry], {6: ["sum_mismatch"]}, {6: model})

    assert merged[0] is model
    assert info["fallback"] == [6]
    assert info["acceptedModel"] == [6] and info["abstained"] == []


def test_silent_tie_half_copies_filled_previous_value() -> None:
    """m19 型：模型漏读静默连音后半（4 音 vs 几何 5 拍），按发声拍对齐并刷新 tie 后半。"""
    geometry = _read(19, [
        _beat("half", notes=[_note(2, 4)]),
        _beat("eighth", notes=[_note(2, 4, digit=False)]),   # 静默 tie 后半
        _beat("eighth", notes=[_note(2, 2)]),
        _beat("eighth", notes=[_note(3, 4)]),
        _beat("eighth", notes=[_note(3, 9)]),
    ])
    geometry.beats[0].notes[0].tie = True
    geometry.beats[1].notes[0].tieFromPrevious = True
    model = _read(19, [
        _beat("half", notes=[_note(2, 2)]),
        _beat("eighth", notes=[_note(2, 4)]),
        _beat("eighth", notes=[_note(3, 11)]),
        _beat("eighth", notes=[_note(3, 9)]),
    ])

    merged, info = _merge([geometry], {19: ["onset_beat_mismatch"]}, {19: model})

    assert [beat.notes[0].fret for beat in merged[0].beats] == [2, 2, 4, 11, 9]
    assert merged[0].beats[1].notes[0].tieFromPrevious is True
    assert merged[0].beats[0].notes[0].tie is True
    assert info["filled"] == [{"measure": 19, "beats": 4}]
    assert info["acceptedGeometry"] == [19]


def test_geometry_beats_model_when_both_are_valid() -> None:
    """两者都自洽但结构不同 → 几何（机器主判；旧代码对非 mergeable 原因会退模型）。"""
    geometry = _read(21, [_beat("eighth", notes=[_note(2, 2)]) for _ in range(4)]
                     + [_beat("half", rest=True)])
    model = _read(21, [_beat("half", notes=[_note(2, 2)]),
                       _beat("half", notes=[_note(2, 2)])])

    merged, info = _merge([geometry], {21: ["symbols_unknown"]}, {21: model})

    assert merged[0] is geometry
    assert info["acceptedGeometry"] == [21] and info["fallback"] == []


def test_tab_onset_mismatch_rejects_geometry_but_zero_blocks_is_no_info() -> None:
    """TAB 攻击 onset 数与发声拍数不符 → 候选不通过；tab_blocks=0/None 不校验。"""
    geometry = _read(23, [_beat("quarter", notes=[_note(2, 2)]) for _ in range(4)])
    model = _read(23, [_beat("quarter", notes=[_note(2, 2)]),
                       _beat("quarter", notes=[_note(2, 2)]),
                       _beat("half", notes=[_note(2, 2)])])

    merged, info = _merge([geometry], {23: ["sum_mismatch"]}, {23: model},
                          tab_blocks={23: 3})
    assert merged[0] is model
    assert info["acceptedModel"] == [23] and info["acceptedGeometry"] == []

    # tab_blocks 反过来说明：模型 3 次发声对不上 → 模型不通过、几何（4 次发声）通过。
    merged, info = _merge([geometry], {23: ["sum_mismatch"]}, {23: model},
                          tab_blocks={23: 4})
    assert merged[0] is geometry

    merged, info = _merge([geometry], {23: ["sum_mismatch"]}, {23: model},
                          tab_blocks={23: 0})
    assert merged[0] is geometry


def test_both_candidates_invalid_abstains_as_unreadable() -> None:
    """几何与模型都违反硬约束 → 不猜：空 beats + unreadable，reason 明确。"""
    geometry = _read(14, [_beat("half", notes=[_note(2, 2)]),
                          _beat("eighth", notes=[_note(2, 2)])])
    model = _read(14, [_beat("half", notes=[_note(2, 2)]),
                       _beat("half", notes=[_note(2, 2)]),
                       _beat("quarter", notes=[_note(2, 2)])])

    merged, info = _merge([geometry], {14: ["symbols_unknown"]}, {14: model})

    assert merged[0].index == 14
    assert merged[0].unreadable is True and merged[0].beats == []
    entry = info["abstained"][0]
    assert entry["measure"] == 14 and entry["reason"] == NO_VALID_CANDIDATE
    assert "geometry:sum_mismatch" in entry["evidence"]
    assert "model:sum_mismatch" in entry["evidence"]
    assert entry["structuralScore"] is None and entry["margin"] is None
    assert info["reasons"] == {"sum_mismatch": 1}
    assert info["acceptedGeometry"] == [] and info["acceptedModel"] == []


def test_model_wins_when_geometry_is_structurally_less_consistent() -> None:
    """结构一致性分差 ≥ margin 时模型可以赢（不再无条件几何优先），外观分不参与。"""
    mismatched = make_note(string=2, fret=4, digit="9", pitch=None)
    geometry = _read(26, [_beat("half", notes=[mismatched]),
                          _beat("half", notes=[_note(2, 4)])])
    model = _read(26, [_beat("quarter", notes=[_note(2, 4)]) for _ in range(4)])

    merged, info = _merge([geometry], {26: ["symbols_unknown"]}, {26: model})

    assert merged[0] is model
    assert info["acceptedModel"] == [26]
    assert info["fallback"] == [26]


def test_tie_broken_geometry_falls_back_to_model() -> None:
    """锚定类硬约束（tie 无源）失败的几何候选不能被接受。"""
    geometry = _read(27, [_beat("half", notes=[_note(2, 4)]),
                          _beat("half", notes=[_note(2, 4)])])
    geometry.beats[1].notes[0].tieFromPrevious = True
    geometry.beats[1].notes[0].fret = 7
    model = _read(27, [_beat("half", notes=[_note(2, 4)]),
                       _beat("half", notes=[_note(2, 4)])])

    merged, info = _merge([geometry], {27: ["symbols_unknown"]}, {27: model})

    assert merged[0] is model
    assert info["acceptedModel"] == [27]


def test_unanchored_geometry_head_is_not_accepted_silently() -> None:
    """发声拍没有 TAB 数字锚定 → veto（不静默写占位品）；无模型可用时 abstain。"""
    geometry = _read(28, [_beat("half", notes=[_note(2, 4)]),
                          _beat("half", notes=[_note(2, 4)])])
    geometry.beats[0].notes[0].digit = None

    merged, info = _merge([geometry], {}, {})

    assert merged[0].unreadable is True and merged[0].beats == []
    assert info["abstained"][0]["measure"] == 28
    assert "unanchored_head" in info["reasons"]


def test_unreadable_geometry_uses_valid_model() -> None:
    geometry = _read(15, [], unreadable=True)
    model = _read(15, [_beat("half", notes=[_note(2, 2)]),
                       _beat("half", notes=[_note(2, 2)])])

    merged, info = _merge([geometry], {15: ["rhythm_unknown"]}, {15: model})

    assert merged[0] is model
    assert info["acceptedModel"] == [15]


def test_class5_stage_payload_keeps_old_keys_and_adds_parse_counts() -> None:
    geometry = _read(1, [_beat("half", notes=[_note(2, 2)]),
                         _beat("half", notes=[_note(2, 2)])])
    model = _read(1, [_beat("half", notes=[_note(2, 2)]),
                      _beat("half", notes=[_note(2, 2)])])

    merged, payload = merge_class5_stage(
        5, [geometry], {}, {1: model}, time_signatures=_TIME_44)

    assert merged is not None and payload is not None
    assert payload["kept"] == 1 and payload["fallback"] == []
    assert payload["acceptedGeometry"] == [1] and payload["acceptedModel"] == []
    assert payload["abstained"] == [] and payload["reasons"] == {}


def test_class3_stage_is_no_op() -> None:
    geometry = _read(2, [_beat("quarter", notes=[_note(2, 2)])])
    assert merge_class5_stage(3, [geometry], {2: ["sum_mismatch"]}, {2: geometry}) == (
        None, None)


def test_tab_attack_onsets_counts_clusters_not_raw_blocks() -> None:
    """stage_read 传 TAB 约束的口径：非 tied 块按 x 聚类，而不是 `len(blocks)`。

    反例取自真实产物：花火 display 5 是 4 块里 1 个括号连音块（3 次发声，raw len 会误杀
    几何 complete）；雨爱 display 82/84 只有 1 个括号连音块、0 次发声（应视为无信息）。
    """
    from aiaomr.cli.stage_read import _tab_attack_onsets

    tab = SimpleNamespace(blocks_by_measure={
        5: [
            {"string": 3, "tied": False, "x": 1567.4},
            {"string": 2, "tied": False, "x": 1661.1},
            {"string": 2, "tied": True, "x": 1715.4},
            {"string": 1, "tied": False, "x": 1769.1},
        ],
        82: [{"string": 1, "tied": True, "x": 1946.9}],
        90: [{"string": 1, "tied": False, "x": 100.0},
             {"string": 2, "tied": False, "x": 100.4}],
    })
    tasks = [SimpleNamespace(
        crop=SimpleNamespace(deg=12.0),
        measures=[SimpleNamespace(index=index, x0=0, x1=2000)
                  for index in (5, 82, 90)],
    )]

    assert _tab_attack_onsets(tab, tasks) == {5: 3, 82: 0, 90: 1}


def test_apply_parse_emits_event_and_hangs_stats_on_ctx() -> None:
    """read 阶段接线：发 `read.parse` 事件并把统计挂到 ctx（verify 用它写 judgements.readParse）。"""
    from aiaomr.cli.stage_read import _apply_parse

    class _Reporter:
        def __init__(self) -> None:
            self.events: list[tuple] = []

        def emit(self, stage: str, event: str, **data) -> None:
            self.events.append((stage, event, data))

    ctx = SimpleNamespace(reporter=_Reporter())
    info = {
        "acceptedGeometry": [1, 2], "acceptedModel": [3],
        "abstained": [{"measure": 4, "reason": NO_VALID_CANDIDATE,
                       "evidence": ["geometry:sum_mismatch"]}],
        "reasons": {"sum_mismatch": 1},
    }

    _apply_parse(ctx, info, [object()] * 4, "hybrid")

    stage, event, data = ctx.reporter.events[0]
    assert (stage, event) == ("read", "read.parse")
    assert data["version"] == 1
    assert data["counts"] == {"acceptedGeometry": 2, "acceptedModel": 1, "abstained": 1}
    assert data["reasons"] == {"sum_mismatch": 1}
    assert data["coverage"] == 0.75
    assert data["path"] == "hybrid"
    assert ctx.parse_abstains == {4: NO_VALID_CANDIDATE}
    assert ctx.parse_summary == {key: data[key] for key in
                                 ("version", "counts", "reasons", "coverage", "measures")}


def test_class3_does_not_write_parse_judgement() -> None:
    """`judgements.readParse` 只在 class-5 写；class-3 不写字段（字节不变）。"""
    from aiaomr.cli.stage_verify import _read_parse_judgement

    summary = {"version": 1, "counts": {"acceptedGeometry": 2, "acceptedModel": 1,
                                        "abstained": 1}, "reasons": {"sum_mismatch": 1},
               "coverage": 0.75, "measures": 4}
    class5_ctx = SimpleNamespace(args=SimpleNamespace(input_class=5),
                                 parse_summary=summary,
                                 parse_abstains={14: NO_VALID_CANDIDATE})
    class3_ctx = SimpleNamespace(args=SimpleNamespace(input_class=3),
                                 parse_summary=summary,
                                 parse_abstains={14: NO_VALID_CANDIDATE})

    assert _read_parse_judgement(class5_ctx) == {
        **summary, "abstains": {"14": NO_VALID_CANDIDATE}}
    assert _read_parse_judgement(class3_ctx) is None
    # class-5 但还没跑合并（无统计）：也不写字段。
    assert _read_parse_judgement(SimpleNamespace(args=SimpleNamespace(input_class=5))) is None


def test_parsed_beat_attack_definition() -> None:
    """攻击拍 = 有音符且不是静默连音后半；`read_merge` 的 TAB 口径依赖它。"""
    assert ParsedBeat("quarter", notes=1).attacks is True
    assert ParsedBeat("quarter", notes=0).attacks is False
    assert ParsedBeat("quarter", notes=1, tie_from_previous=True).attacks is False


def test_geometry_evidence_forwarding_can_flip_decision() -> None:
    """stage_read 透传的 beat x / onset x 能让结构分裁决（不接线时保持 P3a 几何优先）。"""
    from aiaomr.score.structure.structural_score import ReadContext

    geometry = _read(29, [_beat("quarter", notes=[_note(2, 4)]) for _ in range(4)])
    model = _read(29, [_beat("half", notes=[_note(2, 4)]),
                       _beat("half", notes=[_note(2, 4)])])
    evidence = {29: ReadContext(beat_xs=(0.0, 10.0, 1000.0, 1010.0),
                                tab_onsets_x=(0.0, 10.0, 20.0, 30.0), deg=10.0)}

    plain, plain_info = _merge([geometry], {29: ["symbols_unknown"]}, {29: model})
    plumbed, plumbed_info = _merge([geometry], {29: ["symbols_unknown"]}, {29: model},
                                   geometry_evidence=evidence)

    assert plain[0] is geometry and plain_info["acceptedGeometry"] == [29]
    assert plumbed[0] is model and plumbed_info["acceptedModel"] == [29]
