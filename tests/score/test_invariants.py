"""验算层的测试（规格 §6.1 A1–A5、§2.5 F-03/F-04；计划任务 9）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Evidence, Note, TimeSignature
from aiaomr.score.verify.invariants import check_all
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

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def skeleton(*signatures: TimeSignature) -> Skeleton:
    sigs = signatures or (TimeSignature(measure=1, beats=4, beatType=4),)
    return make_skeleton(*sigs, tuning=(28, 33, 38, 43), title="", artist="",
                         time_provenance="read", tuning_provenance="read")


def note(string: int = 1, fret: int = 0, digit: str | None = "0",
         pitch_claim: int | None = None, tie_fp: bool = False) -> Note:
    return make_note(string=string, fret=fret, digit=digit, tie_from_previous=tie_fp,
                     pitch=28 + fret, pitch_claim=pitch_claim)


def beat(duration: str = "quarter", dots: int = 0, notes: list[Note] | None = None,
         rest: bool = False) -> Beat:
    return make_beat(duration, dots=dots, notes=notes, rest=rest, evidence=EVIDENCE)


def read(index: int, beats: list[Beat]) -> MeasureRead:
    return read_of(index, *beats)


def bar(index: int, notes: list[Note]) -> MeasureRead:
    """一整小节 4/4：第一拍放被测音符，其余三拍用 rest 补齐，避免 A1 干扰。"""
    return read(index, [beat(notes=notes)] + [beat(rest=True) for _ in range(3)])


def test_bar_duration_matches_time_signature() -> None:
    ok = read(1, [beat() for _ in range(4)])
    bad = read(2, [beat() for _ in range(3)])

    alarms = check_all([ok], skeleton())

    assert alarms == []
    alarms = check_all([bad], skeleton())
    assert [alarm.rule for alarm in alarms] == ["A1"]
    assert alarms[0].claimed == 24 and alarms[0].expected == 32


def test_pitch_identity() -> None:
    good = bar(1, [note(string=4, fret=2, pitch_claim=45)])
    bad = bar(1, [note(string=4, fret=2, pitch_claim=44)])

    assert check_all([good], skeleton()) == []
    alarms = check_all([bad], skeleton())
    assert [alarm.rule for alarm in alarms] == ["A2"]


def test_fret_out_of_range() -> None:
    alarms = check_all([bar(1, [note(fret=25)])], skeleton())

    assert [alarm.rule for alarm in alarms] == ["A3"]


def test_unexplained_notehead_without_digit_is_alarmed() -> None:
    reads = [bar(1, [note(digit=None, tie_fp=False)])]

    alarms = check_all(reads, skeleton())

    assert [alarm.rule for alarm in alarms] == ["A4b"]


def test_ticks_of_duration_matches_beat_table() -> None:
    """§5.2 的 tick 换算：1/32 拍 = 1 tick，附点按 1.5/1.75 倍。"""
    from aiaomr.score.verify.invariants import ticks_of_duration

    assert ticks_of_duration("whole", 0) == 32
    assert ticks_of_duration("half", 0) == 16
    assert ticks_of_duration("quarter", 1) == 12
    assert ticks_of_duration("eighth", 0) == 4
    assert ticks_of_duration("16th", 0) == 2
    assert ticks_of_duration("32nd", 0) == 1
