"""A8 字形标签对账（R-14）：字形库标签 vs 模型 `digit`。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Digit, Evidence, Note, SkeletonProvenance, TimeSignature
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.verify.digit_check import (
    DigitCountFact,
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
    check_digit_counts,
    check_glyph_labels,
)
from aiaomr.score.verify.invariants import check_all

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def note(fret: int, digit: str | None, *, tied: bool = False) -> Note:
    return Note(
        string=2,
        fret=fret,
        tie=False,
        tieFromPrevious=tied,
        digit=Digit(value=digit, glyphs=len(digit), bound=True) if digit else None,
        techniques=[],
        pitch=40,
        pitchClaim=None,
    )


def read_of(measure: int, notes: list[Note], duration: str = "quarter") -> MeasureRead:
    beat = Beat(duration=duration, dots=0, rest=False, notes=notes, prov="read", evidence=EVIDENCE)
    return MeasureRead(index=measure, beats=[beat], unreadable=False)


def block_value(labels: tuple[str, ...], *, score: float = 0.99, margin: float = 0.3) -> BlockValue:
    from aiaomr.score.locate.tab.glyphs import value_of_digits

    text = "".join(labels)
    return BlockValue(labels=labels, value=value_of_digits(labels),
                      mute=text == "X", score=score, margin=margin)


def fact(model_digit: str | None, geom_label: str | None) -> GlyphFact:
    return GlyphFact(measure=1, note_index=0, model_digit=model_digit,
                     geom_label=geom_label, score=0.99, margin=0.3, block_glyphs=1)


# ---------------------------------------------------------------- 纯函数


def test_equal_labels_produce_no_alarm() -> None:
    assert check_glyph_labels([fact("6", "6")]) == []


def test_different_labels_fire_a8() -> None:
    alarms = check_glyph_labels([fact("3", "6")])

    assert len(alarms) == 1
    alarm = alarms[0]
    assert alarm.rule == "A8"
    assert alarm.claimed == "3"
    assert alarm.expected == "6"
    assert alarm.evidence["score"] == 0.99


def test_missing_side_is_skipped() -> None:
    assert check_glyph_labels([fact(None, "6")]) == []
    assert check_glyph_labels([fact("6", None)]) == []


def test_mute_x_compares_like_digits() -> None:
    """X 不是旁路：标签相等就不报，不等就照常报 A8。"""
    assert check_glyph_labels([fact("X", "X")]) == []
    alarms = check_glyph_labels([fact("X", "5")])
    assert len(alarms) == 1 and alarms[0].claimed == "X" and alarms[0].expected == "5"


def test_length_mismatch_is_not_compared() -> None:
    blocks = {1: [{"string": 2, "tied": False}]}
    labels = {1: [block_value(("1",))]}
    reads = [read_of(1, [note(12, "12")])]

    facts = build_glyph_facts(reads, blocks, labels)

    assert len(facts) == 1
    assert facts[0].model_digit == "12"
    assert facts[0].geom_label is None
    assert check_glyph_labels(facts) == []


# ---------------------------------------------------------------- 组装事实


def test_build_facts_pairs_notes_and_labels() -> None:
    blocks = {1: [{"string": 2, "tied": False}, {"string": 3, "tied": False}]}
    labels = {1: [block_value(("5",)), block_value(("7",))]}
    reads = [read_of(1, [note(5, "5"), note(7, "7")])]

    facts = build_glyph_facts(reads, blocks, labels)

    assert [(f.model_digit, f.geom_label) for f in facts] == [("5", "5"), ("7", "7")]
    assert [f.note_index for f in facts] == [0, 1]


def test_build_facts_skips_unreadable_and_missing_blocks() -> None:
    assert build_glyph_facts([read_of(1, [])], {}, {}) == []
    unreadable = MeasureRead(index=1, beats=[], unreadable=True)
    assert build_glyph_facts([unreadable], {1: [{"string": 2, "tied": False}]}, {1: [block_value(("5",))]}) == []


def test_build_facts_skips_abstained_blocks() -> None:
    blocks = {1: [{"string": 2, "tied": False}]}
    labels = {1: [None]}
    reads = [read_of(1, [note(5, "5")])]

    facts = build_glyph_facts(reads, blocks, labels)

    assert facts[0].geom_label is None


# ---------------------------------------------------------------- 接进 check_all


def skeleton() -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=4, beatType=4)],
        keySignatures=[],
        tempos=[],
        tuning=[28, 33, 38, 43],
        stringCount=4,
        title="",
        artist="",
        provenance=SkeletonProvenance(
            timeSignatures="read",
            tuning="read",
            keySignatures="defaulted",
            tempos="defaulted",
            title="filename",
            artist="empty",
        ),
    )


def test_check_all_includes_a8_only_when_facts_given() -> None:
    # 用整拍全音符配 4/4，避免 A1 干扰这条测试
    reads = [read_of(1, [note(3, "3")], duration="whole")]

    assert [alarm.rule for alarm in check_all(reads, skeleton())] == []
    alarms = check_all(reads, skeleton(), glyph_facts=[fact("3", "6")])
    assert [alarm.rule for alarm in alarms] == ["A8"]

# ---------------------------------------------------------------- A8b 漏读对账


def test_count_facts_flag_unpaired_blocks() -> None:
    """模型漏读：4 个几何块只读出 2 个音 → 2 个块没配上，A8b 要报。"""
    reads = [read_of(1, [note(5, "5"), note(6, "6")])]
    blocks = {1: [{"string": 2, "tied": False} for _ in range(4)]}

    counts = build_count_facts(reads, blocks)
    alarms = check_digit_counts(counts)

    assert counts[0].notes == 2 and counts[0].blocks == 4
    assert counts[0].unpaired_blocks == 2
    assert len(alarms) == 1 and alarms[0].rule == "A8b"
    assert alarms[0].claimed == 2 and alarms[0].expected == 4


def test_count_facts_allow_tie_continuation_without_block() -> None:
    """连音后半没有新块是正常的：不算漏读，A8b 不报。"""
    reads = [read_of(1, [note(5, "5"), note(5, None, tied=True)])]
    blocks = {1: [{"string": 2, "tied": False}]}

    counts = build_count_facts(reads, blocks)

    assert counts[0].untied_unpaired_notes == 0
    assert check_digit_counts(counts) == []


def test_count_facts_flag_untied_extra_note() -> None:
    """模型多读一个非连音后半的音 → 没块可配，A8b 要报。"""
    reads = [read_of(1, [note(5, "5"), note(7, "7")])]
    blocks = {1: [{"string": 2, "tied": False}]}

    counts = build_count_facts(reads, blocks)

    assert counts[0].untied_unpaired_notes == 1
    assert len(check_digit_counts(counts)) == 1


def test_count_facts_empty_measure_is_silent() -> None:
    counts = build_count_facts([read_of(1, [])], {1: []})

    assert counts == []
    assert check_digit_counts(counts) == []


def test_check_all_includes_a8b_only_when_counts_given() -> None:
    reads = [read_of(1, [note(3, "3")], duration="whole")]
    counts = [DigitCountFact(measure=1, notes=1, blocks=2, paired=1,
                             unpaired_blocks=1, untied_unpaired_notes=0)]

    assert [alarm.rule for alarm in check_all(reads, skeleton(), digit_counts=counts)] == ["A8b"]
