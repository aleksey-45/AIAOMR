"""TAB 可疑小节盲读复读的候选/采纳规则（R-14、AD-01 的 TAB 子集）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Evidence, Note
from aiaomr.score.tab.read import TabFacts
from aiaomr.score.tab.reread import candidate_measures, merge_reread, should_adopt
from aiaomr.score.verify.digit_check import DigitCountFact

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def _tab(blocks: dict[int, list[dict]], suspects: list[dict],
         counts: list[DigitCountFact] | None = None) -> TabFacts:
    return TabFacts(
        blocks_by_measure=blocks,
        labels_by_measure={index: [None] * len(items) for index, items in blocks.items()},
        facts=[],
        counts=counts or [],
        samples=[],
        classes={},
        removed=0,
        abstained_blocks=len(suspects),
        suspects=suspects,
    )


def _read(index: int, frets: list[int], *, unreadable: bool = False,
          tied: list[bool] | None = None) -> MeasureRead:
    tied = tied or [False] * len(frets)
    notes = [
        Note(string=2, fret=fret, tie=False, tieFromPrevious=tied[pos],
             techniques=[], pitch=33 + fret)
        for pos, fret in enumerate(frets)
    ]
    if unreadable:
        return MeasureRead(index=index, beats=[], unreadable=True)
    return MeasureRead(index=index, beats=[
        Beat(duration="quarter", dots=0, rest=False, notes=[note], prov="read", evidence=EVIDENCE)
        for note in notes
    ])


class _Alarm:
    def __init__(self, rule: str, measure: int) -> None:
        self.rule = rule
        self.measure = measure


def test_candidates_include_unreadable_suspects_and_a8b_alarm() -> None:
    reads = [_read(1, [3]), _read(2, [3], unreadable=True)]
    tab = _tab(
        {3: [{"string": 2, "tied": False, "glyphs": 1}]},
        suspects=[{"measure": 3, "block": 0, "string": 2, "reason": "abstain"}],
    )

    assert candidate_measures(reads, tab, [_Alarm("A8b", 4), _Alarm("A1", 6)]) == [2, 3, 4]


def test_adopt_when_note_count_equals_blocks() -> None:
    tab = _tab({1: [{"string": 2, "tied": False, "glyphs": 1},
                    {"string": 2, "tied": False, "glyphs": 1}]}, suspects=[])

    assert should_adopt(_read(1, [3]), _read(1, [3, 5]), tab) is True


def test_adopt_tie_continuation_without_block() -> None:
    tab = _tab({1: [{"string": 2, "tied": False, "glyphs": 1}]}, suspects=[])

    assert should_adopt(_read(1, [3]), _read(1, [3, 3], tied=[False, True]), tab) is True


def test_reject_candidate_that_adds_unpaired_note() -> None:
    tab = _tab({1: [{"string": 2, "tied": False, "glyphs": 1}]}, suspects=[])

    assert should_adopt(_read(1, [3]), _read(1, [3, 5]), tab) is False


def test_merge_only_replaces_adopted_measures() -> None:
    reads = [_read(1, [3]), _read(2, [5])]
    tab = _tab({1: [{"string": 2, "tied": False, "glyphs": 1}],
                2: [{"string": 2, "tied": False, "glyphs": 1}]}, suspects=[])

    merged, adopted, rejected = merge_reread(reads, {1: _read(1, [3, 5]), 2: _read(2, [5])}, tab)

    assert adopted == [2]
    assert rejected == [1]
    assert sum(len(beat.notes) for beat in merged[0].beats) == 1
    assert sum(len(beat.notes) for beat in merged[1].beats) == 1
