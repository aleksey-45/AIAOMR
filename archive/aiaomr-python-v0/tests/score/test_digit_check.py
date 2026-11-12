"""A8 字形标签对账（R-14）：字形库标签 vs 模型 `digit`。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Evidence, Note, TimeSignature
from aiaomr.score.locate.tab.glyphs import BlockValue
from aiaomr.score.verify.digit_check import (
    GlyphFact,
    build_count_facts,
    build_glyph_facts,
    check_digit_counts,
    check_glyph_labels,
)
from tests.fixtures.ir import (
    beat as make_beat,
)
from tests.fixtures.ir import (
    note as make_note,
)
from tests.fixtures.ir import (
    read_of as make_read_of,
)
from tests.fixtures.ir import (
    skeleton as make_skeleton,
)

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def note(fret: int, digit: str | None, *, tied: bool = False) -> Note:
    return make_note(string=2, fret=fret, digit=digit,
                     glyphs=len(digit) if digit else 1,
                     tie_from_previous=tied, pitch=40)


def read_of(measure: int, notes: list[Note], duration: str = "quarter") -> MeasureRead:
    return make_read_of(measure, make_beat(duration, notes=notes, evidence=EVIDENCE))


def block_value(labels: tuple[str, ...], *, score: float = 0.99, margin: float = 0.3) -> BlockValue:
    from aiaomr.score.locate.tab.glyphs import value_of_digits

    text = "".join(labels)
    return BlockValue(labels=labels, value=value_of_digits(labels),
                      mute=text == "X", score=score, margin=margin)


def fact(model_digit: str | None, geom_label: str | None) -> GlyphFact:
    return GlyphFact(measure=1, note_index=0, model_digit=model_digit,
                     geom_label=geom_label, score=0.99, margin=0.3, block_glyphs=1)


# ---------------------------------------------------------------- 纯函数


def test_different_labels_fire_a8() -> None:
    alarms = check_glyph_labels([fact("3", "6")])

    assert len(alarms) == 1
    alarm = alarms[0]
    assert alarm.rule == "A8"
    assert alarm.claimed == "3"
    assert alarm.expected == "6"
    assert alarm.evidence["score"] == 0.99


# ---------------------------------------------------------------- 组装事实


def test_build_facts_pairs_notes_and_labels() -> None:
    blocks = {1: [{"string": 2, "tied": False}, {"string": 3, "tied": False}]}
    labels = {1: [block_value(("5",)), block_value(("7",))]}
    reads = [read_of(1, [note(5, "5"), note(7, "7")])]

    facts = build_glyph_facts(reads, blocks, labels)

    assert [(f.model_digit, f.geom_label) for f in facts] == [("5", "5"), ("7", "7")]
    assert [f.note_index for f in facts] == [0, 1]


# ---------------------------------------------------------------- 接进 check_all


def skeleton() -> Skeleton:
    return make_skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                         tuning=(28, 33, 38, 43), title="", artist="",
                         time_provenance="read", tuning_provenance="read")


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


