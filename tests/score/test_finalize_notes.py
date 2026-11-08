"""音符最终化：去重 → unreadable 隔离 → 全曲 tie 链接 → tie 双向校验（计划 T2）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import Beat, MeasureRead, MultiRestSection, Skeleton
from aiaomr.kernel.ir import (
    Digit,
    Evidence,
    KeySignature,
    Note,
    SkeletonProvenance,
    Tempo,
    TimeSignature,
)
from aiaomr.score.finalize_notes import FinalizeReport, finalize_notes, link_ties
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.tab.read import TabFacts, apply_machine_values

TUNING = [28, 33, 38, 43]
EVIDENCE = Evidence(system=1, crop=[0, 0, 100, 100], call="c1")


def _note(
    string: int = 2,
    fret: int = 6,
    tie: bool = False,
    tie_fp: bool = False,
    digit: str | None = None,
    pitch: int | None = 40,
) -> Note:
    return Note(
        string=string, fret=fret, pitch=pitch, tie=tie, tieFromPrevious=tie_fp,
        digit=None if digit is None else Digit(value=digit, glyphs=1, bound=True),
        techniques=[],
    )


def _beat(notes: list[Note], duration: str = "quarter", rest: bool = False) -> Beat:
    return Beat(duration=duration, dots=0, rest=rest, notes=list(notes), prov="read",
                evidence=EVIDENCE)


def _read(index: int, *beats: Beat, multi_rest: int = 1) -> MeasureRead:
    return MeasureRead(index=index, beats=list(beats), multiRest=multi_rest)


def _skeleton(multi_rest=()) -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=4, beatType=4)],
        keySignatures=[KeySignature(measure=1, key="CMajor")],
        tempos=[Tempo(measure=1, bpm=96)],
        tuning=TUNING, stringCount=4, title="测试曲", artist="",
        provenance=SkeletonProvenance(
            timeSignatures="read", tuning="read", keySignatures="read",
            tempos="read", title="read", artist="empty"),
        multiRest=list(multi_rest),
    )


def _value(value: int) -> BlockValue:
    return BlockValue(labels=(str(value),), value=value, mute=False, score=0.99, margin=0.1)


def _block(string: int = 2) -> dict:
    return {"string": string, "tied": False, "glyphs": 1}


def _tab(blocks: dict[int, list[dict]], labels: dict[int, list[BlockValue | None]]) -> TabFacts:
    return TabFacts(
        blocks_by_measure=blocks, labels_by_measure=labels, facts=[], counts=[],
        samples=[], classes={}, removed=0, abstained_blocks=0,
        machine_labels_by_measure=labels,
    )


def _cross_measure_reads() -> list[MeasureRead]:
    return [
        _read(1, _beat([_note(fret=6, digit="6", pitch=TUNING[1] + 6)])),
        _read(2, _beat([_note(fret=6, tie_fp=True, pitch=TUNING[1] + 6)]),
              _beat([_note(string=1, fret=3, digit="3", pitch=TUNING[0] + 3)])),
    ]


def _cross_measure_tab() -> TabFacts:
    return _tab({1: [_block()], 2: [_block(string=1)]},
                {1: [_value(6)], 2: [_value(3)]})


def test_link_ties_marks_source_when_target_matches() -> None:
    reads = [_read(1, _beat([_note(fret=6)])),
             _read(2, _beat([_note(fret=6, tie_fp=True)]))]

    link_ties(reads)

    assert reads[0].beats[0].notes[0].tie is True
    assert reads[1].beats[0].notes[0].tieFromPrevious is True


def test_link_ties_leaves_unmatched_target_for_finalize() -> None:
    reads = [_read(1, _beat([_note(fret=3)])),
             _read(2, _beat([_note(fret=5, tie_fp=True)]))]

    link_ties(reads)

    assert reads[0].beats[0].notes[0].tie is False
    assert reads[1].beats[0].notes[0].tieFromPrevious is True


def test_finalize_links_cross_measure_tie() -> None:
    reads = [_read(1, _beat([_note(fret=6)])),
             _read(2, _beat([_note(fret=6, tie_fp=True)]))]

    finalized, report = finalize_notes(reads, _skeleton())

    assert finalized[0].beats[0].notes[0].tie is True
    assert finalized[1].beats[0].notes[0].tieFromPrevious is True
    assert report.tieBroken == ()


def test_machine_values_keep_tie_flag_for_finalize() -> None:
    """apply_machine_values 只改值、不再自己断 tie（断 tie 与重链统一交给 finalize）。"""
    reads = _cross_measure_reads()

    rewritten = apply_machine_values(reads, _cross_measure_tab(), TUNING)

    assert rewritten[1].beats[0].notes[0].tieFromPrevious is True


def test_cross_measure_tie_broken_by_machine_values_is_restored() -> None:
    """最小复现：链接后两端成立；机器值改写过的小节曾把目标端断掉，最终化必须重链。"""
    reads, _ = finalize_notes(_cross_measure_reads(), _skeleton())
    assert reads[0].beats[0].notes[0].tie is True
    assert reads[1].beats[0].notes[0].tieFromPrevious is True

    rewritten = apply_machine_values(reads, _cross_measure_tab(), TUNING)

    finalized, report = finalize_notes(rewritten, _skeleton())
    assert finalized[1].beats[0].notes[0].tieFromPrevious is True
    assert finalized[0].beats[0].notes[0].tie is True
    assert report.tieBroken == ()


def test_finalize_breaks_mismatched_tie_on_both_ends() -> None:
    reads = [_read(1, _beat([_note(fret=3)])),
             _read(2, _beat([_note(fret=5, tie_fp=True)]))]

    finalized, report = finalize_notes(reads, _skeleton())

    assert finalized[0].beats[0].notes[0].tie is False
    assert finalized[1].beats[0].notes[0].tieFromPrevious is False
    assert len(report.tieBroken) == 1
    assert report.tieBroken[0]["reason"] == "mismatch"
    assert report.tieBroken[0]["measure"] == 2


def test_finalize_clears_tie_source_without_destination() -> None:
    reads = [_read(1, _beat([_note(fret=6, tie=True)]))]

    finalized, report = finalize_notes(reads, _skeleton())

    assert finalized[0].beats[0].notes[0].tie is False
    assert len(report.tieBroken) == 1
    assert report.tieBroken[0]["reason"] == "no_destination"


def test_finalize_links_tie_chain_across_three_measures() -> None:
    reads = [
        _read(1, _beat([_note(fret=6)])),
        _read(2, _beat([_note(fret=6, tie_fp=True)])),
        _read(3, _beat([_note(fret=6, tie_fp=True)])),
    ]

    finalized, report = finalize_notes(reads, _skeleton())

    first, second, third = (read.beats[0].notes[0] for read in finalized)
    assert first.tie is True
    assert second.tie is True and second.tieFromPrevious is True
    assert third.tieFromPrevious is True
    assert report.tieBroken == ()


def test_finalize_dedupes_same_beat_same_string_and_counts() -> None:
    reads = [_read(1, _beat([
        _note(string=2, fret=3, pitch=33),
        _note(string=2, fret=5, pitch=35),
        _note(string=1, fret=2, pitch=30),
    ]))]

    finalized, report = finalize_notes(reads, _skeleton())

    notes = finalized[0].beats[0].notes
    assert [note.string for note in notes] == [2, 1]
    assert report.duplicates == 1


def test_finalize_quarantines_failed_geometry_gap() -> None:
    gap = _read(2, _beat([]))
    good = _read(3, _beat([_note(fret=3)]))

    finalized, _report = finalize_notes([gap, good], _skeleton(), unreadable={2, 3})

    assert finalized[0].unreadable is True and finalized[0].beats == []
    assert finalized[1].beats == good.beats


def test_finalize_passes_through_opaque_reads() -> None:
    empty = _read(5)
    unreadable = MeasureRead(index=6, beats=[], unreadable=True)
    multi_rest = _read(7, multi_rest=3)
    skeleton = _skeleton([MultiRestSection(page=1, system=1, measure=7, count=3)])

    finalized, report = finalize_notes([empty, unreadable, multi_rest], skeleton)

    assert finalized == [empty, unreadable, multi_rest]
    assert report == FinalizeReport()


def test_finalize_is_pure() -> None:
    reads = [_read(1, _beat([_note(fret=6)])),
             _read(2, _beat([_note(fret=6, tie_fp=True)]), _beat([_note(fret=5, digit="5")]))]
    before = [read.model_copy(deep=True) for read in reads]

    finalized, _report = finalize_notes(reads, _skeleton())

    assert reads == before
    assert finalized is not reads


def test_report_as_dict_is_json_ready() -> None:
    reads = [_read(1, _beat([_note(fret=6, tie=True)]))]

    _finalized, report = finalize_notes(reads, _skeleton())

    assert report.as_dict() == {
        "duplicates": 0,
        "tieBroken": [{"measure": 1, "string": 2, "fret": 6, "reason": "no_destination"}],
    }
