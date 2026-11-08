"""纠错采纳层（L3，计划 T6）：机器事实表构造 + 机器不变量采纳/拒绝（纯函数）。"""

from __future__ import annotations

import json
from types import SimpleNamespace

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import (
    Beat,
    Digit,
    Evidence,
    Note,
    SkeletonProvenance,
    TimeSignature,
)
from aiaomr.measure.correction import Correction
from aiaomr.score.integrate import apply_corrections, build_correction_facts
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from aiaomr.score.tab.apply import apply_machine_values
from aiaomr.score.tab.facts import TabFacts

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c01s01p01")


def skeleton() -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=4, beatType=4)],
        keySignatures=[], tempos=[], tuning=[28, 33, 38, 43], stringCount=4,
        title="t", artist="",
        provenance=SkeletonProvenance(
            timeSignatures="read", tuning="read", keySignatures="read",
            tempos="read", title="filename", artist="empty",
        ),
    )


def beat(duration: str = "quarter", rest: bool = False, note: Note | None = None) -> Beat:
    return Beat(duration=duration, dots=0, rest=rest,
                notes=[] if note is None else [note], evidence=EVIDENCE)


def note(string: int = 2, fret: int = 9, **overrides) -> Note:
    data = {"string": string, "fret": fret, "pitch": 28 + 0, "digit": None}
    data.update(overrides)
    return Note(**data)


def read(index: int = 1, beats: list[Beat] | None = None) -> MeasureRead:
    return MeasureRead(index=index, beats=beats if beats is not None else [
        beat(note=note()), beat(note=note(fret=7)),
    ])


def rhythm(measure: int, values: list[tuple[str, int, bool]]) -> MeasureRhythm:
    beats = tuple(
        RhythmBeat(x=100.0 * (position + 1), duration=duration, dots=dots, rest=rest,
                   evidence=(), tie=False)
        for position, (duration, dots, rest) in enumerate(values)
    )
    return MeasureRhythm(measure=measure, beats=beats, status="ok", abstain=None,
                         sumMatches=True, sumReason="complete")


def correction(**overrides) -> Correction:
    data = {"measure": 1, "beat": 1, "field": "duration", "value": "half", "reason": "r"}
    data.update(overrides)
    return Correction(**data)


def tab(blocks: list[dict] | None = None, labels: list | None = None) -> SimpleNamespace:
    return SimpleNamespace(
        blocks_by_measure={1: blocks if blocks is not None else [
            {"string": 2, "tied": False}, {"string": 2, "tied": False},
        ]},
        machine_labels_by_measure={1: labels if labels is not None else [
            SimpleNamespace(labels=["9"], value=9, mute=False, score=0.9, margin=0.1),
            SimpleNamespace(labels=["7"], value=7, mute=False, score=0.88, margin=0.2),
        ]},
        labels_by_measure={},
        suspects=[],
    )


# --- 机器事实表 -------------------------------------------------------------

def test_build_facts_has_global_and_measure_evidence() -> None:
    facts = build_correction_facts(
        [read()], skeleton(), {1: rhythm(1, [("half", 0, False), ("half", 0, False)])},
        tab(), [], [1],
    )
    measure = facts["measures"][0]
    assert facts["global"]["stringCount"] == 4
    assert facts["global"]["tuning"] == [28, 33, 38, 43]
    assert measure["measure"] == 1
    assert measure["expectedTicks"] == 32
    assert measure["beats"][0]["duration"] == "half"
    assert measure["tabBlocks"][0]["label"] == "9"
    assert measure["tabBlocks"][0]["score"] == 0.9
    assert measure["alarms"] == []


def test_build_facts_never_contains_first_read_notes() -> None:
    facts = build_correction_facts(
        [read()], skeleton(), {1: rhythm(1, [("half", 0, False), ("half", 0, False)])},
        tab(), [], [1],
    )
    text = json.dumps(facts, ensure_ascii=False)
    assert '"notes"' not in text
    assert "digit" not in text
    assert "pitchClaim" not in text


def test_build_facts_records_alarm_claim_and_expected() -> None:
    alarms = [SimpleNamespace(rule="A1", measure=1, claimed=16, expected=32, evidence={})]
    facts = build_correction_facts(
        [read()], skeleton(), None, None, alarms, [1],
    )
    entry = facts["measures"][0]
    assert entry["beats"] == []
    assert entry["alarms"] == [{"rule": "A1", "claimed": 16, "expected": 32}]


