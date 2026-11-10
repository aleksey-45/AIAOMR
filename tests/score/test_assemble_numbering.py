"""AS-03 升级：印刷号链优先 + 累加兜底 + A7/A9 编号对账（计划 M3）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Evidence, TimeSignature
from aiaomr.score.assemble.assemble import assemble, check_numbering
from tests.fixtures.ir import beat as make_beat
from tests.fixtures.ir import read_of
from tests.fixtures.ir import skeleton as make_skeleton

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def skeleton() -> Skeleton:
    return make_skeleton(TimeSignature(measure=1, beats=4, beatType=4),
                         tuning=(28, 33, 38, 43), title="t", artist="",
                         time_provenance="read", tuning_provenance="read")


def read(index: int, multi_rest: int = 1, printed: int | None = None) -> MeasureRead:
    beats = [] if multi_rest != 1 else [make_beat("whole", rest=True, evidence=EVIDENCE)]
    return read_of(index, *beats, printed=printed, multiRest=multi_rest)


def _printed(ir) -> list[int | None]:
    return [measure.printed for measure in ir.measures]


def _issues(ir) -> list[tuple[str, int, int, int, str]]:
    return [(item.rule, int(item.measure), int(item.claimed), int(item.expected), item.reason)
            for item in ir.judgements]


def test_printed_conflict_records_a7_without_blocking() -> None:
    """印刷号跳过累加序号 → 记 A7（不阻断），index 与 printed 双轨都保留。"""
    reads = [read(1, printed=10), read(2, printed=12)]

    issues = check_numbering(reads)
    assert [(issue.rule, issue.measure, issue.claimed, issue.expected, issue.reason)
            for issue in issues] == [("A7", 2, 12, 11, "number_gap")]

    ir = assemble(reads, skeleton())
    assert len(ir.measures) == 2
    assert [measure.index for measure in ir.measures] == [1, 2]
    assert _printed(ir) == [10, 12]
    assert _issues(ir) == [("A7", 2, 12, 11, "number_gap")]


def test_non_positive_multi_rest_records_a9() -> None:
    """AS-01：多小节休止条数 ≤ 0 记 A9，按 1 小节装配（不猜条数）。"""
    reads = [read(1, multi_rest=0)]

    issues = check_numbering(reads)
    assert [(issue.rule, issue.claimed, issue.expected, issue.reason)
            for issue in issues] == [("A9", 0, 1, "multiRest_not_positive")]

    ir = assemble(reads, skeleton())
    assert len(ir.measures) == 1
    assert _issues(ir) == [("A9", 1, 0, 1, "multiRest_not_positive")]


