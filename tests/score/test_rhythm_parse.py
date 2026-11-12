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
    DECISIONS,
    NO_VALID_CANDIDATE,
    VIOLATIONS,
    ParsedBeat,
    beats_of,
    select_parse,
    ticks_of,
    validate_candidate,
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
        "tab_onset_mismatch",
    }) == VIOLATIONS
