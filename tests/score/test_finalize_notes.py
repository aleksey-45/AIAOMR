"""音符最终化：去重 → unreadable 隔离 → 全曲 tie 链接 → tie 双向校验（计划 T2）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import Beat, MeasureRead, Skeleton
from aiaomr.kernel.ir import Evidence, KeySignature, Note, Tempo, TimeSignature
from aiaomr.score.finalize_notes import finalize_notes
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.tab.read import TabFacts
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
    return make_note(string=string, fret=fret, tie=tie, tie_from_previous=tie_fp,
                     digit=digit, pitch=pitch)


def _beat(notes: list[Note], duration: str = "quarter", rest: bool = False) -> Beat:
    return make_beat(duration, notes=notes, rest=rest, evidence=EVIDENCE)


def _read(index: int, *beats: Beat, multi_rest: int = 1) -> MeasureRead:
    return read_of(index, *beats, multiRest=multi_rest)


def _skeleton(multi_rest=()) -> Skeleton:
    return make_skeleton(
        TimeSignature(measure=1, beats=4, beatType=4),
        key_signatures=(KeySignature(measure=1, key="CMajor"),),
        tempos=(Tempo(measure=1, bpm=96),),
        tuning=TUNING, title="测试曲", artist="",
        time_provenance="read", tuning_provenance="read",
        key_provenance="read", tempo_provenance="read",
        title_provenance="read", multi_rest=multi_rest,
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


def test_finalize_links_cross_measure_tie() -> None:
    reads = [_read(1, _beat([_note(fret=6)])),
             _read(2, _beat([_note(fret=6, tie_fp=True)]))]

    finalized, report = finalize_notes(reads, _skeleton())

    assert finalized[0].beats[0].notes[0].tie is True
    assert finalized[1].beats[0].notes[0].tieFromPrevious is True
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


def test_finalize_quarantines_failed_geometry_gap() -> None:
    gap = _read(2, _beat([]))
    good = _read(3, _beat([_note(fret=3)]))

    finalized, _report = finalize_notes([gap, good], _skeleton(), unreadable={2, 3})

    assert finalized[0].unreadable is True and finalized[0].beats == []
    assert finalized[1].beats == good.beats


