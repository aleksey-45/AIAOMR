"""装配的测试（规格 §2.7 AS-01/AS-03；计划任务 10）。"""

from __future__ import annotations

from aiaomr.kernel.contracts import MeasureRead, Skeleton
from aiaomr.kernel.ir import Beat, Evidence, Note, SkeletonProvenance, TimeSignature
from aiaomr.score.assemble.assemble import assemble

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


def read(index: int, multi_rest: int = 1, printed: int | None = None,
         unreadable: bool = False) -> MeasureRead:
    beats = [] if unreadable or multi_rest > 1 else [
        Beat(duration="whole", dots=0, rest=True, notes=[], prov="read", evidence=EVIDENCE)
    ]
    return MeasureRead(index=index, beats=beats, unreadable=unreadable,
                       printed=printed, multiRest=multi_rest)


def test_multi_rest_expands_to_n_empty_measures() -> None:
    ir = assemble([read(1, multi_rest=3)], skeleton())

    assert len(ir.measures) == 3
    assert all(measure.rest for measure in ir.measures)
    assert ir.measures[0].multiRest == 3
    assert ir.measures[1].multiRest == 1


def test_measure_count_equals_actual_length() -> None:
    ir = assemble([read(1), read(2)], skeleton())

    assert len(ir.measures) == 2
    # measureCount 是计算字段：只在序列化时出现，等于实际条数
    payload = ir.model_dump(mode="json", by_alias=True)
    assert payload["score"]["measureCount"] == 2


def test_printed_numbers_win_over_accumulation() -> None:
    ir = assemble([read(1, printed=10), read(2), read(3)], skeleton())

    assert [measure.index for measure in ir.measures] == [1, 2, 3]
    assert [measure.printed for measure in ir.measures] == [10, 11, 12]


def test_unreadable_measure_becomes_rest() -> None:
    ir = assemble([read(1, unreadable=True)], skeleton())

    assert ir.measures[0].rest is True
    assert ir.measures[0].beats == []


def test_numbering_conflict_kept_in_ir_judgements_with_dual_track() -> None:
    """AS-03：index 与 printed 双轨都在；号链冲突记 A7 进 IR.judgements，不阻断。"""
    ir = assemble([read(1, printed=10), read(2, printed=12)], skeleton())

    assert [measure.index for measure in ir.measures] == [1, 2]
    assert [measure.printed for measure in ir.measures] == [10, 12]
    assert len(ir.judgements) == 1
    entry = ir.judgements[0]
    assert (entry.rule, entry.measure, entry.claimed, entry.expected, entry.reason) == (
        "A7", 2, 12, 11, "number_gap")


def test_gp5_measure_count_matches_ir(tmp_path) -> None:
    """总数 = 实际读到条数：装配出的 IR 小节数与写出的 .gp5 小节数一致。"""
    import guitarpro as gp

    from aiaomr.writers.gp5.writer import GP5Writer

    reads = [read(1, multi_rest=3), read(2, printed=10), read(3, printed=11)]
    ir = assemble(reads, skeleton())

    assert len(ir.measures) == 5
    path = tmp_path / "count.gp5"
    GP5Writer().write(ir, str(path))

    song = gp.parse(str(path), encoding="cp936")
    assert len(song.tracks[0].measures) == len(ir.measures) == 5
