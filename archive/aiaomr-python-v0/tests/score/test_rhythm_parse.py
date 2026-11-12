"""P3a 小节候选选择单测：硬约束闭集、几何优先、受约束模型兜底、无解 abstain。

全部合成 `MeasureRead`/`Beat`，不跑真图。TAB 约束按"攻击 onset 数"（非 tied 块按 x 聚类）
而不是原始块数：花火 display 5（4 块里 1 个括号连音块、3 次发声）与雨爱 display 82/84
（单块是括号连音、0 次发声）是口径反例，见 `test_tie_block_is_not_an_attack`。
"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat
from aiaomr.score.structure.rhythm_parse import (
    ABSTAINED,
    ACCEPTED_GEOMETRY,
    ACCEPTED_MODEL,
    AMBIGUOUS,
    DECISIONS,
    NO_VALID_CANDIDATE,
    REASONS,
    VIOLATIONS,
    ParsedBeat,
    beats_of,
    select_candidates,
    select_parse,
    select_parse_ranked,
    ticks_of,
    validate_candidate,
)
from aiaomr.score.structure.structural_score import (
    ANCHOR_FAILED,
    ANCHOR_UNVERIFIED,
    ANCHOR_VERIFIED,
    MAX_CANDIDATES,
    ONSET_SPACING_MISMATCH,
    STRUCT_MARGIN,
    W_ONSET_SPACING,
    Candidate,
    anchor_rank,
    digit_fret_component,
    notes_of,
    onset_spacing_component,
    rank_candidates,
    riff_deviation,
    structure_score,
    tie_violations,
    unanchored_heads,
)
from tests.fixtures.ir import beat as make_beat
from tests.fixtures.ir import note as make_note
from tests.fixtures.ir import read_of

_EXPECTED = 32  # 4/4：四分 = 8 tick


def _beat(duration: str = "quarter", *, notes: int = 1, rest: bool = False,
          tie: bool = False) -> Beat:
    """造一拍；`notes` 是音数（0 = 空拍），`tie` 表示连音后半。"""
    note_list = [make_note(tie_from_previous=tie) for _ in range(notes)]
    return make_beat(duration, rest=rest, notes=note_list)


def _parsed(duration: str | None = "quarter", *, dots: int = 0, rest: bool = False,
            notes: int = 1, tie: bool = False) -> ParsedBeat:
    return ParsedBeat(duration=duration, dots=dots, rest=rest, notes=notes,
                      tie_from_previous=tie)


def _read(index: int, *beats: Beat, **fields) -> MeasureRead:
    return read_of(index, *beats, **fields)


def test_ticks_of_follows_invariant_table() -> None:
    """拍和沿用 verify.invariants 的常量表：whole=32、附点四分=12、32 分=1。"""
    assert ticks_of((_parsed("whole"), _parsed("quarter", dots=1), _parsed("32nd"))) == 45


def test_beats_of_maps_read_beats() -> None:
    read = _read(1, _beat("quarter"), _beat("eighth", notes=0, rest=True),
                 _beat("half", notes=2, tie=True))
    parsed = beats_of(read)
    assert [(beat.duration, beat.dots, beat.rest, beat.notes, beat.tie_from_previous)
            for beat in parsed] == [
        ("quarter", 0, False, 1, False), ("eighth", 0, True, 0, False),
        ("half", 0, False, 2, True),
    ]
    assert beats_of(None) == ()


def test_valid_candidate_has_no_violations() -> None:
    beats = tuple(_parsed() for _ in range(4))
    assert validate_candidate(beats, _EXPECTED, tab_blocks=None) == ()
    assert validate_candidate(beats, _EXPECTED, tab_blocks=4) == ()


def test_sum_mismatch_and_duration_unknown() -> None:
    assert validate_candidate(tuple(_parsed() for _ in range(4)), _EXPECTED,
                              tab_blocks=None) == ()
    assert validate_candidate(tuple(_parsed() for _ in range(3)), _EXPECTED,
                              tab_blocks=None) == ("sum_mismatch",)
    # duration 未知的候选不能算拍和：只报 duration_unknown，不叠加 sum_mismatch。
    unknown = (_parsed(None),) + tuple(_parsed() for _ in range(3))
    assert validate_candidate(unknown, _EXPECTED, tab_blocks=None) == ("duration_unknown",)


def test_empty_beat_and_rest_with_notes() -> None:
    assert validate_candidate(
        (_parsed(notes=0),) + tuple(_parsed() for _ in range(3)),
        _EXPECTED, tab_blocks=None) == ("empty_beat",)
    assert validate_candidate(
        (_parsed(rest=True, notes=1),) + tuple(_parsed() for _ in range(3)),
        _EXPECTED, tab_blocks=None) == ("rest_with_notes",)


def test_tab_onset_mismatch_counts_attacks_only() -> None:
    """TAB 块数只约束发声拍；连音后半不算攻击，tab_blocks=0/None 视为无信息不校验。"""
    attacks = tuple(_parsed() for _ in range(4))
    assert validate_candidate(attacks, _EXPECTED, tab_blocks=3) == ("tab_onset_mismatch",)
    assert validate_candidate(attacks, _EXPECTED, tab_blocks=0) == ()
    assert validate_candidate(attacks, _EXPECTED, tab_blocks=None) == ()
    # 花火 display 5 形态：3 次发声 + 1 个静默连音后半，tab_blocks=3 合法。
    tied = (_parsed(), _parsed(), _parsed(tie=True), _parsed())
    assert validate_candidate(tied, _EXPECTED, tab_blocks=3) == ()
    # 雨爱 display 82 形态：整小节 1 个连音后半，tab_blocks=0（无攻击块）不校验。
    silent = (_parsed("whole", tie=True),)
    assert validate_candidate(silent, 32, tab_blocks=0) == ()


def test_geometry_priority_when_both_valid() -> None:
    """几何与模型都自洽但结构不同 → 几何（机器主判，模型只是兜底）。"""
    geometry = _read(7, *[_beat() for _ in range(4)])
    model = _read(7, _beat("half"), _beat("half"))
    parse = select_parse(7, geometry, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_GEOMETRY
    assert parse.reason is None
    assert parse.beats == beats_of(geometry)
    assert parse.evidence == ("geometry:valid", "model:valid")


def test_geometry_valid_model_invalid_stays_geometry() -> None:
    """几何自洽、模型违反拍和：旧合并会退回模型整读，P3a 必须拿回几何。"""
    geometry = _read(8, *[_beat() for _ in range(4)])
    model = _read(8, *[_beat() for _ in range(3)])
    parse = select_parse(8, geometry, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_GEOMETRY
    assert parse.beats == beats_of(geometry)
    assert "model:sum_mismatch" in parse.evidence


def test_invalid_geometry_valid_model_uses_model() -> None:
    geometry = _read(9, *[_beat() for _ in range(3)])
    model = _read(9, _beat("half"), _beat("half"))
    parse = select_parse(9, geometry, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_MODEL
    assert parse.beats == beats_of(model)
    assert "geometry:sum_mismatch" in parse.evidence


def test_both_invalid_abstains_with_closed_reason() -> None:
    geometry = _read(10, *[_beat() for _ in range(3)])
    model = _read(10, *[_beat() for _ in range(5)])
    parse = select_parse(10, geometry, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ABSTAINED
    assert parse.reason == NO_VALID_CANDIDATE
    assert parse.beats is None
    assert "geometry:sum_mismatch" in parse.evidence
    assert "model:sum_mismatch" in parse.evidence
    assert parse.decision in DECISIONS
    assert {item.split(":", 1)[1] for item in parse.evidence
            if not item.endswith(":missing")} <= VIOLATIONS


def test_missing_candidates_are_reported_not_validated() -> None:
    model = _read(11, _beat("half"), _beat("half"))
    parse = select_parse(11, None, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_MODEL
    assert "geometry:missing" in parse.evidence
    empty = _read(11, unreadable=True)
    parse = select_parse(11, empty, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_MODEL
    parse = select_parse(11, empty, None, _EXPECTED, tab_blocks=None)
    assert parse.decision == ABSTAINED
    assert parse.evidence == ("geometry:missing", "model:missing")


def test_expected_ticks_unknown_skips_sum_check() -> None:
    """拍号缺失时不能拿一个猜出来的期望值否决候选；其余硬约束照旧。"""
    geometry = _read(12, _beat("whole"))
    parse = select_parse(12, geometry, None, None, tab_blocks=None)
    assert parse.decision == ACCEPTED_GEOMETRY
    three = _read(13, *[_beat() for _ in range(3)])
    parse = select_parse(13, three, None, None, tab_blocks=None)
    assert parse.decision == ACCEPTED_GEOMETRY


def test_decisions_and_violations_are_closed_sets() -> None:
    assert frozenset({ACCEPTED_GEOMETRY, ACCEPTED_MODEL, ABSTAINED}) == DECISIONS
    assert frozenset({
        "sum_mismatch", "duration_unknown", "empty_beat", "rest_with_notes",
        "tab_onset_mismatch", "tie_broken", "unanchored_head",
    }) == VIOLATIONS
    assert frozenset({"no_valid_candidate", "ambiguous_candidates"}) == REASONS

# ---- P3b-lite：显式排序 + 锚定优先 + margin ----

def _candidate(source: str = "geometry", *, hard: bool = True, anchor: int = ANCHOR_VERIFIED,
               score: float | None = 1.0, appearance: float = 0.0,
               candidate_id: str | None = None) -> Candidate:
    return Candidate(
        source=source,
        candidate_id=candidate_id or f"{source}:0",
        read=None,
        hard_ok=hard,
        failures=() if hard else ("sum_mismatch",),
        anchor=anchor,
        structural_score=score,
        appearance_score=appearance,
    )


def test_rank_key_orders_hard_then_anchor_then_structure() -> None:
    """排序优先级固定：硬约束 → 锚定 → 结构分（外观分只在结构分相同时 tie-break）。"""
    hard_fail = _candidate("model", hard=False, score=1.0)
    unverified = _candidate("model", anchor=ANCHOR_UNVERIFIED, score=1.0)
    low_structure = _candidate("model", score=0.4)
    winner = _candidate("geometry", score=0.9)
    ordered, truncated = rank_candidates(
        [hard_fail, unverified, low_structure, winner])
    assert truncated == ()
    assert [item.candidate_id for item in ordered] == [
        winner.candidate_id, low_structure.candidate_id,
        unverified.candidate_id, hard_fail.candidate_id,
    ]


def test_appearance_only_breaks_structural_ties() -> None:
    """外观/检测分只在结构分相同时 tie-break（削弱特征评比的落点）。"""
    plain = _candidate("model", score=0.8, appearance=0.0, candidate_id="model:0")
    pretty = _candidate("model", score=0.8, appearance=1.0, candidate_id="model:1")
    ordered, _ = rank_candidates([plain, pretty])
    assert [item.candidate_id for item in ordered] == ["model:1", "model:0"]


def test_rank_candidates_is_deterministic_and_truncates_top_k() -> None:
    candidates = [_candidate(candidate_id=f"m:source{cid}") for cid in range(MAX_CANDIDATES + 2)]
    first, evidence = rank_candidates(candidates)
    second, evidence_again = rank_candidates(list(reversed(candidates)))
    assert first == second == tuple(first)
    assert len(first) == MAX_CANDIDATES
    assert evidence == evidence_again == (
        f"truncated:{MAX_CANDIDATES + 2}>{MAX_CANDIDATES}",)


def test_high_appearance_but_structurally_wrong_candidate_is_not_selected() -> None:
    """外观/检测分再高也不能排在结构矛盾候选前面（削弱特征评比的落点）。"""
    pretty = _candidate("model", score=0.2, appearance=1.0)
    consistent = _candidate("geometry", score=1.0, appearance=0.0)
    ordered, _ = rank_candidates([pretty, consistent])
    assert ordered[0] is consistent


def test_margin_abstains_for_same_source_near_ties() -> None:
    """同源多候选结构分差低于 margin → abstain（不猜）；差够大 → 高分者胜。"""
    near_a = _candidate("geometry", score=0.95, candidate_id="geometry:0")
    near_b = _candidate("geometry", score=0.95 - STRUCT_MARGIN / 2, candidate_id="geometry:1")
    ties = select_candidates(1, [near_a, near_b])
    assert ties.decision == ABSTAINED
    assert ties.reason == AMBIGUOUS
    assert ties.margin is not None and ties.margin < STRUCT_MARGIN
    clear_a = _candidate("geometry", score=0.95, candidate_id="geometry:0")
    clear_b = _candidate("geometry", score=0.95 - STRUCT_MARGIN, candidate_id="geometry:1")
    winner = select_candidates(1, [clear_a, clear_b])
    assert winner.decision == ACCEPTED_GEOMETRY
    assert winner.structural_score == 0.95


def test_cross_source_tie_uses_geometry_prior() -> None:
    """跨源（几何/模型）结构分同分：沿用 P3a 几何主判，不因排序 id 变化。"""
    geometry = _read(30, *[_beat() for _ in range(4)])
    model = _read(30, _beat("half"), _beat("half"))
    parse = select_parse_ranked(30, geometry, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_GEOMETRY
    assert parse.beats == beats_of(geometry)
    assert "geometry_prior" in parse.evidence


def test_tie_broken_is_a_hard_veto() -> None:
    """tie 后半没有同弦同品源音 → 硬约束失败（不静默接受）。"""
    broken = _read(31, _beat("half"), _beat("half", tie=True))
    broken.beats[1].notes[0].fret = 7
    assert tie_violations(broken) == 1
    model = _read(31, _beat("half"), _beat("half"))
    parse = select_parse_ranked(31, broken, model, _EXPECTED, tab_blocks=None)
    assert parse.decision == ACCEPTED_MODEL
    source = _read(40, _beat("half"), _beat("half"))
    continuation = _read(41, _beat("half", tie=True), _beat("half"))
    assert tie_violations(continuation, previous=source, previous_known=True) == 0
    assert tie_violations(continuation, previous_known=False) == 1


def test_unanchored_head_is_a_hard_veto_but_tie_continuation_is_legal() -> None:
    """发声拍没有 TAB 数字锚定 → abstain/候选；tie 后半没有数字是合法写法。"""
    unanchored = _read(32, _beat("half"), _beat("half"))
    unanchored.beats[0].notes[0].digit = None
    assert unanchored_heads(unanchored) == 1
    parse = select_parse_ranked(32, unanchored, None, _EXPECTED, tab_blocks=None)
    assert parse.decision == ABSTAINED
    assert any("unanchored_head" in item for item in parse.evidence)
    legal = _read(33, _beat("half"), _beat("half", tie=True))
    legal.beats[1].notes[0].digit = None
    assert unanchored_heads(legal) == 0


def test_anchor_rank_prefers_verified_tab_attacks() -> None:
    assert anchor_rank(4) == ANCHOR_VERIFIED
    assert anchor_rank(None) == ANCHOR_UNVERIFIED
    assert anchor_rank(0) == ANCHOR_UNVERIFIED
    assert anchor_rank(4, failed=True) == ANCHOR_FAILED


def test_structure_score_uses_digit_fret_and_beam_tokens_only() -> None:
    """结构分只吃 TAB 数字↔弦品与 beam/flag token；无证据返回 None（不可比）。"""
    read = _read(34, _beat("eighth"), _beat("eighth"))
    read.beats[0].notes[0].fret = 9  # 数字 3 与品 9 不一致
    component, _ = digit_fret_component(notes_of(read))
    assert component == 0.5
    tokens = (("beam_layers:1", "flag_hooks:0"),
              ("beam_layers:2", "flag_hooks:0"))  # 第二拍八分却读成 2 层 → 矛盾
    score, evidence = structure_score(read, tokens=tokens)
    assert score is not None and score < 1.0
    assert any("beamLayers:" in item for item in evidence)
    no_tokens_score, no_tokens_evidence = structure_score(read)
    assert no_tokens_score is not None
    assert "beamLayers:no_tokens" in no_tokens_evidence
    rests = _read(35, _beat("whole", rest=True, notes=0))
    assert structure_score(rests)[0] is None


def test_evidence_token_beam_layers_drive_structural_score_down() -> None:
    """同一拍序列：beam token 与时值矛盾的候选结构分更低（结构评比而非外观评比）。"""
    read = _read(36, _beat("16th"), _beat("16th"))
    good = (("beam_layers:2",), ("beam_layers:2",))
    bad = (("beam_layers:1",), ("beam_layers:1",))
    good_score, _ = structure_score(read, tokens=good)
    bad_score, _ = structure_score(read, tokens=bad)
    assert good_score == 1.0
    assert bad_score is not None and bad_score < good_score


def test_riff_deviation_is_readonly_statistic() -> None:
    """重复 riff 一致性只做只读统计（W_RIFF=0，不参与结构分决策）。"""
    read = _read(37, _beat("quarter"), _beat("quarter"), _beat("quarter"), _beat("quarter"))
    same = (("quarter", 0, False, False),) * 4
    peers = [(same, 4), ((("half", 0, False, False),) * 2, 4), (same, 2)]
    different, evidence = riff_deviation(read, peers)
    assert different == 1
    assert evidence == ("riff:1/3",)
    assert riff_deviation(read, []) == (0, ())


# ---- task-27：beat x / evidence token 透传 + onset 间距软分量 ----

def test_onset_spacing_component_scores_consistent_and_jarring() -> None:
    """attack 间 (px/tick) 比值稳定 → 1.0；比值忽大忽小 → 降分并带 mismatch 码。"""
    read = _read(60, *[_beat("quarter") for _ in range(4)])
    beat_xs = (100.0, 150.0, 200.0, 250.0)   # 每拍 50px → 比值恒定
    onsets = (10.0, 60.0, 110.0, 160.0)      # 顺序 attack onset x（数量与 attack 一致）
    score, evidence = onset_spacing_component(read, beat_xs, onsets, 10.0)
    assert score == 1.0
    assert "onsetSpacing:3/3" in evidence
    assert ONSET_SPACING_MISMATCH not in evidence
    jarring = (100.0, 120.0, 250.0, 260.0)
    score, evidence = onset_spacing_component(read, jarring, onsets, 10.0)
    assert score is not None and score < 1.0
    assert ONSET_SPACING_MISMATCH in evidence


def test_onset_spacing_component_needs_all_side_evidence() -> None:
    read = _read(61, *[_beat("quarter") for _ in range(4)])
    assert onset_spacing_component(read, None, None, None) == (
        None, ("onsetSpacing:no_evidence",))
    assert onset_spacing_component(read, (1.0, 2.0), (1.0, 2.0, 3.0), 10.0) == (
        None, ("onsetSpacing:no_evidence",))
    # attack 拍数与 TAB 攻击 onset 数对不上 → 交给硬约束 tab_onset_mismatch，不重复计分
    assert onset_spacing_component(read, (1.0, 2.0, 3.0, 4.0), (1.0, 2.0), 10.0) == (
        None, ("onsetSpacing:no_evidence",))


def test_structure_score_includes_onset_spacing_component() -> None:
    read = _read(62, *[_beat("quarter") for _ in range(2)])
    full, _evidence = structure_score(read, onset_spacing=1.0)
    assert full == 1.0
    lowered, _evidence = structure_score(read, onset_spacing=0.0)
    assert lowered is not None and lowered < full
    expected = 1.0 / (1.0 + W_ONSET_SPACING)
    assert abs(lowered - expected) < 1e-3


def test_ranked_selection_uses_passed_beat_xs_and_tokens() -> None:
    """ReadContext 透传后：几何候选的 evidence 带 onsetSpacing/beamLayers 结构证据。"""
    from aiaomr.score.structure.structural_score import ReadContext

    read = _read(63, *[_beat("quarter") for _ in range(4)])
    context = ReadContext(
        beat_xs=(0.0, 50.0, 100.0, 150.0),
        tab_onsets_x=(1.0, 51.0, 101.0, 151.0),
        deg=10.0,
        tokens=(("beam_layers:0",), ("beam_layers:0",),
                ("beam_layers:0",), ("beam_layers:0",)),
    )
    parse = select_parse_ranked(63, read, None, _EXPECTED, tab_blocks=4,
                                geometry_context=context)
    assert parse.decision == ACCEPTED_GEOMETRY
    joined = " ".join(parse.evidence)
    assert "onsetSpacing:" in joined
    assert "beamLayers:" in joined
    assert parse.structural_score is not None


def test_build_reads_keeps_beat_xs_and_tokens_side_evidence() -> None:
    """geometry_measures.build_reads 的旁路证据：逐拍 x/token，不写 kernel/IR。"""
    from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask
    from aiaomr.score.geometry_measures import build_reads
    from aiaomr.score.locate.tab.glyphs import BlockValue
    from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

    task = MeasureTask(
        system=1,
        measures=[MeasureBox(index=1, printed=None, x0=0.0, x1=599.0, width=599.0)],
        crop=Crop(path="x.png", box=[0.0, 0.0, 600.0, 300.0], kind="system", px=600,
                  deg=36.0, has_clef=True),
        hints={}, callId="01s01p01")
    rhythm = {1: MeasureRhythm(
        measure=1,
        beats=(RhythmBeat(x=100.0, duration="quarter", dots=0, rest=False, tie=False,
                          evidence=("head_filled", "beam_layers:0")),
               RhythmBeat(x=250.0, duration="quarter", dots=0, rest=False, tie=False,
                          evidence=("head_filled", "beam_layers:0"))),
        status="ok", abstain=None, sumMatches=True, sumReason="complete")}
    blocks = {1: [{"string": 1, "tied": False, "glyphs": 1, "x": 100.0},
                  {"string": 1, "tied": False, "glyphs": 1, "x": 250.0}]}
    labels = {1: [BlockValue(labels=("3",), value=3, mute=False, score=0.9, margin=0.2),
                  BlockValue(labels=("5",), value=5, mute=False, score=0.9, margin=0.2)]}

    result = build_reads(rhythm, blocks, labels, [task], [28, 33, 38, 43], {})

    assert result.beat_xs[1] == (100.0, 250.0)
    assert result.tokens[1][0] == ("head_filled", "beam_layers:0")
    assert len(result.reads[0].beats) == 2
