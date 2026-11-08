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
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat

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


# --- 报告形状 ---------------------------------------------------------------

def test_report_is_json_serializable() -> None:
    _, report = apply_corrections([read()], [correction()], skeleton=skeleton())
    payload = json.loads(json.dumps(report.as_dict(), ensure_ascii=False))
    assert set(payload) == {"adopted", "applied", "rejected"}
