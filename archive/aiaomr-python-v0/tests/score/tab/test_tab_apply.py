"""装配前用机器 TAB 值覆盖模型 fret/digit/pitch（R-14）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note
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