def test_build_facts_is_deterministic() -> None:
    kwargs = dict(reads=[read()], skeleton=skeleton(),
                  geometry={1: rhythm(1, [("half", 0, False), ("half", 0, False)])},
                  tab=tab(), alarms=[], measures=[1])
    assert build_correction_facts(**kwargs) == build_correction_facts(**kwargs)


# --- 采纳：tick 和不变量 ----------------------------------------------------

def test_accepts_group_of_duration_corrections_that_fix_tick_sum() -> None:
    reads = [read()]
    corrections = [
        correction(beat=1, value="half"),
        correction(beat=2, field="duration", value="half"),
    ]

    merged, report = apply_corrections(reads, corrections, skeleton=skeleton())

    assert report.adopted == (1,)
    assert merged[0].beats[0].duration == "half"
    assert merged[0].beats[1].duration == "half"
    assert reads[0].beats[0].duration == "quarter"  # 入参不被修改


def test_rejects_group_still_mismatching_tick_sum() -> None:
    reads = [read()]

    merged, report = apply_corrections(reads, [correction(beat=1, value="half")],
                                       skeleton=skeleton())

    assert report.adopted == ()
    assert report.rejected[0]["reason"] == "tick_sum_mismatch"
    assert merged[0].beats[0].duration == "quarter"


def test_rejects_bad_measure_and_bad_beat() -> None:
    reads = [read()]
    _, report = apply_corrections(
        reads, [correction(measure=99), correction(beat=9)], skeleton=skeleton())
    reasons = {entry["reason"] for entry in report.rejected}
    assert "unknown_measure" in reasons
    assert "invalid_beat" in reasons


# --- 采纳：TAB 同弦同品 -----------------------------------------------------

def test_accepts_string_correction_when_pairs_match_blocks() -> None:
    reads = [read(beats=[beat(note=note(string=1)), beat(note=note(string=2))])]
    _, report = apply_corrections(
        reads, [correction(field="string", value=2), correction(beat=2, field="string", value=2)],
        skeleton=skeleton(), tab_blocks=tab().blocks_by_measure)
    assert report.adopted == (1,)


def test_rejects_string_correction_that_breaks_block_pairing() -> None:
    blocks = {1: [{"string": 2, "tied": False}, {"string": 2, "tied": False}]}
    reads = [read(beats=[beat(note=note(string=1)), beat(note=note(string=1))])]
    _, report = apply_corrections(
        reads, [correction(field="string", value=1), correction(beat=2, field="string", value=1)],
        skeleton=skeleton(), tab_blocks=blocks)
    reasons = {entry["reason"] for entry in report.rejected}
    assert "pair_mismatch" in reasons


def test_rejects_string_correction_on_chord_beat() -> None:
    chord = Beat(duration="quarter", dots=0, rest=False,
                 notes=[note(string=1), note(string=2)], evidence=EVIDENCE)
    reads = [read(beats=[chord, beat(note=note())])]
    _, report = apply_corrections(
        reads, [correction(field="string", value=2)], skeleton=skeleton())
    assert "chord_ambiguous" in {entry["reason"] for entry in report.rejected}


# --- 采纳：tie 配对 ---------------------------------------------------------

def test_accepts_tie_correction_with_matching_source() -> None:
    first = read(1, [beat(note=note(fret=9)), beat(note=note(fret=9))])
    second = read(2, [beat(note=note(fret=9)), beat(note=note(fret=9))])
    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(),
    )
    assert report.adopted == (2,)


def test_rejects_tie_correction_without_source() -> None:
    reads = [read(1, [beat(note=note(fret=9)), beat(note=note(fret=9))])]
    _, report = apply_corrections(
        reads, [correction(field="tieFromPrevious", value=True)], skeleton=skeleton())
    assert "tie_no_adjacent_source" in {entry["reason"] for entry in report.rejected}


# --- R1：rest 与音符共存 ----------------------------------------------------

def test_rejects_rest_true_on_beat_with_notes() -> None:
    reads = [read(1, [beat(note=note()), beat(note=note())])]

    _, report = apply_corrections(
        reads, [correction(field="rest", value=True)], skeleton=skeleton())

    assert "rest_with_notes" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


