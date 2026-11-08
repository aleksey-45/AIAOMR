"""AS-03 升级：印刷号链优先 + 累加兜底 + A7/A9 编号对账（计划 M3）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Evidence, SkeletonProvenance, TimeSignature
from aiaomr.score.assemble.assemble import assemble, check_numbering

EVIDENCE = Evidence(system=1, crop=[0, 0, 10, 10], call="c1")


def skeleton() -> Skeleton:
    return Skeleton(
        timeSignatures=[TimeSignature(measure=1, beats=4, beatType=4)],
        keySignatures=[],
        tempos=[],
        tuning=[28, 33, 38, 43],
        stringCount=4,
        title="t",
        artist="",
        provenance=SkeletonProvenance(
            timeSignatures="read", tuning="read", keySignatures="defaulted",
            tempos="defaulted", title="filename", artist="empty",
        ),
    )


def read(index: int, multi_rest: int = 1, printed: int | None = None) -> MeasureRead:
    beats = [] if multi_rest != 1 else [
        Beat(duration="whole", dots=0, rest=True, notes=[], prov="read", evidence=EVIDENCE)
    ]
    return MeasureRead(index=index, beats=beats, printed=printed, multiRest=multi_rest)


def _printed(ir) -> list[int | None]:
    return [measure.printed for measure in ir.measures]


def _issues(ir) -> list[tuple[str, int, int, int, str]]:
    return [(item.rule, int(item.measure), int(item.claimed), int(item.expected), item.reason)
            for item in ir.judgements]


def test_number_chain_after_leading_multi_rest() -> None:
    """号链 1,17,18：开头 16 小节休止（印刷 1）展开后接着 17，A7/A9 都不报。"""
    reads = [read(1, multi_rest=16, printed=1), read(2, printed=17), read(3, printed=18)]

    assert check_numbering(reads) == ()
    ir = assemble(reads, skeleton())

    assert len(ir.measures) == 18
    assert _printed(ir) == list(range(1, 19))
    assert _issues(ir) == []
    payload = ir.model_dump(mode="json", by_alias=True)
    assert payload["score"]["measureCount"] == 18


def test_multi_digit_printed_numbers_are_kept() -> None:
    """多位数（123/124/125）原样写进 IR，不拆位、不丢号。"""
    ir = assemble([read(1, printed=123), read(2, printed=124), read(3, printed=125)],
                  skeleton())

    assert _printed(ir) == [123, 124, 125]
    assert _issues(ir) == []


def test_missing_printed_falls_back_to_accumulation() -> None:
    """缺号回退累加：已知 10 后面的 None 记 11/12；第一个可信号之前的 None 保持 None。"""
    ir = assemble([read(1, printed=10), read(2), read(3)], skeleton())
    assert _printed(ir) == [10, 11, 12]

    leading = assemble([read(1), read(2, printed=7)], skeleton())
    assert _printed(leading) == [None, 7]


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


def test_duplicate_printed_records_a7() -> None:
    """印刷号重复/倒退 → A7 number_not_increasing，仍然装配不阻断。"""
    ir = assemble([read(1, printed=10), read(2, printed=10)], skeleton())

    assert len(ir.measures) == 2
    assert _issues(ir) == [("A7", 2, 10, 11, "number_not_increasing")]


def test_multi_rest_count_is_checked_against_printed_difference() -> None:
    """多小节休止 N 用前后号差校验：号差 4 ≠ N=3 → A9（不阻断）。"""
    wrong = [read(1, multi_rest=3, printed=1), read(2, printed=5)]

    issues = check_numbering(wrong)
    assert [(issue.rule, issue.measure, issue.claimed, issue.expected, issue.reason)
            for issue in issues] == [("A9", 1, 3, 4, "multiRest_count_mismatch")]

    ir = assemble(wrong, skeleton())
    assert len(ir.measures) == 4
    assert _issues(ir) == [("A9", 1, 3, 4, "multiRest_count_mismatch")]

    consistent = [read(1, multi_rest=3, printed=1), read(2, printed=4)]
    assert check_numbering(consistent) == ()
    assert len(assemble(consistent, skeleton()).measures) == 4


def test_non_positive_multi_rest_records_a9() -> None:
    """AS-01：多小节休止条数 ≤ 0 记 A9，按 1 小节装配（不猜条数）。"""
    reads = [read(1, multi_rest=0)]

    issues = check_numbering(reads)
    assert [(issue.rule, issue.claimed, issue.expected, issue.reason)
            for issue in issues] == [("A9", 0, 1, "multiRest_not_positive")]

    ir = assemble(reads, skeleton())
    assert len(ir.measures) == 1
    assert _issues(ir) == [("A9", 1, 0, 1, "multiRest_not_positive")]


def test_numbering_alarms_never_change_measure_count() -> None:
    """所有编号对账只记录、不补小节：总数始终 = 实际读到并展开的条数。"""
    reads = [
        read(1, multi_rest=2, printed=1),
        read(2, printed=9),   # 号差对不上（A9/A7 类）
        read(3, printed=8),   # 倒退（A7）
        read(4),              # 缺号 → 累加
    ]

    ir = assemble(reads, skeleton())

    assert len(ir.measures) == 2 + 1 + 1 + 1
    payload = ir.model_dump(mode="json", by_alias=True)
    assert payload["score"]["measureCount"] == len(ir.measures)
