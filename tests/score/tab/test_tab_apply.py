"""装配前用机器 TAB 值覆盖模型 fret/digit/pitch（R-14）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
from aiaomr.score.finalize_notes import finalize_notes
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.tab.read import TabFacts, apply_machine_values

EVIDENCE = Evidence(system=1, crop=[0, 0, 100, 100], call="c1")
TUNING = [28, 33, 38, 43]


def _tab(labels: list[BlockValue | None]) -> TabFacts:
    return TabFacts(
        blocks_by_measure={1: [{"string": 2, "tied": False, "glyphs": 1}]},
        labels_by_measure={1: labels},
        facts=[],
        counts=[],
        samples=[],
        classes={},
        removed=0,
        abstained_blocks=0,
        machine_labels_by_measure={1: labels},
    )


def _read(fret: int = 6, digit: str = "6") -> MeasureRead:
    note = Note(string=2, fret=fret, tie=False, tieFromPrevious=False,
                digit=Digit(value=digit, glyphs=len(digit), bound=True),
                techniques=[], pitch=40, pitchClaim=None)
    return MeasureRead(index=1, beats=[
        Beat(duration="quarter", dots=0, rest=False, notes=[note], prov="read", evidence=EVIDENCE)
    ])


def _value(labels: tuple[str, ...], value: int | None, mute: bool = False) -> BlockValue:
    return BlockValue(labels=labels, value=value, mute=mute, score=0.99, margin=0.1)


def test_machine_value_overrides_model_fret_and_pitch() -> None:
    out = apply_machine_values([_read(6, "6")], _tab([_value(("3",), 3)]), TUNING)

    note = out[0].beats[0].notes[0]
    assert note.fret == 3
    assert note.pitch == TUNING[1] + 3  # 第 2 弦 + 品数
    assert note.digit is not None and note.digit.value == "3"


def test_abstain_keeps_model_value() -> None:
    out = apply_machine_values([_read(6, "6")], _tab([None]), TUNING)

    note = out[0].beats[0].notes[0]
    assert note.fret == 6
    assert note.digit is not None and note.digit.value == "6"


def test_mute_becomes_dead_note_without_pitch() -> None:
    """X 只有品数占位、没有音高；techniques 用 spec §3.4 的 dead_note。"""
    out = apply_machine_values([_read(6, "6")], _tab([_value(("X",), None, mute=True)]), TUNING)

    note = out[0].beats[0].notes[0]
    assert note.fret == 0
    assert note.pitch is None
    assert "dead_note" in note.techniques
    assert note.digit is not None and note.digit.value == "X"


def _tie_read() -> MeasureRead:
    first = Note(string=2, fret=6, tie=False, tieFromPrevious=False,
                 digit=Digit(value="6", glyphs=1, bound=True), techniques=[], pitch=40)
    second = Note(string=2, fret=6, tie=True, tieFromPrevious=True,
                  digit=None, techniques=[], pitch=40)
    return MeasureRead(index=1, beats=[
        Beat(duration="eighth", dots=0, rest=False, notes=[first], prov="read", evidence=EVIDENCE),
        Beat(duration="eighth", dots=0, rest=False, notes=[second], prov="read", evidence=EVIDENCE),
    ])


def test_tie_continuation_inherits_block_value() -> None:
    """块数比音数少时，连音后半继承前一个音，不硬配。"""
    tab = _tab([_value(("3",), 3)])

    out = apply_machine_values([_tie_read()], tab, TUNING)

    first, second = out[0].beats[0].notes[0], out[0].beats[1].notes[0]
    assert (first.fret, second.fret) == (3, 3)
    assert second.digit is None
    assert second.tieFromPrevious is True


def test_invalid_tie_is_left_for_finalize_to_break() -> None:
    """机器改值不再自己断 tie：值改写只保留标记，全曲最终化校验后断开并计数。"""
    first = Note(string=2, fret=6, tie=False, tieFromPrevious=False,
                 digit=Digit(value="6", glyphs=1, bound=True), techniques=[], pitch=40)
    second = Note(string=2, fret=6, tie=True, tieFromPrevious=True,
                  digit=Digit(value="6", glyphs=1, bound=True), techniques=[], pitch=40)
    read = MeasureRead(index=1, beats=[
        Beat(duration="quarter", dots=0, rest=False, notes=[first], prov="read", evidence=EVIDENCE),
        Beat(duration="quarter", dots=0, rest=False, notes=[second], prov="read", evidence=EVIDENCE),
    ])
    tab = TabFacts(
        blocks_by_measure={1: [{"string": 2, "tied": False, "glyphs": 1},
                              {"string": 2, "tied": False, "glyphs": 1}]},
        labels_by_measure={1: [_value(("3",), 3), _value(("5",), 5)]},
        facts=[], counts=[], samples=[], classes={}, removed=0, abstained_blocks=0,
        machine_labels_by_measure={1: [_value(("3",), 3), _value(("5",), 5)]},
    )

    out = apply_machine_values([read], tab, TUNING)
    notes = [note for beat in out[0].beats for note in beat.notes]
    assert [note.fret for note in notes] == [3, 5]
    assert notes[1].tieFromPrevious is True

    finalized, report = finalize_notes(out, None)
    finalized_notes = [note for beat in finalized[0].beats for note in beat.notes]
    assert finalized_notes[1].tieFromPrevious is False
    assert [item["reason"] for item in report.tieBroken] == ["mismatch", "no_destination"]