def test_rejects_rest_false_on_empty_beat() -> None:
    silent = beat(duration="quarter", rest=True)
    reads = [read(1, [silent, beat(note=note())])]

    _, report = apply_corrections(
        reads, [correction(field="rest", value=False)], skeleton=skeleton())

    assert "rest_without_notes" in {entry["reason"] for entry in report.rejected}


def test_defensive_rest_note_validation_rejects_whole_group() -> None:
    # 原读里就存在 rest=True 又带音符的坏拍：任何整组修正在采纳前都要拒绝。
    invalid = beat(duration="half", rest=True, note=note())
    reads = [read(1, [invalid, beat(note=note())])]
    corrections = [
        correction(beat=1, field="duration", value="half"),
        correction(beat=2, field="duration", value="half"),
    ]

    _, report = apply_corrections(reads, corrections, skeleton=skeleton())

    assert "rest_with_notes" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


# --- R2：tieFromPrevious 需要机器证据 + 紧邻源 --------------------------------

def test_accepts_tie_with_adjacent_source_and_tied_block() -> None:
    blocks = {2: [{"string": 2, "tied": True}]}
    first = read(1, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])
    second = read(2, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])

    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(), tab_blocks=blocks,
    )

    assert report.adopted == (2,)


def test_rejects_tie_without_tied_block_evidence() -> None:
    blocks = {2: [{"string": 2, "tied": False}]}
    first = read(1, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])
    second = read(2, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])

    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(), tab_blocks=blocks,
    )

    assert "tie_no_evidence" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


def test_rejects_tie_when_source_is_not_adjacent() -> None:
    blocks = {2: [{"string": 2, "tied": True}]}
    first = read(1, [
        beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True))),
        beat(note=note(fret=7, digit=Digit(value="7", glyphs=1, bound=True))),
    ])
    second = read(2, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])

    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(), tab_blocks=blocks,
    )

    assert "tie_no_adjacent_source" in {entry["reason"] for entry in report.rejected}


def test_accepts_a4b_tie_solution_for_unbound_head() -> None:
    first = read(1, [beat(note=note(fret=9))])
    second = read(2, [beat(note=note(fret=9))])  # digit=None = A4b 的无数字音

    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(),
    )

    assert report.adopted == (2,)


def test_rejects_tie_clear_on_existing_tie() -> None:
    reads = [read(1, [beat(note=note(tieFromPrevious=True))])]

    _, report = apply_corrections(
        reads, [correction(field="tieFromPrevious", value=False)], skeleton=skeleton())

    assert "tie_clear_unsupported" in {entry["reason"] for entry in report.rejected}


def test_accepts_tie_clear_noop_when_not_tied() -> None:
    reads = [read(1, [beat(note=note(tieFromPrevious=False))])]

    _, report = apply_corrections(
        reads, [correction(field="tieFromPrevious", value=False)], skeleton=skeleton())

    assert report.adopted == (1,)


# --- R3：string/fret 越界 ---------------------------------------------------

def test_rejects_string_out_of_range() -> None:
    reads = [read(1, [beat(note=note()), beat(note=note())])]

    _, report = apply_corrections(
        reads, [correction(field="string", value=9)], skeleton=skeleton())

    assert "string_out_of_range" in {entry["reason"] for entry in report.rejected}


def test_rejects_fret_out_of_range() -> None:
    reads = [read(1, [beat(note=note()), beat(note=note())])]

    _, report = apply_corrections(
        reads, [correction(field="fret", value=99)], skeleton=skeleton())

    assert "fret_out_of_range" in {entry["reason"] for entry in report.rejected}


# --- R2 残留：tie 证据按 onset、对原始读计算 ---------------------------------

