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


def test_bar_duration_uses_effective_time_signature() -> None:
    """中途换拍后，后面的小节按新拍号检查（A11 的基础）。"""
    skel = skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                    TimeSignature(measure=3, beats=2, beatType=4))
    bars = [read(1, [beat() for _ in range(4)]), read(2, [beat() for _ in range(4)]),
            read(3, [beat() for _ in range(2)])]

    assert check_all(bars, skel) == []


def test_pitch_identity() -> None:
    good = bar(1, [note(string=4, fret=2, pitch_claim=45)])
    bad = bar(1, [note(string=4, fret=2, pitch_claim=44)])

    assert check_all([good], skeleton()) == []
    alarms = check_all([bad], skeleton())
    assert [alarm.rule for alarm in alarms] == ["A2"]


def test_fret_out_of_range() -> None:
    alarms = check_all([bar(1, [note(fret=25)])], skeleton())

    assert [alarm.rule for alarm in alarms] == ["A3"]


def test_digit_glyph_asymmetry_does_not_alarm() -> None:
    """七个数字、十三个字形、七个音符：正常 TAB 写法，不许报警（评审重点第三条）。"""
    digits = ["1", "2", "3", "4", "5", "6", "12"]
    notes = [note(string=2, fret=k, pitch_claim=33 + k, digit=digits[k]) for k in range(7)]
    reads = [bar(1, notes)]

    assert sum(len(note.digit.value) for note in notes) == 8  # 一个两位数
    assert check_all(reads, skeleton()) == []


def test_unexplained_notehead_without_digit_is_alarmed() -> None:
    reads = [bar(1, [note(digit=None, tie_fp=False)])]

    alarms = check_all(reads, skeleton())

    assert [alarm.rule for alarm in alarms] == ["A4b"]


def test_tuning_implied_by_pitch_claims() -> None:
    notes = [note(string=4, fret=k, pitch_claim=43 + k) for k in range(4)]
    ok = [bar(1, notes)]
    shift = [bar(1, [note(string=4, fret=k, pitch_claim=43 + k + 2) for k in range(4)])]

    assert check_all(ok, skeleton()) == []
    alarms = check_all(shift, skeleton())
    assert "A5" in [alarm.rule for alarm in alarms]

def test_ticks_of_duration_matches_beat_table() -> None:
    """§5.2 的 tick 换算：1/32 拍 = 1 tick，附点按 1.5/1.75 倍。"""
    from aiaomr.score.verify.invariants import ticks_of_duration

    assert ticks_of_duration("whole", 0) == 32
    assert ticks_of_duration("half", 0) == 16
    assert ticks_of_duration("quarter", 1) == 12
    assert ticks_of_duration("eighth", 0) == 4
    assert ticks_of_duration("16th", 0) == 2
    assert ticks_of_duration("32nd", 0) == 1
