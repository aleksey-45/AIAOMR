"""纠错采纳层（L3，计划 T6）：机器事实表构造 + 机器不变量采纳/拒绝（纯函数）。"""

from __future__ import annotations

import json
from types import SimpleNamespace

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note, TimeSignature
from aiaomr.measure.correction import Correction
from aiaomr.score.integrate import apply_corrections, build_correction_facts
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.staff.rhythm_types import MeasureRhythm, RhythmBeat
from aiaomr.score.tab.apply import apply_machine_values
from aiaomr.score.tab.facts import TabFacts
from tests.fixtures.ir import (
    beat as make_beat,
)
from tests.fixtures.ir import (
    note as make_note,
)
from tests.fixtures.ir import (
    read_of,
)
from tests.fixtures.ir import (
    skeleton as make_skeleton,
)

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c01s01p01")


def skeleton() -> Skeleton:
    return make_skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                         tuning=(28, 33, 38, 43), title="t", artist="",
                         time_provenance="read", tuning_provenance="read",
                         key_provenance="read", tempo_provenance="read")


def beat(duration: str = "quarter", rest: bool = False, note: Note | None = None) -> Beat:
    return make_beat(duration, rest=rest, notes=[] if note is None else [note],
                     evidence=EVIDENCE)


def note(string: int = 2, fret: int = 9, **overrides) -> Note:
    return make_note(string=string, fret=fret, **{"pitch": 28, "digit": None, **overrides})


def read(index: int = 1, beats: list[Beat] | None = None) -> MeasureRead:
    return read_of(index, *(beats if beats is not None else [
        beat(note=note()), beat(note=note(fret=7)),
    ]))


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
    assert measure["expectedTicks"] == 32
    assert measure["beats"][0]["duration"] == "half"
    assert measure["tabBlocks"][0]["label"] == "9"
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

    assert report.rejected[0]["reason"] == "tick_sum_mismatch"
    assert merged[0].beats[0].duration == "quarter"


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

# --- R2：tieFromPrevious 需要机器证据 + 紧邻源 --------------------------------

# --- R3：string/fret 越界 ---------------------------------------------------

# --- R2 残留：tie 证据按 onset、对原始读计算 ---------------------------------

# --- I2：mute 字段与机器 overlay 覆盖顺序 ------------------------------------

def _tab_facts(blocks: list[dict], labels: list) -> TabFacts:
    return TabFacts(
        blocks_by_measure={1: blocks}, labels_by_measure={1: labels},
        facts=[], counts=[], samples=[], classes={}, removed=0, abstained_blocks=0,
        machine_labels_by_measure={1: labels},
    )


def _digit_label(value: int) -> BlockValue:
    return BlockValue(labels=(str(value),), value=value, mute=False, score=0.9, margin=0.1)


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