def test_rejects_tied_evidence_from_another_beat() -> None:
    """同小节别的拍的 tied 块不能给本拍带数字音加 tie（证据要精确到该音配对块）。"""
    blocks = {2: [{"string": 2, "tied": True}, {"string": 2, "tied": False}]}
    digit = Digit(value="9", glyphs=1, bound=True)
    first = read(1, [beat(note=note(fret=9, digit=digit))])
    second = read(2, [
        beat(note=note(fret=9, digit=digit)),
        beat(note=note(fret=9, digit=digit)),
    ])

    _, report = apply_corrections(
        [first, second],
        [correction(measure=2, beat=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(), tab_blocks=blocks,
    )

    assert "tie_no_evidence" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


def test_rejects_tie_source_that_only_exists_after_group_edit() -> None:
    """本组先改前一拍 fret 再给目标加 tie：相邻源必须对原始读，副本不能自证。"""
    blocks = {2: [{"string": 2, "tied": False}, {"string": 2, "tied": False}]}
    digit7 = Digit(value="7", glyphs=1, bound=True)
    first = read(1, [beat(note=note(fret=7, digit=digit7))])
    second = read(2, [
        beat(note=note(fret=7, digit=digit7)),
        beat(note=note(fret=9)),  # digit=None，A4b 合法解本可作证据
    ])
    corrections = [
        correction(measure=2, beat=1, field="fret", value=9),
        correction(measure=2, beat=2, field="tieFromPrevious", value=True),
    ]

    _, report = apply_corrections(
        [first, second], corrections, skeleton=skeleton(), tab_blocks=blocks)

    assert "tie_no_adjacent_source" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


def test_accepts_tie_from_previous_beat_in_same_measure() -> None:
    """同小节上一拍同弦同品 + 该音配对块 tied=True：正例。"""
    blocks = {2: [{"string": 2, "tied": False}, {"string": 2, "tied": True}]}
    digit = Digit(value="9", glyphs=1, bound=True)
    reads = [read(2, [
        beat(note=note(fret=9, digit=digit)),
        beat(note=note(fret=9, digit=digit)),
    ])]

    _, report = apply_corrections(
        reads, [correction(measure=2, beat=2, field="tieFromPrevious", value=True)],
        skeleton=skeleton(), tab_blocks=blocks,
    )

    assert report.adopted == (2,)


def test_accepts_string_and_fret_at_upper_boundary() -> None:
    """string=stringCount、fret=fretCount 是合法边界（R3 不该误拒）。"""
    blocks_string = {1: [{"string": 4, "tied": False}]}
    _, string_report = apply_corrections(
        [read(1, [beat(note=note(string=2))])],
        [correction(field="string", value=4)],
        skeleton=skeleton(), tab_blocks=blocks_string,
    )
    blocks_fret = {1: [{"string": 2, "tied": False}]}
    _, fret_report = apply_corrections(
        [read(1, [beat(note=note(fret=9))])],
        [correction(field="fret", value=24)],
        skeleton=skeleton(), tab_blocks=blocks_fret,
    )

    assert string_report.adopted == (1,)
    assert fret_report.adopted == (1,)


def test_redundant_tie_false_is_recorded_as_applied_noop() -> None:
    """清除只允许 no-op：原本 False 再置 False 按现状记录为采纳且无变化。"""
    reads = [read(1, [beat(note=note(tieFromPrevious=False))])]

    merged, report = apply_corrections(
        reads, [correction(field="tieFromPrevious", value=False)], skeleton=skeleton())

    assert report.adopted == (1,)
    assert report.applied[0]["field"] == "tieFromPrevious"
    assert report.applied[0]["value"] is False
    assert merged[0].beats[0].notes[0].tieFromPrevious is False


def test_rejects_cross_measure_source_created_by_earlier_group() -> None:
    """同批先改 m2 末拍 fret、再给 m3 首拍加 tie 不能自证（跨小节相邻源对原始读）。"""
    blocks = {2: [{"string": 2, "tied": False}]}
    measure2 = read(2, [beat(note=note(fret=7, digit=Digit(value="7", glyphs=1, bound=True)))])
    measure3 = read(3, [beat(note=note(fret=9))])  # digit=None，A4b 合法解本可作证据
    corrections = [
        correction(measure=2, beat=1, field="fret", value=9),
        correction(measure=3, beat=1, field="tieFromPrevious", value=True),
    ]

    _, report = apply_corrections(
        [measure2, measure3], corrections, skeleton=skeleton(), tab_blocks=blocks)

    assert "tie_no_adjacent_source" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == (2,)  # m2 的 fret 修正本身合法，只有 m3 的 tie 被拒


def test_accepts_tie_from_previous_measure_when_original_adjacent() -> None:
    """原始读里 m2 末拍与 m3 首拍同弦同品 + m3 是无数字音（A4b）：跨小节正例仍采纳。"""
    measure2 = read(2, [beat(note=note(fret=9, digit=Digit(value="9", glyphs=1, bound=True)))])
    measure3 = read(3, [beat(note=note(fret=9))])

    _, report = apply_corrections(
        [measure2, measure3],
        [correction(measure=3, beat=1, field="tieFromPrevious", value=True)],
        skeleton=skeleton(),
    )

    assert report.adopted == (3,)


# --- I2：mute 字段与机器 overlay 覆盖顺序 ------------------------------------

def _tab_facts(blocks: list[dict], labels: list) -> TabFacts:
    return TabFacts(
        blocks_by_measure={1: blocks}, labels_by_measure={1: labels},
        facts=[], counts=[], samples=[], classes={}, removed=0, abstained_blocks=0,
        machine_labels_by_measure={1: labels},
    )


def _digit_label(value: int) -> BlockValue:
    return BlockValue(labels=(str(value),), value=value, mute=False, score=0.9, margin=0.1)


def _mute_label() -> BlockValue:
    return BlockValue(labels=("X",), value=None, mute=True, score=0.9, margin=0.1)


def test_mute_requires_paired_block_evidence() -> None:
    blocks = {1: [{"string": 2, "tied": False, "glyphs": 1}]}
    reads = [read(1, [beat(note=note(string=2))])]

    _, report = apply_corrections(
        reads, [correction(field="mute", value=True)], skeleton=skeleton(),
        tab_blocks=blocks)

    assert "mute_no_evidence" in {entry["reason"] for entry in report.rejected}
    assert report.adopted == ()


def test_mute_adopted_with_machine_x_label_evidence() -> None:
    blocks = {1: [{"string": 2, "tied": False, "glyphs": 1, "mute": True, "label": "X"}]}
    reads = [read(1, [beat(note=note(string=2))])]

    merged, report = apply_corrections(
        reads, [correction(field="mute", value=True)], skeleton=skeleton(),
        tab_blocks=blocks)

    assert report.adopted == (1,)
    note_after = merged[0].beats[0].notes[0]
    assert note_after.fret == 0 and note_after.pitch is None
    assert "dead_note" in note_after.techniques


def test_mute_clear_only_noop_on_already_muted_note() -> None:
    muted = note(string=2, fret=0, pitch=None,
                 techniques=["dead_note"], digit=Digit(value="X", glyphs=1, bound=True))
    reads = [read(1, [beat(note=muted)])]
    _, noop = apply_corrections(
        reads, [correction(field="mute", value=False)], skeleton=skeleton())
    assert noop.adopted == (1,)

    plain = [read(1, [beat(note=note(string=2))])]
    _, rejected = apply_corrections(
        plain, [correction(field="mute", value=False)], skeleton=skeleton())
    assert "mute_clear_unsupported" in {entry["reason"] for entry in rejected.rejected}


def test_non_abstain_block_fret_correction_keeps_machine_value_in_ir() -> None:
    """非弃权机器块：correction 的 fret 采纳只进报告/报警，IR 保持机器值（TAB 定音）。"""
    blocks = [{"string": 2, "tied": False, "glyphs": 1}]
    labels = [_digit_label(9)]
    reads = [read(1, [beat(note=note(string=2, fret=3,
                                     digit=Digit(value="3", glyphs=1, bound=True)))])]
    merged, report = apply_corrections(
        reads, [correction(field="fret", value=8)], skeleton=skeleton(),
        tab_blocks={1: blocks})
    assert report.adopted == (1,)

    final = apply_machine_values(merged, _tab_facts(blocks, labels), skeleton().tuning)

    assert final[0].beats[0].notes[0].fret == 9  # 机器值优先
    assert final[0].beats[0].notes[0].pitch == skeleton().tuning[1] + 9


def test_abstain_block_fret_correction_survives_machine_overlay() -> None:
    """机器弃权块：apply_machine_values 不动该音，correction 的 fret 进入 IR。"""
    blocks = [{"string": 2, "tied": False, "glyphs": 1}]
    labels: list = [None]
    reads = [read(1, [beat(note=note(string=2, fret=3,
                                     digit=Digit(value="3", glyphs=1, bound=True)))])]
    merged, report = apply_corrections(
        reads, [correction(field="fret", value=8)], skeleton=skeleton(),
        tab_blocks={1: blocks})
    assert report.adopted == (1,)

    final = apply_machine_values(merged, _tab_facts(blocks, labels), skeleton().tuning)

    assert final[0].beats[0].notes[0].fret == 8


# --- 报告形状 ---------------------------------------------------------------

def test_report_is_json_serializable() -> None:
    _, report = apply_corrections([read()], [correction()], skeleton=skeleton())
    payload = json.loads(json.dumps(report.as_dict(), ensure_ascii=False))
    assert set(payload) == {"adopted", "applied", "rejected"}
